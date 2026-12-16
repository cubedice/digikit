/* Pattern keyboard, dispatched on the same UI pass as ordinary keyboard
 * events. Keep the physical owner separate from pitch and destination. */
#include "split-play.h"
#include "split-view.h"
#include "track-capture.h"
#include "track-midi.h"
#include "track-pattern-fw.h"
#include "track-memory.h"

#ifdef __m68k__
#pragma GCC optimize("no-jump-tables")
#endif

extern uint32_t dkrt_blocks(void);
extern uint32_t pp_selected_tempo(void);
extern uint8_t tk_chord_view_root_base(uint8_t track);

enum { PANEL = 32, NO_STEP = 255, OWNERS = 2 * TK_INPUT_KEYS };
typedef struct {
    uint32_t address, start;
    uint16_t bpm;
    uint8_t route, key, track, pitch, velocity;
    uint8_t step, anchor, index, cursor;
    bool active;
} Strike;
typedef struct {
    uint8_t root, track, pad;
    TkChordMemory voice;
} Harmony;
static Strike held[OWNERS];
static Harmony last[2];
static uint16_t pads;
static TkSplitKey pressed[16];
static bool pad_change;

static int degree(uint16_t mask, int pitch, unsigned n)
{
    for (; pitch <= 127; ++pitch)
        if (pitch >= 0 && (mask & (1u << (pitch % 12))) && !n--)
            return pitch;
    return -1;
}

static TkChordMemory build_voice(TkBuild build, uint8_t pitch)
{
    TkRecipe recipe = tk_build_chord(build, pitch, TK_BUILD_NOTES);
    TkChordMemory memory = {.count = recipe.count};
    for (unsigned i = 0; i < recipe.count; ++i)
        memory.intervals[i] = recipe.notes[i].interval;
    return memory;
}

/* Resolve shared state once for a whole preview row. Both real presses
 * and the mapped pad labels below use this same pitch and voice resolver. */
typedef struct {
    const TkPattern *pattern;
    const TkPatternChord *change;
    const Harmony *link;
    TkBuild build;
    uint16_t mask;
    uint8_t root;
    int floor;
} Row;

static bool prepare(Row *row, const TkSplitConfig *c, unsigned side, const Strike *s)
{
    const TkSplitRow *r = &c->row[side];
    bool panel = s->route == PANEL;
    row->floor = panel ? tk_chord_view_root_base(r->track) + 12 * r->octave
                       : s->key + 12 * c->transpose[side];
    const TkPattern *p = tk_pattern_fw_read(s->address);
    if (!p || row->floor < 0 || row->floor > 127)
        return false;
    row->pattern = p;
    row->build = p->tracks[r->track].build;
    if (r->mode == TK_ROW_BUILD)
        tk_trig_build_edit(r->track, &row->build);
    if (!row->build.key)
        row->build.key = 1;
    const Harmony *linked = &last[1u - side];
    row->link = NULL;
    if (c->link && linked->voice.count && linked->track == c->row[1u - side].track &&
        (r->mode == TK_ROW_CHRD || r->mode == TK_ROW_ROOT))
        row->link = linked;
    row->change = NULL;
    if (p->chord_count && !row->link &&
        (r->mode == TK_ROW_CHRD ||
         (!panel && (r->mode == TK_ROW_ROOT || r->mode == TK_ROW_PROG)))) {
        int now = tk_trig_progression_now();
        if (now >= 0)
            row->change = tk_pattern_chord_at(p, (uint8_t)now);
        if (!row->change)
            row->change = p->chords;
    }
    if (r->mode == TK_ROW_CHRD) {
        const TkPatternChord *change = row->change;
        uint8_t root = row->link ? row->link->root
                       : change  ? change->root
                                 : (row->build.key - 1u) % 12u;
        TkChordMemory chord = row->link ? row->link->voice
                              : change  ? change->voicing
                                        : build_voice(row->build, 60 + root);
        TkRecipe recipe = tk_memory_recipe(&chord);
        uint16_t mask = tk_recipe_classes(&recipe);
        row->mask = ((mask << root) | (mask >> (12 - root))) & 0xfff;
        row->root = root;
    }
    return true;
}

static bool resolve(const Row *row, const TkSplitRow *r, Strike *s, TkChordMemory *voice,
                    bool preview)
{
    unsigned pad = s->key % 8u;
    bool panel = s->route == PANEL;
    int floor = row->floor;
    int pitch = floor + (panel ? (int)pad : 0);
    const TkPattern *p = row->pattern;
    s->track = r->track;
    if (r->velocity)
        s->velocity = r->velocity;
    TkBuild build = row->build;
    int tonic = (build.key - 1u) % 12u;
    const Harmony *linked = row->link;
    const TkPatternChord *change = row->change;
    if (r->mode == TK_ROW_KEY || r->mode == TK_ROW_BUILD) {
        if (panel || r->mode == TK_ROW_KEY)
            pitch = degree(tk_build_scale(build.key), floor + (panel ? tonic : 0), panel ? pad : 0);
        if (r->mode == TK_ROW_BUILD && pitch >= 0)
            *voice = build_voice(build, (uint8_t)pitch);
    } else if (r->mode == TK_ROW_CHRD) {
        pitch = degree(row->mask, floor + (panel ? row->root : 0), panel ? pad : 0);
    } else if (r->mode == TK_ROW_MEM) {
        if (!tk_trig_progression_memory(r->track, pad % TK_CHORD_MEMORIES, voice)) {
            if (!preview)
                tk_split_notice("EMPTY MEMORY");
            return false;
        }
        pitch = floor + (panel ? tonic + 12 * (int)(pad / TK_CHORD_MEMORIES) : 0);
    } else if (r->mode == TK_ROW_ROOT || r->mode == TK_ROW_PROG) {
        if (panel && p->chord_count)
            change = &p->chords[pad % p->chord_count];
        if (r->mode == TK_ROW_ROOT && linked)
            pitch = floor / 12 * 12 + linked->root + (panel && pad >= 4 ? 12 : 0);
        else if (change) {
            pitch = floor / 12 * 12 + change->root;
            if (r->mode == TK_ROW_PROG)
                *voice = change->voicing;
        } else if (r->mode == TK_ROW_ROOT) {
            pitch = degree(tk_build_scale(build.key), floor + (panel ? tonic : 0), panel ? pad : 0);
        } else {
            if (!preview)
                tk_split_notice("NO PROGRESSION");
            return false;
        }
    } else if (r->mode == TK_ROW_DRUM && panel)
        pitch = 36 + 12 * r->octave + (int)pad;
    if (pitch < 0 || pitch > 127)
        return false;
    s->pitch = (uint8_t)pitch;
    return true;
}

/* Press/release feedback goes straight to the next UI pass. Only a TONES
 * row following the pattern needs transport checks, and only a change
 * of chord (not every step) needs another frame. */
static struct {
    uint32_t address, generation, sampled;
    uint8_t step;
} preview_watch;

bool tk_split_preview_changed(void)
{
    if (pad_change) {
        pad_change = false;
        return true;
    }
    uint32_t now = dkrt_blocks();
    if (now - preview_watch.sampled < 40u)
        return false;
    preview_watch.sampled = now;
    uint32_t address = tk_pattern_fw_selected();
    if (address != preview_watch.address ||
        tk_pattern_fw_generation(address) != preview_watch.generation)
        return true;
    if (preview_watch.step == TK_SPLIT_EMPTY)
        return false;
    const TkPattern *p = tk_pattern_fw_read(address);
    if (!p || !p->chord_count)
        return true;
    int position = tk_trig_progression_now();
    const TkPatternChord *change = position < 0 ? NULL : tk_pattern_chord_at(p, (uint8_t)position);
    return (change ? change : p->chords)->step != preview_watch.step;
}

void tk_split_preview(const TkSplitConfig *config, TkSplitPreview *preview)
{
    Strike s = {.address = tk_pattern_fw_selected(), .route = PANEL};
    preview_watch.address = s.address;
    preview_watch.generation = tk_pattern_fw_generation(s.address);
    preview_watch.step = TK_SPLIT_EMPTY;
    pad_change = false;
    *preview = (TkSplitPreview){.held = pads};
    for (unsigned side = 0; side < 2; ++side) {
        Row row;
        bool ready = prepare(&row, config, side, &s);
        if (ready && row.link) {
            preview->chord = (TkSplitKey){row.link->root, row.link->voice};
            if (row.link->pad < 16)
                preview->linked |= (uint16_t)(1u << row.link->pad);
        } else if (ready && row.change) {
            preview_watch.step = row.change->step;
            if (!preview->chord.voice.count)
                preview->chord = (TkSplitKey){row.change->root, row.change->voicing};
        }
        for (unsigned i = side * 8; i < (side + 1) * 8; ++i) {
            TkSplitKey *key = &preview->key[i];
            s.key = (uint8_t)i;
            if (pads & (1u << i))
                *key = pressed[i]; /* held through later changes of harmony */
            else if (ready && resolve(&row, &config->row[side], &s, &key->voice, true))
                key->pitch = s.pitch;
            else
                key->pitch = TK_SPLIT_EMPTY;
        }
    }
}

/* A single note or a voiced root needs no extra note-list slot. Only a
 * second independent note on the same trig needs a timed PLAY seed. */
static bool record(Strike *s, const TkChordMemory *voice, bool step)
{
    uint8_t cursor = step ? tk_midi_selected_track() : TK_TRACKS;
    TkCaptureGrid grid;
    if (!s->address || !tk_split_grid(step ? cursor : s->track, step, &grid))
        return false;
    TkPattern *p = tk_pattern_fw_get(s->address);
    if (!p)
        return false;
    TkStepAttachment a;
    bool occupied = tk_pattern_step_attachment(p, s->track, grid.step, &a);
    Strike *first = NULL;
    for (unsigned i = 0; i < OWNERS; ++i) {
        Strike *h = &held[i];
        if (h->active && h->address == s->address && h->track == s->track && h->step == grid.step &&
            h->cursor == cursor) {
            first = h;
            break;
        }
    }
    if (first) {
        if (!occupied || voice->count || (a.locks.mask & TK_RECIPE_OVERRIDE) ||
            a.seed.count >= TK_NOTES)
            return false;
        if (!a.seed.count)
            a.seed.notes[a.seed.count++] =
                (TkSeedNote){.pitch = first->pitch, .velocity = first->velocity};
        uint32_t delay = step ? 0 : s->start - first->start;
        s->index = a.seed.count++;
        a.seed.notes[s->index] = (TkSeedNote){.pitch = s->pitch,
                                              .velocity = s->velocity,
                                              .delay_us = (uint32_t)((uint64_t)delay * 2000u / 3u)};
        tk_set_lock(&a.locks, TK_CTL_POLY, 1);
        if (!tk_pattern_set_attachment(p, s->track, grid.step, &a))
            return false;
        s->start = first->start;
        s->anchor = first->anchor;
        s->bpm = first->bpm;
    } else {
        if (occupied ||
            !tk_set_lock(&a.locks, TK_CTL_CHORD, voice->count ? TK_CHORD_USER : TK_CHORD_PLAY))
            return false;
        if (voice->count) {
            a.locks.mask |= TK_RECIPE_OVERRIDE;
            a.locks.user = tk_memory_recipe(voice);
            TkParams params;
            if (!tk_trig_display(s->track, &params) || !params.arp)
                tk_set_lock(&a.locks, TK_CTL_POLY, 1);
        }
        if (!tk_split_native(s->track, grid, s->pitch, s->velocity, 0))
            return false;
        if (!tk_pattern_set_attachment(p, s->track, grid.step, &a)) {
            tk_split_native(s->track, grid, s->pitch, 0, 0);
            return false;
        }
        s->anchor = s->pitch;
        s->bpm = (uint16_t)pp_selected_tempo();
    }
    s->step = grid.step;
    s->cursor = cursor;
    tk_pattern_fw_dirty(s->address);
    return true;
}

static void finish(const Strike *s)
{
    if (s->step == NO_STEP || s->address != tk_pattern_fw_selected())
        return;
    if (s->cursor < TK_TRACKS) {
        for (unsigned i = 0; i < OWNERS; ++i)
            if (held[i].active && held[i].cursor == s->cursor && held[i].step == s->step)
                return;
        tk_split_advance(s->cursor, s->step);
        return;
    }
    uint64_t ticks = (uint64_t)(dkrt_blocks() - s->start) * 2u * s->bpm;
    if (!ticks)
        ticks = 1;
    TkPattern *p = tk_pattern_fw_peek(s->address);
    TkStepAttachment a;
    if (p && tk_pattern_step_attachment(p, s->track, s->step, &a) && s->index < a.seed.count &&
        a.seed.notes[s->index].pitch == s->pitch) {
        a.seed.notes[s->index].gate_ticks = ticks;
        if (tk_pattern_set_attachment(p, s->track, s->step, &a))
            tk_pattern_fw_dirty(s->address);
    }
    if (!tk_split_native(s->track, (TkCaptureGrid){.step = s->step}, s->anchor, s->velocity, ticks))
        tk_split_notice("LEN NOT SET");
}

static void release(Strike *s)
{
    s->active = false;
    tk_service_release(s->track, TK_PANEL, TK_SPLIT_CHANNEL, (uint32_t)(s - held));
    finish(s);
}

static void play(const TkSplitConfig *c, unsigned side, uint8_t route, uint8_t key,
                 uint8_t velocity)
{
    Strike *s = NULL;
    for (unsigned i = 0; i < OWNERS; ++i) {
        if (held[i].active && held[i].route == route && held[i].key == key) {
            if (!velocity)
                release(&held[i]);
            return;
        }
        if (!held[i].active)
            s = &held[i];
    }
    if (!velocity || !s)
        return;
    *s = (Strike){.key = key,
                  .route = route,
                  .velocity = velocity,
                  .step = NO_STEP,
                  .start = dkrt_blocks(),
                  .address = tk_pattern_fw_selected()};
    TkChordMemory chord = {0};
    Row row;
    if (!prepare(&row, c, side, s) || !resolve(&row, &c->row[side], s, &chord, false) ||
        !tk_split_sound(s->track, (uint32_t)(s - held), s->pitch, s->velocity, &chord))
        return;
    s->active = true;
    if (route == PANEL)
        pressed[key] = (TkSplitKey){s->pitch, chord};
    if (chord.count) {
        last[side] =
            (Harmony){s->pitch % 12u, s->track, route == PANEL ? key : TK_SPLIT_EMPTY, chord};
        pad_change = true;
    }
    uint32_t mode = tk_capture_midi_mode();
    if ((!c->record || c->record == side + 1u) &&
        (mode == TK_CAPTURE_LIVE || mode == TK_CAPTURE_STEP) &&
        !record(s, &chord, mode == TK_CAPTURE_STEP))
        tk_split_notice("STEP UNAVAILABLE");
}

bool tk_split_pad(uint8_t pad, bool down, bool keyboard)
{
    if (pad >= 16)
        return false;
    uint16_t bit = (uint16_t)(1u << pad);
    if (!down) {
        if (!(pads & bit))
            return false;
        pads &= (uint16_t)~bit;
        pad_change = true;
        play(NULL, 0, PANEL, pad, 0);
        return true;
    }
    if (pads & bit)
        return true;
    TkSplitConfig c;
    if ((!keyboard && !tk_split_visible()) || !tk_split_settings(&c, false) || !c.enabled)
        return false;
    pads |= bit;
    pressed[pad] = (TkSplitKey){.pitch = TK_SPLIT_EMPTY};
    pad_change = true;
    play(&c, pad / 8u, PANEL, pad, 100);
    return true;
}

int tk_split_led(uint8_t pad, bool keyboard)
{
    TkSplitConfig c;
    if (pad >= 16 || (!keyboard && !tk_split_visible()) || !tk_split_settings(&c, false) ||
        !c.enabled)
        return -1;
    /* Steady panel palette (finding 122). Dim white can look unlit on
     * hardware, and 0x41 is yellow. Use stock TRIG red while held. */
    enum { WHITE = 0x71, BLUE = 0x31, RED = 0x11 };
    return (pads & (1u << pad)) ? RED : pad < 8 ? WHITE : BLUE;
}

void tk_split_midi(uint8_t route, uint8_t pitch, uint8_t velocity)
{
    TkSplitConfig c;
    if (!velocity)
        play(NULL, 0, route, pitch, 0);
    else if (!tk_split_learn(pitch) && tk_split_settings(&c, false) && c.enabled && c.point)
        play(&c, pitch < c.point, route, pitch, velocity);
}

void tk_split_disconnect(uint8_t route)
{
    for (unsigned i = 0; i < OWNERS; ++i)
        if (held[i].active && held[i].route == route)
            release(&held[i]);
}

void tk_split_cancel(void)
{
    for (unsigned i = 0; i < OWNERS; ++i)
        if (held[i].active)
            release(&held[i]);
    memset(last, 0, sizeof last);
    pads = 0;
    pad_change = true;
}
