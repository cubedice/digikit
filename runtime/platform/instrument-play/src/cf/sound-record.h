/* CANOPY extension in DTII 1.17 v3 Sound records. Formats 1–3 use positions
 * 4..28 in steps of 4 and 77..89. Formats 4 and 5 add positions 0 and 90. Position
 * 0 also writes only the dummy parameter which stock replaces with zero at
 * position 32. Positions 77..90 are outside the 77-entry stock load loop.
 * Position p is at record offset 0x1c + 2p.
 *
 * Byte 0 identifies the format. Bytes 1..37 hold the preset. Bytes 38..39
 * hold CRC-16/CCITT covering bytes 0..37 and the applicable tail.
 * Format 6 adds two bytes in the low bytes of saved CANOPY MOD carrier
 * mirrors 26 and 27 (positions 34 and 35). Their native base is neutral. */
#ifndef DK_CANOPY_SOUND_RECORD_H
#define DK_CANOPY_SOUND_RECORD_H
#include <stdint.h>
#include "preset.h"
enum {
    SR_LEGACY_BYTES = 40,
    SR_TAIL_BYTES = 44,
    SR_BYTES = 46,
    SR_LEGACY_SLOTS = SR_LEGACY_BYTES / 2,
    SR_SLOTS = SR_TAIL_BYTES / 2,
    SR_FOLD_MIRROR = 26,
    SR_FOLD_RECORD_POSITION = 34,
    SR_FORMAT = 0xc1,
    SR_SYNC_FORMAT = 0xc2,
    SR_SYNC_CONTROLS_FORMAT = 0xc3,
    SR_SYNC_WAVEFORMS_FORMAT = 0xc4,
    SR_FOLD_FORMAT = 0xc5,
    SR_FOLD_BIAS_FORMAT = 0xc6
};
/* 0 on success. Only normalized current state (cp_valid, current clock). */
int sr_encode(const CpPreset *p, uint8_t out[SR_BYTES]);
/* 0 on success; anything invalid leaves *out untouched. */
int sr_decode(CpPreset *out, const uint8_t in[SR_BYTES]);
/* Nonzero for an extension of any CANOPY format, valid or not. Such bytes
 * are carried with their Sound unchanged; formats 1 through 6 decode. */
int sr_present(const uint8_t in[SR_BYTES]);
/* Record offset of extension halfword i (0..SR_SLOTS-1). */
uint32_t sr_offset(uint32_t i);
void sr_gather(const uint8_t *record, uint8_t out[SR_BYTES]);
void sr_scatter(uint8_t *record, const uint8_t in[SR_BYTES]);
#endif
