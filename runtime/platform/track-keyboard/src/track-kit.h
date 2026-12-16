#ifndef DK_TRACK_KIT_H
#define DK_TRACK_KIT_H

#include "track-canopy.h"

extern uintptr_t tk_fw_project(void);
extern uintptr_t tk_fw_active_kit(uintptr_t project);
extern int32_t tk_fw_track_type(uintptr_t kit, uint32_t track);
extern uint32_t tk_fw_midi_mode(uint32_t track);

/* Local to one UI pass. Never retain a kit pointer across passes or use the
 * active kit to classify a queued pattern's tracks. */
typedef struct {
    int16_t type; /* Native machine byte, or -1 without a Sound. */
    bool midi, canopy;
} TkNativeTrack;

typedef struct TkNativeKit {
    uintptr_t kit;
    TkNativeTrack tracks[TK_TRACKS];
} TkNativeKit;

static inline uintptr_t tk_active_kit(void)
{
    uintptr_t project = tk_fw_project();
    return project ? tk_fw_active_kit(project) : 0;
}

static inline TkNativeTrack tk_read_track(uintptr_t kit, uint8_t track)
{
    if (!kit || track >= TK_TRACKS)
        return (TkNativeTrack){.type = -1};
    int type = tk_fw_track_type(kit, track);
    bool midi = tk_fw_midi_mode(track) != 0;
    return (TkNativeTrack){.type = (unsigned)type <= UINT8_MAX ? type : -1,
                           .midi = midi,
                           .canopy = !midi && tk_canopy_is_owner(track, type)};
}

static inline void tk_read_kit(TkNativeKit *snapshot)
{
    snapshot->kit = tk_active_kit();
    for (uint8_t track = 0; track < TK_TRACKS; ++track)
        snapshot->tracks[track] = tk_read_track(snapshot->kit, track);
}

#endif
