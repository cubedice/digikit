#ifndef DK_SCENES_VIEW_H
#define DK_SCENES_VIEW_H
#include <stdbool.h>
#include <stdint.h>

void tk_scenes_open(uint8_t track);
void tk_scenes_close(void);
void tk_scenes_paint(uint8_t *bitmap, uint8_t *font);
bool tk_scenes_tick(void);
void tk_scenes_turn(uint32_t knob, int32_t delta, bool pushed);
int tk_scenes_key(uint32_t key, uint32_t flags);
int tk_scenes_led(uint32_t logical);
#endif
