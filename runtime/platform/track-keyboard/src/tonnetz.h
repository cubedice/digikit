#ifndef DK_TONNETZ_H
#define DK_TONNETZ_H

#include "track-keyboard.h"

enum { TK_NET_P, TK_NET_L, TK_NET_R };

/* Root is a pitch class. Allows in-place use. On an unsupported
 * chord or move, return false with the original root and voicing. */
bool tk_net_move(uint8_t root, const TkChordMemory *v, uint8_t move, uint8_t *out_root,
                 TkChordMemory *out);

/* Manual P/L/R pads alternate between two voicings. Keep the other one so
 * even a suspended or learned chord comes back exactly on a second press. */
typedef struct {
    TkChordMemory other;
    bool minor;
} TkNetPads;

TkNetPads tk_net_pads(const TkChordMemory *voicing);
uint8_t tk_net_pad_root(uint8_t root, bool minor, uint8_t move);

#endif
