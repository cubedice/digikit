#ifndef DK_SCENES_MODEL_H
#define DK_SCENES_MODEL_H

#include "scenes.h"

/* A bank belongs to one project image. IDs 0..31 are pairs (FOLD, DRFT)
 * for each track. 32 and 33 address PRISM (HALO, COLR). */
typedef struct {
    char name[7];
    uint8_t n;
    struct {
        uint8_t id;
        int8_t offset;
    } locks[SC_LOCKS];
} Scene;

typedef struct {
    Scene slots[SC_SLOTS];
} SceneBank;

enum { SC_BYTES = 4 + SC_SLOTS * (8 + 2 * SC_LOCKS) };

typedef struct {
    SceneBank bank;
    Scene draft;
    ScenePanel panel;
    uint8_t base[SC_TARGETS], list[SC_TARGETS];
    char name[7];
    uint8_t held[SC_SLOTS], held_count;
    int8_t pair[SC_TARGETS][2], target[SC_TARGETS];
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
