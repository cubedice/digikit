#ifndef DK_CANOPY_MOD_DEST_H
#define DK_CANOPY_MOD_DEST_H

/* Sound IDs are independent of the firmware's allocated parameter codes. The
 * SHARC walks the rows by index, so a saved ID also fixes the row position. */
enum {
    IM_NONE = 0,
#define CANOPY_MOD_TARGET(id, saved, ...) id,
#include "../canopy-mod-targets.inc"
#undef CANOPY_MOD_TARGET
    IM_TARGET_COUNT
};

#define CANOPY_MOD_TARGET(id, saved, ...) _Static_assert(id == saved, #id " changed its saved ID");
#include "../canopy-mod-targets.inc"
#undef CANOPY_MOD_TARGET

/* Native MOD carriers for LFOs with a saved CANOPY target. */
enum { IM_CARRIER_FIRST = 26, IM_LFOS = 3, IM_ROUTE_BITS = 6, IM_ROUTE_MASK = 0x3f };

#endif
