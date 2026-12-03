/* core/rattle, ColdFire: the values with the Sound on the card (docs/plans/rattle-track-fx.md, step 4d; finding 387).
 *
 * No byte goes into a field of Elektron's formats that stock firmware reads or defines:
 * - A Sound record whose positions 4..28 step 4 CANOPY and RELAY left zero takes a 14-byte payload there (stock never writes them and
 *   loads them only into the dummy parameter 0, finding 385): 0xd2 'R' 'T' 'L', version, DRIVE TONE SAG CAB OUT ROUT RAT, CRC-16. Every
 *   container of Sound records carries it: kits, the pool, presets, the working copy.
 * - A Sound whose positions are taken (a CANOPY or RELAY Sound) has its values in an entry of the container:
 *   - RTKT in the kit record's tail (+0x573e..+0x5800): version, a track mask, for each track the values and a seal of its record;
 *   - RTPL in the gap after the pool's records (block + 0x22a84..+0x22c00): version, a count, for each of at most 37 Sounds its index,
 *     the values and a seal;
 *   - RTPR after the 0x45a bytes of a +Drive preset slot, in the slot's third sector: version, the values, a seal.
 *   An entry is a tag, a big-endian length of what follows it, the body and a CRC-16 of all before the CRC. A seal is a 16-bit hash of
 *   the Sound record as written: a Sound that a stock firmware saved over a stale entry no longer matches it.
 *
 * The hooks (card.s): the Sound writer and loader (core/sound-watch's clients rattle_sound_saved and rattle_sound_load_begin), the kit
 * serializer before its tail magic, the kit loader, the pool serializer and the project loader around their bodies, and the preset
 * slot's writer and reader at their sector write and read. A view's edit of a Sound changes no stock byte, so the firmware never
 * serializes it into its working copy; the image tick writes the values of the edited kits and the pool there two seconds after the
 * last edit (as core/track-keyboard's tk_pattern_fw_work_write does for a pattern, finding 374). */
#if defined(__m68k__) && defined(__GNUC__)
/* No implicit memcpy/memset calls: this object links without libc. */
#pragma GCC optimize("no-tree-loop-distribute-patterns")
#endif
#include <stdint.h>

#include "rattle.h"

enum {
    RC_SOUND = 0x450, /* a Sound in RAM */
    RC_REC = 0x455,   /* a Sound record */
    RC_PAYLOAD = 14,  /* positions 4..28 step 4: seven halfwords */
    RC_VERSION = 1,
    RC_KIT = 0x5574,
    RC_KIT_FIRST = 0x34,  /* the kit's first Sound */
    RC_KIT_SOUNDS = 0x3c, /* the kit record's first Sound record */
    RC_KIT_TAIL = 0x573e, /* after the tail magic */
    RC_KIT_RECORD = 0x5800,
    RC_KIT_ROOM = RC_KIT_RECORD - RC_KIT_TAIL, /* 194 */
    RC_KITS = 129,
    RC_POOL = 128,
    RC_POOL_GAP =
        4 + RC_POOL * RC_REC, /* 0x22a84: after the pool block's version word and records */
    RC_POOL_ROOM = 0x22c00 - RC_POOL_GAP, /* 380: up to the next block */
    RC_POOL_ENTRIES = 37,
    RC_PRESET = 0x45a, /* a +Drive preset: a header word and byte, then the Sound record at +5 */
    RC_TRAILER = 18,   /* tag, length, version, values, seal, CRC */
    RC_IMAGE_KITS = 0xae0200,    /* the project file: kit k at 0xae0200 + k * 0x5800 */
    RC_IMAGE_POOL = 0xda5a00,    /* the pool block */
    RC_PROJECT_POOL = 0x119cade, /* the project's pool Sounds */
    RC_QUIET = 3000,             /* blocks (1500 a second): two seconds after the last edit */
};

/* The firmware's working copy of the project file (finding 374): the arena's file starts at +0x110 (pattern k's record at
 * +0x110 + 0x200 + k * 0x15c00, tk_pattern_fw_work_write). */
#define RC_WORK_FILE 0x4099d698u
#define RC_WORK_END (0x4099d588u + 0xdd9714u)

#ifndef RATTLE_HOST
#define rt_native(address) ((const u8 *)(uintptr_t)(address))
#endif
/* tests/cf_harness.c maps native memory on the host (store.c's rt_native) */
#define RC_AT(a) ((u8 *)(uintptr_t)rt_native(a))
extern u32 dkrt_blocks(void);

/* store.c */
int rattle_store_ready(void);
void rattle_values_replace(u32 sound, const u8 *v);
u32 rattle_store_kits(void);
u32 rattle_store_pool(void);
extern u32 dkrt_irq_mask(void);
extern void dkrt_irq_restore(u32 sr);

/* For tests: [0] payloads written, [1] payloads loaded, [2] kit entry tracks written, [3] kit entry tracks applied, [4] pool entry Sounds
 * written, [5] pool entry Sounds applied, [6] pool Sounds left out (more than 37), [7] trailers written, [8] trailers read, [9] trailers
 * applied, [10] working-copy writes, [11] working-copy refusals (no kit or pool block there). */
volatile u32 rattle_card_info[12];

static const u8 rc_defaults[7] = {40, 64, 20, 1, 0, 0, 0};

static u32 crc16(const u8 *p, u32 n)
{
    u32 crc = 0xffffu, i, j;
    for (i = 0; i < n; i++) {
        crc ^= (u32)p[i] << 8;
        for (j = 0; j < 8; j++)
            crc = ((crc << 1) ^ ((crc & 0x8000u) ? 0x1021u : 0u)) & 0xffffu;
    }
    return crc;
}

static u32 rd16(const u8 *p)
{
    return (u32)p[0] << 8 | p[1];
}

static void wr16(u8 *p, u32 v)
{
    p[0] = (u8)(v >> 8);
    p[1] = (u8)v;
}

static u32 rd32(u32 a)
{
    const u8 *p = rt_native(a);
    return rd16(p) << 16 | rd16(p + 2);
}

/* The seal of a Sound record: FNV-1a of its 0x455 bytes, folded to 16 bits. Records lie at any byte address. */
static u32 seal16(u32 record)
{
    const u8 *p = rt_native(record);
    u32 h = 2166136261u, i;
    for (i = 0; i < RC_REC; i++)
        h = (h ^ p[i]) * 16777619u;
    return (h ^ (h >> 16)) & 0xffffu;
}

/* The seven values of an entry or payload into `v` (8 bytes with the set flag): 1 when they are in range and not the initial values. */
static int values_in(u8 *v, const u8 *in)
{
    u32 j, initial = 1;
    s8 out = (s8)in[4];
    if (in[0] > 127 || in[1] > 127 || in[2] > 127 || in[3] > 2 || out < -18 || out > 6 ||
        in[5] > 1 || in[6] > 127)
        return 0;
    for (j = 0; j < 7; j++) {
        v[j] = in[j];
        if (in[j] != rc_defaults[j])
            initial = 0;
    }
    v[7] = 1;
    return !initial;
}

/* ---- the payload in the Sound record ------------------------------------------------------------------------------------------- */

enum { RC_FREE, RC_OURS, RC_TAKEN };

static void gather(u32 record, u8 *p)
{
    const u8 *r = rt_native(record);
    u32 i;
    for (i = 0; i < 7; i++) {
        p[2 * i] = r[0x24 + 8 * i];
        p[2 * i + 1] = r[0x25 + 8 * i];
    }
}

static void scatter(u32 record, const u8 *p)
{
    u8 *r = RC_AT(record);
    u32 i;
    for (i = 0; i < 7; i++) {
        r[0x24 + 8 * i] = p[2 * i];
        r[0x25 + 8 * i] = p[2 * i + 1];
    }
}

static int kind_of(const u8 *p)
{
    u32 i;
    if (p[0] == 0xd2 && p[1] == 'R' && p[2] == 'T' && p[3] == 'L')
        return RC_OURS;
    for (i = 0; i < RC_PAYLOAD; i++)
        if (p[i])
            return RC_TAKEN;
    return RC_FREE;
}

void rattle_payload_encode(u8 *p, const u8 *v)
{
    u32 j;
    p[0] = 0xd2;
    p[1] = 'R';
    p[2] = 'T';
    p[3] = 'L';
    p[4] = RC_VERSION;
    for (j = 0; j < 7; j++)
        p[5 + j] = v[j];
    wr16(p + 12, crc16(p, 12));
}

int rattle_payload_decode(u8 *v, const u8 *p)
{
    return kind_of(p) == RC_OURS && p[4] == RC_VERSION && rd16(p + 12) == crc16(p, 12) &&
           values_in(v, p + 5);
}

/* The last Sound the writer saved into a taken record (a preset save writes its trailer), and the trailer of the last preset read
 * with the record address of the one Sound load it belongs to. The stock +Drive load (MmcFs::vfunc_12 0x40130f4e) reads the slot
 * into a heap block and at once loads the Sound from block + 5 (0x400db3b2), under the MmcFs lock: one read, one load. The LOAD
 * menu repeats that pair (preview, load), never two loads of one read. So the trailer applies only to a load from its own read's
 * buffer, and that load consumes it: a later load of the same record (a kit reload of a track that took the preset, after its values
 * were set back) takes nothing from it (finding 387). */
typedef struct {
    u32 seal;
    u8 v[RATTLE_VALUES];
} RcSealed;
static RcSealed rc_saved, rc_read;
static u32 rc_read_record;

/* core/sound-watch, after the stock writer and CANOPY's client: a free record takes the Sound's payload. */
u32 rattle_sound_saved(u32 record, u32 sound, u32 result)
{
    u8 p[RC_PAYLOAD], v[RATTLE_VALUES];
    int kind;
    if (!(result & 0xffu) || !record || !sound || !rattle_store_ready())
        return result;
    gather(record, p);
    kind = kind_of(p);
    if (kind == RC_TAKEN) {
        rc_saved.v[7] = 0;
        if (rattle_sound_get(sound, v)) {
            u32 j;
            for (j = 0; j < RATTLE_VALUES; j++)
                rc_saved.v[j] = v[j];
            rc_saved.seal = seal16(record);
        }
        return result;
    }
    if (rattle_sound_get(sound, v)) {
        rattle_payload_encode(p, v);
        scatter(record, p);
        ++rattle_card_info[0];
    }
    return result;
}

/* core/sound-watch, before the stock loader: the record's values, or for a taken record the trailer of the preset read whose buffer
 * it is loaded from, where the trailer's seal holds. Any load from that buffer consumes the trailer. */
void rattle_sound_load_begin(u32 destination, u32 record, u8 *keep)
{
    u8 p[RC_PAYLOAD];
    u32 i;
    int own_read;
    for (i = 0; i < 16; i++)
        keep[i] = 0;
    if (!destination || !record || !rattle_store_ready())
        return;
    own_read = rc_read.v[7] && record == rc_read_record;
    if (own_read)
        rc_read.v[7] = 0;
    gather(record, p);
    switch (kind_of(p)) {
    case RC_OURS:
        if (rattle_payload_decode(keep, p))
            ++rattle_card_info[1];
        else
            keep[7] = 0;
        break;
    case RC_TAKEN:
        if (own_read && rc_read.seal == seal16(record)) {
            for (i = 0; i < RATTLE_VALUES - 1; i++)
                keep[i] = rc_read.v[i];
            keep[7] = 1;
            ++rattle_card_info[9];
        }
        break;
    }
}

/* ---- entries ------------------------------------------------------------------------------------------------------------------- */

static void entry_close(u8 *e, const char *tag, u32 body)
{
    u32 j;
    for (j = 0; j < 4; j++)
        e[j] = (u8)tag[j];
    wr16(e + 4, body + 2);
    wr16(e + 6 + body, crc16(e, 6 + body));
}

/* The body length of a valid entry `tag` within `room` bytes, 0 for none. */
static u32 entry_body(const u8 *e, const char *tag, u32 room)
{
    u32 n, j;
    for (j = 0; j < 4; j++)
        if (e[j] != (u8)tag[j])
            return 0;
    n = rd16(e + 4);
    if (n < 3 || 6 + n > room || rd16(e + 4 + n) != crc16(e, 4 + n) || e[6] != RC_VERSION)
        return 0;
    return n - 2;
}

static void values_out(u8 *e, const u8 *v, u32 seal)
{
    u32 j;
    for (j = 0; j < 7; j++)
        e[j] = v[j];
    wr16(e + 7, seal);
}

/* The values of a taken Sound record from an entry's 9 bytes (values, seal), 1 when they apply to `record`. */
static int values_for(u8 *v, const u8 *e, u32 record)
{
    u8 p[RC_PAYLOAD];
    gather(record, p);
    return kind_of(p) == RC_TAKEN && rd16(e + 7) == seal16(record) && values_in(v, e);
}

/* The kit serializer, after its 16 Sound records (card.s): the tail holds the entry of the taken records' values, or nothing. */
void rattle_kit_saved(u32 record, u32 kit)
{
    u8 *e, p[RC_PAYLOAD], v[RATTLE_VALUES];
    u32 t, n = 9, mask = 0;
    if (!record || !kit || !rattle_store_ready())
        return;
    e = RC_AT(record + RC_KIT_TAIL);
    for (t = 0; t < RC_KIT_ROOM; t++)
        e[t] = 0;
    for (t = 0; t < RATTLE_TRACKS; t++) {
        u32 r = record + RC_KIT_SOUNDS + t * RC_REC;
        gather(r, p);
        if (kind_of(p) != RC_TAKEN || !rattle_sound_get(kit + RC_KIT_FIRST + t * RC_SOUND, v))
            continue;
        values_out(e + n, v, seal16(r));
        n += 9;
        mask |= 1u << t;
        ++rattle_card_info[2];
    }
    if (!mask)
        return;
    e[6] = RC_VERSION;
    wr16(e + 7, mask);
    entry_close(e, "RTKT", n - 6);
}

/* The kit the loader loaded last, and whether that load succeeded (the reloads' temporary kit, step 4g). */
static u32 rc_last_kit, rc_last_ok;

int rattle_card_kit_ok(u32 kit)
{
    return kit && kit == rc_last_kit && rc_last_ok;
}

/* The kit loader's return (card.s): the taken records' values from the entry, where their seals hold. */
void rattle_kit_loaded(u32 kit, u32 record, u32 result)
{
    const u8 *e;
    u8 v[RATTLE_VALUES];
    u32 body, mask, t, at = 9;
    rc_last_kit = kit;
    rc_last_ok = result & 0xffu;
    if (!(result & 0xffu) || !kit || !record || !rattle_store_ready())
        return;
    e = rt_native(record + RC_KIT_TAIL);
    body = entry_body(e, "RTKT", RC_KIT_ROOM);
    if (body < 3)
        return;
    mask = rd16(e + 7);
    for (t = 0; t < RATTLE_TRACKS; t++) {
        if (!(mask >> t & 1u))
            continue;
        if (at + 9 > 6 + body)
            return;
        if (values_for(v, e + at, record + RC_KIT_SOUNDS + t * RC_REC)) {
            rattle_values_replace(kit + RC_KIT_FIRST + t * RC_SOUND, v);
            ++rattle_card_info[3];
        }
        at += 9;
    }
}

/* The pool serializer's return (card.s): the gap after the records holds the entry of the taken records' values (at most 37). */
void rattle_pool_saved(u32 block, u32 pool, u32 result)
{
    u8 *e, p[RC_PAYLOAD], v[RATTLE_VALUES];
    u32 i, n = 8, count = 0;
    if (!(result & 0xffu) || !block || !pool || !rattle_store_ready())
        return;
    e = RC_AT(block + RC_POOL_GAP);
    for (i = 0; i < RC_POOL_ROOM; i++)
        e[i] = 0;
    for (i = 0; i < RC_POOL; i++) {
        u32 r = block + 4 + i * RC_REC;
        gather(r, p);
        if (kind_of(p) != RC_TAKEN || !rattle_sound_get(pool + i * RC_SOUND, v))
            continue;
        if (count == RC_POOL_ENTRIES) {
            ++rattle_card_info[6];
            continue;
        }
        e[n] = (u8)i;
        values_out(e + n + 1, v, seal16(r));
        n += 10;
        ++count;
        ++rattle_card_info[4];
    }
    if (!count)
        return;
    e[6] = RC_VERSION;
    e[7] = (u8)count;
    entry_close(e, "RTPL", n - 6);
}

/* The project loader's return (card.s): the pool's taken records' values from the entry, where their seals hold. */
void rattle_project_loaded(u32 project, u32 image, u32 result)
{
    const u8 *e;
    u8 v[RATTLE_VALUES];
    u32 body, count, k, at = 8;
    if (!(result & 0xffu) || !project || !image || !rattle_store_ready())
        return;
    e = rt_native(image + RC_IMAGE_POOL + RC_POOL_GAP);
    body = entry_body(e, "RTPL", RC_POOL_ROOM);
    if (body < 2)
        return;
    count = e[7];
    for (k = 0; k < count && at + 10 <= 6 + body; k++, at += 10) {
        u32 i = e[at];
        if (i >= RC_POOL)
            continue;
        if (values_for(v, e + at + 1, image + RC_IMAGE_POOL + 4 + i * RC_REC)) {
            rattle_values_replace(project + RC_PROJECT_POOL + i * RC_SOUND, v);
            ++rattle_card_info[5];
        }
    }
}

/* ---- the +Drive preset trailer ------------------------------------------------------------------------------------------------- */

/* The slot's 0x45a bytes and the trailer, for the sector write and read (both hold the MmcFs lock, so one buffer serves). */
static u8 rc_preset[RC_PRESET + RC_TRAILER + 6] __attribute__((aligned(16)));

/* The preset writer (card.s): a taken record that the Sound writer saved last goes out with the trailer of its values from RATTLE's
 * buffer; any other with its 0x45a bytes from the stock buffer. Every stock save of a Sound record into a slot runs the Sound writer
 * first (MmcFs::vfunc_13); a preset copy loads the Sound (the read's trailer) and saves it again. */
u32 rattle_preset_out(u32 buffer, u32 *length)
{
    u8 p[RC_PAYLOAD], *e = rc_preset + RC_PRESET;
    const u8 *b;
    u32 seal, i;
    *length = RC_PRESET;
    if (!buffer || !rattle_store_ready())
        return buffer;
    gather(buffer + 5, p);
    if (kind_of(p) != RC_TAKEN)
        return buffer;
    seal = seal16(buffer + 5);
    if (!rc_saved.v[7] || rc_saved.seal != seal)
        return buffer;
    b = rt_native(buffer);
    for (i = 0; i < RC_PRESET; i++)
        rc_preset[i] = b[i];
    e[6] = RC_VERSION;
    values_out(e + 7, rc_saved.v, seal);
    entry_close(e, "RTPR", 10);
    ++rattle_card_info[7];
    *length = RC_PRESET + RC_TRAILER;
    return (u32)(uintptr_t)rc_preset;
}

/* The preset reader (card.s): the read goes into RATTLE's buffer, trailer included. */
u32 rattle_preset_in(u32 buffer, u32 *length)
{
    *length = buffer ? RC_PRESET + RC_TRAILER : RC_PRESET;
    return buffer ? (u32)(uintptr_t)rc_preset : buffer;
}

/* After the read: the record into the caller's buffer, and the trailer kept for the one Sound load from that buffer (+5, the record)
 * that follows (its seal decides). */
void rattle_preset_read(u32 buffer, u32 result)
{
    u8 *b, v[RATTLE_VALUES];
    const u8 *e = rc_preset + RC_PRESET;
    u32 i;
    if (!buffer)
        return;
    b = RC_AT(buffer);
    for (i = 0; i < RC_PRESET; i++)
        b[i] = rc_preset[i];
    rc_read.v[7] = 0;
    if (result || entry_body(e, "RTPR", RC_TRAILER) != 10 || !values_in(v, e + 7))
        return;
    rc_read.seal = rd16(e + 14);
    rc_read_record = buffer + 5;
    for (i = 0; i < RATTLE_VALUES; i++)
        rc_read.v[i] = v[i];
    ++rattle_card_info[8];
}

/* ---- the working copy ---------------------------------------------------------------------------------------------------------- */

static u32 rc_dirty[(RC_KITS + 1 + 31) / 32]; /* kits 0..128, bit 129 the pool */
static u32 rc_changed; /* dkrt_blocks() of the last edit | 1, 0: nothing to write */

/* store.c: a view's edit changed the values of slot `index`. */
void rattle_card_mark(int index)
{
    u32 bit;
    if (index < 0)
        return;
    bit = (u32)index < RC_KITS * RATTLE_TRACKS ? (u32)index / RATTLE_TRACKS : RC_KITS;
    rc_dirty[bit >> 5] |= 1u << (bit & 31u);
    rc_changed = dkrt_blocks() | 1u;
}

/* A Sound record of the working copy takes the Sound's payload (or loses RATTLE's), unless CANOPY or RELAY took its positions. */
static void work_sound(u32 record, u32 sound)
{
    u8 p[RC_PAYLOAD], v[RATTLE_VALUES];
    u32 sr, i;
    int kind;
    gather(record, p);
    kind = kind_of(p);
    if (kind == RC_TAKEN)
        return;
    if (rattle_sound_get(sound, v))
        rattle_payload_encode(p, v);
    else if (kind == RC_OURS)
        for (i = 0; i < RC_PAYLOAD; i++)
            p[i] = 0;
    else
        return;
    sr = dkrt_irq_mask();
    scatter(record, p);
    dkrt_irq_restore(sr);
}

static void work_kit(u32 k)
{
    u32 record = RC_WORK_FILE + RC_IMAGE_KITS + k * RC_KIT_RECORD,
        kit = rattle_store_kits() + k * RC_KIT;
    u32 t, sr;
    if (record + RC_KIT_RECORD > RC_WORK_END || rd32(record) != 0xbeefbaceu ||
        rd32(record + 4) != 4 || rd32(record + 0x573a) != 0xbacef00cu) {
        ++rattle_card_info[11];
        return;
    }
    for (t = 0; t < RATTLE_TRACKS; t++)
        work_sound(record + RC_KIT_SOUNDS + t * RC_REC, kit + RC_KIT_FIRST + t * RC_SOUND);
    sr = dkrt_irq_mask();
    rattle_kit_saved(record, kit);
    dkrt_irq_restore(sr);
    ++rattle_card_info[10];
}

static void work_pool(void)
{
    u32 block = RC_WORK_FILE + RC_IMAGE_POOL, pool = rattle_store_pool(), i, sr;
    if (block + RC_POOL_GAP + RC_POOL_ROOM > RC_WORK_END || rd32(block) != 3) {
        ++rattle_card_info[11];
        return;
    }
    for (i = 0; i < RC_POOL; i++)
        work_sound(block + 4 + i * RC_REC, pool + i * RC_SOUND);
    sr = dkrt_irq_mask();
    rattle_pool_saved(block, pool, 1);
    dkrt_irq_restore(sr);
    ++rattle_card_info[10];
}

/* The image tick: two seconds after the last edit, the edited kits' and the pool's records in the working copy take the values. */
void rattle_card_tick(void)
{
    u32 bit;
    if (!rc_changed || dkrt_blocks() - rc_changed < RC_QUIET || !rattle_store_ready())
        return;
    rc_changed = 0;
    for (bit = 0; bit <= RC_KITS; bit++) {
        if (!(rc_dirty[bit >> 5] >> (bit & 31u) & 1u))
            continue;
        rc_dirty[bit >> 5] &= ~(1u << (bit & 31u));
        if (bit < RC_KITS)
            work_kit(bit);
        else
            work_pool();
    }
}
