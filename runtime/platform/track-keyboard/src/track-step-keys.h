#ifndef DK_TRACK_STEP_KEYS_H
#define DK_TRACK_STEP_KEYS_H

#include <dk/core/module.h>
#include "track-service.h"

void tk_step_keys_init(dk_module_ctx *ctx);
bool tk_step_keys_open(const TkNotesDraft *notes, const TkSeedNote *root, const TkRecipe *opening,
                       const TkSeed *play, bool recorded, const TkParams *fixed);
void tk_step_keys_close(void);
bool tk_step_keys_active(uint8_t track);
/* True when the editor owns the note. Only note-on changes membership. */
bool tk_step_keys_note(uint8_t track, uint8_t pitch, uint8_t velocity);
int tk_step_keys_led(uint32_t index);

#endif
