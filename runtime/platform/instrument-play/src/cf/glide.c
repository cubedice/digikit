/* Carry the native pitch delta and target, before stock pitch modulation,
 * in the unused code-transfer payload when the link is idle. */
#include "glide.h"

extern const volatile uintptr_t ip_portamento_target_lit;
extern const volatile uintptr_t ip_portamento_pitch_lit;

enum { GLIDE_MAGIC = 0x504f5239u, GLIDE_CHECK = 0x5d198671u, GLIDE_TRACKS = 16 };

/* Zero selects native sequencer glide. A retired live target is neutral
 * until the next stock onset, even if releasing it changed the raw pitch. */
enum { GLIDE_NEUTRAL = 256 };
static volatile uint8_t glide_pending[GLIDE_TRACKS][32];
static volatile uint16_t glide_owner[GLIDE_TRACKS];
extern uint32_t dkrt_irq_mask(void);
extern void dkrt_irq_restore(uint32_t);

int ip_glide_due_ready(uint32_t track, uint32_t ticket)
{
    return track >= GLIDE_TRACKS || ticket >= LIVE_GLIDE_UNSCOPED ||
           !(glide_pending[track][ticket >> 3] & (1u << (ticket & 7u)));
}

void ip_glide_live_event(uint32_t track, uint32_t ticket, uint32_t kind)
{
    if (track >= GLIDE_TRACKS || ticket >= LIVE_GLIDE_UNSCOPED)
        return;
    uint32_t sr = dkrt_irq_mask();
    if (ticket) {
        volatile uint8_t *pending = &glide_pending[track][ticket >> 3];
        uint8_t mask = (uint8_t)(1u << (ticket & 7u));
        if (kind == LIVE_GLIDE_EXPECT)
            *pending |= mask;
        else
            *pending &= (uint8_t)~mask;
        if (kind == LIVE_GLIDE_ON)
            glide_owner[track] = (uint16_t)ticket;
        else if (kind == LIVE_GLIDE_OFF && glide_owner[track] == ticket)
            glide_owner[track] = GLIDE_NEUTRAL;
    } else if (kind == LIVE_GLIDE_SEQ || kind == LIVE_GLIDE_NEUTRAL) {
        glide_owner[track] = kind == LIVE_GLIDE_SEQ ? 0 : GLIDE_NEUTRAL;
    }
    dkrt_irq_restore(sr);
}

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
    volatile uint16_t *gestures = tags + GLIDE_TRACKS;
    uint32_t tag_word = 0, gesture_word = 0, check = GLIDE_CHECK;
    for (uint32_t i = 0; i < GLIDE_TRACKS; i += 2) {
        uint32_t target_a = target[i], target_b = target[i + 1];
        uint32_t tag_a = pitch_tag(target_a), tag_b = pitch_tag(target_b);
        uint32_t owner_a = glide_owner[i], owner_b = glide_owner[i + 1];
        uint32_t a = pitch[i] - target_a, b = pitch[i + 1] - target_b;
        /* Startup/project transitions can leave a track with no legal pitch.
         * They must not produce a wrapped or arbitrarily large offset. */
        if (!tag_a || owner_a == GLIDE_NEUTRAL || a + 0x7f0000u > 0xfe0000u)
            a = 0;
        if (!tag_b || owner_b == GLIDE_NEUTRAL || b + 0x7f0000u > 0xfe0000u)
            b = 0;
        uint32_t word = ((a >> 8) & 0xffffu) | ((b << 8) & 0xffff0000u);
        put(out + 4 + 2 * i, word);
        check ^= word;

        uint32_t pair = tag_a | (tag_b << 8);
        if (owner_a == GLIDE_NEUTRAL)
            owner_a = LIVE_GLIDE_UNSCOPED;
        if (owner_b == GLIDE_NEUTRAL)
            owner_b = LIVE_GLIDE_UNSCOPED;
        uint32_t gesture_pair = owner_a | (owner_b << 8);
        if (i & 2u) {
            tag_word |= pair << 16;
            put(tags + i - 2u, tag_word);
            gesture_word |= gesture_pair << 16;
            put(gestures + i - 2u, gesture_word);
            check ^= tag_word ^ gesture_word;
        } else {
            tag_word = pair;
            gesture_word = gesture_pair;
        }
    }
    put(gestures + GLIDE_TRACKS, check);
    put(out, GLIDE_MAGIC);
}
