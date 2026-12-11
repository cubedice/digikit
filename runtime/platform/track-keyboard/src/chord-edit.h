/* The chord in hand on the CHORDS page: a root, the notes of its voicing, and the chord
 * builder's shape that gives those notes when one does. It reads no firmware and no
 * pattern: the page (progression-view.c) holds what is saved, and where. */
#ifndef DK_CHORD_EDIT_H
#define DK_CHORD_EDIT_H

#include "track-keyboard.h"

typedef struct {
    uint8_t root; /* A note, C as 0. A chord has no octave: each track that plays it gives one. */
    uint8_t key;  /* The KEY of the track that edits, or zero. */
    /* While keys build the chord: one more than the pitch its notes are counted from, and
     * whether one key alone has chosen a chord of the KEY. Zero when they do not. */
    uint8_t played;
    bool lone;
    uint8_t type; /* The chord type latched with TRIG 13–16, or zero. */
    bool build;   /* `shape` gives `voicing`, so TYPE, EXT and VOIC go on from it. */
    TkBuild shape;
    TkChordMemory voicing;
} TkChordEdit;

/* Opening the page: until a chord gives a shape, TYPE starts from a major triad. */
void tk_chord_edit_open(TkChordEdit *edit);
void tk_chord_edit_key(TkChordEdit *edit, uint8_t key);
/* A chord that exists: a saved one, or the chord builder's as it sounds from `pitch`. */
void tk_chord_edit_take(TkChordEdit *edit, uint8_t root, const TkChordMemory *voicing);
void tk_chord_edit_capture(TkChordEdit *edit, uint8_t pitch, const TkRecipe *voiced);
/* Before the first chord: the tonic chord of the KEY, or C major. */
void tk_chord_edit_default(TkChordEdit *edit);
/* Only the notes of a chord are stored. Find the builder shape that gives exactly
 * these notes, so that TYPE, EXT and VOIC go on from the saved chord. */
void tk_chord_edit_recognise(TkChordEdit *edit);
/* The notes of a chord memory on the root in hand. No TYPE gives them. */
void tk_chord_edit_voicing(TkChordEdit *edit, const TkChordMemory *notes);

enum TkChordEditControl {
    TK_CHORD_EDIT_ROOT,
    TK_CHORD_EDIT_TYPE,
    TK_CHORD_EDIT_EXT,
    TK_CHORD_EDIT_VOIC
};
/* One of the four encoders of the chord, by `steps`. `fresh` is a step that has no chord
 * and no edit yet: there ROOT walks the KEY, each root with its own quality. False when
 * the encoder changes nothing: EXT and VOIC on notes that no TYPE gives. */
bool tk_chord_edit_turn(TkChordEdit *edit, enum TkChordEditControl control, int steps, bool fresh);

enum TkChordEditNote {
    TK_CHORD_EDIT_SAME,   /* The note is in the chord already. */
    TK_CHORD_EDIT_FULL,   /* The chord has all its notes: this one is left out. */
    TK_CHORD_EDIT_CHANGED /* The chord in hand has changed. */
};
/* A played note. The first of a chord builds the chord of its KEY, or the latched type,
 * on that root; with a second the chord is the played notes themselves. A note is also
 * the first after any other change of the chord. */
enum TkChordEditNote tk_chord_edit_note(TkChordEdit *edit, uint8_t pitch, bool first);
/* TRIG 13–16 latch a type, and the same key again clears it. True when it changed the
 * chord that one key gave. */
bool tk_chord_edit_latch(TkChordEdit *edit, uint8_t type);
/* Note input starts over, with no type latched. */
void tk_chord_edit_listen(TkChordEdit *edit);
/* The type TRIG 13–16 show as in use: the latched one, else the quality of the
 * chord in hand, else the type one key builds. */
uint8_t tk_chord_edit_shown_type(const TkChordEdit *edit);

#endif
