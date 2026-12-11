#include "progression-view.h"
#include "progression-draw.h"
#include "track-service.h"
#include "trig-view.h"

#ifdef __m68k__
#pragma GCC optimize("no-jump-tables")
#endif

#include "dk_fw_view.h"
#include "dk_fw_window.h"

extern uint32_t dkrt_blocks(void);

enum { PROG_GESTURE_BLOCKS = 450 }; /* 0.3 s: a later note starts another recorded chord. */
static TkProgPage progression = {.track = TK_TRACKS, .grid = 4, .playhead = -1};
static uint8_t progression_exit;

uint8_t tk_prog_view_track(void)
{
    return progression.track < TK_TRACKS && tk_trig_visible(progression.track, progression.page)
               ? progression.track
               : TK_TRACKS;
}

uint8_t tk_prog_view_step(void)
{
    return tk_prog_view_track() < TK_TRACKS ? progression.step : TK_STEPS;
}

bool tk_prog_view_is_open(void)
{
    return progression.track < TK_TRACKS;
}

static void progression_close(void)
{
    progression.track = TK_TRACKS;
    progression.learning = progression.recording = progression.gesture = false;
}

void tk_prog_view_reset(void)
{
    progression_close();
    progression.step = 0;
}

bool tk_prog_view_learning(uint8_t track)
{
    return tk_prog_input(&progression) && track < TK_TRACKS && tk_prog_view_track() == track;
}

/* REC notes also sound on the editor's track, as single tones. */
bool tk_prog_view_recording(uint8_t track)
{
    return progression.recording && track < TK_TRACKS && tk_prog_view_track() == track;
}

static void progression_redraw(void)
{
    uint8_t *view = tk_trig_visible(progression.track, progression.page);
    if (view)
        dk_fw_view_invalidate(view);
}

static void notice(const char *text)
{
    dk_fw_window_toast(dk_fw_window_ui_states(), "%s", text);
}

static bool progression_commit(void)
{
    TkChordEdit *chord = &progression.chord;
    if (!chord->voicing.count ||
        !tk_trig_progression_write(progression.step, chord->root, &chord->voicing))
        return false;
    progression.dirty = false;
    progression.saved = true;
    /* A saved chord has a fixed quality: ROOT now transposes it. */
    tk_chord_edit_recognise(chord);
    return true;
}

/* The chord in hand has changed. REC saves it at once. */
static void progression_changed(void)
{
    progression.dirty = true;
    if (progression.recording && !progression_commit())
        notice("CHORDS FULL");
}

static void progression_select(uint8_t step)
{
    TkChordEdit *chord = &progression.chord;
    uint8_t root;
    TkChordMemory voicing;
    progression.step = step;
    progression.learning = progression.dirty = progression.gesture = false;
    tk_chord_edit_key(chord, tk_trig_progression_key(progression.track));
    progression.saved = tk_trig_progression_read(step, true, &root, &voicing);
    if (progression.saved || tk_trig_progression_read(step, false, &root, &voicing))
        tk_chord_edit_take(chord, root, &voicing);
    else
        tk_chord_edit_default(chord);
}

/* Leaving a step keeps its edited chord. NO closes the editor without saving. */
static bool progression_move(uint8_t step)
{
    if (progression.dirty && progression.chord.voicing.count && !progression_commit()) {
        notice("CHORDS FULL");
        return false;
    }
    progression_select(step);
    return true;
}

void tk_prog_view_open(uint8_t *view, uint8_t track, uint32_t page, bool from_builder)
{
    TkBuild shape = {.type = TK_BUILD_MAJ};
    TkRecipe voiced = {0};
    int root = -1;
    bool capture = from_builder && tk_trig_build_display(track, &shape, &root, &voiced) &&
                   root >= 0 && voiced.count;
    tk_chord_view_close();
    tk_trig_encoder_reset();
    progression.track = track;
    progression.page = (uint8_t)page;
    progression.recording = false;
    progression.playhead = -1;
    tk_chord_edit_open(&progression.chord);
    progression_select(progression.step);
    if (capture) {
        tk_chord_edit_capture(&progression.chord, (uint8_t)root, &voiced);
        progression.dirty = true;
    }
    dk_fw_view_invalidate(view);
}

/* The playing step and the pattern length (in the high byte), or -1 while stopped. */
static int progression_now(void)
{
    int now = tk_trig_progression_now();
    progression.playhead = (int16_t)(now < 0 ? -1 : now & 0xff);
    return now;
}

void tk_prog_view_poll(void)
{
    int16_t before = progression.playhead;
    progression_now();
    if (before != progression.playhead)
        progression_redraw();
}

/* A recorded chord lands on the nearest grid line, so a chord played a little
 * early still changes on the beat. Past the end it belongs to the first step. */
static uint8_t progression_record_step(void)
{
    int now = progression_now();
    if (now < 0)
        return progression.step;
    unsigned length = (unsigned)now >> 8, step = (unsigned)now & 0xffu, grid = progression.grid;
    if (!length || length > TK_STEPS)
        length = TK_STEPS;
    unsigned target = (step + grid / 2u) / grid * grid;
    return (uint8_t)(target < length ? target : 0);
}

bool tk_prog_view_note(uint8_t track, uint8_t pitch)
{
    if (!tk_prog_view_learning(track))
        return false;
    if (pitch & 0x80u) { /* A key was released. */
        if (progression.held)
            --progression.held;
        return true;
    }
    /* A key played after all were released starts another chord. */
    bool first = !progression.held;
    if (progression.held < 255)
        ++progression.held;
    if (progression.recording) {
        uint8_t target = progression_record_step();
        uint32_t now = dkrt_blocks();
        if (first || !progression.gesture || target != progression.step ||
            now - progression.gesture_time >= PROG_GESTURE_BLOCKS) {
            progression.step = target;
            first = true;
        }
        progression.gesture = true;
        progression.gesture_time = now;
    }
    switch (tk_chord_edit_note(&progression.chord, pitch, first)) {
    case TK_CHORD_EDIT_SAME:
        return true;
    case TK_CHORD_EDIT_FULL:
        notice("CHORD FULL");
        return true;
    case TK_CHORD_EDIT_CHANGED:
        break;
    }
    progression_changed();
    progression_redraw();
    return true;
}

/* LEARN: the pads and the routed keyboard give notes. The chord in hand stays
 * until the first note replaces it. */
static void progression_learn(void)
{
    progression.learning = !progression.learning;
    progression.recording = false;
    progression.held = 0;
    tk_chord_edit_listen(&progression.chord);
}

unsigned tk_prog_view_pages(void)
{
    int length = tk_trig_progression_edit(TK_PROG_LENGTH, 0, 0);
    return length > 0 && length <= TK_STEPS ? ((unsigned)length + 15u) / 16u : TK_STEPS / 16u;
}

/* KEYBOARD opens the note keys as E does. */
bool tk_prog_view_pad(uint8_t index)
{
    uint8_t track = tk_prog_view_track();
    if (track >= TK_TRACKS)
        return false;
    if (index == 17) {
        progression_learn();
        progression_redraw();
        return true;
    }
    if (index > 16)
        return false;
    if (tk_prog_input(&progression) && index < 16) {
        if (index < 12) {
            tk_prog_view_note(track, (uint8_t)(tk_chord_view_root_base(track) + index));
        } else {
            /* A type key latches as in the chord builder: it also changes the
             * chord a single key gave, and the same key again clears it. */
            if (tk_chord_edit_latch(&progression.chord, (uint8_t)(TK_BUILD_DIM + index - 12u)))
                progression_changed();
            progression_redraw();
        }
    } else {
        uint8_t bank = progression.step / 16u;
        if (index == 16) /* PAGE goes round the pages of the pattern, as in GRID RECORDING. */
            progression_move((uint8_t)(16u * ((bank + 1u) % tk_prog_view_pages())));
        else
            progression_move((uint8_t)(16u * bank + index));
        progression_redraw();
    }
    return true;
}

int tk_prog_view_led(uint32_t logical)
{
    if (logical < LED_TRIG || logical >= LED_PAGE + TK_STEPS / 16u ||
        tk_prog_view_track() >= TK_TRACKS)
        return -1;
    return tk_prog_led(&progression, logical);
}

uint16_t tk_prog_view_chord_name(char name[12])
{
    int now = tk_trig_progression_now();
    return tk_prog_chord_name(name, (uint8_t)(now < 0 ? progression.step : now & 0xff));
}

/* The page stays open only on its own track and page of an active view. A key or an
 * encoder that finds it elsewhere also has the view drawn again. */
static bool progression_matches(uint8_t *view, uint8_t track, uint32_t page, bool active)
{
    if (progression.track >= TK_TRACKS)
        return false;
    if (active && progression.track == track && progression.page == page)
        return true;
    progression_close();
    if (view)
        dk_fw_view_invalidate(view);
    return false;
}

bool tk_prog_view_shown(uint8_t track, uint32_t page, bool active)
{
    return progression_matches(NULL, track, page, active);
}

void tk_prog_view_draw(uint8_t *view, uint8_t *bitmap, uint8_t *font)
{
    tk_prog_draw(&progression, view, bitmap, font);
}

static void progression_memory(void)
{
    TkChordMemory notes;
    if (!tk_trig_progression_memory(progression.track, progression.memory, &notes)) {
        notice("EMPTY MEMORY");
        return;
    }
    tk_chord_edit_voicing(&progression.chord, &notes);
    progression.learning = false;
    progression.dirty = true;
}

static void progression_turn(uint8_t *view, uint8_t knob, int32_t delta)
{
    delta = tk_clamp(delta, -64, 64);
    delta = tk_trig_discrete_delta(delta, progression.track, ALL_PAGES + 1, knob, progression.step);
    if (!delta)
        return;
    switch (knob) {
    case 1:
    case 2:
    case 3:
    case 4:
        /* A to D are the chord's ROOT, TYPE, EXT and VOIC. */
        if (!tk_chord_edit_turn(&progression.chord, (enum TkChordEditControl)(knob - 1u), delta,
                                !progression.saved && !progression.dirty))
            return;
        break;
    case 6:
        progression.memory =
            (uint8_t)tk_clamp(progression.memory + delta, 0, TK_CHORD_MEMORIES - 1);
        progression_memory();
        dk_fw_view_invalidate(view);
        return;
    case 8: {
        /* FILL writes a trig at each change, or also on every bar or beat. */
        static const uint8_t every[] = {0, 16, 4};
        static const char *const names[] = {"FILL AT CHANGES", "FILL EVERY BAR", "FILL EVERY BEAT"};
        unsigned choice = progression.fill == 16 ? 1u : progression.fill == 4 ? 2u : 0u;
        choice = (unsigned)tk_clamp((int)choice + (delta < 0 ? -1 : 1), 0, 2);
        progression.fill = every[choice];
        notice(names[choice]);
        return;
    }
    case 7: {
        /* The record grid in steps: a played chord moves to the nearest multiple. */
        int grid = progression.grid;
        for (int32_t n = delta < 0 ? -delta : delta; n; --n)
            grid = delta < 0 ? (grid > 1 ? grid / 2 : 1) : (grid < 16 ? grid * 2 : 16);
        progression.grid = (uint8_t)grid;
        dk_fw_window_toast(dk_fw_window_ui_states(), "REC GRID %d", grid);
        return;
    }
    default:
        return;
    }
    progression.learning = false;
    progression.dirty = true;
    tk_trig_focus_touch(view + FOCUS_TRACKER, knob - 1u);
    dk_fw_view_invalidate(view);
}

bool tk_prog_view_turn(uint8_t *view, uint8_t track, uint32_t page, bool active, uint32_t knob,
                       int32_t delta)
{
    if (!progression_matches(view, track, page, active) || knob < 1 || knob > 8)
        return false;
    progression_turn(view, (uint8_t)knob, delta);
    return true;
}

/* The step of the change before or after the cursor, or the cursor's own. */
static uint8_t progression_neighbour(int direction)
{
    for (int step = progression.step + direction; step >= 0 && step < TK_STEPS; step += direction) {
        uint8_t root;
        TkChordMemory voicing;
        if (tk_trig_progression_read((uint8_t)step, true, &root, &voicing))
            return (uint8_t)step;
    }
    return progression.step;
}

/* An edit of every chord. The edited step is saved first, so nothing shown is left out. */
static void progression_edit_all(uint8_t edit, int amount, const char *done)
{
    if (progression.dirty && progression.chord.voicing.count)
        progression_commit();
    int result = tk_trig_progression_edit(edit, progression.step, amount);
    uint8_t step = edit == TK_PROG_NUDGE && result >= 0 ? (uint8_t)result : progression.step;
    if (edit != TK_PROG_COPY && (result > 0 || (edit == TK_PROG_NUDGE && !result)))
        progression_select(step);
    notice(result > 0 || (edit == TK_PROG_NUDGE && !result) ? done
           : result == 0                                    ? "NO CHORDS"
                                                            : "NO ROOM");
}

static bool progression_key(uint8_t *view, uint32_t key, uint32_t flags)
{
    TkChordEdit *chord = &progression.chord;
    if (key != KEY_YES && key != KEY_NO && key != KEY_LEFT && key != KEY_RIGHT && key != KEY_UP &&
        key != KEY_DOWN && (key < FIRST_ENCODER_KEY || key >= FIRST_ENCODER_KEY + 8))
        return false;
    if (!(flags & 1u) || (flags & 8u))
        return true;
    if (key == KEY_UP || key == KEY_DOWN) {
        int direction = key == KEY_UP ? 1 : -1;
        if (flags & 2u)
            progression_edit_all(TK_PROG_ROTATE, direction * progression.grid, "CHORDS MOVED");
        else
            progression_edit_all(TK_PROG_TRANSPOSE, direction, "CHORDS TRANSPOSED");
        dk_fw_view_invalidate(view);
        return true;
    }
    if ((key == KEY_LEFT || key == KEY_RIGHT) && (flags & 2u)) {
        progression_edit_all(TK_PROG_NUDGE, key == KEY_LEFT ? -1 : 1, "CHORD MOVED");
        dk_fw_view_invalidate(view);
        return true;
    }
    if ((key == KEY_LEFT || key == KEY_RIGHT) && progression.list) {
        progression_move(progression_neighbour(key == KEY_LEFT ? -1 : 1));
        dk_fw_view_invalidate(view);
        return true;
    }
    if (key == KEY_NO) {
        if (flags & 2u) {
            if (tk_trig_progression_write(progression.step, 0, NULL))
                progression_select(progression.step);
        } else {
            progression_exit = (uint8_t)key;
        }
    } else if (key == KEY_YES) {
        if (progression_commit())
            progression.learning = false;
        else
            notice(chord->voicing.count ? "CHORDS FULL" : "PLAY NOTES");
    } else if (key == KEY_LEFT && progression.step) {
        progression_move((uint8_t)(progression.step - 1u));
    } else if (key == KEY_RIGHT && progression.step + 1u < TK_STEPS) {
        progression_move((uint8_t)(progression.step + 1u));
    } else if (key == FIRST_ENCODER_KEY) {
        /* As a trig in the octave of the track's keys plays it. */
        const TkPatternChord sounds = {.root = chord->root, .voicing = chord->voicing};
        uint8_t pitch = tk_chord_view_root_base(progression.track);
        if (!chord->voicing.count ||
            !tk_trig_progression_audition(progression.track, pitch, &sounds))
            notice("AUDITION UNAVAILABLE");
    } else if (key == FIRST_ENCODER_KEY + 4) {
        progression_learn();
    } else if (key == FIRST_ENCODER_KEY + 5) {
        progression_memory();
    } else if (key == FIRST_ENCODER_KEY + 1) {
        progression.list = !progression.list;
    } else if (key == FIRST_ENCODER_KEY + 2) {
        progression_edit_all(TK_PROG_COPY, 0, "CHORDS COPIED");
    } else if (key == FIRST_ENCODER_KEY + 3) {
        progression_edit_all(TK_PROG_PASTE, 0, "CHORDS PASTED");
    } else if (key == FIRST_ENCODER_KEY + 6) {
        /* REC: a chord played while the pattern runs is saved where it was played. */
        if (progression.dirty && chord->voicing.count)
            progression_commit();
        progression.recording = !progression.recording;
        progression.learning = progression.gesture = false;
        progression.held = 0;
        tk_chord_edit_listen(chord);
    } else if (key == FIRST_ENCODER_KEY + 7) {
        notice(progression.dirty && chord->voicing.count && !progression_commit() ? "CHORDS FULL"
               : tk_trig_progression_fill(progression.track, progression.fill)
                   ? "FILLED EMPTY STEPS"
                   : "FILL UNAVAILABLE");
    }
    dk_fw_view_invalidate(view);
    return true;
}

bool tk_prog_view_key(uint8_t *view, uint8_t track, uint32_t page, bool active, uint32_t key,
                      uint32_t flags)
{
    bool open = progression_matches(view, track, page, active);
    /* NO closes the page as the key comes up: the page takes its press and its release. */
    if (progression_exit == key && progression_exit && !(flags & 1u)) {
        progression_exit = 0;
        progression_close();
        dk_fw_view_invalidate(view);
        return true;
    }
    return open && progression_key(view, key, flags);
}
