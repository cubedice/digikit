/* core/rattle, ColdFire: the seven values with every Sound in RAM (docs/plans/rattle-track-fx.md, step 4c).
 *
 * The values belong to a Sound, as the stock Track FX do. The store follows CANOPY's association store (sound-assoc.c of
 * core/instrument-play, finding 351) with an 8-byte payload: DRIVE, TONE, SAG, CAB, OUT, ROUT, RAT and a set flag. A Sound at the
 * initial values has no values (all zero), and the DSP takes it as zero mix. The store is bss:
 * - one fixed slot for each kit-track Sound (129 kits of 16, `cf.project.site.kit_table_lit`) and each pool Sound (128,
 *   `cf.project.site.sound_pool_lit`);
 * - 256 temporaries for Sounds copied elsewhere (clipboards, undo buffers, the reloads' temporary kit). Each is sealed with a hash of
 *   the copied Sound's first 0x140 bytes and is used only while that hash matches. Eviction or a broken seal loses the values but
 *   never changes Sound memory.
 *
 * The values follow the stock operations that replace whole Sounds:
 * - core/copy-watch: a copy of whole Sounds carries them (rattle_copied), a fill clears them (rattle_cleared);
 * - core/sound-watch: the Sound initializer clears them (rattle_sound_init), and a successful Sound load sets them from the record
 *   (rattle_sound_load_*: card.c reads the record's payload, step 4d); the containers' entries set those of CANOPY and RELAY Sounds
 *   after their loads (card.c, rattle_values_replace).
 * A machine-type change keeps them: stock keeps the Track FX of a Sound across a machine change, and RATTLE takes no type write.
 *
 * Long copies and fills that touch neither the slots nor a 64 KiB page holding a temporary return after a few compares. Stock moves
 * large buffers often, and a store without that filter starved CANOPY's boot (finding 351). Every store update runs with interrupts
 * masked; the hooks run in any task and in interrupts.
 *
 * The views (ui.c) edit the live kit's Sound of a track (rattle_track_sound: *0x80004704 + 0x34 + 0x450 t). Until the DSP follows the Sound itself (step 4e), the
 * link tick sends each track the values of that Sound (rattle_follow). card.c carries the values to the card and back (step 4d). */
#if defined(__m68k__) && defined(__GNUC__)
/* No implicit memcpy/memset calls: this object links without libc. */
#pragma GCC optimize("no-tree-loop-distribute-patterns")
#endif
#include <stdint.h>

#include "rattle.h"

enum {
    RT_SOUND = 0x450,
    RT_SEAL_BYTES = 0x140,
    RT_KIT = 0x5574,
    RT_KIT_FIRST = 0x34,
    RT_KITS = 129,
    RT_POOL = 128,
    RT_SLOTS = RT_KITS * RATTLE_TRACKS + RT_POOL,
    RT_TEMPS = 256,
    RT_SET = 7,
    /* temporaries are marked by 64 KiB page within a 128 MiB window around the kit table; one outside it turns the filter off */
    RT_WINDOW = 0x8000000,
    RT_PAGE_SHIFT = 16,
    RT_PAGE_WORDS = (RT_WINDOW >> RT_PAGE_SHIFT) / 32,
};

typedef struct {
    u32 addr; /* 0: dead, removed at the end of the operation */
    u32 seal, stamp;
    u8 v[RATTLE_VALUES];
} RtTemp;

/* The store. The slots come first: the device tests read slot i at rattle_store + 8 * i (kit k track t is i = 16 * k + t, pool
 * Sound p is 16 * 129 + p). */
typedef struct {
    u8 slot[RT_SLOTS][RATTLE_VALUES];
    RtTemp temp[RT_TEMPS];
    u32 kits, pool, window; /* kits is 0 until the literals were read */
    u32 used, holes, far, clock;
    u32 pages[RT_PAGE_WORDS];
} RtStore;

RtStore rattle_store;
RattleStoreInfo rattle_store_info;

/* core/copy-watch: set once the store can follow every long copy and fill */
extern volatile u32 cw_long_watch;

#ifdef RATTLE_HOST
/* tests/cf_harness.c: the native memory, the literals and the interrupt mask of the host */
const u8 *rt_native(u32 address);
extern volatile u32 rt_fw_kit_table_lit, rt_fw_sound_pool_lit;
u32 dkrt_irq_mask(void);
void dkrt_irq_restore(u32 sr);
#else
#define rt_native(address) ((const u8 *)(uintptr_t)(address))
/* literals of stock code (module.toml [object.externs]): the live kit table and the Sound pool */
extern volatile u32 rt_fw_kit_table_lit, rt_fw_sound_pool_lit;
extern u32 dkrt_irq_mask(void);
extern void dkrt_irq_restore(u32 sr);
#endif

static void copy8(u8 *d, const u8 *s)
{
    u32 i;
    for (i = 0; i < RATTLE_VALUES; i++)
        d[i] = s[i];
}

static void zero8(u8 *d)
{
    u32 i;
    for (i = 0; i < RATTLE_VALUES; i++)
        d[i] = 0;
}

static u32 tick(void)
{
    if (!++rattle_store.clock)
        ++rattle_store.clock;
    return rattle_store.clock;
}

static u32 end_of(u32 a, u32 len)
{
    u32 e = a + len;
    return e < a ? 0xffffffffu : e;
}

static int ram(u32 p)
{
    return p >= 0x40000000u && p < 0x48000000u;
}

/* The store's bases, from the literals at the first need (any task: nothing is allocated). */
static int ready(void)
{
    u32 kits, pool;
    if (rattle_store.kits)
        return 1;
    kits = rt_fw_kit_table_lit;
    pool = rt_fw_sound_pool_lit;
    if (!ram(kits) || !ram(pool))
        return 0;
    rattle_store.pool = pool;
    rattle_store.window = kits & ~(u32)(RT_WINDOW - 1);
    rattle_store.kits = kits;
    cw_long_watch = 1;
    return 1;
}

int rattle_sound_slot(u32 sound)
{
    const RtStore *s = &rattle_store;
    if (!s->kits)
        return -1;
    if (sound >= s->kits && sound < s->kits + (u32)RT_KITS * RT_KIT) {
        u32 off = sound - s->kits, k = off / RT_KIT, r = off % RT_KIT, t;
        if (r < RT_KIT_FIRST || (r - RT_KIT_FIRST) % RT_SOUND)
            return -1;
        t = (r - RT_KIT_FIRST) / RT_SOUND;
        return t < RATTLE_TRACKS ? (int)(k * RATTLE_TRACKS + t) : -1;
    }
    if (sound >= s->pool && sound < s->pool + (u32)RT_POOL * RT_SOUND) {
        u32 off = sound - s->pool;
        return off % RT_SOUND ? -1 : (int)(RT_KITS * RATTLE_TRACKS + off / RT_SOUND);
    }
    return -1;
}

/* Calls fn for every fixed slot whose whole Sound lies in [a, a + len). */
typedef void (*RtVisit)(u32 index, u32 start, void *context);
static void each_slot(u32 a, u32 len, RtVisit fn, void *context)
{
    const RtStore *s = &rattle_store;
    u32 e = end_of(a, len), k0 = s->kits, k1 = s->kits + (u32)RT_KITS * RT_KIT;
    u32 p0 = s->pool, p1 = s->pool + (u32)RT_POOL * RT_SOUND;
    if (e > k0 && a < k1) {
        u32 first = a > k0 ? (a - k0) / RT_KIT : 0, last = ((e < k1 ? e : k1) - 1 - k0) / RT_KIT;
        u32 k, t;
        for (k = first; k <= last && k < RT_KITS; ++k)
            for (t = 0; t < RATTLE_TRACKS; ++t) {
                u32 start = k0 + k * RT_KIT + RT_KIT_FIRST + t * RT_SOUND;
                if (start >= a && start + RT_SOUND <= e)
                    fn(k * RATTLE_TRACKS + t, start, context);
            }
    }
    if (e > p0 && a < p1) {
        u32 i = a > p0 ? (a - p0 + RT_SOUND - 1) / RT_SOUND : 0;
        for (; i < RT_POOL; ++i) {
            u32 start = p0 + i * RT_SOUND;
            if (start + RT_SOUND > e)
                break;
            fn(RT_KITS * RATTLE_TRACKS + i, start, context);
        }
    }
}

/* The Sound's header, parameters, machine fields and name, not its slice table (as sa_seal). Sounds are only 2-byte aligned (the
 * pool), so read halfwords. */
u32 rattle_seal(u32 sound)
{
    const volatile u16 *p = (const volatile u16 *)(const void *)rt_native(sound);
    u32 h = 2166136261u, i;
    for (i = 0; i < RT_SEAL_BYTES / 2; ++i)
        h = (h ^ p[i]) * 16777619u;
    return h;
}

/* Temporaries are packed in temp[0, used); a dead one (addr 0) goes at the end of every public operation (compact). pages marks
 * the pages that hold a temporary, so a copy away from every Sound returns at once; compact recomputes the marks after a removal. */
static int in_window(u32 a)
{
    return a >= rattle_store.window && a - rattle_store.window < RT_WINDOW;
}

static void mark(u32 addr)
{
    RtStore *s = &rattle_store;
    u32 p, last;
    if (!in_window(addr) || !in_window(addr + RT_SOUND - 1)) {
        ++s->far;
        return;
    }
    last = (addr + RT_SOUND - 1 - s->window) >> RT_PAGE_SHIFT;
    for (p = (addr - s->window) >> RT_PAGE_SHIFT; p <= last; ++p)
        s->pages[p >> 5] |= 1u << (p & 31);
}

static void compact(void)
{
    RtStore *s = &rattle_store;
    u32 n = 0, i;
    if (!s->holes)
        return;
    for (i = 0; i < s->used; ++i)
        if (s->temp[i].addr) {
            if (n != i) {
                RtTemp *d = &s->temp[n], *t = &s->temp[i];
                d->addr = t->addr;
                d->seal = t->seal;
                d->stamp = t->stamp;
                copy8(d->v, t->v);
            }
            ++n;
        }
    s->used = n;
    s->holes = 0;
    s->far = 0;
    for (i = 0; i < RT_PAGE_WORDS; ++i)
        s->pages[i] = 0;
    for (i = 0; i < n; ++i)
        mark(s->temp[i].addr);
}

static int temps_near(u32 a, u32 len)
{
    const RtStore *s = &rattle_store;
    u32 e, w1, lo, hi, p;
    if (!s->used)
        return 0;
    if (s->far)
        return 1;
    e = end_of(a, len);
    w1 = s->window + RT_WINDOW;
    if (e <= s->window || a >= w1)
        return 0;
    lo = a > s->window ? a - s->window : 0;
    hi = (e < w1 ? e : w1) - 1 - s->window;
    for (p = lo >> RT_PAGE_SHIFT; p <= (hi >> RT_PAGE_SHIFT); ++p)
        if (s->pages[p >> 5] & (1u << (p & 31)))
            return 1;
    return 0;
}

static int canon_near(u32 a, u32 len)
{
    const RtStore *s = &rattle_store;
    u32 e = end_of(a, len);
    return (e > s->kits && a < s->kits + (u32)RT_KITS * RT_KIT) ||
           (e > s->pool && a < s->pool + (u32)RT_POOL * RT_SOUND);
}

static RtTemp *temp_at(u32 addr)
{
    u32 i;
    for (i = 0; i < rattle_store.used; ++i)
        if (rattle_store.temp[i].addr == addr)
            return &rattle_store.temp[i];
    return 0;
}

static void kill(RtTemp *t)
{
    t->addr = 0;
    rattle_store.holes = 1;
}

static void temp_drop(u32 addr)
{
    RtTemp *t = temp_at(addr);
    if (t)
        kill(t);
}

/* A temporary for the Sound at `addr`. When all are taken, the oldest outside [keep, keep_end) (the range copied from) goes. */
static void temp_set(u32 addr, const u8 *v, u32 seal, u32 stamp, u32 keep, u32 keep_end)
{
    RtStore *s = &rattle_store;
    RtTemp *t;
    u8 values[RATTLE_VALUES];
    u32 i;
    if (rattle_sound_slot(addr) >= 0)
        return;
    t = temp_at(addr);
    if (!t && s->used < RT_TEMPS) {
        t = &s->temp[s->used++];
        mark(addr);
    }
    if (!t) {
        for (i = 0; i < s->used; ++i) {
            RtTemp *c = &s->temp[i];
            if (!c->addr || (c->addr >= keep && c->addr < keep_end))
                continue;
            if (!t || c->stamp < t->stamp)
                t = c;
        }
        if (!t)
            return;
        ++rattle_store_info.evictions;
        s->holes = 1; /* recompute the page marks */
        mark(addr);
    }
    copy8(values, v); /* v may be the evicted temporary's own */
    t->addr = addr;
    t->seal = seal;
    t->stamp = stamp;
    copy8(t->v, values);
}

/* A Sound's values: a fixed slot's, or a temporary's while its seal holds. */
static int lookup(u32 sound, u8 *out)
{
    int index = rattle_sound_slot(sound);
    RtTemp *t;
    if (index >= 0) {
        if (!rattle_store.slot[index][RT_SET])
            return 0;
        copy8(out, rattle_store.slot[index]);
        return 1;
    }
    t = temp_at(sound);
    if (!t)
        return 0;
    if (t->seal != rattle_seal(sound)) {
        kill(t);
        ++rattle_store_info.temp_stale;
        return 0;
    }
    copy8(out, t->v);
    ++rattle_store_info.temp_hits;
    return 1;
}

typedef struct {
    u32 dst, src, src_end, stamp;
} RtCopy;

static void copy_into_slot(u32 index, u32 start, void *context)
{
    const RtCopy *c = context;
    u8 v[RATTLE_VALUES];
    if (!lookup(c->src + (start - c->dst), v))
        zero8(v);
    copy8(rattle_store.slot[index], v);
}

static void copy_from_slot(u32 index, u32 start, void *context)
{
    const RtCopy *c = context;
    u32 dst = c->dst + (start - c->src);
    if (rattle_sound_slot(dst) >= 0)
        return;
    if (rattle_store.slot[index][RT_SET])
        temp_set(dst, rattle_store.slot[index], rattle_seal(dst), c->stamp, c->src, c->src_end);
    else
        temp_drop(dst);
}

static void copied(u32 dst, u32 src, u32 len)
{
    RtStore *s = &rattle_store;
    RtCopy c;
    u32 n, i, dst_end;
    if (!canon_near(dst, len) && !canon_near(src, len) && !temps_near(src, len) &&
        !temps_near(dst, len)) {
        ++rattle_store_info.passed;
        return;
    }
    ++rattle_store_info.copies;
    dst_end = end_of(dst, len);
    c.dst = dst;
    c.src = src;
    c.src_end = end_of(src, len);
    c.stamp = tick();
    each_slot(dst, len, copy_into_slot, &c);
    each_slot(src, len, copy_from_slot, &c);
    n = s->used; /* the temporaries added below are destinations, not sources */
    for (i = 0; i < n; ++i) {
        RtTemp *t = &s->temp[i];
        u32 to;
        if (!t->addr || t->stamp == c.stamp || t->addr < src || t->addr + RT_SOUND > c.src_end)
            continue;
        to = dst + (t->addr - src);
        if (rattle_sound_slot(to) >= 0)
            continue;
        if (t->seal == rattle_seal(t->addr)) {
            u8 v[RATTLE_VALUES];
            ++rattle_store_info.temp_hits;
            copy8(v, t->v);
            temp_set(to, v, t->seal, c.stamp, src, c.src_end);
        } else {
            ++rattle_store_info.temp_stale;
            kill(t);
        }
    }
    /* whatever else lay under the destination was overwritten */
    for (i = 0; i < s->used; ++i) {
        RtTemp *t = &s->temp[i];
        if (t->addr && t->stamp != c.stamp && t->addr < dst_end && t->addr + RT_SOUND > dst)
            kill(t);
    }
    compact();
}

/* core/copy-watch, after the stock memcpy of at least one Sound's length. */
void rattle_copied(u32 dst, u32 src, u32 len)
{
    u32 sr;
    if (len < RT_SOUND || dst == src || !ready())
        return;
    sr = dkrt_irq_mask();
    copied(dst, src, len);
    dkrt_irq_restore(sr);
}

static void clear_slot(u32 index, u32 start, void *context)
{
    (void)start;
    (void)context;
    zero8(rattle_store.slot[index]);
}

/* core/copy-watch, after the stock memset or bzero of at least one Sound's length. */
void rattle_cleared(u32 dst, u32 len)
{
    u32 sr, e, i;
    if (len < RT_SOUND || !ready())
        return;
    sr = dkrt_irq_mask();
    if (!canon_near(dst, len) && !temps_near(dst, len)) {
        ++rattle_store_info.passed;
    } else {
        ++rattle_store_info.clears;
        each_slot(dst, len, clear_slot, 0);
        e = end_of(dst, len);
        for (i = 0; i < rattle_store.used; ++i) {
            RtTemp *t = &rattle_store.temp[i];
            if (t->addr && t->addr < e && t->addr + RT_SOUND > dst)
                kill(t);
        }
        compact();
    }
    dkrt_irq_restore(sr);
}

/* The Sound at `sound` was replaced as a whole: values `v`, or none (0). */
static void replaced(u32 sound, const u8 *v)
{
    int index = rattle_sound_slot(sound), present = v && v[RT_SET];
    if (index >= 0) {
        if (present)
            copy8(rattle_store.slot[index], v);
        else
            zero8(rattle_store.slot[index]);
        return;
    }
    if (present)
        temp_set(sound, v, rattle_seal(sound), tick(), 0, 0);
    else
        temp_drop(sound);
    compact();
}

/* core/sound-watch: the Sound initializer. */
void rattle_sound_init(u32 sound)
{
    u32 sr;
    if (!sound || !ready())
        return;
    sr = dkrt_irq_mask();
    ++rattle_store_info.inits;
    replaced(sound, 0);
    dkrt_irq_restore(sr);
}

/* card.c (step 4d): the store's bases are known, and a Sound replaced as a whole by a container's entry gets values `v` (0: none) */
int rattle_store_ready(void)
{
    return ready();
}

u32 rattle_store_kits(void)
{
    return rattle_store.kits;
}

u32 rattle_store_pool(void)
{
    return rattle_store.pool;
}

void rattle_values_replace(u32 sound, const u8 *v)
{
    u32 sr;
    if (!sound || !ready())
        return;
    sr = dkrt_irq_mask();
    replaced(sound, v);
    dkrt_irq_restore(sr);
}

/* core/sound-watch: after a successful stock load the Sound has the record's values (card.c's rattle_sound_load_begin kept them), or
 * none. A failed load changes nothing. */
void rattle_sound_load_end(u32 destination, u32 result, const u8 *keep)
{
    u32 sr;
    if (!(result & 0xffu) || !destination || !ready())
        return;
    sr = dkrt_irq_mask();
    ++rattle_store_info.loads;
    replaced(destination, keep[RT_SET] ? keep : 0);
    dkrt_irq_restore(sr);
}

/* ---- the values of a Sound, for the views and the DSP ---------------------------------------------------------------------- */

/* A Sound's values from settings: the initial values are none (all zero). */
void rattle_pack(u8 *v, const RattleSettings *s)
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
        zero8(v);
}

/* The settings of values `v` (0: none): the initial values and no RATTLE_ON when none; `owner` is the record's owner byte. */
void rattle_unpack(RattleSettings *s, const u8 *v, u32 owner)
{
    rattle_defaults(s, owner);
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

int rattle_sound_get(u32 sound, u8 *v)
{
    u32 sr;
    int present;
    zero8(v);
    if (!sound || !ready())
        return 0;
    sr = dkrt_irq_mask();
    present = lookup(sound, v);
    compact();
    dkrt_irq_restore(sr);
    if (!present)
        zero8(v);
    return present;
}

/* The owner byte of a Sound's record: its kit, 0 for any other Sound. */
static u32 owner(int index)
{
    return index >= 0 && index < RT_KITS * (int)RATTLE_TRACKS ? (u32)index / RATTLE_TRACKS : 0;
}

void rattle_sound_values(u32 sound, RattleSettings *out)
{
    u8 v[RATTLE_VALUES];
    rattle_sound_get(sound, v);
    rattle_unpack(out, v, owner(rattle_sound_slot(sound)));
}

int rattle_sound_put(u32 sound, const RattleSettings *s)
{
    u8 v[RATTLE_VALUES];
    u32 sr, j;
    int index, changed = 0;
    if (!sound || !ready())
        return 0;
    index = rattle_sound_slot(sound);
    if (index < 0)
        return 0;
    rattle_pack(v, s);
    sr = dkrt_irq_mask();
    for (j = 0; j < RATTLE_VALUES; j++)
        if (rattle_store.slot[index][j] != v[j])
            changed = 1;
    copy8(rattle_store.slot[index], v);
    if (changed)
        ++rattle_store_info.puts;
    dkrt_irq_restore(sr);
    if (changed)
        rattle_card_mark(index); /* card.c: the working copy takes it two seconds later */
    return changed;
}

#ifndef RATTLE_HOST
/* ---- the firmware side: the live kit's Sounds, and the DSP following them -------------------------------------------------------- */

/* DTII 1.17: the pointer to the live kit, a kit of the kit table (finding 61; the fx service's `kit_ptr`). The object of
 * cf.project.fn.active_kit is another one: the project's Kit, whose tracks give their Sound through a getter. */
#define RT_LIVE_KIT 0x80004704u

u32 rattle_track_sound(u32 track)
{
    u32 kit;
    if (track >= RATTLE_TRACKS)
        return 0;
    kit = *(const volatile u32 *)(uintptr_t)RT_LIVE_KIT;
    return ram(kit) ? kit + RT_KIT_FIRST + track * RT_SOUND : 0;
}
#endif

/* What the follow sent last for each track: the 8 bytes of its values (zero: none) and the Sound's slot + 1 (0: none). Until a
 * track's values change, the follow leaves rattle_settings as it is (a direct writer, such as a device test, keeps what it set). */
static u8 rt_sent[RATTLE_TRACKS][RATTLE_VALUES];
static u32 rt_sent_slot[RATTLE_TRACKS];

/* Send a track whose Sound's values differ from those it sent last. The owner byte of the record is the Sound's kit. */
static void follow_track(u32 track)
{
    RattleSettings w;
    u8 v[RATTLE_VALUES];
    u32 sound = rattle_track_sound(track), j, slot1;
    int index, same = 1;
    if (!sound)
        return;
    rattle_sound_get(sound, v);
    index = rattle_sound_slot(sound);
    slot1 = index >= 0 ? (u32)index + 1u : 0;
    for (j = 0; j < RATTLE_VALUES; j++)
        if (rt_sent[track][j] != v[j])
            same = 0;
    if (v[RT_SET] && rt_sent_slot[track] != slot1)
        same = 0;
    if (same)
        return;
    copy8(rt_sent[track], v);
    rt_sent_slot[track] = slot1;
    rattle_unpack(&w, v, owner(index));
    rattle_set(track, &w);
    ++rattle_store_info.followed;
}

/* At the start of the link tick (link.c): every track whose Sound's values differ from those sent last is set. */
void rattle_follow(void)
{
    u32 t;
    for (t = 0; t < RATTLE_TRACKS; t++)
        follow_track(t);
}

int rattle_edit(u32 track, const RattleSettings *s)
{
    if (!rattle_sound_put(rattle_track_sound(track), s))
        return 0;
    follow_track(track); /* the DSP at once */
    return 1;
}
