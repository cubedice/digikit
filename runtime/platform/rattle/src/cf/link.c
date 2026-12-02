/* core/rattle, ColdFire: the control link (docs/plans/rattle-track-fx.md, step 2; finding 382).
 *
 * A writer (the UI task) changes a track's settings and adds 1 to its change count, rattle_gen[t] (rattle_set). The image tick, once
 * per UI pass, cooks every track whose count moved into its record (cook.c) and sends the records that the DSP has not confirmed into
 * `_rt_stage`, the DSP buffer this module exports, through core/dsp-link's window 5 (dl_send_buf, `link_buffers.rattle_stage.index`).
 * One transfer at a time carries the span from the lowest to the highest dirty track; the DSP publishes a record once a block when its
 * head and tail agree (src/dsp/rattle.s), so a record that arrives twice, or a clean record inside the span, changes nothing.
 *
 * The link sends bytes as the DSP reads them, each word low byte first (dsp-link.c, word_at), so a cooked record is stored that way in
 * rt_wire. The records are sent from rt_wire in place: a track in flight is not cooked again until its transfer ends. A transfer that ends in
 * an error, or whose end this tick did not see (another sender's transfer came after it: dl_poll_tagged answers -1), goes again.
 * The writer only adds to rattle_gen and the tick only reads it, so a change is never lost between the two. */
#include <stdint.h>

#include "rattle.h"

/* core/dsp-link (src/cf/dsp-link.c) */
typedef struct DlStatus {
    u32 state, err, nchunks, acked, sent, resent, nerr;
} DlStatus;
#define DL_DONE 2u
int dl_send_buf(u32 buf, u32 word, const void *src, u32 len, u32 *ticket);
int dl_poll_tagged(u32 ticket, DlStatus *s);

/* The number of this module's buffer in window 5: the extern `link_buffers.rattle_stage.index` (module.toml); its address is the number. */
extern const u8 rt_stage_buf;

RattleSettings rattle_settings[RATTLE_TRACKS];
volatile u32 rattle_gen[RATTLE_TRACKS];
RattleStats rattle_stats;

/* the records as cooked last, in the DSP's byte order: the source of the transfer */
static u8 rt_wire[RATTLE_TRACKS][4u * RATTLE_REC_WORDS];
static u32 rt_seen[RATTLE_TRACKS]; /* rattle_gen as cooked last */
static u32 rt_seq[RATTLE_TRACKS];  /* the record sequence of each track */
static u32 rt_dirty;               /* tracks whose record the DSP has not confirmed */
static u32 rt_flight;              /* tracks of the transfer in flight */
static u32 rt_ticket;              /* that transfer, 0: none */

int rattle_set(u32 track, const RattleSettings *s)
{
    RattleSettings *d;
    if (track >= RATTLE_TRACKS || !s)
        return -2;
    /* field by field: a struct copy is a call of memcpy, which no core object has */
    d = &rattle_settings[track];
    d->drive = s->drive;
    d->tone = s->tone;
    d->sag = s->sag;
    d->cab = s->cab;
    d->out = s->out;
    d->rout = s->rout;
    d->rat = s->rat;
    d->flags = s->flags;
    d->pattern = s->pattern;
    rattle_gen[track] = rattle_gen[track] + 1u;
    return 0;
}

/* store.c: the tracks whose pattern's values differ from the DSP's are set first (not in the host harness) */
extern void rattle_follow(void) __attribute__((weak));

void rattle_tick(void)
{
    u32 t, lo, hi, span;
    int r;
    if (rattle_follow)
        rattle_follow();
    if (rt_ticket) {
        DlStatus st;
        r = dl_poll_tagged(rt_ticket, &st);
        if (r == 0)
            return; /* on the wire */
        if (r == 1 && st.state == DL_DONE) {
            rattle_stats.confirmed++;
        } else {
            rt_dirty |= rt_flight;
            rattle_stats.again++;
        }
        rt_ticket = 0;
        rt_flight = 0;
    }
    for (t = 0; t < RATTLE_TRACKS; t++) {
        u32 g = rattle_gen[t];
        if (g == rt_seen[t])
            continue;
        rt_seen[t] = g;
        rt_seq[t] = rt_seq[t] >= 0xffffffu ? 1u : rt_seq[t] + 1u;
        {
            u32 rec[RATTLE_REC_WORDS], j;
            u8 *w = rt_wire[t];
            rattle_cook(rec, &rattle_settings[t], t, rt_seq[t]);
            for (j = 0; j < RATTLE_REC_WORDS; j++) {
                w[4u * j] = (u8)rec[j];
                w[4u * j + 1u] = (u8)(rec[j] >> 8);
                w[4u * j + 2u] = (u8)(rec[j] >> 16);
                w[4u * j + 3u] = (u8)(rec[j] >> 24);
            }
        }
        rt_dirty |= 1u << t;
        rattle_stats.cooked++;
    }
    if (!rt_dirty)
        return;
    for (lo = 0; !(rt_dirty >> lo & 1u); lo++)
        ;
    for (hi = RATTLE_TRACKS - 1u; !(rt_dirty >> hi & 1u); hi--)
        ;
    span = (hi - lo + 1u) * RATTLE_REC_WORDS;
    r = dl_send_buf((u32)(uintptr_t)&rt_stage_buf, lo * RATTLE_REC_WORDS, rt_wire[lo], 4u * span,
                    &rt_ticket);
    if (r == 0) {
        rt_flight = rt_dirty;
        rt_dirty = 0;
        rattle_stats.sent++;
    } else if (r == -1) {
        rattle_stats.busy++;
    } else {
        rattle_stats.refused++;
    }
}
