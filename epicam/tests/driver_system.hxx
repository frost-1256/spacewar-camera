// SPDX-License-Identifier: MIT
#pragma once
#include "fakes/qcsmmu.h"
#include "../src/driver/driver.cxx"
#include <memory>
#include <vector>

struct System {
    FakeKernel Kernel;
    std::unique_ptr<FakeDevice> Device = std::make_unique<FakeDevice>();
    Soc& S = Kernel.Hw;
    FakeSmmu Smmu;
    std::vector<unsigned char> Buffer;

    System()
    {
        g_k = &Kernel;
        g_smmu = &Smmu;
        g_device = Device.get();
        g_cancelled = nullptr;
        CHECK(DriverEntry(nullptr, nullptr) == STATUS_SUCCESS);
        FakeInit init;
        CHECK(g_add(nullptr, &init) == STATUS_SUCCESS);
        CHECK(Device->Init.Name == L"\\Device\\EpiCam" && Device->Link == L"\\DosDevices\\EpiCam" && Device->Init.Secure);
        CHECK(Device->Init.Sddl == L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGW;;;IU)");
        Wake();
        CHECK(S.Reads == 0 && S.Writes.empty() && Kernel.Maps == 0);            // loading touches nothing
    }
    void Wake() { CHECK(Device->Init.Power.EvtDeviceD0Entry(g_device, WdfPowerDeviceD3) == STATUS_SUCCESS); }
    NTSTATUS Ioctl(ULONG code, const void* in, size_t inSize, size_t outSize, ULONG_PTR* written = nullptr)
    {
        Buffer.assign(inSize > outSize ? inSize : outSize, 0xCD);
        if (inSize) memcpy(Buffer.data(), in, inSize);
        FakeRequest r = {Buffer.data(), nullptr, inSize, outSize, 0, 0, 0};
        Device->Queue.Config.EvtIoDeviceControl(&Device->Queue, &r, outSize, inSize, code);
        CHECK(r.Completed == 1 && Kernel.WaitLocks == 0 && Kernel.Mapped.empty());
        if (written) *written = r.Written;
        return r.Status;
    }
    std::vector<unsigned char> Frame;
    NTSTATUS Capture(epc_capture_request in, size_t outSize = EPC_CAPTURE_OUTPUT, size_t inSize = sizeof(epc_capture_request), ULONG_PTR* written = nullptr)
    {
        AllowReceiver(true);
        S.Camera = in.Sensor < 3 ? static_cast<int>(in.Sensor) : 0;
        S.MmuClksAllowed = (in.Flags & 0x80) != 0;
        S.DmaTranslated = (in.Flags & 0x100) != 0;
        S.ArmOnly = (in.Flags & 0x200) != 0;
        Frame.assign(outSize, 0xCD);
        FakeRequest r = {&in, Frame.data(), inSize, outSize, 0, 0, 0};
        Device->Queue.Config.EvtIoDeviceControl(&Device->Queue, &r, outSize, inSize, IOCTL_EPICAM_CAPTURE);
        CHECK(r.Completed == 1 && Kernel.WaitLocks == 0 && Kernel.Mapped.empty());
        if (written) *written = r.Written;
        return r.Status;
    }
    void AllowReceiver(bool capture) { S.VotesAllowed = S.Ife0Allowed = capture; S.ReceiverAllowed = true; S.CaptureAllowed = capture; }
    const epc_receiver_report& Report() { return *reinterpret_cast<const epc_receiver_report*>(Frame.data()); }
    template <class T> const T& Out() { return *reinterpret_cast<const T*>(Buffer.data()); }
    const epc_probe_report& Probe(uint32_t sensor, uint32_t repeat = 1, uint32_t flags = 0)
    {
        const epc_probe_request in = {sensor, repeat, flags};
        ULONG_PTR written = 0;
        CHECK(Ioctl(IOCTL_EPICAM_PROBE, &in, sizeof(in), sizeof(epc_probe_report), &written) == STATUS_SUCCESS && written == sizeof(epc_probe_report));
        return Out<epc_probe_report>();
    }
};

