#ifndef DK_CANOPY_MOD_DEST_H
#define DK_CANOPY_MOD_DEST_H

/* Sound-stable target IDs. They are independent of the firmware's dynamically
 * allocated parameter codes. Keep the order in sync with the SHARC map. */
enum {
    IM_NONE = 0,
    IM_COLOR = 1,
    IM_DRIFT = 2,
    IM_MIX = 3,
    IM_STRUM = 4,
    IM_GATE = 5,
    IM_SWING = 6,
    IM_FOLD = 7,
    IM_BIA1 = 8,
    IM_BIA2 = 9,
    IM_BIA3 = 10,
    IM_WT_POS = 11,
    IM_WT_SCAN_DEPTH = 12,
    IM_WT_SCAN_RATE = 13,
    IM_WT_ENV = 14,
    IM_WT_ATTACK = 15,
    IM_WT_RELEASE = 16,
    IM_WT_VELOCITY = 17,
    IM_WT_FM_DEPTH = 18,
    IM_WT_FM_RATIO = 19,
    IM_WT_FM_ENV = 20,
    IM_FM_DEPTH = 21,
    IM_FM_BAL = 22,
    IM_FM_RATIO_A = 23,
    IM_FM_RATIO_B = 24,
    IM_FM_FEEDBACK = 25,
    IM_TIMBRE_ENV = 26,
    IM_TIMBRE_ATTACK = 27,
    IM_TIMBRE_DECAY = 28,
    IM_TIMBRE_SUSTAIN = 29,
    IM_TIMBRE_RELEASE = 30,
    IM_FM_VELOCITY = 31,
    IM_SYNC_AMOUNT = 32,
    IM_SYNC_WINDOW = 33,
    IM_SYNC_SOURCE_PW = 34,
    IM_SYNC_CARRIER_PW = 35,
    IM_SYNC_CARRIER_TUNE = 36,
    IM_TARGET_COUNT
};

/* Native MOD carriers for LFOs with a saved CANOPY target. */
enum { IM_CARRIER_FIRST = 26, IM_LFOS = 3, IM_ROUTE_BITS = 6, IM_ROUTE_MASK = 0x3f };

#endif
