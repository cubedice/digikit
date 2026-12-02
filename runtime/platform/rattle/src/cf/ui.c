/* core/rattle, ColdFire: RATTLE's controls in the Track FX key's view (docs/plans/rattle-track-fx.md, step 3).
 *
 * Cell H of the Track FX extension page (the second page of the FX key: the fx service's send page) is RAT, the blend of the
 * selected audio track's insert. A click of H (pressed and released with no turn) opens the RATTLE detail view over that page: A DRIVE,
 * B TONE, C SAG, D CAB, E OUT, F ROUT and H RAT again (controls.c). NO closes it on the same page and track; it follows a track change
 * and closes on a track that cannot take RATTLE or when the page goes.
 *
 * The FX key's view is a plain ParameterPageView; core/fxview owns its draw, key and encoder slots and calls this page adapter there
 * (rattle_fxv_draw, rattle_fxv_key, rattle_fxv_turn; rattle_help_draw after the help view). The cell and the view take their encoder
 * turns and clicks, so the firmware's handlers never see them: no parameter lock, no LFO, no MIDI CC, and a turn with a trig held
 * changes the amount and records nothing. The values are those of the pattern the track plays (store.c, step 4: rattle_values), so
 * the views show the new pattern's after a pattern change; every change goes to rattle_edit, which keeps it with the pattern and sends
 * it, so the DSP follows as the encoders turn.
 *
 * The page operations of the Track FX page carry H (the FX key held and RECORD, STOP or PLAY: the stock handler then copies, pastes or
 * clears the page's stock parameters): a copy takes the track's RAT, a paste sets it (repeated, it undoes), a clear sets RAT to its
 * initial value (repeated, it undoes). Randomize (FX and YES) and the page reload (FX and NO) leave RATTLE alone: RAT is no parameter
 * row, and the pattern reload restores it with the pattern (store.c).
 *
 * The page is the fx service's: its key list offers it while a send effect has a cell or RATTLE is in the image, and the service writes
 * the page's code into the seam table `rattle_fx` when it starts (rattle.h). Before that (no fx service, or one that does not know this
 * version) RATTLE has no controls. The view and the bitmap are borrowed for the callback only. */
#include <stdint.h>
#include <dk/fxview.h>

#include "rattle.h"
#include "dk_fw_draw.h"
#include "dk_fw_input.h"
#include "dk_fw_page.h"
#include "dk_fw_project.h"
#include "dk_fw_text.h"
#include "dk_fw_view.h"

/* core/fxview: the Track FX key's view on the screen, or 0 */
extern uint8_t *fxv_visible_param_view(void);
/* firmware names (module.toml [object.externs]; ports/fw/page.toml) */
extern uint32_t rt_fw_midi_mode(uint32_t track);
extern const uint8_t *rt_fw_param_class(uint32_t code);
extern int32_t rt_fw_encoder_delta(uint8_t *tracker, uint32_t encoder, int32_t ticks,
                                   const uint8_t *steps, uint32_t pressed);
extern uint8_t rt_fw_trig_held(uint32_t editor);
extern void rt_fw_mark_edited(uint32_t editor, uint32_t edited);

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
 * 6 the page code of the last view seen, 7 the track of the last view seen. */
uint32_t rattle_ui_debug[8];
/* the page operations that carried H: copies, pastes, clears, undos */
uint32_t rattle_page_ops[4];

/* H's page clipboard, and the undo of the last paste or clear of H (a repeat undoes it, as the stock page operations do) */
static struct {
    uint8_t valid, rat;
} clip;
static struct {
    uint8_t armed, kind, track, pattern, before;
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

/* The values of the track in the pattern it plays (the initial values where the pattern has none); its pattern in `*pattern`. */
static void settings(uint32_t track, RattleSettings *s, uint32_t *pattern)
{
    uint32_t p = rattle_track_pattern(track);
    rattle_values(p, track, s);
    if (pattern)
        *pattern = p;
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

/* A cell as the stock pages draw theirs: the graphic, and under it the caption, or a knob's value while its focus runs or FUNC shows
 * the values (a choice keeps its caption: its text is its graphic). Coordinates as the firmware's: x from the left, y from the bottom;
 * fxv_text's are from the top. */
static void draw_cell(uint8_t *view, uint8_t *bitmap, uint32_t cell, int value, int shown)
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
    uint32_t track, i, focus;
    RattleSettings s;
    int values;
    if (header_only || !context(view, &track))
        return 0;
    settings(track, &s, 0);
    ++rattle_ui_debug[0];
    values = fxv_values_shown(view);
    focus = focus_mask(view);
    drawn_focus = focus;
    if (detail < RATTLE_TRACKS) {
        /* the page's cells give way to the view's: the grid area, not the level column or the page marks */
        dk_fw_draw_fill_rect(bitmap, 23, 0, 122, 52, 0);
        for (i = 0; i < RATTLE_CONTROLS; i++)
            draw_cell(view, bitmap, i, rattle_get(&s, i), values || (focus >> i & 1u));
    } else {
        /* H over the stock frame of an empty cell */
        dk_fw_draw_fill_rect(bitmap, 101, 0, 122, 26, 0);
        draw_cell(view, bitmap, RATTLE_CELL_RAT, s.rat, values || (focus >> RATTLE_CELL_RAT & 1u));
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
    settings(track, &s, 0);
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

/* A turn of the cell's encoder: the value, its focus, the DSP. With a trig held the track's value changes as well and no lock is
 * written (the cells have no parameter); the held step is marked edited, as a stock lock edit marks it, so that its release does
 * not toggle the trig as a tap would. */
static void edit(uint8_t *view, uint32_t track, uint32_t cell, const uint8_t *event)
{
    RattleSettings s;
    uint32_t pattern, editor = word(view, EDITOR);
    int before, after;
    settings(track, &s, &pattern);
    before = rattle_get(&s, cell);
    after = rattle_turn(cell, before, steps(view, cell, event));
    if (editor && rt_fw_trig_held(editor))
        rt_fw_mark_edited(editor, 1);
    fxv_focus_touch(view, cell);
    if (after != before) {
        rattle_put(&s, cell, after);
        if (rattle_edit(pattern, track, &s))
            ++rattle_ui_debug[5];
        undo.armed = 0;
    }
    dk_fw_view_invalidate(view);
}

/* The page operations of the Track FX page on H (the stock handler runs after, on the page's stock parameters). */
static void page_operation(uint8_t *view, uint32_t track, uint32_t key)
{
    RattleSettings s;
    uint32_t pattern, kind;
    settings(track, &s, &pattern);
    if (pattern == RATTLE_NO_PATTERN)
        return;
    if (key == KEY_RECORD) {
        clip.valid = 1;
        clip.rat = s.rat;
        undo.armed = 0;
        ++rattle_page_ops[0];
        return;
    }
    kind = key == KEY_STOP ? 1u : 2u;
    if (undo.armed && undo.kind == kind && undo.track == track && undo.pattern == pattern) {
        rattle_put(&s, RATTLE_CELL_RAT, undo.before);
        undo.armed = 0;
        ++rattle_page_ops[3];
    } else {
        if (kind == 1u && !clip.valid)
            return;
        undo.armed = 1;
        undo.kind = (uint8_t)kind;
        undo.track = (uint8_t)track;
        undo.pattern = (uint8_t)pattern;
        undo.before = s.rat;
        rattle_put(&s, RATTLE_CELL_RAT,
                   kind == 1u ? clip.rat : rattle_control(RATTLE_CELL_RAT)->initial);
        ++rattle_page_ops[kind];
    }
    rattle_edit(pattern, track, &s);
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
        uint32_t editor = word(view, EDITOR);
        h_down = 0;
        /* a click: no turn while pressed, and no trig held (a held trig makes it an edit of the step) */
        if (here && !h_turned && detail >= RATTLE_TRACKS && !(editor && rt_fw_trig_held(editor))) {
            detail = (uint8_t)track;
            no_down = 0;
            ++rattle_ui_debug[3];
            dk_fw_view_invalidate(view);
        }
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
    /* the page key held: a page operation, H's part here and the page's stock parameters in the stock handler */
    if (kind == FXV_PRESS && (key == KEY_RECORD || key == KEY_STOP || key == KEY_PLAY) &&
        dk_fw_input_key_down(word(view, VIEW_PAGE_KEY))) {
        page_operation(view, track, key);
        return 0;
    }
    if (detail < RATTLE_TRACKS) {
        if (key == FXV_NO && kind == FXV_PRESS)
            no_down = 1;
        else if (key < FXV_PUSH || key >= FXV_PUSH + 8u)
            return 0; /* every other key is the page's: FX, the track, the transport */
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
