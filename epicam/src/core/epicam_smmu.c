// SPDX-License-Identifier: MIT
//
// APPS SMMU-500, only ever read: which streams of the camera have a mapping, and what kind.
#include "epicam_internal.h"

struct epc_smmu_geometry epc_smmu_decode(uint32_t idr0, uint32_t idr1)
{
    struct epc_smmu_geometry g;
    g.Streams = idr0 & 0xFF;
    if (g.Streams > EPC_SMR_MAX) g.Streams = EPC_SMR_MAX;
    g.Banks = idr1 & 0xFF;
    g.PageSize = (idr1 & EPC_BIT(31)) != 0 ? 0x10000u : 0x1000u;
    g.PageIndexBits = idr1 >> 28 & 7;
    g.BankBase = (1u << (g.PageIndexBits + 1)) * g.PageSize;
    return g;
}

// Bits that are set in the mask of an SMR are not compared.
int epc_smr_matches(uint32_t smr, uint32_t s2cr, uint32_t extended, uint32_t sid)
{
    uint32_t mask, id;
    if (extended) {                                     // 16 bit IDs: the valid bit moves to S2CR
        if (!(s2cr & EPC_S2CR_EXIDVALID)) return 0;
        mask = smr >> 16;
        id = smr & 0xFFFF;
    } else {
        if (!(smr & EPC_SMR_VALID)) return 0;
        mask = smr >> 16 & 0x7FFF;
        id = smr & 0x7FFF;
    }
    return (sid & ~mask) == (id & ~mask);
}

uint32_t epc_bank_stage(uint32_t cbar, uint32_t sctlr)
{
    const int on = (sctlr & EPC_SCTLR_M) != 0;
    switch (cbar >> 16 & 3) {
    case 0: return on ? EPC_STAGE2_ACTIVE : EPC_STAGE2_DISABLED_BYPASS;
    case 1: return on ? EPC_STAGE1_ACTIVE : EPC_STAGE1_DISABLED_BYPASS;
    case 2: return EPC_STAGE2_FAULT;
    default: return on ? EPC_STAGE1_ACTIVE_NESTED : EPC_STAGE1_DISABLED_NESTED;
    }
}

static uint32_t smmu_read(const struct epc_io* io, uint32_t offset) { return io->Read(io->Context, EPC_SMMU_PHYS + offset); }

static void read_bank(const struct epc_io* io, const struct epc_smmu* smmu, struct epc_stream* stream)
{
    const uint32_t base = smmu->BankBase + stream->Bank * smmu->PageSize;
    if (stream->Bank >= smmu->BankCount || base + EPC_PAGE > EPC_SMMU_SIZE) return;
    stream->Cbar = smmu_read(io, smmu->PageSize + EPC_GR1_CBAR(stream->Bank));
    stream->Cba2r = smmu_read(io, smmu->PageSize + EPC_GR1_CBA2R(stream->Bank));
    stream->Sctlr = smmu_read(io, base + EPC_CB_SCTLR);
    stream->Ttbr0Low = smmu_read(io, base + EPC_CB_TTBR0);
    stream->Ttbr0High = smmu_read(io, base + EPC_CB_TTBR0 + 4);
    stream->Tcr = smmu_read(io, base + EPC_CB_TCR);
    stream->Fsr = smmu_read(io, base + EPC_CB_FSR);
    stream->Stage = epc_bank_stage(stream->Cbar, stream->Sctlr);
    stream->BankRead = 1;
}

// For the sixteen IFE streams together.
static void decide(struct epc_smmu* smmu)
{
    const struct epc_stream* first = &smmu->Stream[0];
    uint32_t i;
    if ((smmu->Cr0 & EPC_CR0_CLIENTPD) != 0) {
        smmu->Verdict = EPC_DMA_SMMU_OFF;
        return;
    }
    for (i = 0; i < EPC_IFE_STREAMS; ++i) {
        const struct epc_stream* s = &smmu->Stream[i];
        if (s->Matches > 1 || s->Type != first->Type || (s->Type == EPC_TRANSLATE && s->Bank != first->Bank)) {
            smmu->Verdict = EPC_DMA_MIXED;
            return;
        }
    }
    switch (first->Type) {
    case EPC_TRANSLATE:
        smmu->Verdict = EPC_DMA_TRANSLATE;
        smmu->VerdictBank = first->Bank;
        smmu->VerdictStage = first->Stage;
        break;
    case EPC_BYPASS: smmu->Verdict = EPC_DMA_BYPASS; break;
    case EPC_FAULT: smmu->Verdict = EPC_DMA_FAULT; break;
    case EPC_UNMAPPED: smmu->Verdict = EPC_DMA_UNMAPPED; break;
    default: smmu->Verdict = EPC_DMA_UNKNOWN; break;
    }
}

int epc_read_bank(const struct epc_io* io, uint32_t bank, struct epc_bank_state* out)
{
    static const struct epc_bank_state empty = {0};
    const uint32_t idr0 = smmu_read(io, EPC_SMMU_IDR(0)), idr1 = smmu_read(io, EPC_SMMU_IDR(1));
    const struct epc_smmu_geometry g = epc_smmu_decode(idr0, idr1);
    const uint32_t base = g.BankBase + bank * g.PageSize;
    *out = empty;
    out->Bank = bank;
    if (idr0 == 0xFFFFFFFF || idr1 == 0xFFFFFFFF || bank >= g.Banks || base + EPC_PAGE > EPC_SMMU_SIZE) return 0;
    out->Gfsr = smmu_read(io, EPC_SMMU_GFSR);
    out->Cbar = smmu_read(io, g.PageSize + EPC_GR1_CBAR(bank));
    out->Cbfrsynra = smmu_read(io, g.PageSize + EPC_GR1_CBFRSYNRA(bank));
    out->Sctlr = smmu_read(io, base + EPC_CB_SCTLR);
    out->Ttbr0Low = smmu_read(io, base + EPC_CB_TTBR0);
    out->Ttbr0High = smmu_read(io, base + EPC_CB_TTBR0 + 4);
    out->Tcr = smmu_read(io, base + EPC_CB_TCR);
    out->Fsr = smmu_read(io, base + EPC_CB_FSR);
    out->FarLow = smmu_read(io, base + EPC_CB_FAR);
    out->FarHigh = smmu_read(io, base + EPC_CB_FAR + 4);
    out->Fsynr0 = smmu_read(io, base + EPC_CB_FSYNR0);
    out->Stage = epc_bank_stage(out->Cbar, out->Sctlr);
    return 1;
}

int epc_bank_translates(const struct epc_bank_state* bank)
{
    // The top 16 bits of TTBR0 are the ASID.
    return bank->Stage == EPC_STAGE1_ACTIVE && (bank->Ttbr0Low != 0 || (bank->Ttbr0High & 0xFFFF) != 0) && bank->Gfsr == 0;
}

// DMA of the camera only starts if its addresses arrive where they should and nothing has gone wrong at the SMMU: either
// the SMMU passes them unchanged, or the bank translates with the mapping that was made for the buffer.
void epc_check_gate(const struct epc_io* io, struct epc_smmu* scratch, int translated, struct epc_gate* out)
{
    static const struct epc_smmu empty = {0};
    static const struct epc_bank_state none = {0};
    int known;
    *scratch = empty;
    epc_scan_smmu(io, scratch);
    out->Verdict = scratch->Verdict;
    out->Cr0 = scratch->Cr0;
    out->Bank = none;
    out->Bank.Gfsr = scratch->Gfsr;
    known = out->Verdict == EPC_DMA_TRANSLATE && epc_read_bank(io, scratch->VerdictBank, &out->Bank);
    if (translated) out->Allowed = known && out->Bank.Bank == EPC_CAMERA_BANK && epc_bank_translates(&out->Bank);
    else out->Allowed = known && out->Bank.Stage == EPC_STAGE1_DISABLED_BYPASS && out->Bank.Gfsr == 0;
}

void epc_scan_smmu(const struct epc_io* io, struct epc_smmu* out)
{
    struct epc_smmu_geometry g;
    uint32_t i, n;
    out->Cr0 = smmu_read(io, EPC_SMMU_CR0);
    for (i = 0; i < 8; ++i) out->Idr[i] = smmu_read(io, EPC_SMMU_IDR(i));
    out->Gfsr = smmu_read(io, EPC_SMMU_GFSR);
    for (i = 0; i < 3; ++i) out->Gfsynr[i] = smmu_read(io, EPC_SMMU_GFSYNR(i));
    out->Usfcfg = (out->Cr0 & EPC_CR0_USFCFG) != 0;
    out->Verdict = EPC_DMA_UNKNOWN;
    // Without stream matching there are no SMRs, and all ones means that nobody answers.
    if (!(out->Idr[0] & EPC_IDR0_SMS) || out->Idr[0] == 0xFFFFFFFF || out->Idr[1] == 0xFFFFFFFF) return;
    g = epc_smmu_decode(out->Idr[0], out->Idr[1]);
    out->Readable = 1;
    out->StreamCount = g.Streams;
    out->BankCount = g.Banks;
    out->PageSize = g.PageSize;
    out->PageIndexBits = g.PageIndexBits;
    out->BankBase = g.BankBase;
    out->Extended = (out->Cr0 & EPC_CR0_EXIDENABLE) != 0;
    for (n = 0; n < g.Streams; ++n) {
        out->Smr[n] = smmu_read(io, EPC_SMMU_SMR(n));
        out->S2cr[n] = smmu_read(io, EPC_SMMU_S2CR(n));
        if ((out->Extended ? out->S2cr[n] & EPC_S2CR_EXIDVALID : out->Smr[n] & EPC_SMR_VALID) != 0) ++out->ValidCount;
    }
    for (i = 0; i < EPC_STREAM_COUNT; ++i) {
        struct epc_stream* s = &out->Stream[i];
        s->Sid = epc_stream_table[i];
        s->Type = EPC_UNMAPPED;
        for (n = 0; n < g.Streams; ++n) {
            if (!epc_smr_matches(out->Smr[n], out->S2cr[n], out->Extended, s->Sid)) continue;
            if (s->Matches++ != 0) continue;
            s->Index = n;
            s->Smr = out->Smr[n];
            s->S2cr = out->S2cr[n];
            s->Type = out->S2cr[n] >> 16 & 3;
            s->Bank = out->S2cr[n] & 0xFF;
            if (s->Type == EPC_TRANSLATE) read_bank(io, out, s);
        }
    }
    decide(out);
}
