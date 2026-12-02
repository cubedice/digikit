#include "track-pattern-fw.h"

#include "dkrt.h"
#include "track-memory.h"
#include "track-record.h"

enum {
    PATTERNS = 128,
    TEMPORARIES = 16,
    PATTERN_BYTES = 0x1db8c,
    TRACK_BYTES = 0x6a5,
    PROJECT_PATTERNS = 0x41776cb8,
    /* The firmware's working copy of the project: the arena that its boot record holds, that its power-off writer stores and that a
     * boot restores (finding 40). Project pattern i has its v4 record at WORK_RECORDS + i * WORK_RECORD_BYTES, the record's first
     * word the version 4 (finding 374). */
    WORK_ARENA = 0x4099d588,
    WORK_ARENA_BYTES = 0xdd9714,
    WORK_RECORDS = 0x310,
    WORK_RECORD_BYTES = 0x15c00,
    WORK_RECORD_VERSION = 4,
};

typedef struct {
    uint32_t address, age, seal, bytes;
    TkPattern *pattern;
} Temporary;

extern uint32_t dkrt_irq_mask(void);
extern void dkrt_irq_restore(uint32_t sr);
extern void *tk_fw_alloc(uint32_t size);
extern void tk_fw_free(void *memory);
extern uintptr_t tk_fw_project(void);

static TkPattern *pattern_slots[PATTERNS];
static Temporary temporary[TEMPORARIES];
static uint8_t *record_bytes;
/* The working-copy writer's own encoding: the save hook's buffer is the firmware's save task's. */
static uint8_t *work_bytes;
static volatile uint32_t revision;
static uint32_t age;

volatile uint32_t tk_storage_info[5]; /* loads, saves, copies, full records, allocation failures */
/* The typed entries after the TKPT record (track-record.h): written, left out because they did not fit beside it, loaded. */
volatile uint32_t tk_entry_info[3];

/* core/rattle's entry ("RTTL", finding 384): its payload for a pattern's native data, and its loader, the pattern reset and the
 * track clear. core/rattle may be missing from the image. */
extern uint32_t rattle_pattern_entry(uint32_t address, uint8_t *out, uint32_t capacity)
    __attribute__((weak));
extern void rattle_pattern_load(uint32_t address, const uint8_t *entry, uint32_t bytes)
    __attribute__((weak));
extern void rattle_pattern_reset(uint32_t address) __attribute__((weak));
extern void rattle_track_clear(uint32_t track, uint32_t address) __attribute__((weak));

enum { RATTLE_PAYLOAD = 128 };
/* the entry of the record writer, of the working-copy writer and of the loader (three tasks) */
static uint8_t save_entry[TK_ENTRY_HEADER + RATTLE_PAYLOAD],
    work_entry[TK_ENTRY_HEADER + RATTLE_PAYLOAD], load_entry[RATTLE_PAYLOAD];
volatile uint32_t
    tk_work_info[3]; /* working-copy writes, no record there, settings that did not fit */

static int slot(uint32_t address)
{
    uint32_t offset = address - PROJECT_PATTERNS;
    if (offset >= PATTERNS * PATTERN_BYTES || offset % PATTERN_BYTES)
        return -1;
    return (int)(offset / PATTERN_BYTES);
}

static uint32_t seal(uint32_t address, uint32_t bytes)
{
    const uint8_t *native = (const uint8_t *)(uintptr_t)address;
    uint32_t h = 2166136261u;
    for (unsigned i = 0; i < 64; ++i)
        h = (h ^ native[i]) * 16777619u;
    for (unsigned i = bytes - 44; i < bytes - 4; ++i)
        h = (h ^ native[i]) * 16777619u;
    return h;
}

/* RATTLE's entry for the pattern at `address`, tag and length included; 0 bytes when it has none. */
static size_t rattle_entry(uint32_t address, uint8_t *out)
{
    uint32_t n = rattle_pattern_entry
                     ? rattle_pattern_entry(address, out + TK_ENTRY_HEADER, RATTLE_PAYLOAD)
                     : 0;
    if (!n)
        return 0;
    memcpy(out, "RTTL", 4);
    out[4] = (uint8_t)(n >> 8);
    out[5] = (uint8_t)n;
    return TK_ENTRY_HEADER + n;
}

/* The keyboard's record and the entries after it; the keyboard's alone when both do not fit. */
static bool write_record(uint8_t *record, const uint8_t *data, size_t size, const uint8_t *extra,
                         size_t extra_size)
{
    if (tk_record_write_parts(record, data, size, extra, extra_size)) {
        if (extra_size)
            ++tk_entry_info[0];
        return true;
    }
    if (!extra_size || !tk_record_write_parts(record, data, size, NULL, 0))
        return false;
    ++tk_entry_info[1];
    return true;
}

static bool temporary_address(uint32_t address, uint32_t bytes)
{
    return address >= 0x40000000u && address <= 0x48000000u - bytes &&
           (bytes == TRACK_BYTES || !(address & 1u));
}

static Temporary *find_temporary(uint32_t address)
{
    for (unsigned i = 0; i < TEMPORARIES; ++i)
        if (temporary[i].address == address)
            return &temporary[i];
    return NULL;
}

static TkPattern *lookup(uint32_t address, uint32_t bytes)
{
    int index = bytes == PATTERN_BYTES ? slot(address) : -1;
    if (index >= 0)
        return pattern_slots[index];
    Temporary *t = find_temporary(address);
    return t && t->bytes == bytes && t->seal == seal(address, bytes) ? t->pattern : NULL;
}

static void *allocate(uint32_t size)
{
    uint32_t sr = dkrt_irq_mask();
    dkrt_irq_restore(sr);
    if (sr & 0x0700u)
        return NULL;
    void *p = tk_fw_alloc(size);
    if (!p)
        ++tk_storage_info[4];
    return p;
}

TkPattern *tk_pattern_fw_get(uint32_t address)
{
    int index = slot(address);
    if (index < 0)
        return NULL;
    if (pattern_slots[index])
        return pattern_slots[index];
    TkPattern *p = allocate(sizeof *p);
    if (!p)
        return NULL;
    tk_pattern_init(p);
    uint32_t sr = dkrt_irq_mask();
    if (!pattern_slots[index]) {
        pattern_slots[index] = p;
        p = NULL;
    }
    TkPattern *result = pattern_slots[index];
    dkrt_irq_restore(sr);
    if (p)
        tk_fw_free(p);
    return result;
}

const TkPattern *tk_pattern_fw_existing(uint32_t address)
{
    int index = slot(address);
    return index < 0 ? NULL : pattern_slots[index];
}

uint32_t tk_pattern_fw_revision(void)
{
    return revision;
}

uint32_t tk_pattern_fw_selected(void)
{
    uintptr_t project = tk_fw_project();
    uint32_t index = project ? *(const volatile uint32_t *)(project + 0x138u) : UINT32_MAX;
    return index < PATTERNS ? PROJECT_PATTERNS + index * PATTERN_BYTES : 0;
}

bool tk_pattern_fw_note_step(uint32_t address, uint8_t track, uint8_t step)
{
    if (slot(address) < 0 || track >= TK_TRACKS || step >= TK_STEPS)
        return false;
    const volatile uint8_t *native =
        (const volatile uint8_t *)(uintptr_t)(address + TRACK_BYTES * track);
    uint8_t flags = native[2u * step + 1u];
    if (!(flags & 1u))
        return false;
    /* The stock builder at 0x400d6ae0 resolves note-enable bit 7 from
     * track defaults unless the step's override bit 11 is present. */
    uint8_t note = native[2u * step] & 8u ? flags : native[0x483];
    return (note & 0x80u) != 0;
}

static TkPattern *destination(uint32_t address, uint32_t bytes)
{
    if (bytes == PATTERN_BYTES && slot(address) >= 0)
        return tk_pattern_fw_get(address);
    if (!temporary_address(address, bytes))
        return NULL;
    Temporary *t = find_temporary(address);
    if (!t) {
        t = &temporary[0];
        for (unsigned i = 1; i < TEMPORARIES; ++i)
            if (age - temporary[i].age >= age - t->age || !temporary[i].address)
                t = &temporary[i];
    }
    if (!t->pattern)
        t->pattern = allocate(sizeof *t->pattern);
    if (!t->pattern)
        return NULL;
    if (bytes == TRACK_BYTES && (t->address != address || t->bytes != bytes))
        tk_pattern_init(t->pattern);
    t->address = address;
    t->age = ++age;
    t->seal = seal(address, bytes);
    t->bytes = bytes;
    return t->pattern;
}

void tk_pattern_fw_reset(uint32_t address)
{
    uint32_t sr = dkrt_irq_mask();
    int index = slot(address);
    if (index >= 0) {
        if (pattern_slots[index]) {
            tk_pattern_init(pattern_slots[index]);
            ++revision;
        }
    } else {
        Temporary *t = find_temporary(address);
        if (t)
            t->address = 0;
    }
    dkrt_irq_restore(sr);
}

TkPattern *tk_pattern_fw_peek(uint32_t address)
{
    return lookup(address, PATTERN_BYTES);
}

void tk_pattern_fw_changed(void)
{
    uint32_t sr = dkrt_irq_mask();
    ++revision;
    dkrt_irq_restore(sr);
}

uint32_t tk_pattern_fw_track_base(uint32_t address, uint8_t *track)
{
    uint32_t offset = address - PROJECT_PATTERNS;
    if (offset >= PATTERNS * PATTERN_BYTES)
        return 0;
    uint32_t position = offset % PATTERN_BYTES;
    if (position >= TK_TRACKS * TRACK_BYTES || position % TRACK_BYTES)
        return 0;
    *track = (uint8_t)(position / TRACK_BYTES);
    return address - position;
}

void tk_pattern_fw_track_clear(uint32_t track, uint32_t address)
{
    uint8_t known;
    uint32_t base = tk_pattern_fw_track_base(address, &known);
    if (!base || known != track)
        return;
    uint32_t sr = dkrt_irq_mask();
    TkPattern *p = lookup(base, PATTERN_BYTES);
    if (tk_pattern_has_track(p, known)) {
        tk_pattern_copy_track(p, known, NULL, 0);
        ++revision;
    }
    dkrt_irq_restore(sr);
}

static void track_copied(uint32_t to, uint32_t from)
{
    uint8_t source_track = 0, target_track = 0;
    uint32_t source_base = tk_pattern_fw_track_base(from, &source_track);
    uint32_t target_base = tk_pattern_fw_track_base(to, &target_track);
    if (!source_base && !target_base)
        return;
    const TkPattern *src =
        source_base ? lookup(source_base, PATTERN_BYTES) : lookup(from, TRACK_BYTES);
    if (!tk_pattern_has_track(src, source_track)) {
        if (target_base) {
            tk_pattern_fw_track_clear(target_track, to);
        } else {
            Temporary *t = find_temporary(to);
            if (t)
                t->address = 0;
        }
        return;
    }
    TkPattern *dst =
        target_base ? destination(target_base, PATTERN_BYTES) : destination(to, TRACK_BYTES);
    if (!dst)
        return;
    uint32_t sr = dkrt_irq_mask();
    if (tk_pattern_copy_track(dst, target_track, src, source_track)) {
        ++tk_storage_info[2];
    } else {
        /* Stock has completed the paste. Discard the superseded attachment
         * if the new track exceeds the destination pattern's bounded storage.
         */
        tk_pattern_copy_track(dst, target_track, NULL, 0);
        ++tk_storage_info[3];
    }
    if (target_base)
        ++revision;
    dkrt_irq_restore(sr);
}

void tk_pattern_copied(uint32_t to, uint32_t from, uint32_t bytes)
{
    if (from == to)
        return;
    if (bytes == TRACK_BYTES) {
        track_copied(to, from);
        return;
    }
    if (bytes != PATTERN_BYTES)
        return;
    TkPattern *src = lookup(from, PATTERN_BYTES);
    if (!src || tk_pattern_encoded_size(src) == TK_PATTERN_HEADER) {
        tk_pattern_fw_reset(to);
        return;
    }
    TkPattern *dst = destination(to, PATTERN_BYTES);
    if (!dst || dst == src)
        return;
    uint32_t sr = dkrt_irq_mask();
    *dst = *src;
    if (slot(to) >= 0)
        ++revision;
    ++tk_storage_info[2];
    dkrt_irq_restore(sr);
}

void tk_pattern_cleared(uint32_t address, uint32_t bytes)
{
    if (bytes == PATTERN_BYTES)
        tk_pattern_fw_reset(address);
}

static bool ensure_record(void)
{
    if (record_bytes)
        return true;
    uint8_t *memory = allocate(TK_PATTERN_BYTES);
    if (!memory)
        return false;
    uint32_t sr = dkrt_irq_mask();
    if (!record_bytes) {
        record_bytes = memory;
        memory = NULL;
    }
    dkrt_irq_restore(sr);
    if (memory)
        tk_fw_free(memory);
    return true;
}

uint32_t tk_pattern_fw_save(uint8_t *record, uint32_t address, uint32_t result)
{
    if (!(result & 0xffu))
        return result;
    const TkPattern *p = lookup(address, PATTERN_BYTES);
    if (p && !ensure_record())
        return 0;
    size_t extra = rattle_entry(address, save_entry);
    uint32_t sr = dkrt_irq_mask();
    size_t size = p ? tk_pattern_encoded_size(p) : 0;
    if (size == TK_PATTERN_HEADER)
        size = 0;
    bool valid = (!size || tk_pattern_encode(p, record_bytes, size)) &&
                 write_record(record, record_bytes, size, save_entry, extra);
    if (!valid)
        ++tk_storage_info[3];
    else if (size)
        ++tk_storage_info[1];
    dkrt_irq_restore(sr);
    return valid ? result : 0;
}

/* A track keyboard edit changes no stock byte, so the firmware never serializes the pattern into its working copy again, and a power
 * cycle brings back the settings of the last time it did (finding 374). This writes them into the pattern's record there, as the
 * save hook writes them into a record the firmware serializes. The encoding runs with interrupts enabled; only the write into the
 * record is masked, so that the firmware's save task cannot interleave with it (a later serialization of the pattern runs the save
 * hook, which writes the same settings). */
bool tk_pattern_fw_work_write(uint32_t address)
{
    int index = slot(address);
    if (index < 0)
        return false;
    uint32_t at = (uint32_t)WORK_ARENA + (uint32_t)WORK_RECORDS +
                  (uint32_t)index * (uint32_t)WORK_RECORD_BYTES;
    if (at + (uint32_t)WORK_RECORD_BYTES > (uint32_t)WORK_ARENA + (uint32_t)WORK_ARENA_BYTES ||
        *(const volatile uint32_t *)(uintptr_t)at != WORK_RECORD_VERSION) {
        ++tk_work_info[1];
        return false;
    }
    if (!work_bytes) {
        work_bytes = allocate(TK_PATTERN_BYTES);
        if (!work_bytes) {
            ++tk_storage_info[4];
            return false;
        }
    }
    const TkPattern *p = lookup(address, PATTERN_BYTES);
    size_t size = p ? tk_pattern_encoded_size(p) : 0;
    if (size == TK_PATTERN_HEADER)
        size = 0;
    size_t extra = rattle_entry(address, work_entry);
    bool valid = !size || tk_pattern_encode(p, work_bytes, size);
    if (valid) {
        uint32_t sr = dkrt_irq_mask();
        valid = write_record((uint8_t *)(uintptr_t)at, work_bytes, size, work_entry, extra);
        dkrt_irq_restore(sr);
    }
    ++tk_work_info[valid ? 0 : 2];
    return valid;
}

/* The entries after the keyboard's record: RATTLE's, or none (the pattern has no RATTLE values then). */
static void load_entries(uint32_t address, const uint8_t *record)
{
    if (!rattle_pattern_load)
        return;
    size_t n = tk_record_entry(record, "RTTL", load_entry, sizeof load_entry);
    if (n)
        ++tk_entry_info[2];
    rattle_pattern_load(address, n ? load_entry : NULL, (uint32_t)n);
}

void tk_pattern_fw_load(uint32_t address, const uint8_t *record, uint32_t result)
{
    if (!(result & 0xffu))
        return;
    load_entries(address, record);
    if (!tk_bytes_equal(record + TK_NATIVE_TAIL_OFFSET, "TKR1", 4) || !ensure_record()) {
        tk_pattern_fw_reset(address);
        return;
    }
    TkPattern *p = destination(address, PATTERN_BYTES);
    if (!p)
        return;
    uint32_t sr = dkrt_irq_mask();
    size_t size = tk_record_read(record, record_bytes, TK_PATTERN_BYTES);
    if (size && tk_pattern_decode(p, record_bytes, size)) {
        ++tk_storage_info[0];
        if (slot(address) >= 0)
            ++revision;
    } else {
        tk_pattern_fw_reset(address);
    }
    dkrt_irq_restore(sr);
}

/* The native pattern reset's hook (track-pattern-hooks.s): the keyboard's settings and RATTLE's. */
void tk_pattern_fw_reset_hook(uint32_t address)
{
    tk_pattern_fw_reset(address);
    if (rattle_pattern_reset)
        rattle_pattern_reset(address);
}

/* The native track clear's hook (track-pattern-hooks.s). */
void tk_pattern_fw_track_clear_hook(uint32_t track, uint32_t address)
{
    tk_pattern_fw_track_clear(track, address);
    if (rattle_track_clear)
        rattle_track_clear(track, address);
}
