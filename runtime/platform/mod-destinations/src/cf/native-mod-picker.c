#include <stdint.h>

#include "keyboard-mod-dest.h"
#include "canopy-mod-dest.h"

typedef uint32_t (*ParamLookup)(const void *, uint32_t);
typedef const void *(*SoundLookup)(const void *);

extern uint32_t ip_dest_stock_map(const void *set, uint32_t mirror);
extern uint32_t ip_dest_midi_map(const void *set, uint32_t mirror);
extern uint32_t ip_dest_mirror(uint32_t code);
extern void ip_dest_vector_push(void *vector, const uint32_t *code);
extern const uint8_t ip_mod_chord_memory, ip_mod_key, ip_mod_arp_pattern;
extern volatile const uintptr_t tk_vec __asm__("slot.tk_vec") __attribute__((weak));
extern uint32_t instrument_mod_sound_family(const void *native_sound) __attribute__((weak));
extern uint32_t instrument_mod_code(uint32_t target) __attribute__((weak));
extern uint32_t instrument_mod_target(uint32_t code) __attribute__((weak));
extern int instrument_mod_available(uint32_t family, uint32_t target) __attribute__((weak));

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

static uint32_t canopy_dest_family(const void *sound)
{
    if (!sound || !instrument_mod_sound_family || !instrument_mod_target ||
        !instrument_mod_available || !instrument_mod_code)
        return UINT32_MAX;
    return instrument_mod_sound_family(sound);
}

static int keyboard_dest_available(const void *set, uint32_t lfo)
{
    if (lfo >= IM_LFOS || !&tk_vec || !tk_vec)
        return 0;
    ParamLookup lookup = mirror_lookup(set);
    return lookup == ip_dest_stock_map || (lookup == ip_dest_midi_map && lfo < 2);
}

/* Keep retired tags empty, so an old route looks up None without adding
 * an extra None entry to the picker or encoding None as a retired tag. */
static const uint8_t *const keyboard_rows[] = {
    [0] = &ip_mod_chord_memory,
    [TK_MOD_DEST_KEY - TK_MOD_DEST_CHORD_MEMORY] = &ip_mod_key,
    [TK_MOD_DEST_ARP_PATTERN - TK_MOD_DEST_CHORD_MEMORY] = &ip_mod_arp_pattern,
};
enum { KEYBOARD_ROWS = sizeof(keyboard_rows) / sizeof(keyboard_rows[0]) };

static uint32_t keyboard_dest_code(uint32_t raw)
{
    uint32_t i = raw - TK_MOD_DEST_CHORD_MEMORY;
    return i < KEYBOARD_ROWS ? (uint32_t)(uintptr_t)keyboard_rows[i] : 0;
}

static uint32_t keyboard_dest_raw(uint32_t code)
{
    for (uint32_t i = 0; i < KEYBOARD_ROWS; ++i)
        if (code && code == (uint32_t)(uintptr_t)keyboard_rows[i])
            return TK_MOD_DEST_CHORD_MEMORY + i;
    return 0;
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
    uint32_t lfo = lfo_for_mask(mask);
    if (lfo == IM_LFOS)
        return;
    if (keyboard_dest_available(set, lfo)) {
        for (uint32_t i = 0; i < KEYBOARD_ROWS; ++i) {
            uint32_t code = (uint32_t)(uintptr_t)keyboard_rows[i];
            if (code)
                ip_dest_vector_push(vector, &code);
        }
    }

    const void *sound = sound_of(set);
    uint32_t family = canopy_dest_family(sound);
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
    uint32_t keyboard = keyboard_dest_code(raw);
    if (keyboard && keyboard_dest_available(set, 0))
        return keyboard;
    uint32_t target = raw & 0xffu;
    if (target && target < IM_TARGET_COUNT && mirror - IM_CARRIER_FIRST < IM_LFOS) {
        const void *sound = sound_of(set);
        uint32_t family = canopy_dest_family(sound);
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
    uint32_t keyboard = keyboard_dest_raw(code);
    if (keyboard && lfo < IM_LFOS)
        return keyboard;
    uint32_t target = instrument_mod_target ? instrument_mod_target(code) : 0;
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
    if (keyboard_dest_code(raw))
        return keyboard_dest_available(set, lfo);
    uint32_t target = raw & 0xffu;
    if (lfo == IM_LFOS || (raw >> 8) != IM_CARRIER_FIRST + lfo || !target ||
        target >= IM_TARGET_COUNT)
        return 0;
    const void *sound = sound_of(set);
    return canopy_dest_family(sound) != UINT32_MAX && instrument_mod_code(target);
}

uint32_t ip_dest_open(const void *set, uint32_t raw, uint32_t descriptor, uint32_t track)
{
    uint32_t lfo = lfo_for_descriptor(descriptor);
    const void *sound = lfo < IM_LFOS ? sound_of(set) : 0;
    if (keyboard_dest_available(set, lfo) || canopy_dest_family(sound) != UINT32_MAX)
        pending = (DestSelection){set, sound, descriptor, track, raw};
    else
        pending.set = 0;
    return ip_dest_lookup(set, raw);
}

void ip_dest_opened(void)
{
    original = pending;
    pending.set = 0;
}

uint32_t ip_dest_cancel_raw(const uint32_t *context, uint32_t original_code)
{
    const void *set = (const void *)(uintptr_t)context[2];
    if (original.set && original.set == set && original.track == context[1] &&
        original.descriptor == context[0] && original.sound == sound_of(set)) {
        original.set = 0;
        return original.raw;
    }
    return ip_dest_mirror(original_code) << 8;
}
