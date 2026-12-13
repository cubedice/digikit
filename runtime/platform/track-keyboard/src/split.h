#ifndef DK_TK_SPLIT_H
#define DK_TK_SPLIT_H

#include "track-config.h"

enum TkRowMode {
    TK_ROW_CHRM,
    TK_ROW_KEY,
    TK_ROW_CHRD,
    TK_ROW_BUILD,
    TK_ROW_PROG,
    TK_ROW_ROOT,
    TK_ROW_MEM,
    TK_ROW_DRUM,
    TK_ROW_COUNT
};

typedef struct {
    uint8_t track, mode; /* Zero-based destination, TkRowMode. */
    int8_t octave;
    uint8_t velocity; /* Zero inherits the key velocity. */
} TkSplitRow;

typedef struct {
    TkSplitRow row[2]; /* Upper, lower. */
    uint8_t enabled, point, link,
        record; /* Point 0 disables MIDI split. Record both/upper/lower. */
    int8_t transpose[2];
} TkSplitConfig;

static inline TkSplitConfig tk_split_defaults(uint8_t track)
{
    return (TkSplitConfig){.row = {{(uint8_t)((track + 1u) % TK_TRACKS), TK_ROW_CHRD, 1, 0},
                                   {track, TK_ROW_BUILD, 0, 0}},
                           .point = 60,
                           .link = 1};
}

/* A pristine pattern follows the active track until the first edit. Turning
 * Split off retains its destinations, independently of per-track settings. */
static inline bool tk_split_used(const TkSplitConfig *s)
{
    if (s->enabled || s->point || s->link || s->record)
        return true;
    for (unsigned i = 0; i < 2; ++i) {
        const TkSplitRow *r = &s->row[i];
        if (r->track || r->mode || r->octave || r->velocity || s->transpose[i])
            return true;
    }
    return false;
}

static inline bool tk_split_valid(const TkSplitConfig *s)
{
    if (s->enabled > 1 || s->point > 127 || s->link > 1 || s->record > 2)
        return false;
    if (s->row[0].track == s->row[1].track)
        return !tk_split_used(s); /* Only a pristine pattern has no destinations. */
    for (unsigned i = 0; i < 2; ++i) {
        const TkSplitRow *r = &s->row[i];
        if (r->track >= TK_TRACKS || r->mode >= TK_ROW_COUNT || r->velocity > 127 ||
            r->octave < -3 || r->octave > 3 || s->transpose[i] < -3 || s->transpose[i] > 3)
            return false;
    }
    return true;
}

#endif
