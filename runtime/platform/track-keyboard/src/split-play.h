#ifndef DK_TK_SPLIT_PLAY_H
#define DK_TK_SPLIT_PLAY_H

#include "split.h"

bool tk_split_settings(TkSplitConfig *config, bool write);
bool tk_split_sound(uint8_t track, uint32_t id, uint8_t pitch, uint8_t velocity,
                    const TkChordMemory *chord);
bool tk_split_pad(uint8_t pad, bool down, bool keyboard);
int tk_split_led(uint8_t pad, bool keyboard);
void tk_split_cancel(void);
void tk_split_midi(uint8_t route, uint8_t pitch, uint8_t velocity);
void tk_split_disconnect(uint8_t route);

#endif
