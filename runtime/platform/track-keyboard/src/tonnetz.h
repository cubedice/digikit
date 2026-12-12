#ifndef DK_TONNETZ_H
#define DK_TONNETZ_H

#include "track-keyboard.h"

enum { TK_NET_P, TK_NET_L, TK_NET_R };
enum { TK_NET_5TH, TK_NET_MAJ3, TK_NET_MIN3 };

/* Root is a pitch class. Both operations allow in-place use. On an unsupported
 * chord or move, return false with the original root and voicing (HOLD). */
bool tk_net_move(uint8_t root, const TkChordMemory *v, uint8_t move, uint8_t *out_root,
                 TkChordMemory *out);
/* Offset is a signed position from the saved chord, in single-edge moves. */
bool tk_net_shift(uint8_t root, const TkChordMemory *v, uint8_t path, int8_t offset,
                  uint8_t *out_root, TkChordMemory *out);

#endif
