#ifndef DK_TK_PERFORMANCE_H
#define DK_TK_PERFORMANCE_H

#include <stdbool.h>
#include <stdint.h>

enum TkStyle {
    TK_STYLE_UP,
    TK_STYLE_DOWN,
    TK_STYLE_ALT,
    TK_STYLE_SLOP,
    TK_STYLE_HARP,
    TK_STYLE_ROLL
};
enum TkPerformancePattern {
    TK_PATTERN_OFF,
    TK_PATTERN_BROKEN,
    TK_PATTERN_POCKET,
    TK_PATTERN_PULSE,
    TK_PATTERN_PICK,
    TK_PATTERN_CASCADE,
    TK_PATTERN_WALTZ,
    TK_PATTERN_SKIP,
    TK_PATTERN_BLOOM,
    TK_PATTERN_USER
};
enum TkHitAction {
    TK_HIT_REST,
    TK_HIT_ROOT,
    TK_HIT_SECOND,
    TK_HIT_THIRD,
    TK_HIT_FOURTH,
    TK_HIT_TOP,
    TK_HIT_ALL,
    TK_HIT_TIE,
    TK_HIT_ADD2,
    TK_HIT_ADD3,
    TK_HIT_ADD4,
    /* Hit actions are stored as bytes. Preserve the original IDs 0..10. */
    TK_HIT_FIFTH,
    TK_HIT_SIXTH,
    TK_HIT_SEVENTH,
    TK_HIT_EIGHTH,
    TK_HIT_NINTH,
    TK_HIT_TENTH,
    TK_HIT_ELEVENTH,
    TK_HIT_TWELFTH,
    TK_HIT_THIRTEENTH,
    TK_HIT_FOURTEENTH,
    TK_HIT_FIFTEENTH,
    TK_HIT_SIXTEENTH
};

static inline bool tk_hit_add(uint8_t action)
{
    return action >= TK_HIT_ADD2 && action <= TK_HIT_ADD4;
}

enum TkFollowRole {
    TK_FOLLOW_ROOT,
    TK_FOLLOW_LOW,
    TK_FOLLOW_HIGH,
    TK_FOLLOW_FULL,
    TK_FOLLOW_UPPER,
    TK_FOLLOW_FIFTH,
    TK_FOLLOW_SECOND,
    TK_FOLLOW_THIRD
};
enum TkSplit { TK_SPLIT_OFF, TK_SPLIT_SCALE, TK_SPLIT_CHORD };

/* Zero velocity inherits the attack. Zero chance is the default (always). */
typedef struct {
    uint8_t action, velocity, chance;
} TkHit;

typedef struct {
    uint8_t style, jitter, velocity, span;
    /* Keep the active ID in the low nibble on ColdFire. Ordinary orders
     * remember the last PATT selection in the other nibble. */
    uint8_t parked_pattern : 4, pattern : 4;
    uint8_t rotation;
    TkHit hit[16];
    uint8_t zone;
    uint8_t split : 2, lead : 6; /* Melody track, one-based or zero for this track. */
    uint8_t source, role;
    int8_t transpose;
    uint8_t gain, legato;
} TkPerformance;

static inline uint8_t tk_pattern_choice(const TkPerformance *p)
{
    return p->pattern ? p->pattern : p->parked_pattern ? p->parked_pattern : TK_PATTERN_BROKEN;
}

TkHit tk_performance_hit(const TkPerformance *p, unsigned step);

#endif
