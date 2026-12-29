#include <assert.h>
#include <stdint.h>
#include "../../../runtime/platform/instrument-play/src/cf/src-lock-packed.h"
#include "../../../runtime/platform/instrument-play/src/cf/src-lock-event.h"
#include "../../../runtime/platform/instrument-play/src/cf/src-lock-apply.h"
#include "../../../runtime/platform/midi-events/src/cf/transport.h"
#include "../../../runtime/platform/midi-events/src/cf/lock-wire.h"
#include "../../../runtime/platform/instrument-play/src/cf/preset.h"
#include "../../../runtime/platform/instrument-play/src/cf/shared-notes.h"
#include "../../../runtime/platform/instrument-play/src/cf/scene.h"
#include <stddef.h>

static IsnQueue shared;

static int shared_snapshot(uint32_t track, uint32_t epoch, uint32_t generation, const MiEvent *in,
                           uint32_t count, MiEvent out[8])
{
    (void)in;
    assert(!count);
    isn_sync(&shared, track, epoch, generation);
    return (int)isn_take(&shared, out);
}

static void check_sideband(uint32_t side[ML_WORDS])
{
    uint32_t a = 0x6c6f636bu, b = 0x74726967u;
    for (unsigned i = 0; i < ML_WORDS - 1; ++i) {
        a += side[i];
        b += a;
    }
    side[ML_WORDS - 1] = a ^ b;
}

static int32_t stored[ILP_LANES] = {-1, -1, -1, -1, -1};
static unsigned writes, fail_write;
MiTransport mi_transport;
MiLedger mi_ledger;
static uint32_t masked;
uint32_t dkrt_irq_mask(void)
{
    uint32_t old = masked;
    masked = 1;
    return old;
}
void dkrt_irq_restore(uint32_t old)
{
    assert(masked);
    masked = old;
}
static uint32_t admitted_tracks = 1u << 1;
int instrument_sound_admitted(uint32_t track)
{
    return track < 16 && (admitted_tracks & (1u << track));
}
static int route_ready = 1;
int instrument_midi_ready(uint32_t track, uint32_t epoch, uint32_t generation)
{
    (void)epoch;
    (void)generation;
    return instrument_sound_admitted(track) && route_ready;
}
extern volatile uint32_t ip_lock_enabled, ip_lock_capture_error;
void ip_lock_capture(uint32_t track, IlpEvent *event);
int ip_lock_take(uint32_t track, IlpSnapshot *out);
void instrument_lock_discard(void);
void ip_lock_frame_words(uint32_t words[ML_WORDS]);

static void scene_frames(const MiTransport *locked, const uint32_t note[ML_WORDS])
{
    uint32_t words[ML_WORDS];
    ScCanopy scene = {0};
    sc_canopy_add(&scene, 10, 7, 20);
    sc_canopy_add(&scene, 10, 2, -8);
    sc_canopy_add(&scene, 11, 7, -50);
    sc_canopy_add(&scene, 11, 2, 100);
    sc_canopy_add(&scene, 16, 1, 1);
    instrument_scene_apply(&scene);
    assert(!masked);
    ip_lock_frame_words(words);
    assert(words[0] == 0x534300ba && words[1] == 0x02f80714 && words[2] == 0x426447ce);
    uint32_t check = words[0];
    for (unsigned i = 1; i < 17; i++) {
        if (i > 2)
            assert(!words[i]);
        check = ((check << 5) | (check >> 27)) ^ words[i];
    }
    assert(words[17] == check);
    /* A paired lock, including a retry, always gets the entire region. */
    mi_transport = *locked;
    ip_lock_frame_words(words);
    for (unsigned i = 0; i < ML_WORDS; ++i)
        assert(words[i] == note[i]);
    mi_transport.pending = 0;
    scene = (ScCanopy){0};
    sc_canopy_add(&scene, 11, 7, -50);
    sc_canopy_add(&scene, 11, 2, 100);
    instrument_scene_apply(&scene);
    ip_lock_frame_words(words);
    assert(words[0] == 0x5343000b && words[1] == 0x026407ce);
    instrument_scene_apply(&(ScCanopy){0});
    ip_lock_frame_words(words);
    for (unsigned i = 0; i < ML_WORDS; ++i)
        assert(!words[i]);
}
static int code_index(uint32_t code)
{
    const uint8_t codes[ILP_LANES] = {0xcb, 0xcc, 0xce, 0xcf, 0xd0};
    for (unsigned i = 0; i < ILP_LANES; ++i)
        if (codes[i] == code)
            return (int)i;
    return -1;
}
static int32_t get(void *ctx, uint32_t code, uint32_t step)
{
    (void)ctx;
    assert(step == 4 && code_index(code) >= 0);
    return stored[code_index(code)];
}
static int set(void *ctx, uint32_t code, uint32_t step, uint32_t value)
{
    (void)ctx;
    assert(step == 4 && code_index(code) >= 0);
    ++writes;
    if (fail_write)
        return 0;
    stored[code_index(code)] = (int32_t)value;
    return 1;
}
static int clear(void *ctx, uint32_t code, uint32_t step)
{
    (void)ctx;
    assert(step == 4 && code_index(code) >= 0);
    ++writes;
    if (fail_write)
        return 0;
    stored[code_index(code)] = -1;
    return 1;
}
static int32_t grid[128][ILP_LANES];
static unsigned grid_writes, grid_fail_at;
static int32_t grid_get(void *ctx, uint32_t code, uint32_t step)
{
    (void)ctx;
    assert(step < 128 && code_index(code) >= 0);
    return grid[step][code_index(code)];
}
static int grid_set(void *ctx, uint32_t code, uint32_t step, uint32_t value)
{
    (void)ctx;
    if (++grid_writes == grid_fail_at)
        return 0;
    grid[step][code_index(code)] = (int32_t)value;
    return 1;
}
static int grid_clear(void *ctx, uint32_t code, uint32_t step)
{
    (void)ctx;
    if (++grid_writes == grid_fail_at)
        return 0;
    grid[step][code_index(code)] = -1;
    return 1;
}

int main(void)
{
    uint16_t encoded;
    uint32_t control, value;
    const int max[ILP_ID_LIMIT] = {12,  3,   127, 127, 500, 127, 8,    4,   6,   100, 75,  2,   0,
                                   0,   127, 127, 4,   700, 100, 1000, 2,   2,   1,   200, 127, 127,
                                   200, 200, 100, 15,  200, 200, -1,   -1,  8,   2,   300, 127, -1,
                                   -1,  127, 3,   100, 15,  15,  100,  127, 127, 100, 127, 200, 200,
                                   200, 96,  96,  96,  127, 1,   127,  127, 127, 100, 127, 200};
    /* Every valid control/value pair round-trips, including the long WT
     * ranges and the separate FM bank. Stock UI locks never match the tag. */
    for (uint32_t id = 0; id < ILP_ID_LIMIT; ++id) {
        for (uint32_t v = 0; max[id] >= 0 && v <= (uint32_t)max[id]; ++v) {
            assert(ilp_pack(id, v, &encoded));
            assert(encoded <= 0x7fff && (encoded & 3) == 1);
            assert(ilp_unpack(encoded, &control, &value));
            assert(control == id && value == v);
        }
        if (max[id] >= 0)
            assert(!ilp_pack(id, (uint32_t)max[id] + 1, &encoded));
        else
            assert(!ilp_pack(id, 0, &encoded));
    }
    for (unsigned i = 0; i < 128; ++i)
        assert(!ilp_unpack((int32_t)(i << 8), &control, &value));
    for (uint32_t family = 0; family < 5; ++family)
        for (uint32_t c = 0; c < 37; ++c) {
            uint32_t id = ilp_id_for(family, c);
            if (id != UINT32_MAX)
                assert(ilp_control_for(family, id) == c);
        }
    assert(ilp_id_for(2, 17) == 17 && ilp_id_for(3, 17) == 42);
    assert(ilp_id_for(0, 2) == 2 && ilp_id_for(3, 2) == ILP_FM_DEPTH);
    assert(ilp_control_for(3, 17) == UINT32_MAX && ilp_control_for(2, 42) == UINT32_MAX);
    assert(ilp_id_for(0, 17) == UINT32_MAX && ilp_id_for(5, 0) == UINT32_MAX);
    assert(ilp_id_for(4, 2) == ILP_SYNC_AMOUNT && ilp_control_for(4, 2) == UINT32_MAX);
    assert(ilp_control_for(3, ILP_SYNC_AMOUNT) == UINT32_MAX);
    assert(ilp_id_for(CP_FAMILY_SYNC, CP_SYNC_WINDOW) == ILP_SYNC_WINDOW);
    assert(ilp_control_for(CP_FAMILY_SYNC, ILP_SYNC_ENV) == CP_SYNC_ENV);
    assert(ilp_control_for(CP_FAMILY_WT, ILP_SYNC_ENV) == UINT32_MAX);
    assert(ilp_control_for(CP_FAMILY_FM, ILP_SYNC_ATTACK) == UINT32_MAX);
    assert(ilp_pack(ILP_RATE, 1000, &encoded));
    encoded = 0x1234;
    assert(!ilp_pack(ILP_ID_LIMIT, 0, &encoded) && encoded == 0x1234);
    assert(!ilp_pack(2, 128, &encoded) && encoded == 0x1234);
    assert(!ilp_pack(ILP_RATE, 1001, &encoded) && encoded == 0x1234);
    assert(!ilp_pack(2, 0, 0));
    control = 123;
    value = 456;
    assert(!ilp_unpack(-1, &control, &value) && control == 123 && value == 456);
    assert(!ilp_unpack(0x8000, &control, &value) && control == 123 && value == 456);
    assert(!ilp_unpack(0, 0, &value) && !ilp_unpack(0, &control, 0));
    int32_t slots[ILP_LANES] = {-1, -1, -1, -1, -1};
    assert(ilp_edit(slots, 17, 700, 0) == 1);
    assert(ilp_edit(slots, 19, 1000, 0) == 1);
    assert(ilp_edit(slots, 2, 127, 0) == 1);
    assert(ilp_edit(slots, 10, 75, 0) == 1);
    assert(ilp_edit(slots, 50, 200, 0) == 1);
    int32_t saved[ILP_LANES];
    for (unsigned i = 0; i < ILP_LANES; ++i)
        saved[i] = slots[i];
    assert(ilp_edit(slots, 3, 10, 0) == ILP_FULL);
    for (unsigned i = 0; i < ILP_LANES; ++i)
        assert(slots[i] == saved[i]);
    assert(ilp_edit(slots, 19, 512, 0) == 1 && ilp_unpack(slots[1], &control, &value));
    assert(control == 19 && value == 512);
    assert(ilp_edit(slots, 17, 0, 1) == 1 && slots[0] == -1);
    assert(ilp_edit(slots, 17, 0, 1) == 0);
    assert(ilp_edit(slots, 3, 10, 0) == 1 && ilp_unpack(slots[0], &control, &value));
    assert(control == 3 && value == 10);
    slots[4] = slots[0];
    for (unsigned i = 0; i < ILP_LANES; ++i)
        saved[i] = slots[i];
    assert(ilp_edit(slots, 3, 11, 0) == ILP_DUPLICATE);
    for (unsigned i = 0; i < ILP_LANES; ++i)
        assert(slots[i] == saved[i]);
    slots[4] = 0x8000;
    assert(ilp_edit(slots, 3, 11, 0) == ILP_INVALID && slots[4] == 0x8000);
    assert(ilp_edit(slots, 32, 0, 1) == ILP_INVALID);
    assert(ilp_edit(0, 3, 11, 0) == ILP_INVALID);
    IlpStorage store = {0, get, set, clear};
    assert(ilp_store_edit(&store, 4, 17, 700, 0) == 1 && writes == 1);
    assert(ilp_store_edit(&store, 4, 17, 700, 0) == 1 && writes == 1);
    assert(ilp_store_edit(&store, 4, 19, 1000, 0) == 1 && writes == 2);
    stored[3] = 0x1400; /* an existing stock lock is never overwritten */
    assert(ilp_store_edit(&store, 4, 2, 5, 0) == ILP_INVALID && writes == 2 && stored[3] == 0x1400);
    stored[3] = -1;
    fail_write = 1;
    assert(ilp_store_edit(&store, 4, 2, 5, 0) == ILP_STORAGE_FULL && stored[2] == -1);
    fail_write = 0;
    assert(ilp_store_edit(&store, 4, 17, 0, 1) == 1 && stored[0] == -1);
    assert(ilp_store_edit(&store, 128, 17, 0, 1) == ILP_INVALID);
    IlpStorage grid_store = {0, grid_get, grid_set, grid_clear};
    for (unsigned s = 0; s < 128; ++s)
        for (unsigned i = 0; i < ILP_LANES; ++i)
            grid[s][i] = -1;
    const uint32_t selected[4] = {(1u << 4) | (1u << 5), 0, 0, 0};
    grid[5][0] = 0x1400; /* preflight rejects a foreign lane before any write */
    assert(ilp_store_edit_steps(&grid_store, selected, 2, 42, 0) == ILP_INVALID);
    assert(grid_writes == 0 && grid[4][0] == -1 && grid[5][0] == 0x1400);
    grid[5][0] = -1;
    grid_fail_at = 2;
    assert(ilp_store_edit_steps(&grid_store, selected, 2, 42, 0) == ILP_STORAGE_FULL);
    assert(grid[4][0] == -1 && grid[5][0] == -1); /* first write rolled back */
    grid_fail_at = 0;
    assert(ilp_store_edit_steps(&grid_store, selected, 2, 42, 0) == 1);
    assert(grid[4][0] == grid[5][0] && grid[4][0] >= 0);
    assert(ilp_store_edit_steps(&grid_store, selected, 2, 0, 1) == 1);
    assert(grid[4][0] == -1 && grid[5][0] == -1);
    assert(offsetof(IlpEvent, count) == 8 && offsetof(IlpEvent, entry) == 20 &&
           sizeof(IlpEventEntry) == 8);
    IlpEvent event = {.count = 4};
    IlpSnapshot snapshot = {.count = 99};
    assert(ilp_pack(17, 700, &encoded));
    event.entry[0] = (IlpEventEntry){34, 0x6400, 0x12345678};
    event.entry[1] = (IlpEventEntry){26, (int16_t)encoded, 11};
    event.entry[2] = (IlpEventEntry){27, 0x1400, 22}; /* untouched stock lock */
    assert(ilp_pack(50, 200, &encoded));
    event.entry[3] = (IlpEventEntry){31, (int16_t)encoded, 33};
    assert(ilp_filter_event(&event, 0, &snapshot) == 0 && event.count == 4 && snapshot.count == 99);
    assert(ilp_filter_event(&event, 1, &snapshot) == 1 && event.count == 2 && snapshot.count == 2);
    assert(snapshot.pair[0].id == 17 && snapshot.pair[0].value == 700);
    assert(snapshot.pair[1].id == 50 && snapshot.pair[1].value == 200);
    assert(event.entry[0].index == 34 && event.entry[0].rest == 0x12345678);
    assert(event.entry[1].index == 27 && event.entry[1].value == 0x1400 &&
           event.entry[1].rest == 22);
    assert(ilp_pack(2, 42, &encoded));
    event.count = 2;
    event.entry[0] = (IlpEventEntry){26, (int16_t)encoded, 0};
    event.entry[1] = (IlpEventEntry){27, (int16_t)encoded, 0};
    snapshot.count = 99;
    assert(ilp_filter_event(&event, 1, &snapshot) == -2 && event.count == 2 &&
           snapshot.count == 99);
    event.count = 72;
    assert(ilp_filter_event(&event, 1, &snapshot) == -1 && event.count == 72 &&
           snapshot.count == 99);
    assert(ilp_filter_event(0, 1, &snapshot) == -1 && ilp_filter_event(&event, 1, 0) == -1);
    uint32_t base[32] = {11, 2}, applied[32] = {0};
    base[18] = 42;
    base[2] = 42;
    base[19] = 10u << 16;
    base[22] = 1u << 16;
    snapshot.count = 3;
    snapshot.pair[0] = (IlpPair){2, 100};
    snapshot.pair[1] = (IlpPair){19, 1000};
    snapshot.pair[2] = (IlpPair){4, 101};
    assert(ilp_apply(base, &snapshot, applied) == 1);
    assert(base[18] == 42 && base[19] == (10u << 16) && base[2] == 42);
    assert((applied[18] & 65535) == 100 && applied[2] == 100);
    assert((applied[19] >> 16) == 7 && (applied[20] & 65535) == 101 && applied[15] == 151);
    snapshot.count = 1;
    snapshot.pair[0] = (IlpPair){42, 88}; /* inactive FM balance */
    assert(ilp_apply(base, &snapshot, applied) == 1 && applied[17] == base[17]);
    base[1] = 3;
    assert(ilp_apply(base, &snapshot, applied) == 1 && (applied[17] >> 16) == 88);
    snapshot.pair[0] = (IlpPair){34, 2};
    applied[0] = 0x12345678;
    assert(ilp_apply(base, &snapshot, applied) == ILP_APPLY_UNSUPPORTED &&
           applied[0] == 0x12345678);
    base[1] = CP_FAMILY_SYNC;
    base[CP_SYNC_SHAPE] = (uint32_t)CP_SYNC_WIRE << 16;
    snapshot = (IlpSnapshot){
        .count = 3, .pair = {{ILP_SYNC_SHAPE, 1}, {ILP_SYNC_WINDOW, 99}, {ILP_SYNC_ENV, 0}}};
    assert(ilp_apply(base, &snapshot, applied) == 1);
    assert((applied[CP_SYNC_SHAPE] >> 16) == (CP_SYNC_WIRE | 1));
    assert((applied[CP_SYNC_WINDOW] >> 16) == 99 && (applied[CP_SYNC_ENV] >> 16) == 0);
    assert((base[CP_SYNC_SHAPE] >> 16) == CP_SYNC_WIRE);
    assert(!ilp_pack(ILP_SYNC_SHAPE, 2, &encoded));
    assert(!ilp_pack(ILP_SYNC_SHAPE, 3, &encoded));
    base[CP_SYNC_SHAPE] = (uint32_t)(CP_SYNC_WIRE | CP_SYNC_WAVEFORM_WIRE | 3) << 16;
    base[CP_SYNC_CARRIER_TUNE] = 800u << 16;
    assert(ilp_apply(base, &snapshot, applied) == 1);
    assert((applied[CP_SYNC_SHAPE] >> 16) == (CP_SYNC_WIRE | CP_SYNC_WAVEFORM_WIRE | 1));
    assert((applied[CP_SYNC_CARRIER_TUNE] >> 16) == 800);
    base[CP_SYNC_SHAPE] = 0;
    assert(ilp_apply(base, &snapshot, applied) == 1 && applied[CP_SYNC_SHAPE] == 0);
    base[28] = (65u << 16) | 33;
    snapshot = (IlpSnapshot){.count = 2, .pair = {{ILP_FOLD, 127}, {12, 0}}};
    for (uint32_t family = CP_FAMILY_WT; family <= CP_FAMILY_SYNC; ++family) {
        base[1] = family;
        assert(ilp_apply(base, &snapshot, applied) == 1);
        assert(applied[28] == ((65u << 16) | 127) && base[28] == ((65u << 16) | 33));
    }
    base[1] = 0;
    assert(ilp_apply(base, &snapshot, applied) == 1 && applied[28] == base[28]);
    assert(ilp_pack(12, 0, &encoded) && encoded == ((1103u << 2) | 1u));
    assert(ilp_pack(ILP_FOLD, 0, &encoded) && encoded == ((7557u << 2) | 1u));
    event.count = 1;
    assert(ilp_pack(17, 700, &encoded));
    event.entry[0] = (IlpEventEntry){26, (int16_t)encoded, 0};
    ip_lock_enabled = 0;
    ip_lock_capture(1, &event); /* disabled path is stock */
    assert(event.count == 1 && !ip_lock_take(1, &snapshot));
    ip_lock_enabled = 1;
    ip_lock_capture(2, &event); /* unadmitted track remains completely stock */
    assert(event.count == 1 && !ip_lock_take(2, &snapshot));
    route_ready = 0;
    ip_lock_capture(1, &event); /* incomplete DSP route is untouched */
    assert(event.count == 1 && !ip_lock_take(1, &snapshot));
    route_ready = 1;
    ip_lock_capture(1, &event);
    assert(event.count == 0 && ip_lock_take(1, &snapshot));
    assert(snapshot.count == 1 && snapshot.pair[0].id == 17 && snapshot.pair[0].value == 700);
    assert(!ip_lock_take(1, &snapshot));
    event.count = 0;
    ip_lock_capture(1, &event); /* unlocked trig clears the overlay */
    assert(ip_lock_take(1, &snapshot) && snapshot.count == 0);
    event.count = 1;
    event.entry[0] = (IlpEventEntry){26, (int16_t)encoded, 0};
    ip_lock_capture(1, &event);
    instrument_lock_discard(); /* a due lock-only event cannot poison a later note */
    assert(!ip_lock_take(1, &snapshot));
    event.count = 1;
    event.entry[0] = (IlpEventEntry){26, (int16_t)encoded, 0};
    ip_lock_capture(1, &event);
    ip_lock_capture(1, 0); /* the later unlocked event wins in the same block */
    assert(ip_lock_take(1, &snapshot) && snapshot.count == 0);
    event.count = 72;
    ip_lock_capture(1, &event);
    assert(ip_lock_capture_error == 1 && !ip_lock_take(1, &snapshot) && !masked);
    admitted_tracks |= 1u << 2;
    event.count = 1;
    event.entry[0] = (IlpEventEntry){26, (int16_t)encoded, 0};
    ip_lock_capture(1, &event);
    IlpEvent other = {.count = 1};
    uint16_t other_packed;
    assert(ilp_pack(2, 42, &other_packed));
    other.entry[0] = (IlpEventEntry){27, (int16_t)other_packed, 0};
    ip_lock_capture(2, &other);
    assert(ip_lock_take(2, &snapshot) && snapshot.count == 1 && snapshot.pair[0].value == 42);
    assert(ip_lock_take(1, &snapshot) && snapshot.count == 1 && snapshot.pair[0].value == 700);

    /* Two rapid trigs must keep their own snapshots across note-off batching
     * and packet retries; an unlocked trig explicitly retires prior locks. */
    MiLedger ledger;
    MiTransport transport;
    uint32_t revisions[MI_TRACKS] = {0};
    revisions[1] = 1;
    mi_init(&ledger);
    mt_init(&transport);
    assert(mi_route(&ledger, MI_PANEL, 0, 1, 1, 0) == 0);
    assert(mi_seq_trig(&ledger, 1, 60, 100));
    uint16_t pair[2] = {(uint16_t)((17u << 10) | 700u), (uint16_t)((19u << 10) | 1000u)};
    assert(mi_seq_attach_locks(&ledger, 1, pair, 2));
    assert(mi_seq_trig(&ledger, 1, 62, 100));
    assert(mi_seq_attach_locks(&ledger, 1, 0, 0));
    const uint32_t *packet = mt_prepare(&transport, &ledger, revisions, 0);
    assert(packet && (packet[1] & MT_LOCKED) && transport.lock_valid && transport.lock_count == 2);
    assert(transport.locks[0] == pair[0] && transport.locks[1] == pair[1]);
    uint32_t side[ML_WORDS], n = 99, source_valid = 99, sound_controls = 99;
    uint16_t decoded[MI_LOCKS] = {0}, source_out[MI_SOURCE_VALUES] = {0}, sound_tune = 99;
    assert(ml_encode(&transport, packet, side));
    scene_frames(&transport, side);
    assert(ml_decode(side, packet, decoded, &n, source_out, &source_valid, &sound_controls,
                     &sound_tune) &&
           n == 2 && !source_valid && !sound_controls && !sound_tune && decoded[0] == pair[0] &&
           decoded[1] == pair[1]);
    side[5] ^= 1;
    n = 99;
    assert(!ml_decode(side, packet, decoded, &n, source_out, &source_valid, &sound_controls,
                      &sound_tune) &&
           n == 99);
    side[5] ^= 1;
    uint32_t wrong[MT_WORDS];
    for (unsigned i = 0; i < MT_WORDS; ++i)
        wrong[i] = packet[i];
    ++wrong[3];
    assert(!ml_decode(side, wrong, decoded, &n, source_out, &source_valid, &sound_controls,
                      &sound_tune) &&
           n == 99);
    assert(!ml_encode(&transport, wrong, side));
    uint32_t message = packet[3];
    assert(mt_prepare(&transport, &ledger, revisions, 1)[3] == message &&
           transport.locks[1] == pair[1]);
    assert(mt_ack(&transport, &ledger, ledger.epoch, message));
    packet = mt_prepare(&transport, &ledger, revisions, 2);
    assert(packet && !(packet[1] & MT_LOCKED) && !transport.lock_valid); /* previous note-off */
    assert(mt_ack(&transport, &ledger, ledger.epoch, packet[3]));
    packet = mt_prepare(&transport, &ledger, revisions, 3);
    assert(packet && transport.lock_valid && transport.lock_count == 0);
    assert(mt_ack(&transport, &ledger, ledger.epoch, packet[3]) && !ledger.count);
    mi_init(&ledger);
    mt_init(&transport);
    assert(mi_route(&ledger, MI_PANEL, 0, 1, 1, 0) == 0 && mi_seq_trig(&ledger, 1, 60, 100));
    uint16_t wave = (uint16_t)((34u << 10) | 7u), source[MI_SOURCE_VALUES];
    for (unsigned i = 0; i < MI_SOURCE_VALUES; ++i)
        source[i] = (uint16_t)(10 + i);
    assert(mi_seq_attach_locks(&ledger, 1, &wave, 1));
    assert(mi_seq_attach_source(&ledger, 1, source));
    packet = mt_prepare(&transport, &ledger, revisions, 0);
    assert(packet && ml_encode(&transport, packet, side));
    assert(ml_decode(side, packet, decoded, &n, source_out, &source_valid, &sound_controls,
                     &sound_tune) &&
           source_valid && n == 1 && !sound_controls && !sound_tune);
    for (unsigned i = 0; i < MI_SOURCE_VALUES; ++i)
        assert(source_out[i] == source[i]);

    /* The DSP sideband carries only DSP locks: chord-note IDs stay on the CF. */
    mi_init(&ledger);
    mt_init(&transport);
    assert(mi_route(&ledger, MI_PANEL, 0, 1, 1, 0) == 0 && mi_seq_trig(&ledger, 1, 67, 100));
    uint16_t mixed[3] = {(uint16_t)((53u << 10) | 41u), (uint16_t)((2u << 10) | 84u),
                         (uint16_t)((54u << 10) | 45u)};
    assert(mi_seq_attach_locks(&ledger, 1, mixed, 3));
    packet = mt_prepare(&transport, &ledger, revisions, 0);
    assert(packet && transport.lock_valid && transport.lock_count == 1 &&
           transport.locks[0] == mixed[1]);
    assert(ml_encode(&transport, packet, side) &&
           ml_decode(side, packet, decoded, &n, source_out, &source_valid, &sound_controls,
                     &sound_tune));
    assert(n == 1 && decoded[0] == mixed[1]);

    /* A full source preset and all five explicit locks survive shared-queue
     * batching, transport retry and validation of the unchanged frame size. */
    mi_init(&ledger);
    mt_init(&transport);
    IsnSnapshot sound = {
        .valid = 1,
        .count = MI_LOCKS,
        .source_valid = 1,
        .lanes = 3,
        .locks = {wave, (3u << 10) | 26u, (15u << 10) | 17u, (40u << 10) | 17u, (49u << 10) | 88u},
        .source = {127, 3, 77, 12, 15, 89, 124, 127, 100, 87, 200, 100, 2, 99, 15, 200, 55},
        .sound_tune = 0x7c00,
        .sound_controls =
            MI_SOUND_VALID | 7u | (127u << 3) | (63u << 10) | (97u << 17) | (126u << 24)};
    IsnSnapshot next = sound;
    next.sound_tune = 0x400;
    isn_sync(&shared, 1, ledger.epoch, ledger.generations[1]);
    assert(isn_submit_locked(&shared, 1, 60, 100, 1, 0, &sound));
    assert(isn_submit_locked(&shared, 2, 67, 100, 1, 0, &next));
    packet = mt_prepare_mapped(&transport, &ledger, revisions, 0, shared_snapshot);
    assert(packet && ((packet[1] >> 8) & 15u) == 1 && ml_encode(&transport, packet, side));
    assert(ml_decode(side, packet, decoded, &n, source_out, &source_valid, &sound_controls,
                     &sound_tune) &&
           n == MI_LOCKS && source_valid && sound_controls == sound.sound_controls &&
           sound_tune == sound.sound_tune);
    for (unsigned i = 0; i < MI_LOCKS; ++i)
        assert(decoded[i] == sound.locks[i]);
    for (unsigned i = 0; i < MI_SOURCE_VALUES; ++i)
        assert(source_out[i] == sound.source[i]);
    side[7] ^= 1u << 16; /* Change the bank's selected wave, keeping the WAVE p-lock. */
    check_sideband(side);
    assert(!ml_decode(side, packet, decoded, &n, source_out, &source_valid, &sound_controls,
                      &sound_tune) &&
           sound_controls == sound.sound_controls && sound_tune == sound.sound_tune);
    assert(mt_prepare_mapped(&transport, &ledger, revisions, 1, shared_snapshot) == packet &&
           ml_encode(&transport, packet, side));
    side[8] &= ~(0x7fffu << 7);
    check_sideband(side);
    assert(!ml_decode(side, packet, decoded, &n, source_out, &source_valid, &sound_controls,
                      &sound_tune));
    assert(mt_ack(&transport, &ledger, ledger.epoch, packet[3]));
    packet = mt_prepare_mapped(&transport, &ledger, revisions, 2, shared_snapshot);
    assert(packet && ml_encode(&transport, packet, side));
    assert(ml_decode(side, packet, decoded, &n, source_out, &source_valid, &sound_controls,
                     &sound_tune) &&
           sound_tune == next.sound_tune);

    /* Equal Sound banks do not merge different native live gestures.
     * The ticket is authenticated and retained on retransmission. */
    mt_init(&transport);
    mi_init(&ledger);
    shared = (IsnQueue){0};
    isn_sync(&shared, 1, ledger.epoch, ledger.generations[1]);
    IsnSnapshot chord = {.valid = 1, .lanes = 1, .glide_ticket = 42};
    assert(isn_submit_locked(&shared, 1, 60, 100, 1, 0, &chord));
    assert(isn_submit_locked(&shared, 2, 64, 100, 1, 0, &chord));
    chord.glide_ticket = 44;
    assert(isn_submit_locked(&shared, 3, 67, 100, 1, 0, &chord));
    assert(isn_glide_ticket(&shared) == 42);
    packet = mt_prepare_mapped(&transport, &ledger, revisions, 0, shared_snapshot);
    assert(packet && ((packet[1] >> 8) & 15u) == 2 && ml_encode(&transport, packet, side));
    assert(side[4] >> 24 == 42 && isn_glide_ticket(&shared) == 44);
    side[4] ^= 1u << 24;
    assert(!ml_decode(side, packet, decoded, &n, source_out, &source_valid, &sound_controls,
                      &sound_tune));
    assert(mt_prepare_mapped(&transport, &ledger, revisions, 1, shared_snapshot) == packet &&
           ml_encode(&transport, packet, side) && (side[4] >> 24) == 42);
    assert(mt_ack(&transport, &ledger, ledger.epoch, packet[3]));
    packet = mt_prepare_mapped(&transport, &ledger, revisions, 2, shared_snapshot);
    assert(packet && ((packet[1] >> 8) & 15u) == 1 && ml_encode(&transport, packet, side));
    assert(side[4] >> 24 == 44);
    assert(ml_decode(side, packet, decoded, &n, source_out, &source_valid, &sound_controls,
                     &sound_tune));

    /* A source-only SYNC lock carries choice 8 in the existing pair value.
     * Sound locks use the reserved wire bit and preserve the 15-bit tune. */
    mt_init(&transport);
    mi_init(&ledger);
    assert(mi_route(&ledger, MI_PANEL, 0, 1, 1, 0) == 0 && mi_seq_trig(&ledger, 1, 72, 100));
    uint16_t sync_locks[] = {(34u << 10) | 8u, (ILP_SYNC_AMOUNT << 10) | 127u};
    assert(mi_seq_attach_locks(&ledger, 1, sync_locks, 2));
    assert(mi_seq_attach_source(&ledger, 1, source));
    packet = mt_prepare(&transport, &ledger, revisions, 0);
    assert(packet && ml_encode(&transport, packet, side) && !(side[16] >> 31));
    assert(ml_decode(side, packet, decoded, &n, source_out, &source_valid, &sound_controls,
                     &sound_tune) &&
           source_valid && n == 2 && decoded[0] == sync_locks[0] && decoded[1] == sync_locks[1] &&
           !sound_controls && !sound_tune);
    transport.sound_controls = MI_SOUND_VALID | (26u << 3);
    transport.sound_tune = MI_SOUND_SYNC_TUNE | 0x6740;
    assert(ml_encode(&transport, packet, side) && (side[16] >> 31));
    assert(ml_decode(side, packet, decoded, &n, source_out, &source_valid, &sound_controls,
                     &sound_tune) &&
           mi_sound_wave(sound_controls, sound_tune) == 8 && sound_tune == transport.sound_tune &&
           sound_controls == transport.sound_controls);
    side[7] |= 1u << 16;
    check_sideband(side);
    assert(!ml_decode(side, packet, decoded, &n, source_out, &source_valid, &sound_controls,
                      &sound_tune));
    return 0;
}
