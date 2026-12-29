/* DTII 1.17 FxPageView integration: the one owner of the view's table slots. The view and bitmap are borrowed for the
 * current callback only; no firmware View survives in our state.
 *
 * Every callback runs the stock function and the page adapters of the image (<dk/fxview.h>). An adapter is an optional
 * symbol: without it the call is skipped, and without any adapter the view behaves as the firmware's.
 *
 * The Track FX key's view is not an FxPageView: it is a plain ParameterPageView (pages 12 and 36: the Track FX page and its
 * extension page). Its draw, key, turn and encoder slots are this module's too (fxv_param_*) and go to the adapters of that view:
 * core/rattle's (RAT on cell H of the extension page and the RATTLE detail view). */
#include <stdbool.h>
#include <stdint.h>
#include <dk/fxview.h>
#include "dk_fw_draw.h"
#include "dk_fw_text.h"
#include "dk_fw_view.h"
extern void fxv_stock_param_draw(uint8_t *, uint8_t *);
extern void fxv_stock_draw(uint8_t *, uint8_t *);
extern void fxv_stock_help_draw(uint8_t *, uint8_t *);
extern uint32_t fxv_stock_key(uint8_t *, uint8_t *);
extern uint32_t fxv_stock_turn(uint8_t *, uint8_t *);
extern const uint32_t fxv_label_font;
extern void fxv_stock_focus_touch(uint8_t *, uint32_t);
extern uint8_t fxv_stock_focus_active(uint8_t *, uint32_t);
#define OPTIONAL __attribute__((weak))
extern int phrase_fxv_draw(uint8_t *, uint8_t *, int) OPTIONAL;
extern int phrase_fxv_key(uint8_t *, uint8_t *) OPTIONAL;
extern int phrase_fxv_turn(uint8_t *, uint8_t *) OPTIONAL;
extern int loop_fxv_draw(uint8_t *, uint8_t *, int) OPTIONAL;
extern int loop_fxv_key(uint8_t *, uint8_t *) OPTIONAL;
extern int loop_fxv_turn(uint8_t *, uint8_t *) OPTIONAL;
extern int rattle_fxv_draw(uint8_t *, uint8_t *, int) OPTIONAL;
extern int rattle_fxv_key(uint8_t *, uint8_t *) OPTIONAL;
extern int rattle_fxv_turn(uint8_t *, uint8_t *) OPTIONAL;
void fxv_view_draw(uint8_t *, uint8_t *);
void fxv_param_draw(uint8_t *, uint8_t *);
extern int phrase_dispatch_trig(uint8_t *) OPTIONAL;
extern int relay_trig(uint8_t *) OPTIONAL;
extern bool tk_prog_transport_key(uint32_t, uint32_t) OPTIONAL;
extern int tk_scenes_key(uint32_t, uint32_t) OPTIONAL;
extern int tk_scenes_led(uint32_t) OPTIONAL;
extern int tk_picker_key(uint32_t, uint32_t) OPTIONAL;
extern int tk_picker_led(uint32_t) OPTIONAL;
extern int phrase_led_claim(uint32_t) OPTIONAL;
extern void fxv_stock_led(uint8_t *, uint32_t, uint32_t, uint32_t);
extern void rtm_stop_key(uint32_t) OPTIONAL;
extern void rtm_help_draw(uint8_t *, uint8_t *) OPTIONAL;
extern void ip_help_draw(uint8_t *, uint8_t *) OPTIONAL;
extern void rattle_help_draw(uint8_t *, uint8_t *) OPTIONAL;

/* Pair a release with the owner of the press, even when the editor opens
 * or closes while the key is down. The stock walker keeps release callbacks. */
static bool transport_key(uint32_t key, uint32_t flags)
{
    static uint8_t held;
    uint8_t bit = (uint8_t)(1u << (key - 19u));
    uint32_t edge = fxv_key_flags(flags);
    if (held & bit) {
        if (edge == FXV_RELEASE) {
            held &= (uint8_t)~bit;
            tk_prog_transport_key(key, flags);
        }
        return true;
    }
    if (edge != FXV_PRESS || !tk_prog_transport_key(key, flags))
        return false;
    held |= bit;
    return true;
}

/* TRIG keys reach the stock sequencer before they reach the FX view; the track keyboard also takes KEYBOARD (18) in its chord editor. Called by fxv_walk_hook (walk.s) for every key event the key walker
 * gets (cf.page.hook.phrase_key_walk): 1 consumes the event (the walker returns true at once), 0 lets the walker go on. */
uint32_t fxv_key_filter(uint8_t *manager, uint8_t *event)
{
    (void)manager;
    uint32_t key = *(uint32_t *)(event + 12);
    const uint32_t flags = *(uint32_t *)(event + 16);
    if (tk_scenes_key && tk_scenes_key(key, flags))
        return 1;
    /* CHORDS owns local transport before the stock grid and transport views.
     * Its STOP must also leave a pending RELAY write alone. */
    if (key >= 19 && key <= 21 && tk_prog_transport_key && transport_key(key, flags))
        return 1;
    if (key == 21 && rtm_stop_key)
        rtm_stop_key(flags);
    if (((key >= 25 && key < 41) || key == 22 || key == 18) && tk_picker_key &&
        tk_picker_key(key, flags))
        return 1;
    if (key >= 25 && key < 41 &&
        ((phrase_dispatch_trig && phrase_dispatch_trig(event)) ||
         (relay_trig && relay_trig(event))))
        return 1;
    return 0;
}

void fxv_panel_led(uint8_t *manager, uint32_t logical, uint32_t layer, uint32_t value)
{
    /* KEYBOARD (2) belongs to Split, RECORD through STOP (10–12) to CHORDS.
     * Phrase only uses TRIG and PAGE. */
    if (logical == 2 || (logical >= 10 && logical <= 12) || (logical >= 26 && logical < 50)) {
        int claim = tk_scenes_led && logical >= 26 && logical < 42 ? tk_scenes_led(logical) : -1;
        if (claim < 0 && tk_picker_led)
            claim = tk_picker_led(logical);
        if (claim < 0 && logical >= 26 && phrase_led_claim)
            claim = phrase_led_claim(logical);
        if (claim >= 0) {
            layer = 2;
            value = (uint32_t)claim;
        }
    }
    fxv_stock_led(manager, logical, layer, value);
}

static uint32_t word(const uint8_t *p, uint32_t off)
{
    return *(const uint32_t *)(p + off);
}
static uint8_t *pointer(const uint8_t *p, uint32_t off)
{
    return (uint8_t *)(uintptr_t)word(p, off);
}
uint32_t fxv_page(uint8_t *v)
{
    uint32_t *vt = *(uint32_t **)v;
    return ((uint32_t (*)(uint8_t *))(uintptr_t)vt[34])(v);
}
/* The last drawable view whose draw slot is `draw`: one of this module's views. */
static uint8_t *visible(uint32_t draw)
{
    uint8_t *brain = dk_fw_view_brain_instance();
    uint8_t *manager = brain ? dk_fw_view_brain_view_manager(brain) : 0;
    if (!manager)
        return 0;
    /* The native drawable suffix excludes views covered by an opaque modal.
     * A passive transparent view can sit above FX (including on a normal FX
     * page), so the list's final node is not the input owner. Actual key and
     * encoder dispatch still decides whether our callbacks receive an event. */
    uint8_t *sentinel = manager + 0x14, *node = pointer(manager, 0x1c), *found = 0;
    for (uint32_t n = 0; n < 32 && node && node != sentinel; ++n, node = pointer(node, 0)) {
        uint8_t *view = pointer(node, 8);
        if (!view || view[0x30])
            continue;
        uint8_t *vt = pointer(view, 0);
        if (vt && word(vt, 16) == draw)
            found = view;
    }
    return found;
}
uint8_t *fxv_visible_view(void)
{
    return visible((uint32_t)(uintptr_t)fxv_view_draw);
}
uint8_t *fxv_visible_param_view(void)
{
    return visible((uint32_t)(uintptr_t)fxv_param_draw);
}
uint32_t fxv_key_flags(uint32_t flags)
{
    /* Native key-up has bit0 clear; bit4 identifies the release/click event.
     * Bit1 notifications may accompany a held FUNC chord, not a release. */
    if (flags & 16)
        return FXV_RELEASE;
    if (flags & 8)
        return FXV_REPEAT;
    if (flags & 1)
        return FXV_PRESS;
    if (flags & 2)
        return FXV_CHORD;
    return FXV_RELEASE;
}
/* FxPageView inherits ParameterPageView's encoder focus, as the SRC view does: +0x94 is its tracker (the stock countdown
 * that shows a turned control's value in place of its caption for a moment) and +0x190 the momentary show-values flag that
 * the stock FX key handler sets while FUNC + FX is held. Only A to H have a tracker entry. */
void fxv_focus_touch(uint8_t *view, uint32_t index)
{
    if (index < 8)
        fxv_stock_focus_touch(view + 0x94, index);
}
int fxv_focus_active(uint8_t *view, uint32_t index)
{
    return index < 8 && fxv_stock_focus_active(view + 0x94, index) != 0;
}
int fxv_values_shown(const uint8_t *view)
{
    return view[0x190] != 0;
}
void fxv_box(void *bitmap, int x, int y, int w, int h, int ink)
{
    if (w <= 0 || h <= 0)
        return;
    dk_fw_draw_fill_rect(bitmap, x, 64 - y - h, x + w - 1, 63 - y, ink);
}
void fxv_text(void *bitmap, int x, int y, const char *s, int ink)
{
    uint8_t *font = (uint8_t *)(uintptr_t)fxv_label_font;
    int width = 0;
    if (!ink) {
        /* Native font descriptor: +8 points at the per-character widths.
         * An inverted text is drawn as usual and its box, one pixel larger
         * on every side, is then inverted. */
        const uint8_t *widths = pointer(font, 8);
        for (const unsigned char *p = (const unsigned char *)s; *p; ++p)
            width += widths[*p] + 1;
        if (width)
            --width;
    }
    dk_fw_text_draw_box(bitmap, font, x, 59 - y, 1, 0, 0, "%s", s);
    if (!ink && width)
        fxv_box(bitmap, x - width / 2 - 1, y - 1, width + 2, 7, -1);
}
void fxv_view_draw(uint8_t *view, uint8_t *bitmap)
{
    fxv_stock_draw(view, bitmap);
    if (phrase_fxv_draw)
        phrase_fxv_draw(view, bitmap, 0);
    if (loop_fxv_draw)
        loop_fxv_draw(view, bitmap, 0);
}
void fxv_help_draw(uint8_t *help, uint8_t *bitmap)
{
    fxv_stock_help_draw(help, bitmap);
    /* The help view draws after every view, also after the SRC view of a RELAY or CANOPY track: what that page puts in the
     * header while SRC is held goes beside the stock text here, in the bubble's own font. */
    if (rtm_help_draw)
        rtm_help_draw(help, bitmap);
    if (ip_help_draw)
        ip_help_draw(help, bitmap);
    /* the Track FX key's view: RATTLE's header (the detail view's title, or RAT's value while it turns) */
    if (rattle_help_draw)
        rattle_help_draw(help, bitmap);
    uint8_t *view = fxv_visible_view();
    if (!view)
        return;
    /* The native passive HelpBubble paints after the FX view, including a
     * persistent global page label. A page adapter reclaims only its header,
     * leaving the bubble untouched whenever its page is not visible. */
    if (phrase_fxv_draw)
        phrase_fxv_draw(view, bitmap, 1);
    if (loop_fxv_draw)
        loop_fxv_draw(view, bitmap, 1);
}
uint32_t fxv_view_key(uint8_t *view, uint8_t *event)
{
    if (phrase_fxv_key && phrase_fxv_key(view, event))
        return 1;
    if (loop_fxv_key && loop_fxv_key(view, event))
        return 1;
    return fxv_stock_key(view, event);
}
uint32_t fxv_view_turn(uint8_t *view, uint8_t *event)
{
    if (phrase_fxv_turn && phrase_fxv_turn(view, event))
        return 1;
    if (loop_fxv_turn && loop_fxv_turn(view, event))
        return 1;
    return fxv_stock_turn(view, event);
}
uint32_t fxv_encoder_interface(uint8_t *receiver, uint8_t *event)
{
    return fxv_view_turn(receiver - 4, event);
}
/* The Track FX key's view (a plain ParameterPageView): the stock draw, key and turn, and the adapter of its extension page. Its key
 * and turn handlers are the ones FxPageView inherits, so the stock calls are the same. */
void fxv_param_draw(uint8_t *view, uint8_t *bitmap)
{
    fxv_stock_param_draw(view, bitmap);
    if (rattle_fxv_draw)
        rattle_fxv_draw(view, bitmap, 0);
}
uint32_t fxv_param_key(uint8_t *view, uint8_t *event)
{
    if (rattle_fxv_key && rattle_fxv_key(view, event))
        return 1;
    return fxv_stock_key(view, event);
}
uint32_t fxv_param_turn(uint8_t *view, uint8_t *event)
{
    if (rattle_fxv_turn && rattle_fxv_turn(view, event))
        return 1;
    return fxv_stock_turn(view, event);
}
uint32_t fxv_param_encoder(uint8_t *receiver, uint8_t *event)
{
    return fxv_param_turn(receiver - 4, event);
}
