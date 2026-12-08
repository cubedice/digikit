/* The TRIG page's second interface slot takes the view's interface pointer.
 * The TRIG handler delegates to stock while the service is absent. */
#include <stdint.h>

extern uint8_t tk_trig_turn(uint8_t *view, uint8_t *event);

uint8_t tk_trig_turn_interface(uint8_t *receiver, uint8_t *event)
{
    return tk_trig_turn(receiver - 4, event);
}
