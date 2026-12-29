/* SCENES addresses the admitted track, never the foreground SRC instance.
 * These are the two control IDs within a track. */
#ifndef DK_INSTRUMENT_SCENE_H
#define DK_INSTRUMENT_SCENE_H
#include <stdint.h>
#define SCENE_FOLD 0u
#define SCENE_DRFT 1u

/* The unmodulated knob value or -1 for an absent track or unsupported control. */
int32_t instrument_scene_value(uint32_t track, uint32_t param);
/* Replace both signed offsets. Zero releases the track even after admission changes. */
void instrument_scene_apply(uint32_t track, int32_t fold, int32_t drift);
#ifdef SCENE_OPTIONAL
#pragma weak instrument_scene_value
#pragma weak instrument_scene_apply
#endif
#endif
