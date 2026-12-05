#ifndef DK_INSTRUMENT_SRC_MOD_H
#define DK_INSTRUMENT_SRC_MOD_H
#include <stdint.h>

#include "../../../mod-destinations/src/cf/canopy-mod-dest.h"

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
