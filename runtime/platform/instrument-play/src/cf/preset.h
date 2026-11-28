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
    CP_RESERVED12 = 12,
    CP_SOURCE = 13,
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
    CP_FM_WHEEL = 27
};
/* Preserve CPST/CPS storage positions for older sounds, but never restore the
 * retired local-tempo or grid-clock modes into a live CANOPY instance. */
enum { CP_FAMILY_WT = 2, CP_FAMILY_FM = 3, CP_FAMILY_SYNC = 4 };
enum { CP_WAVE_FM = 7, CP_WAVE_SYNC = 8 };
enum { CP_ARP_CLOCK = 2, CP_ARP_BPM_RESERVED = 120 };
typedef struct {
    uint16_t control[CP_CONTROLS];
    uint16_t bpm;
    uint8_t family, mode, clock;
    KbShape shape;
    /* Remembered FM depth followed by the twelve active FM controls. The
     * original control bank always stores legacy COLOR and WT parameters. */
    uint16_t fm[13];
    uint8_t sync_amount;
} CpPreset;
/* OCTAVES stores signed spread with a +3 bias: 0..6 means -3..+3 additional
 * octaves in one direction. V1 stored total upward octaves (1..3).
 * SOURCE=keyboard only until the sequencer event owner is implemented. Swing
 * retains CPS5's extra-delay percentage, not an incorrectly labelled 50..75%.
 * Slot 12 was latch. It stays reserved at zero; older on-card values migrate
 * to zero without renumbering the remaining preset or transport controls. */
int cp_valid(const CpPreset *p);
static inline uint32_t cp_wave_family(uint32_t wave)
{
    return wave < 2               ? wave
           : wave == CP_WAVE_SYNC ? CP_FAMILY_SYNC
           : wave == CP_WAVE_FM   ? CP_FAMILY_FM
                                  : CP_FAMILY_WT;
}
/* Initialize the extension without changing any legacy sound parameter. */
void cp_wavetable_defaults(uint16_t controls[CP_CONTROLS]);
void cp_fm_defaults(uint16_t fm[13]);
int cp_encode(const CpPreset *p, uint8_t out[CP_RECORD_BYTES]);
/* Validate everything, including canonical padding, before touching *out. */
int cp_decode(CpPreset *out, const uint8_t *bytes, uint32_t length);
#endif
