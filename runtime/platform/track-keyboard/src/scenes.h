/* The display receives one immutable frame. Slot numbers start at 1, with
 * zero for LIVE. Tracks and parameter indices are zero based. */
#ifndef DK_TRACK_SCENES_H
#define DK_TRACK_SCENES_H

#include <stdbool.h>
#include <stdint.h>

enum {
    SC_PLAY,
    SC_PICK_A,
    SC_PICK_B,
    SC_PICK_EDIT,
    SC_EDIT,
    SC_CLEAR,
    SC_INSPECT,
    SC_NAME,
    SC_PAGE
};

enum { SC_SLOTS = 16, SC_LOCKS = 16, SC_FX = 32, SC_LEGACY = 34, SC_NONE = 255 };

typedef struct {
    uint16_t id;
    uint8_t base, a, b, value;
    bool locked;
} SceneRow;

typedef struct {
    uint8_t mode, pattern, mix, a, b, punch, edit, count, top, cursor, missing;
    bool bypass, compare;
    uint16_t stored;
    const char *left, *right, *name, *notice;
    SceneRow rows[3];
    uint8_t page, track, focus;
    bool values;
    SceneRow knobs[8];
} ScenePanel;

void tk_scenes_draw(const ScenePanel *p, uint8_t *bitmap, uint8_t *font);

#endif
