/* CANOPY explicit sound presets. These identities are independent of encoders,
 * firmware slots and CPS transport ordering. No performance or route state. */
#ifndef DK_CANOPY_PRESET_H
#define DK_CANOPY_PRESET_H
#include "keyboard.h"
enum {
    CP_CHORD = 0,
    CP_VOICING = 1,
    CP_COLOR = 2,
    CP_DRIFT = 3,
    CP_STRUM = 4,
    CP_ARP_MIX = 5,
    CP_RATE = 6,
    CP_ORDER = 7,
    CP_OCTAVES = 8,
    CP_GATE = 9,
    CP_SWING = 10,
    CP_RESTART = 11,
    CP_FOLD = 12,
    CP_FOLD_BIAS = 13, /* Formerly the reserved source slot, always zero. */
    CP_SOURCE = CP_FOLD_BIAS,
    CP_ATTACK = 14,
    CP_RELEASE = 15,
    CP_WT_TABLE = 16,
    CP_WT_POS = 17,
    CP_WT_DEPTH = 18,
    CP_WT_RATE = 19,
    CP_WT_SHAPE = 20,
    CP_WT_RESET = 21,
    CP_WT_CLOCK = 22,
    CP_WT_ENV = 23,
    CP_WT_ATTACK = 24,
    CP_WT_RELEASE = 25,
    CP_WT_VELOCITY = 26,
    CP_WT_WHEEL = 27,
    CP_WTFM_DEPTH = 28,
    CP_WTFM_RATIO = 29,
    CP_WTFM_ENV = 30,
    CP_WTFM_WHEEL = 31,
    CP_CONTROLS = 32,
    CP_RECORD_BYTES = 144,
    CP_FM_BYTES = 128,
    CP_WAVETABLE_BYTES = 96,
    CP_LEGACY_BYTES = 64,
    CP_SLOTS = 4,
    CP_TABLE_VERSION = 1,
    CP_FM_VERSION = 1,
    CP_WTFM_VERSION = 1,
    CP_FM_DEPTH = CP_COLOR,
    CP_SYNC_AMOUNT = CP_COLOR,
    CP_FM_ALG = 16,
    CP_FM_BAL = 17,
    CP_FM_RTA = 18,
    CP_FM_RTB = 19,
    CP_FM_FB = 20,
    CP_FM_ATTACK = 21,
    CP_FM_DECAY = 22,
    CP_FM_SUSTAIN = 23,
    CP_FM_RELEASE = 24,
    CP_FM_ENV = 25,
    CP_FM_VELOCITY = 26,
    CP_FM_WHEEL = 27,
    CP_SYNC_SHAPE = 16,
    CP_SYNC_WINDOW = 17,
    CP_SYNC_SOURCE_SHAPE = 18,
    CP_SYNC_SOURCE_PW = 19,
    CP_SYNC_CARRIER_PW = 20,
    CP_SYNC_CARRIER_TUNE = 26,
    CP_SYNC_ATTACK = CP_FM_ATTACK,
    CP_SYNC_DECAY = CP_FM_DECAY,
    CP_SYNC_SUSTAIN = CP_FM_SUSTAIN,
    CP_SYNC_RELEASE = CP_FM_RELEASE,
    CP_SYNC_ENV = CP_FM_ENV,
    CP_SYNC_SHAPE_MAX = 3,
    CP_SYNC_SOURCE_MAX = 1,
    CP_SYNC_PW_MIN = 5,
    CP_SYNC_PW_MAX = 95,
    CP_SYNC_PW_NEUTRAL = 50,
    CP_SYNC_TUNE_BIAS = 768,
    CP_SYNC_TUNE_MAX = 2 * CP_SYNC_TUNE_BIAS,
    CP_SYNC_ENV_NEUTRAL = 100,
    /* CPSB family 4 used the WT bank before the Sync controls were added.
     * Bit 9 is out of range for WT and fits the Sound-lock source packet. */
    CP_SYNC_WIRE = 0x0200,
    CP_SYNC_WAVEFORM_WIRE = 0x0100
};
/* Preserve CPST/CPS storage positions for older sounds, but never restore the
 * retired local-tempo or grid-clock modes into a live CANOPY instance. */
enum { CP_FOLD_BIAS_MAX = 15, CP_FOLD_MOD_BANK = 0x8000, CP_FOLD_MOD = CP_FOLD_MOD_BANK };
/* The low 15 bits are three signed five-bit offsets. The high bit selects
 * the Fold MOD mapping. Zero keeps every pre-bias Sound byte-compatible. */
static inline int cp_fold_bias(uint32_t packed, uint32_t stage)
{
    int value = (packed >> (stage * 5u)) & 31u;
    return value < 16 ? value : value - 32;
}
static inline uint16_t cp_fold_bias_set(uint32_t packed, uint32_t stage, int bias)
{
    uint32_t shift = stage * 5u;
    return (uint16_t)((packed & ~(31u << shift)) | (((uint32_t)bias & 31u) << shift));
}
static inline int cp_fold_bias_valid(uint32_t packed)
{
    return packed <= 65535u && cp_fold_bias(packed, 0) >= -CP_FOLD_BIAS_MAX &&
           cp_fold_bias(packed, 1) >= -CP_FOLD_BIAS_MAX &&
           cp_fold_bias(packed, 2) >= -CP_FOLD_BIAS_MAX;
}
enum { CP_FAMILY_WT = 2, CP_FAMILY_FM = 3, CP_FAMILY_SYNC = 4 };
enum { CP_WAVE_FM = 7, CP_WAVE_SYNC = 8 };
enum { CP_ARP_CLOCK = 2, CP_ARP_BPM_RESERVED = 120 };
/* Neutral values are zero for legacy Sounds. Pulse widths are offsets from
 * 50 percent, and carrier tune is in 1/64 semitone steps. */
typedef struct {
    uint8_t source_shape;
    int8_t source_pw, carrier_pw;
    int16_t carrier_tune;
} CpSyncWaveform;
typedef struct {
    uint16_t control[CP_CONTROLS];
    uint16_t bpm;
    uint8_t family, mode, clock;
    KbShape shape;
    /* Remembered FM depth followed by the twelve active FM controls. The
     * original control bank always stores legacy COLOR and WT parameters. */
    uint16_t fm[13];
    uint8_t sync_amount, sync_shape, sync_window;
    int8_t sync_env;
    CpSyncWaveform sync_waveform;
    /* Three 6-bit IDs (LFO 1 in the low bits). Zero leaves native routing. */
    uint32_t mod_targets;
} CpPreset;
enum {
    CP_MOD_LFOS = 3,
    CP_MOD_TARGET_BITS = 6,
    CP_MOD_TARGET_MASK = (1u << CP_MOD_TARGET_BITS) - 1,
    CP_MOD_TARGETS_MAX = (1u << (CP_MOD_LFOS * CP_MOD_TARGET_BITS)) - 1
};
/* OCTAVES stores signed spread with a +3 bias: 0..6 means -3..+3 additional
 * octaves in one direction. V1 stored total upward octaves (1..3).
 * SOURCE=keyboard only until the sequencer event owner is implemented. Swing
 * retains CPS5's extra-delay percentage, not an incorrectly labelled 50..75%.
 * CPST v9 interprets slot 12 as fold. Earlier presets discard the latch
 * value in that slot. CPST v10 uses the previously reserved slot 13
 * for offsets and MOD bank. CPSB carries them in word 29 low, after fold.
 * CPST v11 additionally carries explicit LFO destination IDs. */
int cp_valid(const CpPreset *p);
static inline uint32_t cp_wave_family(uint32_t wave)
{
    return wave < 2               ? wave
           : wave == CP_WAVE_SYNC ? CP_FAMILY_SYNC
           : wave == CP_WAVE_FM   ? CP_FAMILY_FM
                                  : CP_FAMILY_WT;
}
static inline int cp_has_sync_waveforms(const CpPreset *p)
{
    const CpSyncWaveform *w = &p->sync_waveform;
    return p->sync_shape > 1 || w->source_shape || w->source_pw || w->carrier_pw || w->carrier_tune;
}
static inline int cp_has_sync_controls(const CpPreset *p)
{
    return p->sync_shape || p->sync_window || p->sync_env || cp_has_sync_waveforms(p);
}
/* Source snapshots start with COLOR / FM depth / Sync amount, then the
 * upper halfwords of CPSB. Sync and FM share the timbre ADSR timings. */
static inline void cp_sync_source(uint16_t *source, uint32_t shape, uint32_t window, int32_t env,
                                  const uint8_t timing[4])
{
    source[1 + CP_SYNC_SHAPE - 16] = (uint16_t)(CP_SYNC_WIRE | shape);
    source[1 + CP_SYNC_WINDOW - 16] = (uint16_t)window;
    for (uint32_t i = 0; i < 4; ++i)
        source[1 + CP_SYNC_ATTACK - 16 + i] = timing[i];
    source[1 + CP_SYNC_ENV - 16] = (uint16_t)(CP_SYNC_ENV_NEUTRAL + env);
}
/* Extend the Sync bank without changing its ADSR or earlier wire fields. */
static inline void cp_sync_waveform(uint16_t *source, const CpSyncWaveform *waveform)
{
    source[1 + CP_SYNC_SHAPE - 16] |= CP_SYNC_WAVEFORM_WIRE;
    source[1 + CP_SYNC_SOURCE_SHAPE - 16] = waveform->source_shape;
    source[1 + CP_SYNC_SOURCE_PW - 16] = (uint16_t)(CP_SYNC_PW_NEUTRAL + waveform->source_pw);
    source[1 + CP_SYNC_CARRIER_PW - 16] = (uint16_t)(CP_SYNC_PW_NEUTRAL + waveform->carrier_pw);
    source[1 + CP_SYNC_CARRIER_TUNE - 16] = (uint16_t)(CP_SYNC_TUNE_BIAS + waveform->carrier_tune);
}
/* Initialize the extension without changing any legacy sound parameter. */
void cp_wavetable_defaults(uint16_t controls[CP_CONTROLS]);
void cp_fm_defaults(uint16_t fm[13]);
int cp_encode(const CpPreset *p, uint8_t out[CP_RECORD_BYTES]);
/* Validate everything, including canonical padding, before touching *out. */
int cp_decode(CpPreset *out, const uint8_t *bytes, uint32_t length);
#endif
