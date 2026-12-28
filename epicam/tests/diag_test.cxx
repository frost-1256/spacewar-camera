// SPDX-License-Identifier: MIT
//
// epicam diag: reads only, never behind a closed gate; SMMU decoding.
#include "soc_io.hxx"

static std::unique_ptr<epc_diag> Diag(Soc& s, uint32_t flags = 0)
{
    auto out = std::make_unique<epc_diag>();
    s.WritesForbidden = true;
    const epc_io io = IoOf(s);
    epc_run_diag(&io, flags, out.get());
    CHECK(s.Writes.empty() && out->Version == 0x01000100);
    return out;
}

static void Gates()
{
    Soc off;
    auto d = Diag(off);
    CHECK(d->CamccRead == 0 && off.CamccReads == 0 && off.BlockReads == 0 && d->Cpas.Read == 0 && d->Cci[0].Read == 0 && d->Cci[1].Read == 0);
    CHECK(d->Gcc[0] == 0x80000000 && d->Gcc[1] == 0x80000002 && d->Gcc[2] == 0x80000002 && d->Gcc[3] == 0x80000000);
    CHECK(d->TlmmCtl[0] == 0x881 && d->TlmmIo[3] == 2);

    CHECK(d->Gcc[4] == 0x8000000B && d->Gcc[5] == 1);       // display, to compare with
    CHECK(d->Vote[0] == 0x0022F001 && d->Vote[1] == 0x0022F001 && d->Vote[2] == 0x0022F001 && d->Vote[3] == 0x8022F000);
    CHECK(d->Vote[4] == 0x8022F000);
    const uint32_t clocks[] = {0x80000200, 0x80000300, 0x80000500, 0x80000100, 0x80000400, 0x80000000, 0x80000002};
    const uint32_t where[] = {0x0017D018, 0x0017D01C, 0x0017D02C, 0x0017D014, 0x0017D028, 0x00126018, 0x0012600C};
    for (int i = 0; i < 7; ++i) CHECK(d->MmuClk[i] == clocks[i] && epc_mmu_clk_table[i].Offset == where[i]);
    CHECK(d->NocRcg[0][0] == 0 && d->NocRcg[0][1] == 0x305 && d->NocRcg[1][0] == 0x80000000 && d->NocRcg[1][1] == 0x107);
    // The rule of qcpep7325.sys: any of the bits 31, 30 and 28 means that it does not run.
    CHECK(epc_mmu_clock_on(0x221) && epc_mmu_clock_on(0x20000000) && !epc_mmu_clock_on(0x80000001) && !epc_mmu_clock_on(0x40000001) && !epc_mmu_clock_on(0x10000001));
    CHECK(d->TbuStatusRead == 0 && off.TcuReads == 0);      // only on request
    d = Diag(off, EPC_DIAG_TBU_STATUS);
    CHECK(d->TbuStatusRead == 1 && off.TcuReads == 2 && d->TbuStatus[0] == 0x00010010 && d->TbuStatus[1] == 0x00010018);
    const uint32_t votes[] = {0x0017D050, 0x0017D058, 0x0017D054, 0x0017D078, 0x0017D068};
    for (int i = 0; i < 5; ++i) CHECK(epc_vote_table[i].Offset == votes[i]);
    Soc idle;                                               // the phone: HW_CTL, but not enabled
    idle.Phone();
    d = Diag(idle);
    CHECK(d->CamccRead == 0 && idle.CamccReads == 0 && d->Gcc[0] == 0x8000000A);
    idle.Gcc[4] = 0xB;                                      // enabled: reachable, though CLK_OFF is set
    d = Diag(idle);
    CHECK(d->CamccRead == 1 && d->Gcc[0] == 0x8000000B && d->Camcc[EPC_CAMCC_COUNT - 1] == 0x0022F001 && epc_camcc_table[EPC_CAMCC_COUNT - 1].Offset == 0xA004);

    Soc ahb;                                                // clock on, no power
    ahb.Gcc[4] = 1;
    d = Diag(ahb);
    CHECK(d->CamccRead == 1 && d->Camcc[0] == 0x0022F001 && ahb.BlockReads == 0);

    Soc power;                                              // GDSC on, bus clock of the block off
    power.ForeignClocks();
    d = Diag(power);
    CHECK((d->Camcc[0] & 0x80000001) == 0x80000000 && power.BlockReads == 0);

    for (int cci = 0; cci < 2; ++cci) {
        Soc one;
        one.ForeignClocks();
        one.ForeignRate(0, 0x020E);
        one.ForeignRate(1, 0x021F);
        one.ForeignRate(2, 0x021F);
        one.Cc[0xC11C] = one.Cc[0xC1A0] = 1;
        one.Cc[cci == 0 ? 0xC0F8 : 0xC114] = 1;
        d = Diag(one);
        CHECK(d->Cpas.Read == 1 && d->Cpas.Version[0] == 0x00010605 && d->Cpas.Version[1] == 0x10000000);
        CHECK(d->Cci[cci].Read == 1 && d->Cci[cci].Version[0] == 0x10020008 && d->Cci[1 - cci].Read == 0);
        CHECK(d->Camcc[4] == (0x88800005u) && d->Camcc[5] == 0x3E);
    }
    Soc halted;                                             // enabled, but it does not run
    halted.ForeignClocks();
    halted.Cc[0xC11C] = 1;
    halted.FailBranch = 0xC11C;
    CHECK(Diag(halted)->Cpas.Read == 0 && halted.BlockReads == 0);
    Soc gone;                                               // branches enabled, but the power domain is off
    gone.Gcc[4] = 1;
    gone.Cc[0xC11C] = 1;
    gone.StuckOn = 0xC11C;
    CHECK(Diag(gone)->Cpas.Read == 0);
}

static void Tables()
{
    const uint32_t gpios[] = {20, 35, 43, 49, 50, 64, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 96, 108};
    for (int i = 0; i < EPC_TLMM_COUNT; ++i) CHECK(epc_tlmm_table[i].Gpio == gpios[i]);
    const uint32_t gcc[] = {0x00126004, 0x00126010, 0x0012601C, 0x00126028, 0x00127004, 0x0012701C};
    for (int i = 0; i < 6; ++i) CHECK(epc_gcc_table[i].Offset == gcc[i]);
    CHECK(epc_camcc_table[0].Offset == 0xC194);             // epc_run_diag relies on it
    for (int i = 0; i < 8; ++i) CHECK(epc_stream_table[i] == 0x800u + 0x20 * i && epc_stream_table[8 + i] == 0xC00u + 0x20 * i);
    const uint32_t others[] = {0x2000, 0x2020, 0x2040, 0x2062, 0x2080, 0x20A0, 0x20C0, 0x20E0, 0x2100, 0x2120, 0x2140};
    for (int i = 0; i < 11; ++i) CHECK(epc_stream_table[16 + i] == others[i]);
    // Every register that EpiCam may change is in the snapshot, apart from the divider fields it leaves alone.
    for (uint32_t o = 0; o < 0x10000; o += 4) {
        if (!epc_may_write(EPC_MODE_CLOCK, 0, 0, 0x0AD00000 + o)) continue;
        bool found = false;
        for (const auto& r : epc_camcc_table) found = found || r.Offset == o;
        CHECK(found);
    }
    for (int i = 0; i < EPC_CAMCC_COUNT; ++i) for (int k = 0; k < i; ++k) CHECK(epc_camcc_table[i].Offset != epc_camcc_table[k].Offset);
}

static void Geometry()
{
    epc_smmu_geometry g = epc_smmu_decode(0x7C00FE7F, 0x6000304A);          // 4 KiB, NUMPAGENDXB 6
    CHECK(g.Streams == 0x7F && g.Banks == 0x4A && g.PageSize == 0x1000 && g.PageIndexBits == 6 && g.BankBase == 0x80000);
    g = epc_smmu_decode(0xFF, 0xA0000010);
    CHECK(g.Streams == 128 && g.Banks == 16 && g.PageSize == 0x10000 && g.PageIndexBits == 2 && g.BankBase == 0x80000);
    g = epc_smmu_decode(0x80, 0x700000FF);
    CHECK(g.Streams == 128 && g.Banks == 255 && g.PageIndexBits == 7 && g.BankBase == 0x100000);

    CHECK(epc_smr_matches(0x84E00800, 0, 0, 0x800) && epc_smr_matches(0x84E00800, 0, 0, 0xCE0) && !epc_smr_matches(0x84E00800, 0, 0, 0x900));
    CHECK(!epc_smr_matches(0x04E00800, 0, 0, 0x800));       // not valid
    CHECK(epc_smr_matches(0x80000820, 0, 0, 0x820) && !epc_smr_matches(0x80000820, 0, 0, 0x800));
    CHECK(epc_smr_matches(0x80200820, 0, 0, 0x800));        // a masked bit of the ID does not count
    CHECK(epc_smr_matches(0xFFFF0000, 0, 0, 0x5234));       // the valid bit is no mask bit
    CHECK(epc_smr_matches(0x00008800, 0x400, 1, 0x8800) && !epc_smr_matches(0x80008800, 0, 1, 0x8800) && !epc_smr_matches(0x00008800, 0x400, 1, 0x0800));
    CHECK(epc_smr_matches(0x80000800, 0x400, 1, 0x8800));
}

static void SetUpSmmu(Soc& s, uint32_t cr0 = 0x00200402)
{
    s.Smmu[0] = cr0;
    s.Smmu[0x20] = 0x7C00FE00 | 0x60;
    s.Smmu[0x24] = 0x6000304A;
    for (uint32_t i = 2; i < 8; ++i) s.Smmu[0x20 + 4 * i] = 0x1000 + i;
    s.Smmu[0x48] = 0x2;
    for (uint32_t i = 0; i < 3; ++i) s.Smmu[0x50 + 4 * i] = 0x50 + i;
    s.Smmu[0x800 + 4 * 0x60] = 0x84E00800;                  // beyond NUMSMRG: not a register that counts
}

static void Stages()
{
    const struct { uint32_t Cbar, Sctlr, Stage; } cases[] = {
        {0x00000000, 1, EPC_STAGE2_ACTIVE}, {0x00000000, 0, EPC_STAGE2_DISABLED_BYPASS}, {0x00010000, 1, EPC_STAGE1_ACTIVE},
        {0xFF01F3FF, 0x01B3E316, EPC_STAGE1_DISABLED_BYPASS}, {0x00020000, 1, EPC_STAGE2_FAULT}, {0x00020000, 0, EPC_STAGE2_FAULT},
        {0x00030000, 1, EPC_STAGE1_ACTIVE_NESTED}, {0x00030000, 0, EPC_STAGE1_DISABLED_NESTED},
    };
    for (const auto& c : cases) {
        CHECK(epc_bank_stage(c.Cbar, c.Sctlr) == c.Stage);
        Soc s;
        s.Phone();
        s.Smmu[0x104C] = c.Cbar;
        s.Smmu[0x93000] = c.Sctlr;
        const auto d = Diag(s);
        CHECK(d->Smmu.Verdict == EPC_DMA_TRANSLATE && d->Smmu.VerdictBank == 19 && d->Smmu.VerdictStage == c.Stage && d->Smmu.Stream[15].Stage == c.Stage);
        CHECK(d->Smmu.Stream[0].Index == 19 && d->Smmu.Stream[0].Cbar == c.Cbar && d->Smmu.Stream[0].Cba2r == 1 && d->Smmu.Stream[0].Fsr == 0x400);
        CHECK(d->Smmu.StreamCount == 75 && d->Smmu.BankCount == 61 && d->Smmu.BankBase == 0x80000);
    }
    Soc large;                                              // second page behind 64 KiB
    large.Phone();
    large.Smmu[0x24] = 0xA000003D;
    large.Smmu[0xC00 + 4 * 19] = 2;
    large.Smmu[0x10008] = 0x00010000;
    large.Smmu[0x10808] = 0x55;
    large.Smmu[0xA0000] = 1;
    const auto d = Diag(large);
    CHECK(d->Smmu.VerdictStage == EPC_STAGE1_ACTIVE && d->Smmu.Stream[0].Cba2r == 0x55);
}

static void Verdicts()
{
    Soc bypass;
    SetUpSmmu(bypass);
    bypass.Smmu[0x800 + 4 * 5] = 0x84E00800;
    bypass.Smmu[0xC00 + 4 * 5] = 0x00010000;
    bypass.Smmu[0x800 + 4 * 9] = 0x80002062;
    bypass.Smmu[0xC00 + 4 * 9] = 0x00020000;
    auto d = Diag(bypass);
    const epc_smmu* m = &d->Smmu;
    CHECK(m->Readable && m->StreamCount == 0x60 && m->BankCount == 0x4A && m->BankBase == 0x80000 && m->ValidCount == 2 && m->Usfcfg == 1 && m->Gfsr == 2);
    for (uint32_t i = 2; i < 8; ++i) CHECK(m->Idr[i] == 0x1000 + i);
    for (uint32_t i = 0; i < 3; ++i) CHECK(m->Gfsynr[i] == 0x50 + i);
    CHECK(m->Verdict == EPC_DMA_BYPASS);
    for (int i = 0; i < 16; ++i) CHECK(m->Stream[i].Matches == 1 && m->Stream[i].Index == 5 && m->Stream[i].Type == EPC_BYPASS && m->Stream[i].BankRead == 0 && m->Stream[i].Sid == epc_stream_table[i]);
    CHECK(m->Stream[16].Type == EPC_UNMAPPED && m->Stream[16].Matches == 0 && m->Stream[19].Type == EPC_FAULT && m->Stream[19].Index == 9);

    Soc translate;
    SetUpSmmu(translate);
    translate.Smmu[0x800] = 0x80E00800;                     // two groups, one bank
    translate.Smmu[0x804] = 0x80E00C00;
    translate.Smmu[0xC00] = translate.Smmu[0xC04] = 0x0000000B;
    translate.Smmu[0x8B000] = 0x1007; translate.Smmu[0x8B020] = 0x89ABC000; translate.Smmu[0x8B024] = 0x00120001;
    translate.Smmu[0x8B030] = 0x3520; translate.Smmu[0x8B058] = 0x402;
    d = Diag(translate);
    m = &d->Smmu;
    CHECK(m->Verdict == EPC_DMA_TRANSLATE && m->VerdictBank == 11);
    CHECK(m->Stream[15].BankRead && m->Stream[15].Index == 1 && m->Stream[15].Sctlr == 0x1007 && m->Stream[15].Ttbr0Low == 0x89ABC000 && m->Stream[15].Ttbr0High == 0x00120001 && m->Stream[15].Tcr == 0x3520 && m->Stream[15].Fsr == 0x402);
    translate.Smmu[0xC04] = 0x0000000C;                     // two banks
    CHECK(Diag(translate)->Smmu.Verdict == EPC_DMA_MIXED);
    translate.Smmu[0xC04] = 0x00010000;                     // two kinds
    CHECK(Diag(translate)->Smmu.Verdict == EPC_DMA_MIXED);
    translate.Smmu[0xC04] = 0x0000000B;
    translate.Smmu[0x808] = 0x80000C40;                     // two matches
    translate.Smmu[0xC08] = 0x00000001;
    d = Diag(translate);
    CHECK(d->Smmu.Verdict == EPC_DMA_MIXED && d->Smmu.Stream[10].Matches == 2 && d->Smmu.Stream[10].Index == 1);

    for (uint32_t bank : {0x4Au, 0xFFu}) {                  // no such bank: not read
        Soc wrong;
        SetUpSmmu(wrong);
        wrong.Smmu[0x800] = 0x84E00800;
        wrong.Smmu[0xC00] = bank;
        d = Diag(wrong);
        CHECK(d->Smmu.Stream[0].BankRead == 0 && d->Smmu.VerdictStage == EPC_STAGE_UNKNOWN);
        for (uint32_t o : wrong.SmmuReads) CHECK(o < 0x1000);
    }
    Soc edge;                                               // the bank would lie behind the window
    SetUpSmmu(edge);
    edge.Smmu[0x24] = 0x700000FF;
    edge.Smmu[0x800] = 0x84E00800;
    CHECK(Diag(edge)->Smmu.Stream[0].BankRead == 0);

    for (uint32_t usf = 0; usf < 2; ++usf) {
        Soc none;
        SetUpSmmu(none, usf << 10);
        d = Diag(none);
        CHECK(d->Smmu.Verdict == EPC_DMA_UNMAPPED && d->Smmu.Usfcfg == usf && d->Smmu.ValidCount == 0);
    }
    Soc fault;
    SetUpSmmu(fault);
    fault.Smmu[0x800] = 0x84E00800;
    fault.Smmu[0xC00] = 0x00020000;
    CHECK(Diag(fault)->Smmu.Verdict == EPC_DMA_FAULT);
    fault.Smmu[0xC00] = 0x00030000;
    CHECK(Diag(fault)->Smmu.Verdict == EPC_DMA_UNKNOWN);
    fault.Smmu[0] |= 1;
    CHECK(Diag(fault)->Smmu.Verdict == EPC_DMA_SMMU_OFF);

    Soc extended;
    SetUpSmmu(extended, 0x8);
    extended.Smmu[0x800] = 0x04E00800;
    extended.Smmu[0xC00] = 0x00010400;
    extended.Smmu[0x804] = 0x80000800;                      // looks valid only in the old format
    d = Diag(extended);
    CHECK(d->Smmu.Verdict == EPC_DMA_BYPASS && d->Smmu.Extended == 1 && d->Smmu.ValidCount == 1);

    for (int k = 0; k < 3; ++k) {
        Soc dead;
        SetUpSmmu(dead);
        dead.Smmu[k == 2 ? 0x24 : 0x20] = k == 0 ? 0u : 0xFFFFFFFF;
        d = Diag(dead);
        CHECK(d->Smmu.Readable == 0 && d->Smmu.Verdict == EPC_DMA_UNKNOWN);
        for (uint32_t o : dead.SmmuReads) CHECK(o < 0x800);
    }
}

int main()
{
    Gates();
    Tables();
    Geometry();
    Stages();
    Verdicts();
    printf("diag_test: %d checks\n", g_checks);
    return 0;
}
