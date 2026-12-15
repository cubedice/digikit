#ifndef DK_TRACK_CONFIG_H
#define DK_TRACK_CONFIG_H

#include "track-keyboard.h"

enum TkControl {
    TK_CTL_ARP,
    TK_CTL_POLY,
    TK_CTL_ORDER,
    TK_CTL_GATE,
    TK_CTL_RATE,
    TK_CTL_OCTAVES,
    TK_CTL_SWING,
    TK_CTL_RESET,
    TK_CTL_CHORD,
    TK_CTL_VOICING,
    TK_CTL_STRUM,
    TK_CTL_FOLLOW_OCTAVE, /* OCT of a track that follows the pattern's chords. */
    TK_CTL_VOICES,        /* The controls before VCES can be locked on a step. */
    TK_CONTROL_COUNT
};

#define TK_TRACKS 16
#define TK_STEPS 128
/* A step never locks VCES: its bit marks a step that holds its own chord notes. Stored
 * records have it there too. */
#define TK_RECIPE_OVERRIDE (1u << TK_CTL_VOICES)

typedef struct {
    TkParams params;
    TkRecipe user;
    uint16_t helpers;
    int8_t selector_octave, selector_channel;
    uint8_t canopy_mix;
    bool override;
    TkBuild build;
    TkChordMemory memory[TK_CHORD_MEMORIES];
    uint8_t selected_memory; /* Zero for BUILD controls, or one-based slot. */
    TkPerformance performance;
} TkTrackConfig;

static inline bool tk_performance_valid(const TkPerformance *p)
{
    if (p->style > TK_STYLE_ROLL || p->jitter > 100 || p->velocity > 127 || p->span > 3 ||
        p->pattern > TK_PATTERN_USER || p->parked_pattern > TK_PATTERN_USER ||
        (p->pattern && p->parked_pattern) || p->rotation > 15 || p->zone > 10 ||
        p->split > TK_SPLIT_CHORD || p->lead > TK_TRACKS || p->source > TK_TRACKS ||
        p->role > TK_FOLLOW_THIRD || p->transpose < -3 || p->transpose > 3 || p->gain > 127 ||
        p->legato > 1)
        return false;
    for (unsigned i = 0; i < 16; ++i)
        if (p->hit[i].action > TK_HIT_SIXTEENTH || p->hit[i].velocity > 127 ||
            p->hit[i].chance > 100)
            return false;
    return true;
}

static inline bool tk_hit_used(TkHit hit)
{
    return hit.action || hit.velocity || hit.chance;
}

static inline bool tk_performance_used(const TkPerformance *p)
{
    if (p->style || p->jitter || p->velocity || p->span || p->pattern || p->parked_pattern ||
        p->rotation || p->zone || p->split || p->lead || p->source || p->role || p->transpose ||
        p->gain || p->legato)
        return true;
    for (unsigned i = 0; i < 16; ++i)
        if (tk_hit_used(p->hit[i]))
            return true;
    return false;
}

/* Track numbers on the panel are one-based. A chain may end at OFF, but
 * must never run back to this track or enter a loop of other tracks. */
static inline bool tk_follow_path_valid(const uint8_t *sources, uint8_t track, uint8_t source)
{
    if (track >= TK_TRACKS)
        return false;
    uint16_t seen = (uint16_t)(1u << track);
    while (source) {
        if (source > TK_TRACKS || (seen & (1u << (source - 1u))))
            return false;
        seen |= (uint16_t)(1u << (source - 1u));
        source = sources[source - 1u];
    }
    return true;
}

static inline bool tk_follow_valid(const TkTrackConfig *configs, uint8_t track, uint8_t source)
{
    uint8_t sources[TK_TRACKS];
    for (unsigned i = 0; i < TK_TRACKS; ++i)
        sources[i] = configs[i].performance.source;
    return tk_follow_path_valid(sources, track, source);
}

typedef struct {
    uint16_t mask;
    int16_t values[TK_CTL_VOICES];
    TkRecipe user;
} TkStepLocks;

TkTrackConfig tk_track_defaults(void);
bool tk_get_control(const TkParams *params, enum TkControl control, int *value);
bool tk_set_control(TkParams *params, enum TkControl control, int value);
bool tk_set_lock(TkStepLocks *locks, enum TkControl control, int value);
void tk_clear_lock(TkStepLocks *locks, enum TkControl control);
bool tk_resolve_step(const TkTrackConfig *config, const TkStepLocks *locks, TkParams *params,
                     TkRecipe *user);

/* The firmware supplies masks for audio tracks, empty tracks and existing claims. */
bool tk_assign_helpers(TkTrackConfig *config, uint8_t owner, uint16_t request, uint16_t audio,
                       uint16_t empty, uint16_t already_reserved);

/* Versioned fixed-width TKEY record. Performance has a separate sparse
 * block in TKPT so it never widens legacy rows on other tracks. */
#define TK_CONFIG_V1_BYTES 64
#define TK_CONFIG_V2_BYTES 68
#define TK_CONFIG_V3_BYTES 72
#define TK_CONFIG_BYTES (TK_CONFIG_V3_BYTES + 1 + TK_CHORD_MEMORIES * (1 + TK_BUILD_NOTES))
#define TK_PERFORMANCE_ROW_BYTES 15
#define TK_PERFORMANCE_BYTES (2 + TK_TRACKS * (TK_PERFORMANCE_ROW_BYTES + 16 * 3))

static inline bool tk_config_has_memories(const TkTrackConfig *config)
{
    if (config->selected_memory)
        return true;
    for (unsigned slot = 0; slot < TK_CHORD_MEMORIES; ++slot)
        if (config->memory[slot].count)
            return true;
    return false;
}
bool tk_config_encode(const TkTrackConfig *config, uint8_t *data, size_t size);
bool tk_config_decode(TkTrackConfig *config, const uint8_t *data, size_t size);
size_t tk_performance_size(const TkPerformance *p);
size_t tk_performance_encode(const TkPerformance *p, uint8_t *data, size_t size);
size_t tk_performance_decode(TkPerformance *p, const uint8_t *data, size_t size);

#endif
