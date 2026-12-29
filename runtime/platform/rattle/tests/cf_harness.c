/* core/rattle on the host: the cooking model (cook.c), the values with every Sound (store.c, included without its firmware side) over
 * fake native memory, reached through the dispatch of core/copy-watch (copy-watch.c) and core/sound-watch (sound-watch.c) as in the
 * image, without CANOPY, the card format (card.c) and the DSP following the Sound (follow.c).
 *
 *   harness cook    stdin lines "drive tone sag cab out rout rat flags pattern track seq": one line of 16 hex words each
 *   harness exp2    stdin lines "x": one line "x 2^x" each
 *   harness encode  stdin lines "track step drive tone sag cab out rout rat flags": one line "w p" (hex) each, the frame update
 *   harness follow  follow.c's cases (step 4e), checked here: prints "ok"
 *   harness store   the store's cases, checked here: prints "ok"
 *   harness card    the card format's cases (card.c, step 4d), checked here: prints "ok" */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* the dispatch first: its weak declarations of RATTLE's clients precede their definitions in store.c */
#include "../../copy-watch/src/cf/copy-watch.c"
#include "../../sound-watch/src/cf/sound-watch.c"
#define RATTLE_HOST
#include "../src/cf/store.c"
#include "../src/cf/card.c"
#include "../src/cf/follow.c"
#include "../src/cf/lock.c"

#define CHECK(c)                                                                                   \
    do {                                                                                           \
        if (!(c)) {                                                                                \
            fprintf(stderr, "line %d: %s\n", __LINE__, #c);                                        \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

/* ---- store.c's host side: native memory around the kit table and the pool (at their DTII 1.17 addresses), the literals, the mask */
#define MEM_BASE 0x42600000u
#define MEM_BYTES 0x800000u
#define KITS 0x426532b8u
#define POOL 0x4291377au
/* clipboards and undo buffers: outside the kit table and the pool, in the window */
#define CLIP 0x42940000u
#define CLIP_KIT 0x42950000u
/* card.c's buffers: a Sound record, a kit record, a pool block, preset buffers and a preset slot */
#define CARD 0x42a00000u
#define CREC CARD
#define CKIT (CARD + 0x1000u)
#define CPOOL (CARD + 0x8000u)
#define CPRESET (CARD + 0x40000u)
#define CPRESET2 (CARD + 0x41000u)
#define CSLOT (CARD + 0x42000u)
/* the firmware's working copy (card.c): the arena */
#define ARENA 0x4099d588u
#define ARENA_BYTES 0xdd9714u
static u8 *memory_bytes, *arena_bytes;
volatile u32 rt_fw_kit_table_lit, rt_fw_sound_pool_lit;
/* the live kit of rattle_track_sound: none until a case sets one */
static u32 live_kit = 0xffffffffu;
static u32 fake_blocks = 100;

u32 dkrt_blocks(void)
{
    return fake_blocks;
}

const u8 *rt_native(u32 address)
{
    if (arena_bytes && address >= ARENA && address - ARENA < ARENA_BYTES)
        return arena_bytes + (address - ARENA);
    if (address < MEM_BASE || address - MEM_BASE >= MEM_BYTES)
        abort();
    return memory_bytes + (address - MEM_BASE);
}

static u8 *at(u32 address)
{
    return (u8 *)rt_native(address);
}

u32 dkrt_irq_mask(void)
{
    return 0;
}

void dkrt_irq_restore(u32 sr)
{
    (void)sr;
}

/* lock.c's host side: the save id tables' literals, the track keyboard's entry reader (a payload a case hands in) and its
 * working-copy mark */
volatile u32 rt_fw_lane_ids_lit, rt_fw_lane_ids_fx_lit;
static const u8 *stub_entry;
static u32 stub_entry_bytes, stub_dirty, stub_dirty_pattern;

u32 tk_record_entry(const u8 *record, const char *tag, u8 *data, u32 capacity)
{
    (void)record;
    if (!stub_entry || memcmp(tag, "RTLK", 4))
        return 0;
    if (!data)
        return stub_entry_bytes;
    if (stub_entry_bytes > capacity)
        return 0;
    memcpy(data, stub_entry, stub_entry_bytes);
    return stub_entry_bytes;
}

void tk_pattern_fw_dirty(u32 address)
{
    ++stub_dirty;
    stub_dirty_pattern = address;
}

u32 rattle_track_sound(u32 track)
{
    return live_kit < RT_KITS && track < RATTLE_TRACKS
               ? KITS + live_kit * RT_KIT + RT_KIT_FIRST + track * RT_SOUND
               : 0;
}

static u32 sound(u32 kit, u32 track)
{
    return KITS + kit * RT_KIT + RT_KIT_FIRST + track * RT_SOUND;
}

static u32 pool(u32 i)
{
    return POOL + i * RT_SOUND;
}

/* the stock memcpy and memset as core/copy-watch's hook brackets them (copy-watch.s) */
static void stock_copy(u32 to, u32 from, u32 n)
{
    cw_copy_before(to, from, n);
    memmove(at(to), at(from), n);
    cw_copy_after(to, from, n);
}

static void stock_fill(u32 to, u32 n)
{
    memset(at(to), 0, n);
    cw_cleared(to, n);
}

/* a successful (or failed) stock Sound load of `record` into `to`, as core/sound-watch's hook brackets it (sound-watch.s) */
static void stock_load_from(u32 to, u32 record, u32 result)
{
    u8 keep[64];
    memset(keep, 0xa5, sizeof keep);
    u32 token = sw_load_begin(to, record, keep);
    if (result)
        at(to)[0x20] ^= 0x5a; /* the stock body wrote the Sound */
    sw_load_end(to, result, keep, token);
}

/* a record without a RATTLE payload (store.c's cases: none before step 4d) */
static void stock_load(u32 to, u32 result)
{
    memset(at(CREC + 0x1c), 0, 0xb4);
    stock_load_from(to, CREC, result);
}

static RattleSettings values_of(u32 address)
{
    RattleSettings s;
    rattle_sound_values(address, &s);
    return s;
}

static RattleSettings custom(u8 drive, u8 rat, s8 out)
{
    RattleSettings s;
    rattle_defaults(&s, 0);
    s.drive = drive;
    s.rat = rat;
    s.out = out;
    return s;
}

static void store_cases(void)
{
    RattleSettings s = custom(90, 100, -6), d;
    u32 i;
    memory_bytes = calloc(1, MEM_BYTES);
    for (i = 0; i < MEM_BYTES; i++)
        memory_bytes[i] = (u8)(i * 31u + (i >> 9));
    rattle_defaults(&d, 0);

    /* nothing before the literals hold the store's bases; copy-watch is not asked for every long copy yet */
    CHECK(!rattle_sound_put(sound(3, 2), &s) && !rattle_store.kits && !cw_long_watch);
    CHECK(rattle_sound_slot(sound(3, 2)) == -1);
    rt_fw_kit_table_lit = KITS;
    rt_fw_sound_pool_lit = POOL;

    /* the slots: 129 kits of 16 Sounds, then the 128 pool Sounds; nothing else */
    CHECK(!rattle_sound_put(sound(3, 2), &d)); /* the initial values: none, nothing changed */
    CHECK(rattle_store.kits == KITS && cw_long_watch == 1);
    CHECK(rattle_sound_slot(sound(0, 0)) == 0 && rattle_sound_slot(sound(3, 2)) == 50);
    CHECK(rattle_sound_slot(sound(128, 15)) == 129 * 16 - 1 &&
          rattle_sound_slot(pool(0)) == 129 * 16);
    CHECK(rattle_sound_slot(pool(127)) == RT_SLOTS - 1 && rattle_sound_slot(pool(128)) == -1);
    CHECK(rattle_sound_slot(sound(3, 2) + 2) == -1 && rattle_sound_slot(KITS) == -1 &&
          rattle_sound_slot(sound(3, 16)) == -1 && rattle_sound_slot(CLIP) == -1);
    CHECK(sizeof rattle_store.slot == RT_SLOTS * 8 && sizeof(RtTemp) == 20);

    /* a value: the slot holds it, RATTLE_ON, the owner kit; the initial values again: none */
    CHECK(rattle_sound_put(sound(3, 2), &s) && !rattle_sound_put(sound(3, 2), &s));
    s = values_of(sound(3, 2));
    CHECK(s.drive == 90 && s.rat == 100 && s.out == -6 && s.flags == RATTLE_ON && s.pattern == 3);
    CHECK(!values_of(sound(3, 1)).flags && !values_of(sound(4, 2)).flags);
    CHECK(rattle_store.slot[50][0] == 90 && rattle_store.slot[50][6] == 100 &&
          rattle_store.slot[50][4] == (u8)-6 && rattle_store.slot[50][RT_SET] == 1);
    CHECK(rattle_sound_put(sound(3, 2), &d) && !values_of(sound(3, 2)).flags);
    for (i = 0; i < RATTLE_VALUES; i++)
        CHECK(rattle_store.slot[50][i] == 0);
    /* a Sound with no slot takes no edit */
    CHECK(!rattle_sound_put(CLIP, &s) && !rattle_sound_put(0, &s));
    s = custom(90, 100, -6);
    rattle_sound_put(sound(3, 2), &s);

    /* a kit copy, and a Sound copy inside a kit */
    stock_copy(KITS + 5 * RT_KIT, KITS + 3 * RT_KIT, RT_KIT);
    CHECK(values_of(sound(5, 2)).rat == 100 && !values_of(sound(5, 3)).flags);
    stock_copy(sound(3, 7), sound(3, 2), RT_SOUND);
    CHECK(values_of(sound(3, 7)).drive == 90 && values_of(sound(3, 2)).rat == 100);
    /* a Sound without values copied over one with them clears it */
    stock_copy(sound(5, 2), sound(5, 3), RT_SOUND);
    CHECK(!values_of(sound(5, 2)).flags);

    /* through a clipboard: the copy keeps the values in a sealed temporary; the paste takes the copy-time values */
    stock_copy(CLIP, sound(3, 2), RT_SOUND);
    CHECK(rattle_store.used == 1 && rattle_store.temp[0].addr == CLIP);
    s = custom(10, 20, 0);
    rattle_sound_put(sound(3, 2), &s); /* an edit after the copy */
    stock_copy(sound(6, 0), CLIP, RT_SOUND);
    CHECK(values_of(sound(6, 0)).rat == 100 && values_of(sound(6, 0)).drive == 90);
    CHECK(values_of(CLIP).rat == 100); /* a temporary reads as its Sound's values */
    /* the clipboard's bytes changed: the seal breaks, and a paste from there has no values */
    at(CLIP)[0x40] ^= 0xff;
    stock_copy(sound(6, 1), CLIP, RT_SOUND);
    CHECK(!values_of(sound(6, 1)).flags && rattle_store_info.temp_stale >= 1 && !rattle_store.used);
    /* a change past the sealed bytes (the slice table) keeps the seal */
    stock_copy(CLIP, sound(6, 0), RT_SOUND);
    at(CLIP)[RT_SEAL_BYTES + 4] ^= 0xff;
    stock_copy(sound(6, 1), CLIP, RT_SOUND);
    CHECK(values_of(sound(6, 1)).rat == 100);

    /* a kit through a kit-sized clipboard (16 temporaries, the ones without values dropped), and an undo buffer of the target */
    stock_copy(CLIP_KIT, KITS + 3 * RT_KIT, RT_KIT);
    CHECK(rattle_store.used == 1 + 2); /* CLIP, and tracks 2 and 7 of kit 3 */
    stock_copy(CLIP_KIT + 0x10000u, KITS + 7 * RT_KIT,
               RT_KIT); /* the undo buffer: kit 7 has none */
    stock_copy(KITS + 7 * RT_KIT, CLIP_KIT, RT_KIT);
    CHECK(values_of(sound(7, 2)).rat == 20 && values_of(sound(7, 7)).rat == 100);
    stock_copy(KITS + 7 * RT_KIT, CLIP_KIT + 0x10000u, RT_KIT); /* the undo */
    CHECK(!values_of(sound(7, 2)).flags && !values_of(sound(7, 7)).flags);
    stock_copy(KITS + 7 * RT_KIT, CLIP_KIT, RT_KIT); /* the paste again: the clipboard stays */
    CHECK(values_of(sound(7, 2)).rat == 20);

    /* the pool: a save is a copy into a pool slot, a load a copy out of it */
    stock_copy(pool(1), sound(3, 7), RT_SOUND);
    CHECK(values_of(pool(1)).drive == 90 && values_of(pool(1)).pattern == 0);
    stock_copy(sound(0, 4), pool(1), RT_SOUND);
    CHECK(values_of(sound(0, 4)).rat == 100);

    /* fills: of a kit (its Sounds lose their values) and of a clipboard (its temporaries go) */
    stock_fill(KITS + 7 * RT_KIT, RT_KIT);
    CHECK(!values_of(sound(7, 2)).flags && !values_of(sound(7, 7)).flags);
    stock_fill(CLIP_KIT, RT_KIT);
    stock_copy(KITS + 8 * RT_KIT, CLIP_KIT, RT_KIT);
    CHECK(!values_of(sound(8, 2)).flags && !values_of(sound(8, 7)).flags);

    /* core/sound-watch: the Sound initializer clears; a machine-type change keeps the values; a successful load sets the record's
     * values, none before step 4d; a failed load changes nothing */
    sw_sound_init(sound(3, 7));
    CHECK(!values_of(sound(3, 7)).flags && values_of(sound(3, 2)).rat == 20);
    at(sound(3, 2))[0xa2] ^= 1;
    sw_sound_type(sound(3, 2));
    CHECK(values_of(sound(3, 2)).rat == 20 && values_of(sound(3, 2)).drive == 10);
    stock_load(sound(0, 4), 0);
    CHECK(values_of(sound(0, 4)).rat == 100);
    stock_load(sound(0, 4), 1);
    CHECK(!values_of(sound(0, 4)).flags && rattle_store_info.loads == 1);
    /* a load into memory with no slot (the reloads' temporary kit) drops its temporary */
    stock_copy(CLIP, sound(3, 2), RT_SOUND);
    stock_load(CLIP, 1);
    CHECK(!values_of(CLIP).flags);
    CHECK(sw_info[0] == 3 && sw_info[2] == 1 && sw_info[3] == 1);

    /* a long copy away from every Sound and temporary passes after a few compares; a short one is not seen */
    {
        u32 passed = rattle_store_info.passed, copies = rattle_store_info.copies;
        stock_copy(0x42980000u, 0x429a0000u, 0x2000);
        CHECK(rattle_store_info.passed == passed + 1 && rattle_store_info.copies == copies);
        rattle_copied(sound(9, 0), sound(3, 2), 0x44f);
        CHECK(!values_of(sound(9, 0)).flags && rattle_store_info.copies == copies);
    }

    /* 256 temporaries: the 257th copy takes the oldest's place */
    for (i = 0; i <= RT_TEMPS; i++)
        stock_copy(0x42980000u + RT_SOUND * i, sound(3, 2), RT_SOUND);
    CHECK(rattle_store.used == RT_TEMPS && !temp_at(0x42980000u) &&
          temp_at(0x42980000u + RT_SOUND));
    CHECK(rattle_store_info.evictions >= 1);
    stock_copy(sound(10, 1), 0x42980000u + RT_SOUND * RT_TEMPS, RT_SOUND);
    CHECK(values_of(sound(10, 1)).rat == 20);

    /* a view's edit goes into the live kit's Sound (follow.c sends it: the follow cases) */
    live_kit = 7;
    s = custom(64, 77, 2);
    CHECK(rattle_edit(2, &s) && rattle_settings[2].rat == 77);
    CHECK(values_of(sound(7, 2)).rat == 77 && values_of(sound(3, 2)).rat == 20);
    CHECK(!rattle_edit(2, &s)); /* unchanged */
    printf("ok\n");
}

/* ---- card.c (step 4d): the payload, the kit, pool and preset entries, the working copy ----------------------------------------- */

static const u32 PAYLOAD_AT[7] = {0x24, 0x2c, 0x34, 0x3c,
                                  0x44, 0x4c, 0x54}; /* positions 4..28 step 4 */

/* The stock Sound writer as core/sound-watch brackets it: record bytes from the Sound, positions 0..89 zero-filled, a few stock
 * parameters written (never at RATTLE's or CANOPY's positions); `taken` stands for CANOPY's client writing its payload first. */
static void stock_save(u32 record, u32 sound, int taken)
{
    u32 i;
    u8 *r = at(record);
    const u8 *s = at(sound);
    for (i = 0; i < 0x455; i++)
        r[i] = (u8)(s[i % 0x450] ^ 0x3c);
    memset(r + 0x1c, 0, 0xb4);
    r[0x1e] = s[0x20]; /* position 1 */
    r[0x80] = s[0x21]; /* position 50 */
    if (taken) {
        r[0x24] = 0xc1; /* CANOPY's format byte, its bits after it */
        r[0x25] = (u8)(0x40 ^ s[0x22]);
        r[0x5a] = 0x77;
    }
    sw_saved(record, sound, 1);
}

static int payload_at(u32 record, u8 *p)
{
    u32 i;
    for (i = 0; i < 7; i++) {
        p[2 * i] = at(record)[PAYLOAD_AT[i]];
        p[2 * i + 1] = at(record)[PAYLOAD_AT[i] + 1];
    }
    return p[0] == 0xd2;
}

static u32 crc_of(const u8 *p, u32 n)
{
    return crc16(p, n);
}

static RattleSettings d_initial;

static void card_cases(void)
{
    RattleSettings s;
    u8 v[8], p[14], w[8];
    u32 i, t, len, buf, before, writes, refusals;
    memory_bytes = calloc(1, MEM_BYTES);
    arena_bytes = calloc(1, ARENA_BYTES);
    for (i = 0; i < MEM_BYTES; i++)
        memory_bytes[i] = (u8)(i * 29u + (i >> 11));
    rattle_defaults(&d_initial, 0);
    rt_fw_kit_table_lit = KITS;
    rt_fw_sound_pool_lit = POOL;

    /* the payload: 0xd2 RTL, version 1, the seven values, CRC-16/CCITT of the first 12 bytes; the decode refuses any change */
    {
        const u8 vals[8] = {90, 10, 127, 2, (u8)-18, 1, 100, 1};
        rattle_payload_encode(p, vals);
        CHECK(p[0] == 0xd2 && p[1] == 'R' && p[2] == 'T' && p[3] == 'L' && p[4] == 1);
        CHECK(!memcmp(p + 5, vals, 7) && (u32)(p[12] << 8 | p[13]) == crc_of(p, 12));
        CHECK(rattle_payload_decode(v, p) && !memcmp(v, vals, 8));
        p[9] ^= 1; /* a value */
        CHECK(!rattle_payload_decode(v, p));
        p[9] ^= 1;
        p[4] = 2; /* another version */
        CHECK(!rattle_payload_decode(v, p));
        {
            const u8 bad[8] = {90, 10, 127, 3, 0, 1, 100, 1}; /* CAB 3 */
            const u8 initial[8] = {40, 64, 20, 1, 0, 0, 0, 1};
            rattle_payload_encode(p, bad);
            CHECK(!rattle_payload_decode(v, p));
            rattle_payload_encode(p, initial);
            CHECK(!rattle_payload_decode(v, p)); /* the initial values are none */
        }
    }

    /* the Sound writer: a free record takes the Sound's payload at positions 4..28 step 4; none without values; a record CANOPY took is
     * left alone; a failed save is left alone */
    s = custom(90, 100, -6);
    CHECK(rattle_sound_put(sound(3, 1), &s));
    stock_save(CREC, sound(3, 1), 0);
    CHECK(payload_at(CREC, p) && rattle_payload_decode(v, p) && v[0] == 90 && v[6] == 100 &&
          (s8)v[4] == -6);
    CHECK(at(CREC)[0x1c + 2 * 32] == 0 &&
          at(CREC)[0x1c + 2 * 32 + 1] == 0); /* position 32 stays zero */
    CHECK(rattle_card_info[0] == 1);
    stock_save(CREC + 0x800, sound(3, 2), 0); /* no values */
    CHECK(!payload_at(CREC + 0x800, p) && !p[0] && !p[13]);
    stock_save(CREC + 0x800, sound(3, 1), 1); /* CANOPY's */
    CHECK(payload_at(CREC + 0x800, p) == 0 && p[0] == 0xc1 && rattle_card_info[0] == 1);
    memset(at(CREC + 0x800) + 0x1c, 0, 0xb4);
    CHECK(rattle_sound_saved(CREC + 0x800, sound(3, 1), 0) == 0 && !at(CREC + 0x800)[0x24]);

    /* the Sound loader: the payload's values, none for a free or a taken record, a failed load changes nothing */
    stock_load_from(sound(4, 0), CREC, 1);
    s = values_of(sound(4, 0));
    CHECK(s.flags && s.drive == 90 && s.rat == 100 && s.out == -6 && rattle_card_info[1] == 1);
    stock_load_from(sound(4, 0), CREC + 0x800, 0);
    CHECK(values_of(sound(4, 0)).rat == 100);
    stock_load_from(sound(4, 0), CREC + 0x800, 1);
    CHECK(!values_of(sound(4, 0)).flags);
    stock_save(CREC + 0x800, sound(3, 1), 1);
    stock_load_from(sound(4, 0), CREC + 0x800, 1);
    CHECK(!values_of(sound(4, 0)).flags);

    /* a kit: plain tracks carry their payloads, CANOPY tracks 2 and 5 (taken) the kit entry RTKT in the tail, with a seal each */
    for (t = 0; t < 16; t++) {
        s = custom((u8)(10 + t), (u8)(20 + t), (s8)(t % 7 - 6));
        if (t != 3 && t != 5 + 6)
            rattle_sound_put(sound(3, t), &s);
        else
            rattle_sound_put(sound(3, t), &d_initial);
    }
    memset(at(CKIT + 0x573e), 0xee, 0x5800 - 0x573e); /* a stale tail */
    for (t = 0; t < 16; t++)
        stock_save(CKIT + 0x3c + t * 0x455, sound(3, t), t == 2 || t == 5 || t == 11);
    before = rattle_card_info[2];
    rattle_kit_saved(CKIT, KITS + 3 * RT_KIT);
    {
        const u8 *e = at(CKIT + 0x573e);
        u32 n = (u32)e[4] << 8 | e[5];
        CHECK(!memcmp(e, "RTKT", 4) && e[6] == 1 && (e[7] << 8 | e[8]) == (1u << 2 | 1u << 5));
        CHECK(n == 1 + 2 + 2 * 9 + 2 &&
              rattle_card_info[2] == before + 2); /* track 11 is taken but has no values */
        CHECK((u32)(e[4 + n] << 8 | e[5 + n]) == crc_of(e, 4 + n));
        CHECK(e[9] == 12 && e[9 + 6] == 22 &&
              e[18] == 15); /* track 2: DRIVE 12 ... RAT 22; track 5: DRIVE 15 */
        for (i = 6 + n; i < 0x5800 - 0x573e; i++)
            CHECK(e[i] == 0); /* the rest of the tail is cleared */
    }
    /* the kit loader: every track's values, payloads and entry, into another kit */
    for (t = 0; t < 16; t++)
        stock_load_from(sound(9, t), CKIT + 0x3c + t * 0x455, 1);
    CHECK(!values_of(sound(9, 2)).flags && values_of(sound(9, 1)).drive == 11);
    before = rattle_card_info[3];
    rattle_kit_loaded(KITS + 9 * RT_KIT, CKIT, 1);
    CHECK(rattle_card_info[3] == before + 2);
    for (t = 0; t < 16; t++) {
        s = values_of(sound(9, t));
        if (t == 3 || t == 11)
            CHECK(!s.flags);
        else
            CHECK(s.flags && s.drive == 10 + t && s.rat == 20 + t && s.out == (s8)(t % 7 - 6));
    }
    /* a stock save over a stale entry: the replaced Sound's seal no longer matches, so it takes none; a failed load takes none */
    at(CKIT + 0x3c + 5 * 0x455)[0x100] ^= 0x55;
    stock_load_from(sound(10, 5), CKIT + 0x3c + 5 * 0x455, 1);
    stock_load_from(sound(10, 2), CKIT + 0x3c + 2 * 0x455, 1);
    rattle_kit_loaded(KITS + 10 * RT_KIT, CKIT, 1);
    CHECK(!values_of(sound(10, 5)).flags && values_of(sound(10, 2)).drive == 12);
    stock_load_from(sound(10, 2), CKIT + 0x3c + 2 * 0x455, 1);
    rattle_kit_loaded(KITS + 10 * RT_KIT, CKIT, 0);
    CHECK(!values_of(sound(10, 2)).flags);
    /* a kit without taken values: the tail is cleared, no entry */
    rattle_kit_saved(CKIT, KITS + 12 * RT_KIT);
    CHECK(!at(CKIT + 0x573e)[0] && !at(CKIT + 0x57ff)[0]);

    /* the pool block: a version word and 128 records; the taken records' values in RTPL after them, at most 37 */
    for (i = 0; i < 128; i++) {
        s = custom((u8)(i % 100), (u8)(1 + i % 120), 0);
        rattle_sound_put(pool(i), &s);
    }
    for (i = 0; i < 128; i++)
        stock_save(CPOOL + 4 + i * 0x455, pool(i), i >= 10 && i < 50); /* 40 taken */
    before = rattle_card_info[6];
    rattle_pool_saved(CPOOL, POOL, 1);
    {
        const u8 *e = at(CPOOL + 0x22a84);
        u32 n = (u32)e[4] << 8 | e[5];
        CHECK(!memcmp(e, "RTPL", 4) && e[6] == 1 && e[7] == 37 && n == 2 + 37 * 10 + 2);
        CHECK(6 + n == 380 && rattle_card_info[6] == before + 3 && rattle_card_info[4] == 37);
        CHECK(e[8] == 10 && e[9] == 10 && e[8 + 36 * 10] == 46);
    }
    /* the project loader: the pool's records, then the entry for the taken ones (project + 0x119cade is the pool, image + 0xda5a00
     * the block) */
    for (i = 0; i < 128; i++)
        stock_load_from(pool(i), CPOOL + 4 + i * 0x455, 1);
    CHECK(values_of(pool(3)).rat == 4 && !values_of(pool(12)).flags);
    rattle_project_loaded(POOL - 0x119cade, CPOOL - 0xda5a00, 1);
    CHECK(values_of(pool(12)).drive == 12 && values_of(pool(46)).rat == 47 &&
          rattle_card_info[5] == 37);
    CHECK(!values_of(pool(47)).flags); /* the 38th taken Sound was left out */

    /* the +Drive preset: a taken record goes out with the trailer RTPR after its 0x45a bytes (from RATTLE's buffer); a plain one as
     * it is */
    memset(at(CPRESET), 0, 0x45a);
    s = custom(33, 44, 3);
    rattle_sound_put(sound(0, 7), &s);
    stock_save(CPRESET + 5, sound(0, 7), 1);
    buf = rattle_preset_out(CPRESET, &len);
    CHECK(buf == (u32)(uintptr_t)rc_preset && len == 0x45a + 18 &&
          !memcmp(rc_preset, at(CPRESET), 0x45a));
    CHECK(!memcmp(rc_preset + 0x45a, "RTPR", 4) && rc_preset[0x45a + 7] == 33 &&
          rattle_card_info[7] == 1);
    memset(at(CSLOT), 0x99, 0x600); /* the slot's three sectors: what was there, then the write */
    memcpy(at(CSLOT), rc_preset, len);
    stock_save(CPRESET2 + 5, sound(0, 1), 0); /* a plain Sound */
    CHECK(rattle_preset_out(CPRESET2, &len) == CPRESET2 && len == 0x45a);
    /* the read: the slot's bytes into RATTLE's buffer, the record into the caller's, the trailer kept for the load that follows */
    buf = rattle_preset_in(CPRESET2, &len);
    CHECK(buf == (u32)(uintptr_t)rc_preset && len == 0x45a + 18);
    memcpy(rc_preset, at(CSLOT), len);
    rattle_preset_read(CPRESET2, 0);
    CHECK(!memcmp(at(CPRESET2), at(CSLOT), 0x45a) && rattle_card_info[8] == 1);
    stock_load_from(sound(1, 0), CPRESET2 + 5, 1);
    s = values_of(sound(1, 0));
    CHECK(s.drive == 33 && s.rat == 44 && s.out == 3 && rattle_card_info[9] == 1);
    /* the trailer belongs to the one load from its read's buffer: another load of the same record (the kit reload of a track that
     * took the preset, its values set back since) takes nothing, and neither does a second load from the buffer */
    memcpy(at(CPRESET), at(CPRESET2), 0x45a);
    stock_load_from(sound(2, 0), CPRESET + 5, 1);
    CHECK(!values_of(sound(2, 0)).flags && rattle_card_info[9] == 1);
    stock_load_from(sound(2, 1), CPRESET2 + 5, 1);
    CHECK(!values_of(sound(2, 1)).flags && rattle_card_info[9] == 1);
    /* a copy of the preset to another slot (the read's load, then the Sound writer of that Sound) keeps the values */
    stock_save(CPRESET + 5, sound(1, 0), 1);
    CHECK(rattle_preset_out(CPRESET, &len) == (u32)(uintptr_t)rc_preset && len == 0x45a + 18);
    CHECK(rc_preset[0x45a + 7] == 33 && rc_preset[0x45a + 13] == 44);
    /* the same Sound set back to the initial values and saved again: no trailer */
    rattle_values_replace(
        sound(1, 0),
        0); /* as a view's edit would, without marking kit 1 for the working copy below */
    stock_save(CPRESET + 5, sound(1, 0), 1);
    CHECK(rattle_preset_out(CPRESET, &len) == CPRESET && len == 0x45a);
    /* a read again: its load takes the trailer */
    memcpy(rc_preset, at(CSLOT), 0x45a + 18);
    rattle_preset_read(CPRESET2, 0);
    stock_load_from(sound(1, 0), CPRESET2 + 5, 1);
    CHECK(values_of(sound(1, 0)).rat == 44 && rattle_card_info[9] == 2);
    /* a stock save over the slot left garbage after its 0x45a bytes: no trailer, the load takes none */
    memcpy(rc_preset, at(CSLOT), 0x45a);
    memset(rc_preset + 0x45a, 0x99, 18);
    rattle_preset_read(CPRESET2, 0);
    stock_load_from(sound(1, 0), CPRESET2 + 5, 1);
    CHECK(!values_of(sound(1, 0)).flags);
    /* a failed read keeps no trailer */
    memcpy(rc_preset, at(CSLOT), len);
    rattle_preset_read(CPRESET2, 1);
    stock_load_from(sound(1, 0), CPRESET2 + 5, 1);
    CHECK(!values_of(sound(1, 0)).flags);

    /* the working copy: two seconds after a view's edit, the edited kit's records there take the payload (and RTKT), the pool's too.
     * The edits above marked kits 0 and 3 and the pool; with nothing in the arena yet their writes are refused. */
    fake_blocks += 5000;
    rattle_card_tick();
    CHECK(rattle_card_info[10] == 0 && rattle_card_info[11] == 3);
    writes = rattle_card_info[10];
    refusals = rattle_card_info[11];
    {
        u32 rec = 0x4099d698u + 0xae0200u + 3 * 0x5800u, block = 0x4099d698u + 0xda5a00u;
        u8 *r = at(rec);
        r[0] = 0xbe, r[1] = 0xef, r[2] = 0xba, r[3] = 0xce;
        r[7] = 4;
        r[0x573a] = 0xba, r[0x573b] = 0xce, r[0x573c] = 0xf0, r[0x573d] = 0x0c;
        at(block)[3] = 3;
        s = custom(70, 71, 0);
        rattle_sound_put(sound(3, 0), &s);
        rattle_sound_put(sound(3, 4), &d_initial); /* no values */
        for (t = 0; t < 16; t++) /* the firmware's last serialization, before these edits */
            stock_save(rec + 0x3c + t * 0x455, sound(3, t), t == 5);
        rattle_sound_put(sound(3, 4), &s);
        s = custom(72, 73, 0);
        rattle_sound_put(sound(3, 5), &s);
        rattle_sound_put(sound(3, 1), &d_initial); /* had values, the record a payload */
        s = custom(74, 75, 0);
        rattle_sound_put(pool(2), &s);
        memset(at(block + 4 + 2 * 0x455 + 0x1c), 0, 0xb4);
        fake_blocks += 2999;
        rattle_card_tick();
        CHECK(rattle_card_info[10] == writes);
        fake_blocks += 2;
        rattle_card_tick();
        CHECK(rattle_card_info[10] == writes + 2 && rattle_card_info[11] == refusals);
        CHECK(payload_at(rec + 0x3c + 4 * 0x455, p) && rattle_payload_decode(w, p) && w[0] == 70);
        CHECK(payload_at(rec + 0x3c, p) && rattle_payload_decode(w, p) && w[6] == 71);
        CHECK(!payload_at(rec + 0x3c + 1 * 0x455, p) && !p[0] &&
              !p[13]); /* the payload went with the values */
        CHECK(!memcmp(r + 0x573e, "RTKT", 4) && (r[0x573e + 7] << 8 | r[0x573e + 8]) == 1u << 5);
        CHECK(payload_at(block + 4 + 2 * 0x455, p) && rattle_payload_decode(w, p) && w[0] == 74);
        rattle_card_tick(); /* written once */
        CHECK(rattle_card_info[10] == writes + 2);
        /* a kit whose record is not there: refused */
        s = custom(76, 77, 0);
        rattle_sound_put(sound(6, 0), &s);
        fake_blocks += 3001;
        rattle_card_tick();
        CHECK(rattle_card_info[10] == writes + 2 && rattle_card_info[11] == refusals + 1);
    }
    printf("ok\n");
}

/* ---- follow.c (step 4e): the frame update, the copy and due clients, the UI pass, the edits, the tail writer ------------------- */

/* a stand-in for the stock driver's queue (4 bytes an entry, the data in the low half): the pad's entry and tail word 18's */
#define QUEUE (CARD + 0x60000u)
#define PAD_ENTRY 0x401u
#define WORD_ENTRY (0x402u + 36u)

static u32 half_at(u32 entry)
{
    return *(const u16 *)at(QUEUE + 4u * entry + 2u);
}

/* one frame: the update the tail writer put in (W, P), and its fields */
typedef struct {
    u32 w, p, track, step, drive, tone, sag, rat, cors;
} Frame;

static Frame frame(void)
{
    Frame f;
    rattle_write_frame(QUEUE, PAD_ENTRY, WORD_ENTRY);
    f.w = half_at(WORD_ENTRY) | half_at(WORD_ENTRY + 1u) << 16;
    f.p = half_at(PAD_ENTRY);
    f.track = f.w & 15u;
    f.rat = f.w >> 4 & 127u;
    f.sag = f.w >> 11 & 127u;
    f.tone = f.w >> 18 & 127u;
    f.drive = f.w >> 25;
    f.step = f.p >> 7 & 1u;
    f.cors = f.p >> 8;
    CHECK((f.p & 127u) == rattle_frame_check(f.w, f.p >> 7));
    CHECK(f.w == rattle_frame_last[0] && f.p == rattle_frame_last[1]);
    return f;
}

static void follow_cases(void)
{
    RattleSettings s, d;
    Frame f;
    u32 t, w, p, seen;
    memory_bytes = calloc(1, MEM_BYTES);
    for (t = 0; t < MEM_BYTES; t++)
        memory_bytes[t] = (u8)(t * 13u + (t >> 7));
    rattle_defaults(&d, 0);
    rt_fw_kit_table_lit = KITS;
    rt_fw_sound_pool_lit = POOL;

    /* the update's encoding: W and P fields, CORS = (CAB 25 + OUT + 18) 2 + ROUT, settings without RATTLE_ON as the initial values
     * with RAT 0; an all-zero W and P never pass the check */
    s = custom(90, 100, -7);
    s.tone = 20;
    s.sag = 127;
    s.cab = 2;
    s.rout = 1;
    rattle_frame_encode(&w, &p, 9, 1, &s);
    CHECK(w == (90u << 25 | 20u << 18 | 127u << 11 | 100u << 4 | 9u));
    CHECK(p >> 8 == (2u * 25u + 11u) * 2u + 1u && (p >> 7 & 1u) == 1u &&
          (p & 127u) == rattle_frame_check(w, p >> 7));
    s.flags = 0;
    rattle_frame_encode(&w, &p, 3, 0, &s);
    CHECK(w == (40u << 25 | 64u << 18 | 20u << 11 | 0u << 4 | 3u) && p >> 8 == (25u + 18u) * 2u);
    CHECK(rattle_frame_check(0, 0) != 0);

    /* boot: nothing followed yet; a track glides to its live kit Sound's values when they differ from what its DSP has (no values:
     * the initial values, RAT 0, as the DSP starts); with nothing pending the frames refresh the tracks in turn */
    s = custom(70, 50, 0);
    rattle_sound_put(sound(3, 1), &s);
    s = custom(30, 20, 3);
    rattle_sound_put(sound(3, 6), &s);
    s = custom(110, 127, -3);
    rattle_sound_put(sound(5, 1), &s); /* the next pattern's kit */
    live_kit = 3;
    rattle_tick();
    CHECK(rattle_stats.glides == 2 && rattle_settings[1].rat == 50 &&
          rattle_settings[6].drive == 30);
    CHECK(!(rattle_settings[0].flags & RATTLE_ON));
    f = frame();
    CHECK(f.track == 1 && !f.step && f.rat == 50 && f.drive == 70);
    f = frame();
    CHECK(f.track == 6 && !f.step);
    rattle_tick();
    CHECK(rattle_stats.glides == 2); /* nothing changed */
    for (t = 0; t < 16; t++) {
        f = frame();
        CHECK(f.track == t && !f.step); /* the refresh, every track in turn */
    }
    CHECK(rattle_stats.refreshes == 16 && f.rat == 0 && f.cors == (25u + 18u) * 2u);

    /* a queued pattern switch: the live kit moves to kit 5, and a track without a trig keeps the values it has */
    live_kit = 5;
    rattle_tick();
    CHECK(rattle_settings[1].rat == 50 && rattle_stats.glides == 2);
    /* the trig on track 1 copies kit 5's Sound: a step with its values, ahead of the refresh */
    rattle_mirror_copy(sound(5, 1), 1);
    CHECK(rattle_stats.copies == 1 && rattle_stats.steps == 1);
    f = frame();
    CHECK(f.track == 1 && f.step && f.drive == 110 && f.rat == 127 && f.cors == (25u + 15u) * 2u);
    rattle_tick();
    CHECK(rattle_settings[1].rat == 127 &&
          rattle_stats.glides == 2); /* the track follows kit 5's Sound now */
    /* two copies in one block reach the frame over two blocks, steps before a pending glide */
    s = custom(12, 34, 0);
    rattle_sound_put(sound(3, 6),
                     &s); /* the Sound track 6 follows (kit 3) changes: a glide at the next pass */
    rattle_tick();
    rattle_mirror_copy(sound(5, 2), 2);
    rattle_mirror_copy(sound(5, 3), 3);
    f = frame();
    CHECK(f.track == 2 && f.step);
    f = frame();
    CHECK(f.track == 3 && f.step);
    f = frame();
    CHECK(f.track == 6 && !f.step && f.drive == 12 && f.rat == 34);
    /* the due client: a note trig after a glide steps the track; another note without a glide since does nothing */
    rattle_due(6, 0, 1);
    CHECK(rattle_stats.due_steps == 0); /* a trigless lock: step 4f */
    rattle_due(6, 0, 2);
    CHECK(rattle_stats.due_steps == 1);
    f = frame();
    CHECK(f.track == 6 && f.step && f.rat == 34);
    rattle_due(6, 0, 2);
    CHECK(rattle_stats.due_steps == 1);
    seen = rattle_stats.refreshes;
    f = frame();
    CHECK(rattle_stats.refreshes == seen + 1); /* nothing pending */

    /* an edit through the views after a pattern selection, before the track's next trig: the live kit's Sound (kit 5) is not the one
     * track 6 plays (kit 3's, custom(12, 34, 0)). As stock writes only the turned parameter into the mirror, the track takes the
     * control the edit changed on top of what it plays and glides at once; kit 5's other values wait for the trig */
    s = custom(100, 50, -5);
    rattle_sound_put(sound(5, 6), &s);
    s.rat = 99; /* RAT turned */
    CHECK(rattle_edit(6, &s) && rattle_stats.edits == 1);
    CHECK(!rattle_edit(6, &s)); /* unchanged */
    f = frame();
    CHECK(f.track == 6 && !f.step && f.drive == 12 && f.rat == 99 && f.cors == (25u + 18u) * 2u);
    CHECK(values_of(sound(5, 6)).rat == 99 && values_of(sound(5, 6)).drive == 100 &&
          values_of(sound(3, 6)).rat == 34);
    /* the pass keeps it: kit 3's Sound did not change */
    rattle_tick();
    CHECK(rattle_settings[6].rat == 99 && rattle_settings[6].drive == 12);
    /* a second edit there: again only the turned control */
    s.out = 4;
    CHECK(rattle_edit(6, &s));
    CHECK(rattle_settings[6].out == 4 && rattle_settings[6].drive == 12 &&
          rattle_settings[6].rat == 99);
    /* the Sound it follows (kit 3's) is loaded over: it glides to that Sound's values, as before */
    s = custom(22, 44, 0);
    rattle_sound_put(sound(3, 6), &s);
    rattle_tick();
    f = frame();
    CHECK(f.track == 6 && !f.step && f.drive == 22 && f.rat == 44);
    /* the trig copies kit 5's Sound whole: a step */
    rattle_mirror_copy(sound(5, 6), 6);
    f = frame();
    CHECK(f.track == 6 && f.step && f.drive == 100 && f.rat == 99 && f.cors == (25u + 22u) * 2u);
    /* an edit of the Sound the track plays, as it was: the track takes it whole */
    s = values_of(sound(5, 6));
    s.drive = 60;
    CHECK(rattle_edit(6, &s));
    f = frame();
    CHECK(f.track == 6 && !f.step && f.drive == 60 && f.rat == 99);
    rattle_tick();
    CHECK(rattle_settings[6].drive == 60);
    /* the Sound it follows is loaded over (a stock load, a paste, a reload): it glides at the next pass */
    rattle_values_replace(sound(5, 6), 0);
    rattle_tick();
    f = frame();
    CHECK(f.track == 6 && !f.step && f.rat == 0 && !(rattle_settings[6].flags & RATTLE_ON));
    /* a track without values (track 7 follows kit 3's Sound, none) and an edit of kit 5's (none) after the selection: the initial
     * values with the turned RAT */
    s = values_of(sound(5, 7));
    CHECK(!(s.flags & RATTLE_ON) && !(rattle_settings[7].flags & RATTLE_ON));
    s.rat = 20;
    CHECK(rattle_edit(7, &s));
    CHECK(rattle_settings[7].flags & RATTLE_ON);
    CHECK(rattle_settings[7].drive == d.drive && rattle_settings[7].tone == d.tone &&
          rattle_settings[7].rat == 20);
    f = frame();
    CHECK(f.track == 7 && !f.step && f.rat == 20 && f.drive == d.drive);
    CHECK(rattle_scene_value(7, RATTLE_CELL_RAT) == 20);
    CHECK(rattle_scene_value(7, RATTLE_CELL_ROUT) < 0);
    rattle_scene_apply(7, (s8[8]){100, -12, 4, 1, -127, 1, 0, 33});
    f = frame();
    CHECK(f.track == 7 && f.rat == 53 && f.drive == 127 && f.tone == 52 && f.sag == 24);
    CHECK(f.cors == 50 && rattle_settings[7].rat == 20 &&
          rattle_scene_value(7, RATTLE_CELL_DRIVE) == 40);
    rattle_scene_apply(7, (s8[8]){0});
    f = frame();
    CHECK(f.track == 7 && f.rat == 20 && f.drive == 40 && f.cors == (25u + 18u) * 2u);
    printf("ok\n");
}

/* ---- lock.c (step 4f): the lane codes, the event's locks, the lane writers, RTLK and the rebuild, the snapshot, the due client ---- */

#define LANES_A 0x42b00000u /* a pattern's lock lanes (pattern + 0x17e50) */
#define LANES_B 0x42b08000u /* a second pattern's, the one a record loads into */
#define RECORD 0x42b10000u  /* a pattern record (its lock entries at + 0x10a04) */
#define ID_TABLE                                                                                   \
    0x42b30000u /* the save id tables: index i's entry's low byte is 0x40 + i (the FX track's 0x80 + i) */
#define ID_TABLE_FX 0x42b30200u
#define EVENT 0x42b40000u /* a stock due event, and its lock list */
#define EVENT_LIST 0x42b40100u
#define SNAP_RESULT 0x42b50000u
#define SNAP_SOUND 0x42b50100u

static void lanes_clear(u32 lanes)
{
    u32 i, s;
    for (i = 0; i < 80; i++) {
        u8 *h = at(lanes + i * 0x102u);
        h[0] = h[1] = 0xff;
        for (s = 0; s < 128; s++)
            h[2 + 2 * s] = h[3 + 2 * s] = 0xff;
    }
    memset(at(lanes + 0x50a0), 0xff, 16 * 71);
    memset(at(lanes + 0x5510), 0, 16 * 128);
}

/* as the stock set-lock routine writes a value: the lane of (track, index), else the first free one; the count of the step */
static void plant(u32 lanes, u32 track, u32 index, u32 step, int value)
{
    u8 *map = at(lanes + 0x50a0 + track * 71 + index), *h;
    u32 lane = map[0];
    if (lane == 0xff) {
        for (lane = 0; lane < 80 && at(lanes + lane * 0x102u)[0] != 0xff; lane++)
            ;
        CHECK(lane < 80);
        h = at(lanes + lane * 0x102u);
        h[0] = (u8)index;
        h[1] = (u8)track;
        map[0] = (u8)lane;
    }
    h = at(lanes + lane * 0x102u);
    if ((h[2 + 2 * step] & 0x80) && value >= 0)
        ++at(lanes + 0x5510 + track * 128 + step)[0];
    h[2 + 2 * step] = (u8)(value >> 8);
    h[3 + 2 * step] = (u8)value;
}

static int value_at(u32 lanes, u32 lane, u32 step)
{
    const u8 *h = at(lanes + lane * 0x102u + 2 + 2 * step);
    return (int)(int16_t)(u16)(h[0] << 8 | h[1]);
}

static RattleLocks locks_of(u32 mask, int drive, int tone, int sag, int cab, int out, int rout,
                            int rat)
{
    RattleLocks l;
    memset(&l, 0, sizeof l);
    l.mask = (u8)mask;
    l.v[RATTLE_CELL_DRIVE] = (u8)drive;
    l.v[RATTLE_CELL_TONE] = (u8)tone;
    l.v[RATTLE_CELL_SAG] = (u8)sag;
    l.v[RATTLE_CELL_CAB] = (u8)cab;
    l.v[RATTLE_CELL_OUT] = (u8)(s8)out;
    l.v[RATTLE_CELL_ROUT] = (u8)rout;
    l.v[RATTLE_CELL_RAT] = (u8)rat;
    return l;
}

#define M(c) (1u << RATTLE_CELL_##c)

static void lock_cases(void)
{
    u32 lane, n, i, s, seen;
    int code, codes = 0;
    RattleLocks l, back;
    RattleSettings v;
    u8 payload[12000];
    Frame f;
    memory_bytes = calloc(1, MEM_BYTES);
    for (i = 0; i < MEM_BYTES; i++)
        memory_bytes[i] = (u8)(i * 7u + (i >> 11));
    rt_fw_kit_table_lit = KITS;
    rt_fw_sound_pool_lit = POOL;
    rt_fw_lane_ids_lit = ID_TABLE;
    rt_fw_lane_ids_fx_lit = ID_TABLE_FX;
    for (i = 0; i < 0x47; i++) {
        at(ID_TABLE + 4 * i)[3] = (u8)(0x40 + i);
        at(ID_TABLE_FX + 4 * i)[3] = (u8)(0x80 + i);
    }

    /* the lanes, their indices and cells */
    /* RTLK's CRC-16 (CCITT, init 0xffff): the standard check value, and the byte fold against the bitwise form */
    CHECK(rl_crc16((const u8 *)"123456789", 9) == 0x29b1);
    {
        u8 b[64];
        u32 crc = 0xffffu, j, k;
        for (j = 0; j < sizeof b; j++)
            b[j] = (u8)(j * 37u + 11u);
        for (j = 0; j < sizeof b; j++) {
            crc ^= (u32)b[j] << 8;
            for (k = 0; k < 8; k++)
                crc = ((crc << 1) ^ ((crc & 0x8000u) ? 0x1021u : 0u)) & 0xffffu;
        }
        CHECK(rl_crc16(b, sizeof b) == crc);
    }
    CHECK(rattle_lane_index(0) == 0 && rattle_lane_index(1) == 69 && rattle_lane_index(2) == 70);
    CHECK(rattle_lane_of_index(0) == 0 && rattle_lane_of_index(69) == 1 &&
          rattle_lane_of_index(70) == 2 && rattle_lane_of_index(67) == -1);
    CHECK(rattle_lane_cells(0) == (M(RAT) | M(DRIVE)) &&
          rattle_lane_cells(1) == (M(TONE) | M(SAG)) &&
          rattle_lane_cells(2) == (M(CAB) | M(OUT) | M(ROUT)));

    /* the codes: every combination of lane 2's fields and a sweep of lanes 0 and 1 round-trip; no code has a zero low byte or is
     * negative; nothing locked is no code */
    for (lane = 0; lane < 3; lane++) {
        l = locks_of(0, 0, 0, 0, 0, 0, 0, 0);
        CHECK(rattle_lock_code(lane, &l) == -1);
    }
    for (i = 0; i < 4 * 26 * 3; i++) {
        u32 cab = i / 78, out = i / 3 % 26, rout = i % 3;
        l = locks_of((cab ? M(CAB) : 0) | (out ? M(OUT) : 0) | (rout ? M(ROUT) : 0), 0, 0, 0,
                     (int)cab - 1, (int)out - 19, (int)rout - 1, 0);
        code = rattle_lock_code(2, &l);
        CHECK((code < 0) == (i == 0));
        if (code < 0)
            continue;
        CHECK((code & 0xff) && code <= 0x7fff);
        memset(&back, 0, sizeof back);
        CHECK(rattle_lock_decode(2, code, &back) && back.mask == l.mask);
        for (s = 0; s < RATTLE_CONTROLS; s++)
            if (l.mask >> s & 1u)
                CHECK(back.v[s] == l.v[s]);
        ++codes;
    }
    for (lane = 0; lane < 2; lane++)
        for (i = 0; i < 129; i++)
            for (s = 0; s < 129; s += (i % 7) + 1) {
                u32 hi = lane ? RATTLE_CELL_TONE : RATTLE_CELL_RAT,
                    lo = lane ? RATTLE_CELL_SAG : RATTLE_CELL_DRIVE;
                memset(&l, 0, sizeof l);
                l.mask = (u8)((i ? 1u << hi : 0) | (s ? 1u << lo : 0));
                l.v[hi] = (u8)(i - 1);
                l.v[lo] = (u8)(s - 1);
                code = rattle_lock_code(lane, &l);
                CHECK((code < 0) == (!i && !s));
                if (code < 0)
                    continue;
                CHECK((code & 0xff) && code <= 0x41ff);
                memset(&back, 0, sizeof back);
                CHECK(rattle_lock_decode(lane, code, &back) && back.mask == l.mask);
                CHECK(!(l.mask >> hi & 1u) || back.v[hi] == l.v[hi]);
                CHECK(!(l.mask >> lo & 1u) || back.v[lo] == l.v[lo]);
                ++codes;
            }
    CHECK(codes > 4000);
    /* refused: a stock value (low byte 0), past the lane's range, negative or none; a decode merges into what it is given */
    memset(&back, 0, sizeof back);
    CHECK(!rattle_lock_decode(0, 0x4000, &back) && !rattle_lock_decode(0, 0x7fff, &back) &&
          !rattle_lock_decode(2, 0x0200, &back) && !rattle_lock_decode(1, -1, &back) &&
          !rattle_lock_decode(1, 0, &back) && !rattle_lock_decode(3, 0x101, &back) && !back.mask);
    l = locks_of(M(RAT), 0, 0, 0, 0, 0, 0, 100);
    CHECK(rattle_lock_decode(0, rattle_lock_code(0, &l), &back));
    l = locks_of(M(TONE), 0, 9, 0, 0, 0, 0, 0);
    CHECK(rattle_lock_decode(1, rattle_lock_code(1, &l), &back));
    CHECK(back.mask == (M(RAT) | M(TONE)) && back.v[RATTLE_CELL_RAT] == 100 &&
          back.v[RATTLE_CELL_TONE] == 9);
    /* applied over settings: a track without values plays the initial ones with the lock, RATTLE_ON */
    rattle_defaults(&v, 4);
    v.flags = 0;
    v.rat = 0;
    rattle_lock_apply(&v, &back);
    CHECK(v.flags == RATTLE_ON && v.rat == 100 && v.tone == 9 && v.drive == 40 && v.pattern == 4);

    /* the event's locks: entries of 0, 69 and 70 among stock ones (OVER 67), a stock value of index 0 ignored */
    memset(at(EVENT), 0, 0x400);
    at(EVENT + 0x54)[0] = EVENT_LIST >> 24;
    at(EVENT + 0x55)[0] = (u8)(EVENT_LIST >> 16);
    at(EVENT + 0x56)[0] = (u8)(EVENT_LIST >> 8);
    at(EVENT + 0x57)[0] = (u8)EVENT_LIST;
    {
        int entries[4][2];
        l = locks_of(M(RAT) | M(DRIVE), 90, 0, 0, 0, 0, 0, 100);
        entries[0][0] = 67, entries[0][1] = 0x7f00;
        entries[1][0] = 0, entries[1][1] = rattle_lock_code(0, &l);
        l = locks_of(M(CAB) | M(OUT), 0, 0, 0, 2, -6, 0, 0);
        entries[2][0] = 70, entries[2][1] = rattle_lock_code(2, &l);
        entries[3][0] = 69, entries[3][1] = 0x2a00; /* not a code */
        at(EVENT_LIST + 11)[0] = 4;
        for (i = 0; i < 4; i++) {
            u8 *e = at(EVENT_LIST + 0x14 + 8 * i);
            e[1] = (u8)entries[i][0];
            e[2] = (u8)(entries[i][1] >> 8);
            e[3] = (u8)entries[i][1];
        }
    }
    rattle_event_locks(EVENT, &l);
    CHECK(l.mask == (M(RAT) | M(DRIVE) | M(CAB) | M(OUT)) && l.v[RATTLE_CELL_RAT] == 100 &&
          l.v[RATTLE_CELL_DRIVE] == 90 && l.v[RATTLE_CELL_CAB] == 2 &&
          (s8)l.v[RATTLE_CELL_OUT] == -6);
    rattle_event_locks(0, &l);
    CHECK(!l.mask);

    /* a pattern's lanes: a stock OVER lane on track 0, RATTLE's lanes 0 (3 steps) and 69 (100 steps: dense) of track 1, lane 70 of
     * track 2 and an FX track lane (16); a lane of index 0 on track 3 with a stock value stays the stock's */
    lanes_clear(LANES_A);
    plant(LANES_A, 0, 67, 4, 0x7f00);
    l = locks_of(M(RAT), 0, 0, 0, 0, 0, 0, 100);
    plant(LANES_A, 1, 0, 4, rattle_lock_code(0, &l));
    l = locks_of(M(RAT) | M(DRIVE), 3, 0, 0, 0, 0, 0, 0);
    plant(LANES_A, 1, 0, 9, rattle_lock_code(0, &l));
    l = locks_of(M(DRIVE), 127, 0, 0, 0, 0, 0, 0);
    plant(LANES_A, 1, 0, 127, rattle_lock_code(0, &l));
    for (s = 0; s < 100; s++) {
        l = locks_of(M(TONE) | M(SAG), 0, (int)s, 127 - (int)s, 0, 0, 0, 0);
        plant(LANES_A, 1, 69, s, rattle_lock_code(1, &l));
    }
    l = locks_of(M(ROUT), 0, 0, 0, 0, 0, 1, 0);
    plant(LANES_A, 2, 70, 0, rattle_lock_code(2, &l));
    plant(LANES_A, 3, 0, 1, 0x0500);
    {
        u8 *h = at(LANES_A + 6 * 0x102u); /* the FX track's lane of index 0 */
        CHECK(h[0] == 0xff);
        h[0] = 0;
        h[1] = 16;
        h[2] = 0x12;
        h[3] = 0x34;
    }
    rattle_step_locks(LANES_A, 1, 9, &l);
    CHECK(l.mask == (M(RAT) | M(DRIVE) | M(TONE) | M(SAG)) && l.v[RATTLE_CELL_DRIVE] == 3 &&
          l.v[RATTLE_CELL_TONE] == 9 && l.v[RATTLE_CELL_SAG] == 118);
    rattle_step_locks(LANES_A, 3, 1, &l);
    CHECK(!l.mask);

    /* the all-lanes writer: RATTLE's lanes as unused entries with their payloads left alone, every other lane as stock writes it */
    {
        u32 dest = RECORD + 0x10a04;
        u8 before[80 * 0x102];
        for (i = 0; i < 80 * 0x102u; i++)
            at(dest)[i] = (u8)(i * 5 + 1);
        memcpy(before, at(dest), sizeof before);
        CHECK(rattle_lanes_write(dest, LANES_A) == 1);
        for (i = 0; i < 80; i++) {
            const u8 *h = at(LANES_A + i * 0x102u), *e = at(dest + i * 0x102u);
            int rattle =
                (h[0] == 0 && h[1] == 1) || (h[0] == 69 && h[1] == 1) || (h[0] == 70 && h[1] == 2);
            if (h[0] == 0xff || rattle) {
                CHECK(e[0] == 0xff && e[1] == 0xff && !memcmp(e + 2, before + i * 0x102u + 2, 256));
            } else {
                CHECK(e[0] == (h[1] == 16 ? 0x80 : 0x40) + h[0] && e[1] == h[1] &&
                      !memcmp(e + 2, h + 2, 256));
            }
        }
        /* the one-lane writer: a RATTLE lane is RATTLE's; OVER's and the stock lane of index 0 go to the stock body */
        at(dest + 1 * 0x102u)[0] = 0x11;
        CHECK(rattle_lanes_write_one(dest, LANES_A, 0, 1) == 1 && at(dest + 1 * 0x102u)[0] == 0xff);
        CHECK(!rattle_lanes_write_one(dest, LANES_A, 67, 0) &&
              !rattle_lanes_write_one(dest, LANES_A, 0, 3) &&
              !rattle_lanes_write_one(dest, LANES_A, 0, 9) &&
              !rattle_lanes_write_one(dest, LANES_A, 69, 5));
        CHECK(rattle_lock_info[10] == 1 && stub_dirty == 0); /* no working-copy record here */
    }

    /* RTLK: lane 0 sparse (3 locks: 1 + 1 + 1 + 3 x 3 bytes), lane 69 dense (2 + 240), lane 70 sparse (1 lock); the CRC */
    n = rattle_lock_encode(LANES_A, payload, sizeof payload);
    CHECK(n == 2 + (3 + 9) + (2 + 240) + (3 + 3) + 2);
    CHECK(payload[0] == 1 && payload[1] == 3);
    CHECK(payload[2] == 1 && payload[3] == (1 | 0 << 4) && payload[4] == 3);
    CHECK(payload[14] == 2 && payload[15] == (1 | 1 << 4 | 0x80));
    CHECK(payload[2 + 12 + 242] == 3 && payload[2 + 12 + 242 + 1] == (2 | 2 << 4) &&
          payload[2 + 12 + 242 + 2] == 1);
    /* the entry for the track keyboard: its tag and length */
    {
        const u8 *e;
        u32 m = rattle_lock_entry(LANES_A - 0x17e50, 1, &e);
        CHECK(m == n + 6 && !memcmp(e, "RTLK", 4) && (u32)(e[4] << 8 | e[5]) == n &&
              !memcmp(e + 6, payload, n));
        CHECK(rattle_lock_info[0] == 1 && rattle_lock_info[1] == 3);
    }
    /* the rebuild: a record whose entries of RATTLE's lanes are unused, into lanes as the stock loader leaves them (the stock lanes
     * at their positions, the others free) */
    lanes_clear(LANES_B);
    memcpy(at(LANES_B), at(LANES_A), 0x102); /* OVER's lane 0 */
    at(LANES_B + 0x50a0 + 0 * 71 + 67)[0] = 0;
    at(LANES_B + 0x5510 + 0 * 128 + 4)[0] = 1;
    memcpy(at(LANES_B + 4 * 0x102u), at(LANES_A + 4 * 0x102u),
           0x102); /* track 3's stock lane of 0 */
    at(LANES_B + 0x50a0 + 3 * 71 + 0)[0] = 4;
    at(LANES_B + 0x5510 + 3 * 128 + 1)[0] = 1;
    CHECK(rattle_lock_rebuild(LANES_B, RECORD, payload, n) == 3);
    for (i = 0; i < 80; i++)
        CHECK(!memcmp(at(LANES_B + i * 0x102u), at(LANES_A + i * 0x102u), 0x102) || i == 6);
    CHECK(!memcmp(at(LANES_B + 0x50a0), at(LANES_A + 0x50a0), 16 * 71));
    CHECK(!memcmp(at(LANES_B + 0x5510), at(LANES_A + 0x5510), 16 * 128));
    /* refused: a broken CRC or version; a lane whose record entry a stock save reused is dropped, a lane whose position RAM uses
     * moves to the first free one, a track that has the lane already keeps it */
    seen = rattle_lock_info[12];
    payload[5] ^= 1;
    CHECK(rattle_lock_rebuild(LANES_B, RECORD, payload, n) == 0 &&
          rattle_lock_info[12] == seen + 1);
    payload[5] ^= 1;
    lanes_clear(LANES_B);
    at(RECORD + 0x10a04 + 1 * 0x102u)[0] = 0x21; /* lane 0 of track 1's entry: a stock lane now */
    at(LANES_B + 2 * 0x102u)[0] = 33;            /* RAM's lane 2 taken */
    at(LANES_B + 2 * 0x102u)[1] = 7;
    seen = rattle_lock_info[4];
    CHECK(rattle_lock_rebuild(LANES_B, RECORD, payload, n) == 2 && rattle_lock_info[4] == seen + 1);
    CHECK(at(LANES_B + 0x50a0 + 1 * 71 + 0)[0] == 0xff &&
          at(LANES_B + 0x50a0 + 1 * 71 + 69)[0] == 0 && at(LANES_B + 0x50a0 + 2 * 71 + 70)[0] == 3);
    CHECK(!memcmp(at(LANES_B + 0 * 0x102u), at(LANES_A + 2 * 0x102u), 0x102));
    CHECK(rattle_lock_rebuild(LANES_B, RECORD, payload, n) == 0); /* both lanes there already */
    at(RECORD + 0x10a04 + 1 * 0x102u)[0] = 0xff;
    /* the load through the track keyboard's entry reader */
    lanes_clear(LANES_B);
    {
        u8 entry[12000];
        memcpy(entry, payload, n);
        stub_entry = entry;
        stub_entry_bytes = n;
        rattle_lock_load(LANES_B - 0x17e50, RECORD, 1);
        CHECK(rattle_lock_info[2] == 1);
        rattle_lock_load(LANES_B - 0x17e50, RECORD, 0); /* a failed load: nothing */
        CHECK(rattle_lock_info[2] == 1);
        stub_entry = 0;
    }
    CHECK(at(LANES_B + 0x50a0 + 1 * 71 + 0)[0] == 1 &&
          value_at(LANES_B, 1, 4) == value_at(LANES_A, 1, 4));

    /* A sparse entry can repeat a step. The last valid code wins without
     * increasing the existing count more than once. */
    {
        u8 repeated[] = {1, 1, 0, 0, 3, 9, 0, 1, 9, 0, 2, 9, 1, 0, 0, 0};
        rl_wr16(repeated + sizeof repeated - 2, rl_crc16(repeated, sizeof repeated - 2));
        lanes_clear(LANES_B);
        memset(at(RECORD + RL_RECORD_LOCKS), 0xff, 2);
        at(LANES_B + RL_COUNTS + 9)[0] = 2;
        CHECK(rattle_lock_rebuild(LANES_B, RECORD, repeated, sizeof repeated) == 1);
        CHECK(value_at(LANES_B, 0, 9) == 2 && at(LANES_B + RL_COUNTS + 9)[0] == 3);
    }

    /* capacity: 48 dense lanes (every RATTLE lane of 16 tracks, every step locked) fit the entry, and each lane takes no more than
     * the 256 bytes its unused entry gives the stream; with 79 locks a lane is sparse, with 80 dense */
    lanes_clear(LANES_A);
    for (i = 0; i < 16; i++)
        for (lane = 0; lane < 3; lane++)
            for (s = 0; s < 128; s++) {
                l = locks_of(rattle_lane_cells(lane), (int)s, (int)s, 127 - (int)s, (int)(s % 3),
                             (int)(s % 25) - 18, (int)(s & 1), (int)(127 - s));
                plant(LANES_A, i, rattle_lane_index(lane), s, rattle_lock_code(lane, &l));
            }
    {
        const u8 *e;
        u32 m = rattle_lock_entry(LANES_A - 0x17e50, 1, &e);
        CHECK(m == 6 + 2 + 48 * 242 + 2 && m <= 6 + 48 * 256u);
        CHECK(rattle_lock_encode(LANES_A, payload, m - 7) == 0); /* no room: no entry */
        n = rattle_lock_encode(LANES_A, payload, sizeof payload);
        CHECK(rattle_lanes_write(RECORD + 0x10a04,
                                 LANES_A)); /* the save: every lane an unused entry */
        lanes_clear(LANES_B);
        CHECK(rattle_lock_rebuild(LANES_B, RECORD, payload, n) == 48);
        CHECK(!memcmp(at(LANES_B), at(LANES_A), 80 * 0x102) &&
              !memcmp(at(LANES_B + 0x5510), at(LANES_A + 0x5510), 16 * 128));
    }
    lanes_clear(LANES_A);
    for (s = 0; s < 79; s++)
        plant(LANES_A, 0, 0, s, 0x101);
    n = rattle_lock_encode(LANES_A, payload, sizeof payload);
    CHECK(n == 2 + 3 + 3 * 79 + 2 && !(payload[3] & 0x80));
    plant(LANES_A, 0, 0, 79, 0x101);
    n = rattle_lock_encode(LANES_A, payload, sizeof payload);
    CHECK(n == 2 + 2 + 240 + 2 && (payload[3] & 0x80));

    /* the 80-lane limit is the stock set-lock routine's: a pattern whose 80 lanes are taken has no free one for RATTLE */
    lanes_clear(LANES_A);
    for (i = 0; i < 80; i++)
        plant(LANES_A, i / 5, 25 + i % 5, 0, 0x1000);
    for (i = 0; i < 80 && !free_lane(LANES_A, i); i++)
        ;
    CHECK(i == 80);

    /* the preset save of a held trig: the snapshot copied the track's Sound (its RATTLE values RAT 30, DRIVE 50) and wrote the step's
     * locks into its parameters, RAT 100 in 0, TONE 9 in 69, OVER in 67; the Sound gets back its 0 and 69 and the locked values */
    {
        RattleSettings src = custom(50, 30, 0);
        u32 from = sound(2, 4);
        rattle_sound_put(from, &src);
        at(from + 0x14)[0] = 0, at(from + 0x15)[0] = 0;
        at(from + 0x14 + 2 * 69)[0] = 0x40, at(from + 0x14 + 2 * 69 + 1)[0] = 0;
        stock_copy(SNAP_SOUND, from, 0x450);
        l = locks_of(M(RAT), 0, 0, 0, 0, 0, 0, 100);
        code = rattle_lock_code(0, &l);
        at(SNAP_SOUND + 0x14)[0] = (u8)(code >> 8), at(SNAP_SOUND + 0x15)[0] = (u8)code;
        l = locks_of(M(TONE), 0, 9, 0, 0, 0, 0, 0);
        code = rattle_lock_code(1, &l);
        at(SNAP_SOUND + 0x14 + 138)[0] = (u8)(code >> 8), at(SNAP_SOUND + 0x14 + 139)[0] = (u8)code;
        at(SNAP_SOUND + 0x14 + 134)[0] = 0x7f; /* OVER */
        at(SNAP_RESULT)[0] = SNAP_SOUND >> 24, at(SNAP_RESULT + 1)[0] = (u8)(SNAP_SOUND >> 16);
        at(SNAP_RESULT + 2)[0] = (u8)(SNAP_SOUND >> 8), at(SNAP_RESULT + 3)[0] = (u8)SNAP_SOUND;
        rattle_lock_snapshot(SNAP_RESULT, 0, 4, 0);
        CHECK(!at(SNAP_SOUND + 0x14)[0] && !at(SNAP_SOUND + 0x15)[0] &&
              at(SNAP_SOUND + 0x14 + 138)[0] == 0x40 && !at(SNAP_SOUND + 0x14 + 139)[0] &&
              at(SNAP_SOUND + 0x14 + 134)[0] == 0x7f);
        v = values_of(SNAP_SOUND);
        CHECK(v.flags == RATTLE_ON && v.rat == 100 && v.tone == 9 && v.drive == 50 &&
              rattle_lock_info[9] == 1);
        /* the Sound writer saves them: the record's payload */
        {
            u8 p[14], w[8];
            memset(at(CREC + 0x1c), 0, 0xb4);
            rattle_sound_saved(CREC, SNAP_SOUND, 1);
            gather(CREC, p);
            CHECK(rattle_payload_decode(w, p) && w[6] == 100 && w[1] == 9 && w[0] == 50);
        }
    }

    /* the due client: track 9 follows a Sound with DRIVE 40, RAT 20. A note with a RAT lock plays RAT 100 (a step, in the next frame);
     * the next note without locks restores RAT 20; a trigless lock of DRIVE holds over what plays until the next note */
    {
        RattleSettings b = custom(40, 20, 0);
        rattle_sound_put(sound(7, 9), &b);
        rattle_mirror_copy(sound(7, 9), 9);
        f = frame();
        CHECK(f.track == 9 && f.step && f.rat == 20);
        memset(at(EVENT_LIST), 0, 0x100);
        l = locks_of(M(RAT), 0, 0, 0, 0, 0, 0, 100);
        code = rattle_lock_code(0, &l);
        at(EVENT_LIST + 11)[0] = 1;
        at(EVENT_LIST + 0x14 + 2)[0] = (u8)(code >> 8), at(EVENT_LIST + 0x14 + 3)[0] = (u8)code;
        seen = rattle_lock_info[8];
        rattle_due(9, EVENT, 2);
        CHECK(rattle_settings[9].rat == 100 && rattle_locked[9] == M(RAT) &&
              rattle_lock_info[8] == seen + 1);
        f = frame();
        CHECK(f.track == 9 && f.step && f.rat == 100 && f.drive == 40);
        rattle_due(9, EVENT, 2); /* the same locks again: nothing to send */
        seen = rattle_stats.refreshes;
        f = frame();
        CHECK(rattle_stats.refreshes == seen + 1);
        rattle_due(9, 0, 2); /* a note without locks */
        f = frame();
        CHECK(f.track == 9 && f.step && f.rat == 20 && !rattle_locked[9]);
        l = locks_of(M(DRIVE), 99, 0, 0, 0, 0, 0, 0);
        code = rattle_lock_code(0, &l);
        at(EVENT_LIST + 0x14 + 2)[0] = (u8)(code >> 8), at(EVENT_LIST + 0x14 + 3)[0] = (u8)code;
        rattle_due(9, EVENT, 1); /* a trigless lock */
        f = frame();
        CHECK(f.track == 9 && f.step && f.drive == 99 && f.rat == 20);
        rattle_due(9, 0, 1); /* a trigless event without RATTLE locks changes nothing */
        CHECK(rattle_settings[9].drive == 99);
        rattle_due(9, 0, 2);
        f = frame();
        CHECK(f.track == 9 && f.step && f.drive == 40);
        /* an edit while a lock plays: the turned control goes over it, the locked one stays until the next note */
        at(EVENT_LIST + 11)[0] = 2;
        l = locks_of(M(RAT), 0, 0, 0, 0, 0, 0, 100);
        code = rattle_lock_code(0, &l);
        at(EVENT_LIST + 0x14 + 2)[0] = (u8)(code >> 8), at(EVENT_LIST + 0x14 + 3)[0] = (u8)code;
        l = locks_of(M(TONE), 0, 5, 0, 0, 0, 0, 0);
        code = rattle_lock_code(1, &l);
        at(EVENT_LIST + 0x1c + 1)[0] = 69;
        at(EVENT_LIST + 0x1c + 2)[0] = (u8)(code >> 8), at(EVENT_LIST + 0x1c + 3)[0] = (u8)code;
        live_kit = 7;
        rattle_tick();
        rattle_due(9, EVENT, 2);
        CHECK(rattle_settings[9].rat == 100 && rattle_settings[9].tone == 5);
        b.tone = 30;
        CHECK(rattle_edit(9, &b));
        CHECK(rattle_settings[9].tone == 30 && rattle_settings[9].rat == 100);
        rattle_due(9, 0, 2);
        CHECK(rattle_settings[9].tone == 30 && rattle_settings[9].rat == 20);
    }

    /* a sound lock: at the trig the firmware copies the pool Sound into the mirror (FUN_4002d438 with the event's +0x40, finding 385),
     * so the track plays the pool Sound's values, the trig's RATTLE lock over them; the next plain trig copies the kit Sound back */
    {
        RattleSettings p = custom(33, 77, 0), k = custom(40, 20, 0);
        rattle_sound_put(pool(2), &p);
        rattle_sound_put(sound(7, 9), &k);
        rattle_mirror_copy(pool(2), 9);
        memset(at(EVENT_LIST), 0, 0x100);
        l = locks_of(M(TONE), 0, 12, 0, 0, 0, 0, 0);
        code = rattle_lock_code(1, &l);
        at(EVENT_LIST + 11)[0] = 1;
        at(EVENT_LIST + 0x14 + 1)[0] = 69;
        at(EVENT_LIST + 0x14 + 2)[0] = (u8)(code >> 8), at(EVENT_LIST + 0x14 + 3)[0] = (u8)code;
        rattle_due(9, EVENT, 2);
        f = frame();
        CHECK(f.track == 9 && f.step && f.drive == 33 && f.rat == 77 && f.tone == 12);
        rattle_mirror_copy(sound(7, 9), 9);
        rattle_due(9, 0, 2);
        f = frame();
        CHECK(f.track == 9 && f.step && f.drive == 40 && f.rat == 20 && f.tone != 12);
    }
    printf("ok\n");
}

/* "encode" mode: stdin lines "track step drive tone sag cab out rout rat flags", stdout "w p" in hex (the JS encoder of the rig tests
 * is compared with this one) */
static void encode_lines(void)
{
    char line[256];
    int v[10];
    while (fgets(line, sizeof line, stdin)) {
        RattleSettings s;
        u32 w, p;
        if (sscanf(line, "%d %d %d %d %d %d %d %d %d %d", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5],
                   &v[6], &v[7], &v[8], &v[9]) != 10)
            exit(3);
        memset(&s, 0, sizeof s);
        s.drive = (u8)v[2];
        s.tone = (u8)v[3];
        s.sag = (u8)v[4];
        s.cab = (u8)v[5];
        s.out = (s8)v[6];
        s.rout = (u8)v[7];
        s.rat = (u8)v[8];
        s.flags = (u8)v[9];
        rattle_frame_encode(&w, &p, (u32)v[0], (u32)v[1], &s);
        printf("%08x %04x\n", w, p);
    }
}

/* the model of the view's controls (controls.c), one stdin line each:
 *   t CELL VALUE STEPS   -> the value after the turn
 *   x CELL VALUE         -> the value's text
 *   p CELL VALUE         -> what put returns and get then reads, over the defaults
 *   c CELL               -> "LABEL LOW HIGH INITIAL KIND" (LABEL "-" for none)
 *   d PATTERN            -> the defaults: drive tone sag cab out rout rat flags pattern */
static void controls_lines(void)
{
    char line[256], text[16];
    int a, b, c;
    RattleSettings s;
    while (fgets(line, sizeof line, stdin)) {
        if (sscanf(line, "t %d %d %d", &a, &b, &c) == 3) {
            printf("%d\n", rattle_turn((u32)a, b, c));
        } else if (sscanf(line, "x %d %d", &a, &b) == 2) {
            rattle_text(text, (u32)a, b);
            printf("%s\n", text);
        } else if (sscanf(line, "p %d %d", &a, &b) == 2) {
            int put;
            rattle_defaults(&s, 0);
            put = rattle_put(&s, (u32)a, b);
            printf("%d %d\n", put, rattle_get(&s, (u32)a));
        } else if (sscanf(line, "c %d", &a) == 1) {
            const RattleControl *k = rattle_control((u32)a);
            printf("%s %d %d %d %d\n", k->label[0] ? k->label : "-", k->low, k->high, k->initial,
                   k->kind);
        } else if (sscanf(line, "d %d", &a) == 1) {
            memset(&s, 0xee, sizeof s);
            rattle_defaults(&s, (u32)a);
            printf("%d %d %d %d %d %d %d %d %d\n", s.drive, s.tone, s.sag, s.cab, s.out, s.rout,
                   s.rat, s.flags, s.pattern);
        } else {
            exit(3);
        }
    }
}

int main(int argc, char **argv)
{
    char line[256];
    if (argc < 2)
        return 2;
    if (!strcmp(argv[1], "follow")) {
        follow_cases();
        return 0;
    }
    if (!strcmp(argv[1], "encode")) {
        encode_lines();
        return 0;
    }
    if (!strcmp(argv[1], "store")) {
        store_cases();
        return 0;
    }
    if (!strcmp(argv[1], "card")) {
        card_cases();
        return 0;
    }
    if (!strcmp(argv[1], "controls")) {
        controls_lines();
        return 0;
    }
    if (!strcmp(argv[1], "lock")) {
        lock_cases();
        return 0;
    }
    while (fgets(line, sizeof line, stdin)) {
        if (!strcmp(argv[1], "exp2")) {
            float x = strtof(line, 0);
            printf("%.9g %.9g\n", (double)x, (double)rattle_exp2(x));
        } else {
            RattleSettings s;
            int v[11], j;
            u32 rec[RATTLE_REC_WORDS];
            if (sscanf(line, "%d %d %d %d %d %d %d %d %d %d %d", &v[0], &v[1], &v[2], &v[3], &v[4],
                       &v[5], &v[6], &v[7], &v[8], &v[9], &v[10]) != 11)
                return 3;
            memset(&s, 0, sizeof s);
            s.drive = (u8)v[0];
            s.tone = (u8)v[1];
            s.sag = (u8)v[2];
            s.cab = (u8)v[3];
            s.out = (s8)v[4];
            s.rout = (u8)v[5];
            s.rat = (u8)v[6];
            s.flags = (u8)v[7];
            s.pattern = (u8)v[8];
            rattle_cook(rec, &s, (u32)v[9], (u32)v[10]);
            for (j = 0; j < (int)RATTLE_REC_WORDS; j++)
                printf("%08x%c", rec[j], j + 1 < (int)RATTLE_REC_WORDS ? ' ' : '\n');
        }
    }
    return 0;
}
