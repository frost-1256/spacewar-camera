// SPDX-License-Identifier: MIT
#pragma once
#include <memory>
#include "soc_model.hxx"
#include "../src/core/epicam_core.h"

inline epc_io IoOf(Soc& s)
{
    epc_io io;
    io.Context = &s;
    io.Read = [](void* c, uint32_t a) { return static_cast<Soc*>(c)->Read32(a); };
    io.Write = [](void* c, uint32_t a, uint32_t v) { static_cast<Soc*>(c)->Write32(a, v); };
    io.DelayUs = [](void* c, uint32_t us) { static_cast<Soc*>(c)->Advance(us); };
    io.NowUs = [](void* c) { return static_cast<Soc*>(c)->Now; };
    io.Cancelled = [](void* c) { return static_cast<Soc*>(c)->Cancelled() ? 1 : 0; };
    io.Barrier = [](void*) {};
    io.SyncBuffer = [](void* c, int from) { static_cast<Soc*>(c)->Syncs.push_back({static_cast<Soc*>(c)->Now, static_cast<uint32_t>(from), static_cast<uint32_t>(static_cast<Soc*>(c)->Writes.size())}); };
    return io;
}
inline std::unique_ptr<epc_clock_report> ClockCheck(Soc& s)
{
    auto out = std::make_unique<epc_clock_report>();
    epc_core core;
    const epc_io io = IoOf(s);
    epc_run_clock_check(&core, &io, out.get());
    CHECK(core.Owned == 0 && core.Refused == 0 && out->Trace.Count <= EPC_TRACE_MAX);
    return out;
}
inline std::unique_ptr<epc_probe_report> Probe(Soc& s, uint32_t sensor, uint32_t repeat = 1, uint32_t flags = 0)
{
    auto out = std::make_unique<epc_probe_report>();
    epc_core core;
    const epc_io io = IoOf(s);
    const epc_probe_request request = {sensor, repeat, flags};
    epc_run_probe(&core, &io, &request, out.get());
    CHECK(out->Trace.Count <= EPC_TRACE_MAX);
    if (out->Cycles != 0) CHECK(core.Owned == 0 && core.Refused == 0);
    return out;
}

struct FrameBuffer {
    static constexpr uint32_t kPhysical = 0x9C000000;
    std::vector<uint64_t> Words = std::vector<uint64_t>(EPC_BUFFER_SIZE / 8);
    uint8_t* Bytes() { return reinterpret_cast<uint8_t*>(Words.data()); }
};
inline void AllowReceiver(Soc& s, bool capture)
{
    s.ReceiverAllowed = true;
    s.CaptureAllowed = capture;
}
inline std::unique_ptr<epc_receiver_report> RxCheck(Soc& s, uint32_t sensor = 0, uint32_t mode = 0)
{
    auto out = std::make_unique<epc_receiver_report>();
    auto scratch = std::make_unique<epc_smmu>();
    epc_core core;
    AllowReceiver(s, false);
    s.Camera = static_cast<int>(sensor);
    const epc_io io = IoOf(s);
    epc_run_receiver_check(&core, &io, sensor, mode, scratch.get(), out.get());
    CHECK((core.Owned | core.OwnedRcg | core.OwnedBranch) == 0 && core.Refused == 0 && out->Trace.Count <= EPC_TRACE_MAX);
    return out;
}
// The buffer is taken away from the hardware at the end, as the driver does.
inline std::unique_ptr<epc_receiver_report> Capture(Soc& s, FrameBuffer& buffer, epc_capture_request request = {2, EPC_CAPTURE_TBU, 0, 0})
{
    auto out = std::make_unique<epc_receiver_report>();
    auto scratch = std::make_unique<epc_smmu>();
    epc_core core = {};
    AllowReceiver(s, true);
    s.Camera = request.Sensor < 3 ? static_cast<int>(request.Sensor) : 0;
    s.VotesAllowed = (request.Flags & EPC_CAPTURE_TBU) != 0;
    s.Ife0Allowed = (request.Flags & EPC_CAPTURE_IFE0) != 0;
    s.MmuClksAllowed = (request.Flags & 0x80) != 0;
    s.ArmOnly = (request.Flags & 0x200) != 0;
    s.DmaTranslated = (request.Flags & 0x100) != 0;
    const epc_io io = IoOf(s);
    const epc_dma dma = {buffer.Bytes(), FrameBuffer::kPhysical, s.DmaTranslated ? 1u : 0u};
    s.DmaHost = buffer.Bytes();
    s.DmaPhysical = FrameBuffer::kPhysical;
    s.DmaSize = EPC_BUFFER_SIZE;
    epc_run_capture(&core, &io, &request, &dma, scratch.get(), out.get());
    CHECK(((core.Owned | core.OwnedRcg | core.OwnedBranch) == 0) == (out->Quiet != 0) && core.Refused == 0 && out->Trace.Count <= EPC_TRACE_MAX);
    if (out->Quiet) {
        s.DmaHost = nullptr;
        for (int i = 0; i < 100; ++i) s.Advance(1000);      // nothing may write any more
    }
    return out;
}
inline std::unique_ptr<epc_tbu_report> TbuCheck(Soc& s)
{
    auto out = std::make_unique<epc_tbu_report>();
    epc_core core;
    s.VotesAllowed = true;
    const epc_io io = IoOf(s);
    epc_run_tbu_check(&core, &io, out.get());
    CHECK(core.Owned == 0 && core.Refused == 0);
    return out;
}
