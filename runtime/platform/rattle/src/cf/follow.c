/* core/rattle, ColdFire: the DSP follows the Sound (docs/plans/rattle-track-fx.md, step 4e; findings 384, 385 and 388).
 *
 * Each track's DSP takes the RATTLE values of the Sound the stock frame handler copied into the track's parameter mirror, when and
 * where it takes OVER's:
 * - the copy client (rattle_mirror_copy, the hook of follow.s at the stock mirror copy FUN_4002d438): at a trig that copies another
 *   Sound (a queued pattern switch's later trig, a sound lock's pool Sound, a TRIG key while stopped) the track takes that Sound's
 *   values as a step;
 * - the due client (rattle_due, from core/lock-watch): a note trig after an edit's glide steps the track to its values, as a stock
 *   trig steps the parameters an edit marked;
 * - the UI pass (rattle_tick, an image tick): a change of the values of the Sound a track follows (a load, a paste, a reload) glides,
 *   as the stock smoother glides an encoder turn;
 * - the views' edits (rattle_edit): the stock writes only the turned parameter into the track's mirror (finding 388, "An edit after a
 *   pattern selection"), so the track takes only the controls an edit changed, on top of what it plays, and glides to them at once.
 * A track without a trig keeps the values it has: a pattern selection changes nothing until the track's next trig copies. An edit in
 * that window (the views edit the new pattern's Sound) changes only the turned control; the trig then copies the edited Sound whole.
 *
 * The tail writer (rattle_write_frame, called by core/dsp-link in the block interrupt as it sends the frame) puts one track's update
 * into the frame: tail word 18 and the pad halfword before the tail (finding 388), 48 bits (src/dsp/rattle.s has the layout). A step
 * goes first, then any other pending update, else the next track in turn (a refresh of every track each 16 blocks, which the DSP
 * takes as a repeat unless its state was lost). The frame handler sends the frame it built at the end of its previous run, then
 * applies the due events and builds the next one (finding 385), so an update queued at a due event goes out in the frame that
 * carries the stock values of the same event. k tracks queued in one block reach the DSP over k blocks.
 *
 * The block interrupt and the UI task share the queue: the UI task masks interrupts while it changes a track's values or bits. */
#if defined(__m68k__) && defined(__GNUC__)
/* No implicit memcpy/memset calls: this object links without libc. */
#pragma GCC optimize("no-tree-loop-distribute-patterns")
#endif
#include <stdint.h>

#include "rattle.h"

#ifdef RATTLE_HOST
/* tests/cf_harness.c: the native memory (store.c's rt_native) and the interrupt mask of the host */
u32 dkrt_irq_mask(void);
void dkrt_irq_restore(u32 sr);
#else
#define rt_native(address) ((const u8 *)(uintptr_t)(address))
extern u32 dkrt_irq_mask(void);
extern void dkrt_irq_restore(u32 sr);
#endif
#define RT_HALF(a) (*(volatile u16 *)(uintptr_t)rt_native(a))

RattleSettings rattle_settings[RATTLE_TRACKS];
RattleStats rattle_stats;
/* For tests: the last update written (W, P) and the frames written. */
volatile u32 rattle_frame_last[3];

/* the Sound each track follows: its last trig's copy (the live kit's at the boot); 0: not yet */
static u32 rt_sound[RATTLE_TRACKS];
/* what each track plays without its trig's locks (step 4f): a note trig restores it and applies its own locks on top, as the stock
 * restores the parameters the last trig locked; rattle_settings is what it plays */
static RattleSettings rt_base[RATTLE_TRACKS];
/* the cells the track's last trigs locked (for tests) */
u8 rattle_locked[RATTLE_TRACKS];
/* that Sound's values as the track last took them: the UI pass glides when they change, not when an edit of another Sound (after a
 * pattern selection) made the track's values differ from them */
static RattleSettings rt_seen[RATTLE_TRACKS];
static volatile u32 rt_pend;  /* tracks with an update to send */
static volatile u32 rt_steps; /* of those, the steps */
static volatile u32
    rt_glided;      /* tracks whose last update was a glide: their next note trig steps them */
static u32 rt_next; /* where the search for a pending track starts (round robin among them) */
static u32 rt_rr;   /* the next track of the refresh */

u32 rattle_frame_check(u32 w, u32 body)
{
    return ((w ^ body << 23 ^ RATTLE_FRAME_SALT) * RATTLE_FRAME_HASH) >> 25;
}

void rattle_frame_encode(u32 *w, u32 *p, u32 track, u32 step, const RattleSettings *s)
{
    RattleSettings d;
    u32 cab, rout, cors, body;
    int out;
    if (!(s->flags & RATTLE_ON)) {
        rattle_defaults(&d, 0);
        d.rat = 0;
        s = &d;
    }
    cab = s->cab > 2u ? 1u : s->cab;
    rout = s->rout & 1u;
    out = s->out < -18 ? -18 : s->out > 6 ? 6 : s->out;
    cors = (cab * 25u + (u32)(out + 18)) * 2u + rout;
    body = cors << 1 | (step & 1u);
    *w = (u32)(s->drive > 127u ? 127u : s->drive) << 25 |
         (u32)(s->tone > 127u ? 127u : s->tone) << 18 | (u32)(s->sag > 127u ? 127u : s->sag) << 11 |
         (u32)(s->rat > 127u ? 127u : s->rat) << 4 | (track & 15u);
    *p = body << 7 | rattle_frame_check(*w, body);
}

static int same(const RattleSettings *a, const RattleSettings *b)
{
    if ((a->flags & RATTLE_ON) != (b->flags & RATTLE_ON))
        return 0;
    if (!(a->flags & RATTLE_ON))
        return 1;
    return a->drive == b->drive && a->tone == b->tone && a->sag == b->sag && a->cab == b->cab &&
           a->out == b->out && a->rout == b->rout && a->rat == b->rat;
}

/* field by field: a struct copy is a call of memcpy, which no core object has */
static void copy(RattleSettings *d, const RattleSettings *s)
{
    d->drive = s->drive;
    d->tone = s->tone;
    d->sag = s->sag;
    d->cab = s->cab;
    d->out = s->out;
    d->rout = s->rout;
    d->rat = s->rat;
    d->flags = s->flags;
    d->pattern = s->pattern;
}

static void put(u32 track, const RattleSettings *s)
{
    copy(&rattle_settings[track], s);
}

/* With interrupts masked or in the block interrupt. */
static void queue(u32 track, int step)
{
    u32 bit = 1u << track;
    rt_pend |= bit;
    if (step) {
        rt_steps |= bit;
        rt_glided &= ~bit;
        ++rattle_stats.steps;
    } else {
        rt_glided |= bit;
        ++rattle_stats.glides;
    }
}

/* follow.s, in the frame handler (an interrupt): FUN_4002d438 copies `sound` into the mirror of `track` (after its checks). The trig's
 * locks come next, at its due event (rattle_due). */
void rattle_mirror_copy(u32 sound, u32 track)
{
    RattleSettings s;
    if (track >= RATTLE_TRACKS || !sound)
        return;
    rattle_sound_values(sound, &s);
    rt_sound[track] = sound;
    copy(&rt_seen[track], &s);
    copy(&rt_base[track], &s);
    put(track, &s);
    queue(track, 1);
    ++rattle_stats.copies;
}

/* core/lock-watch, at a due event (an interrupt): `site` 1 a trigless lock, 2 a note, `event` the stock event whose lock list (+0x54)
 * carries the trig's locks. A note restores what the track plays without locks and applies its own (step 4f); a trigless lock
 * applies on top and holds until the next note. Either goes out as a step, in the frame of the stock values of the same event; a note
 * after a glide steps the track too. */
void rattle_due(u32 track, u32 event, u32 site)
{
    RattleLocks l;
    RattleSettings v;
    if (track >= RATTLE_TRACKS || (site != 1u && site != 2u))
        return;
    rattle_event_locks(event, &l);
    if (site == 1u && !l.mask)
        return;
    copy(&v, site == 2u ? &rt_base[track] : &rattle_settings[track]);
    rattle_lock_apply(&v, &l);
    if (l.mask)
        ++rattle_lock_info[8];
    rattle_locked[track] = (u8)(site == 2u ? l.mask : rattle_locked[track] | l.mask);
    if (same(&v, &rattle_settings[track]) && !(site == 2u && rt_glided >> track & 1u))
        return;
    if (rt_glided >> track & 1u)
        ++rattle_stats.due_steps;
    put(track, &v);
    queue(track, 1);
}

/* The views (ui.c): an edit of the track's Sound in the live kit; it glides at once. A track that plays the Sound it follows, as it
 * was, takes the edited Sound whole. Otherwise (the edited Sound is the new pattern's, after a selection and before the track's next
 * trig, or the track already took such an edit) it takes only the controls the edit changed, on top of the values it plays, as the
 * stock writes only the turned parameter into the mirror; it keeps following the Sound its last trig copied. */
/* `v` with the controls that differ between `before` and `after` taken from `after` (a track without values plays the initial
 * ones, RAT 0). */
static void changed(RattleSettings *v, const RattleSettings *now, const RattleSettings *before,
                    const RattleSettings *after)
{
    u32 c;
    if (now->flags & RATTLE_ON) {
        copy(v, now);
    } else {
        rattle_defaults(v, now->pattern);
        v->flags = 0;
    }
    for (c = 0; c < RATTLE_CONTROLS; c++)
        if (rattle_get(before, c) != rattle_get(after, c))
            rattle_put(v, c, rattle_get(after, c));
    v->flags |= after->flags & RATTLE_ON;
}

int rattle_edit(u32 track, const RattleSettings *s)
{
    RattleSettings before, after, v;
    u32 sound = rattle_track_sound(track), sr;
    rattle_sound_values(sound, &before);
    if (!rattle_sound_put(sound, s))
        return 0;
    rattle_sound_values(sound, &after);
    sr = dkrt_irq_mask();
    /* what it plays without locks: the edited Sound whole when that is the Sound it follows, unedited; else the turned controls */
    if (sound == rt_sound[track] && same(&rt_base[track], &rt_seen[track])) {
        copy(&rt_base[track], &after);
        copy(&rt_seen[track], &after);
    } else {
        changed(&v, &rt_base[track], &before, &after);
        copy(&rt_base[track], &v);
        if (sound == rt_sound[track])
            copy(&rt_seen[track], &after);
    }
    /* what it plays: the turned controls, over the locks of its trig as well (stock writes only the turned parameter) */
    changed(&v, &rattle_settings[track], &before, &after);
    put(track, &v);
    queue(track, 0);
    dkrt_irq_restore(sr);
    ++rattle_stats.edits;
    return 1;
}

/* The image tick, once per UI pass: a track whose followed Sound's values changed (a load, a paste, a reload) glides to them. A track
 * that has not followed a Sound yet (the boot) takes the live kit's. */
void rattle_tick(void)
{
    u32 t;
    for (t = 0; t < RATTLE_TRACKS; t++) {
        RattleSettings s;
        u32 sr = dkrt_irq_mask(), sound = rt_sound[t];
        if (!sound)
            sound = rt_sound[t] = rattle_track_sound(t);
        if (sound) {
            rattle_sound_values(sound, &s);
            if (!same(&s, &rt_seen[t])) {
                copy(&rt_seen[t], &s);
                copy(&rt_base[t],
                     &s); /* a load, paste or reload: the trig's locks wait for the next trig */
                if (!same(&s, &rattle_settings[t])) {
                    put(t, &s);
                    queue(t, 0);
                    ++rattle_store_info.followed;
                }
            }
        }
        dkrt_irq_restore(sr);
    }
}

static u32 pick(u32 mask)
{
    u32 i, t;
    for (i = 0; i < RATTLE_TRACKS; i++) {
        t = (rt_next + i) & (RATTLE_TRACKS - 1u);
        if (mask >> t & 1u) {
            rt_next = (t + 1u) & (RATTLE_TRACKS - 1u);
            return t;
        }
    }
    return 0;
}

/* Keep the retrigger and step lock paths intact. Only the wire copy
 * receives a scene. Zero RAT is also the default for a fresh Sound. */
static s8 scene[RATTLE_TRACKS][RATTLE_CONTROLS];
static u32 scene_mask;

int rattle_scene_value(u32 t, u32 cell)
{
    if (t >= RATTLE_TRACKS || cell >= RATTLE_CONTROLS || rattle_control(cell)->kind != RATTLE_KNOB)
        return -1;
    u32 sound = rattle_track_sound(t);
    if (!sound)
        return -1;
    RattleSettings value;
    rattle_sound_values(sound, &value);
    if (!(value.flags & RATTLE_ON))
        rattle_defaults(&value, 0);
    int v = rattle_get(&value, cell);
    return cell == RATTLE_CELL_OUT ? ((v + 18) * 127 + 12) / 24 : v;
}

void rattle_scene_apply(u32 t, const s8 *amount)
{
    if (t >= RATTLE_TRACKS)
        return;
    u32 sr = dkrt_irq_mask(), active = 0, changed = 0;
    for (u32 i = 0; i < RATTLE_CONTROLS; i++) {
        s8 v = rattle_control(i)->kind == RATTLE_KNOB ? amount[i] : 0;
        changed |= scene[t][i] != v;
        scene[t][i] = v;
        active |= v != 0;
    }
    scene_mask = (scene_mask & ~(1u << t)) | (active << t);
    if (changed)
        queue(t, 0);
    dkrt_irq_restore(sr);
}

/* core/dsp-link, in the block interrupt before the stock driver sends the frame: one track's update into the pad (frame entry `pad`)
 * and tail word 18 (entries `word`, `word` + 1), the data halves of the driver's queue (4 bytes an entry, the data in the low half). */
void rattle_write_frame(u32 queue_addr, u32 pad, u32 word)
{
    u32 t, step = 0, w, p;
    if (rt_steps) {
        t = pick(rt_steps);
        step = 1;
    } else if (rt_pend) {
        t = pick(rt_pend);
    } else {
        t = rt_rr;
        rt_rr = (rt_rr + 1u) & (RATTLE_TRACKS - 1u);
        ++rattle_stats.refreshes;
    }
    rt_pend &= ~(1u << t);
    rt_steps &= ~(1u << t);
    RattleSettings local;
    const RattleSettings *settings = &rattle_settings[t];
    if (scene_mask & (1u << t)) {
        if (settings->flags & RATTLE_ON)
            copy(&local, settings);
        else
            rattle_defaults(&local, 0);
        for (unsigned i = 0; i < RATTLE_CONTROLS; i++) {
            int delta = scene[t][i];
            if (!delta)
                continue;
            if (i == RATTLE_CELL_OUT)
                delta = (delta * 24 + (delta < 0 ? -63 : 63)) / 127;
            rattle_put(&local, i, rattle_get(&local, i) + delta);
        }
        settings = &local;
    }
    rattle_frame_encode(&w, &p, t, step, settings);
    RT_HALF(queue_addr + 4u * word + 2u) = (u16)w;
    RT_HALF(queue_addr + 4u * (word + 1u) + 2u) = (u16)(w >> 16);
    RT_HALF(queue_addr + 4u * pad + 2u) = (u16)p;
    rattle_frame_last[0] = w;
    rattle_frame_last[1] = p;
    ++rattle_frame_last[2];
    ++rattle_stats.sent;
}
