/* DTII performance view. Only the UI pass publishes changed parameter pairs.
 * The key walker keeps releases with their presses even after the view closes. */
#include "scenes-model.h"
#include "scenes-view.h"
#include "pattern-page.h"
#include "split-view.h"
#include "track-memory.h"
#include "track-pattern-fw.h"
#include "trig-view.h"
#include <dk/fxview.h>
#include <dk/shared/keys.h>
#include "dk_fw_input.h"
#include "dk_fw_view.h"
#define SCENE_OPTIONAL
#include "../../instrument-play/src/cf/scene.h"
#include "../../phrase-control/src/scene.h"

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
    int8_t from[SC_TARGETS], applied[SC_TARGETS], to[SC_TARGETS];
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

static bool bases(bool catalog)
{
    bool changed = false;
    unsigned count = catalog ? SC_TARGETS : scenes.panel.count;
    for (unsigned j = 0; j < count; ++j) {
        unsigned i = catalog ? j : scenes.list[j];
        int value = -1;
        if (i < SC_FX) {
            if (instrument_scene_value && instrument_scene_apply)
                value = instrument_scene_value(i / 2, i & 1u ? SCENE_DRFT : SCENE_FOLD);
        } else if (phrase_scene_value && phrase_scene_apply) {
            value = phrase_scene_value(i == SC_FX ? SCENE_HALO : SCENE_COLR);
        }
        uint8_t base = value < 0 || value > 127 ? SC_NONE : (uint8_t)value;
        if (scenes.base[i] != base) {
            scenes.base[i] = base;
            changed = true;
        }
    }
    return changed;
}

/* Ramp from the last values actually sent. Skip unchanged tracks, including
 * all traffic on a static panel. The audio adapters retain ownership of their
 * base values, step locks and normal parameter smoothing. */
static void publish(uint32_t now)
{
    if (!ramp.duration)
        return;
    unsigned elapsed = now - ramp.start;
    for (unsigned i = 0; i < SC_TARGETS; i += 2) {
        bool changed = false;
        for (unsigned j = i; j <= i + 1; ++j) {
            int value = ramp.to[j];
            if (elapsed < ramp.duration) {
                int from = ramp.from[j];
                value = from + (value - from) * (int)elapsed / (int)ramp.duration;
            }
            if (ramp.applied[j] != value) {
                changed = true;
                ramp.applied[j] = (int8_t)value;
            }
        }
        if (changed) {
            if (i < SC_FX && instrument_scene_apply)
                instrument_scene_apply(i / 2, ramp.applied[i], ramp.applied[i + 1]);
            if (i == SC_FX && phrase_scene_apply)
                phrase_scene_apply(ramp.applied[i], ramp.applied[i + 1]);
        }
    }
    if (elapsed >= ramp.duration)
        ramp.duration = 0;
}

static void release(void)
{
    memset(ramp.to, 0, sizeof ramp.to);
    ramp.duration = 1;
    publish(ramp.start + 1);
}

static void refresh(unsigned duration)
{
    uint32_t now = dkrt_blocks();
    if (!tk_bytes_equal(scenes.target, ramp.to, SC_TARGETS)) {
        memcpy(ramp.from, ramp.applied, SC_TARGETS);
        memcpy(ramp.to, scenes.target, SC_TARGETS);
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
    bases(true);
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
        bases(true);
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
        if (bases(p->edit != 0)) {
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
    if (key == DK_KEY_MOD && !func && dk_fw_input_key_down(DK_KEY_PTN) &&
        !dk_fw_input_key_down(DK_KEY_TRK)) {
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
    if (func && !(p->edit && key == DK_KEY_FX))
        return false;
    if (key >= DK_KEY_TRIG1 && key <= DK_KEY_TRIG16) {
        /* A new endpoint, punch or draft may use a currently unobserved
         * track. Otherwise only the sounding rows are polled. */
        if (!p->edit && bases(true))
            sc_rescan(&scenes);
        sc_pad(&scenes, key - DK_KEY_TRIG1 + 1, true);
    } else if (key >= DK_KEY_ENC1 && key <= DK_KEY_ENC8) {
        if (p->mode == SC_PAGE)
            view.pushed |= 1u << (key - DK_KEY_ENC1);
        return true;
    } else if ((key >= DK_KEY_YES && key <= DK_KEY_RIGHT) ||
               (p->edit && (key == DK_KEY_SRC || (func && key == DK_KEY_FX)))) {
        /* A click belongs to the cell that was down. Changing pages or
         * leaving the editor must not clear a different lock on key up. */
        view.moved |= view.pushed;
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
        if (p->punch == key - DK_KEY_TRIG1 + 1)
            bases(true);
        sc_pad(&scenes, key - DK_KEY_TRIG1 + 1, false);
    } else if (key >= DK_KEY_ENC1 && key <= DK_KEY_ENC8) {
        unsigned id = key - DK_KEY_ENC1;
        unsigned bit = 1u << id;
        if ((view.pushed & ~view.moved & bit) && ready())
            sc_click(&scenes, id);
        view.pushed &= ~bit;
        view.moved &= ~bit;
    } else if ((key == DK_KEY_SRC && p->page < 2) || (key == DK_KEY_FX && p->page == 2)) {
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
    if ((!view.active && key != DK_KEY_MOD) || fxv_key_flags(flags) != FXV_PRESS ||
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
