/* Host tests of the CANOPY record extension and the Sound association store. */
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "../../../runtime/platform/instrument-play/src/cf/sound-assoc.h"

static uint32_t random_state = 7;
static uint32_t next(void)
{
    random_state = random_state * 1664525u + 1013904223u;
    return random_state;
}

static CpPreset base_preset(void)
{
    CpPreset p;
    memset(&p, 0, sizeof(p));
    p.bpm = CP_ARP_BPM_RESERVED;
    p.clock = CP_ARP_CLOCK;
    cp_wavetable_defaults(p.control);
    cp_fm_defaults(p.fm);
    p.control[CP_RATE] = 4;
    p.control[CP_OCTAVES] = 3;
    p.control[CP_GATE] = 50;
    return p;
}
static void same_preset(const CpPreset *a, const CpPreset *b)
{
    uint8_t x[CP_RECORD_BYTES], y[CP_RECORD_BYTES];
    assert(!cp_encode(a, x) && !cp_encode(b, y));
    assert(!memcmp(x, y, sizeof(x)));
}

static void update_record_crc(uint8_t record[SR_BYTES])
{
    uint16_t crc = 0xffff;
    for (unsigned i = 0; i < SR_LEGACY_BYTES - 2; ++i) {
        crc ^= (uint16_t)record[i] << 8;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (uint16_t)((crc << 1) ^ (crc & 0x8000 ? 0x1021 : 0));
    }
    record[SR_LEGACY_BYTES - 2] = (uint8_t)(crc >> 8);
    record[SR_LEGACY_BYTES - 1] = (uint8_t)crc;
}

static void test_record(void)
{
    static const uint16_t high[32] = {11, 3,   127, 127, 500, 127, 8,   4,   6,    100, 75,
                                      2,  0,   0,   127, 127, 4,   700, 100, 1000, 2,   2,
                                      1,  200, 127, 127, 200, 200, 100, 15,  200,  200};
    static const uint16_t fm_high[13] = {127, 3,   100, 15,  15,  100, 127,
                                         127, 100, 127, 200, 200, 200};
    CpPreset p = base_preset(), got;
    uint8_t b[SR_BYTES];
    /* Format 4 adds the two verified unused stock slots. Position 32
     * still zeroes the dummy parameter after earlier padding is read. */
    for (uint32_t i = 0; i < SR_SLOTS; ++i) {
        uint32_t position = (sr_offset(i) - 0x1c) / 2;
        if (i < SR_LEGACY_SLOTS)
            assert((position && position <= 28 && position % 4 == 0) ||
                   (position >= 77 && position <= 89));
        else
            assert(position == 0 || position == 90);
        for (uint32_t j = 0; j < i; ++j)
            assert(sr_offset(j) != sr_offset(i));
    }
    assert(!sr_encode(&p, b) && b[0] == SR_FORMAT && sr_present(b) && !sr_decode(&got, b));
    assert(!got.sync_amount && !cp_has_sync_controls(&got));
    same_preset(&p, &got);
    for (uint32_t bit = 0; bit < SR_LEGACY_BYTES * 8; ++bit) {
        b[bit / 8] ^= (uint8_t)(1u << (bit % 8));
        CpPreset before;
        memset(&before, 0x5a, sizeof(before));
        memcpy(&got, &before, sizeof(got));
        assert(sr_decode(&got, b) < 0 && !memcmp(&got, &before, sizeof(got)));
        b[bit / 8] ^= (uint8_t)(1u << (bit % 8));
    }
    for (uint32_t i = 0; i < 32; ++i) {
        CpPreset q = p;
        q.control[i] = high[i];
        if (q.control[CP_WT_CLOCK] && q.control[CP_WT_RATE] > 7)
            q.control[CP_WT_RATE] = 7;
        assert(!sr_encode(&q, b) && !sr_decode(&got, b));
        same_preset(&q, &got);
    }
    for (uint32_t i = 0; i < 13; ++i) {
        CpPreset q = p;
        q.fm[i] = fm_high[i];
        assert(!sr_encode(&q, b) && !sr_decode(&got, b));
        same_preset(&q, &got);
    }
    CpPreset limit = p;
    memcpy(limit.control, high, sizeof(high));
    memcpy(limit.fm, fm_high, sizeof(fm_high));
    limit.family = CP_FAMILY_SYNC;
    limit.mode = KB_ROOT;
    limit.sync_amount = 127;
    limit.sync_shape = 1;
    limit.sync_window = 127;
    limit.sync_env = 100;
    limit.shape = (KbShape){4, {0, 125, 126, 127}};
    limit.control[CP_WT_CLOCK] = 0;
    assert(!sr_encode(&limit, b) && b[0] == SR_SYNC_CONTROLS_FORMAT && !sr_decode(&got, b));
    same_preset(&limit, &got);
    /* A valid CRC cannot make the one reserved padding bit canonical. */
    b[SR_LEGACY_BYTES - 3] |= 1;
    update_record_crc(b);
    assert(sr_decode(&got, b) < 0);
    same_preset(&limit, &got);
    limit.control[CP_WT_CLOCK] = 1;
    limit.control[CP_WT_RATE] = 7;
    limit.sync_env = -100;
    limit.shape = (KbShape){4, {0, 1, 2, 3}};
    assert(!sr_encode(&limit, b) && !sr_decode(&got, b));
    same_preset(&limit, &got);
    limit.sync_env = -101;
    assert(!cp_valid(&limit) && sr_encode(&limit, b) < 0);
    limit.sync_env = 101;
    assert(!cp_valid(&limit) && sr_encode(&limit, b) < 0);
    limit.sync_env = 0;
    limit.sync_window = 128;
    assert(!cp_valid(&limit) && sr_encode(&limit, b) < 0);
    limit.sync_window = 0;
    limit.sync_shape = CP_SYNC_SHAPE_MAX + 1;
    assert(!cp_valid(&limit) && sr_encode(&limit, b) < 0);
    for (uint32_t n = 0; n < 400; ++n) {
        CpPreset q = p;
        for (uint32_t i = 0; i < 32; ++i)
            if (i != CP_FOLD && i != CP_SOURCE)
                q.control[i] = (uint16_t)(next() % (high[i] + 1u));
        for (uint32_t i = 0; i < 13; ++i)
            q.fm[i] = (uint16_t)(next() % (fm_high[i] + 1u));
        if (!q.control[CP_RATE])
            q.control[CP_RATE] = 1;
        if (!q.control[CP_GATE])
            q.control[CP_GATE] = 1;
        if (!q.control[CP_WT_RATE])
            q.control[CP_WT_RATE] = 1;
        if (q.control[CP_WT_CLOCK] && q.control[CP_WT_RATE] > 7)
            q.control[CP_WT_RATE] = 7;
        q.family = (uint8_t)(n % (CP_FAMILY_SYNC + 1));
        q.sync_amount = (uint8_t)(n % 128);
        if (n & 1) {
            q.sync_shape = (uint8_t)((n >> 1) % 2);
            q.sync_window = (uint8_t)(n % 128);
            q.sync_env = (int8_t)((int32_t)(n % 201) - 100);
        }
        q.mode = (uint8_t)(next() % 2);
        q.shape.count = (uint8_t)(next() % 5);
        uint8_t at = 0;
        for (uint32_t i = 1; i < q.shape.count; ++i) {
            at = (uint8_t)(at + 1 + next() % 20);
            q.shape.intervals[i] = at;
        }
        assert(cp_valid(&q));
        uint8_t record[CP_RECORD_BYTES];
        int sync = q.family == CP_FAMILY_SYNC || q.sync_amount;
        int extended = cp_has_sync_controls(&q);
        assert(!cp_encode(&q, record) && record[4] == (extended ? 7 : sync ? 6 : 5));
        assert(!cp_decode(&got, record, sizeof(record)));
        same_preset(&q, &got);
        assert(!sr_encode(&q, b) &&
               b[0] == (extended ? SR_SYNC_CONTROLS_FORMAT
                        : sync   ? SR_SYNC_FORMAT
                                 : SR_FORMAT) &&
               !sr_decode(&got, b));
        assert(got.shape.intervals[0] == 0 && got.sync_amount == q.sync_amount);
        assert(got.sync_shape == q.sync_shape && got.sync_window == q.sync_window &&
               got.sync_env == q.sync_env);
        same_preset(&q, &got);
    }
    /* Stock records carry zeros: no extension. Other formats are carried
     * but never decoded. */
    memset(b, 0, sizeof(b));
    assert(!sr_present(b) && sr_decode(&got, b) < 0);
    b[0] = 0xc0;
    assert(!sr_present(b));
    b[0] = 0xc5;
    assert(sr_present(b) && sr_decode(&got, b) < 0);
    /* An old header ignores the stock contents of the two new positions. */
    uint8_t record[0x455], before[0x455], back[SR_BYTES];
    for (uint32_t i = 0; i < sizeof(record); ++i)
        record[i] = (uint8_t)next();
    memcpy(before, record, sizeof(record));
    assert(!sr_encode(&p, b));
    sr_scatter(record, b);
    for (uint32_t i = 0; i < sizeof(record); ++i) {
        int slot = 0;
        for (uint32_t n = 0; n < SR_LEGACY_SLOTS; ++n)
            if (i == sr_offset(n) || i == sr_offset(n) + 1)
                slot = 1;
        if (!slot)
            assert(record[i] == before[i]);
    }
    sr_gather(record, back);
    assert(!memcmp(back, b, sizeof(b)));

    CpPreset waveforms = p;
    waveforms.family = CP_FAMILY_SYNC;
    waveforms.sync_shape = 3;
    waveforms.sync_amount = 73;
    waveforms.sync_waveform = (CpSyncWaveform){1, -45, 45, -767};
    uint8_t preset[CP_RECORD_BYTES];
    assert(!cp_encode(&waveforms, preset) && preset[4] == 8);
    assert(!cp_decode(&got, preset, sizeof(preset)));
    same_preset(&waveforms, &got);
    assert(!sr_encode(&waveforms, b) && b[0] == SR_SYNC_WAVEFORMS_FORMAT);
    memcpy(before, record, sizeof(record));
    sr_scatter(record, b);
    for (uint32_t i = 0; i < sizeof(record); ++i) {
        int slot = 0;
        for (uint32_t n = 0; n < SR_SLOTS; ++n)
            if (i == sr_offset(n) || i == sr_offset(n) + 1)
                slot = 1;
        if (!slot)
            assert(record[i] == before[i]);
    }
    sr_gather(record, back);
    assert(!memcmp(back, b, sizeof(b)));
    assert(!sr_decode(&got, back));
    same_preset(&waveforms, &got);
    for (uint32_t bit = 0; bit < SR_BYTES * 8; ++bit) {
        b[bit / 8] ^= (uint8_t)(1u << (bit % 8));
        assert(sr_decode(&got, b) < 0);
        b[bit / 8] ^= (uint8_t)(1u << (bit % 8));
    }
    same_preset(&waveforms, &got);
    for (uint32_t fold = 1; fold <= 127; ++fold) {
        waveforms.control[CP_FOLD] = (uint16_t)fold;
        waveforms.family = (uint8_t)(fold % (CP_FAMILY_SYNC + 1));
        waveforms.sync_shape = (uint8_t)(fold % 4);
        waveforms.sync_waveform = (CpSyncWaveform){(uint8_t)(fold & 1), fold & 1 ? -45 : 45,
                                                   fold & 2 ? -45 : 45, fold & 4 ? -768 : 768};
        assert(!cp_encode(&waveforms, preset) && preset[4] == 9);
        assert(!cp_decode(&got, preset, sizeof(preset)));
        same_preset(&waveforms, &got);
        assert(!sr_encode(&waveforms, b) && b[0] == SR_FOLD_FORMAT);
        sr_scatter(record, b);
        sr_gather(record, back);
        assert(!memcmp(back, b, sizeof(b)) && !sr_decode(&got, back));
        same_preset(&waveforms, &got);
    }
    for (uint32_t bit = 0; bit < SR_BYTES * 8; ++bit) {
        b[bit / 8] ^= (uint8_t)(1u << (bit % 8));
        assert(sr_decode(&got, b) < 0);
        b[bit / 8] ^= (uint8_t)(1u << (bit % 8));
    }
    same_preset(&waveforms, &got);
    waveforms.control[CP_FOLD] = 0;
    uint16_t packed = cp_fold_bias_set(CP_FOLD_MOD_BANK, 0, -15);
    packed = cp_fold_bias_set(packed, 1, 7);
    packed = cp_fold_bias_set(packed, 2, 15);
    waveforms.control[CP_FOLD_BIAS] = packed;
    assert(!cp_encode(&waveforms, preset) && preset[4] == 10);
    assert(!cp_decode(&got, preset, sizeof(preset)));
    same_preset(&waveforms, &got);
    assert(!sr_encode(&waveforms, b) && b[0] == SR_FOLD_BIAS_FORMAT);
    sr_scatter(record, b);
    assert(record[0x60] == 0x40 && record[0x61] == (packed >> 8));
    assert(record[0x62] == 0x40 && record[0x63] == (uint8_t)packed);
    sr_gather(record, back);
    assert(!memcmp(back, b, sizeof(b)) && !sr_decode(&got, back));
    same_preset(&waveforms, &got);
    for (uint32_t i = SR_TAIL_BYTES; i < SR_BYTES; ++i) {
        back[i] ^= 1;
        assert(sr_decode(&got, back) < 0);
        back[i] ^= 1;
    }
    /* A Sound and a standalone preset both carry each explicit target,
     * including IDs above 31, alongside the saved fold controls. */
    waveforms.mod_targets = 1u | (33u << 6) | (36u << 12);
    assert(!cp_encode(&waveforms, preset) && preset[4] == 11);
    assert(!cp_decode(&got, preset, sizeof(preset)));
    same_preset(&waveforms, &got);
    assert(!sr_encode(&waveforms, b) && b[0] == SR_MOD_FORMAT);
    sr_scatter(record, b);
    assert(record[0x6a] == 0x40 && record[0x6b] == (waveforms.mod_targets >> 16));
    assert(record[0x6c] == 0x40 && record[0x6d] == (uint8_t)(waveforms.mod_targets >> 8));
    assert(record[0x6e] == 0x40 && record[0x6f] == (uint8_t)waveforms.mod_targets);
    sr_gather(record, back);
    assert(!memcmp(back, b, sizeof(b)) && !sr_decode(&got, back));
    same_preset(&waveforms, &got);
    back[SR_BYTES - 1] ^= 1;
    assert(sr_decode(&got, back) < 0);
    same_preset(&waveforms, &got);
    waveforms.mod_targets = CP_MOD_TARGETS_MAX + 1;
    assert(!cp_valid(&waveforms) && sr_encode(&waveforms, b) < 0 &&
           cp_encode(&waveforms, preset) < 0);
    waveforms.mod_targets = 40u; /* Transient legacy frame tag, never a saved target. */
    assert(!cp_valid(&waveforms));
    waveforms.mod_targets = 0;
    p.mod_targets = 1;
    assert(!sr_encode(&p, b) && b[0] == SR_MOD_FORMAT && !sr_decode(&got, b));
    same_preset(&p, &got);
    record[0x60] = 0x41;
    sr_gather(record, back);
    assert(!sr_present(back) && sr_decode(&got, back) < 0);
    waveforms.control[CP_FOLD_BIAS] = cp_fold_bias_set(packed, 2, -16);
    assert(!cp_valid(&waveforms));
    waveforms.control[CP_FOLD_BIAS] = packed;
    waveforms.sync_waveform.source_pw = -46;
    assert(!cp_valid(&waveforms));
}

/* A fake address space: kit table, gap, pool, then scratch memory standing in
 * for heap objects and stack buffers. */
enum {
    KITS_AT = 0x40,
    POOL_AT = KITS_AT + SA_KITS * SA_KIT + 0x1000 + 2,
    HEAP_AT = POOL_AT + SA_POOL * SA_SOUND + 0x100,
    SPACE = HEAP_AT + 0x20000
};
static uint8_t *space;
static uintptr_t kit_sound(uint32_t k, uint32_t t)
{
    return (uintptr_t)space + KITS_AT + k * SA_KIT + SA_KIT_FIRST + t * SA_SOUND;
}
static uintptr_t pool_sound(uint32_t i)
{
    return (uintptr_t)space + POOL_AT + i * SA_SOUND;
}
static uintptr_t heap(uint32_t off)
{
    return (uintptr_t)space + HEAP_AT + off;
}
static void stock_copy(SaStore *s, uintptr_t dst, uintptr_t src, uint32_t len)
{
    memcpy((void *)dst, (const void *)src, len);
    sa_copied(s, dst, src, len);
}
static void stock_clear(SaStore *s, uintptr_t dst, uint32_t len)
{
    memset((void *)dst, 0, len);
    sa_cleared(s, dst, len);
}
static void payload(uint8_t out[SR_BYTES], uint32_t tag)
{
    CpPreset p = base_preset();
    p.control[CP_CHORD] = (uint16_t)(tag % 12);
    p.control[CP_STRUM] = (uint16_t)(tag % 500);
    p.family = (uint8_t)(tag % 4);
    assert(!sr_encode(&p, out));
}
static int has(SaStore *s, uintptr_t sound, uint32_t tag)
{
    uint8_t got[SR_BYTES], want[SR_BYTES];
    payload(want, tag);
    return sa_get(s, sound, got, 0) && !memcmp(got, want, SR_BYTES);
}
static int none(SaStore *s, uintptr_t sound)
{
    uint8_t got[SR_BYTES];
    return !sa_get(s, sound, got, 0);
}

static void test_store(void)
{
    space = malloc(SPACE);
    assert(space);
    for (uint32_t i = 0; i < SPACE; ++i)
        space[i] = (uint8_t)next();
    SaStore s;
    uint32_t bytes = SA_SLOT_BYTES + 8 * sizeof(SaTemp);
    void *memory = malloc(bytes);
    assert(sa_init(&s, (uintptr_t)space + KITS_AT, (uintptr_t)space + POOL_AT, memory, bytes) == 8);
    uint8_t a[SR_BYTES], b[SR_BYTES], c[SR_BYTES];
    payload(a, 1);
    payload(b, 2);
    payload(c, 3);

    /* Geometry: only exact Sound starts have slots. */
    assert(sa_slot(&s, kit_sound(0, 0)) == 0 &&
           sa_slot(&s, kit_sound(128, 15)) == SA_KITS * SA_TRACKS - 1);
    assert(sa_slot(&s, pool_sound(0)) == SA_KITS * SA_TRACKS &&
           sa_slot(&s, pool_sound(127)) == SA_SLOTS - 1);
    assert(sa_slot(&s, kit_sound(3, 4) + 2) < 0 && sa_slot(&s, kit_sound(3, 0) - SA_KIT_FIRST) < 0);
    assert(sa_slot(&s, kit_sound(3, 15) + SA_SOUND) < 0 &&
           sa_slot(&s, pool_sound(0) + SA_SOUND * SA_POOL) < 0);
    assert(sa_slot(&s, heap(0)) < 0);

    /* Loads, sequence numbers and owner publication. */
    sa_replaced(&s, kit_sound(3, 5), a);
    uint32_t seq = 0;
    assert(has(&s, kit_sound(3, 5), 1));
    uint8_t scratch[SR_BYTES];
    assert(sa_get(&s, kit_sound(3, 5), scratch, &seq) && seq);
    uint32_t mine = sa_put(&s, kit_sound(3, 5), b);
    assert(mine > seq && sa_seq(&s, kit_sound(3, 5)) == mine && has(&s, kit_sound(3, 5), 2));
    assert(!sa_put(&s, heap(0), b));
    sa_replaced(&s, kit_sound(3, 5), a);
    assert(sa_seq(&s, kit_sound(3, 5)) != mine && has(&s, kit_sound(3, 5), 1));
    uint8_t zero[SR_BYTES] = {0};
    sa_replaced(&s, kit_sound(3, 6), zero);
    assert(none(&s, kit_sound(3, 6)));

    /* Direct live copy and a copy through a clipboard object. */
    stock_copy(&s, kit_sound(3, 6), kit_sound(3, 5), SA_SOUND);
    assert(has(&s, kit_sound(3, 6), 1));
    stock_copy(&s, heap(0x10), kit_sound(3, 5), SA_SOUND);
    sa_replaced(&s, kit_sound(3, 5), b); /* the source changes after the copy */
    stock_copy(&s, kit_sound(0, 0), heap(0x10), SA_SOUND);
    assert(has(&s, kit_sound(0, 0), 1));
    stock_copy(&s, pool_sound(9), heap(0x10), SA_SOUND); /* the clipboard pastes twice */
    assert(has(&s, pool_sound(9), 1));

    /* A rewritten or reused buffer never yields its old extension. */
    stock_copy(&s, heap(0x800), kit_sound(3, 5), SA_SOUND);
    ((uint8_t *)heap(0x800))[0x20] ^= 0xff;
    stock_copy(&s, kit_sound(1, 1), heap(0x800), SA_SOUND);
    assert(none(&s, kit_sound(1, 1)) && s.stats[SA_STAT_TEMP_STALE] == 1);
    /* An unknown source carries nothing; it clears the destination. */
    sa_replaced(&s, kit_sound(1, 2), a);
    stock_copy(&s, kit_sound(1, 2), heap(0x4000), SA_SOUND);
    assert(none(&s, kit_sound(1, 2)));
    /* A Sound without an extension replaces a sealed temporary. */
    stock_copy(&s, heap(0x10), kit_sound(1, 2), SA_SOUND);
    stock_copy(&s, kit_sound(1, 3), heap(0x10), SA_SOUND);
    assert(none(&s, kit_sound(1, 3)));

    /* Partial copies and clears are edits, not replacements. */
    sa_replaced(&s, kit_sound(2, 0), a);
    stock_copy(&s, kit_sound(2, 0) + 0x14, kit_sound(2, 1) + 0x14, 0x8e);
    stock_clear(&s, kit_sound(2, 0) + 0x14, 0x8e);
    assert(has(&s, kit_sound(2, 0), 1));
    stock_clear(&s, kit_sound(2, 0), SA_SOUND);
    assert(none(&s, kit_sound(2, 0)));

    /* A whole kit to the pattern clipboard and back; then undo through a
     * second buffer. Every track follows, including tracks with none. */
    for (uint32_t t = 0; t < SA_TRACKS; ++t) {
        if (t % 3) {
            uint8_t p[SR_BYTES];
            payload(p, 10 + t);
            sa_replaced(&s, kit_sound(5, t), p);
        } else
            sa_replaced(&s, kit_sound(5, t), 0);
        uint8_t q[SR_BYTES];
        payload(q, 40 + t);
        sa_replaced(&s, kit_sound(7, t), q);
    }
    uint32_t init_bytes = SA_SLOT_BYTES + 40 * sizeof(SaTemp);
    void *bigger = malloc(init_bytes);
    SaStore k;
    assert(sa_init(&k, (uintptr_t)space + KITS_AT, (uintptr_t)space + POOL_AT, bigger,
                   init_bytes) == 40);
    for (uint32_t t = 0; t < SA_TRACKS; ++t) {
        if (t % 3) {
            uint8_t p[SR_BYTES];
            payload(p, 10 + t);
            sa_replaced(&k, kit_sound(5, t), p);
        }
        uint8_t q[SR_BYTES];
        payload(q, 40 + t);
        sa_replaced(&k, kit_sound(7, t), q);
    }
    uintptr_t clip = heap(0x1000), undo = heap(0x8000);
    stock_copy(&k, clip, kit_sound(5, 0) - SA_KIT_FIRST, SA_KIT);
    stock_copy(&k, undo, kit_sound(7, 0) - SA_KIT_FIRST, SA_KIT);
    stock_copy(&k, kit_sound(7, 0) - SA_KIT_FIRST, clip, SA_KIT);
    for (uint32_t t = 0; t < SA_TRACKS; ++t)
        assert(t % 3 ? has(&k, kit_sound(7, t), 10 + t) : none(&k, kit_sound(7, t)));
    stock_copy(&k, kit_sound(7, 0) - SA_KIT_FIRST, undo, SA_KIT);
    for (uint32_t t = 0; t < SA_TRACKS; ++t)
        assert(has(&k, kit_sound(7, t), 40 + t));

    /* A swap through two stack buffers exchanges both associations. */
    sa_replaced(&k, kit_sound(9, 0), a);
    sa_replaced(&k, kit_sound(9, 1), b);
    stock_copy(&k, heap(0x10000), kit_sound(9, 0), SA_SOUND);
    stock_copy(&k, heap(0x10800), kit_sound(9, 1), SA_SOUND);
    stock_copy(&k, kit_sound(9, 1), heap(0x10000), SA_SOUND);
    stock_copy(&k, kit_sound(9, 0), heap(0x10800), SA_SOUND);
    assert(has(&k, kit_sound(9, 0), 2) && has(&k, kit_sound(9, 1), 1));
    /* Temp to temp copies keep the seal; a clear removes temporaries. */
    stock_copy(&k, heap(0x12000), heap(0x10000), SA_SOUND);
    stock_copy(&k, pool_sound(1), heap(0x12000), SA_SOUND);
    assert(has(&k, pool_sound(1), 1));
    stock_clear(&k, heap(0x12000), SA_SOUND);
    stock_copy(&k, pool_sound(2), heap(0x12000), SA_SOUND);
    assert(none(&k, pool_sound(2)));
    /* Pool to pool with a misaligned range: only whole Sounds move. */
    sa_replaced(&k, pool_sound(20), c);
    stock_copy(&k, pool_sound(30) - 2, pool_sound(20) - 2, SA_SOUND + 4);
    assert(has(&k, pool_sound(30), 3));
    stock_copy(&k, pool_sound(40) + 2, pool_sound(20) + 2, SA_SOUND);
    assert(none(&k, pool_sound(40)));

    /* A long copy in the gap between the kit table and the pool, pages away
     * from every temporary, is filtered without touching any association. */
    {
        uintptr_t gap = (uintptr_t)space + KITS_AT + SA_KITS * SA_KIT;
        uint32_t passed = k.stats[SA_STAT_PASSED], copies = k.stats[SA_STAT_COPIES];
        stock_copy(&k, gap + 0x600, gap, SA_SOUND);
        if (!k.far)
            assert(k.stats[SA_STAT_PASSED] == passed + 1 && k.stats[SA_STAT_COPIES] == copies);
        assert(has(&k, pool_sound(1), 1) && has(&k, kit_sound(9, 0), 2));
    }

    /* Capacity: eviction drops the oldest temporaries only. */
    for (uint32_t n = 0; n < 12; ++n)
        stock_copy(&s, heap(0x2000 + n * SA_SOUND), kit_sound(3, 5), SA_SOUND);
    assert(s.stats[SA_STAT_EVICTIONS] > 0);
    assert(none(&s, heap(0x2000)) && has(&s, heap(0x2000 + 11 * SA_SOUND), 2));
    stock_copy(&s, kit_sound(4, 4), heap(0x2000 + 11 * SA_SOUND), SA_SOUND);
    assert(has(&s, kit_sound(4, 4), 2));
    /* A copy out of a full ring never evicts its own source. */
    stock_copy(&s, heap(0x6000), heap(0x2000 + 4 * SA_SOUND), SA_SOUND);
    stock_copy(&s, pool_sound(3), heap(0x2000 + 4 * SA_SOUND), SA_SOUND);
    assert(has(&s, pool_sound(3), 2));

    /* Too little memory: everything is a no-op. */
    SaStore empty;
    assert(sa_init(&empty, (uintptr_t)space + KITS_AT, (uintptr_t)space + POOL_AT, memory,
                   SA_SLOT_BYTES) == 0);
    sa_replaced(&empty, kit_sound(0, 0), a);
    assert(none(&empty, kit_sound(0, 0)) && !sa_put(&empty, kit_sound(0, 0), a));
    free(bigger);
    free(memory);
    free(space);
}

int main(void)
{
    test_record();
    test_store();
    return 0;
}
