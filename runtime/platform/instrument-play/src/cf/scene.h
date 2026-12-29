/* Idle CLK1 capacity carries up to 32 changes for four admitted voices.
 * The header maps two-bit slots to physical tracks. Each halfword is a slot,
 * six-bit IM target and signed delta. ID 63 is native tuning (CPSB word 0).
 * Zero entries end the list. The checksum covers the complete snapshot. */
#ifndef DK_INSTRUMENT_SCENE_H
#define DK_INSTRUMENT_SCENE_H
#include <stdint.h>
enum { SCENE_FOLD = 7, SCENE_DRFT = 2, SC_CAN_TUNE = 63 };
typedef struct {
    uint32_t count, slots;
    uint32_t words[17];
} ScCanopy;

static inline void sc_canopy_add(ScCanopy *p, unsigned track, unsigned id, int delta)
{
    if (track >= 16 || p->count >= 32 || !id || id > 63 || !delta)
        return;
    unsigned slot = 0;
    while (slot < p->slots && ((p->words[0] >> (4 * slot)) & 15u) != track)
        slot++;
    if (slot >= 4)
        return;
    if (slot == p->slots) {
        p->slots++;
        p->words[0] |= 0x53430000u | (track << (4 * slot));
    }
    unsigned word = slot << 14 | id << 8 | (uint8_t)delta;
    p->words[1 + p->count / 2] |= word << (16 * (p->count & 1));
    ++p->count;
}
int32_t instrument_scene_value(uint32_t track, uint32_t param);
void instrument_scene_apply(const ScCanopy *packet);
#ifdef SCENE_OPTIONAL
#pragma weak instrument_scene_value
#pragma weak instrument_scene_apply
#endif
#endif
