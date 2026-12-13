#ifndef DK_TK_LIVE_CHORD_H
#define DK_TK_LIVE_CHORD_H

#include "track-keyboard.h"

/* Followers own only this virtual panel key. A physical key always wins. */
enum { TK_FOLLOW_CHANNEL = 14 };
bool tk_follow_chord(TkState *dst, const TkState *src, bool held);
int tk_split_note(const TkState *s, uint8_t last, uint8_t base, uint8_t pad);
TkChordMemory tk_variant(const TkChordMemory *slot, uint8_t type, uint8_t extension, int inversion);

#endif
