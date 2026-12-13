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
    WORK_QUIET_BLOCKS = 3000u,
    WORK_RETRY_BLOCKS = 1500u,
    WORK_LOOK_BLOCKS = 375u,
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

typedef struct {
    uint32_t generation, next_attempt;
    bool pending, attempted, warned;
} PatternEdit;

typedef struct {
    TkPattern pattern;
    size_t size;
    uint8_t bytes[];
} PatternLoad;

static TkPattern *pattern_slots[PATTERNS];
static const TkPattern *pristine;
static PatternEdit edits[PATTERNS];
static uint16_t pending_count;
static uint8_t work_cursor;
static uint32_t work_checked, work_selected;
static volatile enum TkWorkNotice paste_failure;

static Temporary temporary[TEMPORARIES];
static uint8_t *record_bytes;
/* The working-copy writer's own encoding: the save hook's buffer is the firmware's save task's. */
static uint8_t *work_bytes;
static volatile uint32_t revision;
static uint32_t age;

volatile uint32_t tk_storage_info[5]; /* loads, saves, copies, full records, allocation failures */
/* The typed entries after the TKPT record (track-record.h): written, left out because they did not fit beside it, loaded. */
volatile uint32_t tk_entry_info[3];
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

/* core/rattle (docs/plans/rattle-track-fx.md, step 4f; findings 389 and 391): its lock entry RTLK after the TKPT record, built with
 * interrupts enabled in a buffer of the writer's own and written with them masked, and the rebuild of its lock lanes from a loaded
 * record. Optional: none without core/rattle. (Its pattern entry RTTL of finding 384 went with step 4c.) */
extern uint32_t rattle_lock_entry(uint32_t pattern, uint32_t writer, const uint8_t **bytes)
    __attribute__((weak));
extern void rattle_lock_load(uint32_t pattern, uint32_t record, uint32_t result)
    __attribute__((weak));

/* The entries after the TKPT record of the pattern at `address`, for the save hook (EXTRA_SAVE, the firmware's save task) or the
 * working-copy writer (EXTRA_WORK, the UI task): built with interrupts enabled, each writer in a buffer of its own, as a dense pattern's
 * RTLK takes far longer than a block (finding 391). */
enum { EXTRA_SAVE, EXTRA_WORK };
static size_t extra_entries(uint32_t address, unsigned writer, const uint8_t **bytes)
{
    *bytes = NULL;
    return rattle_lock_entry ? rattle_lock_entry(address, writer, bytes) : 0;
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

/* A fall-through snapshot lets unedited patterns share defaults, including
 * inherited CANOPY Sounds. Only writers can materialize a project slot. */
const TkPattern *tk_pattern_fw_read(uint32_t address)
{
    int index = slot(address);
    if (index < 0)
        return NULL;
    if (pattern_slots[index])
        return pattern_slots[index];
    if (!pristine) {
        TkPattern *p = allocate(sizeof *p);
        if (!p)
            return NULL;
        tk_pattern_init(p);
        pristine = p;
    }
    return pristine;
}

uint32_t tk_pattern_fw_generation(uint32_t address)
{
    int index = slot(address);
    return index < 0 ? 0 : edits[index].generation;
}

/* Pattern edits and copy/clear hooks share this table with the UI poll. */
static void mark_dirty(int index)
{
    PatternEdit *edit = &edits[index];
    ++edit->generation;
    edit->next_attempt = dkrt_blocks() + WORK_QUIET_BLOCKS;
    edit->attempted = edit->warned = false;
    if (!edit->pending) {
        edit->pending = true;
        ++pending_count;
    }
}

static void mark_clean(int index)
{
    PatternEdit *edit = &edits[index];
    if (edit->pending) {
        edit->pending = false;
        --pending_count;
    }
}

void tk_pattern_fw_dirty(uint32_t address)
{
    int index = slot(address);
    if (index >= 0) {
        uint32_t sr = dkrt_irq_mask();
        mark_dirty(index);
        dkrt_irq_restore(sr);
    }
}

uint32_t tk_pattern_fw_revision(void)
{
    return revision;
}

uint32_t tk_pattern_fw_selected_index(void)
{
    uintptr_t project = tk_fw_project();
    return project ? *(const volatile uint32_t *)(project + 0x138u) : UINT32_MAX;
}

uint32_t tk_pattern_fw_selected(void)
{
    uint32_t index = tk_pattern_fw_selected_index();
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

static void reset(uint32_t address, bool changed)
{
    uint32_t sr = dkrt_irq_mask();
    int index = slot(address);
    if (index >= 0) {
        if (pattern_slots[index]) {
            tk_pattern_init(pattern_slots[index]);
            ++revision;
            if (changed)
                mark_dirty(index);
            else
                ++edits[index].generation;
        }
        if (!changed)
            mark_clean(index);
    } else {
        Temporary *t = find_temporary(address);
        if (t)
            t->address = 0;
    }
    dkrt_irq_restore(sr);
}

void tk_pattern_fw_reset(uint32_t address)
{
    reset(address, true);
}

TkPattern *tk_pattern_fw_peek(uint32_t address)
{
    return lookup(address, PATTERN_BYTES);
}

void tk_pattern_fw_changed(uint32_t address)
{
    uint32_t sr = dkrt_irq_mask();
    int index = slot(address);
    if (index >= 0)
        mark_dirty(index);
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
        mark_dirty(slot(base));
        ++revision;
    }
    dkrt_irq_restore(sr);
}

/* Called before either native paste starts changing track bytes, locks
 * or notes. Track swap and clipboard snapshots use the copy observer. */
bool tk_pattern_fw_paste_allowed(uint32_t to, uint32_t from)
{
    uint8_t source_track = 0, target_track;
    uint32_t target_base = tk_pattern_fw_track_base(to, &target_track);
    if (!target_base)
        return true;
    uint32_t source_base = tk_pattern_fw_track_base(from, &source_track);
    const TkPattern *src =
        source_base ? lookup(source_base, PATTERN_BYTES) : lookup(from, TRACK_BYTES);
    if (!tk_pattern_has_track(src, source_track))
        return true;
    const TkPattern *dst = lookup(target_base, PATTERN_BYTES);
    if (!tk_pattern_can_copy_track(dst, target_track, src, source_track))
        paste_failure = TK_WORK_PASTE_FULL;
    else if (!dst && !tk_pattern_fw_get(target_base))
        paste_failure = TK_WORK_PASTE_MEMORY;
    else
        return true;
    ++tk_storage_info[3];
    return false;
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
        /* A clipboard snapshot temporarily occupies slot zero, even for a
         * follower of track 1. Resolve its route only at the real destination. */
        TkPerformance *p = &dst->tracks[target_track].performance;
        if (target_base && p->source && !tk_follow_valid(dst->tracks, target_track, p->source))
            p->source = 0;
        ++tk_storage_info[2];
    } else {
        /* Stock has completed the paste. Discard the superseded attachment
         * if the new track exceeds the destination pattern's bounded storage.
         */
        tk_pattern_copy_track(dst, target_track, NULL, 0);
        ++tk_storage_info[3];
    }
    if (target_base) {
        mark_dirty(slot(target_base));
        ++revision;
    }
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
    if (slot(to) >= 0) {
        mark_dirty(slot(to));
        ++revision;
    }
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
    const uint8_t *extra;
    size_t extra_size = extra_entries(address, EXTRA_SAVE, &extra);
    uint32_t sr = dkrt_irq_mask();
    size_t size = p ? tk_pattern_encode_into(p, record_bytes, TK_PATTERN_BYTES) : 0;
    bool valid = !p || size;
    if (size == TK_PATTERN_HEADER)
        size = 0;
    valid = valid && write_record(record, record_bytes, size, extra, extra_size);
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
enum WorkResult { WORK_RETRY, WORK_WRITTEN, WORK_BLOCKED };

static enum WorkResult work_write(uint32_t address, unsigned index, uint32_t generation)
{
    uint32_t at = (uint32_t)WORK_ARENA + (uint32_t)WORK_RECORDS +
                  (uint32_t)index * (uint32_t)WORK_RECORD_BYTES;
    if (at + (uint32_t)WORK_RECORD_BYTES > (uint32_t)WORK_ARENA + (uint32_t)WORK_ARENA_BYTES ||
        *(const volatile uint32_t *)(uintptr_t)at != WORK_RECORD_VERSION) {
        ++tk_work_info[1];
        return WORK_RETRY;
    }
    if (!work_bytes) {
        work_bytes = allocate(TK_PATTERN_BYTES);
        if (!work_bytes)
            return WORK_RETRY;
    }
    const TkPattern *p = lookup(address, PATTERN_BYTES);
    size_t size = p ? tk_pattern_encode_into(p, work_bytes, TK_PATTERN_BYTES) : 0;
    bool valid = !p || size;
    if (size == TK_PATTERN_HEADER)
        size = 0;
    if (valid) {
        const uint8_t *extra;
        size_t extra_size = extra_entries(address, EXTRA_WORK, &extra);
        uint32_t sr = dkrt_irq_mask();
        if (edits[index].generation != generation) {
            dkrt_irq_restore(sr);
            return WORK_RETRY;
        }
        valid = write_record((uint8_t *)(uintptr_t)at, work_bytes, size, extra, extra_size);
        dkrt_irq_restore(sr);
    }
    ++tk_work_info[valid ? 0 : 2];
    return valid ? WORK_WRITTEN : WORK_BLOCKED;
}

enum TkWorkNotice tk_pattern_fw_work_poll(uint32_t selected, uint32_t now)
{
    if (paste_failure) {
        uint32_t sr = dkrt_irq_mask();
        enum TkWorkNotice failure = paste_failure;
        paste_failure = TK_WORK_NONE;
        dkrt_irq_restore(sr);
        return failure;
    }
    if (!pending_count || (selected == work_selected && now - work_checked < WORK_LOOK_BLOCKS))
        return TK_WORK_NONE;
    work_checked = now;
    work_selected = selected;
    int active = slot(selected);
    uint32_t sr = dkrt_irq_mask();
    for (unsigned n = 0; n < PATTERNS; ++n) {
        unsigned index = (work_cursor + n) % PATTERNS;
        PatternEdit *edit = &edits[index];
        if (!edit->pending)
            continue;
        /* Leaving a pattern flushes its latest edit immediately; retries
         * are rate-limited even when the pattern is no longer selected. */
        if ((edit->attempted || index == (unsigned)active) &&
            (int32_t)(now - edit->next_attempt) < 0)
            continue;
        uint32_t generation = edit->generation;
        work_cursor = (uint8_t)((index + 1u) % PATTERNS);
        dkrt_irq_restore(sr);
        uint32_t address = PROJECT_PATTERNS + index * PATTERN_BYTES;
        enum WorkResult result = work_write(address, index, generation);
        sr = dkrt_irq_mask();
        bool warn = false;
        if (edit->generation == generation) {
            if (result == WORK_WRITTEN)
                mark_clean((int)index);
            else {
                warn = result == WORK_BLOCKED && !edit->warned;
                edit->warned |= warn;
                edit->attempted = true;
                edit->next_attempt = now + WORK_RETRY_BLOCKS;
            }
        }
        dkrt_irq_restore(sr);
        return warn ? TK_WORK_SAVE_BLOCKED : TK_WORK_NONE;
    }
    dkrt_irq_restore(sr);
    return TK_WORK_NONE;
}

/* Called before the stock load can replace the live pattern. Keep the input
 * snapshot and decoded result private to this invocation. Small records that
 * fit in the native tail can use the existing reader without a heap buffer. */
uintptr_t tk_pattern_fw_prepare_load(uint32_t address, const uint8_t *record)
{
    if (slot(address) < 0 ||
        !temporary_address((uint32_t)(uintptr_t)record, TK_NATIVE_RECORD_BYTES))
        return 0;
    const uint8_t *tail = record + TK_NATIVE_TAIL_OFFSET;
    size_t size = (size_t)tail[4] << 8 | tail[5];
    if (size <= TK_NATIVE_TAIL_PAYLOAD || size > TK_PATTERN_BYTES ||
        !tk_bytes_equal(tail, "TKR1", 4))
        return 0;
    PatternLoad *load = allocate(sizeof *load + size);
    if (!load)
        return 0;
    uint32_t sr = dkrt_irq_mask();
    load->size = tk_record_read(record, load->bytes, size);
    dkrt_irq_restore(sr);
    if (load->size && tk_pattern_decode(&load->pattern, load->bytes, load->size))
        return (uintptr_t)load;
    tk_fw_free(load);
    return 0;
}

static void record_loaded(uint32_t address)
{
    ++tk_storage_info[0];
    int index = slot(address);
    if (index >= 0) {
        ++edits[index].generation;
        mark_clean(index);
        ++revision;
    }
}

static void load_in_place(uint32_t address, const uint8_t *record)
{
    if (!tk_bytes_equal(record + TK_NATIVE_TAIL_OFFSET, "TKR1", 4) || !ensure_record()) {
        reset(address, false);
        return;
    }
    TkPattern *p = destination(address, PATTERN_BYTES);
    if (!p)
        return;
    uint32_t sr = dkrt_irq_mask();
    size_t size = tk_record_read(record, record_bytes, TK_PATTERN_BYTES);
    if (size && tk_pattern_decode(p, record_bytes, size))
        record_loaded(address);
    else
        reset(address, false);
    dkrt_irq_restore(sr);
}

void tk_pattern_fw_load(uint32_t address, const uint8_t *record, uint32_t result,
                        uintptr_t prepared)
{
    PatternLoad *load = (PatternLoad *)prepared;
    bool loaded = false;
    if (result & 0xffu) {
        if (rattle_lock_load)
            rattle_lock_load(address, (uint32_t)(uintptr_t)record, result);
        if (load) {
            TkPattern *p = destination(address, PATTERN_BYTES);
            if (p) {
                uint32_t sr = dkrt_irq_mask();
                if (tk_record_matches(record, load->bytes, load->size)) {
                    *p = load->pattern;
                    record_loaded(address);
                    loaded = true;
                }
                dkrt_irq_restore(sr);
            }
        }
    }
    if (load)
        tk_fw_free(load);
    if ((result & 0xffu) && !loaded)
        load_in_place(address, record);
}
