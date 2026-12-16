#include <assert.h>
#include <stdlib.h>

/* Exercise the real loader and clipboard picker without mapping ColdFire addresses on the host. */
#include "../src/track-pattern-fw.c"

static uint8_t record[TK_NATIVE_RECORD_BYTES];
static unsigned allocations;
static bool fail_allocations;
static unsigned freed;
static uint8_t fx[] = {'R', 'T', 'L', 'K', 0, 1, 42};
static bool with_fx;
static unsigned fx_loads;

uint32_t rattle_lock_entry(uint32_t address, uint32_t writer, const uint8_t **bytes)
{
    (void)address;
    (void)writer;
    *bytes = fx;
    return with_fx ? sizeof fx : 0;
}

void rattle_lock_load(uint32_t address, uint32_t source, uint32_t result)
{
    (void)address;
    (void)source;
    assert(result & 0xff);
    ++fx_loads;
}

void *tk_fw_alloc(uint32_t size)
{
    ++allocations;
    return fail_allocations ? NULL : malloc(size);
}

void tk_fw_free(void *memory)
{
    ++freed;
    free(memory);
}

uint32_t dkrt_irq_mask(void)
{
    return 0;
}

void dkrt_irq_restore(uint32_t saved)
{
    (void)saved;
}

uint32_t dkrt_blocks(void)
{
    return 0;
}

uintptr_t tk_fw_project(void)
{
    return 0;
}

static void clipboard_prefers_free_slots(void)
{
    /* All occupied, with the oldest pre-wrap attachment above a recently reused slot. */
    age = 3;
    for (unsigned i = 0; i < TEMPORARIES; ++i) {
        temporary[i].address = 0x40000000u + i * PATTERN_BYTES;
        temporary[i].age = age - i;
    }
    uint32_t next = 0x40000000u + TEMPORARIES * PATTERN_BYTES;
    Temporary *oldest = &temporary[TEMPORARIES - 1];
    assert(temporary_slot(next) == oldest);
    tk_pattern_cleared(temporary[1].address, PATTERN_BYTES);
    assert(temporary_slot(next) == &temporary[1]);
    assert(temporary_slot(oldest->address) == oldest);
    memset(temporary, 0, sizeof temporary);
    age = 0;
}

static void rattle_only_load(void)
{
    /* Entries after TKPT are opaque to the keyboard. */
    assert(tk_record_write_parts(record, NULL, 0, fx, sizeof fx));
    unsigned before = allocations;
    tk_pattern_fw_dirty(PROJECT_PATTERNS);
    uint32_t stale = tk_pattern_fw_generation(PROJECT_PATTERNS);
    tk_pattern_fw_load(PROJECT_PATTERNS, record, 1, 0);
    assert(write_work_record(record, PROJECT_PATTERNS, 0, stale) == WORK_RETRY);
    assert(fx_loads == 1 && allocations == before && !tk_pattern_fw_existing(PROJECT_PATTERNS));

    /* A reused project slot must also lose any previous keyboard settings. */
    TkPattern *p = tk_pattern_fw_get(PROJECT_PATTERNS);
    assert(p);
    p->tracks[0].params.arp = true;
    assert(tk_pattern_has_track(p, 0));
    tk_pattern_fw_load(PROJECT_PATTERNS, record, 1, 0);
    assert(!tk_pattern_has_track(tk_pattern_fw_existing(PROJECT_PATTERNS), 0));
    memset(record, 0, sizeof record);
}

static void empty_record(uint8_t *dest)
{
    memset(dest, 0, TK_NATIVE_RECORD_BYTES);
    memset(dest + TK_NATIVE_LOCKS_OFFSET, 0xff, TK_NATIVE_LOCK_STRIDE * TK_NATIVE_LOCKS);
}

static uint8_t output[TK_NATIVE_RECORD_BYTES];

static void unreadable_record_roundtrip(void)
{
    uint32_t address = PROJECT_PATTERNS;
    uint32_t second = address + PATTERN_BYTES;
    uint8_t payload[TK_NATIVE_TAIL_PAYLOAD + 50] = "TKPT\x09";
    payload[sizeof payload - 1] = 77;
    empty_record(record);
    with_fx = true;
    assert(tk_record_write_parts(record, payload, sizeof payload, fx, sizeof fx));
    tk_pattern_fw_dirty(address);
    uint32_t stale = tk_pattern_fw_generation(address);
    tk_pattern_fw_load(address, record, 1, 0);
    assert(tk_pattern_fw_work_poll(address, 0) == TK_WORK_READ_ONLY);
    assert(!tk_pattern_fw_get(address) && !tk_pattern_fw_peek(address));
    assert(!tk_pattern_fw_paste_allowed(address, second));
    assert(!tk_pattern_has_track(tk_pattern_fw_read(address), 0));

    /* A freshly serialized record need not have the same free locks. */
    memset(record, 0, sizeof record);
    empty_record(output);
    memset(output + TK_NATIVE_LOCKS_OFFSET, 17, TK_NATIVE_LOCK_STRIDE);
    fx[6] = 99;
    assert(tk_pattern_fw_save(output, address, 1) == 1);
    assert(tk_record_matches(output, payload, sizeof payload));
    assert(output[TK_NATIVE_LOCKS_OFFSET + 2] == 17);
    uint8_t lock;
    assert(tk_record_entry(output, "RTLK", &lock, 1) == 1 && lock == 99);

    /* Old queued work cannot race a load. A later RATTLE edit must retain TKPT. */
    empty_record(output);
    assert(write_work_record(output, address, 0, stale) == WORK_RETRY);
    tk_pattern_fw_dirty(address);
    fx[6] = 67;
    assert(write_work_record(output, address, 0, tk_pattern_fw_generation(address)) ==
           WORK_WRITTEN);
    assert(tk_record_matches(output, payload, sizeof payload));
    assert(tk_record_entry(output, "RTLK", &lock, 1) == 1 && lock == 67);

    /* A record with room for just TKPT cannot drop RATTLE to make it fit. */
    uint8_t crowded[TK_NATIVE_TAIL_PAYLOAD] = "TKPT\x09";
    memset(record, 0, sizeof record);
    assert(tk_record_write(record, crowded, sizeof crowded));
    tk_pattern_fw_load(second, record, 1, 0);
    assert(!tk_pattern_fw_save(record, second, 1));
    assert(tk_record_matches(record, crowded, sizeof crowded));
    tk_pattern_fw_reset(second);
    reclaim();

    /* Pattern copies retain their own reference even after clearing the source. */
    tk_pattern_copied(second, address, PATTERN_BYTES);
    tk_pattern_cleared(address, PATTERN_BYTES);
    unsigned before = freed;
    reclaim();
    assert(freed == before);
    empty_record(output);
    assert(tk_pattern_fw_save(output, second, 1) == 1);
    assert(tk_record_matches(output, payload, sizeof payload));
    tk_pattern_cleared(second, PATTERN_BYTES);
    reclaim();
    assert(freed == before + 1);
    with_fx = false;
    assert(tk_pattern_fw_save(output, second, 1) == 1);
    assert(!tk_record_matches(output, payload, sizeof payload));
    assert(tk_pattern_fw_get(address));
}

static void damaged_record_and_recovery(void)
{
    uint32_t address = PROJECT_PATTERNS + 2 * PATTERN_BYTES;
    static TkPattern pattern;
    tk_pattern_init(&pattern);
    pattern.tracks[0].params.arp = true;
    uint8_t bytes[TK_PATTERN_BYTES];
    size_t n = tk_pattern_encode_into(&pattern, bytes, sizeof bytes);
    assert(n > TK_PATTERN_HEADER);
    bytes[8] ^= 1; /* checksum */
    empty_record(record);
    assert(tk_record_write(record, bytes, n));
    tk_pattern_fw_load(address, record, 1, 0);
    assert(tk_pattern_fw_work_poll(address, 0) == TK_WORK_READ_ONLY);
    empty_record(output);
    assert(tk_pattern_fw_save(output, address, 1) == 1);
    assert(tk_record_matches(output, bytes, n));

    bytes[8] ^= 1;
    assert(tk_record_write(record, bytes, n));
    tk_pattern_fw_load(address, record, 0, 0); /* native load failed */
    assert(!tk_pattern_fw_get(address));
    tk_pattern_fw_load(address, record, 1, 0);
    TkPattern *restored = tk_pattern_fw_get(address);
    assert(restored && restored->tracks[0].params.arp);
    assert(tk_pattern_fw_save(output, address, 1) == 1);
    assert(tk_record_matches(output, bytes, n));

    /* With no space even for an opaque copy, fail closed in both writers. */
    unsigned index = 3;
    uint32_t other = PROJECT_PATTERNS + index * PATTERN_BYTES;
    fail_allocations = true;
    tk_pattern_fw_load(other, record, 1, 0);
    fail_allocations = false;
    assert(tk_pattern_fw_work_poll(other, 0) == TK_WORK_SAVE_BLOCKED);
    assert(!tk_pattern_fw_get(other));
    assert(!tk_pattern_fw_save(output, other, 1));
    assert(write_work_record(output, other, index, tk_pattern_fw_generation(other)) ==
           WORK_BLOCKED);
    assert(tk_record_matches(output, bytes, n));
    tk_pattern_fw_load(other, record, 1, 0);
    assert(tk_pattern_fw_get(other)->tracks[0].params.arp);

    /* A truncated nonempty extension must never be treated as absent. */
    record[TK_NATIVE_TAIL_OFFSET + 4] = 255;
    tk_pattern_fw_load(other, record, 1, 0);
    assert(!tk_pattern_fw_save(output, other, 1));
    assert(tk_record_matches(output, bytes, n));
    tk_pattern_fw_reset(other);
    assert(tk_pattern_fw_save(output, other, 1) == 1);
    assert(tk_record_read(output, bytes, sizeof bytes) == 0);
}

int main(void)
{
    clipboard_prefers_free_slots();
    rattle_only_load();
    unreadable_record_roundtrip();
    damaged_record_and_recovery();
}
