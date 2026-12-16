#ifndef DK_TRACK_NET_H
#define DK_TRACK_NET_H

#include "track-service.h"

/* One harmonic clock for the playing pattern, independent of any track's retrig/arp clock. */
void tk_net_reset(bool discard_take);
void tk_net_record(bool active);
enum { TK_NET_BYPASS, TK_NET_HELD, TK_NET_CHANGED };
int tk_net_tick(const TkPattern *pattern, uint8_t step, unsigned length, uint32_t serial);
const TkPatternChord *tk_net_at(const TkPattern *pattern, uint8_t step);
int tk_net_current(TkPatternChord *out);
int tk_net_review(void);
bool tk_net_row(TkPatternChord *out);
bool tk_net_accept(TkPattern *pattern);
void tk_net_cancel(void);

#endif
