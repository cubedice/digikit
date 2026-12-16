#include "progression-view.h"
#include "progression-draw.h"
#include "pattern-page.h"
#include "split-view.h"
#include "tonnetz.h"
#include "track-memory.h"
#include "track-service.h"
#include "trig-view.h"

#ifdef __m68k__
#pragma GCC optimize("no-jump-tables")
#endif

#include "dk_fw_input.h"
#include "dk_fw_view.h"
#include "dk_fw_window.h"

extern uint32_t dkrt_blocks(void);

enum {
    PROG_FUNC = 17,
    FOLD_FRAME_BLOCKS = 40, /* 26.7 ms per frame on the existing 1500 Hz clock. */
    PROG_GESTURE_BLOCKS = 450
}; /* 0.3 s: a later note starts another recorded chord. */
static TkProgPage progression = {.track = TK_TRACKS, .playhead = -1, .jump_length = 4};
static uint8_t progression_exit;
static uint32_t focus_time;
static bool show_edit;
static bool keys_preview;
static bool rec_down, rec_combo, step_played, marks_dirty;
static uint8_t step_mode = PROG_STEP;
static const char *panel_notice;
static uint32_t notice_since;
enum { NOTICE_BLOCKS = 3000 }; /* Two seconds on the 1500 Hz clock. */
static uint8_t grid_press = TK_STEPS;
static uint32_t grid_since;
enum { GRID_HOLD_BLOCKS = 375 }; /* 250 ms at 1500 Hz */

static void local_record(bool on)
{
    progression.recording = on;
    progression.live.keys = 0;
    step_played = false;
    if (on) {
        progression.step_keyboard = false;
        progression.step_record = PROG_STEP_OFF;
        progression.grid_recording = false;
        progression.list = false;
    }
}
/* The panel and MIDI can hold the same pitch independently. A release
 * from before a transport or input change must not end a newer chord. */
static struct {
    uint8_t presses[128], distinct, pad_pitch[12];
} held;

static uint8_t *editor_view(void)
{
    if (progression.track >= TK_TRACKS)
        return NULL;
    return progression.page == TK_PATTERN_PAGE
               ? tk_pattern_page_visible()
               : tk_trig_visible(progression.track, progression.page);
}

uint8_t tk_prog_view_track(void)
{
    return editor_view() ? progression.track : TK_TRACKS;
}

uint8_t tk_prog_view_step(void)
{
    return tk_prog_view_track() < TK_TRACKS ? progression.step : TK_STEPS;
}

uint8_t tk_prog_view_display_step(void)
{
    /* PAGE identifies the bank under the pads. Only audition takes them over. */
    return tk_prog_preview(&progression) ? progression.preview.step : progression.step;
}

bool tk_prog_view_is_open(void)
{
    return progression.track < TK_TRACKS;
}

/* A late key-up must never cut off A's audition or a running sequence. */
static void stop_keys_preview(void)
{
    if (keys_preview) {
        keys_preview = false;
        tk_notes_stop_audition();
    }
}

static void clear_held(void)
{
    if (held.distinct)
        memset(&held, 0, sizeof held);
    progression.gesture = false;
    step_played = false;
    grid_press = TK_STEPS;
}

static void reset_input(void)
{
    stop_keys_preview();
    progression.learning = false;
    clear_held();
    tk_chord_edit_listen(&progression.chord);
}

static void clear_move(void)
{
    progression.move = progression.fold = 0;
}

static void stop_preview(void)
{
    if (progression.playing) {
        local_record(false);
        progression.playing = false;
        clear_held();
    }
    if (progression.preview.length) {
        progression.preview.length = 0;
        tk_notes_stop_audition();
    }
}

static void progression_close(void)
{
    panel_notice = NULL;
    progression.live.keys = 0;
    show_edit = false;
    stop_preview();
    if (progression.track < TK_TRACKS && progression.page == TK_PATTERN_PAGE)
        tk_pattern_page_close();
    if (tk_prog_map_input(&progression) ||
        (progression.track < TK_TRACKS && progression.page == TK_PATTERN_PAGE))
        tk_notes_stop_audition();
    reset_input();
    progression.recording = progression.grid_recording = false;
    progression.step_record = PROG_STEP_OFF;
    progression.step_keyboard = false;
    rec_down = rec_combo = false;
    progression.track = TK_TRACKS;
    progression.alternate = false;
    clear_move();
    progression.input = 0;
    progression_exit = progression.focus = 0;
    progression.list = false;
}

void tk_prog_view_reset(void)
{
    tk_pattern_page_pending = false;
    tk_split_view_close();
    progression_close();
    progression.step = 0;
}

static void progression_redraw(void)
{
    uint8_t *view = editor_view();
    if (view)
        dk_fw_view_invalidate(view);
}

/* A hand on the editor takes priority over the read-only playback view. */
static void reveal_editor(void)
{
    if (progression.playhead >= 0) {
        progression.live.keys = 0;
        show_edit = true;
        focus_time = dkrt_blocks();
    }
}

void tk_prog_view_dismiss(void)
{
    progression_redraw();
    progression_close();
}

/* A different sound for the same pattern. Never reselect the cursor, which
 * would replace the draft, or commit it just to hear another track. */
static void select_track(uint8_t track)
{
    if (track >= TK_TRACKS || track == progression.track)
        return;
    stop_preview();
    keys_preview = false;
    tk_notes_stop_audition();
    tk_trig_encoder_reset();
    clear_held();
    progression.track = track;
    tk_chord_edit_key(&progression.chord, tk_trig_progression_key(track));
    progression_redraw();
}

const char *tk_prog_view_notice(void)
{
    return panel_notice;
}

/* The opaque pattern view covers the stock help bubble. Keep the literal
 * here only for that view, so it cannot surface on a later parameter page. */
static void notice(const char *text)
{
    if (progression.page == TK_PATTERN_PAGE) {
        panel_notice = text;
        notice_since = dkrt_blocks();
        progression_redraw();
    } else
        dk_fw_window_toast(dk_fw_window_ui_states(), "%s", text);
}

/* Only the local recorder owns writes. A running pattern, a draft, or
 * holding RECORD as a modifier must never arm the progression by itself. */
static bool record_step(uint8_t step, const TkChordEdit *chord)
{
    if (!tk_prog_armed(&progression) ||
        !tk_trig_progression_write(step, chord ? chord->root : 0, chord ? &chord->voicing : NULL))
        return false;
    marks_dirty = true;
    return true;
}

static bool progression_commit(void)
{
    TkChordEdit *chord = &progression.chord;
    if (!chord->voicing.count || !record_step(progression.step, chord))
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

static TkPatternChord draft(void)
{
    return (TkPatternChord){.root = progression.chord.root, .voicing = progression.chord.voicing};
}

static void set_home(void)
{
    progression.home = draft();
    /* GRID and STEP temporarily lend MAP's pads to the cursor. The first
     * move after KEYBOARD must already match the chord selected there. */
    if (progression.input != PROG_LEARN)
        progression.pads = tk_net_pads(&progression.home.voicing);
}

/* The service advances the progression even between UI frames. Capture
 * directly at that cursor, never at the selected track's sequencer step. */
static int record_position(void)
{
    if (!progression.recording)
        return -1;
    int step = tk_trig_progression_edit(TK_PROG_PREVIEW_STEP, 0, 0);
    if (step >= 0 && step < progression.preview.length)
        return step;
    stop_preview();
    return -1;
}

bool tk_prog_view_learning(uint8_t track)
{
    /* MIDI remains available while the panel is selecting steps. */
    return track < TK_TRACKS && tk_prog_view_track() == track &&
           (progression.step_record || tk_prog_input(&progression));
}

bool tk_prog_view_recording(uint8_t track)
{
    return track < TK_TRACKS && tk_prog_view_track() == track && progression.recording;
}

static void progression_select(uint8_t step)
{
    TkChordEdit *chord = &progression.chord;
    uint8_t root;
    TkChordMemory voicing;
    stop_keys_preview();
    clear_held();
    progression.step = step;
    if (!progression.grid_recording)
        progression.learning = false;
    progression.dirty = false;
    tk_chord_edit_key(chord, tk_trig_progression_key(progression.track));
    progression.saved = tk_trig_progression_read(step, true, &root, &voicing);
    if (progression.saved || tk_trig_progression_read(step, false, &root, &voicing))
        tk_chord_edit_take(chord, root, &voicing);
    else
        tk_chord_edit_default(chord);
    set_home();
    clear_move();
    progression.focus = 0;
}

/* Outside recording, moving the cursor discards the unrecorded draft. */
static bool progression_move(uint8_t step)
{
    /* In GRID, PAGE and the arrows move the destination, never the stamp. */
    if (progression.step_record) {
        int length = tk_trig_progression_edit(TK_PROG_LENGTH, 0, 0);
        if (step >= length)
            return false;
        stop_keys_preview();
        clear_held();
        if (step != progression.step)
            progression.dirty = false;
        progression.step = step;
        uint8_t root;
        TkChordMemory voicing;
        progression.saved = tk_trig_progression_read(step, true, &root, &voicing);
        if (progression.saved)
            progression_select(step);
        return true;
    }
    if (progression.grid_recording) {
        /* Moving the stamp is never an edit of the destination. */
        if (step != progression.step)
            progression.dirty = false;
        progression.step = step;
        return true;
    }
    progression_select(step);
    return true;
}

void tk_prog_view_open(uint8_t *view, uint8_t track, uint32_t page, bool from_builder)
{
    TkRecipe voiced = {0};
    int root = -1;
    bool capture =
        from_builder && tk_trig_chord_capture(track, &root, &voiced) && root >= 0 && voiced.count;
    tk_chord_view_close();
    tk_trig_encoder_reset();
    progression_close();
    progression.track = track;
    progression.page = (uint8_t)page;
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
    int16_t step = (int16_t)(now < 0 ? -1 : now & 0xff);
    /* Track boundaries even while the draft temporarily hides the map. */
    if (step != progression.playhead)
        progression.live.since = dkrt_blocks();
    progression.playhead = step;
    if (step < 0)
        show_edit = false;
    return now;
}

/* The sequencer owns chord changes. Elapsed time only interpolates the last
 * part of a step, so a late poll, seek or tempo change can't advance a chord. */
static bool follow_transport(bool refresh, int before)
{
    if (progression.playhead < 0 || progression.playing || progression.step_record ||
        progression.grid_recording || held.distinct || progression.list || progression.move ||
        progression.focus || progression.alternate || show_edit) {
        progression.live.keys = 0;
        return refresh;
    }
    TkNetCamera *camera = &progression.live.camera;
    if (refresh) {
        TkPatternChord *chord = &progression.live.chord;
        bool continuing = progression.live.keys && progression.playhead > before &&
                          progression.playhead < progression.live.end;
        if (!tk_trig_progression_read(TK_PROG_CURRENT, false, &chord->root, &chord->voicing)) {
            progression.live.keys = 0;
            return true;
        }
        progression.live.keys = tk_pattern_chord_classes(chord);
        if (progression.input == PROG_LEARN)
            return true;
        int span = tk_trig_progression_edit(TK_PROG_PLAY_SPAN, 0, 0);
        progression.live.step_ms = span > 0 ? (uint16_t)(span >> 16) : 0;
        /* Keep the frame across steps of a held chord. A tempo cut can
         * extend the wait for the change, but must never rewind a fold. */
        if (!continuing || (uint16_t)span != (progression.live.end << 8 | chord->step)) {
            chord->step = (uint8_t)span;
            progression.live.end = (uint8_t)((unsigned)span >> 8);
            TkPatternChord next;
            TkNetTriangle to = {0};
            if (progression.live.step_ms &&
                tk_trig_progression_read(TK_PROG_NEXT, false, &next.root, &next.voicing))
                to = tk_net_triangle(next.root, &next.voicing);
            *camera = tk_net_camera(tk_net_triangle(chord->root, &chord->voicing), to);
        }
    }
    if (!progression.live.keys || progression.input == PROG_LEARN || !camera->motion)
        return refresh;
    unsigned end = progression.live.end, ms = progression.live.step_ms;
    unsigned duration = (end - progression.live.chord.step) * ms;
    unsigned remaining = (end - progression.playhead) * ms;
    unsigned elapsed = (dkrt_blocks() - progression.live.since) * 2u / 3u;
    return tk_net_camera_advance(camera, duration, remaining > elapsed ? remaining - elapsed : 1) ||
           refresh;
}

/* Sample the current frame instead of queuing redraws. A missed poll
 * skips to the right position, even across a block counter wrap. */
static bool update_move(void)
{
    if (!progression.move)
        return false;
    uint32_t age = dkrt_blocks() - progression.gesture_time;
    if (age >= 750u) {
        clear_move();
        return true;
    }
    if (!progression.fold)
        return false;
    unsigned frame = age / FOLD_FRAME_BLOCKS;
    uint8_t next = frame < TK_FOLD_FRAMES ? (uint8_t)(frame + 1) : 0;
    if (next == progression.fold)
        return false;
    progression.fold = next;
    return true;
}

/* The timeline only advances. A late refresh jumps straight to the current
 * chord, even when several changes have passed since the last frame. */
static bool preview_camera(void)
{
    if (progression.input == PROG_LEARN)
        return false;
    TkNetCamera *camera = &progression.preview.camera;
    unsigned started = progression.preview.started;
    unsigned count = progression.preview.count;
    const uint8_t *marks = progression.preview.marks;
    const TkNetTriangle *triangles = progression.preview.triangles;
    while (started < count && marks[started] <= progression.preview.step)
        ++started;
    if (!started)
        return false;
    if (started != progression.preview.started) {
        progression.preview.started = (uint8_t)started;
        TkNetTriangle to = started < count ? triangles[started] : (TkNetTriangle){0};
        *camera = tk_net_camera(triangles[started - 1], to);
    }
    if (!camera->motion || started >= count)
        return false;
    int timing = tk_trig_progression_edit(TK_PROG_PREVIEW_TIME, 0, 0);
    if (timing <= 0)
        return false;
    unsigned step_ms = (unsigned)timing >> 16;
    unsigned duration = (marks[started] - marks[started - 1]) * step_ms;
    unsigned remaining =
        (marks[started] - progression.preview.step - 1) * step_ms + (timing & 0xffffu);
    return tk_net_camera_advance(camera, duration, remaining);
}

static void preview_marks(const TkPatternChord *edit);

/* The service drives the notes. A skipped OLED frame cannot delay a change. */
static bool preview_frame(void)
{
    if (!progression.preview.length)
        return false;
    int step = tk_trig_progression_edit(TK_PROG_PREVIEW_STEP, 0, 0);
    if (!editor_view() || step < 0 || step >= progression.preview.length)
        stop_preview();
    else {
        bool moved = step != progression.preview.step;
        if (!progression.recording && (marks_dirty || step < progression.preview.step)) {
            preview_marks(NULL);
            moved = true;
        }
        progression.preview.step = (uint8_t)step;
        bool animated = progression.recording ? update_move() : preview_camera();
        if (!animated && !moved)
            return true;
    }
    progression_redraw();
    return true;
}

void tk_prog_view_animate(void)
{
    if (!preview_frame() && progression.fold && update_move())
        progression_redraw();
}

void tk_prog_view_poll(void)
{
    if (panel_notice && dkrt_blocks() - notice_since >= NOTICE_BLOCKS) {
        panel_notice = NULL;
        progression_redraw();
    }
    if (progression.page == TK_PATTERN_PAGE && progression.track < TK_TRACKS)
        select_track(tk_pattern_page_track());
    if (grid_press < TK_STEPS && dkrt_blocks() - grid_since >= GRID_HOLD_BLOCKS) {
        progression_select(grid_press);
        progression_redraw();
    }
    uint8_t track = tk_prog_view_track();
    if (track >= TK_TRACKS)
        stop_keys_preview();
    if (preview_frame() && !progression.playing)
        return;
    bool alternate = tk_prog_map_input(&progression) && dk_fw_input_key_down(PROG_FUNC);
    bool changed = alternate != progression.alternate;
    if (changed) {
        progression.alternate = alternate;
        clear_move();
    }
    if ((progression.focus || show_edit) && dkrt_blocks() - focus_time >= 750u) {
        show_edit = false;
        progression.focus = 0;
        changed = true;
    }
    int16_t before = progression.playhead;
    progression_now();
    changed |= update_move();
    if (follow_transport(changed || before != progression.playhead, before))
        progression_redraw();
}

static bool audition(void)
{
    TkPatternChord sounds = draft();
    uint8_t pitch = tk_chord_view_root_base(progression.track);
    return sounds.voicing.count && tk_trig_progression_audition(progression.track, pitch, &sounds);
}

/* A live take uses the same sequence voice as playback. A released
 * key must never tear down the local clock or cut off the recorded chord. */
static void keys_changed(void)
{
    progression_changed();
    keys_preview = audition() && !progression.playing;
}

static void preview_marks(const TkPatternChord *edit)
{
    marks_dirty = false;
    progression.preview.count = progression.preview.started = 0;
    progression.preview.camera = (TkNetCamera){0};
    int length = progression.preview.length;
    for (int step = 0; step < length; ++step) {
        if (progression.preview.count == sizeof progression.preview.marks)
            break;
        uint8_t root;
        TkChordMemory voicing;
        if (edit && step == edit->step) {
            root = edit->root;
            voicing = edit->voicing;
        } else if (!tk_trig_progression_read((uint8_t)step, true, &root, &voicing))
            continue;
        unsigned i = progression.preview.count++;
        progression.preview.marks[i] = (uint8_t)step;
        if (progression.input != PROG_LEARN)
            progression.preview.triangles[i] = tk_net_triangle(root, &voicing);
    }
}

/* FUNC+A previews the draft once. PLAY loops the saved progression and
 * can start from silence to record the first change. Neither starts a pattern. */
static bool preview_sequence(bool loop)
{
    if (tk_trig_progression_now() >= 0) {
        notice("STOP FIRST");
        return false;
    }
    int length = tk_trig_progression_edit(TK_PROG_LENGTH, 0, 0);
    if (length <= 0 || length > TK_STEPS) {
        notice("AUDITION UNAVAILABLE");
        return false;
    }
    TkPatternChord edit = draft();
    edit.step = progression.step;
    const TkPatternChord *extra =
        !loop && progression.dirty && edit.voicing.count && edit.step < length ? &edit : NULL;
    progression.preview.length = (uint8_t)length;
    preview_marks(extra);
    if (!loop && !progression.preview.count) {
        progression.preview.length = 0;
        notice("NO CHORDS");
        return false;
    }
    uint8_t pitch = tk_chord_view_root_base(progression.track);
    uint8_t flags = TK_AUDITION_SEQUENCE | (loop ? TK_AUDITION_LOOP : 0);
    if (!tk_trig_progression_audition(progression.track | flags, pitch, extra)) {
        progression.preview.length = 0;
        notice("AUDITION UNAVAILABLE");
        return false;
    }
    clear_move();
    clear_held();
    progression.focus = 0;
    keys_preview = false;
    progression.preview.step = 0;
    progression.playing = loop;
    preview_camera();
    return true;
}

/* STEP stores one complete gesture. Keep the voicing in hand for the
 * next MAP move, and only advance after a successful write. */
static void step_enter(void)
{
    if (!progression.step_record)
        return;
    int length = tk_trig_progression_edit(TK_PROG_LENGTH, 0, 0);
    if (length <= 0 || length > TK_STEPS || progression.step >= length) {
        notice("OUTSIDE PATTERN");
        return;
    }
    if (!progression_commit()) {
        notice("CHORDS FULL");
        return;
    }
    unsigned stride = progression.step_record == PROG_JUMP ? progression.jump_length : 1u;
    progression.step = (uint8_t)((progression.step + stride) % (unsigned)length);
    uint8_t root;
    TkChordMemory voicing;
    progression.saved = tk_trig_progression_read(progression.step, true, &root, &voicing);
    progression_redraw();
}

/* Each MAP pad gives one complete chord. */
static void net_play(uint8_t move, int target)
{
    if (target >= 0)
        progression.step = (uint8_t)target;
    progression.list = false;
    progression.move = move;
    progression.fold = 0;
    progression.focus = 0;
    progression.gesture_time = dkrt_blocks();
    progression_changed();
    step_enter();
    audition();
    if (move && move <= 3 && tk_prog_has_triangle(&progression))
        progression.fold = 1;
    progression_redraw();
}

static void net_press(uint8_t index, int target)
{
    TkChordEdit *chord = &progression.chord;
    if (index < 12) {
        tk_chord_edit_note(chord, index, true);
        set_home();
    } else {
        TkPatternChord next = tk_prog_target(&progression, index - 12u);
        if (!progression.alternate) {
            if (index == 15) {
                progression.pads = tk_net_pads(&next.voicing);
            } else {
                progression.pads.other = chord->voicing;
                progression.pads.minor = !progression.pads.minor;
            }
        }
        tk_chord_edit_take(chord, next.root, &next.voicing);
    }
    net_play(index < 12 ? 0 : (uint8_t)(index - 11u), target);
}

static bool play_note(uint8_t pitch, int target)
{
    if (!progression.step_record && !tk_prog_input(&progression))
        return false;
    if (pitch & 0x80u) {
        uint8_t *presses = &held.presses[pitch & 0x7fu];
        if (!*presses)
            return true;
        --*presses;
        if (!*presses && !--held.distinct) {
            stop_keys_preview();
            if (step_played) {
                step_played = false;
                step_enter();
            }
        }
        return true;
    }
    reveal_editor();
    if (progression.preview.length && !progression.playing) {
        stop_preview();
        progression_redraw();
    }
    if (tk_prog_map_input(&progression) ||
        (progression.step_record && progression.input != PROG_LEARN)) {
        net_press((uint8_t)(pitch % 12u), target);
        return true;
    }
    /* A key played after all were released starts another chord. */
    progression.focus = 0;
    bool first = !held.distinct;
    if (progression.step_record)
        step_played = true;
    if (!held.presses[pitch])
        ++held.distinct;
    if (held.presses[pitch] < UINT8_MAX)
        ++held.presses[pitch];
    if (target >= 0) {
        uint32_t now = dkrt_blocks();
        if (first || !progression.gesture || target != progression.step ||
            now - progression.gesture_time >= PROG_GESTURE_BLOCKS) {
            progression.step = (uint8_t)target;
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
    keys_changed();
    progression_redraw();
    return true;
}

bool tk_prog_view_note(uint8_t track, uint8_t pitch)
{
    return track < TK_TRACKS && tk_prog_view_track() == track &&
           play_note(pitch, pitch < 128 ? record_position() : -1);
}

/* KEYS: the pads and the routed keyboard give notes. The chord in hand stays
 * until the first note replaces it. */
static void progression_learn(void)
{
    if (progression.step_record)
        return;
    if (progression.grid_recording) {
        progression.grid_recording = false;
        if (tk_prog_input(&progression))
            return;
    }
    if (progression.recording) {
        notice("STOP REC FIRST");
        return;
    }
    bool learn = !progression.learning;
    reset_input();
    progression.list = false;
    progression.alternate = false;
    clear_move();
    progression.focus = 0;
    if (progression.input == PROG_LEARN)
        progression.learning = learn;
    else if (progression.input == PROG_NET) {
        if (!progression.playing)
            tk_notes_stop_audition();
        progression.input = PROG_NET_READY;
    } else {
        progression.input = PROG_NET;
        set_home();
    }
    tk_trig_encoder_reset();
}

unsigned tk_prog_view_pages(void)
{
    int length = tk_trig_progression_edit(TK_PROG_LENGTH, 0, 0);
    return length > 0 && length <= TK_STEPS ? ((unsigned)length + 15u) / 16u : TK_STEPS / 16u;
}

/* In grid mode the current voicing is the stamp. Do not load the
 * destination or auto-save a dirty source before deciding which edge to write. */
static void step_pad(uint8_t step)
{
    if (progression.grid_recording) {
        int length = tk_trig_progression_edit(TK_PROG_LENGTH, 0, 0);
        if (step >= length) {
            notice("OUTSIDE PATTERN");
            return;
        }
        uint8_t root;
        TkChordMemory voicing;
        if (tk_trig_progression_read(step, true, &root, &voicing)) {
            /* Wait for key-up before deleting. Holding a red trig selects it. */
            grid_press = step;
            grid_since = dkrt_blocks();
            return;
        }
        TkChordEdit *chord = &progression.chord;
        if (!chord->voicing.count || !record_step(step, chord)) {
            notice(chord->voicing.count ? "CHORDS FULL" : "PLAY NOTES");
            return;
        }
        progression.step = step;
        progression.saved = true;
        progression.dirty = false;
    } else if (!progression_move(step) || progression.step_record)
        return;
    if (!progression.playing && progression.input == PROG_LEARN)
        keys_preview = audition();
}

/* KEYBOARD opens the note keys as E does. */
bool tk_prog_view_pad_key(uint8_t index, bool func)
{
    if (index & TK_PROG_PAD_UP) {
        index &= ~TK_PROG_PAD_UP;
        if (progression.track >= TK_TRACKS)
            return false;
        if (index == 17 && progression.step_keyboard) {
            progression.step_keyboard = false;
            progression_redraw();
        } else if (index < 12 && held.pad_pitch[index]) {
            uint8_t pitch = held.pad_pitch[index] - 1u;
            held.pad_pitch[index] = 0;
            play_note(pitch | 0x80u, -1);
        } else if (progression.grid_recording && grid_press < TK_STEPS &&
                   index == (grid_press & 15u)) {
            uint8_t step = grid_press;
            grid_press = TK_STEPS;
            if (dkrt_blocks() - grid_since >= GRID_HOLD_BLOCKS)
                progression_select(step);
            else if (record_step(step, NULL)) {
                progression.step = step;
                progression.saved = progression.dirty = false;
            } else
                notice("CHORDS FULL");
            progression_redraw();
        }
        return true;
    }
    if (func && index < 16 && progression.step_record && !progression.step_keyboard &&
        tk_prog_view_track() < TK_TRACKS && !tk_pattern_page_selecting()) {
        step_enter();
        return true;
    }
    /* FUNC remains stock outside the four active MAP pads. The press can
     * precede the next display poll, so route it from its own flags. */
    if (func && (progression.input == PROG_LEARN || index < 12 || index > 15))
        return false;
    if ((index == 17 || progression.track < TK_TRACKS) && tk_pattern_page_selecting())
        return index == 17 && tk_pattern_page_shortcut();
    if (tk_split_view_pad(index))
        return true;
    uint8_t track = tk_prog_view_track();
    if (track >= TK_TRACKS)
        return index == 17 && tk_split_keyboard();
    int target = index < 16 ? record_position() : -1;
    if (func && !tk_prog_map_input(&progression))
        return false;
    if (index <= 17) {
        reveal_editor();
        if (!progression.playing)
            stop_preview();
    }
    if (index == 17) {
        if (progression.step_record) {
            progression.step_keyboard = true;
            progression.list = false;
        } else
            progression_learn();
        progression_redraw();
        return true;
    }
    if (index > 16)
        return false;
    if (tk_prog_map_input(&progression) && index < 16) {
        progression.alternate = func;
        net_press(index, target);
    } else if (tk_prog_input(&progression) && index < 16) {
        if (index < 12) {
            uint8_t pitch = tk_chord_view_root_base(track) + index;
            held.pad_pitch[index] = pitch + 1u;
            play_note(pitch, target);
        } else {
            /* A type key latches as in the chord builder: it also changes the
             * chord a single key gave, and the same key again clears it. */
            progression.focus = 0;
            if (tk_chord_edit_latch(&progression.chord, (uint8_t)(TK_BUILD_DIM + index - 12u))) {
                if (target >= 0)
                    progression.step = (uint8_t)target;
                keys_changed();
            }
            progression_redraw();
        }
    } else {
        uint8_t bank = tk_prog_view_display_step() / 16u;
        if (index == 16) /* PAGE goes round the pages of the pattern, as in GRID RECORDING. */
            progression_move((uint8_t)(16u * ((bank + 1u) % tk_prog_view_pages())));
        else
            step_pad((uint8_t)(16u * bank + index));
        progression_redraw();
    }
    return true;
}

int tk_prog_view_led(uint32_t logical)
{
    if (logical >= LED_RECORD && logical <= LED_STOP && tk_prog_view_track() < TK_TRACKS &&
        progression.playhead < 0) {
        if (logical == LED_RECORD) {
            if (progression.step_record)
                return tk_prog_step_blink() ? 0x11 : 0x01;
            return rec_down || progression.grid_recording || progression.recording ? 0x11 : 0x01;
        }
        if (logical == LED_PLAY)
            return progression.preview.length ? 0x21 : 0x01;
        return progression.preview.length ? 0x01 : 0x71;
    }
    if (logical == LED_KEYBOARD && tk_prog_view_track() < TK_TRACKS && !tk_pattern_page_selecting())
        return tk_prog_input(&progression) ? 0x71 : 0x01;
    int split = tk_split_view_led(logical);
    if (split >= 0)
        return split;
    if (logical < LED_TRIG || logical >= LED_PAGE + TK_STEPS / 16u ||
        tk_prog_view_track() >= TK_TRACKS || tk_pattern_page_selecting())
        return -1;
    return tk_prog_led(&progression, logical);
}

uint16_t tk_prog_view_chord_name(char name[12], uint16_t *playing)
{
    bool running = tk_trig_progression_now() >= 0;
    TkPatternChord chord;
    *playing = 0;
    uint8_t step = running ? TK_PROG_CURRENT : progression.step;
    if (tk_trig_progression_read(step, false, &chord.root, &chord.voicing)) {
        uint16_t classes = tk_pattern_chord_classes(&chord);
        if (running)
            *playing = classes;
        /* Keep the KEYS caption compact beside the keyboard. */
        tk_trig_compact_name(name, chord.root, &chord.voicing);
        return (uint16_t)((classes << 4) | chord.root);
    }
    name[0] = 0;
    return 0;
}

/* The page stays open only on its own track and page of an active view. A key or an
 * encoder that finds it elsewhere also has the view drawn again. */
static bool progression_matches(uint8_t *view, uint8_t track, uint32_t page, bool active)
{
    if (progression.track >= TK_TRACKS)
        return false;
    /* An unhandled stock key can also reach the TRIG page underneath. */
    if (progression.page == TK_PATTERN_PAGE && page != TK_PATTERN_PAGE)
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
    (void)view;
    tk_prog_draw(&progression, bitmap, font);
}

static void progression_turn(uint8_t *view, uint8_t knob, int32_t delta)
{
    delta = tk_clamp(delta, -64, 64);
    delta = tk_trig_discrete_delta(delta, progression.track, ALL_PAGES + 1, knob, progression.step);
    if (!delta)
        return;
    reveal_editor();
    if (grid_press < TK_STEPS)
        progression_select(grid_press);
    switch (knob) {
    case 1:
    case 2:
    case 3:
    case 4:
        /* A to D edit ROOT, TYPE, EXT and INV without changing the pad layout. */
        if (!tk_chord_edit_turn(&progression.chord, (enum TkChordEditControl)(knob - 1u), delta,
                                !progression.saved && !progression.dirty))
            return;
        if (knob == 1)
            set_home();
        else if (progression.input != PROG_LEARN)
            progression.pads = tk_net_pads(&progression.chord.voicing);
        clear_move();
        progression.dirty = true;
        if (progression.page == TK_PATTERN_PAGE || tk_prog_input(&progression) ||
            progression.input == PROG_NET_READY) {
            progression.focus = knob;
            focus_time = dkrt_blocks();
        } else {
            tk_trig_focus_touch(view + FOCUS_TRACKER, knob - 1u);
        }
        break;
    case 5: {
        if (progression.recording) {
            notice("STOP REC FIRST");
            return;
        }
        if ((delta < 0) == (progression.input == PROG_LEARN))
            return;
        bool active = progression.learning || progression.input == PROG_NET;
        /* A KEYS modifier must not change roots in MAP. Reset the gesture
         * without selecting a step or touching the voicing in hand. */
        reset_input();
        if (delta < 0) {
            if (!progression.playing)
                tk_notes_stop_audition();
            progression.input = PROG_LEARN;
            progression.learning = active;
            progression.alternate = false;
        } else {
            progression.input = active ? PROG_NET : PROG_NET_READY;
            if (progression.playing)
                marks_dirty = true;
            set_home();
        }
        progression.list = false;
        clear_move();
        progression.focus = 0;
        break;
    }
    case 6:
        progression.jump_length = (uint8_t)tk_clamp(progression.jump_length + delta, 1, TK_STEPS);
        break;
    default:
        return;
    }
    dk_fw_view_invalidate(view);
}

bool tk_prog_view_turn(uint8_t *view, uint8_t track, uint32_t page, bool active, uint32_t knob,
                       int32_t delta)
{
    if (!progression_matches(view, track, page, active) || knob < 1 || knob > 8)
        return false;
    if (knob > 6 || (knob == 6 && !progression.step_record))
        return true;
    if (delta && progression.preview.length && !progression.playing) {
        stop_preview();
        progression_redraw();
    }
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

static bool require_record(void)
{
    if (tk_prog_armed(&progression))
        return true;
    notice("RECORD FIRST");
    return false;
}

/* Copy reads the saved progression without committing a draft. */
static void progression_edit_all(uint8_t edit, int amount, const char *done)
{
    if (edit != TK_PROG_COPY) {
        if (!require_record())
            return;
        if (progression.dirty && progression.chord.voicing.count && !progression_commit()) {
            notice("CHORDS FULL");
            return;
        }
    }
    int result = tk_trig_progression_edit(edit, progression.step, amount);
    uint8_t step = edit == TK_PROG_NUDGE && result >= 0 ? (uint8_t)result : progression.step;
    if (edit != TK_PROG_COPY && (result > 0 || (edit == TK_PROG_NUDGE && !result))) {
        marks_dirty = true;
        progression_select(step);
    }
    notice(result > 0 || (edit == TK_PROG_NUDGE && !result) ? done
           : result == 0                                    ? "NO CHORDS"
                                                            : "NO ROOM");
}

/* NEXT writes just the step in hand. Never wrap over the first chord or
 * advance past a failed write. */
static void progression_next(void)
{
    if (!require_record())
        return;
    if (progression.recording) {
        notice("STOP REC FIRST");
        return;
    }
    int length = tk_trig_progression_edit(TK_PROG_LENGTH, 0, 0);
    if (length <= 0 || length > TK_STEPS)
        length = TK_STEPS;
    if (progression.step >= length) {
        notice("OUTSIDE PATTERN");
        return;
    }
    if (!progression_commit()) {
        notice(progression.chord.voicing.count ? "CHORDS FULL" : "PLAY NOTES");
        return;
    }
    progression.list = false;
    unsigned next = progression.step + 1u;
    if (next < (unsigned)length)
        progression_select((uint8_t)next);
    else
        notice("END OF PATTERN");
}

/* RECORD is a modifier until released. Its release may enter GRID only
 * when neither a STOP nor a PLAY was pressed with it. All these gestures
 * stay within the editor, leaving native track trigs and transport alone. */
bool tk_prog_transport_key(uint32_t key, uint32_t flags)
{
    if (key != KEY_RECORD && key != KEY_PLAY && key != KEY_STOP)
        return false;
    if (progression.track >= TK_TRACKS || !editor_view()) {
        if (key == KEY_RECORD && !(flags & 1u))
            rec_down = rec_combo = false;
        return false;
    }
    if (flags & 8u)
        return true;
    bool pressed = flags & 1u;
    if (key == KEY_STOP && !rec_down && !progression.preview.length && !(flags & 2u) &&
        tk_trig_progression_now() >= 0)
        return false;
    if (pressed && (flags & 2u))
        return true;
    if (pressed && key != KEY_RECORD)
        panel_notice = NULL;
    if (key == KEY_RECORD && pressed) {
        rec_down = true;
        rec_combo = false;
        return true;
    }
    if (key == KEY_RECORD) {
        bool tap = rec_down && !rec_combo;
        rec_down = rec_combo = false;
        if (!tap)
            return true;
        panel_notice = NULL;
        if (!progression.playing)
            stop_preview();
        stop_keys_preview();
        clear_held();
        if (progression.step_record) {
            progression.step_record = PROG_STEP_OFF;
            progression.step_keyboard = false;
        } else {
            local_record(false);
            progression.grid_recording = !progression.grid_recording;
        }
    } else if (!pressed)
        return true;
    else if (key == KEY_STOP) {
        stop_preview();
        stop_keys_preview();
        clear_held();
        tk_notes_stop_audition();
        if (rec_down) {
            progression.grid_recording = progression.list = false;
            if (progression.step_record)
                step_mode = step_mode == PROG_STEP ? PROG_JUMP : PROG_STEP;
            progression.step_record = step_mode;
            progression.step_keyboard = false;
            progression.learning = false;
            if (progression.input == PROG_NET)
                progression.input = PROG_NET_READY;
            rec_combo = true;
            set_home();
            notice(step_mode == PROG_JUMP ? "Step Rec: Jump" : "Step Rec: Standard");
        }
    } else if (rec_down) {
        rec_combo = true;
        if (!progression.playing) {
            stop_preview();
            if (!preview_sequence(true))
                return true;
        }
        clear_held();
        local_record(true);
        if (tk_prog_map_input(&progression))
            set_home();
    } else if (progression.recording) {
        clear_held();
        local_record(false);
    } else if (progression.playing) {
        stop_preview();
    } else {
        stop_preview();
        preview_sequence(true);
    }
    progression.live.keys = 0;
    progression.focus = 0;
    progression_redraw();
    return true;
}

static bool progression_key(uint8_t *view, uint32_t key, uint32_t flags)
{
    TkChordEdit *chord = &progression.chord;
    if (key != KEY_YES && key != KEY_NO && key != KEY_LEFT && key != KEY_RIGHT && key != KEY_UP &&
        key != KEY_DOWN && (key < FIRST_ENCODER_KEY || key >= FIRST_ENCODER_KEY + 8))
        return false;
    if (!(flags & 1u) || (flags & 8u))
        return true;
    if (key >= FIRST_ENCODER_KEY + 5) {
        /* GRID takes the TRIGs from MAP, but H still places the draft. */
        bool map = progression.input != PROG_LEARN &&
                   (progression.grid_recording || tk_prog_input(&progression));
        if (key != FIRST_ENCODER_KEY + 7 || !map)
            return true;
    }
    reveal_editor();
    if (key == FIRST_ENCODER_KEY && progression.recording && (flags & 2u)) {
        notice("STOP REC FIRST");
        return true;
    }
    if (progression.preview.length &&
        (!progression.playing || key == KEY_NO || (key == FIRST_ENCODER_KEY && (flags & 2u)))) {
        stop_preview();
        dk_fw_view_invalidate(view);
        if (key == FIRST_ENCODER_KEY || key == KEY_NO)
            return true;
    }
    if (key == KEY_UP || key == KEY_DOWN) {
        int direction = key == KEY_UP ? 1 : -1;
        if (flags & 2u)
            progression_edit_all(TK_PROG_ROTATE, direction, "CHORDS MOVED");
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
    /* Outside REC, YES keeps the draft in hand and NO restores the saved chord. */
    bool entry = progression.page == TK_PATTERN_PAGE && tk_prog_input(&progression) &&
                 !tk_prog_armed(&progression) && !progression.list;
    if (key == KEY_NO) {
        if (progression.step_record) {
            int length = tk_trig_progression_edit(TK_PROG_LENGTH, 0, 0);
            uint8_t root;
            TkChordMemory voicing;
            if (progression.step < length && length <= TK_STEPS &&
                (!tk_trig_progression_read(progression.step, true, &root, &voicing) ||
                 record_step(progression.step, NULL))) {
                progression_move((uint8_t)((progression.step + 1u) % (unsigned)length));
            }
        } else if (flags & 2u) {
            if (require_record() && record_step(progression.step, NULL))
                progression_select(progression.step);
        } else if (entry) {
            progression_learn();
            progression_select(progression.step);
        } else {
            progression_exit = (uint8_t)key;
        }
    } else if (key == KEY_YES) {
        if (progression.step_record) {
            step_played = false;
            step_enter();
        } else if (tk_prog_armed(&progression)) {
            if (!progression_commit())
                notice(chord->voicing.count ? "CHORDS FULL" : "PLAY NOTES");
        } else if (entry)
            progression_learn();
        else if (progression.learning)
            reset_input();
    } else if (key == KEY_LEFT && progression.step) {
        progression_move((uint8_t)(progression.step - 1u));
    } else if (key == KEY_RIGHT && progression.step + 1u < TK_STEPS) {
        progression_move((uint8_t)(progression.step + 1u));
    } else if (key == FIRST_ENCODER_KEY) {
        if (flags & 2u)
            preview_sequence(false);
        else if (!audition())
            notice("AUDITION UNAVAILABLE");
        else
            keys_preview = false;
    } else if (key == FIRST_ENCODER_KEY + 4) {
        progression_learn();
    } else if (key == FIRST_ENCODER_KEY + 1) {
        progression.fold = 0;
        progression.list = !progression.list;
    } else if (key == FIRST_ENCODER_KEY + 2) {
        progression_edit_all(TK_PROG_COPY, 0, "CHORDS COPIED");
    } else if (key == FIRST_ENCODER_KEY + 3) {
        progression_edit_all(TK_PROG_PASTE, 0, "CHORDS PASTED");
    } else if (key == FIRST_ENCODER_KEY + 7) {
        progression_next();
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
