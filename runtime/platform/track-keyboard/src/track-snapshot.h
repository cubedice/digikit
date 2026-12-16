#ifndef DK_TRACK_SNAPSHOT_H
#define DK_TRACK_SNAPSHOT_H

#include "track-service.h"

/* The image keeps a clipboard and undo independent of the pattern slots.
 * Locks follow the stock row order. A recorded phrase keeps its pattern
 * slot, named by a one-based index so zero denotes a row without notes. */
typedef struct {
    TkStepLocks locks[TK_STEPS];
    uint8_t seed_slot[TK_STEPS];
    TkSeed seeds[TK_RECORDED_STEPS];
} TkStepSnapshot;

void tk_pattern_snapshot(const TkPattern *pattern, uint8_t track, const int32_t *steps,
                         uint8_t count, TkStepSnapshot *out);
enum TkAttachmentResult tk_pattern_attach_snapshot(TkPattern *pattern, uint8_t track,
                                                   const int32_t *steps, uint8_t count,
                                                   const TkStepSnapshot *snapshot, bool commit,
                                                   bool *changed);

#endif
