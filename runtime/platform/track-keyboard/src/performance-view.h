/* Three independent TRIG details. Only an active rhythm owns the step pads. */
#ifndef DK_TK_PERFORMANCE_VIEW_H
#define DK_TK_PERFORMANCE_VIEW_H

#include <stdbool.h>
#include <stdint.h>

enum TkPerformTab { TK_TAB_STYLE, TK_TAB_PATTERN, TK_TAB_INPUT };

void tk_perform_open(uint8_t *view, uint8_t track, uint8_t page, uint8_t tab);
void tk_perform_close(void);
bool tk_perform_active(void);
void tk_perform_refresh(void);
bool tk_perform_shown(uint8_t track, uint8_t page, bool active);
bool tk_perform_key(uint8_t *view, uint32_t key, uint32_t flags);
bool tk_perform_turn(uint8_t *view, uint8_t knob, int32_t delta);
void tk_perform_draw(uint8_t *view, uint8_t *bitmap, uint8_t *font);
bool tk_perform_pad(uint8_t index);
int tk_perform_led(uint32_t logical);

#endif
