#ifndef DK_INSTRUMENT_GLIDE_H
#define DK_INSTRUMENT_GLIDE_H

#include <stdint.h>

/* Values sent by the track keyboard's accepted native event path. Ticket
 * zero belongs to the stock sequencer; 255 represents a neutral live note. */
enum {
    LIVE_GLIDE_EXPECT,
    LIVE_GLIDE_ON,
    LIVE_GLIDE_OFF,
    LIVE_GLIDE_SEQ,
    LIVE_GLIDE_NEUTRAL,
    LIVE_GLIDE_SKIP,
    LIVE_GLIDE_UNSCOPED = UINT8_MAX,
};

int ip_glide_due_ready(uint32_t track, uint32_t ticket);
void ip_glide_live_event(uint32_t track, uint32_t ticket, uint32_t kind);

#endif
