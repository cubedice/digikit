#include "progression-view.h"
#include "progression-draw.h"
#include "pattern-page.h"
#include "split-view.h"
#include "tonnetz.h"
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
static TkProgPage progression = {.track = TK_TRACKS, .playhead = -1};
static uint8_t progression_exit;
static uint32_t focus_time;
static bool show_edit;
static bool keys_preview;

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
    return progression.preview.length ? progression.preview.step : progression.step;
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

static void progression_record(bool on)
{
    stop_keys_preview();
    progression.recording = on;
    progression.learning = progression.gesture = false;
    progression.held = 0;
    tk_chord_edit_listen(&progression.chord);
}

static void clear_move(void)
{
    progression.move = progression.fold = 0;
}

static void stop_preview(void)
{
    if (progression.preview.length) {
        progression.preview.length = 0;
        tk_notes_stop_audition();
    }
}

static void progression_close(void)
{
    progression.live.keys = 0;
    show_edit = false;
    stop_preview();
    if (progression.track < TK_TRACKS && progression.page == TK_PATTERN_PAGE)
        tk_pattern_page_close();
    if (progression.input == PROG_NET ||
        (progression.track < TK_TRACKS && progression.page == TK_PATTERN_PAGE))
        tk_notes_stop_audition();
    progression_record(false);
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

bool tk_prog_view_learning(uint8_t track)
{
    return tk_prog_input(&progression) && track < TK_TRACKS && tk_prog_view_track() == track;
}

/* REC notes also sound on the editor's track, as single tones. */
bool tk_prog_view_recording(uint8_t track)
{
    return progression.recording && progression.input != PROG_NET && track < TK_TRACKS &&
           tk_prog_view_track() == track;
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
    progression.preview.length = 0;
    keys_preview = false;
    tk_notes_stop_audition();
    tk_trig_encoder_reset();
    progression.held = 0;
    progression.gesture = false;
    progression.track = track;
    tk_chord_edit_key(&progression.chord, tk_trig_progression_key(track));
    progression_redraw();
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

static TkPatternChord draft(void)
{
    return (TkPatternChord){.root = progression.chord.root, .voicing = progression.chord.voicing};
}

static void set_home(void)
{
    progression.home = draft();
    if (progression.input == PROG_NET)
        progression.pads = tk_net_pads(&progression.home.voicing);
}

static void progression_select(uint8_t step)
{
    TkChordEdit *chord = &progression.chord;
    uint8_t root;
    TkChordMemory voicing;
    stop_keys_preview();
    progression.held = 0;
    progression.step = step;
    progression.learning = progression.dirty = progression.gesture = false;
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
    progression_close();
    progression.track = track;
    progression.page = (uint8_t)page;
    progression.net.grid = tk_trig_snap(0);
    if (!progression.net.grid)
        progression.net.grid = 4;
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
    if (progression.playhead < 0 || progression.recording || progression.held || progression.list ||
        progression.move || progression.focus || progression.alternate || show_edit) {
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
    if (started != progression.preview.started) {
        progression.preview.started = (uint8_t)started;
        TkNetTriangle to = started < count ? triangles[started] : (TkNetTriangle){0};
        *camera = tk_net_camera(triangles[started - 1], to);
    }
    if (!camera->motion)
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

/* The service drives the notes. A skipped OLED frame cannot delay a change. */
static bool preview_frame(void)
{
    if (!progression.preview.length)
        return false;
    int step = tk_trig_progression_edit(TK_PROG_PREVIEW_STEP, 0, 0);
    if (!editor_view())
        stop_preview();
    else if (step < 0 || step >= progression.preview.length)
        progression.preview.length = 0;
    else {
        bool moved = step != progression.preview.step;
        progression.preview.step = (uint8_t)step;
        if (!preview_camera() && !moved)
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
    if (progression.page == TK_PATTERN_PAGE && progression.track < TK_TRACKS)
        select_track(tk_pattern_page_track());
    if (preview_frame())
        return;
    bool alternate = progression.input == PROG_NET && dk_fw_input_key_down(PROG_FUNC);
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
    if ((progression.recording || keys_preview) && tk_prog_view_track() >= TK_TRACKS)
        progression_record(false);
    progression_now();
    changed |= update_move();
    if (follow_transport(changed || before != progression.playhead, before))
        progression_redraw();
}

/* A recorded chord lands on the nearest grid line, so a chord played a little
 * early still changes on the beat. Past the end it belongs to the first step. */
static uint8_t progression_record_step(void)
{
    int now = progression_now();
    if (now < 0)
        return progression.step;
    unsigned length = (unsigned)now >> 8, step = (unsigned)now & 0xffu, grid = progression.net.grid;
    if (!length || length > TK_STEPS)
        length = TK_STEPS;
    unsigned target = (step + grid / 2u) / grid * grid;
    return (uint8_t)(target < length ? target : 0);
}

static bool audition(void)
{
    /* Single chords can use the live preview channel during playback.
     * KEYS REC already monitors each note through the runtime. */
    if (progression.input == PROG_LEARN && progression.recording)
        return false;
    TkPatternChord sounds = draft();
    uint8_t pitch = tk_chord_view_root_base(progression.track);
    return sounds.voicing.count && tk_trig_progression_audition(progression.track, pitch, &sounds);
}

/* With REC off, sound the chord in hand: the first pad's generated chord,
 * then the literal notes when another key joins it. REC monitors individual
 * notes through the runtime and must not also start a chord here. */
static void keys_changed(void)
{
    progression_changed();
    if (!progression.recording)
        keys_preview = audition();
}

static void preview_sequence(void)
{
    if (progression.recording || tk_trig_progression_now() >= 0) {
        notice(progression.recording ? "STOP REC FIRST" : "STOP FIRST");
        return;
    }
    int length = tk_trig_progression_edit(TK_PROG_LENGTH, 0, 0);
    if (length <= 0 || length > TK_STEPS) {
        notice("AUDITION UNAVAILABLE");
        return;
    }
    TkPatternChord edit = draft();
    edit.step = progression.step;
    bool use_edit = progression.dirty && edit.voicing.count && edit.step < length;
    progression.preview.count = 0;
    for (int step = 0; step < length; ++step) {
        if (progression.preview.count == sizeof progression.preview.marks)
            break;
        uint8_t root;
        TkChordMemory voicing;
        if (use_edit && step == edit.step) {
            root = edit.root;
            voicing = edit.voicing;
        } else if (!tk_trig_progression_read((uint8_t)step, true, &root, &voicing))
            continue;
        unsigned i = progression.preview.count++;
        progression.preview.marks[i] = (uint8_t)step;
        if (progression.input != PROG_LEARN)
            progression.preview.triangles[i] = tk_net_triangle(root, &voicing);
    }
    if (!progression.preview.count) {
        notice("NO CHORDS");
        return;
    }
    uint8_t pitch = tk_chord_view_root_base(progression.track);
    if (!tk_trig_progression_audition(progression.track | TK_AUDITION_SEQUENCE, pitch,
                                      use_edit ? &edit : NULL)) {
        notice("AUDITION UNAVAILABLE");
        return;
    }
    clear_move();
    progression.focus = 0;
    keys_preview = false;
    progression.preview.length = (uint8_t)length;
    progression.preview.step = 0;
    progression.preview.started = 0;
    progression.preview.camera = (TkNetCamera){0};
    preview_camera();
}

/* A recalled memory and a played pad each give one complete chord. */
static void net_play(uint8_t move)
{
    if (progression.recording)
        progression.step = progression_record_step();
    progression.list = false;
    progression.move = move;
    progression.fold = 0;
    progression.focus = 0;
    progression.gesture_time = dkrt_blocks();
    progression_changed();
    audition();
    if (move && move <= 3 && tk_prog_has_triangle(&progression))
        progression.fold = 1;
    progression_redraw();
}

static void net_press(uint8_t index)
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
    net_play(index < 12 ? 0 : (uint8_t)(index - 11u));
}

bool tk_prog_view_note(uint8_t track, uint8_t pitch)
{
    if (!tk_prog_view_learning(track))
        return false;
    reveal_editor();
    if (pitch < 128 && progression.preview.length) {
        stop_preview();
        progression_redraw();
    }
    if (progression.input == PROG_NET) {
        if (pitch < 128)
            net_press((uint8_t)(pitch % 12u));
        return true;
    }
    if (pitch & 0x80u) { /* A key was released. */
        if (progression.held && !--progression.held)
            stop_keys_preview();
        return true;
    }
    /* A key played after all were released starts another chord. */
    progression.focus = 0;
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
    keys_changed();
    progression_redraw();
    return true;
}

/* KEYS: the pads and the routed keyboard give notes. The chord in hand stays
 * until the first note replaces it. */
static void progression_learn(void)
{
    bool learn = !progression.learning;
    progression_record(false);
    progression.list = false;
    progression.alternate = false;
    clear_move();
    progression.focus = 0;
    if (progression.input == PROG_LEARN)
        progression.learning = learn;
    else if (progression.input == PROG_NET) {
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

/* KEYBOARD opens the note keys as E does. */
bool tk_prog_view_pad_key(uint8_t index, bool func)
{
    /* FUNC remains stock outside the four active MAP pads. The press can
     * precede the next display poll, so route it from its own flags. */
    if (func && (progression.input != PROG_NET || index < 12 || index > 15))
        return false;
    if ((index == 17 || progression.track < TK_TRACKS) && tk_pattern_page_selecting())
        return index == 17 && tk_pattern_page_shortcut();
    if (tk_split_view_pad(index))
        return true;
    uint8_t track = tk_prog_view_track();
    if (track >= TK_TRACKS)
        return index == 17 && tk_split_keyboard();
    if (index <= 17) {
        reveal_editor();
        stop_preview();
    }
    if (index == 17) {
        progression_learn();
        progression_redraw();
        return true;
    }
    if (index > 16)
        return false;
    if (progression.input == PROG_NET && index < 16) {
        progression.alternate = func;
        net_press(index);
    } else if (tk_prog_input(&progression) && index < 16) {
        if (index < 12) {
            tk_prog_view_note(track, (uint8_t)(tk_chord_view_root_base(track) + index));
        } else {
            /* A type key latches as in the chord builder: it also changes the
             * chord a single key gave, and the same key again clears it. */
            progression.focus = 0;
            if (tk_chord_edit_latch(&progression.chord, (uint8_t)(TK_BUILD_DIM + index - 12u)))
                keys_changed();
            progression_redraw();
        }
    } else {
        uint8_t bank = progression.step / 16u;
        if (index == 16) /* PAGE goes round the pages of the pattern, as in GRID RECORDING. */
            progression_move((uint8_t)(16u * ((bank + 1u) % tk_prog_view_pages())));
        else if (progression_move((uint8_t)(16u * bank + index)) && progression.input == PROG_LEARN)
            keys_preview = audition();
        progression_redraw();
    }
    return true;
}

int tk_prog_view_led(uint32_t logical)
{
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
    tk_prog_draw(&progression, progression.page == TK_PATTERN_PAGE ? NULL : view, bitmap, font);
}

static void progression_memory(void)
{
    TkChordMemory notes;
    if (!tk_trig_progression_memory(progression.track, progression.memory, &notes)) {
        notice("EMPTY MEMORY");
        return;
    }
    if (progression.input == PROG_NET) {
        tk_chord_edit_take(&progression.chord, progression.chord.root, &notes);
        progression.pads = tk_net_pads(&notes);
        net_play(0);
    } else {
        tk_chord_edit_voicing(&progression.chord, &notes);
        progression.dirty = true;
        progression.focus = 0;
    }
    if (progression.page == TK_PATTERN_PAGE && tk_prog_input(&progression))
        dk_fw_window_toast(dk_fw_window_ui_states(), "MEM M%d", progression.memory + 1);
}

static void progression_turn(uint8_t *view, uint8_t knob, int32_t delta)
{
    delta = tk_clamp(delta, -64, 64);
    delta = tk_trig_discrete_delta(delta, progression.track, ALL_PAGES + 1, knob, progression.step);
    if (!delta)
        return;
    reveal_editor();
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
        else if (progression.input == PROG_NET)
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
        bool active = tk_prog_input(&progression);
        /* A KEYS modifier must not change roots in MAP. Reset the gesture
         * without selecting a step or touching the voicing in hand. */
        progression_record(false);
        if (delta < 0) {
            tk_notes_stop_audition();
            progression.input = PROG_LEARN;
            progression.learning = active;
            progression.alternate = false;
        } else {
            progression.input = active ? PROG_NET : PROG_NET_READY;
            if (active)
                set_home();
        }
        progression.list = false;
        clear_move();
        progression.focus = 0;
        break;
    }
    case 6:
        progression.memory =
            (uint8_t)tk_clamp(progression.memory + delta, 0, TK_CHORD_MEMORIES - 1);
        progression_memory();
        break;
    case 8: {
        if (progression.input == PROG_NET)
            return;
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
        int grid = progression.net.grid;
        for (int32_t n = delta < 0 ? -delta : delta; n; --n)
            grid = delta < 0 ? (grid > 1 ? grid / 2 : 1) : (grid < 16 ? grid * 2 : 16);
        if (!tk_trig_snap((uint8_t)grid)) {
            notice("SNAP UNAVAILABLE");
            break;
        }
        progression.net.grid = (uint8_t)grid;
        if (progression.input != PROG_NET || progression.page == TK_PATTERN_PAGE)
            dk_fw_window_toast(dk_fw_window_ui_states(), "REC GRID %d", progression.net.grid);
        break;
    }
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
    if (delta && progression.preview.length) {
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

/* NEXT writes just the step in hand. Never wrap over the first chord or
 * advance past a failed write. */
static void progression_next(void)
{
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
    unsigned next = progression.step + progression.net.grid;
    if (next < (unsigned)length)
        progression_select((uint8_t)next);
    else
        notice("END OF PATTERN");
}

static bool progression_key(uint8_t *view, uint32_t key, uint32_t flags)
{
    TkChordEdit *chord = &progression.chord;
    if (key != KEY_YES && key != KEY_NO && key != KEY_LEFT && key != KEY_RIGHT && key != KEY_UP &&
        key != KEY_DOWN && (key < FIRST_ENCODER_KEY || key >= FIRST_ENCODER_KEY + 8))
        return false;
    if (!(flags & 1u) || (flags & 8u))
        return true;
    reveal_editor();
    if (progression.preview.length) {
        stop_preview();
        dk_fw_view_invalidate(view);
        if (key == FIRST_ENCODER_KEY || key == KEY_NO)
            return true;
    }
    if (key == KEY_UP || key == KEY_DOWN) {
        int direction = key == KEY_UP ? 1 : -1;
        if (flags & 2u)
            progression_edit_all(TK_PROG_ROTATE, direction * progression.net.grid, "CHORDS MOVED");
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
    /* In the pattern editor, finish the step before leaving the page.
     * REC has already written its notes, so it has no draft to discard. */
    bool entry = progression.page == TK_PATTERN_PAGE && tk_prog_input(&progression) &&
                 !progression.recording && !progression.list;
    if (key == KEY_NO) {
        if (flags & 2u) {
            if (tk_trig_progression_write(progression.step, 0, NULL))
                progression_select(progression.step);
        } else if (entry) {
            progression_learn();
            progression_select(progression.step);
        } else {
            progression_exit = (uint8_t)key;
        }
    } else if (key == KEY_YES) {
        if (!progression_commit())
            notice(chord->voicing.count ? "CHORDS FULL" : "PLAY NOTES");
        else if (entry)
            progression_learn();
        else if (progression.learning)
            progression_record(false);
    } else if (key == KEY_LEFT && progression.step) {
        progression_move((uint8_t)(progression.step - 1u));
    } else if (key == KEY_RIGHT && progression.step + 1u < TK_STEPS) {
        progression_move((uint8_t)(progression.step + 1u));
    } else if (key == FIRST_ENCODER_KEY) {
        if (flags & 2u)
            preview_sequence();
        else if (!audition())
            notice("AUDITION UNAVAILABLE");
        else
            keys_preview = false;
    } else if (key == FIRST_ENCODER_KEY + 4) {
        progression_learn();
    } else if (key == FIRST_ENCODER_KEY + 5) {
        progression_memory();
    } else if (key == FIRST_ENCODER_KEY + 1) {
        progression.fold = 0;
        progression.list = !progression.list;
    } else if (key == FIRST_ENCODER_KEY + 2) {
        progression_edit_all(TK_PROG_COPY, 0, "CHORDS COPIED");
    } else if (key == FIRST_ENCODER_KEY + 3) {
        progression_edit_all(TK_PROG_PASTE, 0, "CHORDS PASTED");
    } else if (key == FIRST_ENCODER_KEY + 6) {
        /* REC: a chord played while the pattern runs is saved where it was played. */
        if (!progression.recording && progression.dirty && !progression_commit())
            notice("CHORDS FULL");
        else
            progression_record(!progression.recording);
    } else if (key == FIRST_ENCODER_KEY + 7 && progression.input == PROG_NET) {
        progression_next();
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
