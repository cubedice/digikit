/* A plain opaque View above the parameter page lets the firmware
 * keep the exact page, its subpage and the regular track handlers. */
#include "pattern-page.h"
#include "progression-view.h"
#include "split-view.h"
#include "scenes-view.h"
#include "mod-lanes.h"
#include "track-pattern-fw.h"
#include "track-capture.h"
#include "trig-view.h"
#include "../../ui/src/fw_block.h"
#include "../../ui/src/fw_view.h"
#include "../../ui/src/std_fn.h"
#include "dk_fw_draw.h"
#include "dk_fw_input.h"
#include "dk_fw_page.h"
#include "dk_fw_project.h"
#include "dk_fw_text.h"
#include "dk_fw_window.h"

extern uint32_t tk_trig_stock_track(uint32_t model);
extern const uint32_t tk_trig_label_font;

enum { TRACK = 16, PATTERN = 23 };
bool tk_pattern_page_pending;
enum Editor { CHORDS, SPLIT, SCENES, LANES };
static enum Editor request, showing;
static bool request_builder;
static uint8_t request_track = TK_TRACKS, request_page;
static uint8_t *panel; /* Owned by the stack until the detach callback. */

static bool named(const View *view, const char *name)
{
    const char *s = (const char *)(uintptr_t)view->name;
    if (!s)
        return false;
    while (*name && *name == *s) {
        ++name;
        ++s;
    }
    return *s == *name;
}

/* Only admit the normal performance stack. In particular, do not dismiss a
 * chain, a menu, a confirmation or a selector belonging to another screen. */
static uint8_t parameter_track(uint8_t **selector, bool split)
{
    uint8_t *brain = dk_fw_view_brain_instance();
    uint8_t *manager = brain ? dk_fw_view_brain_view_manager(brain) : NULL;
    if (!manager)
        return TK_TRACKS;
    ViewStackNode *end = (ViewStackNode *)(manager + offsetof(ViewStackController, sentinel));
    ViewStackNode *node = (ViewStackNode *)(uintptr_t)end->prev;
    for (unsigned n = 0; n < 32 && node && node != end;
         ++n, node = (ViewStackNode *)(uintptr_t)node->prev) {
        uint8_t *v = (uint8_t *)(uintptr_t)node->view;
        const View *view = (const View *)v;
        if (!v || v[0x30] || v == panel)
            continue;
        if (named(view, "ParameterPageView")) {
            uint32_t model = read_u32(v + TRACK_MODEL);
            uint32_t track = model ? tk_trig_stock_track(model) : TK_TRACKS;
            return track < TK_TRACKS ? (uint8_t)track : TK_TRACKS;
        }
        /* While open, only read the underlying model. There is no selector
         * to dismiss and a temporary stock track overlay can still be up. */
        if (panel && !selector)
            continue;
        if (selector && named(view, split ? "TrackSelectionView" : "PatternSelect"))
            *selector = v;
        else if (view->opaque || (!named(view, "HelpBubbleView") && !named(view, "KeyboardView") &&
                                  !named(view, "PatternGridView") && !named(view, "TempoLedView") &&
                                  !named(view, "SamplerLedView")))
            break;
    }
    return TK_TRACKS;
}

uint8_t tk_pattern_page_track(void)
{
    return parameter_track(NULL, false);
}

bool tk_pattern_page_recording(void)
{
    extern const uint8_t tk_seq_record_ui_lit[];
    const uint8_t *b = tk_seq_record_ui_lit;
    uintptr_t address = (uintptr_t)b[0] << 24 | (uintptr_t)b[1] << 16 | (uintptr_t)b[2] << 8 | b[3];
    const volatile uint8_t *ui = *(const volatile uint8_t *const volatile *)address;
    /* +269 is a counted enable, also set on an idle SRC page. The stock
     * grid and step LED paths qualify it with their own mode (findings 205,
     * 349). A queued live record only takes the pads once playing. */
    extern volatile uint32_t pp_position[16];
    return ui && ((ui[RECORD_ACTIVE] && (ui[RECORD_GRID] || ui[RECORD_STEP])) ||
                  (ui[RECORD_LIVE] && (pp_position[5] & 1u)));
}

bool tk_pattern_page_keyboard(void)
{
    /* DTII 1.17 keeps KeyboardView on the stack even when KEYBOARD is off.
     * Read the native mode, independent of the temporary STEP key hold. */
    uintptr_t project = dk_fw_project_singleton();
    uintptr_t settings = project ? read_u32((const uint8_t *)project + 0x40) : 0;
    return settings && read_u32((const uint8_t *)settings + 0x38);
}

bool tk_pattern_page_selecting(void)
{
    if (dk_fw_input_key_down(TRACK) || dk_fw_input_key_down(PATTERN))
        return true;
    /* A tap of PTN leaves PatternSelect waiting for a number after key-up. */
    if (!panel)
        return false;
    uintptr_t manager = ((View *)panel)->mgr;
    if (!manager)
        return false;
    ViewStackNode *end = (ViewStackNode *)(manager + offsetof(ViewStackController, sentinel));
    ViewStackNode *top = (ViewStackNode *)(uintptr_t)end->prev;
    return top && top != end && top->view && top->view != (uintptr_t)panel &&
           named((View *)(uintptr_t)top->view, "PatternSelect");
}

static void close_view(uint8_t *view)
{
    ((void (*)(uint8_t *))(uintptr_t)vtable(view)[VT_CLOSE])(view);
}

static bool shortcut(bool scenes)
{
    bool split = dk_fw_input_key_down(TRACK);
    bool pattern = dk_fw_input_key_down(PATTERN);
    if (split == pattern)
        return false;
    uint8_t *selector = NULL;
    if (parameter_track(&selector, split) >= TK_TRACKS || !selector)
        return false;
    /* PatternSelect normally closes on KEYBOARD, then passes the press down
     * to KeyboardView. TrackSelectionView closes itself on TRK release. */
    if (!split)
        close_view(selector);
    request = scenes ? (split ? LANES : SCENES) : split ? SPLIT : CHORDS;
    request_builder = false;
    request_track = TK_TRACKS;
    tk_pattern_page_pending = true;
    return true;
}

bool tk_pattern_page_shortcut(void)
{
    return shortcut(false);
}

bool tk_pattern_page_scenes(void)
{
    return shortcut(true);
}

void tk_pattern_page_chords(uint8_t track, uint8_t page, bool from_builder)
{
    if (panel)
        return;
    request = CHORDS;
    request_track = track;
    request_page = page;
    request_builder = from_builder;
    tk_pattern_page_pending = true;
}

uint8_t *tk_pattern_page_visible(void)
{
    return panel && !panel[0x30] && !((View *)panel)->blocked ? panel : NULL;
}

void tk_pattern_page_close(void)
{
    if (panel && !panel[0x30])
        close_view(panel);
}

static void dismiss(void)
{
    if (showing == LANES)
        mod_close();
    else if (showing == SCENES)
        tk_scenes_close();
    else if (showing == SPLIT)
        tk_split_view_close();
    else
        tk_prog_view_dismiss();
}

static void detached(const uint32_t *data)
{
    if (panel == (uint8_t *)(uintptr_t)data[0]) {
        panel = NULL;
        dismiss();
        showing = CHORDS;
    }
}

/* The two inverted, one-pixel rounded boxes of the stock help bar. */
static void invert_bar(uint8_t *bitmap, int left, int right)
{
    dk_fw_draw_fill_rect(bitmap, left + 1, 54, right - 1, 63, -1);
    dk_fw_draw_fill_rect(bitmap, left, 55, left, 62, -1);
    dk_fw_draw_fill_rect(bitmap, right, 55, right, 62, -1);
}

static void draw(uint8_t *view, uint8_t *bitmap)
{
    uint32_t pattern = tk_pattern_fw_selected_index();
    if (pattern >= 128)
        return;
    uint8_t *font = (uint8_t *)(uintptr_t)tk_trig_label_font;
    if (showing == LANES) {
        mod_draw(bitmap, font);
        return;
    }
    if (showing == SCENES) {
        tk_scenes_paint(bitmap, font);
        return;
    }
    dk_fw_text_draw_box(bitmap, font, 1, 57, 0, 0, 0, "%c%02d", 'A' + pattern / 16,
                        1 + pattern % 16);
    dk_fw_draw_fill_rect(bitmap, 0, 53, 127, 53, -1);
    if (showing == SPLIT) {
        tk_split_view_draw(bitmap, font);
        return;
    }
    uint8_t track = tk_prog_view_track();
    if (track >= TK_TRACKS)
        return;
    dk_fw_text_draw_box(bitmap, font, 126, 57, 2, 0, 0, "T%02d", track + 1);
    tk_prog_view_draw(view, bitmap, font);
    const char *message = tk_prog_view_notice();
    if (message) {
        /* DTII 1.17 keeps 8-byte font objects together. Relative to the
         * anchored parameter font, the pattern number is eight slots back
         * and the help text two. draw_fmt takes the live object. */
        const uint8_t *operand = &dk_fw_page_native_font_operand;
        __asm__("" : "+r"(operand));
        uint8_t *fonts = (uint8_t *)(uintptr_t)read_u32(operand);
        dk_fw_draw_fill_rect(bitmap, 0, 53, 127, 63, 0);
        dk_fw_text_draw_fmt(bitmap, fonts - 8 * 8, 2, 56, 0, "%c%02d", 'A' + pattern / 16,
                            1 + pattern % 16);
        dk_fw_text_draw_fmt(bitmap, fonts - 2 * 8, 19, 56, 0, "%s", message);
        invert_bar(bitmap, 0, 14);
        invert_bar(bitmap, 17, 127);
    }
}

static uint32_t key(uint8_t *view, uint8_t *event)
{
    /* SCENES claims its edges in the key walker, ahead of the sequencer. */
    if (showing == SCENES || showing == LANES)
        return 0;
    uint32_t code = read_u32(event + EVENT_NUMBER);
    /* A normal page key returns to stock navigation. TRK, PTN and their
     * selection gestures pass through. CHORDS transport runs before the walk. */
    if (code >= 1 && code <= 9 && (read_u32(event + EVENT_VALUE) & 1u)) {
        dismiss();
        return 0;
    }
    if (tk_pattern_page_selecting())
        return 0;
    if (showing == SPLIT)
        return tk_split_view_key(view, code, read_u32(event + EVENT_VALUE));
    return tk_prog_view_key(view, tk_prog_view_track(), TK_PATTERN_PAGE, true, code,
                            read_u32(event + EVENT_VALUE));
}

/* The encoder walker passes the secondary interface, four bytes into View. */
static uint32_t turn(uint8_t *receiver, uint8_t *event)
{
    if (showing == LANES) {
        mod_turn(read_u32(event + EVENT_NUMBER), (int32_t)read_u32(event + EVENT_VALUE));
        return 1;
    }
    if (showing == SCENES) {
        tk_scenes_turn(read_u32(event + EVENT_NUMBER), (int32_t)read_u32(event + EVENT_VALUE),
                       event[EVENT_PUSHED] != 0);
        return 1;
    }
    if (showing == SPLIT)
        return tk_split_view_turn(receiver - 4, read_u32(event + EVENT_NUMBER),
                                  (int32_t)read_u32(event + EVENT_VALUE));
    return tk_prog_view_turn(receiver - 4, tk_prog_view_track(), TK_PATTERN_PAGE, true,
                             read_u32(event + EVENT_NUMBER),
                             (int32_t)read_u32(event + EVENT_VALUE));
}

void tk_pattern_page_open(void)
{
    /* Keep the stock selector on top until it sees TRK up. Never push a new
     * editor over one which has closed but is still on the stack. */
    bool track_shortcut = request == SPLIT || request == LANES;
    if (!tk_pattern_page_pending || (track_shortcut && dk_fw_input_key_down(TRACK)) ||
        (panel && panel[0x30]))
        return;
    /* The decoder can publish TRK up before TrackSelectionView receives
     * the release. Consuming the request in that gap loses the shortcut:
     * the selector still hides the parameter page. */
    if (track_shortcut) {
        uint8_t *selector = NULL;
        parameter_track(&selector, true);
        if (selector)
            return;
    }
    uint8_t origin = request_track;
    bool capture = request_builder;
    request_track = TK_TRACKS;
    request_builder = false;
    tk_pattern_page_pending = false;
    /* Discard an encoder shortcut if its page or track went away before
     * this UI pass. A selector shortcut intentionally follows the selection. */
    if (origin < TK_TRACKS && !tk_trig_visible(origin, request_page))
        return;
    if (panel || tk_prog_view_track() < TK_TRACKS) {
        tk_pattern_page_pending = request != showing;
        dismiss();
        return;
    }
    uint8_t track = origin < TK_TRACKS ? origin : tk_pattern_page_track();
    if (track >= TK_TRACKS)
        return;
    /* As for core/ui's module views, retain both stock destructors and the
     * shared block. CHORDS also needs the encoder virtual (finding 155). */
    uint8_t *block = ui_new_block(sizeof(View), &fw_confirm_cb_vt);
    if (block) {
        uint8_t *v = block + 0x10;
        dk_fw_view_view_ctor(v, request == LANES    ? "TrackMod"
                                : request == SCENES ? "PatternScenes"
                                : request == SPLIT  ? "KeyboardSplit"
                                                    : "PatternChords");
        static uint32_t primary[VT_WORDS], encoder[5];
        if (!primary[2]) {
            for (int i = 0; i < VT_WORDS; ++i)
                primary[i] = vtable(v)[i - 2];
            for (int i = 0; i < 5; ++i)
                encoder[i] = vtable(v + 4)[i - 2];
            primary[2 + VT_KEY] = (uintptr_t)key;
            primary[2 + VT_PAINT] = (uintptr_t)draw;
            encoder[2 + 2] = (uintptr_t)turn;
        }
        *(uint32_t **)v = primary + 2;
        *(uint32_t **)(v + 4) = encoder + 2;
        ((View *)v)->opaque = 1;
        fn gone = ui_make_fn((uintptr_t)v, 0, detached);
        ((void (*)(uint8_t *, fn *))(uintptr_t)vtable(v)[VT_DETACH_ADD])(v, &gone);
        if (ui_push_shared(block)) {
            panel = v;
            showing = request;
            if (showing == LANES)
                mod_open(track);
            else if (showing == SCENES)
                tk_scenes_open(track);
            else if (showing == SPLIT)
                tk_split_view_open(v);
            else
                tk_prog_view_open(v, track, TK_PATTERN_PAGE, capture);
            return;
        }
    }
    tk_split_notice(request == LANES    ? "MOD UNAVAILABLE"
                    : request == SCENES ? "SCENES UNAVAILABLE"
                    : request == SPLIT  ? "SPLIT UNAVAILABLE"
                                        : "CHORDS UNAVAILABLE");
}
