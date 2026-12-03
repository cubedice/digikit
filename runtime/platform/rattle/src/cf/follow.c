/* core/rattle, ColdFire: the DSP follows the Sound (docs/plans/rattle-track-fx.md, step 4e; findings 384, 385 and 388).
 *
 * Each track's DSP takes the RATTLE values of the Sound the stock frame handler copied into the track's parameter mirror, when and
 * where it takes OVER's:
 * - the copy client (rattle_mirror_copy, the hook of follow.s at the stock mirror copy FUN_4002d438): at a trig that copies another
 *   Sound (a queued pattern switch's later trig, a sound lock's pool Sound, a TRIG key while stopped) the track takes that Sound's
 *   values as a step;
 * - the due client (rattle_due, from core/lock-watch): a note trig after an edit's glide steps the track to its values, as a stock
 *   trig steps the parameters an edit marked;
 * - the UI pass (rattle_tick, an image tick) and the views' edits (rattle_edit): a change of the values of the Sound a track follows
 *   (an edit, a load, a paste, a reload) glides, as the stock smoother glides an encoder turn. A view's edit makes the track follow
 *   the live kit's Sound it edits.
 * A track without a trig keeps the values it has: a pattern selection changes nothing until the track's next trig copies.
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

static u32 rt_sound[RATTLE_TRACKS]; /* the Sound each track follows: the trig's copy or the edited one; 0: not yet */
static volatile u32 rt_pend;        /* tracks with an update to send */
static volatile u32 rt_steps;       /* of those, the steps */
static volatile u32 rt_glided;      /* tracks whose last update was a glide: their next note trig steps them */
static u32 rt_next;                 /* where the search for a pending track starts (round robin among them) */
static u32 rt_rr;                   /* the next track of the refresh */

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
    *w = (u32)(s->drive > 127u ? 127u : s->drive) << 25 | (u32)(s->tone > 127u ? 127u : s->tone) << 18 |
         (u32)(s->sag > 127u ? 127u : s->sag) << 11 | (u32)(s->rat > 127u ? 127u : s->rat) << 4 | (track & 15u);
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
static void put(u32 track, const RattleSettings *s)
{
    RattleSettings *d = &rattle_settings[track];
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

/* follow.s, in the frame handler (an interrupt): FUN_4002d438 copies `sound` into the mirror of `track` (after its checks). */
void rattle_mirror_copy(u32 sound, u32 track)
{
    RattleSettings s;
    if (track >= RATTLE_TRACKS || !sound)
        return;
    rattle_sound_values(sound, &s);
    rt_sound[track] = sound;
    put(track, &s);
    queue(track, 1);
    ++rattle_stats.copies;
}

/* core/lock-watch, at a due event (an interrupt): `site` 1 a trigless lock, 2 a note. A note after a glide steps the track. Step 4f
 * adds the locks. */
void rattle_due(u32 track, u32 event, u32 site)
{
    (void)event;
    if (site != 2u || track >= RATTLE_TRACKS || !(rt_glided >> track & 1u))
        return;
    queue(track, 1);
    ++rattle_stats.due_steps;
}

/* The views (ui.c): an edit of the track's Sound in the live kit, which the track follows from now on; it glides at once. */
int rattle_edit(u32 track, const RattleSettings *s)
{
    RattleSettings v;
    u32 sound = rattle_track_sound(track), sr;
    if (!rattle_sound_put(sound, s))
        return 0;
    rattle_sound_values(sound, &v);
    sr = dkrt_irq_mask();
    rt_sound[track] = sound;
    put(track, &v);
    queue(track, 0);
    dkrt_irq_restore(sr);
    ++rattle_stats.edits;
    return 1;
}

/* The image tick, once per UI pass: a track whose Sound's values changed glides to them. A track that has not followed a Sound yet
 * (the boot) takes the live kit's. */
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
            if (!same(&s, &rattle_settings[t])) {
                put(t, &s);
                queue(t, 0);
                ++rattle_store_info.followed;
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
    rattle_frame_encode(&w, &p, t, step, &rattle_settings[t]);
    RT_HALF(queue_addr + 4u * word + 2u) = (u16)w;
    RT_HALF(queue_addr + 4u * (word + 1u) + 2u) = (u16)(w >> 16);
    RT_HALF(queue_addr + 4u * pad + 2u) = (u16)p;
    rattle_frame_last[0] = w;
    rattle_frame_last[1] = p;
    ++rattle_frame_last[2];
    ++rattle_stats.sent;
}
