// SPDX-License-Identifier: MIT
//
// Hardware logic of EpiCam. Plain C without WDK headers: the driver supplies struct epc_io, and the host tests
// supply a model of the chip.
#pragma once
#include "epicam_hw.h"
#include "epicam_types.h"

#ifdef __cplusplus
extern "C" {
#endif

struct epc_io {
    void* Context;
    uint32_t (*Read)(void* context, uint32_t address);
    void (*Write)(void* context, uint32_t address, uint32_t value);
    void (*DelayUs)(void* context, uint32_t us);            // at least
    uint64_t (*NowUs)(void* context);
    int (*Cancelled)(void* context);
    void (*Barrier)(void* context);                         // memory writes have arrived before the next register write
    void (*SyncBuffer)(void* context, int fromDevice);      // 0: the device sees what was written to the buffer; 1: the processor sees what the device wrote
};

enum epc_mode { EPC_MODE_DIAG = 0, EPC_MODE_CLOCK, EPC_MODE_PROBE, EPC_MODE_RECEIVER, EPC_MODE_DRY, EPC_MODE_CAPTURE, EPC_MODE_TBU, EPC_MODE_ARM };

// ---------------------------------------------------------------------------------------
// Tables (also used by epicam.exe)
// ---------------------------------------------------------------------------------------
struct epc_register { uint32_t Offset; const char* Name; };
extern const struct epc_register epc_gcc_table[EPC_GCC_COUNT];          // Offset is a physical address
extern const struct epc_register epc_camcc_table[EPC_CAMCC_COUNT];
extern const struct epc_register epc_vote_table[EPC_VOTE_COUNT];        // likewise; HF0 and HF1 first
extern const struct epc_register epc_mmu_clk_table[EPC_MMU_CLK_COUNT];  // likewise; HF0, HF1, TCU first
extern const struct epc_register epc_noc_rcg_table[EPC_NOC_RCG_COUNT];  // likewise; CMD, CFG follows
struct epc_gpio { uint32_t Gpio; const char* Name; };
extern const struct epc_gpio epc_tlmm_table[EPC_TLMM_COUNT];
extern const uint32_t epc_stream_table[EPC_STREAM_COUNT];

enum epc_rcg_index { EPC_RCG_SLOW_AHB = 0, EPC_RCG_CCI0, EPC_RCG_CCI1, EPC_RCG_MCLK0, EPC_RCG_MCLK2, EPC_RCG_MCLK3, EPC_RCG_STAGE2A,
    EPC_RCG_CAMNOC = EPC_RCG_STAGE2A, EPC_RCG_CPHY_RX, EPC_RCG_PHYTIMER, EPC_RCG_LITE0, EPC_RCG_LITE0_CSID, EPC_RCG_PHYTIMER2, EPC_RCG_PHYTIMER3, EPC_RCG_COUNT };
#define EPC_NO_RCG 0xFFu
struct epc_rcg { uint32_t Offset, Source, Hid, M, N; const char* Name; };       // Hid is 2 * divider - 1, N == 0: no fraction
extern const struct epc_rcg epc_rcg_table[EPC_RCG_COUNT];
// Rates of the modes with more than EPC_SLOW_PIXELS pixels per second. In the trace they follow behind EPC_RCG_COUNT.
#define EPC_FAST_RCG_COUNT 4
#define EPC_SLOW_PIXELS 390000000u
struct epc_fast_rcg { uint32_t Index; struct epc_rcg Rcg; };
extern const struct epc_fast_rcg epc_fast_rcg_table[EPC_FAST_RCG_COUNT];

enum epc_branch_index { EPC_BR_CPAS_AHB = 0, EPC_BR_CORE_AHB, EPC_BR_CCI0, EPC_BR_CCI1, EPC_BR_MCLK0, EPC_BR_MCLK2, EPC_BR_MCLK3, EPC_BR_STAGE2A,
    EPC_BR_CAMNOC_AXI = EPC_BR_STAGE2A, EPC_BR_CAMNOC_XO, EPC_BR_ICP_AHB, EPC_BR_ICP, EPC_BR_PHYTIMER, EPC_BR_CSIPHY0, EPC_BR_LITE0_CPHY, EPC_BR_LITE0, EPC_BR_LITE0_CSID,
    EPC_BR_PHYTIMER2, EPC_BR_CSIPHY2, EPC_BR_PHYTIMER3, EPC_BR_CSIPHY3, EPC_BR_COUNT };
struct epc_branch { uint32_t Offset, Rcg, NoPoll; const char* Name; };
extern const struct epc_branch epc_branch_table[EPC_BR_COUNT];

enum epc_role { EPC_ROLE_MCLK = 0, EPC_ROLE_RESET, EPC_ROLE_VANA, EPC_ROLE_VDIG, EPC_ROLE_VIO, EPC_ROLE_CUSTOM, EPC_ROLE_VAF, EPC_ROLE_SDA, EPC_ROLE_SCL, EPC_ROLE_COUNT };
#define EPC_NO_GPIO 0xFFFFFFFFu
struct epc_power_step { uint8_t Role, On, DelayMs; };
#define EPC_POWER_STEPS 8
struct epc_sensor_info {
    const char* Name;
    uint32_t Slot, Cci, Master, Sid, IdRegister, Id;
    uint32_t MclkRcg, MclkBranch;
    uint32_t Gpio[EPC_ROLE_COUNT];
    uint32_t UpCount, DownCount;
    struct epc_power_step Up[EPC_POWER_STEPS], Down[EPC_POWER_STEPS];
};
extern const struct epc_sensor_info epc_sensor_table[EPC_SENSOR_COUNT];

// RAW10: 4 pixels in 5 bytes.
struct epc_format { uint32_t Width, Height, LineBytes, ExposureMax, GainMin, GainMax; };
extern const struct epc_format epc_format_table[EPC_PROFILE_COUNT];
struct epc_mode_info { uint32_t Sensor, Stock, LineLength, FrameLength, Settle, PixelClock, Lines, FrameUs, GapUs, QuadBayer; };
extern const struct epc_mode_info epc_mode_table[EPC_PROFILE_COUNT];
uint32_t epc_profile_of(uint32_t sensor, uint32_t mode);                  // mode as in epc_capture_request; EPC_PROFILE_COUNT: there is none
int epc_profile_fast(uint32_t profile);
int epc_capture_request_fits(const struct epc_capture_request* request);  // what the mode asks for: path, size, rates
uint32_t epc_raw_pitch(uint32_t profile);
void epc_layout_of(uint32_t profile, int ring, struct epc_layout* out);
uint32_t epc_output_frame(uint32_t profile);                              // room for the frame in the output of the capture request

// Bytes 1, 2, or 4: then Value and Second, 16 bits each, go out behind one address.
struct epc_sensor_register { uint16_t Address, Value, Bytes, DelayUs, Second; };
extern const struct epc_sensor_register epc_imx471_init[54], epc_imx471_mode1[58], epc_imx471_stream_on[1], epc_imx471_stream_off[1], epc_imx471_hold[1],
    epc_imx471_release[1];
extern const struct epc_sensor_register epc_s5kjn1_init[35], epc_s5kjn1_mode4[277], epc_s5kjn1_stream_on[1], epc_s5kjn1_stream_off[1];
extern const struct epc_sensor_register epc_imx766_init[737], epc_imx766_mode3[128], epc_imx766_stream_on[1], epc_imx766_stream_off[1];
extern const struct epc_sensor_register epc_imx471_mode2[58], epc_imx471_mode0[58];
extern const struct epc_sensor_register epc_imx766_mode5[128], epc_imx766_mode1[128], epc_imx766_mode4[128], epc_imx766_mode6[128], epc_imx766_mode0[124];
extern const struct epc_sensor_register epc_s5kjn1_mode2[277], epc_s5kjn1_mode1[277], epc_s5kjn1_mode3[277], epc_s5kjn1_mode0[277];
struct epc_mode_registers { const struct epc_sensor_register* Table; uint32_t Count; };
extern const struct epc_mode_registers epc_mode_register_table[EPC_PROFILE_COUNT];
struct epc_phy_register { uint16_t Offset; uint8_t Value, DelayUs; };
#define EPC_PHY_LANE_REGISTERS 87
#define EPC_PHY_SETTLE 0xFFu                    // as DelayUs: the value is the settle count of the sensor mode, and there is no wait
#define EPC_PHY_TRIO_REGISTERS 99
extern const struct epc_phy_register epc_phy_reset[5], epc_phy_common[5], epc_phy_lanes[EPC_PHY_LANE_REGISTERS], epc_phy_irq[EPC_PHY_IRQS];
extern const struct epc_phy_register epc_phy_common_3ph[5], epc_phy_trios[EPC_PHY_TRIO_REGISTERS], epc_phy_rate_3ph[9];

// From the sensor to the CSID
struct epc_receiver_info {
    uint32_t Phy, CPhy, RxCfg0;                 // CPhy: three phases
    uint32_t PhytimerRcg, PhytimerBranch, PhyBranch;
    const struct epc_sensor_register *Init, *StreamOn, *StreamOff;
    uint32_t InitCount;
};
extern const struct epc_receiver_info epc_receiver_table[EPC_SENSOR_COUNT];

// ---------------------------------------------------------------------------------------
// Pure functions
// ---------------------------------------------------------------------------------------
struct epc_rcg_values { uint32_t Cfg, M, N, D; };
struct epc_rcg_values epc_rcg_encode(const struct epc_rcg* rcg);

#define EPC_CCI_WORDS 5
void epc_cci_pack_read(uint32_t sid7, uint32_t reg, uint32_t bytes, uint32_t words[EPC_CCI_WORDS]);
uint32_t epc_cci_decode_id(uint32_t fifo);
#define EPC_CCI_WRITE_WORDS 6                   // at most
uint32_t epc_cci_pack_write(uint32_t sid7, const struct epc_sensor_register* reg, uint32_t words[EPC_CCI_WRITE_WORDS]);     // number of words
void epc_buffer_prepare(uint8_t* buffer, const struct epc_layout* layout);
void epc_buffer_check(const uint8_t* buffer, const struct epc_layout* layout, uint32_t frameBytes, struct epc_frame_check* out);

struct epc_smmu_geometry { uint32_t Streams, Banks, PageSize, PageIndexBits, BankBase; };
struct epc_smmu_geometry epc_smmu_decode(uint32_t idr0, uint32_t idr1);
uint32_t epc_bank_stage(uint32_t cbar, uint32_t sctlr);                   // enum epc_stage
int epc_power_on(uint32_t gdsc);
int epc_mmu_clock_on(uint32_t cbcr);
int epc_bus_clock_usable(uint32_t cbcr);                                  // of gcc_camera_ahb
int epc_smr_matches(uint32_t smr, uint32_t s2cr, uint32_t extended, uint32_t sid);

// What may be written at all. Every write of the core passes this.
int epc_may_write(enum epc_mode mode, uint32_t sensor, uint32_t flags, uint32_t address);

// ---------------------------------------------------------------------------------------
// Requests
// ---------------------------------------------------------------------------------------
struct epc_saved_pin { uint32_t Taken, Held, Ctl, Io; };
struct epc_core {
    struct epc_io Io;
    enum epc_mode Mode;
    uint32_t Sensor, Flags;
    uint32_t Profile;                           // the default mode of the sensor, unless the request names another one
    struct epc_layout Layout;
    uint32_t Refused;                           // address of a write that was not allowed
    uint64_t StartUs;
    struct epc_trace* Trace;
    struct epc_failure Failure;                 // the first one of the current phase
    uint32_t Silent;                            // no trace of register accesses, while polling
    uint32_t Owned, OwnedRcg, OwnedBranch;      // enum epc_owned; bit = index in the tables
    struct epc_rcg_values SavedRcg[EPC_RCG_COUNT];
    struct epc_saved_pin Pin[EPC_ROLE_COUNT];
};

void epc_run_diag(const struct epc_io* io, uint32_t flags, struct epc_diag* out);
void epc_run_tbu_check(struct epc_core* core, const struct epc_io* io, struct epc_tbu_report* out);
void epc_run_clock_check(struct epc_core* core, const struct epc_io* io, struct epc_clock_report* out);
// Size of its layout. Address is what the write master gets: physical, or, if Translated, from the SMMU.
struct epc_dma { uint8_t* Base; uint32_t Address, Translated;
    uint32_t Capacity;                                   // mandatory for a ring and for other modes than the defaults
    void (*SyncSlot)(void* context, uint32_t slot);
 };
// scratch: room for a scan of the SMMU
void epc_run_receiver_check(struct epc_core* core, const struct epc_io* io, uint32_t sensor, uint32_t mode, struct epc_smmu* scratch, struct epc_receiver_report* out);
void epc_run_capture(struct epc_core* core, const struct epc_io* io, const struct epc_capture_request* request, const struct epc_dma* dma, struct epc_smmu* scratch,
                     struct epc_receiver_report* out);
void epc_run_af(struct epc_core* core, const struct epc_io* io, uint32_t sensor, struct epc_af_report* out);
uint32_t epc_focus_target(uint32_t infinity, uint32_t macro, uint32_t focus, int raw);
// The ISP takes a profile. A sensor number is the profile of its default mode.
int epc_isp_convert(uint32_t profile, const uint8_t* raw, uint32_t bytes, const struct epc_isp_state* gains,
                    uint32_t rotate, uint8_t* nv12, uint32_t capacity);
void epc_isp_meter(uint32_t profile, const uint8_t* raw, struct epc_meter* meter);
void epc_isp_step(uint32_t profile, const struct epc_meter* meter, struct epc_isp_state* state);
int epc_capture_request_ok(const struct epc_capture_request* request);
void epc_check_gate(const struct epc_io* io, struct epc_smmu* scratch, int translated, struct epc_gate* out);
// Needs the SMMU to be mapped for reading. 0: there is no such bank.
int epc_read_bank(const struct epc_io* io, uint32_t bank, struct epc_bank_state* out);
int epc_bank_translates(const struct epc_bank_state* bank);                // stage 1 is on, with a table, and no fault is pending
void epc_run_probe(struct epc_core* core, const struct epc_io* io, const struct epc_probe_request* request, struct epc_probe_report* out);

struct receiver {
    struct epc_core* Core;
    struct epc_receiver_report* Out;
    const struct epc_dma* Dma;                          // null: receiver check
    uint32_t Flags;                                     // EPC_CAPTURE_*
    struct epc_smmu* Scratch;
    uint64_t StreamUs;
    uint32_t PhyOn, CsidOn, VfeOn, QosSaved, CgcSaved;
    uint32_t Qos[5];
};
enum epc_focus_mode { EPC_MANUAL, EPC_AUTO, EPC_CONTINUOUS, EPC_LOCK };
struct epc_controls {
    uint32_t Lines, GainQ8, Kelvin; // zero selects automatic
    uint32_t FocusMode, Focus, Serial, Freeze;
};
#define EPC_SEARCH_DONE 4u                                  // Phase: 0 to be started, 1 to 3 the passes
struct epc_search {
    uint32_t Serial, Position, Phase, Best, Score, End, Wait, Changed, Settled;
    uint32_t Pause;                                         // frames until a move of the lens shows, 0: two
    uint32_t Rebase;                                        // adopt next settled score after a sensor mode switch
};
// Internal single-shot controls, never read from an IOCTL.
#define EPC_QSC_SIZE 3072u
struct epc_qsc {
    uint32_t Valid, ReadUs, UploadUs;
    uint8_t Bytes[EPC_QSC_SIZE];
};
struct epc_still {
    struct epc_isp_state Isp;
    uint32_t GainQ8, Dac;
    void (*BeforeStream)(void*);
    void* Context;
    struct epc_qsc* Qsc;
};
void epc_run_still(struct epc_core*, const struct epc_io*, uint32_t sensor, const struct epc_still*,
                   const struct epc_dma*, struct epc_smmu*, struct epc_receiver_report*);
struct epc_live {
    const struct epc_still* Still;
    struct receiver Rx;
    int SensorTouched, CciUsed, Continuous;
    uint32_t AeWait, AeActive;                          // frames until a new exposure shows; between the two thresholds
    uint32_t GainQ8, Active, Retired, Last, Progress, Slot[4], Latest, Held;
    uint64_t Sof[4], Timestamp;
    uint32_t Resync, ResyncUs, Armed, ArmedUs, Gaps;    // see resync() in epicam_stream.c
    struct epc_search Search;
    struct epc_meter Meter;
    struct epc_isp_state Isp;
};
#define EPC_STREAM_FLAGS(s) (EPC_RING_PATH | EPC_CAPTURE_RING | ((s) == EPC_FRONT ? 0u : EPC_CAPTURE_FOCUS))
// Any profile whose ring fits. The buffer has the size of epc_layout_of.
int epc_stream_start(struct epc_live*, struct epc_core*, const struct epc_io*, uint32_t profile, const struct epc_dma*, struct epc_smmu*, struct epc_receiver_report*);
int epc_stream_resume(struct epc_live*, struct epc_core*, const struct epc_io*, uint32_t profile, const struct epc_dma*,
                      struct epc_smmu*, struct epc_receiver_report*, const struct epc_still*);
int epc_stream_step(struct epc_live*, const struct epc_controls*);
void epc_stream_stop(struct epc_live*);
void epc_search_step(struct epc_search*, const struct epc_controls*, uint32_t score);
uint32_t epc_focus_score(uint32_t profile, const uint8_t* raw);
#define EPC_LIVE_GAIN_MAX(sensor) ((sensor)==EPC_FRONT ? 4096u : 8192u)
// 1: the register codes in Isp have changed and have to be written.
int epc_live_ae(uint32_t profile, uint32_t y, const struct epc_controls*, struct epc_live*);
void epc_live_awb(const struct epc_meter* neutral, struct epc_live*);
uint32_t epc_gain_code(uint32_t sensor, uint32_t q8);
int epc_isp_render(uint32_t, const uint8_t*, uint32_t, const struct epc_isp_state*, uint32_t, uint8_t*, uint32_t, int);
// Rows y0 to y1 of a picture of w x h, all even. Bands that do not overlap may be rendered at the same time.
int epc_isp_render_band(uint32_t profile, const uint8_t* raw, uint32_t bytes, const struct epc_isp_state* wb, uint32_t rotate,
                        uint32_t w, uint32_t h, uint32_t y0, uint32_t y1, uint8_t* nv12, uint32_t capacity, int brightness);
#ifdef __cplusplus
}
#endif

