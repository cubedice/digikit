/* Pattern-level editors. PTN + KEYBOARD opens CHORDS, TRK + KEYBOARD opens SPLIT. */
#ifndef DK_TK_PATTERN_PAGE_H
#define DK_TK_PATTERN_PAGE_H

#include "track-keyboard.h"

enum { TK_PATTERN_PAGE = 0xff };

/* KEYBOARD press. The native view stack may only be pushed from the UI pass. */
bool tk_pattern_page_shortcut(void);
bool tk_pattern_page_scenes(void);
/* H on the TRIG pages schedules the same panel as PTN + KEYBOARD. */
void tk_pattern_page_chords(uint8_t track, uint8_t page, bool from_builder);
bool tk_trig_chord_capture(uint8_t track, int *root, TkRecipe *voiced);
extern bool tk_pattern_page_pending;
void tk_pattern_page_open(void);
uint8_t *tk_pattern_page_visible(void);
void tk_pattern_page_close(void);
uint8_t tk_pattern_page_track(void);
bool tk_pattern_page_keyboard(void);
bool tk_pattern_page_selecting(void);
bool tk_pattern_page_recording(void);

#endif
