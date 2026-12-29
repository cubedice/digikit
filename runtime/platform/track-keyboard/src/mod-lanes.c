/* Independent modulation lanes, live even with the parameter view closed.
 * Only the UI task owns the project data and the modulation snapshot. */
#include "mod-lanes.h"
#include "motion.h"
#include "pattern-page.h"
#include "track-memory.h"
#include "track-pattern-fw.h"
#include "track-pool.h"
#include "split-view.h"
#include "dk_fw_view.h"
#include <dk/shared/keys.h>
#ifdef __m68k__
#pragma GCC optimize("no-jump-tables", "no-tree-loop-distribute-patterns")
#endif
extern uint32_t dkrt_blocks(void);
extern uint32_t dkrt_project_epoch(void);
extern int32_t dkrt_project_get(uint32_t, const char *, void *, uint32_t);
extern int32_t dkrt_project_put(uint32_t, const char *, const void *, uint32_t);
extern volatile uint32_t pp_position[16];
static ModPanel panel;
static struct {
    uint32_t epoch, last, check, paint;
    uint16_t enabled, sources, env[16];
    Follow tracks[16];
    bool valid;
    ModValues sent;
} lanes;

const ModPanel *mod_panel(void)
{
    return &panel;
}

static int bound(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

unsigned mod_ms(unsigned knob)
{
    return (knob * knob + 4) / 8;
}

/* FLW1 stores eight bytes per configured receiver, in track order.
 * An empty pattern costs no entry in the project's 16 KiB overlay. */
static void storage_key(char key[10])
{
    memcpy(key, "follow000", 10);
    key[6] += panel.pattern / 100;
    key[7] += panel.pattern / 10 % 10;
    key[8] += panel.pattern % 10;
}

static bool valid(const Follow *r, unsigned t)
{
    return r->key && r->enabled <= 1 && r->source < 16 && r->attack <= 127 && r->release <= 127 &&
           r->gain && r->gain <= 32 && r->depth != -128 && sc_def(sc_id(t, r->key));
}

static bool store(bool save)
{
    char key[10];
    storage_key(key);
    uint8_t bytes[4 + 16 * 8];
    if (save) {
        unsigned used = 4;
        memcpy(bytes, "FLW1", 4);
        for (unsigned i = 0; i < 16; i++) {
            const Follow *r = i == panel.track ? &panel.draft : &lanes.tracks[i];
            if (!r->key)
                continue;
            bytes[used++] = i;
            uint8_t *b = bytes + used;
            used += 7;
            b[0] = r->enabled;
            b[1] = r->source;
            b[2] = r->key;
            b[3] = r->attack;
            b[4] = r->release;
            b[5] = r->gain;
            b[6] = (uint8_t)r->depth;
        }
        return dkrt_project_put(lanes.epoch, key, bytes, used) == 0;
    }
    int n = dkrt_project_get(lanes.epoch, key, bytes, sizeof bytes);
    if (!n)
        return true;
    if (n < 4 || n > (int)sizeof bytes || (n - 4) % 8 || !tk_bytes_equal(bytes, "FLW1", 4))
        return false;
    for (int at = 4; at < n; at += 8) {
        unsigned i = bytes[at];
        if (i >= 16 || (at > 4 && i <= bytes[at - 8]))
            return false;
        const uint8_t *b = bytes + at + 1;
        Follow r = {b[0], b[1], b[2], b[3], b[4], b[5], (int8_t)b[6]};
        if (!valid(&r, i))
            return false;
        lanes.tracks[i] = r;
    }
    return true;
}

static const Follow *route(unsigned i)
{
    return panel.open && panel.track == i ? &panel.draft : &lanes.tracks[i];
}

static void subscribe(void)
{
    uint16_t used = 0, tracks = 0;
    if (lanes.valid)
        for (unsigned i = 0; i < 16; i++) {
            const Follow *r = route(i);
            if (!r->enabled)
                continue;
            used |= 1u << r->source;
            tracks |= 1u << i;
        }
    lanes.enabled = tracks;
    lanes.sources = used;
    tk_pool_listen(used);
}

static void select_track(unsigned track)
{
    panel.track = track;
    panel.meter = 0;
    panel.dirty = false;
    panel.notice = NULL;
    panel.draft = lanes.tracks[track];
    if (!panel.draft.key)
        panel.draft = (Follow){0, 0, 36, 0, 36, 4, 64};
    motion_page(track, 0);
    subscribe();
}

static void invalidate(void)
{
    uint8_t *v = tk_pattern_page_visible();
    if (v)
        dk_fw_view_invalidate(v);
}

/* While running a queued pattern must not get the preceding pattern's
 * final hit. The committed pattern is authoritative until STOP. */
static void bind(uint32_t now, bool force)
{
    uint32_t pattern;
    unsigned flags = pp_position[5];
    if (flags & 2) {
        int i = tk_pattern_fw_index(pp_position[6]);
        if (!(flags & 1) || i < 0)
            return;
        pattern = (unsigned)i;
    } else
        pattern = tk_pattern_fw_selected_index();
    if (!force && panel.pattern == pattern && now - lanes.check < 32)
        return;
    lanes.check = now;
    uint32_t epoch = pattern < 128 ? dkrt_project_epoch() : 0;
    if (lanes.epoch == epoch && (!epoch || panel.pattern == pattern))
        return;
    bool was = panel.open;
    lanes.epoch = epoch;
    panel.pattern = pattern;
    tk_pool_listen(0);
    memset(lanes.tracks, 0, sizeof lanes.tracks);
    memset(lanes.env, 0, sizeof lanes.env);
    lanes.valid = epoch && store(false);
    motion_bind(epoch, pattern);
    if (was && !lanes.valid)
        mod_close();
    if (panel.open) {
        select_track(panel.track);
        panel.notice = "PATTERN CHANGED";
        invalidate();
    } else
        subscribe();
}

void mod_open(unsigned track)
{
    bind(dkrt_blocks(), true);
    if (!lanes.valid || track >= 16 || tk_pattern_page_recording()) {
        tk_pattern_page_close();
        tk_split_notice(!lanes.epoch   ? "PROJECT NOT READY"
                        : !lanes.valid ? "CHECK FOLLOW"
                                       : "EXIT REC FIRST");
        return;
    }
    panel.open = true;
    select_track(track);
    invalidate();
}

void mod_close(void)
{
    if (!panel.open)
        return;
    panel.open = false;
    motion_page(0, 0);
    if (panel.dirty)
        lanes.env[panel.track] = 0;
    subscribe();
    tk_pattern_page_close();
}

static void commit(void)
{
    if (!panel.dirty)
        return;
    if (!store(true)) {
        panel.notice = "SAVE FAILED";
        return;
    }
    lanes.tracks[panel.track] = panel.draft;
    panel.dirty = false;
    panel.notice = NULL;
}

bool mod_key(unsigned key, bool func)
{
    if (!panel.open || func || tk_pattern_page_selecting() || !tk_pattern_page_visible())
        return false;
    const MotionPanel *m = motion_panel();
    if (key == DK_KEY_PAGE) {
        if (m->lane ? m->dirty || m->state != MOTION_IDLE : panel.dirty) {
            if (!m->lane)
                panel.notice = "YES KEEP   NO UNDO";
        } else {
            panel.notice = NULL;
            motion_page(panel.track, (m->lane + 1) % (MOTION_LANES + 1));
        }
        invalidate();
        return true;
    }
    if (m->lane && (key == DK_KEY_YES || key == DK_KEY_ENC7 || key == DK_KEY_ENC8 ||
                    (key == DK_KEY_NO && m->state != MOTION_IDLE))) {
        motion_key(key);
        invalidate();
        return true;
    }
    if (key == DK_KEY_YES) {
        commit();
        invalidate();
        return true;
    }
    if (key == DK_KEY_NO) {
        mod_close();
        return true;
    }
    if (key == DK_KEY_RECORD || key == DK_KEY_KEYBOARD ||
        (key >= DK_KEY_PAGE_TRIG && key <= DK_KEY_TEMPO))
        mod_close();
    return false;
}

void mod_turn(unsigned knob, int delta)
{
    if (!panel.open || !knob || knob > 9 || !delta || tk_pattern_page_selecting())
        return;
    delta = bound(delta, -255, 255);
    if (motion_panel()->lane) {
        motion_turn(knob, delta);
        invalidate();
        return;
    }
    if (knob > 8)
        return;
    Follow *r = &panel.draft;
    panel.notice = NULL;
    switch (knob) {
    case 1:
        r->enabled = delta > 0;
        break;
    case 2:
        r->source = bound(r->source + delta, 0, 15);
        break;
    case 3:
    case 4:
        r->key = sc_select(panel.track, r->key, knob == 3, delta);
        break;
    case 5:
        r->attack = bound(r->attack + delta, 0, 127);
        break;
    case 6:
        r->release = bound(r->release + delta, 0, 127);
        break;
    case 7:
        r->gain = bound(r->gain + delta, 1, 32);
        break;
    case 8:
        r->depth = bound(r->depth + delta, -127, 127);
        break;
    }
    if (knob <= 2) {
        panel.meter = 0;
        lanes.env[panel.track] = 0;
    }
    panel.dirty = true;
    subscribe();
    invalidate();
}

static unsigned envelope(unsigned old, unsigned peak, const Follow *r, unsigned elapsed)
{
    unsigned goal = peak * r->gain;
    if (goal > 16384)
        goal = 16384;
    unsigned tau = mod_ms(goal > old ? r->attack : r->release) * 3;
    if (!tau || elapsed >= 12000)
        return goal;
    unsigned weight = 2 * elapsed;
    unsigned distance = goal > old ? goal - old : old - goal;
    unsigned move = (distance * weight + tau + weight - 1) / (tau + weight);
    return goal > old ? old + move : old - move;
}

static void render(unsigned elapsed, ModValues *out)
{
    unsigned peaks[16];
    for (unsigned i = 0; i < 16; i++)
        if (lanes.sources & (1u << i))
            peaks[i] = tk_pool_peak(i);
    for (unsigned t = 0; t < 16; t++) {
        if (!(lanes.enabled & (1u << t)))
            continue;
        const Follow *r = route(t);
        unsigned env = envelope(lanes.env[t], peaks[r->source], r, elapsed);
        lanes.env[t] = env;
        unsigned id = sc_id(t, r->key);
        int v = r->depth * (int)env;
        int delta = (v + (v < 0 ? -8192 : 8192)) / 16384;
        if (delta && sc_read(id) >= 0)
            out->locks[out->n++] = (ScLock){id, delta};
    }
}

bool mod_tick(void)
{
    uint32_t now = dkrt_blocks();
    bind(now, false);
    if (panel.open && tk_pattern_page_recording())
        mod_close();
    static ModValues out;
    out.n = 0;
    static bool moved;
    moved |= motion_tick(&out);
    if (panel.open && !tk_pattern_page_selecting() && now - lanes.paint >= 40) {
        /* A pad audition can select the source in the native track model.
         * Keep the receiver pinned for the lifetime of this visit. */
        unsigned value = (lanes.env[panel.track] * 100u + 8192u) / 16384u;
        if (motion_panel()->lane ? moved : panel.meter != value) {
            moved = false;
            panel.meter = value;
            invalidate();
        }
        lanes.paint = now;
    }
    if (lanes.enabled || out.n || lanes.sent.n) {
        if (lanes.enabled)
            render(now - lanes.last, &out);
        bool changed = out.n != lanes.sent.n;
        for (unsigned i = 0; i < out.n && !changed; ++i)
            changed = out.locks[i].id != lanes.sent.locks[i].id ||
                      out.locks[i].offset != lanes.sent.locks[i].offset;
        if (changed) {
            lanes.sent = out;
            sc_modulate(&out);
        }
    }
    lanes.last = now;
    return panel.open;
}
