#ifndef DK_TRACK_CAPTURE_H
#define DK_TRACK_CAPTURE_H

#include "track-service.h"

enum { TK_CAPTURE_OFF, TK_CAPTURE_LIVE, TK_CAPTURE_STEP, TK_CAPTURE_HELD };
/* Shared by the resident performance panels and the sequencer service. */
enum { RECORD_ACTIVE = 0x269, RECORD_GRID = 0x270, RECORD_LIVE = 0x271, RECORD_STEP = 0x272 };
/* A live recorder placement sampled when the chord changes. */
typedef struct {
    uint8_t step;
    int8_t micro;
} TkCaptureGrid;

typedef enum {
    TK_CAPTURE_LENGTH_STALE,
    TK_CAPTURE_LENGTH_PENDING,
    TK_CAPTURE_LENGTH_WRITTEN,
} TkCaptureLength;

/* Native recording still determines placement. Ingress and note-list commits
 * are paired by track, pitch and admission order before storing an extension.
 */
uint32_t tk_capture_midi_mode(void);
/* Step entry reads one shared cursor on the selected track. Live recording
 * resolves each destination's own placement. Advance once on final release. */
bool tk_split_grid(uint8_t track, bool step, TkCaptureGrid *grid);
void tk_split_advance(uint8_t track, uint8_t step);
/* A nonzero duration finalizes LEN. With zero ticks, velocity creates the
 * native trig or, when zero, withdraws it if the attachment failed. */
bool tk_split_native(uint8_t track, TkCaptureGrid grid, uint8_t pitch, uint8_t velocity,
                     uint64_t ticks);
bool tk_capture_input(uint8_t track, uint8_t source, uint8_t channel, uint32_t id, uint8_t pitch,
                      uint8_t velocity, bool step_record);
bool tk_capture_input_at(uint8_t track, uint8_t source, uint8_t channel, uint32_t id, uint8_t pitch,
                         uint8_t velocity, bool step_record, uint32_t now);
void tk_capture_shape_changed(uint8_t track);
void tk_capture_revoice(uint8_t track, const TkKey *root, const TkRecipe *recipe);
void tk_capture_panel_press(uint32_t key, uint32_t track, uint32_t pitch, uint32_t velocity,
                            uint32_t step_record, uint32_t tone);
void tk_capture_panel_release(uint32_t key);
void tk_capture_note_commit(uint32_t note_table, uint32_t track, uint32_t step, uint32_t pitch,
                            uint32_t velocity);
void tk_capture_live_commit(uint32_t note_table, uint32_t track, uint32_t step, uint32_t pitch,
                            uint32_t velocity, uintptr_t editor);
void tk_capture_poll(uint32_t edit_pattern, uint16_t bpm);
extern volatile uint32_t tk_capture_dropped;

#endif
