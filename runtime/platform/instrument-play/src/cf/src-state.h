/* Pure SRC control model. Input routing supplies an ownership token captured
 * for the view; stale events cannot mutate a new page, track or instance. */
#ifndef DK_CANOPY_SRC_STATE_H
#define DK_CANOPY_SRC_STATE_H
#include "preset.h"
/* CLOCK/BPM keep their old packed-lock IDs; neither is an editable control. */
enum {
    CS_TUNE = 32,
    CS_LEVEL = 33,
    CS_WAVE = 34,
    CS_CLOCK = 35,
    CS_BPM = 36,
    CS_FOLD_BIAS1 = 37,
    CS_FOLD_BIAS2,
    CS_FOLD_BIAS3,
    CS_FOLD_MOD,
    CS_NONE = 255,
    CS_SHARED_KEYBOARD = 8,
    CS_FAMILY_MASK = 0x70,
    CS_FOCUS_MS = 750,
    CS_LIST_TICKS = 4
};
enum { CS_STALE = -1, CS_READONLY = 0, CS_EDIT = 1, CS_NATIVE = 2 };
typedef struct {
    uint32_t generation, track, token, revision, pending, focus_at, metadata;
    uint16_t value[CP_CONTROLS];
    uint8_t page[16], visible, mode, clock, learned, modal, focus, focus_id;
    /* Base family in bits 0–2; bit 3 selects the shared keyboard layout. */
    uint8_t layout;
    uint32_t native_tune, native_tune_pending;
    /* Signed panel movement, not accelerated parameter increments. Keep each
     * encoder's partial list step separate from other knobs and contexts. */
    int8_t list_delta[8];
    uint8_t list_id[8];
    /* Both amounts fit in the former 16-bit legacy color slot. */
    uint8_t sync_amount, legacy_color;
    uint16_t wavetable[12];
    /* FM values fit in a byte. Use the recovered space for the remembered
     * Sync bank while keeping the exported 192-byte instance stride. */
    uint8_t fm[13], sync_shape, sync_window;
    int8_t sync_env;
    CpSyncWaveform sync_waveform;
    uint8_t reserved[4];
} CsState;
_Static_assert(sizeof(CsState) == 192, "stable SRC state stride");
static inline uint32_t cs_family(const CsState *s)
{
    return (s->metadata & CS_FAMILY_MASK) >> 4;
}
static inline int cs_is_fold_bias(uint32_t control)
{
    return control >= CS_FOLD_BIAS1 && control <= CS_FOLD_BIAS3;
}
/* Change the family and displayed bank in a held-lock view, without making
 * a live edit or issuing a new revision. The caller has validated wave. */
void cs_use_wave(CsState *, uint32_t wave);
/* Caller owns serial access. No retained view pointer or I/O. */
void cs_init(CsState *);
/* Import setup/preset/MIDI-selector changes into the same requested bank. */
void cs_sync(CsState *, const uint16_t values[CP_CONTROLS]);
void cs_import(CsState *, const CpPreset *);
void cs_metadata(CsState *, uint32_t metadata);
void cs_touch(CsState *);
void cs_native_tune(CsState *, uint32_t raw);
/* Always set (cs_init): the track keyboard's layout is CANOPY's only one. */
static inline int cs_shared_keyboard(const CsState *s)
{
    return !!(s->layout & CS_SHARED_KEYBOARD);
}
uint32_t cs_context(CsState *, uint32_t track, uint32_t generation, int visible, uint32_t page,
                    uint32_t mode, uint32_t clock, int learned, int modal);
uint32_t cs_pages(const CsState *);
enum CsSharedPage { CS_VOICE, CS_FM_ENV, CS_DETAIL, CS_SHARED_PAGES };
uint32_t cs_mapped_control(const CsState *, uint32_t encoder);
/* View-only choices: Velvet/Reed are followed by the five persisted wavetable
 * identifiers, then FM and hard sync. */
uint32_t cs_choice_value(const CsState *, uint32_t control);
uint32_t cs_choice_max(const CsState *, uint32_t control);
int cs_edit(CsState *, uint32_t token, uint32_t encoder, int32_t detents, uint32_t now_ms,
            uint32_t *id);
/* A trig-lock edit of the control under `encoder` from `current` (its locked
 * value): cs_edit's checks, bounds and list stepping, without changing the
 * bank or its revision. CS_EDIT leaves the new value in *next. */
int cs_lock_step(CsState *, uint32_t token, uint32_t encoder, int32_t detents, uint32_t now_ms,
                 uint32_t current, uint32_t *id, uint32_t *next);
int cs_focused(const CsState *, uint32_t now_ms);
/* A complete effective bank from the DSP, never a transport receipt. Values
 * must match before a pending marker is cleared; delayed ACKs are harmless. */
void cs_applied(CsState *, uint32_t generation, uint32_t revision, const uint32_t values[32],
                uint32_t tune);
#endif
