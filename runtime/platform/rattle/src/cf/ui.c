/* core/rattle, ColdFire: RATTLE's controls in the Track FX key's view (docs/plans/rattle-track-fx.md, step 3).
 *
 * Cell H of the Track FX extension page (the second page of the FX key: the fx service's send page) is RAT, the blend of the
 * selected audio track's insert. A click of H (pressed and released with no turn) opens the RATTLE detail view over that page: A DRIVE,
 * B TONE, C SAG, D CAB, E OUT, F ROUT and H RAT again (controls.c). NO closes it on the same page and track; it follows a track change
 * and closes on a track that cannot take RATTLE or when the page goes.
 *
 * The FX key's view is a plain ParameterPageView; core/fxview owns its draw, key and encoder slots and calls this page adapter there
 * (rattle_fxv_draw, rattle_fxv_key, rattle_fxv_turn; rattle_help_draw after the help view). The cell and the view take their encoder
 * turns and clicks, so the firmware's handlers never see them: no LFO, no MIDI CC. A turn with trigs held records a lock of the cell
 * on those steps through the stock lock routines (lock.c, step 4f) and leaves the Sound; while live recording a turn changes the Sound
 * and records a lock on the track's current step, as a stock knob does; an encoder released with trigs held, not turned, clears the
 * cell's locks. The values are those of the track's Sound in the live kit (store.c, step 4c), so the views
 * show the new pattern's after a pattern change, as the stock Track FX cells do; every change goes to rattle_edit, which keeps it with
 * that Sound and sends it, so the DSP follows as the encoders turn.
 *
 * With trigs held the cells show what the first held trig plays: its locks over the Sound's values, a locked cell's value box inverted
 * as a stock lock shows (step 4g), and the header shows that value while H turns.
 *
 * The page operations of the Track FX page carry H (the FX key held and RECORD, STOP or PLAY: the stock handler then copies, pastes or
 * clears the page's stock parameters): a copy takes the track's RAT, a paste sets it (repeated, it undoes), a clear sets RAT to its
 * initial value (repeated, it undoes). With a trig held the same keys copy, paste and clear the trigs (the stock's "PASTE 1 TRIG"),
 * RATTLE's lanes with the other locks, and the Sound stays. Randomize (FX and YES) leaves RATTLE alone: RAT is no parameter row. The
 * page reload (FX and NO) restores RAT on the extension page and all seven values in the detail view from the saved Sound (Temp), as
 * the stock page reload restores the page's parameters (rattle_page_reload, from card.s's hook in FUN_400484dc).
 *
 * The page is the fx service's: its key list offers it while a send effect has a cell or RATTLE is in the image, and the service writes
 * the page's code into the seam table `rattle_fx` when it starts (rattle.h). Before that (no fx service, or one that does not know this
 * version) RATTLE has no controls. The view and the bitmap are borrowed for the callback only. */
#include <stdint.h>
#include <dk/fxview.h>
#include <dk/platform/ui.h>

#include "rattle.h"
#include "dk_fw_draw.h"
#include "dk_fw_input.h"
#include "dk_fw_page.h"
#include "dk_fw_project.h"
#include "dk_fw_text.h"
#include "dk_fw_view.h"

/* core/fxview: the Track FX key's view on the screen, or 0 */
extern uint8_t *fxv_visible_param_view(void);
/* core/ui: the core modules' handle and its toast (a refused lock) */
extern dk_ui *dk_ui_core_handle(void);
extern int32_t dk_ui_toast(dk_ui *ui, const char *text);
/* firmware names (module.toml [object.externs]; ports/fw/page.toml) */
extern uint32_t rt_fw_midi_mode(uint32_t track);
extern const uint8_t *rt_fw_param_class(uint32_t code);
extern int32_t rt_fw_encoder_delta(uint8_t *tracker, uint32_t encoder, int32_t ticks,
                                   const uint8_t *steps, uint32_t pressed);
extern uint8_t rt_fw_trig_held(uint32_t editor);
extern void rt_fw_mark_edited(uint32_t editor, uint32_t edited);
/* live recording (the transport playing, the record byte), and the sequencer state whose byte +0x15b + track is the track's current
 * step (the literal of the site's adda.l at +2), as CANOPY reads them (finding 347) */
extern uint8_t rt_fw_live_record(uint32_t editor);
extern const uint8_t rt_fw_seq_step[];

RattleFx rattle_fx = {RATTLE_FX_MAGIC, RATTLE_FX_VERSION, RATTLE_CELL_RAT, 0};

/* DTII OS 1.17 ParameterPageView (as trig-view.c of core/track-keyboard reads it) and its help view (as RELAY's header does) */
enum {
    EDITOR = 0x6c, /* the sequencer's editor: the held trigs */
    TRACK_MODEL = 0x74,
    FOCUS_TRACKER = 0x94, /* also the state of the encoder filter, per encoder */
    CONTROL_STATE = 0xb4, /* 20 bytes for each encoder: the animation state of its graphic */
    CONTROL_STATE_SIZE = 20,
    VIEW_PARAMETER_ACCESSOR = 0xc4,
    PARAMETER_DRAW_CONTROL = 0x60,
    CLASS_FINE =
        4, /* the value class of a parameter code: the tick multipliers of a plain and a pressed turn, the filter's steps */
    CLASS_COARSE = 8,
    CLASS_STEPS = 0x10,
    EVENT_TICKS = 16,
    EVENT_PRESSED = 20,
    HELP_FONT = 0x9c,
    HEADER_X = 19, /* the stock title's x */
    MIDI_MACHINE = 5,
    /* the view's own key (FX for the Track FX page), which the page operations hold (ParameterPageView::vfunc_2 at 0x4006cf20) */
    VIEW_PAGE_KEY = 0x88,
    KEY_RECORD = 0x13, /* with the page key: copy the page (vtable slot 53) */
    KEY_PLAY = 0x14,   /* clear the page (slot 55) */
    KEY_STOP = 0x15,   /* paste the page (slot 54) */
};

/* The stock parameter each cell behaves as: its graphic and its encoder steps (the lead-in, the acceleration, the coarse step of a
 * pressed turn). DRIVE is OVER (0x102, the overdrive knob whose outline breaks up as it turns), TONE the filter's ENV depth (0x31, a
 * knob with - and + around its centre), SAG, OUT and RAT a plain knob, the filter's RESO (0x25: the graphic of the send knobs beside
 * RAT), and the choices OD.RT (0x103). CAB has no graphic of its own: its text. */
static const uint16_t stock_parameter[RATTLE_CONTROLS] = {0x102, 0x31,  0x25, 0x103,
                                                          0x25,  0x103, 0,    0x25};

/* Diagnostics for the device tests: 0 draws of the page, 1 turns taken, 2 keys taken, 3 detail views opened, 4 closed, 5 edits,
 * 6 the page code of the last view seen, 7 the track of the last view seen, 8 the cells drawn locked, 9 page reloads that restored. */
uint32_t rattle_ui_debug[10];
/* the page operations that carried H: copies, pastes, clears, undos */
uint32_t rattle_page_ops[4];

/* H's page clipboard, and the undo of the last paste or clear of H (a repeat undoes it, as the stock page operations do) */
static struct {
    uint8_t valid, rat;
} clip;
static struct {
    uint8_t armed, kind, track, before;
    uint32_t sound;
} undo;

static uint8_t detail =
    RATTLE_TRACKS; /* the track of the open detail view; RATTLE_TRACKS: closed */
static uint8_t h_down, h_turned, no_down;
static uint32_t drawn_focus; /* the cells whose focus showed their values at the last draw */

static uint32_t word(const uint8_t *p, uint32_t off)
{
    return *(const uint32_t *)(p + off);
}

static uint32_t view_track(const uint8_t *view)
{
    const uint8_t *model = (const uint8_t *)(uintptr_t)word(view, TRACK_MODEL);
    return model ? dk_fw_page_view_track(model) : RATTLE_TRACKS;
}

/* An audio track of the active kit: a track in MIDI mode has no voice blocks for the insert. */
static int audio(uint32_t track)
{
    uint32_t project, kit;
    int32_t type;
    if (track >= RATTLE_TRACKS)
        return 0;
    project = dk_fw_project_singleton();
    kit = project ? dk_fw_project_active_kit(project) : 0;
    if (!kit || rt_fw_midi_mode(track))
        return 0;
    type = dk_fw_project_track_type(kit, (int32_t)track);
    return type >= 0 && type != MIDI_MACHINE;
}

static void close_detail(void)
{
    if (detail < RATTLE_TRACKS) {
        detail = RATTLE_TRACKS;
        no_down = 0;
        ++rattle_ui_debug[4];
    }
}

/* Is `view` the Track FX extension page on the screen, on an audio track? Then `*track` is its track. A detail view that is open
 * follows the view's track, and closes when the page went or the track cannot take RATTLE. */
static int context(uint8_t *view, uint32_t *track)
{
    uint32_t page = fxv_page(view), t;
    rattle_ui_debug[6] = page;
    if (!rattle_fx.page || page != rattle_fx.page || view != fxv_visible_param_view()) {
        close_detail();
        return 0;
    }
    t = view_track(view);
    rattle_ui_debug[7] = t;
    if (!audio(t)) {
        close_detail();
        return 0;
    }
    if (detail < RATTLE_TRACKS)
        detail = (uint8_t)t;
    *track = t;
    return 1;
}

/* The values of the track's Sound in the live kit (the initial values where it has none); that Sound in `*sound` (0: none). */
static void settings(uint32_t track, RattleSettings *s, uint32_t *sound)
{
    uint32_t a = rattle_track_sound(track);
    rattle_sound_values(a, s);
    if (sound)
        *sound = a;
}

/* The stock graphic of a knob or the route switch for the raw value `raw`, at the cell's origin. 0 when the view gives no such
 * parameter. */
static int draw_graphic(uint8_t *view, uint8_t *bitmap, uint32_t cell, uint32_t parameter,
                        int32_t raw, int x, int y)
{
    const uint8_t *vt = (const uint8_t *)(uintptr_t)word(view, 0);
    uint8_t *(*access)(uint8_t *, uint32_t, int32_t) =
        (void *)(uintptr_t)word(vt, VIEW_PARAMETER_ACCESSOR);
    uint8_t *set = access(view, parameter, -1);
    const uint8_t *sv;
    void (*draw)(uint8_t *, uint32_t, int32_t, uint32_t, uint8_t *, uint8_t *, int32_t, int32_t);
    if (!set)
        return 0;
    sv = (const uint8_t *)(uintptr_t)word(set, 0);
    draw = (void *)(uintptr_t)word(sv, PARAMETER_DRAW_CONTROL);
    draw(set, parameter, raw, 0, view + CONTROL_STATE + CONTROL_STATE_SIZE * cell, bitmap, x, y);
    return 1;
}

static int trig_held(uint8_t *view);
static uint32_t lock_steps(uint8_t *view, uint32_t track, u32 steps[4]);

/* What the views show (step 4g): the values of the track's Sound, or with trigs held what the first held trig plays, its locks over
 * the Sound's values; the cells it locks. */
static uint32_t shown_values(uint8_t *view, uint32_t track, RattleSettings *s)
{
    u32 steps_mask[4];
    uint32_t first;
    RattleLocks l;
    settings(track, s, 0);
    if (!trig_held(view))
        return 0;
    first = lock_steps(view, track, steps_mask);
    if (first >= 128)
        return 0;
    rattle_step_locks(rattle_lock_lanes(track), track, first, &l);
    rattle_lock_apply(s, &l);
    return l.mask;
}

/* A cell as the stock pages draw theirs: the graphic, and under it the caption, or a knob's value while its focus runs or FUNC shows
 * the values (a choice keeps its caption: its text is its graphic). A locked cell's value box is inverted, as a stock lock's (and as
 * CANOPY's cells show theirs). Coordinates as the firmware's: x from the left, y from the bottom; fxv_text's are from the top. */
static void draw_cell(uint8_t *view, uint8_t *bitmap, uint32_t cell, int value, int shown,
                      int locked)
{
    const RattleControl *c = rattle_control(cell);
    int x = 24 + 26 * (int)(cell % 4u), y = cell < 4u ? 27 : 0;
    char text[8];
    int drawn = 0;
    if (c->kind == RATTLE_NONE)
        return;
    rattle_text(text, cell, value);
    fxv_text(bitmap, x + 9, 59 - y, c->kind == RATTLE_KNOB && shown ? text : c->label, 1);
    if (c->kind == RATTLE_KNOB) {
        /* OUT's -18..+6 dB over the knob's 0..127 */
        int scaled = cell == RATTLE_CELL_OUT ? (value - c->low) * 127 / (c->high - c->low) : value;
        drawn = draw_graphic(view, bitmap, cell, stock_parameter[cell], scaled << 8, x, y + 7);
    } else if (cell == RATTLE_CELL_ROUT) {
        drawn = draw_graphic(view, bitmap, cell, stock_parameter[cell], value << 8, x, y + 7);
    }
    if (!drawn) /* a text value on the stock text graphic's rows */
        fxv_text(bitmap, x + 9, 59 - (y + 13), text, 1);
    if (locked)
        dk_fw_draw_fill_rect(bitmap, x - 1, y + 6, x + 21, y + 24, -1);
}

static uint32_t focus_mask(uint8_t *view)
{
    uint32_t mask = 0, i;
    for (i = 0; i < RATTLE_CONTROLS; i++)
        if (fxv_focus_active(view, i))
            mask |= 1u << i;
    return mask;
}

int rattle_fxv_draw(uint8_t *view, uint8_t *bitmap, int header_only)
{
    uint32_t track, i, focus, locked;
    RattleSettings s;
    int values;
    if (header_only || !context(view, &track))
        return 0;
    locked = shown_values(view, track, &s);
    rattle_ui_debug[8] = locked;
    ++rattle_ui_debug[0];
    values = fxv_values_shown(view);
    focus = focus_mask(view);
    drawn_focus = focus;
    if (detail < RATTLE_TRACKS) {
        /* the page's cells give way to the view's: the grid area, not the level column or the page marks */
        dk_fw_draw_fill_rect(bitmap, 23, 0, 122, 52, 0);
        for (i = 0; i < RATTLE_CONTROLS; i++)
            draw_cell(view, bitmap, i, rattle_get(&s, i), values || (focus >> i & 1u),
                      locked >> i & 1u);
    } else {
        /* H over the stock frame of an empty cell */
        dk_fw_draw_fill_rect(bitmap, 101, 0, 122, 26, 0);
        draw_cell(view, bitmap, RATTLE_CELL_RAT, s.rat, values || (focus >> RATTLE_CELL_RAT & 1u),
                  locked >> RATTLE_CELL_RAT & 1u);
    }
    return 1;
}

/* The header as the stock title bar: x 17 to 127, rows 0 to 9, rounded corners, the text dark on the lit bar in the help view's font
 * at x 19 (as RELAY writes its own there). It is the whole bar, whatever the bubble's slide of the moment, so it stays while it is
 * wanted (the stock bubble slides back to the pattern's name after a while). */
static void header(uint8_t *help, uint8_t *bitmap, const char *text)
{
    enum { BAR_X = 17, BAR_W = 111, BAR_H = 10 };
    fxv_box(bitmap, BAR_X, 0, BAR_W, BAR_H, 0);
    dk_fw_text_draw(bitmap, *(uint8_t **)(help + HELP_FONT), HEADER_X, 0x42 - BAR_H, 125 - HEADER_X,
                    text);
    fxv_box(bitmap, BAR_X, 0, BAR_W, BAR_H, -1);
    fxv_box(bitmap, BAR_X, 0, 1, 1, 0);
    fxv_box(bitmap, BAR_X, BAR_H - 1, 1, 1, 0);
    fxv_box(bitmap, BAR_X + BAR_W - 1, 0, 1, 1, 0);
    fxv_box(bitmap, BAR_X + BAR_W - 1, BAR_H - 1, 1, 1, 0);
}

static char *append(char *out, const char *s)
{
    while (*s)
        *out++ = *s++;
    return out;
}

/* core/fxview, after the stock help view has drawn: the detail view's title (RATTLE, the track, PRE or POST), or on the page the value
 * of RAT while its focus runs (RATTLE=40), as the stock title shows a turned parameter's. */
void rattle_help_draw(uint8_t *help, uint8_t *bitmap)
{
    uint8_t *view = rattle_fx.page ? fxv_visible_param_view() : 0;
    uint32_t track;
    char text[24], *out = text;
    RattleSettings s;
    if (!view || !context(view, &track))
        return;
    (void)shown_values(view, track, &s); /* with trigs held, what the first held trig plays */
    out = append(out, RATTLE_NAME);
    if (detail < RATTLE_TRACKS) {
        *out++ = ' ';
        *out++ = 'T';
        *out++ = (char)('0' + (track + 1u) / 10u);
        *out++ = (char)('0' + (track + 1u) % 10u);
        *out++ = ' ';
        out = append(out, s.rout ? "POST" : "PRE");
    } else if (fxv_focus_active(view, RATTLE_CELL_RAT)) {
        *out++ = '=';
        out = rattle_text(out, RATTLE_CELL_RAT, s.rat);
    } else {
        return;
    }
    *out = 0;
    header(help, bitmap, text);
}

/* The steps a turn moves a cell: the stock encoder filter, with the value class of the cell's stock parameter, as the turn handler of
 * the parameter pages runs it (its state per encoder is in the view's tracker): no step until the lead-in after idle has passed, more
 * as the encoder turns faster, the class's coarse step while the encoder is pressed. */
static int steps(uint8_t *view, uint32_t cell, const uint8_t *event)
{
    const uint8_t *cls = rt_fw_param_class(stock_parameter[cell]);
    const uint8_t *table = (const uint8_t *)(uintptr_t)word(cls, CLASS_STEPS);
    uint32_t pressed = event[EVENT_PRESSED];
    int32_t ticks =
        (int32_t)word(event, EVENT_TICKS) * (int32_t)word(cls, pressed ? CLASS_COARSE : CLASS_FINE);
    int32_t change = rt_fw_encoder_delta(view + FOCUS_TRACKER, cell, ticks, table, pressed);
    /* a plain value changes in 1/256 units */
    return table[1] ? change / 256 : change;
}

/* ---- locks (step 4f) ----------------------------------------------------------------------------------------------------------- */

/* For tests: the last lock turn's first step (+ 0x100 a turn of the Sound), the value before and after, the result, the lock turns. */
uint32_t rattle_lock_trace[5];

/* The encoder of the detail view pressed now (RATTLE_CONTROLS: none) and whether it turned while pressed: its release with trigs held
 * and no turn clears its locks, as a stock encoder's release does (a press and turn is the coarse step). */
static uint8_t push_cell = RATTLE_CONTROLS, push_turned;

static int trig_held(uint8_t *view)
{
    uint32_t editor = word(view, EDITOR);
    return editor && rt_fw_trig_held(editor);
}

/* The steps a turn or a press edits as locks: the held trigs (grid recording: the 128-bit mask at +0x258 of the sequencer's editor,
 * below the pattern's length), else the track's current step while live recording. The first of them, or 128: the Sound's edit. */
static uint32_t lock_steps(uint8_t *view, uint32_t track, u32 steps[4])
{
    uint32_t editor = word(view, EDITOR), i, s;
    steps[0] = steps[1] = steps[2] = steps[3] = 0;
    if (!editor)
        return 128;
    if (rt_fw_trig_held(editor)) {
        for (i = 0; i < 4; i++)
            steps[i] = word((const uint8_t *)(uintptr_t)editor, 0x258 + 4 * i);
        for (s = 0; s < 128; s++)
            if (steps[s >> 5] >> (s & 31u) & 1u)
                return s;
        return 128;
    }
    if (track >= RATTLE_TRACKS || !rt_fw_live_record(editor))
        return 128;
    s = ((const uint8_t *)(uintptr_t)word(rt_fw_seq_step, 2))[0x15b + track];
    if (s >= 128)
        return 128;
    steps[s >> 5] = 1u << (s & 31u);
    return s;
}

static void lock_refused(int result)
{
    if (result == RATTLE_LOCKS_FULL)
        dk_ui_toast(dk_ui_core_handle(), "Lock mem full!");
    else if (result == RATTLE_LOCKS_FAILED)
        dk_ui_toast(dk_ui_core_handle(), "LOCK NOT WRITTEN");
}

/* What a step plays for a cell: its lock, else the Sound's value. */
static int step_value(uint32_t track, uint32_t step, uint32_t cell, const RattleSettings *sound,
                      int *locked)
{
    RattleLocks l;
    rattle_step_locks(rattle_lock_lanes(track), track, step, &l);
    *locked = l.mask >> cell & 1u;
    if (!*locked)
        return rattle_get(sound, cell);
    return cell == RATTLE_CELL_OUT ? (s8)l.v[cell] : l.v[cell];
}

/* A turn with trigs held: every held step takes a lock of the cell at the turned value (from the first held step's lock, else the
 * Sound's value), as a stock knob's turn records its lock; the Sound keeps its value. The held step is marked edited, as a stock lock
 * edit marks it, so that its release does not toggle the trig as a tap would. While live recording a turn changes the Sound, as a
 * stock knob's does, and the track's current step takes a lock of the new value (whether or not it has a trig), as stock records it. */
static void lock_turn(uint8_t *view, uint32_t track, uint32_t cell, const uint8_t *event,
                      const u32 steps_mask[4], uint32_t first)
{
    RattleSettings s;
    int held = trig_held(view), locked, current, after, result;
    settings(track, &s, 0);
    current = held ? step_value(track, first, cell, &s, &locked) : rattle_get(&s, cell);
    after = rattle_turn(cell, current, steps(view, cell, event));
    rattle_lock_trace[0] = first;
    rattle_lock_trace[1] = (uint32_t)current;
    rattle_lock_trace[2] = (uint32_t)after;
    ++rattle_lock_trace[4];
    if (held)
        rt_fw_mark_edited(word(view, EDITOR), 1);
    fxv_focus_touch(view, cell);
    if (after != current) {
        if (!held) {
            rattle_put(&s, cell, after);
            (void)rattle_edit(track, &s);
            undo.armed = 0;
        }
        result = rattle_lock_edit(track, steps_mask, cell, after, 0);
        rattle_lock_trace[3] = (uint32_t)result;
        if (result < 0)
            lock_refused(result);
        else
            ++rattle_ui_debug[5];
    }
    dk_fw_view_invalidate(view);
}

/* An encoder released with trigs held, not turned while pressed, clears the cell's lock on each of them, as a stock encoder's release
 * does. */
static int lock_clear(uint8_t *view, uint32_t track, uint32_t cell)
{
    u32 steps_mask[4];
    int result;
    if (!trig_held(view) || lock_steps(view, track, steps_mask) >= 128)
        return 0;
    rt_fw_mark_edited(word(view, EDITOR), 1);
    result = rattle_lock_edit(track, steps_mask, cell, 0, 1);
    if (result < 0)
        lock_refused(result);
    dk_fw_view_invalidate(view);
    return 1;
}

/* A turn of the cell's encoder: the value, its focus, the DSP; with trigs held or while live recording, a lock (lock_turn). */
static void edit(uint8_t *view, uint32_t track, uint32_t cell, const uint8_t *event)
{
    RattleSettings s;
    u32 steps_mask[4];
    uint32_t first = lock_steps(view, track, steps_mask);
    int before, after;
    rattle_lock_trace[0] = first + 0x100u;
    if (event[EVENT_PRESSED] && cell == push_cell)
        push_turned = 1; /* a press and turn: no clear at the release */
    if (first < 128) {
        lock_turn(view, track, cell, event, steps_mask, first);
        return;
    }
    settings(track, &s, 0);
    before = rattle_get(&s, cell);
    after = rattle_turn(cell, before, steps(view, cell, event));
    fxv_focus_touch(view, cell);
    if (after != before) {
        rattle_put(&s, cell, after);
        if (rattle_edit(track, &s))
            ++rattle_ui_debug[5];
        undo.armed = 0;
    }
    dk_fw_view_invalidate(view);
}

/* The page operations of the Track FX page on H (the stock handler runs after, on the page's stock parameters). With a trig held the
 * keys are the stock's trig copy, paste and clear, which take RATTLE's lanes with the trig's other locks: the Sound stays. */
static void page_operation(uint8_t *view, uint32_t track, uint32_t key)
{
    RattleSettings s;
    uint32_t sound, kind;
    if (trig_held(view))
        return;
    settings(track, &s, &sound);
    if (!sound)
        return;
    if (key == KEY_RECORD) {
        clip.valid = 1;
        clip.rat = s.rat;
        undo.armed = 0;
        ++rattle_page_ops[0];
        return;
    }
    kind = key == KEY_STOP ? 1u : 2u;
    if (undo.armed && undo.kind == kind && undo.track == track && undo.sound == sound) {
        rattle_put(&s, RATTLE_CELL_RAT, undo.before);
        undo.armed = 0;
        ++rattle_page_ops[3];
    } else {
        if (kind == 1u && !clip.valid)
            return;
        undo.armed = 1;
        undo.kind = (uint8_t)kind;
        undo.track = (uint8_t)track;
        undo.sound = sound;
        undo.before = s.rat;
        rattle_put(&s, RATTLE_CELL_RAT,
                   kind == 1u ? clip.rat : rattle_control(RATTLE_CELL_RAT)->initial);
        ++rattle_page_ops[kind];
    }
    rattle_edit(track, &s);
    dk_fw_view_invalidate(view);
}

/* card.s, in the stock reloads FUN_400484dc (kit k, track, the page's parameter list, the temporary kit, the result) before it releases
 * the temporary kit it loaded from Temp: the page reload (a list of the page's parameters; the sound reload has none and copies the
 * whole Sound, values included) of the Track FX extension page restores RAT, and in the detail view all seven values, from the
 * temporary kit's Sound, as the stock copies the page's parameters from it. The temporary kit's Sounds have their values from Temp
 * through the kit loader's hooks while its load succeeded (card.c). */
void rattle_page_reload(u32 kit, u32 track, u32 list, u32 temp, u32 result)
{
    uint8_t *view;
    uint32_t t, c;
    RattleSettings now, saved;
    (void)kit;
    (void)result;
    if (!list || !temp || track >= RATTLE_TRACKS ||
        word((const uint8_t *)(uintptr_t)list, 0) == word((const uint8_t *)(uintptr_t)list, 4))
        return;
    view = rattle_fx.page ? fxv_visible_param_view() : 0;
    if (!view || !context(view, &t) || t != track || !rattle_card_kit_ok(temp))
        return;
    settings(track, &now, 0);
    rattle_sound_values(temp + 0x34u + track * 0x450u, &saved);
    for (c = 0; c < RATTLE_CONTROLS; c++)
        if (detail < RATTLE_TRACKS || c == RATTLE_CELL_RAT)
            rattle_put(&now, c, rattle_get(&saved, c));
    if (rattle_edit(track, &now))
        ++rattle_ui_debug[9];
    undo.armed = 0;
    dk_fw_view_invalidate(view);
}

int rattle_fxv_turn(uint8_t *view, uint8_t *event)
{
    uint32_t track, encoder = word(event, 12);
    if (!context(view, &track) || encoder < 1 || encoder > 8)
        return 0; /* LEVEL stays the stock track level */
    if (detail < RATTLE_TRACKS) {
        if (encoder - 1u != RATTLE_CELL_NONE)
            edit(view, track, encoder - 1u, event);
    } else if (encoder - 1u == RATTLE_CELL_RAT) {
        /* a turn while H is held is a press-and-turn, not a click */
        if (h_down)
            h_turned = 1;
        edit(view, track, RATTLE_CELL_RAT, event);
    } else {
        return 0; /* the send knobs and the empty cells are the page's */
    }
    ++rattle_ui_debug[1];
    return 1;
}

int rattle_fxv_key(uint8_t *view, uint8_t *event)
{
    uint32_t track, key = word(event, 12), kind = fxv_key_flags(word(event, 16));
    int here = context(view, &track);
    /* the releases of the keys taken here are taken too */
    if (kind == FXV_RELEASE && key == FXV_PUSH + RATTLE_CELL_RAT && h_down) {
        h_down = 0;
        /* no turn while pressed: with trigs held the release clears RAT's locks; else a click opens the detail view */
        if (here && !h_turned && detail >= RATTLE_TRACKS &&
            !lock_clear(view, track, RATTLE_CELL_RAT)) {
            detail = (uint8_t)track;
            no_down = 0;
            ++rattle_ui_debug[3];
            dk_fw_view_invalidate(view);
        }
        ++rattle_ui_debug[2];
        return 1;
    }
    if (kind == FXV_RELEASE && key >= FXV_PUSH && key - FXV_PUSH == push_cell) {
        /* the detail view's encoder released, not turned while pressed: with trigs held its cell's locks go */
        if (here && !push_turned && detail < RATTLE_TRACKS)
            (void)lock_clear(view, track, push_cell);
        push_cell = RATTLE_CONTROLS;
        ++rattle_ui_debug[2];
        return 1;
    }
    if (kind == FXV_RELEASE && key == FXV_NO && no_down) {
        no_down = 0;
        close_detail();
        dk_fw_view_invalidate(view);
        ++rattle_ui_debug[2];
        return 1;
    }
    if (!here)
        return 0;
    /* the page key held: a page operation, H's part here and the page's stock parameters in the stock handler; NO is the page reload,
     * the stock's in the detail view too (rattle_page_reload restores RATTLE's part) */
    if ((key == KEY_RECORD || key == KEY_STOP || key == KEY_PLAY || key == FXV_NO) &&
        dk_fw_input_key_down(word(view, VIEW_PAGE_KEY))) {
        if (kind == FXV_PRESS && key != FXV_NO)
            page_operation(view, track, key);
        return 0;
    }
    if (detail < RATTLE_TRACKS) {
        if (key == FXV_NO && kind == FXV_PRESS)
            no_down = 1;
        else if (key < FXV_PUSH || key >= FXV_PUSH + 8u)
            return 0; /* every other key is the page's: FX, the track, the transport */
        else if (kind == FXV_PRESS && key - FXV_PUSH != RATTLE_CELL_NONE) {
            push_cell =
                (uint8_t)(key - FXV_PUSH); /* its release clears its locks with trigs held */
            push_turned = 0;
        }
    } else if (key == FXV_PUSH + RATTLE_CELL_RAT) {
        if (kind == FXV_PRESS) {
            h_down = 1;
            h_turned = 0;
        }
    } else {
        return 0;
    }
    ++rattle_ui_debug[2];
    return 1;
}

/* An image tick: a detail view whose page went (another page, another view) closes; a cell whose focus ran out shows its caption again. */
void rattle_ui_tick(void)
{
    uint8_t *view;
    uint32_t track;
    if (!rattle_fx.page)
        return;
    view = fxv_visible_param_view();
    if (!view) {
        close_detail();
        return;
    }
    if (context(view, &track) && focus_mask(view) != drawn_focus)
        dk_fw_view_invalidate(view);
}
