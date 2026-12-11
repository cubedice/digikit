/* The CHORDS page as it is shown: its picture and the lights of its keys. */
#ifndef DK_PROGRESSION_DRAW_H
#define DK_PROGRESSION_DRAW_H

#include "chord-edit.h"

/* The page. progression-view.c holds the one there is, and it alone changes it. */
typedef struct {
    uint8_t track, page, step, memory, grid, fill;
    uint8_t held; /* Keys down while LEARN or REC takes notes. */
    bool learning, dirty, saved, recording, gesture, list;
    uint32_t gesture_time;
    int16_t playhead;
    TkChordEdit chord;
} TkProgPage;

/* LEARN and REC both take the pads and the routed keyboard as note input. */
static inline bool tk_prog_input(const TkProgPage *page)
{
    return page->learning || page->recording;
}

void tk_prog_draw(const TkProgPage *page, uint8_t *view, uint8_t *bitmap, uint8_t *font);
/* The light of a TRIG or PAGE key of the shown page. */
int tk_prog_led(const TkProgPage *page, uint32_t logical);
/* The name of the chord the progression gives at this step, and a tag that changes with it. */
uint16_t tk_prog_chord_name(char name[12], uint8_t step);

#endif
