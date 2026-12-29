/* DTII performance view. Only the UI pass publishes changed controls.
 * The key walker keeps releases with their presses even after the view closes. */
#include "scenes-catalog.h"
#include "scenes-view.h"
#include "mod-lanes.h"
#include "pattern-page.h"
#include "split-view.h"
#include "track-memory.h"
#include "track-pattern-fw.h"
#include "trig-view.h"
#include <dk/fxview.h>
#include <dk/shared/keys.h>
#include "dk_fw_input.h"
#include "dk_fw_view.h"
#ifdef __m68k__
#pragma GCC optimize("no-jump-tables")
#endif

extern uint32_t dkrt_blocks(void);
extern uint32_t dkrt_project_epoch(void);
extern int32_t dkrt_project_get(uint32_t, const char *, void *, uint32_t);
extern int32_t dkrt_project_put(uint32_t, const char *, const void *, uint32_t);

enum { RAMP = 12, CROSS = 30, RESCAN = 150, BUBBLE = 1200 };
static Scenes scenes;
static struct {
    uint32_t epoch, last_scan, last_turn, focus, notice;
    bool active, selecting;
    uint8_t pushed, moved;
} view;

static struct {
    ScValues from, applied, to;
    uint32_t start, duration;
} ramp;

bool sc_stage(const SceneBank *bank)
{
    uint8_t data[SC_BYTES];
    unsigned bytes = sc_encode(bank, data);
    return dkrt_project_put(view.epoch, "scenes", data, bytes) == 0;
}

static const char *load(void)
{
    uint8_t data[SC_BYTES];
    uint32_t epoch = dkrt_project_epoch();
    if (epoch && epoch == view.epoch)
        return NULL;
    memset(&scenes, 0, sizeof scenes);
    view.epoch = 0;
    if (!epoch)
        return "PROJECT NOT READY";
    int size = dkrt_project_get(epoch, "scenes", data, sizeof data);
    if (size < 0)
        return "SCENE READ FAILED";
    if (!sc_decode(&scenes.bank, data, size))
        return "CHECK SCENE DATA";
    view.epoch = epoch;
    return NULL;
}

static bool bases_changed(void)
{
    for (unsigned j = 0; j < scenes.panel.count; ++j) {
        const ScEntry *e = &scenes.list[j];
        int value = sc_read(e->id);
        if (e->base != (value < 0 || value > 127 ? SC_NONE : value))
            return true;
    }
    return false;
}

static int find(const ScValues *v, unsigned id)
{
    for (unsigned i = 0; i < v->n; i++)
        if (v->locks[i].id == id)
            return v->locks[i].offset;
    return 0;
}

static bool equal(const ScValues *a, const ScValues *b)
{
    if (a->n != b->n)
        return false;
    for (unsigned i = 0; i < a->n; i++)
        if (a->locks[i].id != b->locks[i].id || a->locks[i].offset != b->locks[i].offset)
            return false;
    return true;
}

/* Prioritize the incoming pair if a rapid succession of punches would
 * exceed the wire budget. Omitted addresses immediately return to LIVE. */
static void publish(uint32_t now)
{
    if (!ramp.duration)
        return;
    unsigned elapsed = now - ramp.start;
    ScValues values = {0};
    if (elapsed >= ramp.duration) {
        values = ramp.to;
        ramp.duration = 0;
    } else {
        for (unsigned side = 0; side < 2; side++) {
            const ScValues *v = side ? &ramp.from : &ramp.to;
            for (unsigned i = 0; i < v->n && values.n < SC_UNION; i++) {
                unsigned id = v->locks[i].id;
                int end = side ? find(&ramp.to, id) : v->locks[i].offset;
                if (side && end)
                    continue;
                int start = side ? v->locks[i].offset : find(&ramp.from, id);
                int amount = start + (end - start) * (int)elapsed / (int)ramp.duration;
                if (amount)
                    values.locks[values.n++] = (ScLock){id, amount};
            }
        }
    }
    if (!equal(&values, &ramp.applied)) {
        ramp.applied = values;
        sc_send(&ramp.applied);
    }
}

static void release(void)
{
    ramp.to.n = 0;
    ramp.duration = 1;
    publish(ramp.start + 1);
}

static void refresh(unsigned duration)
{
    uint32_t now = dkrt_blocks();
    if (!equal(&scenes.target, &ramp.to)) {
        ramp.from = ramp.applied;
        ramp.to = scenes.target;
        ramp.start = now;
        ramp.duration = duration;
    }
    if (scenes.panel.notice)
        view.notice = now;
    if (scenes.panel.focus != SC_NONE)
        view.focus = now;
    uint8_t *panel = tk_pattern_page_visible();
    if (panel)
        dk_fw_view_invalidate(panel);
}

void tk_scenes_open(uint8_t track)
{
    uint32_t pattern = tk_pattern_fw_selected_index();
    const char *error = pattern >= 128                ? "NO PATTERN"
                        : tk_pattern_page_recording() ? "EXIT REC FIRST"
                                                      : load();
    if (error) {
        tk_pattern_page_close();
        tk_split_notice(error);
        return;
    }
    view.active = true;
    view.last_scan = dkrt_blocks();
    view.last_turn = view.last_scan - 100;
    scenes.panel.track = track;
    scenes.panel.pattern = pattern;
    sc_start(&scenes);
    refresh(RAMP);
}

void tk_scenes_close(void)
{
    if (!view.active)
        return;
    view.active = view.selecting = false;
    view.pushed = view.moved = 0;
    scenes.panel.bypass = scenes.panel.a || scenes.panel.b;
    sc_start(&scenes);
    release();
    tk_pattern_page_close();
}

void tk_scenes_paint(uint8_t *bitmap, uint8_t *font)
{
    if (view.active)
        tk_scenes_draw(&scenes.panel, bitmap, font);
}

bool tk_scenes_tick(void)
{
    if (mod_tick())
        return true;
    if (!view.active)
        return false;
    uint32_t now = dkrt_blocks();
    uint32_t pattern = tk_pattern_fw_selected_index();
    ScenePanel *p = &scenes.panel;
    bool scan = now - view.last_scan >= RESCAN;
    if (pattern >= 128 ||
        (scan && (view.epoch != dkrt_project_epoch() || tk_pattern_page_recording()))) {
        tk_scenes_close();
        return false;
    }
    bool redraw = false;
    if (p->pattern != pattern) {
        view.moved |= view.pushed;
        release();
        sc_pattern(&scenes, (uint8_t)pattern);
        view.notice = now;
        redraw = true;
    }
    bool selecting = tk_pattern_page_selecting() || !tk_pattern_page_visible();
    if (selecting && p->punch) {
        sc_drop_punch(&scenes);
        redraw = true;
    }
    if (scan || (view.selecting && !selecting)) {
        view.last_scan = now;
        uint8_t track = tk_pattern_page_track();
        if (bases_changed()) {
            sc_rescan(&scenes);
            redraw = true;
        }
        if (track < TK_TRACKS && p->track != track) {
            view.moved |= view.pushed;
            sc_track(&scenes, track);
            redraw = true;
        }
    }
    view.selecting = selecting;
    if (p->focus != SC_NONE && now - view.focus >= BUBBLE) {
        p->focus = SC_NONE;
        redraw = true;
    }
    if (p->notice && now - view.notice >= BUBBLE) {
        p->notice = NULL;
        redraw = true;
    }
    if (redraw)
        refresh(RAMP);
    publish(now);
    return true;
}

static bool ready(void)
{
    return view.active && tk_pattern_page_visible() && !tk_pattern_page_selecting();
}

int tk_scenes_led(uint32_t logical)
{
    unsigned i = logical - LED_TRIG;
    if (i >= SC_SLOTS || !ready() || dk_fw_input_key_down(DK_KEY_FUNC))
        return -1;
    const ScenePanel *p = &scenes.panel;
    unsigned slot = i + 1;
    if (p->edit == slot)
        return 0x11;
    if (p->punch == slot)
        return dkrt_blocks() % 360 < 250 ? 0x71 : 0x72;
    if ((p->a == slot && p->mode != SC_PICK_B) || (p->b == slot && p->mode != SC_PICK_A))
        return 0x71;
    return p->stored & (1u << i) ? 0x41 : 0x02;
}

static bool press(unsigned key, bool func)
{
    ScenePanel *p = &scenes.panel;
    if (mod_key(key, func))
        return true;
    if (key == DK_KEY_MOD && !func &&
        (dk_fw_input_key_down(DK_KEY_PTN) != dk_fw_input_key_down(DK_KEY_TRK))) {
        if (view.active && p->edit) {
            p->notice = "YES KEEP  NO CANCEL";
            refresh(RAMP);
            return true;
        }
        if (!view.active && tk_pattern_page_recording()) {
            tk_split_notice("EXIT REC FIRST");
            return true;
        }
        return tk_pattern_page_scenes();
    }
    if (!view.active)
        return false;
    if (key == DK_KEY_TRK || key == DK_KEY_PTN) {
        view.moved |= view.pushed;
        view.selecting = true;
        if (p->punch) {
            sc_drop_punch(&scenes);
            refresh(RAMP);
        }
        return false;
    }
    if (!ready())
        return false;
    if (func && !(p->edit && (key == DK_KEY_FX || key == DK_KEY_MOD)))
        return false;
    if (key >= DK_KEY_TRIG1 && key <= DK_KEY_TRIG16) {
        sc_pad(&scenes, key - DK_KEY_TRIG1 + 1, true);
    } else if (key >= DK_KEY_ENC1 && key <= DK_KEY_ENC8) {
        if (p->mode == SC_PAGE)
            view.pushed |= 1u << (key - DK_KEY_ENC1);
        return true;
    } else if ((key >= DK_KEY_YES && key <= DK_KEY_RIGHT) ||
               (p->edit && key >= DK_KEY_SRC && key <= DK_KEY_MOD)) {
        /* A click belongs to the cell that was down. Changing pages or
         * leaving the editor must not clear a different lock on key up. */
        view.moved |= view.pushed;
        if (func && key == DK_KEY_FX)
            key = SC_SEND_KEY;
        if (func && key == DK_KEY_MOD)
            key = SC_MIX_KEY;
        if (!sc_key(&scenes, key)) {
            tk_scenes_close();
            return true;
        }
    } else if ((key >= DK_KEY_PAGE_TRIG && key <= DK_KEY_TEMPO) || key == DK_KEY_RECORD ||
               key == DK_KEY_KEYBOARD || key == DK_KEY_SONG) {
        if (!p->edit) {
            tk_scenes_close();
            return false;
        }
        p->notice = "YES KEEP  NO CANCEL";
    } else
        return false;
    refresh(key >= DK_KEY_TRIG1 && p->punch ? RAMP : CROSS);
    return true;
}

static void lift(unsigned key)
{
    if (!view.active)
        return;
    ScenePanel *p = &scenes.panel;
    if (key >= DK_KEY_TRIG1 && key <= DK_KEY_TRIG16) {
        sc_pad(&scenes, key - DK_KEY_TRIG1 + 1, false);
    } else if (key >= DK_KEY_ENC1 && key <= DK_KEY_ENC8) {
        unsigned id = key - DK_KEY_ENC1;
        unsigned bit = 1u << id;
        if ((view.pushed & ~view.moved & bit) && ready())
            sc_click(&scenes, id);
        view.pushed &= ~bit;
        view.moved &= ~bit;
    } else if (key >= DK_KEY_SRC && key <= DK_KEY_MOD && p->mode == SC_PAGE) {
        p->values = false;
    } else
        return;
    refresh(RAMP);
}

int tk_scenes_key(uint32_t key, uint32_t flags)
{
    static uint32_t owned[2];
    if (key > DK_KEY_COUNT)
        return 0;
    uint32_t *word = &owned[key / 32], bit = 1u << (key % 32);
    if (*word & bit) {
        if (fxv_key_flags(flags) == FXV_RELEASE) {
            *word &= ~bit;
            lift(key);
        }
        return 1;
    }
    if ((!view.active && !mod_panel()->open && key != DK_KEY_MOD) ||
        fxv_key_flags(flags) != FXV_PRESS ||
        !press(key, (flags & 2u) || dk_fw_input_key_down(DK_KEY_FUNC)))
        return 0;
    *word |= bit;
    return 1;
}

void tk_scenes_turn(uint32_t knob, int32_t delta, bool pushed)
{
    if (!ready() || !knob || knob > 9 || !delta)
        return;
    uint32_t now = dkrt_blocks();
    delta = tk_clamp(delta, -127, 127);
    if (knob <= 8) {
        uint8_t bit = 1u << (knob - 1);
        if (view.pushed & bit)
            view.moved |= bit;
        if (pushed || (view.pushed & bit))
            delta *= 4;
    } else if (scenes.panel.mode == SC_PLAY) {
        uint32_t interval = now - view.last_turn;
        view.last_turn = now;
        delta *= interval < 18 ? 4 : interval < 36 ? 2 : 1;
    }
    sc_turn(&scenes, knob - 1, delta);
    refresh(RAMP);
}
