#include "src-mod.h"
#include "instances.h"
#include "seam.h"
#include "preset.h"

extern uint32_t dkrt_instrument_type(void);
extern uint32_t dkrt_instrument_generation(void);
extern const uint32_t ip_mod_track_type;
extern uint32_t rtm_mod_param(uint32_t type, uint32_t mirror) __attribute__((weak));
extern int rtm_mod_carrier(uint32_t type) __attribute__((weak));

_Static_assert(IM_MASK_WT == (1 << CP_FAMILY_WT) && IM_MASK_FM == (1 << CP_FAMILY_FM) &&
                   IM_MASK_SYNC == (1 << CP_FAMILY_SYNC),
               "CANOPY target masks use the instrument voice family numbers");

static const uint8_t families[IM_TARGET_COUNT] = {
#define CANOPY_MOD_TARGET(id, saved, name, symbol, mask, ...) [id] = mask,
#include "../../../mod-destinations/src/canopy-mod-targets.inc"
#undef CANOPY_MOD_TARGET
};

#ifndef DK_SERVICE
#define CANOPY_MOD_TARGET(id, saved, name, ...) extern const uint8_t ip_mod_##name;
#include "../../../mod-destinations/src/canopy-mod-targets.inc"
#undef CANOPY_MOD_TARGET
#endif
#ifdef DK_SERVICE
static uint32_t codes[IM_TARGET_COUNT];
void ip_seam_rows(void)
{
#define CANOPY_MOD_TARGET(id, saved, name, ...) codes[id] = IP_VALUE(ip_mod_##name);
#include "../../../mod-destinations/src/canopy-mod-targets.inc"
#undef CANOPY_MOD_TARGET
}
#else
static const uint32_t codes[IM_TARGET_COUNT] = {
#define CANOPY_MOD_TARGET(id, saved, name, ...) [id] = IP_VALUE(ip_mod_##name),
#include "../../../mod-destinations/src/canopy-mod-targets.inc"
#undef CANOPY_MOD_TARGET
};
#endif

static const uint8_t mirrors[] = {26, 27, 28, 31, 32, 33};
static const uint8_t legacy[][6] = {
    {IM_COLOR, IM_DRIFT, IM_MIX, IM_STRUM, IM_GATE, IM_SWING},
    {IM_WT_POS, IM_WT_SCAN_DEPTH, IM_WT_SCAN_RATE, IM_WT_ENV, IM_WT_FM_DEPTH, IM_WT_FM_ENV},
    {IM_FM_DEPTH, IM_FM_BAL, IM_FM_FEEDBACK, IM_TIMBRE_ENV, IM_TIMBRE_ATTACK, IM_TIMBRE_RELEASE},
    {IM_SYNC_AMOUNT, IM_DRIFT, IM_MIX, IM_SYNC_SOURCE_PW, IM_SYNC_CARRIER_PW,
     IM_SYNC_CARRIER_TUNE}};
static uint32_t published_family, published_fold;

uint32_t instrument_mod_code(uint32_t target)
{
    return target < IM_TARGET_COUNT ? codes[target] : 0;
}

uint32_t instrument_mod_target(uint32_t code)
{
    for (uint32_t id = 1; code && id < IM_TARGET_COUNT; ++id)
        if (codes[id] == code)
            return id;
    return IM_NONE;
}

int instrument_mod_available(uint32_t family, uint32_t target)
{
    return family <= CP_FAMILY_SYNC && target < IM_TARGET_COUNT &&
           (families[target] & (1u << family));
}

uint32_t instrument_mod_legacy(uint32_t family, uint32_t fold_packed, uint32_t mirror)
{
    if (family > CP_FAMILY_SYNC)
        return IM_NONE;
    uint32_t bank = family >= CP_FAMILY_WT ? family - 1u : 0;
    for (uint32_t i = 0; i < sizeof(mirrors); ++i)
        if (mirrors[i] == mirror)
            return bank && i >= 3 && (fold_packed & CP_FOLD_MOD_BANK) ? IM_BIA1 + i - 3
                                                                      : legacy[bank][i];
    return IM_NONE;
}

void instrument_mod_publish(uint32_t family, uint32_t fold_packed)
{
    published_family = family;
    published_fold = fold_packed;
}

uint32_t instrument_mod_param(uint32_t type, uint32_t mirror)
{
    if (type < 16 || type != dkrt_instrument_type() || !dkrt_instrument_generation())
        return IP_HAVE(rtm_mod_param) && type >= 7 ? rtm_mod_param(type, mirror) : UINT32_MAX;
    /* The stock sampler's bank/slot aliases have no meaning for CANOPY. */
    if (mirror == 29 || mirror == 30)
        return 0;
    uint32_t target = instrument_mod_legacy(published_family, published_fold, mirror);
    if (!target)
        return UINT32_MAX;
    return instrument_mod_code(target);
}

int instrument_mod_carrier(uint32_t track)
{
    uint32_t type = dkrt_instrument_type();
    if (track >= 16)
        return 0;
    /* Anchor is the LEA operand of the 0x9a-byte per-track machine row. */
    uint32_t actual = *(volatile const uint8_t *)(uintptr_t)(ip_mod_track_type + 0x9au * track);
    if (actual == type && type >= 16 && instrument_sound_admitted(track) &&
        dkrt_instrument_generation())
        return 2; /* CANOPY also carries exact DEST routes in mirrors 29 and 30. */
    return IP_HAVE(rtm_mod_carrier) && actual >= 7 && rtm_mod_carrier(actual);
}

void instrument_mod_defaults(uint32_t source)
{
    if (!source)
        return;
    for (uint32_t i = 0; i < sizeof(mirrors); ++i)
        *(volatile uint16_t *)(uintptr_t)(source + 0x14 + 2u * mirrors[i]) = 0x4000;
}
