#include "track-record.h"

#include "track-memory.h"

enum { ENTRIES_MAX = 8 };

static bool available(const uint8_t *lock)
{
    return lock[0] == 0xff && lock[1] == 0xff;
}

static size_t payload_capacity(const uint8_t *record)
{
    size_t size = TK_NATIVE_TAIL_PAYLOAD;
    const uint8_t *lock = record + TK_NATIVE_LOCKS_OFFSET;
    for (unsigned i = 0; i < TK_NATIVE_LOCKS; ++i, lock += TK_NATIVE_LOCK_STRIDE)
        if (available(lock))
            size += TK_NATIVE_LOCK_STRIDE - 2;
    return size;
}

enum StreamMode { STREAM_READ, STREAM_WRITE, STREAM_MATCH };

static bool stream_equal(const uint8_t *a, const uint8_t *b, size_t n)
{
#ifdef __m68k__
    /* The native tail and lock payloads are even-aligned. Compare complete
     * words without assuming that arbitrary caller buffers are aligned. */
    typedef uint16_t Word __attribute__((may_alias));
    if (!(((uintptr_t)a | (uintptr_t)b) & 1u)) {
        const Word *left = (const Word *)a, *right = (const Word *)b;
        size_t words = n / 2;
        for (size_t i = 0; i < words; ++i)
            if (left[i] != right[i])
                return false;
        a += 2 * words;
        b += 2 * words;
        n &= 1u;
    }
#endif
    return tk_bytes_equal(a, b, n);
}

static inline bool stream_chunk(uint8_t *record, uint8_t *data, size_t n, enum StreamMode mode)
{
    if (mode == STREAM_MATCH)
        return stream_equal(record, data, n);
    if (mode == STREAM_WRITE)
        memcpy(record, data, n);
    else
        memcpy(data, record, n);
    return true;
}

/* Process `n` bytes at offset `at`, stopping on a mismatch or at the end of the stream. */
static bool stream(uint8_t *record, size_t at, uint8_t *data, size_t n, enum StreamMode mode)
{
    uint8_t *tail = record + TK_NATIVE_TAIL_OFFSET + 6;
    if (at < TK_NATIVE_TAIL_PAYLOAD) {
        size_t k = n < TK_NATIVE_TAIL_PAYLOAD - at ? n : TK_NATIVE_TAIL_PAYLOAD - at;
        if (!stream_chunk(tail + at, data, k, mode))
            return false;
        data += k;
        n -= k;
        at = 0;
    } else {
        at -= TK_NATIVE_TAIL_PAYLOAD;
    }
    uint8_t *lock = record + TK_NATIVE_LOCKS_OFFSET;
    for (unsigned i = 0; i < TK_NATIVE_LOCKS && n; ++i, lock += TK_NATIVE_LOCK_STRIDE) {
        const size_t room = TK_NATIVE_LOCK_STRIDE - 2;
        if (!available(lock))
            continue;
        if (at >= room) {
            at -= room;
            continue;
        }
        size_t k = n < room - at ? n : room - at;
        if (!stream_chunk(lock + 2 + at, data, k, mode))
            return false;
        data += k;
        n -= k;
        at = 0;
    }
    return n == 0;
}

bool tk_record_write_parts(uint8_t *record, const uint8_t *data, size_t size, const uint8_t *extra,
                           size_t extra_size)
{
    uint8_t *tail = record + TK_NATIVE_TAIL_OFFSET;
    bool ours = tk_bytes_equal(tail, "TKR1", 4);
    size_t total = size + extra_size, capacity;
    if (!total) {
        if (ours)
            memset(tail, 0, TK_NATIVE_RECORD_BYTES - TK_NATIVE_TAIL_OFFSET);
        return true;
    }
    capacity = payload_capacity(record);
    if ((size && !data) || (extra_size && !extra) || size > TK_PATTERN_BYTES || total > capacity)
        return false;
    if (!ours) {
        for (unsigned i = 0; i < TK_NATIVE_RECORD_BYTES - TK_NATIVE_TAIL_OFFSET; ++i)
            if (tail[i])
                return false;
    }
    memset(tail, 0, TK_NATIVE_RECORD_BYTES - TK_NATIVE_TAIL_OFFSET);
    static const uint8_t end[4];
    if (size)
        stream(record, 0, (uint8_t *)data, size, STREAM_WRITE);
    if (extra_size)
        stream(record, size, (uint8_t *)extra, extra_size, STREAM_WRITE);
    /* the entries end here: the skipped locks' payloads keep the bytes of earlier writes */
    if (total + sizeof end <= capacity)
        stream(record, total, (uint8_t *)end, sizeof end, STREAM_WRITE);
    tail[4] = (uint8_t)(size >> 8);
    tail[5] = (uint8_t)size;
    memcpy(tail, "TKR1", 4);
    return true;
}

bool tk_record_write(uint8_t *record, const uint8_t *data, size_t size)
{
    return tk_record_write_parts(record, data, size, NULL, 0);
}

size_t tk_record_read(const uint8_t *record, uint8_t *data, size_t capacity)
{
    const uint8_t *tail = record + TK_NATIVE_TAIL_OFFSET;
    if (!tk_bytes_equal(tail, "TKR1", 4))
        return 0;
    size_t size = (size_t)tail[4] << 8 | tail[5];
    if (size < TK_PATTERN_HEADER || size > capacity || size > payload_capacity(record))
        return 0;
    return stream((uint8_t *)record, 0, data, size, STREAM_READ) ? size : 0;
}

bool tk_record_matches(const uint8_t *record, const uint8_t *data, size_t size)
{
    if (!record || !data || size < TK_PATTERN_HEADER || size > TK_PATTERN_BYTES)
        return false;
    const uint8_t *tail = record + TK_NATIVE_TAIL_OFFSET;
    return tk_bytes_equal(tail, "TKR1", 4) && size == ((size_t)tail[4] << 8 | tail[5]) &&
           stream((uint8_t *)record, 0, (uint8_t *)data, size, STREAM_MATCH);
}

size_t tk_record_entry(const uint8_t *record, const char *tag, uint8_t *data, size_t capacity)
{
    const uint8_t *tail = record + TK_NATIVE_TAIL_OFFSET;
    if (!tk_bytes_equal(tail, "TKR1", 4))
        return 0;
    size_t at = (size_t)tail[4] << 8 | tail[5], end = payload_capacity(record);
    for (unsigned i = 0; i < ENTRIES_MAX; ++i) {
        uint8_t head[TK_ENTRY_HEADER];
        if (at + TK_ENTRY_HEADER > end ||
            !stream((uint8_t *)record, at, head, sizeof head, STREAM_READ))
            return 0;
        if (!head[0] && !head[1] && !head[2] && !head[3])
            return 0;
        size_t n = (size_t)head[4] << 8 | head[5];
        if (at + TK_ENTRY_HEADER + n > end)
            return 0;
        if (tk_bytes_equal(head, tag, 4)) {
            if (!data)
                return n; /* the entry's length only */
            return n <= capacity &&
                           stream((uint8_t *)record, at + TK_ENTRY_HEADER, data, n, STREAM_READ)
                       ? n
                       : 0;
        }
        at += TK_ENTRY_HEADER + n;
    }
    return 0;
}
