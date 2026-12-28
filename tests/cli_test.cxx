// SPDX-License-Identifier: MIT
//
// Arguments and texts of epiflash.exe.
#include <windows.h>
#include <winioctl.h>
#include "check.hxx"
#include "../src/epiflash_ioctl.h"
#include "../src/core/flash_hw.hxx"
#include "../src/cli/cli_logic.hxx"
#include <vector>
using namespace epi::flash::cli;

static Request P(std::vector<const char*> args) { return Parse(static_cast<int>(args.size()), args.data()); }
static bool Bad(std::vector<const char*> args) { return P(args).What == Verb::Usage; }

int main()
{
    CHECK(P({"probe"}).What == Verb::Probe && P({"status"}).What == Verb::Status && P({"off"}).What == Verb::Off);
    CHECK(P({"torch", "off"}).What == Verb::Off && P({"torch", "0"}).What == Verb::Off);
    Request r = P({"torch", "300"});
    CHECK(r.What == Verb::Torch && r.Ma == 300);
    CHECK(P({"torch", "1"}).Ma == 1);
    r = P({"flash", "100"});
    CHECK(r.What == Verb::Flash && r.Ma == 100 && r.Ms == 100);
    r = P({"flash", "1000", "500"});
    CHECK(r.What == Verb::Flash && r.Ma == 1000 && r.Ms == 500 && P({"flash", "200", "10"}).Ms == 10);

    CHECK(Bad({}) && Bad({"PROBE"}) && Bad({""}) && Bad({"probe", "x"}) && Bad({"off", "now"}) && Bad({"status", "1"}));
    CHECK(Bad({"torch"}) && Bad({"torch", "301"}) && Bad({"torch", "-1"}) && Bad({"torch", "30mA"}) && Bad({"torch", "50", "50"}) && Bad({"torch", ""}) && Bad({"torch", "on"}));
    CHECK(Bad({"torch", "4294967297"}) && Bad({"torch", "off", "x"}));
    CHECK(Bad({"flash"}) && Bad({"flash", "99"}) && Bad({"flash", "1001"}) && Bad({"flash", "500", "9"}) && Bad({"flash", "500", "501"}) && Bad({"flash", "500", "100", "1"}));
    CHECK(Bad({"flash", "off"}) && Bad({"flash", "0"}) && Bad({"flash", "500", "x"}));

    CHECK(strcmp(Verdict(0), "SAFE_TO_DRIVE") == 0);
    unsigned all = 0;
    for (const BitText& t : kBlockTexts) {                  // every reason has a text
        CHECK((all & t.Bit) == 0 && strcmp(Verdict(t.Bit), "BLOCKED") == 0);
        all |= t.Bit;
    }
    CHECK(all == 0x3FF);
    all = 0;
    for (const BitText& t : kFaultTexts) {
        CHECK((all & t.Bit) == 0);
        all |= t.Bit;
    }
    CHECK(all == epi::flash::kFaultMask);
    CHECK(strcmp(ErrorText(static_cast<unsigned>(epi::flash::HwError::Killed)), "stopped by the watchdog") == 0 && strcmp(ErrorText(11), "?") == 0);
    CHECK(strcmp(ErrorText(static_cast<unsigned>(epi::flash::HwError::Gate)), "the write gate is closed") == 0);
    CHECK(strcmp(BusText(static_cast<unsigned>(epi::flash::SpmiStatus::BadStatus)), "bad status") == 0 && strcmp(BusText(9), "?") == 0);
    CHECK(strcmp(ModeText(1), "TORCH") == 0 && strcmp(ModeText(2), "FLASH") == 0 && strcmp(ModeText(0), "off") == 0);

    CHECK(ChannelTenthMa(0, 29, 0x0F) == 1500 && ChannelTenthMa(2, 0x80 | 39, 0x0B) == 5000 && ChannelTenthMa(3, 0, 0x08) == 50);
    for (unsigned c = 0; c < 4; ++c) CHECK(HasLed(c) == epi::flash::HasLed(c));
    CHECK(TimerMs(0x7F) == 0 && TimerMs(0x80) == 10 && TimerMs(0xFF) == 1280 && TimerMs(0xB6) == 550);
    unsigned char regs[256];
    for (unsigned i = 0; i < 256; ++i) regs[i] = static_cast<unsigned char>(i);
    char line[64];
    FormatRow(regs, ~0u, 15, line);
    CHECK(strcmp(line, "F0: F0 F1 F2 F3 F4 F5 F6 F7 F8 F9 FA FB FC FD FE FF") == 0);
    FormatRow(regs, 0x4, 1, line);
    CHECK(strcmp(line, "10: 10 11 12 13 14 15 16 17 -- -- -- -- -- -- -- --") == 0);
    CHECK(sizeof(EPIFLASH_PROBE_RESULT) == sizeof(EPIFLASH_STATUS) + 4 + 256 && sizeof(EPIFLASH_STATUS) % 4 == 0);
    std::printf("cli_test: %d checks\n", g_checks);
}
