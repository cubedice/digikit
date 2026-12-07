#ifndef DK_TRACK_RECORD_H
#define DK_TRACK_RECORD_H
#include "track-service.h"

/* DTII 1.17 v4 pattern record. The stock loader skips lock entries with
 * both header bytes set to 0xff. Only their unreferenced payloads are used. */
#define TK_NATIVE_RECORD_BYTES 0x15c00u
#define TK_NATIVE_LOCKS_OFFSET 0x10a04u
#define TK_NATIVE_LOCKS 80u
#define TK_NATIVE_LOCK_STRIDE 258u
#define TK_NATIVE_TAIL_OFFSET 0x15accu
#define TK_NATIVE_TAIL_PAYLOAD (TK_NATIVE_RECORD_BYTES - TK_NATIVE_TAIL_OFFSET - 6u)

/* The extension of a record is one stream: the tail's payload, then the payloads of the skipped lock
 * entries in their native order. The tail's header is "TKR1" and the length of the track keyboard's
 * TKPT record, which opens the stream (0: none). Typed entries of other owners follow it: a tag of 4
 * bytes, a big-endian length of 2 and the payload; a zero tag or the end of the stream ends them
 * (RATTLE's lock entry "RTLK", finding 389; its pattern entry "RTTL" of finding 384 is gone). A
 * reader that knows only the TKPT record reads the length the header gives and nothing after it, and
 * takes a length of 0 as no record. */
#define TK_ENTRY_HEADER 6u

bool tk_record_write(uint8_t *record, const uint8_t *data, size_t size);
/* The TKPT record (`size` bytes, may be 0), then `extra_size` bytes of entries; false when they do
 * not fit or the tail is foreign. */
bool tk_record_write_parts(uint8_t *record, const uint8_t *data, size_t size, const uint8_t *extra,
                           size_t extra_size);
size_t tk_record_read(const uint8_t *record, uint8_t *data, size_t capacity);
/* Check that the nonempty TKPT snapshot matches the bytes at the start of the native stream. */
bool tk_record_matches(const uint8_t *record, const uint8_t *data, size_t size);
/* The payload of the first entry with `tag`, at most `capacity` bytes: its length, or 0 when there is
 * none. With `data` 0 its length only (core/rattle asks whether a record holds its RTLK entry). */
size_t tk_record_entry(const uint8_t *record, const char *tag, uint8_t *data, size_t capacity);

#endif
