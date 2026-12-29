#ifndef DK_SCENES_MODEL_H
#define DK_SCENES_MODEL_H

#include "scenes.h"

enum {
    SC_VOICE,
    SC_ENV,
    SC_PHRASE,
    SC_DETAIL,
    SC_SAMPLE,
    SC_RELAY,
    SC_SETUP,
    SC_FILTER,
    SC_WIDTH,
    SC_AMP,
    SC_TRACK_FX,
    SC_RATTLE,
    SC_MOD1,
    SC_MOD2,
    SC_MOD3,
    SC_CHORUS,
    SC_DELAY,
    SC_REVERB,
    SC_OVERLOOP,
    SC_MIX,
    SC_INPUT,
    SC_SEND,
    SC_MASTER,
    SC_PAGES,
};

/* A project stores a stable address and signed gesture per changed knob. */
typedef struct {
    uint16_t id;
    int8_t offset;
} ScLock;
typedef struct {
    char name[7];
    uint8_t n;
    ScLock locks[SC_LOCKS];
} Scene;

typedef struct {
    Scene slots[SC_SLOTS];
} SceneBank;

enum { SC_BYTES = 4 + SC_SLOTS * (8 + 3 * SC_LOCKS), SC_UNION = 2 * SC_LOCKS, SC_ROWS = 200 };
typedef struct {
    uint8_t n;
    ScLock locks[SC_UNION];
} ScValues;
typedef struct {
    uint16_t id;
    uint8_t base;
    int8_t pair[2];
} ScEntry;

typedef struct {
    SceneBank bank;
    Scene draft;
    ScenePanel panel;
    ScEntry list[SC_ROWS];
    uint16_t cells[SC_PAGES][8];
    char name[7];
    uint8_t held[SC_SLOTS], held_count;
    ScValues target;
} Scenes;

/* The bank codec accepts a missing project key as the empty bank. */
bool sc_decode(SceneBank *out, const uint8_t *data, int size);
unsigned sc_encode(const SceneBank *bank, uint8_t *data);
bool sc_stage(const SceneBank *bank);
void sc_start(Scenes *s);
void sc_rescan(Scenes *s);
void sc_track(Scenes *s, uint8_t track);
void sc_pattern(Scenes *s, uint8_t pattern);
void sc_pad(Scenes *s, uint8_t slot, bool down);
void sc_drop_punch(Scenes *s);
bool sc_key(Scenes *s, unsigned key);
void sc_turn(Scenes *s, unsigned encoder, int delta);
void sc_click(Scenes *s, unsigned encoder);

#endif
