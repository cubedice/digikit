/* The CHORDS page as it is shown: its picture and the lights of its keys. */
#ifndef DK_PROGRESSION_DRAW_H
#define DK_PROGRESSION_DRAW_H

#include "chord-edit.h"
#include "track-service.h"

enum TkProgInput { PROG_LEARN, PROG_NET_READY, PROG_NET };

/* The page. progression-view.c holds the one there is, and it alone changes it. */
typedef struct {
    uint8_t track, page, step, memory, fill;
    uint8_t held; /* Keys down while LEARN or REC takes notes. */
    bool learning, dirty, saved, recording, gesture, list;
    uint32_t gesture_time;
    int16_t playhead;
    TkChordEdit chord;
    /* NET takes over the pads only after E is pressed. HOME stays put across moves. */
    uint8_t input, move, review, review_page, net_focus;
    TkNetConfig net;
    TkPatternChord home;
} TkProgPage;

/* The page owns the note keys in these modes. NET takes each note as a root. */
static inline bool tk_prog_input(const TkProgPage *page)
{
    return page->learning || page->recording || page->input == PROG_NET;
}

void tk_prog_draw(const TkProgPage *page, uint8_t *view, uint8_t *bitmap, uint8_t *font);
/* The light of a TRIG or PAGE key of the shown page. */
int tk_prog_led(const TkProgPage *page, uint32_t logical);
/* The name of a chord and a tag that changes with it. */
uint16_t tk_prog_chord_name(char name[12], const TkPatternChord *chord);

#endif
