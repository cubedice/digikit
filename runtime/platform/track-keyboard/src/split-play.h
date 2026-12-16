#ifndef DK_TK_SPLIT_PLAY_H
#define DK_TK_SPLIT_PLAY_H

#include "split.h"

/* A press would play this note, or the voice originally struck for a held pad. */
enum { TK_SPLIT_EMPTY = 255 };
typedef struct {
    uint8_t pitch;
    TkChordMemory voice;
} TkSplitKey;
typedef struct {
    TkSplitKey key[16], chord;
    uint16_t held, linked;
} TkSplitPreview;

bool tk_split_preview_changed(void);
void tk_split_preview(const TkSplitConfig *config, TkSplitPreview *preview);
bool tk_split_settings(TkSplitConfig *config, bool write);
bool tk_split_sound(uint8_t track, uint32_t id, uint8_t pitch, uint8_t velocity,
                    const TkChordMemory *chord);
bool tk_split_pad(uint8_t pad, bool down, bool keyboard);
int tk_split_led(uint8_t pad, bool keyboard);
void tk_split_cancel(void);
void tk_split_midi(uint8_t route, uint8_t pitch, uint8_t velocity);
void tk_split_disconnect(uint8_t route);

#endif
