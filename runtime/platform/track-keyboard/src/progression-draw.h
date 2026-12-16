/* The CHORDS page as it is shown: its picture and the lights of its keys. */
#ifndef DK_PROGRESSION_DRAW_H
#define DK_PROGRESSION_DRAW_H

#include "chord-edit.h"
#include "tonnetz.h"
#include "track-service.h"

enum TkProgInput { PROG_LEARN, PROG_NET_READY, PROG_NET };
enum TkProgStepRecord { PROG_STEP_OFF, PROG_STEP, PROG_JUMP };
enum { TK_FOLD_FRAMES = 8 };

/* The page. progression-view.c holds the one there is, and it alone changes it. */
typedef struct {
    uint8_t track, page, step;
    bool learning, dirty, saved, playing, recording, grid_recording, gesture, list;
    uint8_t step_record, jump_length;
    bool step_keyboard;
    uint32_t gesture_time;
    int16_t playhead;
    TkChordEdit chord;
    /* E or recording gives MAP the pads. HOME stays put across moves. */
    uint8_t input, move, focus, fold; /* Fold is 1..TK_FOLD_FRAMES, zero at rest. */
    bool alternate;
    TkPatternChord home;
    TkNetPads pads;
    /* Read-only display of the sequencer. Never replaces the edit cursor,
     * pending draft, pad destinations or audition state. */
    struct {
        TkPatternChord chord;
        uint16_t keys, step_ms;
        uint8_t end;
        uint32_t since;
        TkNetCamera camera;
    } live;
    /* The camera follows the same changes as the audio, including room
     * for a draft between all sixteen saved changes. */
    struct {
        uint8_t length, step, count, started;
        uint8_t marks[TK_PATTERN_CHORDS + 1];
        TkNetTriangle triangles[TK_PATTERN_CHORDS + 1];
        TkNetCamera camera;
    } preview;
} TkProgPage;

/* The same local recording modes enable writes and light stored steps red. */
static inline bool tk_prog_armed(const TkProgPage *page)
{
    return page->grid_recording || page->step_record || page->recording;
}

/* Keep the pad layout under the fingers when punching into a running loop. */
static inline bool tk_prog_preview(const TkProgPage *page)
{
    return page->preview.length && !page->recording && !page->grid_recording;
}

/* The same targets drive the preview names, the pad lights and the notes. */
static inline TkPatternChord tk_prog_target(const TkProgPage *page, unsigned index)
{
    if (page->alternate) {
        /* Two reversible pairs: fifths and whole steps. Preserve the exact voicing. */
        static const int8_t offsets[] = {7, -7, 2, -2};
        return (TkPatternChord){.root = (uint8_t)((page->chord.root + 12 + offsets[index]) % 12),
                                .voicing = page->chord.voicing};
    }
    if (index == 3)
        return page->home;
    return (TkPatternChord){.root =
                                tk_net_pad_root(page->chord.root, page->pads.minor, (uint8_t)index),
                            .voicing = page->pads.other};
}

/* The page owns the note keys in these modes. MAP takes each note as a root. */
static inline bool tk_prog_input(const TkProgPage *page)
{
    if (page->step_record)
        return page->step_keyboard;
    return !page->grid_recording && (page->learning || page->recording || page->input == PROG_NET);
}

/* Recording plays the selected layout without changing pad ownership
 * after the transport leaves record. */
static inline bool tk_prog_map_input(const TkProgPage *page)
{
    return page->input != PROG_LEARN && tk_prog_input(page);
}

void tk_prog_draw(const TkProgPage *page, uint8_t *bitmap, uint8_t *font);
/* Only neighbouring triads with a shared edge can animate. */
bool tk_prog_has_triangle(const TkProgPage *page);
void tk_prog_map(const TkProgPage *page, uint8_t *bitmap, uint8_t *font, uint16_t pitches);
void tk_prog_camera_draw(const TkNetCamera *camera, uint8_t *bitmap, uint8_t *font,
                         uint16_t pitches);
/* The light of a TRIG or PAGE key of the shown page. */
bool tk_prog_step_blink(void);
int tk_prog_led(const TkProgPage *page, uint32_t logical);
/* The name of a chord and a tag that changes with it. */
uint16_t tk_prog_chord_name(char name[12], const TkPatternChord *chord);

#endif
