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

/* `n` bytes at offset `at` of the stream, into the record (`write`) or out of it; false past its end. */
static bool stream(uint8_t *record, size_t at, uint8_t *data, size_t n, bool write)
{
    uint8_t *tail = record + TK_NATIVE_TAIL_OFFSET + 6;
    if (at < TK_NATIVE_TAIL_PAYLOAD) {
        size_t k = n < TK_NATIVE_TAIL_PAYLOAD - at ? n : TK_NATIVE_TAIL_PAYLOAD - at;
        if (write)
            memcpy(tail + at, data, k);
        else
            memcpy(data, tail + at, k);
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
        if (write)
            memcpy(lock + 2 + at, data, k);
        else
            memcpy(data, lock + 2 + at, k);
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
        stream(record, 0, (uint8_t *)data, size, true);
    if (extra_size)
        stream(record, size, (uint8_t *)extra, extra_size, true);
    /* the entries end here: the skipped locks' payloads keep the bytes of earlier writes */
    if (total + sizeof end <= capacity)
        stream(record, total, (uint8_t *)end, sizeof end, true);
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
    return stream((uint8_t *)record, 0, data, size, false) ? size : 0;
}

size_t tk_record_entry(const uint8_t *record, const char *tag, uint8_t *data, size_t capacity)
{
    const uint8_t *tail = record + TK_NATIVE_TAIL_OFFSET;
    if (!tk_bytes_equal(tail, "TKR1", 4))
        return 0;
    size_t at = (size_t)tail[4] << 8 | tail[5], end = payload_capacity(record);
    for (unsigned i = 0; i < ENTRIES_MAX; ++i) {
        uint8_t head[TK_ENTRY_HEADER];
        if (at + TK_ENTRY_HEADER > end || !stream((uint8_t *)record, at, head, sizeof head, false))
            return 0;
        if (!head[0] && !head[1] && !head[2] && !head[3])
            return 0;
        size_t n = (size_t)head[4] << 8 | head[5];
        if (at + TK_ENTRY_HEADER + n > end)
            return 0;
        if (tk_bytes_equal(head, tag, 4)) {
            if (!data)
                return n; /* the entry's length only */
            return n <= capacity && stream((uint8_t *)record, at + TK_ENTRY_HEADER, data, n, false)
                       ? n
                       : 0;
        }
        at += TK_ENTRY_HEADER + n;
    }
    return 0;
}
