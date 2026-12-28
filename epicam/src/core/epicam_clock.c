// SPDX-License-Identifier: MIT
//
// GCC and CAMCC: gates, Titan GDSC, PLL0 (Lucid), PLL2 (Zonda), RCGs, branches. What already runs is used as it is
// and never reconfigured. An owner bit is set before the first write, so that a teardown also covers a failed step.
#include "epicam_internal.h"

#define GATE_TIMEOUT_US     20000u
#define GCC_SETTLE_US       50u
#define XO_LOOK_US          2000u
#define GATE_OFF_US         1000u
#define GDSC_TIMEOUT_US     50000u
#define PLL_LOCK_US         500u
#define RCG_TIMEOUT_US      500u
#define GCC_VOTE_US         2000u

int epc_branch_running(uint32_t cbcr) { return (cbcr & (EPC_CLK_ENABLE | EPC_CLK_OFF)) == EPC_CLK_ENABLE; }

// ---------------------------------------------------------------------------------------
// Gates
// ---------------------------------------------------------------------------------------
static int gate_on(struct epc_core* core, uint32_t address, uint32_t* owned, uint32_t owner, uint32_t noPoll, uint32_t* last)
{
    *last = epc_read(core, address);
    if (epc_branch_running(*last)) return 1;
    if (!(*last & EPC_CLK_ENABLE)) {
        *owned |= owner;
        epc_update(core, address, EPC_CLK_ENABLE, EPC_CLK_ENABLE);
    }
    if (noPoll) {
        epc_delay(core, 10);
        *last = epc_read(core, address);
        return 1;
    }
    return epc_poll(core, address, EPC_CLK_OFF, 0, GATE_TIMEOUT_US, last);
}

static void gate_off(struct epc_core* core, uint32_t address, uint32_t* owned, uint32_t owner, uint32_t noPoll)
{
    uint32_t last;
    if (!(*owned & owner)) return;
    epc_update(core, address, EPC_CLK_ENABLE, 0);
    *owned &= ~owner;
    if (noPoll) epc_delay(core, 10);
    else if (!epc_poll(core, address, EPC_CLK_OFF, EPC_CLK_OFF, GATE_OFF_US, &last)) (void)epc_fail(core, EPC_BRANCH_TIMEOUT, address, last);
}

int epc_branch_used(uint32_t sensor, uint32_t index)
{
    const struct epc_receiver_info* info = &epc_receiver_table[sensor];
    if (index != EPC_BR_PHYTIMER && index != EPC_BR_CSIPHY0 && index < EPC_BR_PHYTIMER2) return 1;
    return index == info->PhytimerBranch || index == info->PhyBranch;
}

int epc_rcg_used(uint32_t sensor, uint32_t index)
{
    return (index != EPC_RCG_PHYTIMER && index < EPC_RCG_PHYTIMER2) || index == epc_receiver_table[sensor].PhytimerRcg;
}

int epc_branch_on(struct epc_core* core, uint32_t index)
{
    const struct epc_branch* branch = &epc_branch_table[index];
    uint32_t last;
    epc_step_note(core, EPC_S_BRANCH, index);
    if (!gate_on(core, EPC_CC(branch->Offset), &core->OwnedBranch, 1u << index, branch->NoPoll, &last))
        return epc_fail(core, EPC_BRANCH_TIMEOUT, EPC_CC(branch->Offset), last);
    return EPC_OK;
}

void epc_branch_off(struct epc_core* core, uint32_t index)
{
    gate_off(core, EPC_CC(epc_branch_table[index].Offset), &core->OwnedBranch, 1u << index, epc_branch_table[index].NoPoll);
}

// ---------------------------------------------------------------------------------------
// GDSCs (gdsc-regulator.c). All other bits stay as they are. The ones of the translation units are votes of their own for
// Windows: others may keep them on, so their state after a switch off says nothing (no-status-check-on-disable).
// ---------------------------------------------------------------------------------------
struct gdsc { uint32_t Address, Owner, TimeoutUs, Vote; };
static const struct gdsc titan = {EPC_CC(EPC_CC_GDSC), EPC_OWN_GDSC, GDSC_TIMEOUT_US, 0};
static const struct gdsc ife0 = {EPC_CC(EPC_CC_IFE0_GDSC), EPC_OWN_IFE0, 500, 0};
static const struct gdsc tbu[2] = {{EPC_VOTE_HF0, EPC_OWN_TBU_HF0, 500, 1}, {EPC_VOTE_HF1, EPC_OWN_TBU_HF1, 500, 1}};

int epc_power_on(uint32_t gdsc) { return (gdsc & EPC_GDSC_PWR_ON) != 0 && gdsc != 0xFFFFFFFF; }

static int gdsc_on(struct epc_core* core, const struct gdsc* g)
{
    uint32_t value;
    epc_step_note(core, EPC_S_GDSC_UP, g->Address);
    value = epc_read(core, g->Address);
    if (value == 0xFFFFFFFF) return epc_fail(core, EPC_BLOCK_SILENT, g->Address, value);
    if ((value & EPC_GDSC_HW_CONTROL) != 0) {           // hardware switches it, software must not
        if ((value & EPC_GDSC_PWR_ON) != 0) return EPC_OK;
        return epc_fail(core, EPC_POWER_PREREQ_FAILED, g->Address, value);
    }
    if ((value & EPC_GDSC_SW_COLLAPSE) != 0) {
        core->Owned |= g->Owner;
        epc_write(core, g->Address, value & ~EPC_GDSC_SW_COLLAPSE);
        (void)epc_peek(core, g->Address);
        epc_delay(core, 1);
    }
    if (!epc_poll(core, g->Address, EPC_GDSC_PWR_ON, EPC_GDSC_PWR_ON, g->TimeoutUs, &value))
        return epc_fail(core, EPC_POWER_PREREQ_FAILED, g->Address, value);
    epc_delay(core, 2);                                 // clocks and memories behind it
    return EPC_OK;
}

static void gdsc_off(struct epc_core* core, const struct gdsc* g)
{
    uint32_t last;
    if (!(core->Owned & g->Owner)) return;
    epc_delay(core, 1);
    epc_update(core, g->Address, EPC_GDSC_SW_COLLAPSE, EPC_GDSC_SW_COLLAPSE);
    core->Owned &= ~g->Owner;
    (void)epc_peek(core, g->Address);
    epc_delay(core, 1);
    if (g->Vote) epc_delay(core, 100);
    else if (!epc_poll(core, g->Address, EPC_GDSC_PWR_ON, 0, GDSC_TIMEOUT_US, &last)) (void)epc_fail(core, EPC_POWER_PREREQ_FAILED, g->Address, last);
}

int epc_ife0_on(struct epc_core* core) { return gdsc_on(core, &ife0); }

int epc_tbu_on(struct epc_core* core)
{
    const int status = gdsc_on(core, &tbu[0]);
    return status == EPC_OK ? gdsc_on(core, &tbu[1]) : status;
}

void epc_tbu_off(struct epc_core* core)
{
    gdsc_off(core, &tbu[1]);
    gdsc_off(core, &tbu[0]);
}

// ---------------------------------------------------------------------------------------
// Clocks of the translation units (BRANCH_HALT_VOTED in gcc-yupik.c). The vote is shared with the other drivers on this
// processor. One that is there already belongs to them and stays.
// ---------------------------------------------------------------------------------------
int epc_mmu_clock_on(uint32_t cbcr) { return (cbcr & EPC_MMU_CLK_NOT_ON) == 0; }

int epc_mmu_clocks_on(struct epc_core* core)
{
    uint32_t i;
    for (i = 0; i < EPC_MMU_CLK_VOTES; ++i) {
        const uint32_t address = epc_mmu_clk_table[i].Offset;
        uint32_t value = epc_read(core, address);
        if (value == 0xFFFFFFFF) return epc_fail(core, EPC_BLOCK_SILENT, address, value);
        if (!(value & EPC_CLK_ENABLE)) {
            core->Owned |= EPC_OWN_MMU_CLK << i;
            epc_write(core, address, value | EPC_CLK_ENABLE);
        }
        if (!epc_poll(core, address, EPC_MMU_CLK_NOT_ON, 0, GCC_VOTE_US, &value)) return epc_fail(core, EPC_MMU_CLOCK_OFF, address, value);
    }
    return EPC_OK;
}

void epc_mmu_clocks_off(struct epc_core* core)
{
    uint32_t i;
    for (i = EPC_MMU_CLK_VOTES; i-- > 0;) {
        if (!(core->Owned & EPC_OWN_MMU_CLK << i)) continue;
        epc_update(core, epc_mmu_clk_table[i].Offset, EPC_CLK_ENABLE, 0);           // others may keep it running
        core->Owned &= ~(EPC_OWN_MMU_CLK << i);
    }
}

// ---------------------------------------------------------------------------------------
// PLLs (clk-alpha-pll.c)
// ---------------------------------------------------------------------------------------
struct pll_value { uint32_t Offset, Value; };
struct pll {
    uint32_t Base, Owner, Opmode, Alpha, Outputs;
    uint32_t L, AlphaValue, UserMask, User;             // what a running PLL must have
    uint32_t ConfigCount;
    struct pll_value Config[8];
};
// 1200 MHz, EVEN 600 MHz, ODD 400 MHz
static const struct pll pll0 = {
    EPC_CC(EPC_CC_PLL0), EPC_OWN_PLL0, EPC_LUCID_OPMODE, EPC_LUCID_ALPHA, 0x7, 0x3E, 0x8000, 0xFF07, 0x3107, 8,
    {{EPC_PLL_L, 0x3E}, {EPC_LUCID_CAL_L, 0x44}, {EPC_LUCID_ALPHA, 0x8000}, {EPC_LUCID_CONFIG, 0x20485699}, {EPC_LUCID_CONFIG_U, 0x2261},
     {EPC_LUCID_CONFIG_U1, 0x329A299C}, {EPC_PLL_USER, 0x3101}, {EPC_LUCID_USER_U, 0x805}},
};
// 1440 MHz
static const struct pll pll2 = {
    EPC_CC(EPC_CC_PLL2), EPC_OWN_PLL2, EPC_ZONDA_OPMODE, EPC_ZONDA_ALPHA, 0xF, 0x4B, 0, 0xF, 0xF, 6,
    {{EPC_PLL_L, 0x4B}, {EPC_ZONDA_ALPHA, 0}, {EPC_ZONDA_CONFIG, 0x08200800}, {EPC_ZONDA_CONFIG_U, 0x05022011}, {EPC_ZONDA_CONFIG_U1, 0x08000000},
     {EPC_PLL_USER, 0x301}, {0, 0}, {0, 0}},
};

static void pll_mode(struct epc_core* core, const struct pll* pll, uint32_t mask, uint32_t value)
{
    epc_update(core, pll->Base + EPC_PLL_MODE, mask, value);
}

static uint32_t pll_lock_bit(struct epc_core* core, const struct pll* pll)
{
    if (pll == &pll2 && (epc_peek(core, pll->Base + EPC_ZONDA_TEST) & EPC_PLL_STAY_IN_CFA) != 0) return EPC_PLL_FREQ_LOCK;
    return EPC_PLL_LOCK_DET;
}

// 1: runs and can be used as it is. 0: off. -1: runs in a way that EpiCam must not touch.
static int pll_inspect(struct epc_core* core, const struct pll* pll)
{
    const uint32_t mode = epc_read(core, pll->Base + EPC_PLL_MODE), opmode = epc_read(core, pll->Base + pll->Opmode);
    const uint32_t lock = pll_lock_bit(core, pll);
    if ((mode & EPC_PLL_VOTE_FSM) != 0) {               // others vote for it, in a register that is not known
        if (!(mode & EPC_PLL_ACTIVE)) return -1;
    } else {
        const int locked = (mode & lock) != 0, output = (mode & EPC_PLL_OUTCTRL) != 0;
        if (!(opmode & 1) || (!locked && !output)) return 0;
        if (!locked || !output) return -1;
    }
    if ((epc_read(core, pll->Base + EPC_PLL_L) & 0xFFFF) != pll->L) return -1;
    if (epc_read(core, pll->Base + pll->Alpha) != pll->AlphaValue) return -1;
    if ((epc_read(core, pll->Base + EPC_PLL_USER) & pll->UserMask) != pll->User) return -1;
    return 1;
}

static void pll_configure(struct epc_core* core, const struct pll* pll)
{
    uint32_t i;
    for (i = 0; i < pll->ConfigCount; ++i) epc_write(core, pll->Base + pll->Config[i].Offset, pll->Config[i].Value);
    if (pll == &pll0) pll_mode(core, pll, EPC_PLL_UPDATE_BYPASS, EPC_PLL_UPDATE_BYPASS);
    else pll_mode(core, pll, EPC_PLL_BYPASSNL, 0);
    pll_mode(core, pll, EPC_PLL_OUTCTRL, 0);
    epc_write(core, pll->Base + pll->Opmode, 0);
    (void)epc_peek(core, pll->Base + pll->Opmode);      // it has to be off before the reset ends
    pll_mode(core, pll, EPC_PLL_RESET_N, EPC_PLL_RESET_N);
}

static int pll_enable(struct epc_core* core, const struct pll* pll)
{
    uint32_t lock, last;
    if (pll == &pll2) {
        pll_mode(core, pll, EPC_PLL_BYPASSNL, EPC_PLL_BYPASSNL);
        (void)epc_peek(core, pll->Base + EPC_PLL_MODE);
        epc_delay(core, 1);                             // needed between the end of the bypass and the end of the reset
        pll_mode(core, pll, EPC_PLL_RESET_N, EPC_PLL_RESET_N);
    }
    epc_write(core, pll->Base + pll->Opmode, 1);
    lock = pll_lock_bit(core, pll);
    if (!epc_poll(core, pll->Base + EPC_PLL_MODE, lock, lock, PLL_LOCK_US, &last))
        return epc_fail(core, EPC_PLL_LOCK_TIMEOUT, pll->Base + EPC_PLL_MODE, last);
    epc_update(core, pll->Base + EPC_PLL_USER, pll->Outputs, pll->Outputs);
    pll_mode(core, pll, EPC_PLL_OUTCTRL, EPC_PLL_OUTCTRL);
    (void)epc_peek(core, pll->Base + EPC_PLL_MODE);
    return EPC_OK;
}

static void pll_disable(struct epc_core* core, const struct pll* pll)
{
    pll_mode(core, pll, EPC_PLL_OUTCTRL, 0);
    epc_update(core, pll->Base + EPC_PLL_USER, pll->Outputs, 0);
    if (pll == &pll2) pll_mode(core, pll, EPC_PLL_RESET_N | EPC_PLL_BYPASSNL, 0);
    epc_write(core, pll->Base + pll->Opmode, 0);
    if (pll == &pll0) pll_mode(core, pll, EPC_PLL_RESET_N, EPC_PLL_RESET_N);
}

static int pll_on(struct epc_core* core, const struct pll* pll)
{
    const int state = pll_inspect(core, pll);
    int status;
    if (state < 0) return epc_fail(core, EPC_PLL_FOREIGN, pll->Base, epc_peek(core, pll->Base + EPC_PLL_MODE));
    epc_step_note(core, state > 0 ? EPC_S_PLL_KEPT : pll == &pll0 ? EPC_S_PLL0_UP : EPC_S_PLL2_UP, pll->Base);
    if (state > 0) return EPC_OK;
    core->Owned |= pll->Owner;
    pll_configure(core, pll);
    if (pll == &pll0 && !(epc_read(core, pll->Base + EPC_PLL_MODE) & EPC_PLL_PCAL_DONE)) {
        // The first run after the reset calibrates (alpha_pll_lucid_prepare).
        status = pll_enable(core, pll);
        if (status != EPC_OK) return status;
        pll_disable(core, pll);
    }
    return pll_enable(core, pll);
}

static void pll_off(struct epc_core* core, const struct pll* pll)
{
    if (!(core->Owned & pll->Owner)) return;
    pll_disable(core, pll);
    core->Owned &= ~pll->Owner;
}

// ---------------------------------------------------------------------------------------
// RCGs (clk-rcg2.c)
// ---------------------------------------------------------------------------------------
struct epc_rcg_values epc_rcg_encode(const struct epc_rcg* rcg)
{
    struct epc_rcg_values v = {0, 0, 0, 0};
    v.Cfg = rcg->Hid | rcg->Source << 8;
    if (rcg->N != 0) {
        const uint32_t notM = rcg->N - rcg->M;
        uint32_t d = rcg->N;                            // half of the period: 2 * D = N, within M .. 2 * (N - M)
        if (d > 2 * notM) d = 2 * notM;
        if (d < rcg->M) d = rcg->M;
        if (rcg->M != rcg->N) v.Cfg |= EPC_RCG_DUAL_EDGE;
        v.M = rcg->M & 0xFF;
        v.N = ~notM & 0xFF;
        v.D = ~d & 0xFF;
    }
    return v;
}

static int rcg_load(struct epc_core* core, uint32_t base, const struct epc_rcg_values* v, int fraction)
{
    const uint32_t forced = epc_peek(core, base) & EPC_RCG_ROOT_EN;
    uint32_t last;
    int done;
    if (!forced) epc_update(core, base, EPC_RCG_ROOT_EN, EPC_RCG_ROOT_EN);
    (void)epc_poll(core, base, EPC_RCG_ROOT_OFF, 0, RCG_TIMEOUT_US, &last);     // like Linux: only the update decides
    if (fraction) {
        epc_update(core, base + EPC_RCG_M, 0xFF, v->M);
        epc_update(core, base + EPC_RCG_N, 0xFF, v->N);
        epc_update(core, base + EPC_RCG_D, 0xFF, v->D);
    }
    epc_update(core, base + EPC_RCG_CFG, EPC_RCG_CFG_MASK, v->Cfg);
    epc_update(core, base, EPC_RCG_UPDATE, EPC_RCG_UPDATE);
    done = epc_poll(core, base, EPC_RCG_UPDATE, 0, RCG_TIMEOUT_US, &last);
    if (!forced) epc_update(core, base, EPC_RCG_ROOT_EN, 0);
    return done ? EPC_OK : epc_fail(core, EPC_RCG_TIMEOUT, base, last);
}

// The rate that the mode needs. number: for the trace
static const struct epc_rcg* rcg_of(const struct epc_core* core, uint32_t index, uint32_t* number)
{
    uint32_t i;
    *number = index;
    for (i = 0; i < EPC_FAST_RCG_COUNT; ++i) {
        if (epc_fast_rcg_table[i].Index != index || core->Mode == EPC_MODE_CLOCK || !epc_profile_fast(core->Profile)) continue;
        if (index == EPC_RCG_CAMNOC && !(core->Flags & EPC_CAPTURE_AXI400)) continue;
        *number = EPC_RCG_COUNT + i;
        return &epc_fast_rcg_table[i].Rcg;
    }
    return &epc_rcg_table[index];
}

static int rcg_on(struct epc_core* core, uint32_t index)
{
    uint32_t number;
    const struct epc_rcg* rcg = rcg_of(core, index, &number);
    const uint32_t base = EPC_CC(rcg->Offset);
    const struct epc_rcg_values want = epc_rcg_encode(rcg);
    struct epc_rcg_values* saved = &core->SavedRcg[index];
    uint32_t i, running = 0;
    int same;
    epc_step_note(core, EPC_S_RCG, number);
    // Whoever switched it on: a clock that is not off is in use.
    for (i = 0; i < EPC_BR_COUNT; ++i)
        if (epc_branch_table[i].Rcg == index && !(epc_peek(core, EPC_CC(epc_branch_table[i].Offset)) & EPC_CLK_OFF)) running = 1;
    saved->Cfg = epc_read(core, base + EPC_RCG_CFG);
    same = (saved->Cfg & EPC_RCG_CFG_MASK) == want.Cfg && !(epc_peek(core, base) & EPC_RCG_DIRTY);
    if (rcg->N != 0) {
        saved->M = epc_read(core, base + EPC_RCG_M);
        saved->N = epc_read(core, base + EPC_RCG_N);
        saved->D = epc_read(core, base + EPC_RCG_D);
        same = same && (saved->M & 0xFF) == want.M && (saved->N & 0xFF) == want.N && (saved->D & 0xFF) == want.D;
    }
    if (same) return EPC_OK;
    if (running) {
        if (index == EPC_RCG_SLOW_AHB) return EPC_OK;   // any rate will do for the bus
        return epc_fail(core, EPC_CLOCK_BUSY, base, saved->Cfg);
    }
    core->OwnedRcg |= 1u << index;
    return rcg_load(core, base, &want, rcg->N != 0);
}

// Back to what it was if that used the crystal, otherwise to the crystal: the other source may be off.
static void rcg_off(struct epc_core* core, uint32_t index)
{
    const struct epc_rcg* rcg = &epc_rcg_table[index];
    const struct epc_rcg_values xo = {EPC_RCG_CFG_XO, 0, 0, 0};
    const struct epc_rcg_values* saved = &core->SavedRcg[index];
    if (!(core->OwnedRcg & 1u << index)) return;
    core->OwnedRcg &= ~(1u << index);
    if ((saved->Cfg & EPC_RCG_SRC_MASK) == 0) (void)rcg_load(core, EPC_CC(rcg->Offset), saved, rcg->N != 0);
    else (void)rcg_load(core, EPC_CC(rcg->Offset), &xo, 0);
}

// ---------------------------------------------------------------------------------------
// All together
// ---------------------------------------------------------------------------------------
// With HW_CTL the clock only runs during an access, and CLK_OFF stays set in between.
int epc_bus_clock_usable(uint32_t cbcr) { return epc_branch_running(cbcr) || (cbcr & (EPC_CLK_ENABLE | EPC_CLK_HW_CTL)) == (EPC_CLK_ENABLE | EPC_CLK_HW_CTL); }

int epc_camcc_reachable(struct epc_core* core) { return epc_bus_clock_usable(epc_peek(core, EPC_GCC_CAMERA_AHB)); }

// Sets the enable bit, like gcc_yupik_probe, which never looks at CLK_OFF of these two clocks.
static int gcc_enable(struct epc_core* core, uint32_t address, uint32_t owner, uint32_t* last)
{
    epc_step_note(core, EPC_S_GCC_UP, address);
    *last = epc_read(core, address);
    if ((*last & EPC_CLK_ENABLE) != 0) return EPC_OK;
    core->Owned |= owner;
    epc_update(core, address, EPC_CLK_ENABLE, EPC_CLK_ENABLE);
    (void)epc_peek(core, address);
    epc_delay(core, GCC_SETTLE_US);
    *last = epc_read(core, address);
    if (!(*last & EPC_CLK_ENABLE)) return epc_fail(core, EPC_POWER_PREREQ_FAILED, address, *last);
    return EPC_OK;
}

int epc_gcc_up(struct epc_core* core)
{
    uint32_t last = 0;
    int status = epc_check(core);
    if (status == EPC_OK) status = gcc_enable(core, EPC_GCC_CAMERA_AHB, EPC_OWN_GCC_AHB, &last);
    if (status != EPC_OK) return status;
    if (!epc_branch_running(last)) {
        if (epc_bus_clock_usable(last)) epc_step_note(core, EPC_S_HW_GATED, last);
        else if (!epc_poll(core, EPC_GCC_CAMERA_AHB, EPC_CLK_OFF, 0, GATE_TIMEOUT_US, &last))
            return epc_fail(core, EPC_POWER_PREREQ_FAILED, EPC_GCC_CAMERA_AHB, last);
    }
    status = gcc_enable(core, EPC_GCC_CAMERA_XO, EPC_OWN_GCC_XO, &last);
    if (status != EPC_OK) return status;
    // Without the crystal the GDSC will not come up, and that is where it counts.
    if (!epc_branch_running(last) && !epc_poll(core, EPC_GCC_CAMERA_XO, EPC_CLK_OFF, 0, XO_LOOK_US, &last)) epc_step_note(core, EPC_S_XO_NOT_SEEN, last);
    epc_step_note(core, EPC_S_CAMCC_STATE, 0);
    (void)epc_read(core, EPC_CC(EPC_CC_GDSC_CLK));
    last = epc_read(core, EPC_CC(EPC_CC_GDSC));
    if (last == 0xFFFFFFFF) return epc_fail(core, EPC_BLOCK_SILENT, EPC_CC(EPC_CC_GDSC), last);
    return EPC_OK;
}

// A sensor clock must start at its place in the power sequence. If its branch is enabled already, it belongs to
// somebody else, or it would start together with the PLL.
static int mclk_free(struct epc_core* core, uint32_t mclkMask)
{
    uint32_t i;
    for (i = 0; i < 3; ++i) {
        const uint32_t address = EPC_CC(epc_branch_table[EPC_BR_MCLK0 + i].Offset);
        const uint32_t cbcr = (mclkMask >> i & 1) != 0 ? epc_read(core, address) : 0;
        if ((cbcr & EPC_CLK_ENABLE) != 0) return epc_fail(core, EPC_CLOCK_BUSY, address, cbcr);
    }
    return EPC_OK;
}

int epc_clocks_up(struct epc_core* core, uint32_t cciMask, uint32_t mclkMask)
{
    uint32_t i, last;
    int status = epc_check(core);
    if (status == EPC_OK) {
        // The clock of the GDSC state machine; Linux never switches it off. If it is not enough, the GDSC tells.
        (void)gate_on(core, EPC_CC(EPC_CC_GDSC_CLK), &core->Owned, EPC_OWN_GDSC_CLK, 0, &last);
        status = gdsc_on(core, &titan);
    }
    if (status == EPC_OK) status = epc_check(core);
    if (status == EPC_OK) status = mclk_free(core, mclkMask);
    if (status == EPC_OK) status = pll_on(core, &pll0);
    if (status == EPC_OK && mclkMask != 0) status = pll_on(core, &pll2);
    if (status == EPC_OK) status = epc_check(core);
    if (status == EPC_OK) status = rcg_on(core, EPC_RCG_SLOW_AHB);
    if (status == EPC_OK) status = epc_branch_on(core, EPC_BR_CPAS_AHB);
    if (status == EPC_OK) status = epc_branch_on(core, EPC_BR_CORE_AHB);
    for (i = 0; i < 2 && status == EPC_OK; ++i) {
        if (!(cciMask >> i & 1)) continue;
        status = rcg_on(core, EPC_RCG_CCI0 + i);
        if (status == EPC_OK) status = epc_branch_on(core, EPC_BR_CCI0 + i);
    }
    for (i = 0; i < 3 && status == EPC_OK; ++i)
        if ((mclkMask >> i & 1) != 0) status = rcg_on(core, EPC_RCG_MCLK0 + i);
    if (status == EPC_OK) status = epc_check(core);
    return status;
}

// Fabric, the PHY of the sensor and IFE Lite 0, all from PLL0. The two AXI clocks of the GCC are BRANCH_HALT_SKIP in gcc-yupik.c.
int epc_receiver_clocks_up(struct epc_core* core)
{
    uint32_t i, last;
    int status;
    epc_step_note(core, EPC_S_RECEIVER_CLOCKS, 0);
    status = gcc_enable(core, EPC_GCC_CAMERA_HF_AXI, EPC_OWN_GCC_HF, &last);
    if (status == EPC_OK) status = gcc_enable(core, EPC_GCC_CAMERA_SF_AXI, EPC_OWN_GCC_SF, &last);
    for (i = EPC_RCG_STAGE2A; i < EPC_RCG_COUNT && status == EPC_OK; ++i)
        if (epc_rcg_used(core->Sensor, i)) status = rcg_on(core, i);
    for (i = EPC_BR_STAGE2A; i < EPC_BR_COUNT && status == EPC_OK; ++i)
        if (epc_branch_used(core->Sensor, i)) status = epc_branch_on(core, i);
    if (status == EPC_OK) status = epc_check(core);
    return status;
}

void epc_clocks_down(struct epc_core* core, uint32_t* after)
{
    uint32_t i;
    for (i = EPC_BR_COUNT; i-- > 0;) epc_branch_off(core, i);
    for (i = EPC_RCG_COUNT; i-- > 0;) rcg_off(core, i);
    pll_off(core, &pll2);
    pll_off(core, &pll0);
    gate_off(core, EPC_GCC_CAMERA_SF_AXI, &core->Owned, EPC_OWN_GCC_SF, 1);
    gate_off(core, EPC_GCC_CAMERA_HF_AXI, &core->Owned, EPC_OWN_GCC_HF, 1);
    gdsc_off(core, &ife0);
    gdsc_off(core, &titan);
    gate_off(core, EPC_CC(EPC_CC_GDSC_CLK), &core->Owned, EPC_OWN_GDSC_CLK, 0);
    if (after) epc_snapshot_camcc(core, after);
    gate_off(core, EPC_GCC_CAMERA_XO, &core->Owned, EPC_OWN_GCC_XO, 0);
    gate_off(core, EPC_GCC_CAMERA_AHB, &core->Owned, EPC_OWN_GCC_AHB, 0);
}

void epc_snapshot_camcc(struct epc_core* core, uint32_t values[EPC_CAMCC_COUNT])
{
    uint32_t i;
    for (i = 0; i < EPC_CAMCC_COUNT; ++i) values[i] = epc_peek(core, EPC_CC(epc_camcc_table[i].Offset));
}

int epc_read_block(struct epc_core* core, uint32_t phys, uint32_t count, struct epc_block* block)
{
    uint32_t i;
    for (i = 0; i < count; ++i) block->Version[i] = epc_read(core, phys + 4 * i);
    block->Read = 1;
    if (block->Version[0] == 0 || block->Version[0] == 0xFFFFFFFF) return epc_fail(core, EPC_BLOCK_SILENT, phys, block->Version[0]);
    return EPC_OK;
}

// ---------------------------------------------------------------------------------------
// epicam clock-check. No pin and no register of a sensor or CCI is written.
// ---------------------------------------------------------------------------------------
void epc_run_clock_check(struct epc_core* core, const struct epc_io* io, struct epc_clock_report* out)
{
    uint32_t i;
    int status;
    epc_begin(core, io, EPC_MODE_CLOCK, 0, 0, &out->Trace);
    out->Version = EPC_VERSION;
    out->GccBefore[0] = epc_peek(core, EPC_GCC_CAMERA_AHB);
    out->GccBefore[1] = epc_peek(core, EPC_GCC_CAMERA_XO);
    // The state before: CAMCC can only be read once its bus clock is enabled.
    status = epc_gcc_up(core);
    if (status == EPC_OK) {
        epc_snapshot_camcc(core, out->Before);
        out->CamccValid |= 1;
        status = epc_clocks_up(core, 3, 7);
    }
    for (i = 0; i < 3 && status == EPC_OK; ++i) status = epc_branch_on(core, EPC_BR_MCLK0 + i);
    if (status == EPC_OK) {
        epc_step_note(core, EPC_S_VERSION, 0);
        status = epc_read_block(core, EPC_CPAS_PHYS, 2, &out->Cpas);
        for (i = 0; i < 2; ++i) {                       // one silent block does not hide the others
            const int next = epc_read_block(core, EPC_CCI_PHYS(i), 1, &out->Cci[i]);
            if (status == EPC_OK) status = next;
        }
    }
    out->GccReady[0] = epc_peek(core, EPC_GCC_CAMERA_AHB);
    out->GccReady[1] = epc_peek(core, EPC_GCC_CAMERA_XO);
    if (epc_camcc_reachable(core)) {
        epc_snapshot_camcc(core, out->Ready);
        out->CamccValid |= 2;
    }
    out->Owned = core->Owned | core->OwnedRcg * EPC_OWN_RCG | core->OwnedBranch * EPC_OWN_BRANCH;
    out->Result = epc_take_failure(core);
    epc_step_note(core, EPC_S_TEARDOWN, core->Owned);
    if (epc_camcc_reachable(core)) {
        epc_clocks_down(core, out->After);
        out->CamccValid |= 4;
    } else {
        epc_clocks_down(core, 0);
    }
    out->GccAfter[0] = epc_peek(core, EPC_GCC_CAMERA_AHB);
    out->GccAfter[1] = epc_peek(core, EPC_GCC_CAMERA_XO);
    out->Teardown = epc_take_failure(core);
    if (core->Refused && out->Teardown.Status == EPC_OK) out->Teardown.Status = EPC_WRITE_REFUSED;
}

// ---------------------------------------------------------------------------------------
// epicam tbu-check. Only the two votes are written: no clock, no pin, no camera register.
// ---------------------------------------------------------------------------------------
static void snapshot_votes(struct epc_core* core, uint32_t values[EPC_VOTE_COUNT])
{
    uint32_t i;
    for (i = 0; i < EPC_VOTE_COUNT; ++i) values[i] = epc_read(core, epc_vote_table[i].Offset);
}

void epc_run_tbu_check(struct epc_core* core, const struct epc_io* io, struct epc_tbu_report* out)
{
    uint32_t i;
    int status;
    epc_begin(core, io, EPC_MODE_TBU, 0, 0, &out->Trace);
    out->Version = EPC_VERSION;
    snapshot_votes(core, out->Before);
    status = epc_check(core);
    if (status == EPC_OK) (void)epc_tbu_on(core);
    snapshot_votes(core, out->Ready);
    out->Owned = core->Owned;
    out->Result = epc_take_failure(core);
    epc_step_note(core, EPC_S_TEARDOWN, core->Owned);
    epc_tbu_off(core);
    snapshot_votes(core, out->After);
    // The power state may follow somebody else's vote; everything else has to be as before.
    for (i = 0; i < 2; ++i)
        if (((out->Before[i] ^ out->After[i]) & (EPC_GDSC_SW_COLLAPSE | EPC_GDSC_HW_CONTROL)) != 0)
            (void)epc_fail(core, EPC_TEARDOWN_FAILED, epc_vote_table[i].Offset, out->After[i]);
    out->Teardown = epc_take_failure(core);
    if (core->Refused && out->Teardown.Status == EPC_OK) out->Teardown.Status = EPC_WRITE_REFUSED;
}
