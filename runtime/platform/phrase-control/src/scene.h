/* SCENES adapter IDs for the phrase controls, independent of the FX route. */
#ifndef DK_PHRASE_SCENE_H
#define DK_PHRASE_SCENE_H
#include <stdint.h>
#define SCENE_HALO 2u
#define SCENE_COLR 3u
#define SCENE_RATE 4u
#define SCENE_RPTS 5u
#define SCENE_SKEW 6u
#define SCENE_MIX 7u

/* Read the phrase owner's unmodulated value, or -1 when unavailable. */
int32_t phrase_scene_value(uint32_t param);
/* Replace the signed offsets in the outgoing controls. Zero restores the base. */
void phrase_scene_apply(const int8_t *amount);
#ifdef SCENE_OPTIONAL
#pragma weak phrase_scene_value
#pragma weak phrase_scene_apply
#endif
#endif
