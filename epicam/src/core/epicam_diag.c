// SPDX-License-Identifier: MIT
//
// epicam diag. Reads only: this file has no way to write. A block behind a gate that is off is not read, because
// that ends in a synchronous external abort.
#include "epicam_internal.h"

static uint32_t diag_read(const struct epc_io* io, uint32_t address) { return io->Read(io->Context, address); }
static int cc_running(const struct epc_io* io, uint32_t offset) { return epc_branch_running(diag_read(io, EPC_CC(offset))); }

void epc_run_diag(const struct epc_io* io, uint32_t flags, struct epc_diag* out)
{
    uint32_t i;
    out->Version = EPC_VERSION;
    for (i = 0; i < EPC_GCC_COUNT; ++i) out->Gcc[i] = diag_read(io, epc_gcc_table[i].Offset);
    for (i = 0; i < EPC_VOTE_COUNT; ++i) out->Vote[i] = diag_read(io, epc_vote_table[i].Offset);
    for (i = 0; i < EPC_MMU_CLK_COUNT; ++i) out->MmuClk[i] = diag_read(io, epc_mmu_clk_table[i].Offset);
    for (i = 0; i < EPC_NOC_RCG_COUNT; ++i) {
        out->NocRcg[i][0] = diag_read(io, epc_noc_rcg_table[i].Offset);
        out->NocRcg[i][1] = diag_read(io, epc_noc_rcg_table[i].Offset + EPC_RCG_CFG);
    }
    if (!(out->Gcc[0] & EPC_CLK_OFF) || epc_bus_clock_usable(out->Gcc[0])) {
        for (i = 0; i < EPC_CAMCC_COUNT; ++i) out->Camcc[i] = diag_read(io, EPC_CC(epc_camcc_table[i].Offset));
        out->CamccRead = 1;
        if ((out->Camcc[0] & EPC_GDSC_PWR_ON) != 0 && cc_running(io, EPC_CC_CPAS_AHB)) {
            out->Cpas.Version[0] = diag_read(io, EPC_CPAS_PHYS);
            out->Cpas.Version[1] = diag_read(io, EPC_CPAS_PHYS + 4);
            out->Cpas.Read = 1;
            for (i = 0; i < 2; ++i) {
                if (!cc_running(io, i == 0 ? EPC_CC_CCI0 : EPC_CC_CCI1)) continue;
                out->Cci[i].Version[0] = diag_read(io, EPC_CCI_PHYS(i));
                out->Cci[i].Read = 1;
            }
        }
    }
    for (i = 0; i < EPC_TLMM_COUNT; ++i) {
        out->TlmmCtl[i] = diag_read(io, EPC_TLMM_CTL(epc_tlmm_table[i].Gpio));
        out->TlmmIo[i] = diag_read(io, EPC_TLMM_IO(epc_tlmm_table[i].Gpio));
    }
    epc_scan_smmu(io, &out->Smmu);
    if ((flags & EPC_DIAG_TBU_STATUS) != 0) {           // last, because nobody has read this page here yet
        for (i = 0; i < 2; ++i) out->TbuStatus[i] = diag_read(io, EPC_TBU_STATUS(i));
        out->TbuStatusRead = 1;
    }
}
