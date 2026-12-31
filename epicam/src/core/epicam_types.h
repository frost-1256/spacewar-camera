// SPDX-License-Identifier: MIT
//
// Results that the core fills in, the driver hands out and epicam.exe prints. Plain C, no WDK headers.
#pragma once
#include <stdint.h>
#include "../../../src/core/cam_soc_profile.hxx"

#define EPC_VERSION             0x01000100u     // 1.0.1.0

#define EPC_GCC_COUNT           6               // epc_gcc_table; the display clocks are there to compare with
#define EPC_CAMCC_COUNT         82              // epc_camcc_table
#define EPC_VOTE_COUNT          5               // epc_vote_table: power switches of the translation units in front of the SMMU, and of its core
#define EPC_MMU_CLK_COUNT       7               // epc_mmu_clk_table; EpiCam may vote for the first EPC_MMU_CLK_VOTES
#define EPC_MMU_CLK_VOTES       3
#define EPC_NOC_RCG_COUNT       2               // epc_noc_rcg_table
#define EPC_TLMM_COUNT          22              // epc_tlmm_table
#define EPC_STREAM_COUNT        27              // epc_stream_table; the first EPC_IFE_STREAMS belong to the IFEs
#define EPC_IFE_STREAMS         16
#define EPC_SMR_MAX             128
#define EPC_TRACE_MAX           2048            // the mode of the IMX766 alone takes 865
#define EPC_REPEAT_MAX          10
#define EPC_PIN_MAX             9               // pins that one sensor uses, at most

// Result of a step, and of a whole request.
enum epc_status {
    EPC_OK = 0,
    EPC_BAD_REQUEST,
    EPC_CANCELLED,
    EPC_WRITE_REFUSED,                          // the core tried to write outside its list: a bug
    EPC_POWER_PREREQ_FAILED,                    // GCC camera_ahb/xo, GDSC clock or Titan GDSC do not come up
    EPC_PLL_FOREIGN,                            // a PLL runs with other settings; it is left alone
    EPC_PLL_LOCK_TIMEOUT,
    EPC_RCG_TIMEOUT,
    EPC_BRANCH_TIMEOUT,
    EPC_CLOCK_BUSY,                             // someone else uses a clock at another rate
    EPC_BLOCK_SILENT,                           // a version register reads 0 or all ones
    EPC_PIN_BUSY,                               // a pin belongs to another function
    EPC_CCI_RESET_TIMEOUT,
    EPC_CCI_QUEUE,                              // the queue is not empty, or did not take the five words
    EPC_CCI_NACK,
    EPC_CCI_ERROR,
    EPC_CCI_TIMEOUT,
    EPC_CCI_FIFO,                               // wrong number of words
    EPC_ID_MISMATCH,
    EPC_TEARDOWN_FAILED,
    EPC_NOT_RUN,
    EPC_SENSOR_SETUP,                           // the sensor does not have the mode that was written
    EPC_RECEIVER_RESET,                         // CSID or VFE does not finish its reset
    EPC_RX_NO_SOF,                              // no start of a frame at the CSID
    EPC_RX_NO_EOF,
    EPC_RX_NO_DATA,                             // frames, but no size and no checksum
    EPC_RX_NO_VFE,                              // frames at the CSID, none at the VFE
    EPC_DMA_BLOCKED,                            // the SMMU does not pass addresses unchanged: no DMA
    EPC_DMA_TIMEOUT,                            // the write master does not finish a frame
    EPC_DMA_ERROR,                              // overflow, write master error or SMMU fault
    EPC_GUARD_BROKEN,                           // the hardware wrote outside of the frame
    EPC_FRAME_EMPTY,                            // the frame was not written, or is constant
    EPC_NOT_QUIET,                              // no proof that the write master has stopped: the buffer is never freed
    EPC_BUFFER_BAD,
    EPC_TBU_OFF,                                // a translation unit on the way to memory has no power: no DMA
    EPC_MMU_CLOCK_OFF,                          // a clock of the SMMU was voted for and does not run
    // From the client of qcsmmu.sys. Address is an epc_smmu_step, Value the NTSTATUS or what was found.
    EPC_SMMU_NO_PROVIDER,                       // no interface, or not the one that is known
    EPC_SMMU_IS_IOMMU,                          // qciommu.sys answers: this way of mapping does not exist there
    EPC_SMMU_NO_BANK,                           // the bank of the camera is not in the list
    EPC_SMMU_BUSY,                              // the bank translates already: it belongs to somebody else
    EPC_SMMU_CALL,                              // a call failed
    EPC_SMMU_ADDRESS,                           // the device address cannot be used
    EPC_SMMU_STATE,                             // the registers of the bank do not show what the calls promised
    EPC_AF_CAL_INVALID, EPC_RING_SEQUENCE, EPC_RING_STALE,
    EPC_STATUS_COUNT
};

enum epc_sensor { EPC_FRONT = 0, EPC_WIDE, EPC_UW, EPC_SENSOR_COUNT };
// A profile is an index in epc_format_table and epc_mode_table. The first three are the default modes of the three sensors, so
// that a sensor number also is the profile of its default mode.
#define EPC_PROFILE_COUNT       14
#define EPC_FLAG_UW_VAF71       0x80000000u     // probe: also switch GPIO71 (UW actuator supply); no EPC_CAPTURE_* has this bit

enum epc_trace_op {
    EPC_T_WRITE = 1,                            // Address, Value
    EPC_T_READ,                                 // Address, Value
    EPC_T_POLL_OK,                              // Address, last value
    EPC_T_POLL_TIMEOUT,                         // Address, last value
    EPC_T_DELAY,                                // Value in microseconds
    EPC_T_SENSOR,                               // Address: register of the sensor, Value: what was written
    EPC_T_VCM,                                 // Address: register, Value: data | word << 16
    EPC_T_STEP                                  // Address is an epc_step, Value depends on it
};
enum epc_step {
    EPC_S_GCC_UP = 1, EPC_S_GDSC_UP, EPC_S_PLL0_UP, EPC_S_PLL2_UP, EPC_S_RCG, EPC_S_BRANCH, EPC_S_PLL_KEPT, EPC_S_VERSION,
    EPC_S_TEARDOWN, EPC_S_POWER_UP, EPC_S_POWER_DOWN, EPC_S_RAIL_HELD, EPC_S_VAF_SKIPPED, EPC_S_CCI_INIT, EPC_S_CCI_READ,
    EPC_S_CCI_RECOVER, EPC_S_PINS_RESTORE, EPC_S_FAILED, EPC_S_HW_GATED, EPC_S_XO_NOT_SEEN, EPC_S_CAMCC_STATE,
    EPC_S_RECEIVER_CLOCKS, EPC_S_REFGEN, EPC_S_SENSOR_MODE, EPC_S_PHY, EPC_S_CSID, EPC_S_VFE, EPC_S_WM, EPC_S_STREAM_ON, EPC_S_FIRST_SOF, EPC_S_FRAME_DONE,
    EPC_S_HALT, EPC_S_STREAM_OFF, EPC_S_RECEIVER_OFF, EPC_S_QOS, EPC_S_TBU, EPC_S_PRESERVED, EPC_S_MMU_CLOCKS, EPC_S_ARMED, EPC_STEP_COUNT
};

struct epc_trace_entry { uint32_t TimeUs, Op, Address, Value; };
struct epc_trace {
    uint32_t Count;                             // entries, also those that did not fit
    uint32_t Reserved;
    struct epc_trace_entry Entry[EPC_TRACE_MAX];
};

struct epc_failure { uint32_t Status, Address, Value; };

// A register that must not be read (gated block) is not Valid.
struct epc_block { uint32_t Read; uint32_t Version[2]; };

struct epc_stream {
    uint32_t Sid, Matches, Index, Smr, S2cr;    // Index, Smr, S2cr: the first match
    uint32_t Type, Bank;
    uint32_t BankRead;
    uint32_t Sctlr, Ttbr0Low, Ttbr0High, Tcr, Fsr;
    uint32_t Cbar, Cba2r, Stage;                // Stage: enum epc_stage
};
enum epc_s2cr_type { EPC_TRANSLATE = 0, EPC_BYPASS, EPC_FAULT, EPC_S2CR_RESERVED, EPC_UNMAPPED };
enum epc_dma_verdict { EPC_DMA_UNKNOWN = 0, EPC_DMA_BYPASS, EPC_DMA_TRANSLATE, EPC_DMA_FAULT, EPC_DMA_UNMAPPED, EPC_DMA_MIXED, EPC_DMA_SMMU_OFF };
// What a context bank does, from CBAR.TYPE and SCTLR.M.
enum epc_stage {
    EPC_STAGE_UNKNOWN = 0,                      // bank not read
    EPC_STAGE1_ACTIVE, EPC_STAGE1_DISABLED_BYPASS,                  // CBAR.TYPE 1: stage 2 is bypassed
    EPC_STAGE1_ACTIVE_NESTED, EPC_STAGE1_DISABLED_NESTED,           // CBAR.TYPE 3: a stage 2 bank follows
    EPC_STAGE2_ACTIVE, EPC_STAGE2_DISABLED_BYPASS,                  // CBAR.TYPE 0: only stage 2
    EPC_STAGE2_FAULT                                                // CBAR.TYPE 2
};
struct epc_smmu {
    uint32_t Cr0, Idr[8], Gfsr, Gfsynr[3];
    uint32_t Readable, StreamCount, BankCount, PageSize, PageIndexBits, BankBase, Extended;
    uint32_t ValidCount;
    uint32_t Smr[EPC_SMR_MAX], S2cr[EPC_SMR_MAX];
    struct epc_stream Stream[EPC_STREAM_COUNT];
    uint32_t Verdict, VerdictBank, Usfcfg;
    uint32_t VerdictStage;                      // enum epc_stage, for EPC_DMA_TRANSLATE
};

#define EPC_DIAG_TBU_STATUS     1u              // also read 0x151DA210 and 0x151DA218
struct epc_diag_request { uint32_t Flags; };
struct epc_diag {
    uint32_t Version;
    uint32_t Vote[EPC_VOTE_COUNT];
    uint32_t MmuClk[EPC_MMU_CLK_COUNT];
    uint32_t NocRcg[EPC_NOC_RCG_COUNT][2];       // CMD, CFG
    uint32_t TbuStatusRead, TbuStatus[2];       // HF0, HF1
    uint32_t Gcc[EPC_GCC_COUNT];
    uint32_t CamccRead;                         // 0: CAMCC_GATED
    uint32_t Camcc[EPC_CAMCC_COUNT];
    uint32_t TlmmCtl[EPC_TLMM_COUNT], TlmmIo[EPC_TLMM_COUNT];
    struct epc_block Cpas, Cci[2];
    struct epc_smmu Smmu;
};

enum epc_owned {                                // what EpiCam itself switched on
    EPC_OWN_GCC_AHB = 1, EPC_OWN_GCC_XO = 2, EPC_OWN_GDSC_CLK = 4, EPC_OWN_GDSC = 8, EPC_OWN_PLL0 = 0x10, EPC_OWN_PLL2 = 0x20,
    EPC_OWN_GCC_HF = 0x40, EPC_OWN_GCC_SF = 0x80,
    EPC_OWN_TBU_HF0 = 0x1000000, EPC_OWN_TBU_HF1 = 0x2000000, EPC_OWN_IFE0 = 0x4000000,     // never in clock-check
    EPC_OWN_MMU_CLK = 0x8000000,                // likewise: << index in epc_mmu_clk_table
    EPC_OWN_RCG = 0x100,                        // in the report of clock-check: << index in epc_rcg_table
    EPC_OWN_BRANCH = 0x10000                    // likewise: << index in epc_branch_table
};

struct epc_clock_report {
    uint32_t Version;
    struct epc_failure Result;
    struct epc_failure Teardown;
    uint32_t Owned;
    uint32_t GccBefore[2], GccReady[2], GccAfter[2];                // camera_ahb, camera_xo
    uint32_t CamccValid;                        // bit 0 before, 1 ready, 2 after
    uint32_t Before[EPC_CAMCC_COUNT], Ready[EPC_CAMCC_COUNT], After[EPC_CAMCC_COUNT];
    struct epc_block Cpas, Cci[2];
    struct epc_trace Trace;
};

struct epc_probe_request { uint32_t Sensor, Repeat, Flags; };
struct epc_cycle {
    struct epc_failure Result, Teardown;
    uint32_t Id, Fifo;
    uint32_t Irq0, Irq1, Level;                 // of the controller at the end of the read, before a recovery
    uint32_t QueueExec, QueueCount, QueueCommand, QueueReport;
    uint32_t CciVersion;
    uint32_t HeldPins;                          // rails that were on before; bit = index in Pin
    uint32_t DurationUs;
};
struct epc_pin { uint32_t Gpio, Role, BeforeCtl, BeforeIo, OnCtl, OnIo, AfterCtl, AfterIo; };
struct epc_probe_report {
    uint32_t Version, Sensor, Flags, Expected;
    uint32_t Requested, Cycles, Passed;
    uint32_t TracedCycle;                       // the first that failed, or the last
    struct epc_cycle Cycle[EPC_REPEAT_MAX];
    uint32_t PinCount;
    struct epc_pin Pin[EPC_PIN_MAX];            // of the traced cycle
    struct epc_trace Trace;
};

// ---------------------------------------------------------------------------------------
// Stage 2b: receiver check and capture
// ---------------------------------------------------------------------------------------
#define EPC_FRAME_MAX           4976640u        // bytes of the largest frame, that of the front camera; see epc_format_table

// The buffer: page for the frame header, head guard, room for the frame, tail guard. The header page takes what the write
// master writes to its header address. It is no guard: a change there is reported, but no error. The write master has no length limit, so the tail also has
// room for a second frame, in case the end of the first one gets lost.
#define EPC_HEADER_SIZE         0x10000u
#define EPC_GUARD_SIZE          0x10000u
#define EPC_FRAME_OFFSET        (EPC_HEADER_SIZE + EPC_GUARD_SIZE)
#define EPC_ROOM_SIZE           0x500000u
#define EPC_TAIL_SIZE           (EPC_GUARD_SIZE + EPC_ROOM_SIZE)
#define EPC_BUFFER_SIZE         (EPC_FRAME_OFFSET + EPC_ROOM_SIZE + EPC_TAIL_SIZE)
#define EPC_GUARD_BYTE          0xA5u
#define EPC_SENTINEL_BYTE       0x5Au

#define EPC_SKIP_MAX            10u
#define EPC_CAPTURE_EXPOSURE    1u
#define EPC_CAPTURE_GAIN        2u
#define EPC_CAPTURE_QOS         4u
#define EPC_CAPTURE_TBU         8u              // power for both HF translation units
#define EPC_CAPTURE_IFE0        0x10u           // power for IFE 0, as Windows does it for IFE Lite 0
#define EPC_CAPTURE_CGC         0x20u           // VFE+0x3C = 3, as Windows
#define EPC_CAPTURE_DRY         0x40u           // everything but the address and the start of the write master
#define EPC_CAPTURE_TBU_CLKS    0x80u           // votes for the clocks of both HF translation units and of the SMMU core
#define EPC_CAPTURE_SMMU        0x100u          // the buffer is mapped through qcsmmu.sys instead of using physical addresses
#define EPC_CAPTURE_ARM         0x200u          // the write master is started, but no picture is sent to it
#define EPC_CAPTURE_FOCUS       0x400u
#define EPC_CAPTURE_DAC         0x800u
#define EPC_CAPTURE_RING        0x1000u
#define EPC_CAPTURE_ISP         0x2000u
#define EPC_CAPTURE_AXI400      0x4000u         // camnoc_axi_clk at 400 instead of 150 MHz, for the modes with fast clocks only
#define EPC_CAPTURE_FLAGS       0x7FFFu
#define EPC_FOCUS_FLAGS         (EPC_CAPTURE_FOCUS | EPC_CAPTURE_DAC)
#define EPC_RING_PATH           (EPC_CAPTURE_SMMU | EPC_CAPTURE_TBU | EPC_CAPTURE_TBU_CLKS | EPC_CAPTURE_IFE0)
#define EPC_RING_MAX            60u
#define EPC_SLOT_COUNT          4u
#define EPC_SLOT_SIZE           (EPC_ROOM_SIZE + 2u * EPC_GUARD_SIZE)
#define EPC_RING_SIZE           (EPC_BUFFER_SIZE + (EPC_SLOT_COUNT - 1u) * EPC_SLOT_SIZE)
#define EPC_NV12_BYTES          (1280u * 720u * 3u / 2u)
// Mode: 0 is the default of the sensor, otherwise the number of the stock mode + 1. Stock mode 0 is the largest one of each
// sensor, so a request that leaves the field out must not mean it.
struct epc_capture_request { uint32_t Skip, Flags, Exposure, Gain, Sensor, Focus, Frames, Rotate, Mode; };

// Where the frames are in the buffer. The default modes have the constants above. All others get what their frame needs, and
// only the address range that qcsmmu.sys mapped: there, an overrun behind the runway is a fault and no damage.
struct epc_layout {
    uint32_t Room, Stride;                      // of one slot, and from one to the next
    uint32_t Tail;                              // guard behind the last slot
    uint32_t Slots, Size;                       // Size: of the whole buffer
};
#define EPC_RUNWAY_SIZE         0x200000u
#define EPC_POOL_LIMIT          0xA000000u      // 160 MiB of nonpaged memory
struct epc_af {
    uint32_t Sid, Reads, Macro, Infinity, MacroAgain, InfinityAgain;
    uint32_t Valid, TargetDac, CurrentDac, Positioned, Parked;
};
struct epc_af_report {
    uint32_t Version, Camera;
    struct epc_failure Result, Teardown;
    struct epc_af Af;
    struct epc_cycle Bus;
};
struct epc_isp_state { uint32_t Lines, Gain, Red, Green, Blue; }; // sensor register codes and Q12
struct epc_meter { uint32_t R, G, B, Y; };                       // linear, black subtracted
struct epc_ring_frame { uint32_t Slot, SofUs, DoneUs, Hash, Mean; };
struct epc_ring {
    uint32_t Requested, Count, Drops, Duplicates, FinalSlot, MaxPollUs;
    uint32_t HeadBad[4], TailBad[4];
    struct epc_ring_frame Frame[EPC_RING_MAX];
    uint32_t IspUs, Width, Height;
    struct epc_meter Meter;
    struct epc_isp_state Next;
};
struct epc_receiver_request { uint32_t Sensor, Mode; };          // Mode: as in epc_capture_request

struct epc_tbu_report {
    uint32_t Version;
    struct epc_failure Result, Teardown;
    uint32_t Owned;                             // EPC_OWN_TBU_*
    uint32_t Before[EPC_VOTE_COUNT], Ready[EPC_VOTE_COUNT], After[EPC_VOTE_COUNT];
    struct epc_trace Trace;
};

struct epc_bank_state {                         // one context bank, and what the whole SMMU reports
    uint32_t Bank, Stage;                       // Stage: enum epc_stage
    uint32_t Gfsr, Cbar, Cbfrsynra;             // Cbfrsynra: stream ID of the last fault
    uint32_t Sctlr, Ttbr0Low, Ttbr0High, Tcr, Fsr, FarLow, FarHigh, Fsynr0;
};
struct epc_gate {                               // the IFE streams at the SMMU
    uint32_t Allowed, Verdict, Cr0;
    struct epc_bank_state Bank;                 // only if they all go to one bank
};

// ---------------------------------------------------------------------------------------
// The interface of qcsmmu.sys
// ---------------------------------------------------------------------------------------
#define EPC_CAMERA_BANK         CAM_SOC_SM7325_SMMU_CAMERA_BANK     // of all IFE streams, see epicam diag
#define EPC_SMMU_CLIENT         CAM_SOC_SM7325_SMMU_CAMERA_CLIENT   // the camera, in the lists of qcsmmu.sys
#define EPC_SMMU_RECORDS        12u             // room for them in the answer of qcsmmu.sys
#define EPC_LINK_MAX            4u
#define EPC_LINK_BYTES          256u
#define EPC_TEST_MAP_SIZE       0x10000u
enum epc_smmu_step {
    EPC_M_NONE = 0, EPC_M_LINKS, EPC_M_OPEN, EPC_M_QUERY, EPC_M_CHECK, EPC_M_CONFIG, EPC_M_BEFORE,
    EPC_M_CREATE, EPC_M_ASSOC, EPC_M_POWER, EPC_M_ACTIVATE, EPC_M_RESERVE, EPC_M_BACK, EPC_M_ADDRESS, EPC_M_MAPPED,
    EPC_M_UNBACK, EPC_M_UNRESERVE, EPC_M_DEACTIVATE, EPC_M_UNPOWER, EPC_M_DISASSOC, EPC_M_FREE, EPC_M_AFTER, EPC_M_COUNT
};
struct epc_smmu_record { uint32_t Bank, HasHandle, Flags; };
struct epc_smmu_provider {
    struct epc_failure Result;
    uint32_t Links, Size, Version, Tag, IsIommu;
    uint32_t RecordCount;                       // as qcsmmu.sys says
    struct epc_smmu_record Record[EPC_SMMU_RECORDS];
    char Link[EPC_LINK_MAX][EPC_LINK_BYTES];    // UTF-8
};
struct epc_smmu_mapping {
    struct epc_failure Result, Unwind;
    uint32_t Step;                              // the last one that succeeded, enum epc_smmu_step
    uint32_t Length, AddressLow, AddressHigh;   // of the buffer, as the camera sees it
    uint32_t Kept;                              // something could not be taken back
    struct epc_bank_state Before, Mapped, After;
    uint32_t MmuClkBefore[EPC_MMU_CLK_VOTES], MmuClkMapped[EPC_MMU_CLK_VOTES], MmuClkAfter[EPC_MMU_CLK_VOTES];
};
#define EPC_MMU_TEST_MAP        1u              // also map 64 KiB for the camera and take it back; no camera register is touched
struct epc_mmu_request { uint32_t Flags; };
struct epc_mmu_report {
    uint32_t Version, Flags;
    struct epc_smmu_provider Provider;
    struct epc_smmu_mapping Mapping;
};
struct epc_frame_check {
    uint32_t HeadBad, TailBad;                  // guard bytes that changed
    uint32_t FirstBad, LastBad;                 // the first and the last of them, offsets in the buffer
    uint8_t BadBytes[16];                       // what is there now, from FirstBad on
    uint32_t HeaderChanged, HeaderFirst, HeaderLast;            // the same for the header page
    uint8_t Header[32];                         // its first bytes
    uint32_t WrittenEnd;                        // end of the last 8 bytes that are not the sentinel, from the start of the frame
    uint32_t UntouchedWords;                    // 8-byte words of the frame that still are the sentinel; the frame without gaps between its lines
    uint32_t Constant;
};
struct epc_receiver_report {
    uint32_t Version, Capture, Flags, Camera;   // Camera: enum epc_sensor
    struct epc_failure Result, Teardown;
    struct epc_gate GateBefore, GateArmed, GateAfter;           // GateArmed: only of arm-dry
    struct epc_smmu_provider Provider;          // these two only with EPC_CAPTURE_SMMU
    struct epc_smmu_mapping Mapping;
    struct epc_cycle Sensor;
    uint32_t Mode[4];                           // read back: line length, frame length, width, height
    uint32_t VfeVersion, BusVersion, CsidVersion, RefgenBefore, RefgenReady;
    uint32_t TbuBefore[2], TbuReady[2], TbuAfter[2];            // HF0, HF1
    uint32_t MmuClkBefore[EPC_MMU_CLK_VOTES], MmuClkReady[EPC_MMU_CLK_VOTES], MmuClkAfter[EPC_MMU_CLK_VOTES];
    uint32_t Ife0Before, Ife0Ready, Cgc;                        // Cgc: old value of VFE+0x3C
    uint32_t Preserved;                         // not quiet: clocks and power switches were left on
    uint32_t Streamed;                          // the sensor was told to stream
    uint32_t PhyIrq[11], RxIrq, RdiIrq, VfeIrq0, VfeIrq1, BusIrq[3];                // everything that was seen
    uint32_t RdiSof, RdiEof, VfeSof, VfeUpdate, FramesDone;
    uint32_t FirstRdiSofUs, FirstRdiEofUs, FirstVfeSofUs, FirstDoneUs, LastDoneUs;  // after stream on
    uint32_t RdiStatus, RdiMisr[4], Measure[3];
    uint32_t RxPackets, RxEcc, RxCrc, LaneMisr[4];
    uint32_t Violation, CompError, CompOverwrite, WmStatus[2];
    uint32_t DmaArmed, FrameAddress, HeaderAddress;     // as the write master gets it: physical, or from the SMMU
    uint32_t Halted, VfeResetDone, CsidResetDone, Quiet;
    struct epc_frame_check Frame;
    struct epc_af Af;
    struct epc_ring Ring;
    uint32_t FrameValid;                        // whole, without any error; follows at EPC_CAPTURE_HEADER
    uint32_t DurationUs, Profile;
    struct epc_trace Trace;
};
#define EPC_CAPTURE_HEADER      0x10000u        // room for the report in the output of the capture request
#define EPC_CAPTURE_OUTPUT      (EPC_CAPTURE_HEADER + EPC_FRAME_MAX)            // of a default mode; see epc_output_frame
#define EPC_RING_OUTPUT         (EPC_CAPTURE_OUTPUT + EPC_NV12_BYTES)
