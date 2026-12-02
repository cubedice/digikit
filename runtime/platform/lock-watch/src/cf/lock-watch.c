/* core/lock-watch: the clients of the two due-event paths of the audio interrupt's handler (lock-watch.s, finding 385).
 *
 * The clients are CANOPY's lock capture (core/instrument-play: ip_lock_capture, a forwarder into services/instrument.dks, finding
 * 347) and RATTLE's due client (core/rattle, docs/plans/rattle-track-fx.md steps 4e and 4f). Both are optional symbols, so either
 * module may be missing from the image. CANOPY goes first, as before. Every due event comes here, including one with no lock list:
 * a later event without locks must supersede an earlier one. This runs in the audio interrupt. */
#include <stdint.h>

/* core/instrument-play: the track and the event's lock list (0: none) */
extern void ip_lock_capture(uint32_t track, uint32_t list) __attribute__((weak));
/* core/rattle: the track, the stock event record and the path (1: the first, a trigless lock; 2: the second, a note) */
extern void rattle_due(uint32_t track, uint32_t event, uint32_t site) __attribute__((weak));

/* For tests: due events seen on [0] the first path and [1] the second. */
volatile uint32_t lw_info[2];

void lw_due(uint32_t track, uint32_t list, uint32_t event, uint32_t site)
{
    ++lw_info[site == 1 ? 0 : 1];
    if (ip_lock_capture)
        ip_lock_capture(track, list);
    if (rattle_due)
        rattle_due(track, event, site);
}
