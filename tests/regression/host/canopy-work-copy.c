/* Host test of the CANOPY working copy (instrument-play work-copy.h): the record, the change detection and the rule
 * that a boot copy is applied once. */
#include <assert.h>
#include <string.h>
#include "../../../runtime/platform/instrument-play/src/cf/work-copy.h"

int main(void)
{
    CwStore w;
    uint8_t a[SR_BYTES], b[SR_BYTES], out[SR_BYTES], record[CW_BYTES], again[CW_BYTES];
    for (uint32_t i = 0; i < SR_BYTES; ++i) {
        a[i] = (uint8_t)(0x10 + i);
        b[i] = (uint8_t)(0x80 + i);
    }
    /* Nothing stored: an empty store, nothing pending, and a wrong record is refused whole. */
    assert(cw_decode(&w, 0, 0) < 0 && !w.dirty);
    memset(record, 0x5a, sizeof(record));
    assert(cw_decode(&w, record, sizeof(record)) < 0);
    for (uint32_t t = 0; t < CW_TRACKS; ++t)
        assert(!w.present[t] && !cw_boot(&w, t, out));

    /* A change makes the copy dirty; the same state again does not; an invalid track is ignored. */
    assert(cw_set(&w, 3, a) == 1 && w.dirty);
    w.dirty = 0;
    assert(cw_set(&w, 3, a) == 0 && !w.dirty);
    assert(cw_set(&w, 10, b) == 1 && cw_set(&w, CW_TRACKS, b) == 0);
    /* A state set in this session is not a boot copy. */
    assert(!cw_boot(&w, 3, out));

    /* The record round-trips; after a decode the stored tracks, and only they, have a boot copy. */
    cw_encode(&w, record);
    assert(record[0] == 'C' && record[1] == 'W' && record[2] == 4 && record[3] == CW_TRACKS);
    CwStore r;
    assert(!cw_decode(&r, record, sizeof(record)) && !r.dirty);
    cw_encode(&r, again);
    assert(!memcmp(record, again, sizeof(record)));
    assert(cw_boot(&r, 3, out) && !memcmp(out, a, SR_BYTES));
    assert(cw_boot(&r, 10, out) && !memcmp(out, b, SR_BYTES));
    assert(!cw_boot(&r, 0, out) && !cw_boot(&r, CW_TRACKS, out));

    /* A boot copy stays until it is taken, then it is gone; the other track keeps its own until the window closes. */
    assert(cw_boot(&r, 3, out));
    cw_taken(&r, 3);
    assert(!cw_boot(&r, 3, out) && cw_boot(&r, 10, out));
    cw_expire(&r);
    assert(!cw_boot(&r, 10, out));
    /* Taking or expiring changes nothing that is stored. */
    cw_encode(&r, again);
    assert(!memcmp(record, again, sizeof(record)) && !r.dirty);

    /* A v1 working copy still restores old sounds. The new width/tune
     * storage has the same zero defaults as a saved legacy Sound. */
    uint8_t legacy[CW_LEGACY_BYTES] = {'C', 'W', 1, CW_TRACKS};
    uint8_t *entry = legacy + CW_HEADER + 10 * (1 + SR_LEGACY_BYTES);
    entry[0] = 1;
    memcpy(entry + 1, b, SR_LEGACY_BYTES);
    assert(!cw_decode(&r, legacy, sizeof(legacy)) && cw_boot(&r, 10, out));
    assert(!memcmp(out, b, SR_LEGACY_BYTES));
    for (uint32_t i = SR_LEGACY_BYTES; i < SR_BYTES; ++i)
        assert(out[i] == 0);

    uint8_t previous[CW_TAIL_BYTES] = {'C', 'W', 2, CW_TRACKS};
    entry = previous + CW_HEADER + 10 * (1 + SR_TAIL_BYTES);
    entry[0] = 1;
    memcpy(entry + 1, b, SR_TAIL_BYTES);
    assert(!cw_decode(&r, previous, sizeof(previous)) && cw_boot(&r, 10, out));
    assert(!memcmp(out, b, SR_TAIL_BYTES));
    assert(!out[SR_TAIL_BYTES] && !out[SR_TAIL_BYTES + 1]);

    uint8_t bias_copy[CW_FOLD_BIAS_BYTES] = {'C', 'W', 3, CW_TRACKS};
    entry = bias_copy + CW_HEADER + 10 * (1 + SR_FOLD_BIAS_BYTES);
    entry[0] = 1;
    memcpy(entry + 1, b, SR_FOLD_BIAS_BYTES);
    assert(!cw_decode(&r, bias_copy, sizeof(bias_copy)) && cw_boot(&r, 10, out));
    assert(!memcmp(out, b, SR_FOLD_BIAS_BYTES));
    for (uint32_t i = SR_FOLD_BIAS_BYTES; i < SR_BYTES; ++i)
        assert(!out[i]);

    /* A truncated record is refused. */
    assert(cw_decode(&r, record, sizeof(record) - 1) < 0 && !r.present[3]);
    return 0;
}
