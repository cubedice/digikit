/* The CHORDS editor, opened from the pattern or a TRIG page. */
#ifndef DK_PROGRESSION_VIEW_H
#define DK_PROGRESSION_VIEW_H

#include <stdbool.h>
#include <stdint.h>

/* What the service asks, through the seam. */

/* The track that auditions chords and the step being edited: TK_TRACKS
 * and TK_STEPS while no view shows it. */
uint8_t tk_prog_view_track(void);
uint8_t tk_prog_view_step(void);
uint8_t tk_prog_view_display_step(void);
/* TRIG 1-16 as 0-15, PAGE as 16 and KEYBOARD as 17. Return true for an owned event. */
enum { TK_PROG_PAD_UP = 0x80 };
bool tk_prog_view_pad_key(uint8_t index, bool func);
static inline bool tk_prog_view_pad(uint8_t index)
{
    return tk_prog_view_pad_key(index, false);
}
/* The light of a TRIG, PAGE or KEYBOARD key, or -1 where the page gives none. */
int tk_prog_view_led(uint32_t logical);
/* Before the native sequencer handles RECORD, PLAY and STOP. */
bool tk_prog_transport_key(uint32_t key, uint32_t flags);
/* KEYS and MAP monitor whole chords on the selected track. */
bool tk_prog_view_learning(uint8_t track);
bool tk_prog_view_recording(uint8_t track);
/* A note played to this track, or with 0x80 its release: true when the page took it. */
bool tk_prog_view_note(uint8_t track, uint8_t pitch);
/* Another pattern is edited: close the page and go back to its first step. */
void tk_prog_view_reset(void);

/* What the TRIG view asks. */

/* Open on a TRIG page or TK_PATTERN_PAGE. Only the builder brings a held chord. */
void tk_prog_view_open(uint8_t *view, uint8_t track, uint32_t page, bool from_builder);
void tk_prog_view_dismiss(void);
bool tk_prog_view_is_open(void);
/* Whether this page of the view is the CHORDS page. Any other closes it. */
bool tk_prog_view_shown(uint8_t track, uint32_t page, bool active);
void tk_prog_view_draw(uint8_t *view, uint8_t *bitmap, uint8_t *font);
/* Follow the sequencer's step while the page is open. */
void tk_prog_view_poll(void);
/* Temporary replacement for the full-screen editor header, or NULL. */
const char *tk_prog_view_notice(void);
/* Between polls, advance only an active Tonnetz fold. */
void tk_prog_view_animate(void);
/* A key or an encoder of the view: true when the page took it. */
bool tk_prog_view_key(uint8_t *view, uint8_t track, uint32_t page, bool active, uint32_t key,
                      uint32_t flags);
bool tk_prog_view_turn(uint8_t *view, uint8_t track, uint32_t page, bool active, uint32_t knob,
                       int32_t delta);
/* The chord name and its redraw tag. While stopped use the selected step.
 * Only the running pattern supplies pitch classes in *playing. */
uint16_t tk_prog_view_chord_name(char name[12], uint16_t *playing);
/* The pages of the edited pattern, sixteen steps each, as the sequencer counts them. */
unsigned tk_prog_view_pages(void);

#endif
