/* Pattern-level editors. PTN + KEYBOARD opens CHORDS, TRK + KEYBOARD opens SPLIT. */
#ifndef DK_TK_PATTERN_PAGE_H
#define DK_TK_PATTERN_PAGE_H

#include <stdbool.h>
#include <stdint.h>

enum { TK_PATTERN_PAGE = 0xff };

/* KEYBOARD press. The native view stack may only be pushed from the UI pass. */
bool tk_pattern_page_shortcut(void);
extern bool tk_pattern_page_pending;
void tk_pattern_page_open(void);
uint8_t *tk_pattern_page_visible(void);
void tk_pattern_page_close(void);
uint8_t tk_pattern_page_track(void);
bool tk_pattern_page_keyboard(void);
bool tk_pattern_page_selecting(void);

#endif
