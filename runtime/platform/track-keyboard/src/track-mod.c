#include "track-service.h"
#include "../../mod-destinations/src/cf/keyboard-mod-dest.h"

extern const uint32_t tk_mod_audio_lfo_literal, tk_mod_midi_lfo_literal;

enum {
    LFO_COUNT = 3,
    LFO_WORDS = 0x28 / sizeof(uint32_t),
    LFO_DEST = 0x18 / sizeof(uint32_t),
    LFO_SAMPLE = 0x1c / sizeof(uint32_t),
    LFO_CHORD_MEMORY = -TK_MOD_DEST_CHORD_MEMORY,
    LFO_KEY = -TK_MOD_DEST_KEY,
    LFO_TONNETZ = -TK_MOD_DEST_TONNETZ,
    LFO_ARP_PATTERN = -TK_MOD_DEST_ARP_PATTERN,
    LFO_FULL_SCALE = 0x8000,
};

static int8_t steps(int32_t sample, int32_t range)
{
    if (!sample)
        return 0;
    if (sample >= LFO_FULL_SCALE)
        return (int8_t)range;
    if (sample <= -LFO_FULL_SCALE)
        return (int8_t)-range;
    int32_t magnitude = sample < 0 ? -sample : sample;
    int32_t amount = (magnitude * range + LFO_FULL_SCALE / 2) >> 15;
    return (int8_t)(sample < 0 ? -amount : amount);
}

void tk_mod_poll(uint8_t track, bool midi)
{
    uintptr_t base = midi ? tk_mod_midi_lfo_literal : tk_mod_audio_lfo_literal - 0x74u;
    const volatile int32_t *state = (const volatile int32_t *)base + track * LFO_COUNT * LFO_WORDS;
    int32_t memory = 0, key = 0, net = 0, pattern = 0;
    unsigned count = midi ? 2 : LFO_COUNT;
    for (unsigned i = 0; i < count; ++i, state += LFO_WORDS) {
        int32_t dest = state[LFO_DEST];
        if (dest < LFO_ARP_PATTERN || dest > LFO_CHORD_MEMORY)
            continue;
        int32_t sample = state[LFO_SAMPLE];
        if (state[LFO_DEST] != dest)
            continue;
        if (dest == LFO_CHORD_MEMORY)
            memory += sample;
        else if (dest == LFO_KEY)
            key += sample;
        else if (dest == LFO_TONNETZ)
            net += sample;
        else
            pattern += sample;
    }
    tk_service_harmony_mod(track, steps(memory, TK_CHORD_MEMORIES), steps(key, 12));
    tk_service_pattern_mod(track, steps(pattern, TK_PATTERN_USER));
    /* Keep the signed sum until the selected path samples it at the grid.
     * Sending zero also releases the last offset if DEST changes. */
    tk_service_net_mod(track, net);
}
