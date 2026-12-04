#include <stdint.h>

#include "src-mod.h"

typedef uint32_t (*ParamLookup)(const void *, uint32_t);
typedef const void *(*SoundLookup)(const void *);

extern uint32_t ip_dest_stock_map(const void *set, uint32_t mirror);
extern uint32_t ip_dest_mirror(uint32_t code);
extern void ip_dest_vector_push(void *vector, const uint32_t *code);

typedef struct {
    uint32_t *begin;
    uint32_t *end;
    uint32_t *limit;
} DestVector;

typedef struct {
    const void *set;
    const void *sound;
    uint32_t descriptor;
    uint32_t track;
    uint32_t raw;
} DestSelection;

/* Opening the next popup can cancel the previous one before constructing
 * the new view. Keep the incoming route separate from the original route. */
static DestSelection pending;
static DestSelection original;

static ParamLookup mirror_lookup(const void *set)
{
    const uintptr_t *table = *(const uintptr_t *const *)set;
    return (ParamLookup)table[20];
}

static const void *sound_of(const void *set)
{
    if (mirror_lookup(set) != ip_dest_stock_map)
        return 0;
    const void *object = ((const void *const *)set)[4];
    if (!object)
        return 0;
    const uintptr_t *table = *(const uintptr_t *const *)object;
    return ((SoundLookup)table[10])(object);
}

static uint32_t lfo_for_mask(uint32_t mask)
{
    switch (mask) {
    case 0x1e00:
        return 0;
    case 0xe00:
        return 1;
    case 0x600:
        return 2;
    default:
        return IM_LFOS;
    }
}

static uint32_t lfo_for_descriptor(uint32_t descriptor)
{
    switch (descriptor) {
    case 0x4e:
        return 0;
    case 0x58:
        return 1;
    case 0x62:
        return 2;
    default:
        return IM_LFOS;
    }
}

void ip_dest_append(DestVector *vector, const void *set, uint32_t mask)
{
    if (lfo_for_mask(mask) == IM_LFOS)
        return;
    const void *sound = sound_of(set);
    uint32_t family = sound ? instrument_mod_sound_family(sound) : UINT32_MAX;
    if (family == UINT32_MAX)
        return;

    /* Drop the old per-bank CANOPY descriptors before adding the current
     * family's catalog. The native sort that follows keeps the SRC group. */
    uint32_t *write = vector->begin;
    for (const uint32_t *read = vector->begin; read != vector->end; ++read)
        if (!instrument_mod_target(*read))
            *write++ = *read;
    vector->end = write;
    for (uint32_t target = 1; target < IM_TARGET_COUNT; ++target) {
        if (!instrument_mod_available(family, target))
            continue;
        uint32_t code = instrument_mod_code(target);
        if (code)
            ip_dest_vector_push(vector, &code);
    }
}

uint32_t ip_dest_lookup(const void *set, uint32_t raw)
{
    uint32_t mirror = (uint32_t)((int32_t)raw >> 8);
    uint32_t target = raw & 0xffu;
    if (target && target < IM_TARGET_COUNT && mirror - IM_CARRIER_FIRST < IM_LFOS) {
        const void *sound = sound_of(set);
        uint32_t family = sound ? instrument_mod_sound_family(sound) : UINT32_MAX;
        if (family != UINT32_MAX) {
            if (!instrument_mod_available(family, target))
                return mirror_lookup(set)(set, 0);
            uint32_t code = instrument_mod_code(target);
            if (code)
                return code;
        }
    }
    return mirror_lookup(set)(set, mirror);
}

static uint32_t encode(uint32_t code, uint32_t lfo)
{
    uint32_t target = instrument_mod_target(code);
    if (target && lfo < IM_LFOS)
        return ((IM_CARRIER_FIRST + lfo) << 8) | target;
    return ip_dest_mirror(code) << 8;
}

uint32_t ip_dest_encode(uint32_t code, uint32_t mask)
{
    return encode(code, lfo_for_mask(mask));
}

uint32_t ip_dest_encode_parameter(uint32_t code, uint32_t descriptor)
{
    return encode(code, lfo_for_descriptor(descriptor));
}

uint32_t ip_dest_valid(const void *set, uint32_t descriptor, uint32_t raw)
{
    uint32_t lfo = lfo_for_descriptor(descriptor);
    uint32_t target = raw & 0xffu;
    if (lfo == IM_LFOS || (raw >> 8) != IM_CARRIER_FIRST + lfo || !target ||
        target >= IM_TARGET_COUNT)
        return 0;
    const void *sound = sound_of(set);
    return sound && instrument_mod_sound_family(sound) != UINT32_MAX && instrument_mod_code(target);
}

uint32_t ip_dest_open(const void *set, uint32_t raw, uint32_t descriptor, uint32_t track)
{
    const void *sound = lfo_for_descriptor(descriptor) < IM_LFOS ? sound_of(set) : 0;
    if (sound && instrument_mod_sound_family(sound) != UINT32_MAX)
        pending = (DestSelection){set, sound, descriptor, track, raw};
    else
        pending.sound = 0;
    return ip_dest_lookup(set, raw);
}

void ip_dest_opened(void)
{
    original = pending;
    pending.sound = 0;
}

uint32_t ip_dest_cancel_raw(const uint32_t *context, uint32_t original_code)
{
    const void *set = (const void *)(uintptr_t)context[2];
    if (original.sound && original.set == set && original.track == context[1] &&
        original.descriptor == context[0] && original.sound == sound_of(set)) {
        original.sound = 0;
        return original.raw;
    }
    return ip_dest_mirror(original_code) << 8;
}
