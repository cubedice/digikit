/* What the TRIG view gives the pages built on it: the fields of the stock view,
 * the names of notes and chords, and the drawings and the encoder steps of ARP and KEYS. */
#ifndef DK_TRIG_VIEW_H
#define DK_TRIG_VIEW_H

#include "track-keyboard.h"

/* DTII OS 1.17 ParameterPageView fields. The installed vtable is specific to
 * the TRIG view. SRC, AMP, FX and MOD use other vtables. */
enum {
    EDITOR = 0x6c,
    TRACK_MODEL = 0x74,
    PAGES_BEGIN = 0x7c,
    PAGES_END = 0x80,
    PAGES_CAPACITY = 0x84,
    PAGE_INDEX = 0x90,
    FOCUS_TRACKER = 0x94,
    CONTROL_STATE = 0xb4,
    CONTROL_STATE_SIZE = 20,
    VIEW_PARAMETER_ACCESSOR = 0xc4,
    PARAMETER_READ = 0x28,
    PARAMETER_WRITE = 0x7c,
    PARAMETER_DRAW_CONTROL = 0x60,
    PARAMETER_CFADE = 0xcc,
    PARAMETER_RTRG = 0x104,
    PARAMETER_RATE = 0x107,
    SHOW_VALUES = 0x190,
    HELD_STEP_MASK = 0x258,
    EVENT_NUMBER = 12,
    EVENT_VALUE = 16,
    EVENT_PUSHED = 20,
    KEY_YES = 10,
    KEY_UP = 11,
    KEY_NO = 12,
    KEY_LEFT = 13,
    KEY_DOWN = 14,
    KEY_RIGHT = 15,
    KEY_RECORD = 19,
    KEY_PLAY = 20,
    KEY_STOP = 21,
    LED_KEYBOARD = 2,
    LED_RECORD = 10,
    LED_PLAY = 11,
    LED_STOP = 12,
    LED_TRIG = 26,
    LED_PAGE = 42,
    FIRST_ENCODER_KEY = 41,
    TRACK_LEVEL_INDEX = 8,
    AUDIO_TRIG_ID = 1,
    AUDIO_RETRIG_ID = 2,
    MIDI_TRIG_ID = 23,
    MIDI_RETRIG_ID = 24,
    STOCK_PAGES = 2,
    ARP_PAGE = 2,
    KEYS_PAGE = 3,
    ALL_PAGES = 4,
};

/* The stock record of the encoders that turned a moment ago, at FOCUS_TRACKER. */
void tk_trig_focus_touch(uint8_t *tracker, uint32_t encoder);
uint8_t tk_trig_focus_active(uint8_t *tracker, uint32_t encoder);

/* The shown view of this track's TRIG page, or NULL. */
uint8_t *tk_trig_visible(uint8_t track, uint32_t page);
int tk_trig_step_context(const uint8_t *view);

extern const char *const tk_trig_orders[];           /* By TK_ORDER_PLAY to TK_ORDER_PATTERN. */
extern const char *const tk_trig_chord_types[];      /* By TK_BUILD_AUTO to TK_BUILD_SUS. */
extern const char *const tk_trig_chord_extensions[]; /* By TK_BUILD_TRI to TK_BUILD_9. */
/* Each writes a name and returns its end; only the chord's name is terminated. */
char *tk_trig_pitch_class_name(char *out, unsigned pc);
char *tk_trig_pitch_name(char *out, uint8_t pitch);
char *tk_trig_chord_name(char name[12], TkBuild build, uint8_t root, const TkRecipe *voiced);
unsigned tk_trig_join_pitches(char *pitches);
void tk_trig_compact_name(char out[5], uint8_t root, const TkChordMemory *m);

/* One octave of keys from `left` with its lowest row at `bottom`, the stock switch of
 * the cell at `x`, `y` (false when the view cannot draw one), and a builder chord's
 * inversion as text. */
void tk_trig_draw_octave(uint8_t *bitmap, int left, int bottom, bool wide, uint16_t sounding,
                         uint16_t held);
bool tk_trig_draw_switch(uint8_t *view, uint8_t *bitmap, unsigned encoder, int x, int y, bool on);
bool tk_trig_draw_dial(uint8_t *view, uint8_t *bitmap, unsigned encoder, int value, int high);
void tk_trig_draw_inversion(uint8_t *bitmap, uint8_t *font, int x, int y, int inversion);

/* One step of a stepped setting for four counts of its encoder. A turn of another
 * encoder, page, track or step starts the count again, as tk_trig_encoder_reset does. */
int32_t tk_trig_discrete_delta(int32_t delta, uint8_t track, uint8_t page, uint8_t encoder,
                               uint8_t step);
void tk_trig_encoder_reset(void);

#endif
