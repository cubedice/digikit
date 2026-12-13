#ifndef DK_TK_PERFORMANCE_ENGINE_H
#define DK_TK_PERFORMANCE_ENGINE_H

#include "track-keyboard.h"

/* Shape one attack in the caller's TK_NOTES buffer. A harp can have more
 * attacks than voices: each new pitch then replaces the oldest one. */
uint8_t tk_prepare_sweep(const TkPerformance *p, TkPitch *notes, uint8_t count, uint8_t capacity);
uint32_t tk_sweep_delay(const TkState *s);

/* Pick by ascending chord member, independently of the ordinary arp's
 * traversal and the size of its octave-expanded pool. */
uint8_t tk_performance_pitches(TkPitch *notes, uint8_t count, TkHit hit, int offset);

#endif
