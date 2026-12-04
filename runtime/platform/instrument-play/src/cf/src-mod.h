#ifndef DK_INSTRUMENT_SRC_MOD_H
#define DK_INSTRUMENT_SRC_MOD_H
#include <stdint.h>

/* Sound-stable target IDs. They are independent of the firmware's dynamically
 * allocated parameter codes. Keep the order in sync with the SHARC map. */
enum {
    IM_NONE = 0,
    IM_COLOR = 1,
    IM_DRIFT = 2,
    IM_MIX = 3,
    IM_STRUM = 4,
    IM_GATE = 5,
    IM_SWING = 6,
    IM_FOLD = 7,
    IM_BIA1 = 8,
    IM_BIA2 = 9,
    IM_BIA3 = 10,
    IM_WT_POS = 11,
    IM_WT_SCAN_DEPTH = 12,
    IM_WT_SCAN_RATE = 13,
    IM_WT_ENV = 14,
    IM_WT_ATTACK = 15,
    IM_WT_RELEASE = 16,
    IM_WT_VELOCITY = 17,
    IM_WT_FM_DEPTH = 18,
    IM_WT_FM_RATIO = 19,
    IM_WT_FM_ENV = 20,
    IM_FM_DEPTH = 21,
    IM_FM_BAL = 22,
    IM_FM_RATIO_A = 23,
    IM_FM_RATIO_B = 24,
    IM_FM_FEEDBACK = 25,
    IM_TIMBRE_ENV = 26,
    IM_TIMBRE_ATTACK = 27,
    IM_TIMBRE_DECAY = 28,
    IM_TIMBRE_SUSTAIN = 29,
    IM_TIMBRE_RELEASE = 30,
    IM_FM_VELOCITY = 31,
    IM_SYNC_AMOUNT = 32,
    IM_SYNC_WINDOW = 33,
    IM_SYNC_SOURCE_PW = 34,
    IM_SYNC_CARRIER_PW = 35,
    IM_SYNC_CARRIER_TUNE = 36,
    IM_TARGET_COUNT
};

/* Native MOD carriers for LFOs with a saved CANOPY target. */
enum { IM_CARRIER_FIRST = 26, IM_LFOS = 3, IM_ROUTE_BITS = 6, IM_ROUTE_MASK = 0x3f };
static inline uint32_t instrument_mod_route(uint32_t routes, uint32_t lfo)
{
    return (routes >> (lfo * IM_ROUTE_BITS)) & IM_ROUTE_MASK;
}
static inline uint32_t instrument_mod_replace(uint32_t routes, uint32_t lfo, uint32_t target)
{
    uint32_t shift = lfo * IM_ROUTE_BITS;
    return (routes & ~(IM_ROUTE_MASK << shift)) | (target << shift);
}

/* Native Sound+0x14 is the stock parameter row. DEST words 4/12/20
 * carry the physical assignment in the high byte and the stable ID below. */
static inline uint32_t instrument_mod_dest_index(uint32_t lfo)
{
    return 4 + 8 * lfo;
}
static inline uint16_t instrument_mod_raw(uint32_t lfo, uint32_t target)
{
    return (uint16_t)(((IM_CARRIER_FIRST + lfo) << 8) | target);
}
static inline uint32_t instrument_mod_raw_target(uint32_t lfo, uint32_t raw)
{
    uint32_t target = raw & 255u;
    return (raw >> 8) == IM_CARRIER_FIRST + lfo && target < IM_TARGET_COUNT ? target : IM_NONE;
}
uint32_t instrument_mod_sound_family(const void *native_sound);
uint32_t instrument_mod_code(uint32_t target);
uint32_t instrument_mod_target(uint32_t code);
int instrument_mod_available(uint32_t family, uint32_t target);
uint32_t instrument_mod_legacy(uint32_t family, uint32_t fold_packed, uint32_t mirror);

/* UI-task publication for the stock parameter-name lookup. */
void instrument_mod_publish(uint32_t family, uint32_t fold_packed);
/* Core/machines callback. UINT32_MAX delegates to the normal machine. */
uint32_t instrument_mod_param(uint32_t type, uint32_t mirror);
/* The six unused native SRC values start at the neutral MOD position. */
void instrument_mod_defaults(uint32_t source);
/* 2: admitted CANOPY, 1: RELAY, 0: stock sampler frame conversion. */
int instrument_mod_carrier(uint32_t track);
#endif
