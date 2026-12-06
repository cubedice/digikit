/* core/rattle, ColdFire: RATTLE's parameter locks (docs/plans/rattle-track-fx.md, step 4f; finding 389).
 *
 * In RAM the locks are stock lock lanes of the track (finding 347): (t, 0) RAT and DRIVE, (t, 69) TONE and SAG, (t, 70) CAB, OUT and
 * ROUT. A lane's value at a step is a 15-bit mixed-radix code of its fields, each "unlocked" or a value, whose low byte is never zero:
 * a stock value is `x << 8`, so a stock lock of index 0 is never taken for RATTLE's. The stock set, clear, copy, paste, undo, trig
 * delete, lock counts and trig LEDs serve them as any lock, and the stock due events carry them to the frame handler, where follow.c's
 * due client applies them (finding 385: the lanes reach the track's mirror but nothing that is heard).
 *
 * On the card they are not lanes: the stock saves a lane's id as the low byte of its save table entry, 0 for index 69 (a second lane
 * of 0 at the load) and 1 for index 70 (LFO1 SPEED). Both stock lane writers, one lane (0x400dc94e, the working copy at every lock
 * change) and all lanes (0x400dc804, the pattern serializer and the working copy's whole updates), write RATTLE's lanes as unused
 * entries (ff ff, which the stock loader skips) and leave their payloads alone: those are part of the track keyboard's record stream
 * (track-record.c). The steps go into a typed entry `RTLK` after the track keyboard's TKPT record, which the freed 256 bytes of each
 * such lane pay for; the pattern loader's hook rebuilds the lanes, the lane map and the counts. A lane of index 0 that holds a value
 * no RATTLE code reads (a stock lock) stays a stock lane, as stock saves it (id 0 loads back as index 0).
 *
 * RTLK (the entry's payload): version 1, the number of lanes, for each lane its position (0..79), track | kind << 4 | dense << 7, and
 * either a count and that many (step, code) triples (sparse) or the 128 codes in 15 bits each, MSB first, 0 for none (dense, 240
 * bytes); then a CRC-16 (init 0xffff, poly 0x1021) of everything before it. A lane's position must be an unused entry of the record
 * it loads from: a stock firmware that saved the pattern over a stale entry put its own lane there, and the lane is dropped. */
#if defined(__m68k__) && defined(__GNUC__)
/* No implicit memcpy/memset calls: this object links without libc. */
#pragma GCC optimize("no-tree-loop-distribute-patterns")
#endif
#include <stdint.h>

#include "rattle.h"

enum {
    RL_LANES = 80,
    RL_LANE = 0x102,    /* index, track, 128 big-endian values */
    RL_MAP = 0x50a0,    /* the lane map: a byte per track * 71 + index, -1 none */
    RL_COUNTS = 0x5510, /* the lock count per track * 128 + step */
    RL_INDICES = 71,
    RL_STEPS = 128,
    RL_PATTERN_LOCKS = 0x17e50, /* a pattern's lock lanes */
    RL_RECORD_LOCKS = 0x10a04,  /* a pattern record's lock entries */
    RL_VERSION = 1,
    RL_DENSE = 240,     /* 128 codes of 15 bits */
    RL_SPARSE_MAX = 79, /* above this many locks a lane is dense */
    RL_ENTRY_HEAD = 6,  /* the track keyboard's typed entry: tag, big-endian length */
    RL_ENTRY_MAX = RL_ENTRY_HEAD + 2 + 48 * (2 + RL_DENSE) + 2,
    RL_SOUND_PARAMS = 0x14, /* a Sound's 71 parameters */
    RL_SOUND = 0x450,
};

/* The firmware's working copy of the project file (finding 374): pattern record k at +0x310 + k * 0x15c00. */
#define RL_WORK_RECORDS 0x4099d898u
#define RL_WORK_RECORD_BYTES 0x15c00u
#define RL_PATTERNS 0x41776cb8u
#define RL_PATTERN_BYTES 0x1db8cu

#ifdef RATTLE_HOST
const u8 *rt_native(u32 address);
extern volatile u32 rt_fw_lane_ids_lit, rt_fw_lane_ids_fx_lit;
u32 dkrt_irq_mask(void);
void dkrt_irq_restore(u32 sr);
#else
#define rt_native(address) ((const u8 *)(uintptr_t)(address))
/* literals of the stock all-lanes writer (module.toml [object.externs]): the save id tables of the tracks and of the FX track */
extern volatile u32 rt_fw_lane_ids_lit, rt_fw_lane_ids_fx_lit;
extern u32 dkrt_irq_mask(void);
extern void dkrt_irq_restore(u32 sr);
#endif
#define RL_AT(a) ((u8 *)(uintptr_t)rt_native(a))

/* core/track-keyboard (track-record.c, track-pattern-fw.c): a typed entry of a record's stream (data 0: its length only), and the
 * pattern's working-copy record rewritten two seconds later */
extern u32 tk_record_entry(const u8 *record, const char *tag, u8 *data, u32 capacity);
extern void tk_pattern_fw_dirty(u32 address);
/* store.c: a Sound replaced as a whole gets values `v` (0: none) */
void rattle_values_replace(u32 sound, const u8 *v);

volatile u32 rattle_lock_info[14];

/* RTLK's buffers. The track keyboard's two writers build their entries with interrupts enabled, each in a buffer of its own (the
 * save hook runs in the firmware's save task, the working-copy writer in the UI task, and the one can preempt the other), and write
 * them with interrupts masked; the loader reads into the third with interrupts masked. A dense pattern's entry takes about a million
 * instructions to build (finding 391), far more than a block. */
enum { RL_WRITERS = 2, RL_LOAD = RL_WRITERS };
static u8 rl_bytes[RL_WRITERS + 1][RL_ENTRY_MAX];

/* ---- the codes ---------------------------------------------------------------------------------------------------------------- */

static const u8 rl_index[RATTLE_LOCK_LANES] = {0, 69, 70};
/* the largest mixed-radix number of a lane: 128 * 129 + 128, and (3 * 26 + 25) * 3 + 2 */
static const u16 rl_max[RATTLE_LOCK_LANES] = {16640, 16640, 311};

u32 rattle_lane_index(u32 lane)
{
    return lane < RATTLE_LOCK_LANES ? rl_index[lane] : RL_INDICES;
}

int rattle_lane_of_index(u32 index)
{
    return index == 0 ? 0 : index == 69 ? 1 : index == 70 ? 2 : -1;
}

u32 rattle_lane_cells(u32 lane)
{
    switch (lane) {
    case 0:
        return 1u << RATTLE_CELL_RAT | 1u << RATTLE_CELL_DRIVE;
    case 1:
        return 1u << RATTLE_CELL_TONE | 1u << RATTLE_CELL_SAG;
    case 2:
        return 1u << RATTLE_CELL_CAB | 1u << RATTLE_CELL_OUT | 1u << RATTLE_CELL_ROUT;
    default:
        return 0;
    }
}

/* A field: 0 unlocked, else the value from the control's low end, plus 1. */
static u32 field(const RattleLocks *l, u32 cell)
{
    const RattleControl *c = rattle_control(cell);
    int v = cell == RATTLE_CELL_OUT ? (s8)l->v[cell] : l->v[cell];
    if (!(l->mask >> cell & 1u) || v < c->low || v > c->high)
        return 0;
    return (u32)(v - c->low) + 1u;
}

static void unfield(RattleLocks *l, u32 cell, u32 f)
{
    if (!f)
        return;
    l->mask |= (u8)(1u << cell);
    l->v[cell] = (u8)(s8)((int)f - 1 + rattle_control(cell)->low);
}

int rattle_lock_code(u32 lane, const RattleLocks *l)
{
    u32 n, m;
    switch (lane) {
    case 0:
        n = field(l, RATTLE_CELL_RAT) * 129u + field(l, RATTLE_CELL_DRIVE);
        break;
    case 1:
        n = field(l, RATTLE_CELL_TONE) * 129u + field(l, RATTLE_CELL_SAG);
        break;
    case 2:
        n = (field(l, RATTLE_CELL_CAB) * 26u + field(l, RATTLE_CELL_OUT)) * 3u +
            field(l, RATTLE_CELL_ROUT);
        break;
    default:
        return -1;
    }
    if (!n)
        return -1;
    m = n - 1u;
    return (int)((m / 255u) << 8 | (m % 255u + 1u));
}

/* Is `code` a valid code of the lane: the test of rattle_lock_decode without the fields (no division), for the scans of whole lanes
 * that the record writers run with interrupts masked. */
static int rl_valid(u32 lane, int code)
{
    return lane < RATTLE_LOCK_LANES && code > 0 && code <= 0x7fff && (code & 0xff) &&
           (u32)(code >> 8) * 255u + (u32)(code & 0xff) <= rl_max[lane];
}

int rattle_lock_decode(u32 lane, int code, RattleLocks *l)
{
    u32 n;
    if (!rl_valid(lane, code))
        return 0;
    n = (u32)(code >> 8) * 255u + (u32)(code & 0xff);
    switch (lane) {
    case 0:
        unfield(l, RATTLE_CELL_RAT, n / 129u);
        unfield(l, RATTLE_CELL_DRIVE, n % 129u);
        break;
    case 1:
        unfield(l, RATTLE_CELL_TONE, n / 129u);
        unfield(l, RATTLE_CELL_SAG, n % 129u);
        break;
    default:
        unfield(l, RATTLE_CELL_ROUT, n % 3u);
        unfield(l, RATTLE_CELL_OUT, n / 3u % 26u);
        unfield(l, RATTLE_CELL_CAB, n / 78u);
        break;
    }
    return 1;
}

void rattle_lock_apply(RattleSettings *s, const RattleLocks *l)
{
    u32 c;
    if (!l->mask)
        return;
    if (!(s->flags & RATTLE_ON)) {
        u32 owner = s->pattern;
        rattle_defaults(s, owner); /* a track without values plays the initial ones */
    }
    for (c = 0; c < RATTLE_CONTROLS; c++)
        if (l->mask >> c & 1u)
            rattle_put(s, c, c == RATTLE_CELL_OUT ? (s8)l->v[c] : l->v[c]);
    s->flags |= RATTLE_ON;
}

/* ---- the lanes in RAM --------------------------------------------------------------------------------------------------------- */

static int rl_rd16s(const u8 *p)
{
    return (int)(int16_t)(u16)((u32)p[0] << 8 | p[1]);
}

static void rl_wr16(u8 *p, u32 v)
{
    p[0] = (u8)(v >> 8);
    p[1] = (u8)v;
}

static int lane_of(u32 lanes, u32 track, u32 index)
{
    return track < RATTLE_TRACKS && index < RL_INDICES
               ? (int)(s8)rt_native(lanes + RL_MAP + track * RL_INDICES + index)[0]
               : -1;
}

static int lock_at(u32 lanes, u32 lane, u32 step)
{
    return rl_rd16s(rt_native(lanes + lane * RL_LANE + 2u + 2u * step));
}

void rattle_step_locks(u32 lanes, u32 track, u32 step, RattleLocks *l)
{
    u32 k;
    l->mask = 0;
    if (!lanes || track >= RATTLE_TRACKS || step >= RL_STEPS)
        return;
    for (k = 0; k < RATTLE_LOCK_LANES; k++) {
        int lane = lane_of(lanes, track, rl_index[k]);
        if (lane >= 0 && lane < RL_LANES)
            (void)rattle_lock_decode(k, lock_at(lanes, (u32)lane, step), l);
    }
}

void rattle_event_locks(u32 event, RattleLocks *l)
{
    u32 list, n, i;
    l->mask = 0;
    if (!event)
        return;
    list = (u32)rt_native(event + 0x54)[0] << 24 | (u32)rt_native(event + 0x55)[0] << 16 |
           (u32)rt_native(event + 0x56)[0] << 8 | rt_native(event + 0x57)[0];
    if (!list)
        return;
    n = (u32)rt_native(list + 10)[0] << 8 | rt_native(list + 11)[0]; /* the count word's low half */
    if (rt_native(list + 8)[0] || rt_native(list + 9)[0] || n > RL_INDICES)
        return;
    for (i = 0; i < n; i++) {
        const u8 *e = rt_native(list + 0x14 + 8u * i);
        int lane = rattle_lane_of_index((u32)e[0] << 8 | e[1]);
        if (lane >= 0)
            (void)rattle_lock_decode((u32)lane, rl_rd16s(e + 2), l);
    }
}

/* Is lane `i` of `lanes` RATTLE's: index 0, 69 or 70 on a track 0..15, and for index 0 every value -1 or a RATTLE code. */
static int ours(u32 lanes, u32 i)
{
    const u8 *h = rt_native(lanes + i * RL_LANE);
    u32 s;
    int lane = h[0] == 0xff ? -1 : rattle_lane_of_index(h[0]);
    if (lane < 0 || h[1] >= RATTLE_TRACKS)
        return 0;
    if (lane)
        return 1;
    for (s = 0; s < RL_STEPS; s++) {
        int v = rl_rd16s(h + 2u + 2u * s);
        if (v >= 0 && !rl_valid(0, v))
            return 0;
    }
    return 1;
}

static int has_ours(u32 lanes)
{
    u32 i;
    for (i = 0; i < RL_LANES; i++)
        if (ours(lanes, i))
            return 1;
    return 0;
}

/* ---- the lane writers --------------------------------------------------------------------------------------------------------- */

/* The working copy's record whose lock entries `dest` is, as a pattern index; -1 for any other record (the serializer's). */
static int work_record(u32 dest)
{
    u32 off = dest - RL_RECORD_LOCKS - RL_WORK_RECORDS;
    if (dest < RL_WORK_RECORDS + RL_RECORD_LOCKS || off % RL_WORK_RECORD_BYTES ||
        off / RL_WORK_RECORD_BYTES >= 128u)
        return -1;
    return (int)(off / RL_WORK_RECORD_BYTES);
}

/* After a lane write into the working copy (a lock change): the track keyboard rewrites the record's stream, the TKPT record and
 * RTLK, two seconds later, when the pattern has RATTLE lanes or the record has an RTLK entry to drop. A lane the stock claims or
 * frees in the working copy also moves the stream, which that rewrite puts back. */
static void work_changed(u32 dest, u32 src, int rattle_index)
{
    u32 pattern = src - RL_PATTERN_LOCKS;
    if (work_record(dest) < 0 || pattern < RL_PATTERNS ||
        pattern - RL_PATTERNS >= 128u * RL_PATTERN_BYTES ||
        (pattern - RL_PATTERNS) % RL_PATTERN_BYTES)
        return;
    if (rattle_index || has_ours(src) ||
        tk_record_entry(RL_AT(dest - RL_RECORD_LOCKS), "RTLK", 0, 0)) {
        tk_pattern_fw_dirty(pattern);
        ++rattle_lock_info[13];
    }
}

u32 rattle_lanes_write_one(u32 dest, u32 src, u32 index, u32 track)
{
    int lane;
    if (!dest || !src || track >= RATTLE_TRACKS || rattle_lane_of_index(index) < 0)
        return 0;
    lane = lane_of(src, track, index);
    work_changed(dest, src, 1);
    if (lane < 0 || lane >= RL_LANES || !ours(src, (u32)lane))
        return 0; /* the stock writer: a freed lane writes the whole area (rattle_lanes_write), a stock lane of 0 its entry */
    {
        u8 *e = RL_AT(dest + (u32)lane * RL_LANE);
        e[0] = 0xff;
        e[1] = 0xff;
    }
    ++rattle_lock_info[10];
    return 1;
}

/* The stock all-lanes writer (0x400dc804), with RATTLE's lanes as unused entries: a lane whose index or track is -1 is an unused
 * entry, its payload left alone; any other takes its id (the low byte of the save table entry of its index, the FX track's table
 * for track 16), its track and its 128 values. */
u32 rattle_lanes_write(u32 dest, u32 src)
{
    u32 i, j;
    if (!src || !dest)
        return 0;
    for (i = 0; i < RL_LANES; i++) {
        const u8 *h = rt_native(src + i * RL_LANE);
        u8 *e = RL_AT(dest + i * RL_LANE);
        s8 index = (s8)h[0], track = (s8)h[1];
        if (track == -1 || index == -1 || ours(src, i)) {
            e[0] = 0xff;
            e[1] = 0xff;
            continue;
        }
        {
            u32 table = track == 16 ? rt_fw_lane_ids_fx_lit : rt_fw_lane_ids_lit;
            e[0] = rt_native(table + 4u * (u32)(int)index + 3u)[0];
        }
        e[1] = (u8)track;
        for (j = 2; j < RL_LANE; j++)
            e[j] = h[j];
    }
    work_changed(dest, src, 0);
    ++rattle_lock_info[11];
    return 1;
}

/* ---- RTLK --------------------------------------------------------------------------------------------------------------------- */

/* CRC-16/CCITT (init 0xffff, no reflection). Fold each input byte into the
 * high CRC byte, then apply the polynomial $x^16 + x^12 + x^5 + 1$. */
static u32 rl_crc16(const u8 *p, u32 n)
{
    u32 crc = 0xffffu;
    for (u32 i = 0; i < n; i++) {
        u32 byte = (crc >> 8) ^ p[i];
        byte ^= byte >> 4;
        crc = ((crc << 8) ^ (byte << 12) ^ (byte << 5) ^ byte) & 0xffffu;
    }
    return crc;
}

u32 rattle_lock_encode(u32 lanes, u8 *out, u32 room)
{
    u32 i, n = 2, count = 0;
    if (room < 4)
        return 0;
    for (i = 0; i < RL_LANES; i++) {
        const u8 *h = rt_native(lanes + i * RL_LANE);
        u32 kind, s, locks = 0, dense;
        int lane;
        if (!ours(lanes, i))
            continue;
        lane = rattle_lane_of_index(h[0]);
        kind = (u32)lane;
        for (s = 0; s < RL_STEPS; s++)
            if (rl_valid(kind, rl_rd16s(h + 2u + 2u * s)))
                ++locks;
        if (!locks)
            continue;
        dense = locks > RL_SPARSE_MAX;
        if (n + 2u + (dense ? RL_DENSE : 1u + 3u * locks) + 2u > room)
            return 0;
        out[n++] = (u8)i;
        out[n++] = (u8)(h[1] | kind << 4 | dense << 7);
        if (dense) {
            u32 bits = 0, acc = 0, used = 0;
            for (s = 0; s < RL_STEPS; s++) {
                int v = rl_rd16s(h + 2u + 2u * s);
                if (!rl_valid(kind, v))
                    v = 0;
                acc = acc << 15 | (u32)v;
                bits += 15;
                while (bits >= 8) {
                    bits -= 8;
                    out[n + used++] = (u8)(acc >> bits);
                }
                acc &= (1u << bits) - 1u;
            }
            n += RL_DENSE;
        } else {
            out[n++] = (u8)locks;
            for (s = 0; s < RL_STEPS; s++) {
                int v = rl_rd16s(h + 2u + 2u * s);
                if (!rl_valid(kind, v))
                    continue;
                out[n++] = (u8)s;
                rl_wr16(out + n, (u32)v);
                n += 2;
            }
        }
        ++count;
    }
    if (!count)
        return 0;
    out[0] = RL_VERSION;
    out[1] = (u8)count;
    rl_wr16(out + n, rl_crc16(out, n));
    return n + 2;
}

u32 rattle_lock_entry(u32 pattern, u32 writer, const u8 **bytes)
{
    u8 *b = rl_bytes[writer < RL_WRITERS ? writer : 0];
    u32 n;
    *bytes = b;
    if (!pattern)
        return 0;
    n = rattle_lock_encode(pattern + RL_PATTERN_LOCKS, b + RL_ENTRY_HEAD,
                           RL_ENTRY_MAX - RL_ENTRY_HEAD);
    if (!n)
        return 0;
    b[0] = 'R';
    b[1] = 'T';
    b[2] = 'L';
    b[3] = 'K';
    rl_wr16(b + 4, n);
    ++rattle_lock_info[0];
    rattle_lock_info[1] += b[RL_ENTRY_HEAD + 1];
    return n + RL_ENTRY_HEAD;
}

/* Sizes include the two-byte lane header. Check the complete entry before
 * any native lane or count is changed. */
static u32 lane_size(const u8 *p, u32 remaining)
{
    u32 size;
    if (p[1] & 0x80u)
        size = 2 + RL_DENSE;
    else if (remaining >= 3)
        size = 3u + 3u * p[2];
    else
        return 0;
    return size <= remaining ? size : 0;
}

static void load_dense(const u8 *p, u32 kind, u8 *values, u8 *counts)
{
    u32 acc = 0, bits = 0;
    for (u32 step = 0; step < RL_STEPS; step++) {
        acc = acc << 8 | *p++;
        bits += 8;
        if (bits < 15) {
            acc = acc << 8 | *p++;
            bits += 8;
        }
        bits -= 15;
        /* Mask only the current code. The consumed high bits can stay in
         * the unsigned accumulator until the next bytes shift them out. */
        u32 value = acc >> bits & 0x7fffu;
        if (rl_valid(kind, (int)value))
            ++counts[step];
        else
            value = 0xffffu;
        rl_wr16(values + 2u * step, value);
    }
}

static void load_sparse(const u8 *p, u32 kind, u8 *values, u8 *counts)
{
    u32 count = *p++;
    for (u32 i = 0; i < 2 * RL_STEPS; i++)
        values[i] = 0xff;
    for (u32 i = 0; i < count; i++, p += 3) {
        u32 step = p[0];
        int value = rl_rd16s(p + 1);
        if (step < RL_STEPS && rl_valid(kind, value)) {
            u8 *at = values + 2u * step;
            /* Duplicate steps keep the last valid code and count once. */
            if (at[0] == 0xff)
                ++counts[step];
            rl_wr16(at, (u32)value);
        }
    }
}

static int free_lane(u32 lanes, u32 i)
{
    return rt_native(lanes + i * RL_LANE)[0] == 0xff;
}

u32 rattle_lock_rebuild(u32 lanes, u32 record, const u8 *payload, u32 n)
{
    const u8 *p, *end;
    u32 count, k, built = 0;
    if (n < 4 || payload[0] != RL_VERSION ||
        rl_crc16(payload, n - 2) != ((u32)payload[n - 2] << 8 | payload[n - 1])) {
        ++rattle_lock_info[12];
        return 0;
    }
    count = payload[1];
    p = payload + 2;
    end = payload + n - 2;
    for (k = 0; k < count && end - p >= 2; k++) {
        const u8 *entry = p;
        u32 pos = entry[0], track = entry[1] & 15u, kind = entry[1] >> 4 & 3u;
        u32 used = lane_size(entry, (u32)(end - p)), lane, index;
        if (!used || kind >= RATTLE_LOCK_LANES)
            break;
        p += used;
        index = rl_index[kind];
        /* the record's entry at the lane's position must be unused (a stock save over a stale entry put a lane there), the track must
         * have no lane of the index yet, and RAM a free lane: its own position when free */
        if (pos >= RL_LANES || rt_native(record + RL_RECORD_LOCKS + pos * RL_LANE)[0] != 0xff ||
            rt_native(record + RL_RECORD_LOCKS + pos * RL_LANE + 1)[0] != 0xff ||
            lane_of(lanes, track, index) >= 0) {
            ++rattle_lock_info[4];
            continue;
        }
        lane = pos;
        if (!free_lane(lanes, lane))
            for (lane = 0; lane < RL_LANES && !free_lane(lanes, lane); lane++)
                ;
        if (lane >= RL_LANES) {
            ++rattle_lock_info[4];
            continue;
        }
        {
            u8 *h = RL_AT(lanes + lane * RL_LANE);
            u8 *counts = RL_AT(lanes + RL_COUNTS + track * RL_STEPS);
            if (entry[1] & 0x80u)
                load_dense(entry + 2, kind, h + 2, counts);
            else
                load_sparse(entry + 2, kind, h + 2, counts);
            h[0] = (u8)index;
            h[1] = (u8)track;
            RL_AT(lanes + RL_MAP + track * RL_INDICES + index)[0] = (u8)lane;
        }
        ++built;
    }
    rattle_lock_info[3] += built;
    return built;
}

/* core/track-keyboard, at the pattern loader's return (0x400dc702, pattern and record): the lanes of the record's RTLK. */
void rattle_lock_load(u32 pattern, u32 record, u32 result)
{
    u32 n, sr;
    if (!(result & 0xffu) || !pattern || !record)
        return;
    sr = dkrt_irq_mask();
    n = tk_record_entry(RL_AT(record), "RTLK", rl_bytes[RL_LOAD], RL_ENTRY_MAX);
    if (n) {
        ++rattle_lock_info[2];
        (void)rattle_lock_rebuild(pattern + RL_PATTERN_LOCKS, record, rl_bytes[RL_LOAD], n);
    }
    dkrt_irq_restore(sr);
}

/* ---- the preset save of a held trig -------------------------------------------------------------------------------------------- */

/* The last copy of one Sound (store.c, from core/copy-watch): the snapshot copies its source Sound into the new one first. */
static volatile u32 rl_copy_to, rl_copy_from;

void rattle_lock_copy_seen(u32 to, u32 from, u32 bytes)
{
    if (bytes == RL_SOUND) {
        rl_copy_to = to;
        rl_copy_from = from;
    }
}

/* The snapshot 0x40047d00 (project, track, step) copied the trig's Sound (the track's, or a sound lock's pool Sound) into a new Sound,
 * then wrote the step's lock of every index 0..70 into it, RATTLE's lanes included. The new Sound gets back the source's 0, 69 and 70
 * and, as its RATTLE values, the source's with the step's RATTLE locks applied (a sealed temporary of store.c, which the Sound writer
 * then saves). */
void rattle_lock_snapshot(u32 result, u32 project, u32 track, u32 step)
{
    u32 sound, source, k;
    RattleLocks l;
    RattleSettings v;
    u8 values[RATTLE_VALUES];
    (void)project;
    (void)step;
    if (!result || track >= RATTLE_TRACKS)
        return;
    sound = (u32)rt_native(result)[0] << 24 | (u32)rt_native(result + 1)[0] << 16 |
            (u32)rt_native(result + 2)[0] << 8 | rt_native(result + 3)[0];
    if (!sound)
        return;
    source = rl_copy_to == sound ? rl_copy_from : rattle_track_sound(track);
    if (!source)
        return;
    l.mask = 0;
    for (k = 0; k < RATTLE_LOCK_LANES; k++) {
        u8 *at = RL_AT(sound + RL_SOUND_PARAMS + 2u * rl_index[k]);
        const u8 *from = rt_native(source + RL_SOUND_PARAMS + 2u * rl_index[k]);
        if (at[0] != from[0] || at[1] != from[1])
            (void)rattle_lock_decode(k, rl_rd16s(at), &l);
        at[0] = from[0];
        at[1] = from[1];
    }
    rattle_sound_values(source, &v);
    rattle_lock_apply(&v, &l);
    rattle_pack(values, &v);
    rattle_values_replace(sound, values[RATTLE_VALUES - 1] ? values : 0);
    ++rattle_lock_info[9];
}

#ifndef RATTLE_HOST
/* ---- the firmware's lock routines (the held trigs and live recording of ui.c) ----------------------------------------------------- */
#include "dk_fw_project.h"

/* module.toml [object.externs]: the current pattern's editors (one a track), a track's editor, and the editor's lock set and clear
 * (0x40054ad4 and 0x40054b1a: the set-lock and clear-lock routines with the editor's lock owner and track, a step below the
 * pattern's length) */
extern u32 rt_fw_pattern_editors(u32 project);
extern u32 rt_fw_track_editor(u32 editors, u32 track);
extern u8 rt_fw_lock_set(u32 editor, u32 step, u32 index, u32 value);
extern u8 rt_fw_lock_clear(u32 editor, u32 step, u32 index);

static u32 editor_of(u32 track)
{
    u32 project = dk_fw_project_singleton();
    return project && track < RATTLE_TRACKS
               ? rt_fw_track_editor(rt_fw_pattern_editors(project), track)
               : 0;
}

/* The lanes of an editor's lock owner (its vfunc 0x28), as the stock routines take them. */
static u32 editor_lanes(u32 editor)
{
    u32 owner, vt;
    u32 (*fn)(u32);
    if (!editor)
        return 0;
    owner = *(const volatile u32 *)(uintptr_t)(editor + 0x2c);
    if (!owner)
        return 0;
    vt = *(const volatile u32 *)(uintptr_t)owner;
    fn = (u32 (*)(u32))(uintptr_t)*(const volatile u32 *)(uintptr_t)(vt + 0x28);
    return fn(owner);
}

u32 rattle_lock_lanes(u32 track)
{
    return editor_lanes(editor_of(track));
}

int rattle_lock_edit(u32 track, const u32 steps[4], u32 cell, int value, int clear)
{
    u32 editor = editor_of(track), lanes = editor_lanes(editor), s, written = 0, i, kind;
    int lane, index, need = 0;
    int16_t before[RL_STEPS];
    u8 done[RL_STEPS];
    if (!lanes || cell >= RATTLE_CONTROLS)
        return 0;
    for (kind = 0; kind < RATTLE_LOCK_LANES && !(rattle_lane_cells(kind) >> cell & 1u); kind++)
        ;
    if (kind >= RATTLE_LOCK_LANES)
        return 0;
    index = rl_index[kind];
    lane = lane_of(lanes, track, (u32)index);
    /* validated first: a step that takes a code needs the track's lane of the index, or a free one of the pattern's 80 */
    for (s = 0; s < RL_STEPS; s++) {
        RattleLocks l;
        done[s] = 0;
        if (!(steps[s >> 5] >> (s & 31u) & 1u))
            continue;
        before[s] = (int16_t)(lane >= 0 ? lock_at(lanes, (u32)lane, s) : -1);
        l.mask = 0;
        (void)rattle_lock_decode(kind, before[s], &l);
        if (clear)
            l.mask &= (u8) ~(1u << cell);
        else {
            l.mask |= (u8)(1u << cell);
            l.v[cell] = (u8)value;
        }
        if (rattle_lock_code(kind, &l) >= 0)
            need = 1;
    }
    if (need && lane < 0) {
        for (i = 0; i < RL_LANES && !free_lane(lanes, i); i++)
            ;
        if (i >= RL_LANES) {
            ++rattle_lock_info[6];
            return RATTLE_LOCKS_FULL;
        }
    }
    for (s = 0; s < RL_STEPS; s++) {
        RattleLocks l;
        int code, ok;
        if (!(steps[s >> 5] >> (s & 31u) & 1u))
            continue;
        l.mask = 0;
        (void)rattle_lock_decode(kind, before[s], &l);
        if (clear)
            l.mask &= (u8) ~(1u << cell);
        else {
            l.mask |= (u8)(1u << cell);
            l.v[cell] = (u8)value;
        }
        code = rattle_lock_code(kind, &l);
        if (code == before[s])
            continue;
        ok = code >= 0 ? rt_fw_lock_set(editor, s, (u32)index, (u32)code)
                       : rt_fw_lock_clear(editor, s, (u32)index);
        if (!ok) {
            /* roll back what this edit wrote */
            for (i = 0; i < RL_STEPS; i++)
                if (done[i])
                    (void)(before[i] >= 0
                               ? rt_fw_lock_set(editor, i, (u32)index, (u32)(int)before[i])
                               : rt_fw_lock_clear(editor, i, (u32)index));
            ++rattle_lock_info[7];
            return RATTLE_LOCKS_FAILED;
        }
        done[s] = 1;
        ++written;
    }
    if (written)
        ++rattle_lock_info[5];
    return written ? 1 : 0;
}
#endif
