#ifndef DK_TRACK_PATTERN_FW_H
#define DK_TRACK_PATTERN_FW_H
#include "track-service.h"

TkPattern *tk_pattern_fw_get(uint32_t address);
const TkPattern *tk_pattern_fw_existing(uint32_t address);
const TkPattern *tk_pattern_fw_read(uint32_t address);
uint32_t tk_pattern_fw_generation(uint32_t address);
void tk_pattern_fw_dirty(uint32_t address);
TkPattern *tk_pattern_fw_peek(uint32_t address);
uint32_t tk_pattern_fw_track_base(uint32_t address, uint8_t *track);
void tk_pattern_fw_changed(uint32_t address);
uint32_t tk_pattern_fw_revision(void);
uint32_t tk_pattern_fw_selected_index(void);
int tk_pattern_fw_index(uint32_t address);
uint32_t tk_pattern_fw_selected(void);
bool tk_pattern_fw_note_step(uint32_t address, uint8_t track, uint8_t step);
enum TkWorkNotice {
    TK_WORK_NONE,
    TK_WORK_SAVE_BLOCKED,
    TK_WORK_PASTE_FULL,
    TK_WORK_PASTE_MEMORY,
    TK_WORK_READ_ONLY
};
/* Service the working-copy queue and surface newly refused edits. */
enum TkWorkNotice tk_pattern_fw_work_poll(uint32_t selected, uint32_t now);

#endif
