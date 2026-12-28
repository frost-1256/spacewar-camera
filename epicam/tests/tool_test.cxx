// SPDX-License-Identifier: MIT
//
// epicam.exe from the command line to the model of the chip; only the driver in between is left out.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winioctl.h>
#include <string>
#include "soc_io.hxx"

static Soc* g_soc;
static int g_opens;
static HANDLE FakeCreateFileW(const wchar_t* path, DWORD, DWORD, void*, DWORD, DWORD, HANDLE)
{
    CHECK(std::wstring(path) == L"\\\\.\\EpiCam");
    ++g_opens;
    return g_soc ? reinterpret_cast<HANDLE>(1) : INVALID_HANDLE_VALUE;
}
static BOOL FakeDeviceIoControl(HANDLE, DWORD code, void* in, DWORD inSize, void* out, DWORD outSize, DWORD* written, void*);
#define CreateFileW FakeCreateFileW
#define DeviceIoControl FakeDeviceIoControl
#define main epicam_main
#include "../src/cli/epicam.cxx"
#undef main

static std::string TempDirectory()
{
    char path[512];
    CHECK(GetTempPathA(sizeof(path), path) != 0);
    return path;
}
static std::vector<uint8_t> ReadAll(const char* path)
{
    FILE* file = nullptr;
    CHECK(fopen_s(&file, path, "rb") == 0);
    std::vector<uint8_t> data(70000000);
    data.resize(fread(data.data(), 1, data.size(), file));
    fclose(file);
    return data;
}

static bool g_oldDriver;
static epc_mmu_report g_mmu;                                // what the driver would answer
static BOOL FakeDeviceIoControl(HANDLE, DWORD code, void* in, DWORD inSize, void* out, DWORD outSize, DWORD* written, void*)
{
    AllowReceiver(*g_soc, code == IOCTL_EPICAM_CAPTURE);
    if (code == IOCTL_EPICAM_CAPTURE) g_soc->Camera = static_cast<int>(static_cast<const epc_capture_request*>(in)->Sensor);
    if (code == IOCTL_EPICAM_RECEIVER_CHECK) g_soc->Camera = static_cast<int>(static_cast<const epc_receiver_request*>(in)->Sensor);
    g_soc->VotesAllowed = code == IOCTL_EPICAM_TBU_CHECK || code == IOCTL_EPICAM_CAPTURE;
    g_soc->Ife0Allowed = true;
    const epc_io io = IoOf(*g_soc);
    epc_core core;
    static epc_smmu scratch;
    memset(out, 0, outSize);
    *written = outSize;
    if (code == IOCTL_EPICAM_DIAG) {
        CHECK(outSize == sizeof(epc_diag) && inSize == sizeof(epc_diag_request));
        g_soc->WritesForbidden = true;
        epc_run_diag(&io, static_cast<const epc_diag_request*>(in)->Flags, static_cast<epc_diag*>(out));
        g_soc->WritesForbidden = false;
    } else if (code == IOCTL_EPICAM_AF_CAL) {
        CHECK(inSize == sizeof(epc_receiver_request) && outSize == sizeof(epc_af_report));
        epc_run_af(&core, &io, static_cast<const epc_receiver_request*>(in)->Sensor, static_cast<epc_af_report*>(out));
    } else if (code == IOCTL_EPICAM_CAPTURE && static_cast<const epc_capture_request*>(in)->Mode == 1) {
        // 50 megapixels of the ultrawide: what the driver would hand out
        CHECK(outSize == 0x10000u + 0x3BD0000u && inSize == sizeof(epc_capture_request));
        auto& r = *static_cast<epc_receiver_report*>(out);
        r.Version = EPC_VERSION;
        r.Capture = r.FrameValid = r.Quiet = r.DmaArmed = r.Streamed = 1;
        r.Camera = 2;
        r.Profile = 13;
        r.Frame.WrittenEnd = 10208 * 6144;
        r.Provider.Size = 1;
        for (uint32_t i = 0; i < 10208u * 6144; ++i) static_cast<uint8_t*>(out)[0x10000 + i] = static_cast<uint8_t>(i % 251);
    } else if (code == IOCTL_EPICAM_CAPTURE && outSize == EPC_RING_OUTPUT) {
        const auto& q = *static_cast<const epc_capture_request*>(in);
        CHECK(inSize == sizeof(q) && q.Flags == (EPC_RING_PATH | EPC_CAPTURE_RING | EPC_CAPTURE_ISP) && q.Rotate == 90);
        auto& r = *static_cast<epc_receiver_report*>(out);
        r.Version = EPC_VERSION;
        r.FrameValid = r.Quiet = r.Capture = 1;
        r.Camera = q.Sensor;
        r.Ring.Width = 720;
        r.Ring.Height = 1280;
        r.Ring.Count = r.Ring.Requested = q.Frames;
        memset(static_cast<uint8_t*>(out) + EPC_CAPTURE_OUTPUT, 128, EPC_NV12_BYTES);
    } else if (code == IOCTL_EPICAM_CLOCK_CHECK) {
        CHECK(outSize == sizeof(epc_clock_report));
        epc_run_clock_check(&core, &io, static_cast<epc_clock_report*>(out));
    } else if (code == IOCTL_EPICAM_RECEIVER_CHECK) {
        CHECK(outSize == sizeof(epc_receiver_report) && inSize == sizeof(epc_receiver_request));
        epc_run_receiver_check(&core, &io, static_cast<const epc_receiver_request*>(in)->Sensor, static_cast<const epc_receiver_request*>(in)->Mode, &scratch, static_cast<epc_receiver_report*>(out));
    } else if (code == IOCTL_EPICAM_TBU_CHECK) {
        CHECK(outSize == sizeof(epc_tbu_report));
        epc_run_tbu_check(&core, &io, static_cast<epc_tbu_report*>(out));
    } else if (code == IOCTL_EPICAM_CAPTURE) {
        CHECK(inSize == sizeof(epc_capture_request) && outSize == EPC_CAPTURE_OUTPUT);
        FrameBuffer buffer;
        const uint32_t flags = static_cast<const epc_capture_request*>(in)->Flags;
        const epc_dma dma = {buffer.Bytes(), FrameBuffer::kPhysical, (flags & EPC_CAPTURE_SMMU) != 0 ? 1u : 0u};
        g_soc->MmuClksAllowed = (flags & EPC_CAPTURE_TBU_CLKS) != 0;
        g_soc->ArmOnly = (flags & EPC_CAPTURE_ARM) != 0;
        g_soc->DmaTranslated = dma.Translated != 0;
        if (dma.Translated) {
            static_cast<epc_receiver_report*>(out)->Provider = g_mmu.Provider;
            static_cast<epc_receiver_report*>(out)->Mapping = g_mmu.Mapping;
            g_soc->MapBank(true);
        }
        g_soc->DmaHost = buffer.Bytes();
        g_soc->DmaPhysical = FrameBuffer::kPhysical;
        g_soc->DmaSize = EPC_BUFFER_SIZE;
        epc_receiver_report* const report = static_cast<epc_receiver_report*>(out);
        epc_run_capture(&core, &io, static_cast<const epc_capture_request*>(in), &dma, &scratch, report);
        if (report->FrameValid || (report->Flags & EPC_CAPTURE_DRY) != 0) memcpy(static_cast<uint8_t*>(out) + EPC_CAPTURE_HEADER, buffer.Bytes() + 0x20000, EPC_FRAME_MAX);
        g_soc->DmaHost = nullptr;
        if (dma.Translated) g_soc->MapBank(false);
    } else if (code == IOCTL_EPICAM_MMU_CHECK) {
        CHECK(inSize == sizeof(epc_mmu_request) && outSize == sizeof(epc_mmu_report));
        *static_cast<epc_mmu_report*>(out) = g_mmu;
        static_cast<epc_mmu_report*>(out)->Version = EPC_VERSION;
        CHECK(static_cast<const epc_mmu_request*>(in)->Flags == g_mmu.Flags);
    } else {
        CHECK(code == IOCTL_EPICAM_PROBE && inSize == sizeof(epc_probe_request) && outSize == sizeof(epc_probe_report));
        epc_run_probe(&core, &io, static_cast<const epc_probe_request*>(in), static_cast<epc_probe_report*>(out));
    }
    if (g_oldDriver) *static_cast<uint32_t*>(out) = 0x01000001;
    return TRUE;
}

static int Run(std::vector<const char*> arguments)
{
    arguments.insert(arguments.begin(), "epicam");
    printf("\n===== ");
    for (const char* a : arguments) printf("%s ", a);
    printf("\n");
    return epicam_main(static_cast<int>(arguments.size()), const_cast<char**>(arguments.data()));
}

int main()
{
    CHECK(Run({"probe", "rear"}) == 2 && g_opens == 0);
    CHECK(Run({"modes"}) == 0 && g_opens == 0);            // needs no driver
    CHECK(Run({"diag"}) == 1);                              // no driver
    Soc s;
    g_soc = &s;
    CHECK(Run({"diag"}) == 0);
    CHECK(Run({"clock-check"}) == 0);
    CHECK(Run({"probe", "all", "--repeat", "2", "--uw-vaf-gpio71"}) == 0);
    CHECK(s.Cci[0].Starts == 2 && s.Cci[1].Starts == 4 && s.WritesIn(0x0F147000, 0x0F148000) != 0);
    CHECK(Run({"probe", "uw", "--trace"}) == 0);
    s.SensorsPresent = 5;                                   // no wide camera: the others are still tried
    CHECK(Run({"probe", "all"}) == 3 && s.Cci[0].Starts == 3 && s.Cci[1].Starts == 7);
    s.FailGdsc = true;
    CHECK(Run({"clock-check"}) == 3);
    Soc phone;
    phone.Phone();
    g_soc = &phone;
    CHECK(Run({"diag"}) == 0 && Run({"clock-check"}) == 0 && Run({"probe", "all"}) == 0);
    CHECK(Run({"rx-check"}) == 0 && Run({"rx-check", "--trace"}) == 0);
    const std::string base = TempDirectory() + "epicam_tool_test_" + std::to_string(GetCurrentProcessId());
    const std::string rawPath = base + ".raw", bmpPath = base + ".bmp";
    CHECK(Run({"af-cal","all"}) == 0);
    ++phone.Eeprom[0];
    CHECK(Run({"af-cal","wide"}) == 3);
    --phone.Eeprom[0];
    CHECK(Run({"capture", "uw", rawPath.c_str(), "--mode", "0"}) == 0);
    {
        const auto full = ReadAll(rawPath.c_str());
        CHECK(full.size() == 10208u * 6144 && full.back() == (10208u * 6144 - 1) % 251 && remove(rawPath.c_str()) == 0);
    }
    for (const ModeModel& m : kModes) {
        Soc other;
        other.Phone();
        other.Use(m);
        g_soc = &other;
        const char* const names[] = {"front", "wide", "uw"};
        CHECK(Run({"rx-check", names[m.Camera], "--mode", std::to_string(m.Stock).c_str()}) == 0);
    }
    g_soc = &phone;
    const std::string nv = base + ".nv12";
    CHECK(Run({"ring-test","uw","--rotate","90","--raw",rawPath.c_str(),"--nv12",nv.c_str(),"--bmp",bmpPath.c_str()}) == 0);
    CHECK(ReadAll(rawPath.c_str()).size() == 2544u*1536 && ReadAll(nv.c_str()).size() == 1382400);
    const auto preview = ReadAll(bmpPath.c_str());
    CHECK(preview.size() == 54+720*1280*3 && preview[18] == 0xD0 && preview[19] == 2 && preview[23] == 5);
    CHECK(!remove(nv.c_str()) && !remove(rawPath.c_str()) && !remove(bmpPath.c_str()));
    CHECK(Run({"capture", "front", rawPath.c_str(), "--bmp", bmpPath.c_str(), "--skip", "0", "--exposure", "0x100", "--gain", "0x40", "--camnoc-qos", "--enable-tbu"}) == 0);
    const std::vector<uint8_t> rawFile = ReadAll(rawPath.c_str()), bmpFile = ReadAll(bmpPath.c_str());
    CHECK(rawFile.size() == 4976640 && bmpFile.size() == 54 + 2304 * 1728 * 3 && bmpFile[0] == 'B' && bmpFile[1] == 'M');
    for (uint32_t i = 0; i < 4976640; i += 997) CHECK(rawFile[i] == Soc::FrameByte(phone.LastFrame, i));
    remove(bmpPath.c_str());
    CHECK(Run({"capture", "front", rawPath.c_str(), "--bmp", bmpPath.c_str(), "--all-bayer", "--enable-tbu", "--ife0-gdsc", "--vfe-cgc"}) == 0);
    for (const char* name : {"rggb", "bggr", "grbg", "gbrg"}) CHECK(remove((base + "_" + name + ".bmp").c_str()) == 0);
    CHECK(remove(rawPath.c_str()) == 0);
    CHECK(Run({"capture", "front", "Z:\\no\\such\\place.raw", "--enable-tbu"}) == 1);
    CHECK(Run({"tbu-check"}) == 0 && Run({"dma-dry"}) == 0 && Run({"dma-dry", "--enable-tbu", "--trace"}) == 0 && Run({"diag", "--tbu-status"}) == 0);
    CHECK(Run({"mmu-check"}) == 0);
    g_mmu.Flags = EPC_MMU_TEST_MAP;
    g_mmu.Provider.Links = 1;
    strcpy_s(g_mmu.Provider.Link[0], "\\\\?\\ACPI#QCOM0A09");
    g_mmu.Provider.Size = 0x190;
    g_mmu.Provider.RecordCount = 1;
    g_mmu.Provider.Record[0] = {19, 1, 3};
    g_mmu.Mapping.Length = 0x10000;
    g_mmu.Mapping.Step = EPC_M_MAPPED;
    g_mmu.Mapping.After.Bank = 19;
    CHECK(Run({"mmu-check", "--test-map"}) == 0);
    CHECK(Run({"arm-dry", "--use-smmu", "--enable-tbu", "--enable-tbu-clks"}) == 0 && Run({"dma-dry", "--use-smmu"}) == 0 && Run({"arm-dry", "--enable-tbu"}) == 0);
    CHECK(Run({"capture", "front", rawPath.c_str(), "--skip", "0", "--use-smmu", "--enable-tbu", "--enable-tbu-clks", "--ife0-gdsc"}) == 0 && remove(rawPath.c_str()) == 0);
    g_mmu.Mapping.Unwind = {EPC_SMMU_CALL, EPC_M_UNBACK, 0xC0000001};
    g_mmu.Mapping.Kept = 1;
    CHECK(Run({"mmu-check", "--test-map"}) == 3);
    g_mmu.Mapping.Unwind = {};
    g_mmu.Mapping.Result = {EPC_SMMU_CALL, EPC_M_BACK, 0xC0000001};
    CHECK(Run({"mmu-check", "--test-map"}) == 3);
    g_mmu.Provider.Result = {EPC_SMMU_NO_PROVIDER, EPC_M_LINKS, 0xC0000225};
    CHECK(Run({"mmu-check", "--test-map"}) == 3);
    g_mmu.Flags = 0;
    CHECK(Run({"mmu-check"}) == 3);
    phone.StrayAt = 0x10000;                                // the guard is broken: place and bytes are printed, no file
    CHECK(Run({"capture", "front", rawPath.c_str(), "--enable-tbu"}) == 3);
    phone.StrayAt = 0;
    // The other two cameras, once with lines that are filled up
    CHECK(Run({"rx-check", "uw"}) == 0 && Run({"rx-check", "wide", "--trace"}) == 0 && Run({"rx-check", "front"}) == 0);
    for (uint32_t stride : {2540u, 2544u}) {
        phone.Writes.clear();                               // the model takes many writes for a loop without end
        phone.Stride = stride;
        CHECK(Run({"capture", "uw", rawPath.c_str(), "--bmp", bmpPath.c_str(), "--awb", "--enable-tbu", "--exposure", "0x1030", "--gain", "0x20"}) == 0);
        const std::vector<uint8_t> uw = ReadAll(rawPath.c_str()), picture = ReadAll(bmpPath.c_str());
        CHECK(uw.size() == stride * 1536 && picture.size() == 54 + 2032 * 1536 * 3);
        for (uint32_t i = 0; i < 2540 * 1536; i += 997) CHECK(uw[i / 2540 * stride + i % 2540] == Soc::FrameByte(phone.LastFrame, i));
    }
    phone.Stride = 0;
    phone.Writes.clear();
    CHECK(Run({"capture", "wide", rawPath.c_str(), "--enable-tbu"}) == 0 && ReadAll(rawPath.c_str()).size() == 2560 * 1152);
    CHECK(Run({"dma-dry", "wide"}) == 0 && Run({"arm-dry", "uw", "--enable-tbu"}) == 0);
    remove(rawPath.c_str());
    remove(bmpPath.c_str());
    const uint32_t frames = phone.Written;
    CHECK(Run({"capture", "front", rawPath.c_str()}) == 3 && phone.Written == frames);     // no power, no DMA
    phone.FailPhyLink = true;
    CHECK(Run({"rx-check"}) == 3 && Run({"capture", "front", rawPath.c_str()}) == 3);
    FILE* none = nullptr;
    CHECK(fopen_s(&none, rawPath.c_str(), "rb") != 0);      // no frame, no file
    Soc live;
    g_soc = &live;
    live.ForeignClocks();
    live.ForeignRate(0, 0x020E);
    live.Cc[0xC11C] = 1;
    live.Smmu[0x20] = 0x08000040;
    live.Smmu[0x24] = 0x60000040;
    live.Smmu[0x800] = 0x84E00800;
    live.Smmu[0xC00] = 5;
    CHECK(Run({"diag"}) == 0);
    g_oldDriver = true;
    CHECK(Run({"diag"}) == 1);
    printf("tool_test: %d checks\n", g_checks);
    return 0;
}
