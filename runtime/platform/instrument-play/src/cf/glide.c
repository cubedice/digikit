/* Carry the native pitch delta and target, before stock pitch modulation,
 * in the unused code-transfer payload when the link is idle. */
#include <stdint.h>

extern const volatile uintptr_t ip_portamento_target_lit;
extern const volatile uintptr_t ip_portamento_pitch_lit;

enum { GLIDE_MAGIC = 0x504f5238u, GLIDE_CHECK = 0x5d198671u, GLIDE_TRACKS = 16 };

static void put(volatile uint16_t *out, uint32_t word)
{
    out[0] = (uint16_t)word;
    out[2] = (uint16_t)(word >> 16);
}

/* Zero identifies an invalid target. The stock array stores signed Q16 notes. */
static uint32_t pitch_tag(uint32_t pitch)
{
    return pitch <= 0x7f7fffu ? 1u + ((pitch + 0x8000u) >> 16) : 0;
}

void ip_write_glide_frame(uintptr_t tx, uint32_t entry)
{
    volatile uint16_t *out = (volatile uint16_t *)(tx + 4u * entry + 2u);
    const volatile uint32_t *target = (const volatile uint32_t *)ip_portamento_target_lit;
    const volatile uint32_t *pitch = (const volatile uint32_t *)ip_portamento_pitch_lit;
    volatile uint16_t *tags = out + 4 + 2 * GLIDE_TRACKS;
    uint32_t tag_word = 0, check = GLIDE_CHECK;
    for (uint32_t i = 0; i < GLIDE_TRACKS; i += 2) {
        uint32_t target_a = target[i], target_b = target[i + 1];
        uint32_t tag_a = pitch_tag(target_a), tag_b = pitch_tag(target_b);
        uint32_t a = pitch[i] - target_a, b = pitch[i + 1] - target_b;
        /* Startup/project transitions can leave a track with no legal pitch.
         * They must not produce a wrapped or arbitrarily large offset. */
        if (!tag_a || a + 0x7f0000u > 0xfe0000u)
            a = 0;
        if (!tag_b || b + 0x7f0000u > 0xfe0000u)
            b = 0;
        uint32_t word = ((a >> 8) & 0xffffu) | ((b << 8) & 0xffff0000u);
        put(out + 4 + 2 * i, word);
        check ^= word;

        uint32_t pair = tag_a | (tag_b << 8);
        if (i & 2u) {
            tag_word |= pair << 16;
            put(tags + i - 2u, tag_word);
            check ^= tag_word;
        } else {
            tag_word = pair;
        }
    }
    put(tags + GLIDE_TRACKS, check);
    put(out, GLIDE_MAGIC);
}
