/* TRK + KEYBOARD. A pattern editor independent of the selected sound and its TRIG pages. */
#ifndef DK_TK_SPLIT_VIEW_H
#define DK_TK_SPLIT_VIEW_H

#include "split-play.h"

void tk_split_notice(const char *message);
/* The MIDI callback only hands the first eligible note to the UI pass. */
bool tk_split_learning(void);
bool tk_split_learn(uint8_t pitch);

void tk_split_view_open(uint8_t *view);
void tk_split_view_close(void);
bool tk_split_visible(void);
void tk_split_view_poll(void);
bool tk_split_keyboard(void);
bool tk_split_view_pad(uint8_t index);
int tk_split_view_led(uint32_t logical);
bool tk_split_view_key(uint8_t *view, uint32_t key, uint32_t flags);
bool tk_split_view_turn(uint8_t *view, uint32_t knob, int32_t delta);
void tk_split_view_draw(uint8_t *bitmap, uint8_t *font);

#endif
