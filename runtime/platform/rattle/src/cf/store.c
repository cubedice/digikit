/* core/rattle, ColdFire: each pattern's RATTLE settings, and what makes them follow the patterns (docs/plans/rattle-track-fx.md,
 * step 4; finding 384).
 *
 * The seven values belong to a pattern's track, as a stock parameter of the track does: the store holds them for the 128 patterns of
 * the project (8 bytes a track: DRIVE, TONE, SAG, CAB, OUT, ROUT, RAT and a set flag; a track at the initial values is not set). It is
 * one block of the firmware heap, taken at the first value that is not the initial one. A track the store does not set is the initial
 * values with no record: the DSP takes it as zero mix.
 *
 * The values follow the stock operations on patterns and tracks as the track keyboard's settings do (finding 371), through the same
 * paths:
 * - core/copy-watch: a copy of a whole pattern or track carries its values (to a clipboard or undo buffer, and back), a fill clears;
 * - core/track-keyboard's pattern storage: the native pattern reset and track clear, and the record. The pattern writer puts a typed
 *   entry of these values ("RTTL", rattle_pattern_entry) after the track keyboard's own in the extension of the pattern's record
 *   (finding 371: bytes that the stock loader skips); the loader hands it back (rattle_pattern_load). So the values travel with the
 *   project save and load, the pattern reload and the firmware's working copy, and with no Elektron field: stock firmware drops them.
 * A copy into memory that is not a pattern of the project (a clipboard, an undo buffer) keeps the values in one of 16 temporaries,
 * sealed with a hash of the copied bytes, as the track keyboard does: a later copy from there that still matches the seal takes them.
 *
 * The DSP plays a track's values from the pattern the track plays (rattle_track_pattern): while the sequencer runs, the pattern of the
 * track's current step (the stock tick's playing table); stopped, the scheduled pattern. rattle_follow, at the start of each link tick,
 * sends every track whose pattern's values differ from those it sent last: a pattern change, a queued switch (per track, when the track's first
 * step of the new pattern becomes current), a paste, a clear, an undo or a load. A view edit (rattle_edit) also sends at once.
 *
 * The firmware writes a pattern's record into its working copy only when it sees a change of its own data, and a RATTLE change is
 * none: every change of a pattern's values but a load (an edit, a paste, a clear, an undo) marks the pattern, and two seconds after
 * the last change rattle_follow writes the marked patterns there, one a UI pass (tk_pattern_fw_work_write, as the track keyboard
 * does: finding 374). */
#include <stdbool.h>
#include <stdint.h>

#include "rattle.h"

enum {
    RT_PATTERNS = 128,
    RT_TEMPS = 16,
    RT_VALUES = 8, /* drive tone sag cab out rout rat set */
    RT_SET = 7,
    RT_PATTERN_BYTES = 0x1db8c,
    RT_TRACK_BYTES = 0x6a5,
    /* the working copy: written two seconds after the last change (in DSP blocks, 1500 a second) */
    RT_WORK_QUIET = 3000,
};
/* DTII 1.17: the project's pattern 0 (the 128 follow at RT_PATTERN_BYTES; core/track-keyboard's PROJECT_PATTERNS) */
#define RT_PROJECT_PATTERNS 0x41776cb8u

typedef struct {
    u8 v[RATTLE_TRACKS][RT_VALUES];
} RtPattern;

typedef struct {
    u32 address, seal, bytes, age;
    RtPattern p; /* a track's copy: p.v[0] */
} RtTemp;

typedef struct {
    RtPattern pattern[RT_PATTERNS];
    RtTemp temp[RT_TEMPS];
    u32 age;
} RtStore;

RattleStoreInfo rattle_store_info;

/* the store (the device tests read it: 128 patterns of 16 tracks of 8 bytes first) */
RtStore *rattle_store;

/* The patterns of the project whose values changed since their working copy was written (a bit each), and a count of the changes. */
volatile u32 rattle_unwritten[RT_PATTERNS / 32];
static volatile u32 rt_marks;

static void mark(int pattern)
{
    if (pattern < 0 || pattern >= RT_PATTERNS)
        return;
    rattle_unwritten[pattern >> 5] |= 1u << (pattern & 31);
    rt_marks = rt_marks + 1u;
}

#ifdef RATTLE_HOST
/* tests/cf_harness.c: the native memory, the heap and the interrupt mask of the host */
const u8 *rt_native(u32 address);
void *rt_fw_alloc(u32 size);
u32 dkrt_irq_mask(void);
void dkrt_irq_restore(u32 sr);
#else
#define rt_native(address) ((const u8 *)(uintptr_t)(address))
/* cf.mem.fn.new (module.toml [object.externs]) */
extern void *rt_fw_alloc(u32 size);
extern u32 dkrt_irq_mask(void);
extern void dkrt_irq_restore(u32 sr);
#endif

/* ---- the codec of the entry (no firmware) ------------------------------------------------------------------------------------- */

static u32 crc16(const u8 *p, u32 n)
{
    u32 crc = 0xffffu, i, b;
    for (i = 0; i < n; i++) {
        crc ^= (u32)p[i] << 8;
        for (b = 0; b < 8; b++)
            crc = crc & 0x8000u ? (crc << 1 ^ 0x1021u) & 0xffffu : crc << 1 & 0xffffu;
    }
    return crc;
}

static void zero(void *p, u32 n)
{
    u8 *b = p;
    while (n--)
        *b++ = 0;
}

static void copy(void *to, const void *from, u32 n)
{
    u8 *d = to;
    const u8 *s = from;
    while (n--)
        *d++ = *s++;
}

static int empty(const RtPattern *p)
{
    u32 t;
    for (t = 0; t < RATTLE_TRACKS; t++)
        if (p->v[t][RT_SET])
            return 0;
    return 1;
}

/* A track's values from settings: the initial values are no entry (all zero). */
static void pack(u8 *v, const RattleSettings *s)
{
    RattleSettings d;
    u32 c;
    rattle_defaults(&d, 0);
    v[0] = (u8)rattle_get(s, RATTLE_CELL_DRIVE);
    v[1] = (u8)rattle_get(s, RATTLE_CELL_TONE);
    v[2] = (u8)rattle_get(s, RATTLE_CELL_SAG);
    v[3] = (u8)rattle_get(s, RATTLE_CELL_CAB);
    v[4] = (u8)(s8)rattle_get(s, RATTLE_CELL_OUT);
    v[5] = (u8)rattle_get(s, RATTLE_CELL_ROUT);
    v[6] = (u8)rattle_get(s, RATTLE_CELL_RAT);
    v[RT_SET] = 0;
    for (c = 0; c < RATTLE_CONTROLS; c++)
        if (c != RATTLE_CELL_NONE && rattle_get(s, c) != rattle_get(&d, c))
            v[RT_SET] = 1;
    if (!v[RT_SET])
        zero(v, RT_VALUES);
}

/* The settings of a track's values: the initial values when not set, RATTLE_ON when set, and the owner pattern. */
static void unpack(RattleSettings *s, const u8 *v, u32 pattern)
{
    rattle_defaults(s, pattern);
    s->flags = 0;
    if (!v || !v[RT_SET])
        return;
    rattle_put(s, RATTLE_CELL_DRIVE, v[0]);
    rattle_put(s, RATTLE_CELL_TONE, v[1]);
    rattle_put(s, RATTLE_CELL_SAG, v[2]);
    rattle_put(s, RATTLE_CELL_CAB, v[3]);
    rattle_put(s, RATTLE_CELL_OUT, (s8)v[4]);
    rattle_put(s, RATTLE_CELL_ROUT, v[5]);
    rattle_put(s, RATTLE_CELL_RAT, v[6]);
    s->flags = RATTLE_ON;
}

u32 rattle_entry_encode(const void *pattern, u8 *out, u32 capacity)
{
    const RtPattern *p = pattern;
    u32 t, mask = 0, n = 3, crc, j;
    for (t = 0; t < RATTLE_TRACKS; t++)
        if (p->v[t][RT_SET])
            mask |= 1u << t;
    if (!mask)
        return 0;
    for (t = 0; t < RATTLE_TRACKS; t++)
        if (mask >> t & 1u)
            n += 7;
    if (n + 2 > capacity)
        return 0;
    out[0] = RATTLE_ENTRY_VERSION;
    out[1] = (u8)(mask >> 8);
    out[2] = (u8)mask;
    n = 3;
    for (t = 0; t < RATTLE_TRACKS; t++)
        if (mask >> t & 1u)
            for (j = 0; j < 7; j++)
                out[n++] = p->v[t][j];
    crc = crc16(out, n);
    out[n++] = (u8)(crc >> 8);
    out[n++] = (u8)crc;
    return n;
}

int rattle_entry_decode(void *pattern, const u8 *in, u32 n)
{
    RtPattern *p = pattern;
    u32 t, mask, at = 3, count = 0;
    zero(p, sizeof *p);
    if (!in || n < 5 || in[0] != RATTLE_ENTRY_VERSION)
        return 0;
    mask = (u32)in[1] << 8 | in[2];
    for (t = 0; t < RATTLE_TRACKS; t++)
        count += mask >> t & 1u;
    if (!mask || n != 3 + 7 * count + 2 || crc16(in, n - 2) != ((u32)in[n - 2] << 8 | in[n - 1]))
        return 0;
    for (t = 0; t < RATTLE_TRACKS; t++) {
        RattleSettings s;
        u8 raw[RT_VALUES];
        if (!(mask >> t & 1u))
            continue;
        copy(raw, in + at, 7);
        raw[RT_SET] = 1;
        at += 7;
        /* through the controls' ranges: a value past its range is stored as its limit */
        unpack(&s, raw, 0);
        pack(p->v[t], &s);
    }
    return 1;
}

/* ---- where a copy lands: a pattern of the project, a track of one, or a temporary -------------------------------------------------- */

static int slot(u32 address)
{
    u32 offset = address - RT_PROJECT_PATTERNS;
    if (offset >= RT_PATTERNS * RT_PATTERN_BYTES || offset % RT_PATTERN_BYTES)
        return -1;
    return (int)(offset / RT_PATTERN_BYTES);
}

/* The pattern and track of a track's native data in a pattern of the project, or -1. */
static int track_slot(u32 address, u32 *track)
{
    u32 offset = address - RT_PROJECT_PATTERNS, position;
    if (offset >= RT_PATTERNS * RT_PATTERN_BYTES)
        return -1;
    position = offset % RT_PATTERN_BYTES;
    if (position >= RATTLE_TRACKS * RT_TRACK_BYTES || position % RT_TRACK_BYTES)
        return -1;
    *track = position / RT_TRACK_BYTES;
    return (int)(offset / RT_PATTERN_BYTES);
}

static u32 seal(u32 address, u32 bytes)
{
    const u8 *native = rt_native(address);
    u32 h = 2166136261u, i;
    for (i = 0; i < 64; ++i)
        h = (h ^ native[i]) * 16777619u;
    for (i = bytes - 44; i < bytes - 4; ++i)
        h = (h ^ native[i]) * 16777619u;
    return h;
}

static int temporary_address(u32 address, u32 bytes)
{
    return address >= 0x40000000u && address <= 0x48000000u - bytes &&
           (bytes == RT_TRACK_BYTES || !(address & 1u));
}

static RtTemp *find_temp(u32 address)
{
    u32 i;
    if (!rattle_store)
        return 0;
    for (i = 0; i < RT_TEMPS; i++)
        if (rattle_store->temp[i].address == address)
            return &rattle_store->temp[i];
    return 0;
}

static RtTemp *sealed_temp(u32 address, u32 bytes)
{
    RtTemp *t = find_temp(address);
    return t && t->bytes == bytes && t->seal == seal(address, bytes) ? t : 0;
}

static void drop_temp(u32 address)
{
    RtTemp *t = find_temp(address);
    if (t)
        t->address = 0;
}

/* The store, taken from the heap at the first need; never with interrupts masked (the heap takes a lock). */
static RtStore *store(void)
{
    u32 sr;
    RtStore *s;
    if (rattle_store)
        return rattle_store;
    sr = dkrt_irq_mask();
    dkrt_irq_restore(sr);
    if (sr & 0x0700u) {
        rattle_store_info.no_store++;
        return 0;
    }
    s = rt_fw_alloc(sizeof *s);
    if (!s) {
        rattle_store_info.no_store++;
        return 0;
    }
    zero(s, sizeof *s);
    sr = dkrt_irq_mask();
    if (!rattle_store) {
        rattle_store = s;
        s = 0;
    }
    dkrt_irq_restore(sr);
    /* a second taker lost the race: its block stays unused (the firmware's free is not imported for this one case) */
    (void)s;
    return rattle_store;
}

/* A temporary for a copy to `address` (the oldest, or the one there already); the store exists. */
static RtTemp *new_temp(u32 address, u32 bytes)
{
    RtTemp *t = find_temp(address);
    u32 i;
    if (!t) {
        t = &rattle_store->temp[0];
        for (i = 1; i < RT_TEMPS; i++)
            if (!rattle_store->temp[i].address ||
                rattle_store->age - rattle_store->temp[i].age >= rattle_store->age - t->age)
                t = &rattle_store->temp[i];
    }
    t->address = address;
    t->bytes = bytes;
    t->age = ++rattle_store->age;
    t->seal = seal(address, bytes);
    return t;
}

static const RtPattern *source_pattern(u32 from)
{
    int i = slot(from);
    RtTemp *t;
    if (!rattle_store)
        return 0;
    if (i >= 0)
        return &rattle_store->pattern[i];
    t = sealed_temp(from, RT_PATTERN_BYTES);
    return t ? &t->p : 0;
}

/* A pattern whose values went back to none: a pattern of the project is cleared (and marked when it had values and `marks`), a
 * temporary dropped. */
static void reset(u32 address, int marks)
{
    int i = slot(address);
    u32 sr = dkrt_irq_mask();
    if (i >= 0) {
        if (rattle_store && !empty(&rattle_store->pattern[i])) {
            zero(&rattle_store->pattern[i], sizeof(RtPattern));
            if (marks)
                mark(i);
        }
    } else {
        drop_temp(address);
    }
    dkrt_irq_restore(sr);
}

static int differ(const void *a, const void *b, u32 n)
{
    const u8 *x = a, *y = b;
    while (n--)
        if (*x++ != *y++)
            return 1;
    return 0;
}

static void track_copied(u32 to, u32 from)
{
    u32 st = 0, dt = 0, sr;
    int si = track_slot(from, &st), di = track_slot(to, &dt);
    const u8 *v = 0;
    if (si < 0 && di < 0 && !find_temp(from))
        return;
    if (rattle_store) {
        if (si >= 0) {
            v = rattle_store->pattern[si].v[st];
        } else {
            RtTemp *t = sealed_temp(from, RT_TRACK_BYTES);
            v = t ? t->p.v[0] : 0;
        }
    }
    if (!v || !v[RT_SET]) {
        sr = dkrt_irq_mask();
        if (di >= 0 && rattle_store && rattle_store->pattern[di].v[dt][RT_SET]) {
            zero(rattle_store->pattern[di].v[dt], RT_VALUES);
            mark(di);
        } else if (di < 0) {
            drop_temp(to);
        }
        dkrt_irq_restore(sr);
        return;
    }
    sr = dkrt_irq_mask();
    if (di >= 0) {
        if (differ(rattle_store->pattern[di].v[dt], v, RT_VALUES)) {
            copy(rattle_store->pattern[di].v[dt], v, RT_VALUES);
            mark(di);
        }
    } else if (temporary_address(to, RT_TRACK_BYTES)) {
        u8 keep[RT_VALUES];
        copy(keep, v, RT_VALUES); /* the source may be the temporary taken next */
        copy(new_temp(to, RT_TRACK_BYTES)->p.v[0], keep, RT_VALUES);
    }
    rattle_store_info.copies++;
    dkrt_irq_restore(sr);
}

void rattle_pattern_copied(u32 to, u32 from, u32 bytes)
{
    const RtPattern *src;
    u32 sr;
    int di;
    if (from == to)
        return;
    if (bytes == RT_TRACK_BYTES) {
        track_copied(to, from);
        return;
    }
    if (bytes != RT_PATTERN_BYTES)
        return;
    src = source_pattern(from);
    if (!src || empty(src)) {
        reset(to, 1);
        return;
    }
    di = slot(to);
    sr = dkrt_irq_mask();
    if (di >= 0) {
        if (differ(&rattle_store->pattern[di], src, sizeof(RtPattern))) {
            copy(&rattle_store->pattern[di], src, sizeof(RtPattern));
            mark(di);
        }
    } else if (temporary_address(to, RT_PATTERN_BYTES)) {
        RtPattern keep;
        copy(&keep, src, sizeof keep);
        copy(&new_temp(to, RT_PATTERN_BYTES)->p, &keep, sizeof keep);
    }
    rattle_store_info.copies++;
    dkrt_irq_restore(sr);
}

void rattle_pattern_cleared(u32 address, u32 bytes)
{
    u32 track = 0, sr;
    int i;
    if (bytes == RT_PATTERN_BYTES) {
        reset(address, 1);
        return;
    }
    if (bytes != RT_TRACK_BYTES)
        return;
    i = track_slot(address, &track);
    sr = dkrt_irq_mask();
    if (i >= 0 && rattle_store && rattle_store->pattern[i].v[track][RT_SET]) {
        zero(rattle_store->pattern[i].v[track], RT_VALUES);
        mark(i);
    } else if (i < 0) {
        drop_temp(address);
    }
    dkrt_irq_restore(sr);
}

void rattle_pattern_reset(u32 address)
{
    reset(address, 1);
}

void rattle_track_clear(u32 track, u32 address)
{
    u32 known = 0, sr;
    int i = track_slot(address, &known);
    if (i < 0 || known != track || !rattle_store)
        return;
    sr = dkrt_irq_mask();
    if (rattle_store->pattern[i].v[known][RT_SET]) {
        zero(rattle_store->pattern[i].v[known], RT_VALUES);
        mark(i);
    }
    rattle_store_info.clears++;
    dkrt_irq_restore(sr);
}

u32 rattle_pattern_entry(u32 address, u8 *out, u32 capacity)
{
    const RtPattern *p = source_pattern(address);
    RtPattern copy_of;
    u32 sr, n;
    if (!p || empty(p))
        return 0;
    sr = dkrt_irq_mask();
    copy(&copy_of, p, sizeof copy_of);
    dkrt_irq_restore(sr);
    n = rattle_entry_encode(&copy_of, out, capacity);
    if (n)
        rattle_store_info.saved++;
    else
        rattle_store_info.full++;
    return n;
}

void rattle_pattern_load(u32 address, const u8 *entry, u32 bytes)
{
    RtPattern p;
    u32 sr;
    int i;
    int ok = rattle_entry_decode(&p, entry, bytes);
    if (entry && bytes && !ok)
        rattle_store_info.invalid++;
    if (!ok || empty(&p)) {
        reset(address, 0);
        return;
    }
    if (!store())
        return;
    i = slot(address);
    sr = dkrt_irq_mask();
    if (i >= 0)
        copy(&rattle_store->pattern[i], &p, sizeof p);
    else if (temporary_address(address, RT_PATTERN_BYTES))
        copy(&new_temp(address, RT_PATTERN_BYTES)->p, &p, sizeof p);
    rattle_store_info.loaded++;
    dkrt_irq_restore(sr);
}

/* ---- the values of a pattern's track, for the views and the DSP ---------------------------------------------------------------- */

void rattle_values(u32 pattern, u32 track, RattleSettings *out)
{
    u8 v[RT_VALUES];
    u32 sr;
    zero(v, sizeof v);
    if (rattle_store && pattern < RT_PATTERNS && track < RATTLE_TRACKS) {
        sr = dkrt_irq_mask();
        copy(v, rattle_store->pattern[pattern].v[track], RT_VALUES);
        dkrt_irq_restore(sr);
    }
    unpack(out, v, pattern < RT_PATTERNS ? pattern : 0);
}

int rattle_store_put(u32 pattern, u32 track, const RattleSettings *s)
{
    u8 v[RT_VALUES], *d;
    u32 sr, j;
    int changed = 0;
    if (pattern >= RT_PATTERNS || track >= RATTLE_TRACKS)
        return 0;
    pack(v, s);
    if (!rattle_store && !v[RT_SET])
        return 0;
    if (!store())
        return 0;
    sr = dkrt_irq_mask();
    d = rattle_store->pattern[pattern].v[track];
    for (j = 0; j < RT_VALUES; j++)
        if (d[j] != v[j])
            changed = 1;
    copy(d, v, RT_VALUES);
    if (changed)
        mark((int)pattern);
    dkrt_irq_restore(sr);
    return changed;
}

#ifndef RATTLE_HOST
/* ---- the firmware side: which pattern a track plays, the DSP following it, the working copy -------------------------------------- */

#include "dk_fw_project.h"

/* the stock tick's playing table (core/pattern-position's anchor cf.pattern.site.playing_lit): the literal holds its address, 16
 * words, the pattern each track's current step belongs to */
extern volatile u32 rt_fw_playing_lit;
/* core/pattern-position: the scheduled pattern (the pattern a stopped sequencer starts) */
extern u32 pp_current_pattern(void) __attribute__((weak));
/* core/track-keyboard: write a pattern's settings into the firmware's working copy (finding 374) */
extern bool tk_pattern_fw_work_write(u32 address) __attribute__((weak));
/* core/health's DSP block clock (0 without it) */
extern u32 dkrt_blocks(void);

enum { RT_PROJECT_SELECTED = 0x138 };

u32 rattle_track_pattern(u32 track)
{
    u32 project, index;
    int i;
    if (track >= RATTLE_TRACKS)
        return RATTLE_NO_PATTERN;
    if (dk_fw_project_transport_state() & 1u) {
        u32 table = rt_fw_playing_lit;
        if (table) {
            i = slot(*(const volatile u32 *)(uintptr_t)(table + 4u * track));
            if (i >= 0)
                return (u32)i;
        }
    }
    if (pp_current_pattern) {
        i = slot(pp_current_pattern());
        if (i >= 0)
            return (u32)i;
    }
    project = dk_fw_project_singleton();
    index =
        project ? *(const volatile u32 *)(uintptr_t)(project + RT_PROJECT_SELECTED) : RT_PATTERNS;
    return index < RT_PATTERNS ? index : RATTLE_NO_PATTERN;
}

static u32 rt_passes, rt_marks_seen, rt_marked_at;

static u32 now(void)
{
    u32 b = dkrt_blocks();
    /* without core/health: about 8 blocks a UI pass */
    return b ? b : ++rt_passes * 8u;
}

static void work_write(u32 pattern)
{
    if (pattern < RT_PATTERNS && tk_pattern_fw_work_write &&
        tk_pattern_fw_work_write(RT_PROJECT_PATTERNS + pattern * RT_PATTERN_BYTES))
        rattle_store_info.work++;
}

/* What the follow sent last for each track: the 8 bytes of its values (zero: none) and their pattern. Until a track's values change,
 * the follow leaves rattle_settings as it is (a direct writer, such as a device test, keeps what it set). */
static u8 rt_sent[RATTLE_TRACKS][RT_VALUES + 1];

/* Send a track whose pattern's values differ from those it sent last. The pattern counts only for a track with values: it is the
 * owner word of the record. */
static void follow_track(u32 track)
{
    RattleSettings w;
    u8 v[RT_VALUES], *sent = rt_sent[track];
    u32 pattern = rattle_track_pattern(track), sr, j;
    int same = 1;
    if (pattern == RATTLE_NO_PATTERN)
        return;
    zero(v, sizeof v);
    if (rattle_store) {
        sr = dkrt_irq_mask();
        copy(v, rattle_store->pattern[pattern].v[track], RT_VALUES);
        dkrt_irq_restore(sr);
    }
    for (j = 0; j < RT_VALUES; j++)
        if (sent[j] != v[j])
            same = 0;
    if (v[RT_SET] && sent[RT_VALUES] != pattern)
        same = 0;
    if (same)
        return;
    copy(sent, v, RT_VALUES);
    sent[RT_VALUES] = (u8)pattern;
    unpack(&w, v, pattern);
    rattle_set(track, &w);
    rattle_store_info.followed++;
}

void rattle_follow(void)
{
    u32 t, i, sr, marks = rt_marks, at = now();
    for (t = 0; t < RATTLE_TRACKS; t++)
        follow_track(t);
    /* the working copy of one marked pattern a pass, two seconds after the last change */
    if (marks != rt_marks_seen) {
        rt_marks_seen = marks;
        rt_marked_at = at;
        return;
    }
    if (at - rt_marked_at < RT_WORK_QUIET)
        return;
    for (i = 0; i < RT_PATTERNS; i++) {
        if (!(rattle_unwritten[i >> 5] >> (i & 31) & 1u))
            continue;
        /* cleared first: a change during the write marks the pattern again */
        sr = dkrt_irq_mask();
        rattle_unwritten[i >> 5] &= ~(1u << (i & 31));
        dkrt_irq_restore(sr);
        work_write(i);
        return;
    }
}

int rattle_edit(u32 pattern, u32 track, const RattleSettings *s)
{
    if (!rattle_store_put(pattern, track, s))
        return 0;
    /* the DSP at once, when the track plays that pattern */
    if (rattle_track_pattern(track) == pattern)
        follow_track(track);
    return 1;
}
#endif
