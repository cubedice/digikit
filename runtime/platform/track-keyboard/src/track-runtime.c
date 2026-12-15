#include "track-native.h"
#include "split-play.h"
#include "progression-view.h"
#include "performance-view.h"
#include "track-canopy.h"
#include "track-capture.h"
#include "track-memory.h"
#include "track-midi.h"
#include "track-pattern-fw.h"
#include "track-pool.h"
#include "track-sequence.h"
#include "track-step-keys.h"
#include "track-timeline.h"
#include "tk-seam.h"

#include "dkrt.h"
#include "dk_fw_input.h"
#include "dk_ui_core.h"

extern uint32_t pp_current_pattern(void);
extern uint32_t pp_transport_running(void);
extern uint32_t pp_selected_tempo(void);
#ifdef DK_SERVICE
#define pp_position ((volatile uint32_t *)TK_DATA(pp_position))
#else
extern volatile uint32_t pp_position[16];
#endif
extern uint32_t dkrt_irq_mask(void);
extern void dkrt_irq_restore(uint32_t);
extern char *tk_trig_decimal(char *out, unsigned value);
extern char *tk_trig_pitch_name(char *out, uint8_t pitch);
extern void tk_trig_notes_title(char *title, uint8_t track, int step, int pitch);
extern void tk_trig_refresh_keys(void);
extern void tk_mod_poll(uint8_t track, bool midi);

static uint32_t pattern, editing_pattern, revision, block, boundary, block_fraction;
static uint32_t stopped_boundary;
static bool was_running;
static uint8_t progression_preview_step;
static uint16_t progression_pads;
static uint8_t progression_pad_pitch[12];
static uint16_t build_led_notes;
static uint8_t build_led_root;
static uint16_t registered;
static uint8_t kind[TK_TRACKS], panel_track[TK_NOTES];
static uint8_t keyboard_track = TK_TRACKS;
static uint16_t panel_claims, canceled_panel, build_claims, selector_claims, chord_keys;
extern bool tk_chord_keyboard_fold(uint8_t track);
extern uint16_t tk_chord_view_scale(uint8_t track);
extern uint8_t tk_chord_view_type(uint8_t track);
extern bool tk_chord_view_memories(uint8_t track);
extern void tk_chord_memory_changed(void);
extern int tk_chord_memory_led(uint8_t slot);
/* The claims of TRIG presses outside keyboard mode (tk_panel_trig_on): each belongs to its key's track, so the keyboard's focus
 * leaves them alone and only their release (or a cancel) ends them. */
static uint16_t trig_claims;
static uint8_t retrig_track[TK_NOTES];
static uint16_t retrig_keys;
volatile uint32_t tk_panel_claim_hits;
static bool polling;
static TkNotesDraft draft;
static dk_ui_menu *notes_menu, *note_menu, *selector_menu, *pool_menu;
static bool notes_dirty, notes_choosing_step, notes_existing_step;
static uint8_t note_bank;
static uint16_t note_steps, pool_eligible;
static bool pool_active;
static uint32_t notes_title_at, notes_title_key;
static bool notes_fixed;
static void picker_enter(void);
static bool open_step_keys(void);
static uint8_t pool_owner;
static int32_t note_index, note_offset, note_velocity;
static int32_t selector_octave, selector_channel;

static void notes_update_title(void)
{
    const int step = draft.step_scope && !notes_choosing_step ? draft.step : -1;
    uint32_t token;
    int pitch = notes_choosing_step ? -1 : tk_trig_arp_pitch(draft.track, &token);
    if (pitch >= 0 && kind[draft.track] != TK_NATIVE_CANOPY &&
        !tk_native_sounding(draft.track, token))
        pitch = -1;
    /* The three fields fit individually in a byte. The extra track count
     * keeps zero reserved for the initial title. */
    uint32_t key =
        ((uint32_t)(draft.track + 1) << 16) | ((uint32_t)(step + 1) << 8) | (uint32_t)(pitch + 1);
    if (key == notes_title_key)
        return;
    notes_title_key = key;
    char title[DK_UI_ROW];
    tk_trig_notes_title(title, draft.track, step, pitch);
    dk_ui_core_list_title(notes_menu, title);
}

static void close_notes(void)
{
    tk_step_keys_close();
    tk_timeline_close();
    pool_active = false;
    if (pool_menu && dk_ui_menu_is_open(pool_menu))
        dk_ui_menu_close(pool_menu);
    if (selector_menu && dk_ui_menu_is_open(selector_menu))
        dk_ui_menu_close(selector_menu);
    if (note_menu && dk_ui_menu_is_open(note_menu))
        dk_ui_menu_close(note_menu);
    if (notes_menu && dk_ui_menu_is_open(notes_menu))
        dk_ui_menu_close(notes_menu);
    draft.open = false;
}

uint16_t tk_runtime_learn_mask(void)
{
    return draft.open && draft.learn && draft.track < TK_TRACKS ? (uint16_t)(1u << draft.track) : 0;
}

int tk_trig_learn_read(uint8_t track, TkNotesDraft *out)
{
    if (!draft.open || !draft.learn || draft.track != track)
        return -1;
    if (out)
        *out = draft;
    return draft.recipe.count;
}

void tk_runtime_midi_busy(void)
{
    static uint32_t last_notice;
    const uint32_t now = dkrt_blocks() | 1u;
    if (!last_notice || now - last_notice >= 1500u) {
        last_notice = now;
        dk_ui_toast(dk_ui_core_handle(), "MIDI BUSY");
    }
}

bool tk_runtime_learn_note(uint8_t track, uint8_t pitch, uint8_t velocity)
{
    if (tk_trig_learn_read(track, NULL) < 0)
        return false;
    if (!tk_notes_append(&draft, pitch, velocity))
        dk_ui_toast(dk_ui_core_handle(), "NOTES FULL");
    return true;
}

uint16_t tk_runtime_edit_mask(void)
{
    uint8_t track = tk_prog_view_track();
    if (tk_prog_view_learning(track))
        return (uint16_t)(1u << track);
    return tk_step_keys_active(draft.track) ? (uint16_t)(1u << draft.track) : 0;
}

/* A chord recorded into the progression is heard as it is played: each note
 * sounds alone on the editor's track, under an ID no panel key uses. */
enum { PROGRESSION_TONE = 0x100 };
static uint8_t progression_tone_track = TK_TRACKS;

static void progression_tone(uint8_t track, uint8_t pitch, uint8_t velocity)
{
    if (!velocity) {
        tk_service_release(track, TK_PANEL, 0, PROGRESSION_TONE | pitch);
    } else if (tk_service_panel_tone(track, PROGRESSION_TONE | pitch, pitch, velocity, false, -1)) {
        progression_tone_track = track;
    }
}

bool tk_runtime_edit_note(uint8_t track, uint8_t pitch, uint8_t velocity)
{
    if (tk_prog_view_learning(track)) {
        bool recording = tk_prog_view_recording(track);
        bool taken = velocity && tk_prog_view_note(track, pitch);
        if (!velocity)
            tk_prog_view_note(track, pitch | 0x80u); /* The editor counts held keys. */
        if (recording && (taken || !velocity))
            progression_tone(track, pitch, velocity);
        return taken;
    }
    return tk_step_keys_note(track, pitch, velocity);
}

static uint32_t pattern_snapshot(void)
{
    uint32_t flags = pp_position[5], audible = pp_position[6], committed = pp_position[3];
    /* A START can be native-running before the frame contains its position.
     * Until a new boundary arrives, follow the scheduled pattern armed at STOP. */
    if ((flags & 2u) && committed != stopped_boundary)
        return (flags & 1u) && audible ? audible : pattern;
    return pp_current_pattern();
}

static uint8_t playing_step(uint32_t address)
{
    uint32_t step =
        (pp_position[5] & 1u) && pp_position[6] == address && pp_position[3] != stopped_boundary
            ? pp_position[7]
            : 0;
    return (uint8_t)(step < TK_STEPS ? step : TK_STEPS - 1u);
}

void tk_panel_cancel(void)
{
    keyboard_track = TK_TRACKS;
    for (uint8_t key = 0; key < TK_NOTES; ++key) {
        if (build_claims & (1u << key))
            tk_service_build_type(panel_track[key], TK_PANEL, 0, key,
                                  (uint8_t)(TK_BUILD_DIM + key - 12u), false);
        else if (panel_claims & (1u << key)) {
            if (selector_claims & (1u << key))
                tk_service_select_key(panel_track[key], TK_PANEL, 0, key, 0, false);
            tk_service_release(panel_track[key], TK_PANEL, 0, key);
        }
    }
    build_claims = selector_claims = 0;
    canceled_panel |= panel_claims;
    panel_claims = 0;
    trig_claims = 0;
}

static void clear_retrigs(void)
{
    for (uint8_t key = 0; key < TK_NOTES; ++key)
        if (retrig_keys & (1u << key))
            tk_service_manual_retrig(retrig_track[key], false);
    retrig_keys = 0;
}

/* The keyboard's focus (core/keyboard-panel: the selected track in keyboard mode, IP_NONE outside it): a key held on another track
 * ends with every panel note. A TRIG press outside keyboard mode is not the keyboard's: it plays on until its release. */
void tk_panel_focus(uint32_t track)
{
    for (uint8_t key = 0; key < TK_NOTES; ++key)
        if ((panel_claims & ~(trig_claims | chord_keys) & (1u << key)) &&
            panel_track[key] != track) {
            tk_panel_cancel();
            break;
        }
    keyboard_track = track < TK_TRACKS ? (uint8_t)track : TK_TRACKS;
}

static uint16_t fold_layout(uint32_t track, uint8_t *base, TkFold *fold)
{
    if (track >= TK_TRACKS || track == tk_chord_view_track() ||
        (tk_runtime_learn_mask() & (1u << track)) ||
        (!tk_chord_keyboard_fold((uint8_t)track) &&
         !tk_service_follows_progression((uint8_t)track)) ||
        tk_service_progression_mode((uint8_t)track) == TK_CHORD_PROG_TONE)
        return 0; /* A TONE track's keys are chord degrees: the service maps them. */
    int step =
        tk_capture_midi_mode() == TK_CAPTURE_STEP ? tk_progression_step_cursor((uint8_t)track) : -1;
    uint16_t notes =
        tk_service_fold_notes((uint8_t)track, step < 0 ? TK_STEPS : (uint8_t)step, fold);
    if (notes)
        *base = (uint8_t)(tk_chord_view_root_base((uint8_t)track) + fold->tonic);
    return notes;
}

static int progression_key(uint8_t track, uint16_t notes, uint8_t base, uint8_t key)
{
    if (tk_chord_keyboard_fold(track))
        return tk_fold_pitch(notes, base, key);
    int pitch = base - base % 12u + key;
    return pitch <= 127 ? pitch : -1;
}

/* Skip the stock octave lookup on the hot LED path unless split is enabled. */
static int split_key(uint8_t track, uint8_t pad)
{
    const TkTrackConfig *c = tk_service_active_config(track);
    return c && c->performance.split ? tk_service_split(track, tk_chord_view_root_base(track), pad)
                                     : -2;
}

/* Zero defers to the stock mapping. One consumes an unavailable pad.
 * Pitches are encoded as pitch + 2, with bit 8 set for a full chord. */
uint32_t tk_panel_fold_key(uint32_t key, uint32_t track)
{
    if (key >= TK_NOTES)
        return 0;
    if (track < TK_TRACKS && track != tk_chord_view_track() &&
        !(tk_runtime_learn_mask() & (1u << track))) {
        int pitch = split_key((uint8_t)track, (uint8_t)key);
        if (pitch != -2)
            return pitch < 0 ? 1u : ((uint32_t)pitch + 2u) | (key >= 8u ? 0x100u : 0);
    }
    uint8_t base = 0;
    TkFold fold;
    uint16_t notes = fold_layout(track, &base, &fold);
    if (!notes)
        return 0;
    int pitch = progression_key((uint8_t)track, notes, base, (uint8_t)key);
    if (pitch < 0)
        return 1u;
    return ((uint32_t)pitch + 2u) | (tk_chord_keyboard_fold((uint8_t)track) ? 0u : 0x100u);
}

/* The CHORD editor and the unfolded keyboard share chromatic roots
 * and silent modifiers, including live and step recording. */
uint32_t tk_panel_build_key(uint32_t key, uint32_t track)
{
    if (key >= 16u || track >= TK_TRACKS ||
        (tk_chord_view_track() != track && ((tk_runtime_learn_mask() & (1u << track)) ||
                                            !tk_service_build_keys((uint8_t)track, NULL))))
        return 0;
    if (key < 12u)
        return 2u + tk_chord_view_root_base((uint8_t)track) + key;
    uint16_t mask = (uint16_t)(1u << key);
    if (!((panel_claims | canceled_panel) & mask)) {
        tk_service_build_type((uint8_t)track, TK_PANEL, 0, key, (uint8_t)(TK_BUILD_DIM + key - 12u),
                              true);
        panel_track[key] = (uint8_t)track;
        panel_claims |= mask;
        build_claims |= mask;
        trig_claims &= (uint16_t)~mask;
    }
    return 1;
}

static bool refresh_pattern(void)
{
    uint32_t sr = dkrt_irq_mask();
    bool running = pp_transport_running() != 0;
    if (!running)
        stopped_boundary = pp_position[3];
    uint32_t next = running ? pattern_snapshot() : 0;
    uint8_t next_step = running ? playing_step(next) : 0;
    dkrt_irq_restore(sr);
    uint32_t edit = tk_pattern_fw_selected();
    if (!edit)
        edit = pp_current_pattern();
    uint32_t stamp = tk_pattern_fw_revision();
    bool project_data_changed = stamp != revision;
    if (running != was_running)
        tk_notes_stop_audition();
    if (next != pattern || edit != editing_pattern || project_data_changed) {
        if (edit != editing_pattern || project_data_changed) {
            tk_split_cancel();
            close_notes();
            tk_prog_view_reset();
            tk_perform_close();
            progression_preview_step = 0;
        }
        if (project_data_changed) {
            clear_retrigs();
            tk_panel_cancel();
            tk_midi_reset();
            tk_sequence_reset();
            tk_capture_poll(0, 0);
            tk_service_stop();
        }
        if (edit != editing_pattern || project_data_changed) {
            tk_service_edit_address(edit, tk_pattern_fw_read(edit));
            tk_capture_poll(edit, (uint16_t)pp_selected_tempo());
        }
        tk_service_play_address_at(next, tk_pattern_fw_read(next),
                                   running ? next_step : progression_preview_step);
        pattern = next;
        editing_pattern = edit;
        revision = stamp;
    }
    if (was_running && !running) {
        tk_split_cancel();
        tk_service_stop();
    }
    was_running = running;
    return edit != 0;
}

static bool can_prepare_track(uint8_t track, const TkPattern *destination,
                              TkSequenceNativeTarget target, uintptr_t active_kit)
{
    const TkTrackConfig *active = tk_service_active_config(track);
    const TkTrackConfig *next = &destination->tracks[track];
    if (!active)
        return false;
    if (kind[track] == TK_NATIVE_CANOPY) {
        /* An early seed can use the active CANOPY Sound only when both
         * patterns share that Sound. The shared keyboard plays every CANOPY
         * track, so neither pattern needs an override of its own. */
        return active_kit && target.kit == active_kit && tk_canopy_routed(track);
    }
    if (kind[track] == TK_NATIVE_RELAY)
        return active_kit && target.kit == active_kit && !active->helpers && !next->helpers;
    if (tk_sequence_target_kind(target.kit, track) != (int)kind[track])
        return false;
    /* MIDI sends through the active kit's channel. Audio has a detached
     * Sound snapshot, but pooled audio depends on the current voice group. */
    if (kind[track] == TK_NATIVE_MIDI)
        return target.kit == active_kit;
    return !active->helpers && !next->helpers;
}

static void prepare_sequence_targets(void)
{
    if (!was_running || !pattern)
        return;
    TkSequenceNativeTarget native[TK_SEQUENCE_TARGETS];
    TkSequenceTarget targets[TK_SEQUENCE_TARGETS];
    unsigned count = 0;
    tk_sequence_native_targets(native);
    uintptr_t active_kit = tk_active_kit();
    for (unsigned i = 0; i < TK_SEQUENCE_TARGETS; ++i) {
        uint32_t address = native[i].address;
        if (!address || address == pattern)
            continue;
        bool already_prepared = false;
        for (unsigned j = 0; j < count; ++j)
            already_prepared |= targets[j].address == address;
        if (already_prepared)
            continue;
        const TkPattern *destination = tk_pattern_fw_read(address);
        if (!destination)
            continue;
        uint16_t blocked = (uint16_t)~registered;
        for (uint8_t track = 0; track < TK_TRACKS; ++track)
            if ((registered & (UINT32_C(1) << track)) &&
                !can_prepare_track(track, destination, native[i], active_kit))
                blocked |= (uint16_t)(UINT32_C(1) << track);
        targets[count++] = (TkSequenceTarget){address, destination, blocked};
    }
    tk_sequence_prepare(targets, count);
}

static void update_pool(const TkNativeKit *snapshot)
{
    tk_pool_fw_update(pattern ? pattern : editing_pattern, editing_pattern,
                      tk_service_active_config(0), !was_running, snapshot);
}

static void poll(void)
{
    if (!refresh_pattern())
        return;
    const bool update_mod = dkrt_blocks() != block;
    TkNativeKit snapshot;
    tk_read_kit(&snapshot);
    for (uint8_t track = 0; track < TK_TRACKS; ++track) {
        uint16_t mask = (uint16_t)(1u << track);
        TkNativeTrack native = snapshot.tracks[track];
        int type =
            tk_pool_fw_reserved(track) ? TK_NATIVE_UNSUPPORTED : tk_native_track_kind(native);
        if ((registered & mask) && type != kind[track]) {
            tk_midi_cancel_track(track);
            tk_service_set_backend(track, NULL);
            tk_service_harmony_mod(track, 0, 0);
            tk_service_pattern_mod(track, 0);
            if (kind[track] == TK_NATIVE_CANOPY)
                tk_canopy_sync(track, false);
            registered &= (uint16_t)~mask;
        }
        if (!(registered & mask) && type != TK_NATIVE_UNSUPPORTED && tk_native_idle(track)) {
            TkTrackBackend backend;
            if (type == TK_NATIVE_CANOPY)
                tk_canopy_backend(&backend);
            else if (type == TK_NATIVE_RELAY)
                tk_native_relay_backend(&backend);
            else
                tk_native_backend(type == TK_NATIVE_MIDI, &backend);
            if (tk_service_set_backend(track, &backend)) {
                kind[track] = (uint8_t)type;
                registered |= mask;
            }
        }
        if (type == TK_NATIVE_CANOPY)
            tk_canopy_sync(track, true);
        /* A stock sample track's chord copies and hidden voices (finding 375) */
        uint8_t extra =
            (registered & mask) && type == TK_NATIVE_AUDIO ? tk_native_copies(native) : 0;
        if (type != TK_NATIVE_CANOPY && (type == TK_NATIVE_AUDIO || type == TK_NATIVE_RELAY) &&
            (registered & mask))
            tk_service_set_voice_capacity(
                track, tk_native_voices(track, (uint8_t)(tk_pool_fw_limit(track) + extra)));
        if (registered & mask) {
            tk_service_set_copies(track, extra);
            tk_native_set_hidden(track, extra);
            if (update_mod)
                tk_mod_poll(track, type == TK_NATIVE_MIDI);
        }
        tk_sequence_set_midi(track, type == TK_NATIVE_MIDI);
        tk_sequence_set_relay(track, (registered & mask) && type == TK_NATIVE_RELAY);
    }
    uint32_t observed = pp_position[3];
    if (observed != boundary && (pp_position[5] & 1u) && pp_position[7] == 0) {
        tk_service_boundary();
        boundary = observed;
    }
    uint32_t now = dkrt_blocks();
    uint32_t elapsed = now - block;
    block = now;
    if (elapsed > 1500u) {
        clear_retrigs();
        tk_panel_cancel();
        tk_midi_reset();
        elapsed = 1500u;
    }
    uint32_t time = elapsed * 2000u + block_fraction;
    block_fraction = time % 3u;
    uint8_t cursor = tk_prog_view_step();
    if (cursor < TK_STEPS)
        progression_preview_step = cursor;
    /* Leaving REC returns the keyboard to its track: drop any tone still held. */
    if (progression_tone_track < TK_TRACKS && !tk_prog_view_recording(progression_tone_track)) {
        tk_service_clear_source(progression_tone_track, TK_PANEL, 0);
        progression_tone_track = TK_TRACKS;
        progression_pads = 0;
    }
    if (was_running) {
        uint32_t sr = dkrt_irq_mask();
        uint32_t serial = pp_position[3];
        uint8_t step = playing_step(pattern);
        bool valid =
            (pp_position[5] & 1u) && pp_position[6] == pattern && serial != stopped_boundary;
        dkrt_irq_restore(sr);
        if (valid)
            tk_service_progression_position(step);
    } else {
        tk_service_progression_position(progression_preview_step);
    }
    /* Resolve the chord only if the unfolded BUILD keyboard asks for lights.
     * UINT16_MAX cannot be a twelve-note pitch mask. */
    build_led_notes = was_running ? UINT16_MAX : 0;
    tk_sequence_due();
    tk_service_tick(time / 3u, (uint16_t)pp_selected_tempo());
    tk_midi_poll();
    tk_sequence_poll(pattern ? pattern : editing_pattern, was_running);
    prepare_sequence_targets();
    tk_capture_poll(editing_pattern, (uint16_t)pp_selected_tempo());
    update_pool(&snapshot);
    static uint32_t capture_drops, capture_notice;
    if (capture_drops != tk_capture_dropped) {
        capture_drops = tk_capture_dropped;
        if (!capture_notice || now - capture_notice >= 1500u) {
            capture_notice = now | 1u;
            dk_ui_toast(dk_ui_core_handle(), "NOTES FULL");
        }
    }
    tk_native_drain();
    enum TkWorkNotice work_notice = tk_pattern_fw_work_poll(editing_pattern, now);
    if (work_notice != TK_WORK_NONE) {
        const char *notice = work_notice == TK_WORK_PASTE_FULL     ? "CHORD STEPS FULL"
                             : work_notice == TK_WORK_PASTE_MEMORY ? "CHORD MEMORY FULL"
                                                                   : "CHORD SAVE BLOCKED";
        dk_ui_toast(dk_ui_core_handle(), notice);
    }
    if (draft.open && now - notes_title_at >= 120u && dk_ui_core_menu_front(notes_menu)) {
        notes_title_at = now;
        notes_update_title();
    }
}

static void ui_poll(void)
{
    static uint32_t keys_block;
    poll();
    /* The painter also synchronizes musical state through poll(). Only
     * the registered UI pass can request another keyboard frame. */
    if (block != keys_block) {
        keys_block = block;
        tk_trig_refresh_keys();
    }
}

void tk_runtime_init(void)
{
    if (polling || !tk_service_init() || !tk_sequence_init() || !tk_sequence_fw_init() ||
        !tk_midi_init() || !tk_native_init() || !tk_pool_link_init())
        return;
    block = dkrt_blocks();
    if (dkrt_poll_add((uintptr_t)ui_poll) == 0)
        polling = true;
}

void tk_runtime_touch(uint8_t track)
{
    if (track >= TK_TRACKS)
        return;
    tk_runtime_init();
    if (draft.track != track && (draft.open || tk_step_keys_active(draft.track)))
        close_notes();
    if (polling)
        poll();
}

/* A panel key of a track the track keyboard plays. `keyboard`: a key of KEYBOARD mode, which a NOTES learn takes and the chord
 * selector's octave turns into a chord choice; otherwise a TRIG press that plays the track. */
static int panel_press(uint32_t key, uint32_t track, uint32_t pitch, uint32_t velocity,
                       bool keyboard, bool performance, int rate, bool tone)
{
    if (key >= TK_NOTES || track >= TK_TRACKS || pitch > 127 || !velocity || velocity > 127)
        return 0;
    uint16_t mask = (uint16_t)(1u << key);
    if ((panel_claims | canceled_panel) & mask)
        return 1;
    if (!polling || !refresh_pattern() || !(registered & (1u << track)) ||
        tk_native_kind((uint8_t)track) != kind[track])
        return 0;
    bool learned =
        keyboard && tk_runtime_learn_note((uint8_t)track, (uint8_t)pitch, (uint8_t)velocity);
    poll();
    int8_t octave, channel;
    bool selector = keyboard && !learned && tk_chord_view_track() != track &&
                    !tk_service_build_keys((uint8_t)track, NULL) &&
                    tk_service_enabled((uint8_t)track) &&
                    tk_service_selector((uint8_t)track, true, &octave, &channel) && channel < 0 &&
                    octave == (int8_t)(pitch / 12u);
    if (selector) {
        selector_claims |= mask;
        if (!tk_service_select_key((uint8_t)track, TK_PANEL, 0, key, (uint8_t)pitch, true))
            tk_capture_shape_changed((uint8_t)track);
    } else if (tone) {
        if (!tk_service_panel_tone((uint8_t)track, key, (uint8_t)pitch, (uint8_t)velocity,
                                   performance, rate))
            return 0;
    } else {
        bool claimed = performance && !learned
                           ? tk_service_play_press((uint8_t)track, TK_PANEL, 0, key, (uint8_t)pitch,
                                                   (uint8_t)velocity, rate)
                           : tk_service_press((uint8_t)track, TK_PANEL, 0, key, (uint8_t)pitch,
                                              (uint8_t)velocity);
        if (!claimed && !learned)
            return 0;
    }
    panel_track[key] = (uint8_t)track;
    panel_claims |= mask;
    if (keyboard)
        trig_claims &= (uint16_t)~mask;
    else
        trig_claims |= mask;
    ++tk_panel_claim_hits;
    tk_service_tick(0, (uint16_t)pp_selected_tempo());
    /* A split tone may queue its attack on a different track. */
    if (tk_native_audio_waiting() & (tone ? UINT16_MAX : 1u << track))
        update_pool(NULL);
    tk_native_drain();
    return 1;
}

int tk_panel_on(uint32_t key, uint32_t track, uint32_t pitch, uint32_t velocity, uint32_t tone)
{
    return panel_press(key, track, pitch, velocity, true, false, -1, tone != 0);
}

/* A TRIG press outside keyboard mode (core/keyboard-panel): the stock path auditions the key's track with one note of its own
 * voice, which ignores KEYS and ARP, and CANOPY has no stock voice to audition with. The track keyboard plays the press as a press
 * of the track wherever it plays the track's keys (POLY or ARP on: tk_service_press); tk_panel_off ends it. Otherwise it declines
 * (0) and the stock audition plays. */
int tk_panel_trig_on(uint32_t key, uint32_t track, uint32_t pitch, uint32_t velocity)
{
    return panel_press(key, track, pitch, velocity, false, false, -1, false);
}

int tk_panel_play_on(uint32_t key, uint32_t track, uint32_t pitch, uint32_t velocity, int32_t rate,
                     uint32_t keyboard, uint32_t tone)
{
    return panel_press(key, track, pitch, velocity, keyboard != 0, true, rate, tone != 0);
}

/* Live recording on an audio or CANOPY track: the stock note action records the note and the track keyboard sounds it. */
int tk_panel_native_record_on(uint32_t key, uint32_t track, uint32_t pitch, uint32_t velocity,
                              uint32_t tone)
{
    return track < TK_TRACKS &&
           (kind[track] == TK_NATIVE_AUDIO || kind[track] == TK_NATIVE_CANOPY) &&
           tk_panel_on(key, track, pitch, velocity, tone);
}

static void notes_apply(void *unused, int32_t value)
{
    (void)unused;
    (void)value;
    if (notes_existing_step && !tk_pattern_fw_note_step(editing_pattern, draft.track, draft.step)) {
        dk_ui_toast(dk_ui_core_handle(), "STEP UNAVAILABLE");
        return;
    }
    if (!draft.recipe.count && !draft.clear) {
        dk_ui_toast(dk_ui_core_handle(), "PLAY NOTES FIRST");
        return;
    }
    if (tk_notes_commit(&draft))
        dk_ui_menu_close(notes_menu);
    else
        dk_ui_toast(dk_ui_core_handle(), "CANNOT SAVE NOTES");
}

void tk_trig_learn_finish(uint8_t track, bool save)
{
    if (tk_trig_learn_read(track, NULL) < 0)
        return;
    if (save) {
        /* Take the last routed note even if YES arrived in the same UI pass. */
        tk_midi_poll();
        if (tk_trig_learn_read(track, NULL) >= 0)
            notes_apply(NULL, 0);
    } else
        draft.open = false;
    tk_midi_poll();
}

static void notes_learn(void *unused, int32_t value)
{
    (void)unused;
    (void)value;
    notes_dirty = true;
    tk_notes_learn(&draft);
    tk_midi_poll();
    dk_ui_menu_close(notes_menu);
}

static int32_t notes_back(void *unused)
{
    (void)unused;
    if (notes_choosing_step) {
        notes_choosing_step = false;
        notes_update_title();
        dk_ui_menu_select(notes_menu, 0);
        return 1;
    }
    draft.open = false;
    return 0;
}

static void note_apply(void *unused, int32_t value)
{
    (void)unused;
    (void)value;
    if (!draft.open || note_index < 0 || note_index >= draft.recipe.count)
        return;
    notes_dirty = true;
    draft.recipe.notes[note_index] = (TkRecipeNote){(int8_t)note_offset, (uint8_t)note_velocity};
    dk_ui_menu_close(note_menu);
    dk_ui_menu_refresh(notes_menu);
}

static void note_fill(dk_ui_menu *m, void *unused)
{
    (void)unused;
    dk_ui_menu_add_value(m, "OFFSET", &note_offset, -127, 127, NULL, NULL);
    dk_ui_menu_add_value(m, "VELOCITY", &note_velocity, 1, 127, NULL, NULL);
    dk_ui_menu_add_action(m, "APPLY NOTE", note_apply, NULL, 0);
}

static void note_open(void *unused, int32_t index)
{
    (void)unused;
    static const dk_ui_menu_desc desc = {
        .name = "track-keyboard/note", .title = "NOTE", .fill = note_fill};
    if (!draft.open || index < 0 || index >= draft.recipe.count)
        return;
    if (!note_menu)
        note_menu = dk_ui_menu_new(dk_ui_core_handle(), &desc);
    if (note_menu) {
        note_index = index;
        note_offset = draft.recipe.notes[index].interval;
        note_velocity = draft.recipe.notes[index].velocity;
        if (!note_velocity)
            note_velocity = 100;
        dk_ui_menu_open(note_menu);
    }
}

static void note_remove(void *unused, int32_t index)
{
    (void)unused;
    if (!draft.open || index < 0 || index >= draft.recipe.count)
        return;
    notes_dirty = true;
    --draft.recipe.count;
    draft.clear = !draft.recipe.count;
    for (; index < draft.recipe.count; ++index)
        draft.recipe.notes[index] = draft.recipe.notes[index + 1];
    dk_ui_menu_refresh(notes_menu);
}

static void note_move(void *unused, int32_t encoded)
{
    (void)unused;
    int32_t index = encoded / 2;
    int32_t to = index + (encoded & 1 ? 1 : -1);
    if (!draft.open || index < 0 || to < 0 || index >= draft.recipe.count ||
        to >= draft.recipe.count)
        return;
    notes_dirty = true;
    TkRecipeNote note = draft.recipe.notes[index];
    draft.recipe.notes[index] = draft.recipe.notes[to];
    draft.recipe.notes[to] = note;
    dk_ui_menu_refresh(notes_menu);
    dk_ui_menu_select(notes_menu, to + 2);
}

static void note_insert(void *unused, int32_t index)
{
    (void)unused;
    if (!draft.open || index < 0 || index > draft.recipe.count)
        return;
    if (draft.recipe.count == TK_NOTES) {
        dk_ui_toast(dk_ui_core_handle(), "NOTES FULL");
        return;
    }
    notes_dirty = true;
    for (int32_t i = draft.recipe.count; i > index; --i)
        draft.recipe.notes[i] = draft.recipe.notes[i - 1];
    draft.recipe.notes[index] = (TkRecipeNote){.velocity = 100};
    ++draft.recipe.count;
    draft.clear = false;
    dk_ui_menu_refresh(notes_menu);
    dk_ui_menu_select(notes_menu, index + 2);
    note_open(NULL, index);
}

static void note_reference(void *unused, int32_t index)
{
    (void)unused;
    if (!draft.open || index < 0 || index >= draft.recipe.count)
        return;
    int reference = draft.recipe.notes[index].interval;
    for (uint8_t i = 0; i < draft.recipe.count; ++i) {
        int interval = draft.recipe.notes[i].interval - reference;
        if (interval < -127 || interval > 127) {
            dk_ui_toast(dk_ui_core_handle(), "REFERENCE OUT OF RANGE");
            return;
        }
    }
    notes_dirty = true;
    for (uint8_t i = 0; i < draft.recipe.count; ++i)
        draft.recipe.notes[i].interval = (int8_t)(draft.recipe.notes[i].interval - reference);
    dk_ui_menu_refresh(notes_menu);
}

static void notes_clear(void *unused, int32_t value)
{
    (void)unused;
    (void)value;
    if (!draft.open)
        return;
    notes_dirty = true;
    draft.recipe.count = 0;
    draft.clear = true;
    dk_ui_menu_refresh(notes_menu);
    dk_ui_menu_select(notes_menu, 0);
}

static void selector_save(void *unused, int32_t mode)
{
    (void)unused;
    if (!draft.open || draft.step_scope)
        return;
    int8_t octave = mode == 1 ? (int8_t)selector_octave : -1;
    int8_t channel = mode == 2 ? (int8_t)(selector_channel - 1) : -1;
    if (tk_service_write_selector(draft.track, octave, channel)) {
        tk_midi_poll();
        dk_ui_menu_close(selector_menu);
    }
}

static void selector_fill(dk_ui_menu *m, void *unused)
{
    (void)unused;
    dk_ui_menu_add_action(m, "OFF", selector_save, NULL, 0);
    dk_ui_menu_add_value(m, "OCTAVE", &selector_octave, 0, 10, NULL, NULL);
    dk_ui_menu_add_action(m, "USE OCTAVE", selector_save, NULL, 1);
    dk_ui_menu_add_value(m, "MIDI CH", &selector_channel, 1, 16, NULL, NULL);
    dk_ui_menu_add_action(m, "USE MIDI CH", selector_save, NULL, 2);
}

static void selector_open(void *unused, int32_t value)
{
    (void)unused;
    (void)value;
    static const dk_ui_menu_desc desc = {
        .name = "track-keyboard/selector", .title = "SELECTOR", .fill = selector_fill};
    int8_t octave, channel;
    if (!draft.open || draft.step_scope ||
        !tk_service_selector(draft.track, false, &octave, &channel))
        return;
    if (!selector_menu)
        selector_menu = dk_ui_menu_new(dk_ui_core_handle(), &desc);
    if (!selector_menu)
        return;
    selector_octave = octave >= 0 ? octave : 3;
    selector_channel = channel >= 0 ? channel + 1 : 16;
    dk_ui_menu_select(selector_menu, octave >= 0 ? 2 : (channel >= 0 ? 4 : 0));
    dk_ui_menu_open(selector_menu);
}

static void notes_pick_step(void *unused, int32_t step)
{
    (void)unused;
    if (tk_pattern_fw_selected() != editing_pattern ||
        !tk_pattern_fw_note_step(editing_pattern, draft.track, (uint8_t)step) ||
        !tk_notes_open(draft.track, (uint8_t)step, true, &draft)) {
        dk_ui_toast(dk_ui_core_handle(), "STEP UNAVAILABLE");
        return;
    }
    notes_existing_step = true;
    notes_choosing_step = false;
    if (open_step_keys()) {
        dk_ui_menu_close(notes_menu);
        return;
    }
    notes_update_title();
    dk_ui_menu_select(notes_menu, 0);
}

static void notes_edit_step(void *unused, int32_t value)
{
    (void)unused;
    (void)value;
    if (notes_dirty) {
        dk_ui_toast(dk_ui_core_handle(), "APPLY OR CANCEL FIRST");
        return;
    }
    notes_choosing_step = true;
    note_bank = draft.step_scope ? draft.step / 16u : 0;
    picker_enter();
    notes_update_title();
    dk_ui_menu_select(notes_menu, 0);
}

static void notes_panel(dk_ui_menu *m, int32_t row, void *unused)
{
    (void)unused;
    if (notes_choosing_step)
        return;
    if (notes_fixed) {
        dk_ui_menu_add_action(m, "SELECTOR", selector_open, NULL, 0);
        dk_ui_menu_add_action(m, "EDIT STEP", notes_edit_step, NULL, 0);
        return;
    }
    int32_t n = row - 2;
    if (n < 0 || n >= draft.recipe.count) {
        dk_ui_menu_add_action(m, "INSERT", note_insert, NULL, draft.recipe.count);
        if (draft.recipe.count)
            dk_ui_menu_add_action(m, "CLEAR NOTES", notes_clear, NULL, 0);
        if (!draft.step_scope)
            dk_ui_menu_add_action(m, "SELECTOR", selector_open, NULL, 0);
        dk_ui_menu_add_action(m, "EDIT STEP", notes_edit_step, NULL, 0);
        return;
    }
    if (n > 0)
        dk_ui_menu_add_action(m, "MOVE UP", note_move, NULL, 2 * n);
    if (n + 1 < draft.recipe.count)
        dk_ui_menu_add_action(m, "MOVE DOWN", note_move, NULL, 2 * n + 1);
    dk_ui_menu_add_action(m, "INSERT", note_insert, NULL, n);
    dk_ui_menu_add_action(m, "SET REFERENCE", note_reference, NULL, n);
    dk_ui_menu_add_action(m, "REMOVE", note_remove, NULL, n);
    if (!draft.step_scope)
        dk_ui_menu_add_action(m, "SELECTOR", selector_open, NULL, 0);
    dk_ui_menu_add_action(m, "EDIT STEP", notes_edit_step, NULL, 0);
}

static void notes_play_pitches(dk_ui_menu *m)
{
    TkParams params;
    uint16_t locks;
    bool found = draft.step_scope ? tk_trig_lock_display(draft.track, draft.step, &params, &locks)
                                  : tk_trig_display(draft.track, &params);
    if (!found || params.chord != TK_CHORD_PLAY)
        return;
    uint8_t pitches[TK_NOTES], count;
    const char *heading;
    const TkSeed *seed =
        draft.step_scope ? tk_pattern_seed(draft.pattern, draft.track, draft.step) : NULL;
    if (seed) {
        count = seed->count;
        for (uint8_t i = 0; i < count; ++i)
            pitches[i] = seed->notes[i].pitch;
        heading = "RECORDED PLAY";
    } else if (draft.step_scope) {
        count = tk_sequence_native_pitches(editing_pattern, draft.track, draft.step,
                                           kind[draft.track] == TK_NATIVE_MIDI, pitches);
        heading = "NATIVE PLAY";
    } else {
        count = tk_trig_held_pitches(draft.track, pitches);
        heading = "HELD PLAY";
    }
    if (!count)
        return;
    dk_ui_menu_add_text(m, heading);
    for (uint8_t i = 0; i < count; ++i) {
        char row[6];
        *tk_trig_pitch_name(row, pitches[i]) = 0;
        dk_ui_menu_add_text(m, row);
    }
}

static void notes_chord_changes(void *unused, int32_t value)
{
    (void)unused;
    (void)value;
    if (!tk_pattern_fw_note_step(editing_pattern, draft.track, draft.step)) {
        dk_ui_toast(dk_ui_core_handle(), "STEP UNAVAILABLE");
        return;
    }
    tk_timeline_open(&draft, notes_menu);
}

static void notes_fill(dk_ui_menu *m, void *unused)
{
    (void)unused;
    notes_fixed = false;
    if (notes_choosing_step) {
        char title[DK_UI_ROW] = "STEPS ";
        unsigned first = 16u * note_bank;
        char *end = tk_trig_decimal(title + 6, first + 1);
        *end++ = '-';
        *tk_trig_decimal(end, first + 16) = 0;
        dk_ui_menu_add_text(m, title);
        note_steps = 0;
        for (unsigned key = 0; key < 16; ++key) {
            unsigned step = first + key;
            if (!tk_pattern_fw_note_step(editing_pattern, draft.track, (uint8_t)step))
                continue;
            note_steps |= (uint16_t)(1u << key);
            char label[DK_UI_ROW] = "STEP ";
            *tk_trig_decimal(label + 5, step + 1u) = 0;
            dk_ui_menu_add_action(m, label, notes_pick_step, NULL, (int32_t)step);
        }
        if (!note_steps)
            dk_ui_menu_add_text(m, "NO NOTE TRIGS");
        return;
    }
    /* A fixed shape has no editable USER intervals. Keep the saved USER
     * recipe completely out of the list until the player chooses LEARN. */
    TkParams params;
    if (!draft.step_scope && !notes_dirty && tk_trig_display(draft.track, &params) &&
        params.chord > TK_CHORD_PLAY && params.chord < TK_CHORD_BUILD &&
        params.chord != TK_CHORD_USER) {
        uint8_t held[TK_NOTES];
        uint8_t n = tk_trig_held_pitches(draft.track, held);
        char heading[DK_UI_ROW], pitches[DK_UI_ROW];
        notes_fixed = true;
        if (tk_trig_fixed_notes(&params, draft.track, n ? held[n - 1] : -1, heading, pitches)) {
            dk_ui_menu_add_text(m, heading);
            dk_ui_menu_add_text(m, pitches);
        } else
            dk_ui_menu_add_text(m, "OUT OF RANGE");
        dk_ui_menu_add_action(m, "LEARN NOTES", notes_learn, NULL, 0);
        return;
    }
    const char *apply = draft.clear ? "APPLY PLAY" : "APPLY USER";
    char scope[DK_UI_ROW];
    if (draft.step_scope) {
        memcpy(scope, apply, 10);
        memcpy(scope + 10, " T", 2);
        char *end = tk_trig_decimal(scope + 12, (unsigned)draft.track + 1u);
        memcpy(end, " S", 2);
        *tk_trig_decimal(end + 2, (unsigned)draft.step + 1u) = 0;
        apply = scope;
    }
    dk_ui_menu_add_action(m, apply, notes_apply, NULL, 0);
    dk_ui_menu_add_action(m, "LEARN NOTES", notes_learn, NULL, 0);
    for (uint8_t i = 0; i < draft.recipe.count; ++i) {
        char text[DK_UI_ROW];
        char *w = tk_trig_decimal(text, i + 1u);
        *w++ = ' ';
        int n = draft.recipe.notes[i].interval;
        *w++ = n < 0 ? '-' : '+';
        w = tk_trig_decimal(w, (unsigned)(n < 0 ? -n : n));
        *w++ = ' ';
        *tk_trig_decimal(w, draft.recipe.notes[i].velocity) = 0;
        dk_ui_menu_add_action(m, text, note_open, NULL, i);
    }
    if (draft.recipe.count && tk_notes_timeline_read(&draft, NULL))
        dk_ui_menu_add_action(m, "CHORD CHANGES", notes_chord_changes, NULL, 0);
    if (!notes_dirty)
        notes_play_pitches(m);
}

static bool open_notes_menu(void)
{
    notes_update_title();
    dk_ui_menu_select(notes_menu, 0);
    if (dk_ui_menu_open(notes_menu) < 0) {
        draft.open = false;
        return false;
    }
    return true;
}

static bool open_step_keys(void)
{
    TkParams params;
    uint16_t locks;
    if (!tk_trig_lock_display(draft.track, draft.step, &params, &locks))
        return false;

    const TkSeed *saved = tk_pattern_seed(draft.pattern, draft.track, draft.step);
    TkSeed native;
    if (!saved && !tk_sequence_native_play(editing_pattern, draft.track, draft.step,
                                           kind[draft.track] == TK_NATIVE_MIDI, &native))
        return false;
    const TkSeed *notes = saved ? saved : &native;
    bool opened = false;
    if (tk_chord_literal(params.chord) && !notes->change_count) {
        if (saved || notes->count > 1 || tk_keyed(&params)) {
            opened = tk_step_keys_open(&draft, &notes->notes[0], &draft.recipe, notes,
                                       saved != NULL, NULL);
        } else if (notes->count == 1) {
            TkRecipe opening = {.count = 1};
            opened = tk_step_keys_open(&draft, &notes->notes[0], &opening, NULL, false, NULL);
        }
    } else if (tk_chord_follows(params.chord)) {
        int position = tk_progression_master_step(editing_pattern, draft.track, draft.step);
        if (position < 0)
            return false;
        const TkSeedNote root = notes->notes[0];
        uint8_t tonic = root.pitch;
        TkRecipe chord = tk_trig_progression_recipe((uint8_t)position, params.voicing, &tonic);
        for (uint8_t i = 0; i < chord.count; ++i)
            chord.notes[i].interval += (int)tonic - root.pitch;
        opened = tk_step_keys_open(&draft, &root, &chord, NULL, false, NULL);
    } else if (params.chord != TK_CHORD_BUILD) {
        const TkParams *fixed = params.chord == TK_CHORD_USER ? NULL : &params;
        opened = tk_step_keys_open(&draft, &notes->notes[0], &draft.recipe, NULL, false, fixed);
    }
    if (opened) {
        draft.open = false;
        tk_midi_poll();
    }
    return opened;
}

bool tk_trig_open_notes(uint8_t track, int step)
{
    static const dk_ui_menu_desc desc = {.name = "track-keyboard/notes",
                                         .title = "NOTES",
                                         .flags = DK_UI_LIST,
                                         .fill = notes_fill,
                                         .panel = notes_panel,
                                         .back = notes_back};
    if (!notes_menu)
        notes_menu = dk_ui_menu_new(dk_ui_core_handle(), &desc);
    if (!notes_menu)
        return false;
    if (!draft.open || draft.track != track ||
        (step >= 0 && (!draft.step_scope || draft.step != step))) {
        if (draft.open && notes_dirty) {
            dk_ui_toast(dk_ui_core_handle(), "APPLY OR CANCEL FIRST");
            return false;
        }
        if (!tk_notes_open(track, step < 0 ? 0 : (uint8_t)step, step >= 0, &draft))
            return false;
        notes_dirty = false;
    }
    notes_choosing_step = draft.learn = false;
    notes_existing_step =
        draft.step_scope && tk_pattern_fw_note_step(editing_pattern, draft.track, draft.step);
    if (step >= 0 && notes_existing_step && !notes_dirty && open_step_keys())
        return true;
    return open_notes_menu();
}

static uint16_t pool_original, pool_request;
static uint32_t pool_pattern, pool_revision;

uint16_t tk_trig_voice_group(uint8_t track)
{
    if (track >= TK_TRACKS || (kind[track] != TK_NATIVE_AUDIO && kind[track] != TK_NATIVE_RELAY))
        return 0;
    return (uint16_t)((1u << track) | tk_pool_fw_helpers(track));
}

static bool pool_has_helpers(void)
{
    return kind[pool_owner] == TK_NATIVE_AUDIO ||
           (kind[pool_owner] == TK_NATIVE_RELAY && tk_pool_fw_relay_ready());
}

static bool pool_current(void)
{
    if (editing_pattern == pool_pattern && tk_pattern_fw_revision() == pool_revision &&
        tk_trig_ready(pool_owner) && pool_has_helpers() &&
        tk_service_helpers(pool_owner) == pool_original)
        return true;
    pool_active = false;
    dk_ui_toast(dk_ui_core_handle(), "VOICE GROUP CHANGED");
    return false;
}

static bool pool_stopped(void)
{
    if (!pp_transport_running())
        return true;
    dk_ui_toast(dk_ui_core_handle(), "STOP TO EDIT VOICE GROUP");
    return false;
}

static void pool_toggle(uint8_t track)
{
    if (track >= TK_TRACKS || track == pool_owner || !pool_current() || !pool_stopped())
        return;
    uint16_t bit = (uint16_t)(1u << track);
    uint16_t request = pool_request ^ bit;
    uint16_t selectable = tk_pool_fw_eligible(pool_owner) | pool_original;
    /* An unavailable draft member can always be removed. Apply checks the
     * complete set against current eligibility before it changes the pattern. */
    if ((request & bit) && !(selectable & bit)) {
        const char *reason = kind[track] == TK_NATIVE_MIDI     ? "MIDI TRACK"
                             : kind[track] == TK_NATIVE_CANOPY ? "CANOPY TRACK"
                             : kind[track] == TK_NATIVE_RELAY  ? "RELAY TRACK"
                                                               : "TRACK IN USE";
        dk_ui_toast(dk_ui_core_handle(), reason);
        return;
    }
    if ((request & bit) && kind[pool_owner] == TK_NATIVE_RELAY && (request & (request - 1u))) {
        dk_ui_toast(dk_ui_core_handle(), "RELAY: ONE HELPER");
        return;
    }
    TkTrackConfig preview;
    if (!tk_assign_helpers(&preview, pool_owner, request, UINT16_MAX, UINT16_MAX, 0)) {
        dk_ui_toast(dk_ui_core_handle(), "UP TO 3 HELPERS");
        return;
    }
    pool_request = preview.helpers;
}

static void pool_midi_rate(dk_ui_menu *m, const char *port, unsigned pairs_per_second)
{
    char row[DK_UI_ROW];
    memcpy(row, port, 3);
    row[3] = ' ';
    char *end = tk_trig_decimal(row + 4, pairs_per_second);
    memcpy(end, " PAIRS/S", 9);
    dk_ui_menu_add_text(m, row);
}

static void pool_midi_fill(dk_ui_menu *m)
{
    int channel = tk_native_channel(pool_owner);
    char row[DK_UI_ROW] = "CHAN OFF";
    if (channel >= 0 && channel < 16)
        *tk_trig_decimal(row + 5, (unsigned)channel + 1) = 0;
    dk_ui_menu_add_text(m, row);

    static const char *const ports[] = {"OUT OFF", "OUT DIN", "OUT USB", "OUT MIDI+USB"};
    uint8_t mask = tk_native_midi_ports() & (TK_MIDI_OUT_DIN | TK_MIDI_OUT_USB);
    dk_ui_menu_add_text(m, ports[mask]);

    TkParams params;
    if (tk_trig_display(pool_owner, &params)) {
        unsigned capacity = tk_trig_voice_capacity(pool_owner);
        memcpy(row, "VOICES ", 7);
        *tk_trig_decimal(row + 7, params.voices < capacity ? params.voices : capacity) = 0;
        dk_ui_menu_add_text(m, row);
    }
    if (mask & TK_MIDI_OUT_DIN)
        pool_midi_rate(m, "DIN", TK_MIDI_DIN_BYTES_PER_S / TK_MIDI_DIN_PAIR_BYTES);
    if (mask & TK_MIDI_OUT_USB)
        pool_midi_rate(m, "USB", TK_MIDI_USB_BYTES_PER_S / TK_MIDI_USB_PAIR_BYTES);
}

static void pool_fill(dk_ui_menu *m, void *unused)
{
    (void)unused;
    if (kind[pool_owner] == TK_NATIVE_MIDI) {
        pool_midi_fill(m);
        return;
    }
    if (kind[pool_owner] == TK_NATIVE_CANOPY) {
        dk_ui_menu_add_text(m, "Canopy");
        dk_ui_menu_add_text(m, "4 PAD VOICES");
        dk_ui_menu_add_text(m, "1 ARP VOICE");
        dk_ui_menu_add_text(m, "2 RELEASE TAILS");
    }
}

/* Return true only while the TRIG grid owns the numbered keys. CANOPY and MIDI
 * keep their own read-only information menus and never claim these keys. */
bool tk_trig_pool(uint8_t track, enum TkPoolAction action, TkPoolGrid *grid)
{
    static const dk_ui_menu_desc desc = {.name = "track-keyboard/pool",
                                         .title = "VOICE POOL",
                                         .flags = DK_UI_LIST,
                                         .fill = pool_fill};
    if (action == TK_POOL_OPEN) {
        pool_active = false;
        if (!tk_trig_ready(track))
            return false;
        pool_owner = track;
        if (kind[track] == TK_NATIVE_MIDI || kind[track] == TK_NATIVE_CANOPY) {
            if (!pool_menu)
                pool_menu = dk_ui_menu_new(dk_ui_core_handle(), &desc);
            if (pool_menu) {
                dk_ui_menu_select(pool_menu, 0);
                dk_ui_menu_open(pool_menu);
            }
            return false;
        }
        if (!pool_has_helpers()) {
            dk_ui_toast(dk_ui_core_handle(), "RELAY: ONE TAPE VOICE");
            return false;
        }
        pool_original = pool_request = tk_service_helpers(track);
        if (pool_original && !pool_stopped())
            return false;
        pool_pattern = editing_pattern;
        pool_revision = tk_pattern_fw_revision();
        picker_enter();
        pool_active = true;
    } else if (!pool_active || track != pool_owner) {
        return false;
    } else if (action == TK_POOL_CANCEL) {
        pool_active = false;
        return false;
    } else if (!pool_current())
        return false;
    pool_eligible = tk_pool_fw_eligible(track);
    if (action == TK_POOL_APPLY && pool_stopped()) {
        if ((kind[track] == TK_NATIVE_RELAY && (pool_request & (pool_request - 1u))) ||
            !tk_service_assign_helpers(track, pool_request, pool_eligible))
            dk_ui_toast(dk_ui_core_handle(), "TRACK UNAVAILABLE");
        else {
            pool_active = false;
            poll();
            return false;
        }
    }
    *grid = (TkPoolGrid){pool_original,
                         pool_request,
                         pool_eligible,
                         tk_pool_fw_helpers(track),
                         tk_pool_fw_voices(track),
                         tk_pool_fw_limit(track)};
    return true;
}

enum {
    PICKER_OFF,
    PICKER_POOL,
    PICKER_STEP,
    KEY_TRACK = 16,
    KEY_KEYBOARD = 18,
    KEY_PAGE = 22,
    KEY_PATTERN = 23,
    KEY_TRIG = 25,
    LED_TRIG = 26,
    LED_PAGE = 42,
};
static uint32_t picker_held, picker_foreign;
int tk_panel_off(uint32_t key);

static void picker_enter(void)
{
    picker_foreign = dk_fw_input_key_down(KEY_PAGE) ? 1u << 16 : 0;
    for (unsigned i = 0; i < 16; ++i)
        if (dk_fw_input_key_down(KEY_TRIG + i))
            picker_foreign |= 1u << i;
    picker_foreign &= ~picker_held;
}

static unsigned picker_front(void)
{
    if (notes_choosing_step && draft.open && dk_ui_core_menu_front(notes_menu))
        return PICKER_STEP;
    if (pool_active)
        return PICKER_POOL;
    return PICKER_OFF;
}

/* The ARP pattern stays visible behind KEYBOARD. STEP owns the pads even
 * between note entries, when KeyboardView may have cleared its focus. */
static bool pattern_step_pads(uint32_t recording)
{
    return keyboard_track >= TK_TRACKS && recording != TK_CAPTURE_STEP;
}

int tk_picker_key(uint32_t key, uint32_t flags)
{
    if (key == KEY_KEYBOARD) {
        /* In CHORDS the KEYBOARD key opens the editor's note keys. */
        static bool owned;
        if ((flags & 16u) || !(flags & 11u)) {
            bool was = owned;
            owned = false;
            return was;
        }
        if (!(flags & 1u) || (flags & 8u))
            return owned;
        owned = !(flags & 2u) && tk_prog_view_pad(17);
        return owned;
    }
    unsigned index = key == KEY_PAGE ? 16u : key - KEY_TRIG;
    if (index > 16)
        return 0;
    uint32_t bit = 1u << index;
    if ((flags & 16u) || !(flags & 11u)) {
        if (index < 16 && tk_split_pad((uint8_t)index, false, false))
            return 1;
        if (chord_keys & bit) {
            chord_keys &= (uint16_t)~bit;
            tk_panel_off(index);
            return 1;
        }
        bool owned = (picker_held & bit) != 0;
        if (progression_pads & bit) {
            progression_pads &= (uint16_t)~bit;
            tk_prog_view_note(tk_prog_view_track(), progression_pad_pitch[index] | 0x80u);
            if (progression_tone_track < TK_TRACKS)
                progression_tone(progression_tone_track, progression_pad_pitch[index], 0);
        }
        picker_held &= ~bit;
        picker_foreign &= ~bit;
        return owned;
    }
    if ((picker_held | chord_keys) & bit)
        return 1;
    if (!(flags & 1u) || (flags & 8u) || (picker_foreign & bit))
        return 0;
    uint32_t recording = tk_capture_midi_mode();
    if (!dk_fw_input_key_down(KEY_TRACK) && !dk_fw_input_key_down(KEY_PATTERN)) {
        bool func = (flags & 2u) != 0;
        if (!func && index < TK_NOTES && pattern_step_pads(recording) &&
            tk_perform_pad((uint8_t)index)) {
            picker_held |= bit;
            return 1;
        }
        uint8_t editor = tk_prog_view_track();
        bool note = index < 12 && tk_prog_view_learning(editor);
        bool tone = note && tk_prog_view_recording(editor);
        if (tk_prog_view_pad_key((uint8_t)index, func)) {
            picker_held |= bit;
            if (note) {
                progression_pads |= (uint16_t)bit;
                progression_pad_pitch[index] = (uint8_t)(tk_chord_view_root_base(editor) + index);
            }
            if (tone)
                progression_tone(editor, progression_pad_pitch[index], 100);
            return 1;
        }
    }
    if (tk_step_keys_active(draft.track))
        return 0; /* The editor owns the keys through its screen callback. */
    unsigned mode = picker_front();
    if (mode == PICKER_POOL &&
        (dk_fw_input_key_down(KEY_TRACK) || dk_fw_input_key_down(KEY_PATTERN)))
        return 0;
    if (mode == PICKER_OFF && index < 16 && !dk_fw_input_key_down(KEY_TRACK) &&
        !dk_fw_input_key_down(KEY_PATTERN)) {
        bool keyboard = recording == TK_CAPTURE_STEP ? dk_fw_input_key_down(KEY_KEYBOARD)
                                                     : keyboard_track < TK_TRACKS;
        if (!(flags & 2u) && tk_chord_view_track() >= TK_TRACKS && !tk_runtime_learn_mask() &&
            tk_split_pad((uint8_t)index, true, keyboard))
            return 1;
        /* A silent STEP modifier never registers a native keyboard release
         * callback. Own both edges at the raw picker so it cannot get stuck. */
        if (recording == TK_CAPTURE_STEP && index >= 12 && !(flags & 2u) &&
            dk_fw_input_key_down(KEY_KEYBOARD) &&
            !tk_panel_fold_key(index, tk_midi_selected_track()) &&
            tk_panel_build_key(index, tk_midi_selected_track()) == 1) {
            chord_keys |= (uint16_t)bit;
            return 1;
        }
        uint8_t track = tk_chord_view_track();
        if (track < TK_TRACKS) {
            /* Recorded roots use the native keyboard note action for placement.
             * The raw picker also works on MIDI tracks during performance. */
            if (recording == TK_CAPTURE_OFF || (recording == TK_CAPTURE_LIVE && index >= 12)) {
                if (index >= 12 && tk_chord_view_memories(track)) {
                    uint8_t slot = (uint8_t)(index - 12u);
                    bool save = (flags & 2u) != 0;
                    bool ok = save ? tk_trig_memory_store(track, slot)
                                   : tk_trig_memory_recall(track, slot);
                    if (!ok)
                        dk_ui_toast(dk_ui_core_handle(), save ? "PLAY A CHORD FIRST" : "EMPTY");
                    else if (save)
                        tk_chord_memory_changed();
                    chord_keys |= (uint16_t)bit;
                    return 1;
                }
                if (flags & 2u)
                    return 0;
                uint32_t mapped = tk_panel_build_key(index, track);
                if (mapped == 1 ||
                    (mapped > 1 && panel_press(index, track, mapped - 2u, 100, true, true,
                                               TK_RETRIG_TRACK_DEFAULT, false))) {
                    chord_keys |= (uint16_t)bit;
                    return 1;
                }
            }
        }
    }
    if (!mode || (index == 16 && mode != PICKER_STEP))
        return 0;
    picker_held |= bit;
    if (mode == PICKER_POOL)
        pool_toggle((uint8_t)index);
    else if (index == 16) {
        note_bank = (uint8_t)((note_bank + 1u) % (TK_STEPS / 16u));
        dk_ui_menu_select(notes_menu, 0);
    } else {
        notes_pick_step(NULL, 16 * note_bank + (int32_t)index);
    }
    return 1;
}

static int build_key_led(uint8_t owner, unsigned key, uint16_t scale, uint32_t recording)
{
    uint16_t bit = (uint16_t)(1u << key);
    int normal = (scale & bit) ? 0x41 : 0x01;
    if (!build_led_notes || recording != TK_CAPTURE_OFF)
        return normal;
    if (build_led_notes == UINT16_MAX) {
        TkPatternChord chord;
        if (tk_chord_view_memories(owner) ||
            !tk_trig_progression_read(TK_PROG_CURRENT, false, &chord.root, &chord.voicing)) {
            build_led_notes = 0;
            return normal;
        }
        build_led_root = chord.root;
        build_led_notes = tk_pattern_chord_classes(&chord);
    }
    if ((panel_claims & ~trig_claims & bit) && panel_track[key] == owner)
        return 0x71;
    /* Match the folded keyboard without changing the chromatic root mapping. */
    if (key == build_led_root)
        return 0x41;
    if (build_led_notes & bit)
        return 0x72;
    return (scale & bit) ? 0x42 : 0x01;
}

int tk_picker_led(uint32_t logical)
{
    unsigned track = logical - LED_TRIG;
    uint32_t recording = track < TK_NOTES ? tk_capture_midi_mode() : TK_CAPTURE_OFF;
    if (track < TK_NOTES && pattern_step_pads(recording)) {
        int groove = tk_perform_led(logical);
        if (groove >= 0)
            return groove;
    }
    int chord = tk_prog_view_led(logical);
    if (chord >= 0)
        return chord;
    int editor = tk_step_keys_led(logical - LED_TRIG);
    if (editor >= 0)
        return editor;
    unsigned mode = picker_front();
    if (mode == PICKER_STEP && logical >= LED_PAGE && logical < LED_PAGE + TK_STEPS / 16)
        return logical - LED_PAGE == note_bank ? 0x0a : 0x02;
    if (!mode && track < 16) {
        bool step = recording == TK_CAPTURE_STEP;
        bool step_keys = step && dk_fw_input_key_down(KEY_KEYBOARD);
        uint8_t owner = step ? TK_TRACKS : tk_chord_view_track();
        if (owner >= TK_TRACKS && !dk_fw_input_key_down(KEY_TRACK) &&
            !dk_fw_input_key_down(KEY_PATTERN) && !tk_runtime_learn_mask()) {
            int color = tk_split_led((uint8_t)track, step ? step_keys : keyboard_track < TK_TRACKS);
            if (color >= 0)
                return color;
        }
        uint8_t type = TK_BUILD_AUTO;
        uint16_t scale = 0;
        if (owner < TK_TRACKS) {
            scale = tk_chord_view_scale(owner);
            type = tk_chord_view_type(owner);
        } else if (keyboard_track < TK_TRACKS &&
                   !(tk_runtime_learn_mask() & (1u << keyboard_track)) &&
                   !dk_fw_input_key_down(KEY_TRACK) && !dk_fw_input_key_down(KEY_PATTERN) &&
                   (recording == TK_CAPTURE_OFF || recording == TK_CAPTURE_LIVE || step_keys)) {
            owner = keyboard_track;
            int split = split_key(owner, (uint8_t)track);
            if (split != -2)
                return split < 0                        ? 0x01
                       : (panel_claims & (1u << track)) ? 0x71
                       : track < 8                      ? 0x72
                       : track == 8 || track == 15      ? 0x21
                                                        : 0x41;
            uint8_t base = 0;
            TkFold fold;
            uint16_t notes = fold_layout(owner, &base, &fold);
            if (notes) {
                int pitch = progression_key(owner, notes, base, (uint8_t)track);
                if (pitch < 0 || !(notes & (1u << (pitch % 12))))
                    return 0x01;
                /* Blue: the chord's root, or the tonic without a chord. White: the
                 * other chord notes. Dim blue: the rest of the key's scale. */
                if (pitch % 12 == (fold.chord ? fold.root : base % 12))
                    return 0x41;
                if (panel_claims & (1u << track))
                    return 0x71;
                return !fold.chord || (fold.chord & (1u << (pitch % 12))) ? 0x72 : 0x42;
            }
            scale = tk_service_build_keys(owner, &type);
        }
        if (scale) {
            if (track < 12)
                return build_key_led(owner, track, scale, recording);
            if (!step && tk_chord_view_memories(owner))
                return tk_chord_memory_led((uint8_t)(track - 12u));
            /* Available types use the white palette and the stock dim level. */
            return type == TK_BUILD_DIM + track - 12u ? 0x71 : 0x72;
        }
    }
    if (!mode || track >= 16)
        return -1;
    uint16_t bit = (uint16_t)(1u << track);
    if (mode == PICKER_STEP)
        return (note_steps & bit) ? 0x71 : 0x01;
    if (track == pool_owner)
        return 0x41; /* Owner: blue. */
    if (pool_request & bit)
        return 0x71; /* Selected: white. */
    return (pool_eligible & bit) ? 0x02 : 0x01;
}

int tk_panel_off(uint32_t key)
{
    if (key >= TK_NOTES)
        return 0;
    uint16_t mask = (uint16_t)(1u << key);
    if (canceled_panel & mask) {
        canceled_panel &= (uint16_t)~mask;
        return 1;
    }
    if (!(panel_claims & mask))
        return 0;
    panel_claims &= (uint16_t)~mask;
    trig_claims &= (uint16_t)~mask;
    if (build_claims & mask) {
        build_claims &= (uint16_t)~mask;
        tk_service_build_type(panel_track[key], TK_PANEL, 0, key,
                              (uint8_t)(TK_BUILD_DIM + key - 12u), false);
    } else {
        /* A selector release matches on physical identity, independent of
         * the pitch or octave in effect at key-up. */
        if (selector_claims & mask) {
            selector_claims &= (uint16_t)~mask;
            tk_service_select_key(panel_track[key], TK_PANEL, 0, key, 0, false);
        }
        tk_service_release(panel_track[key], TK_PANEL, 0, key);
    }
    tk_native_drain();
    return 1;
}

int tk_panel_retrig(uint32_t key, uint32_t track)
{
    if (key >= TK_NOTES || !polling)
        return 0;
    uint16_t mask = (uint16_t)(1u << key);
    bool held = (retrig_keys & mask) != 0;
    if (held) {
        uint8_t owner = retrig_track[key];
        retrig_keys &= (uint16_t)~mask;
        bool owner_held = false;
        for (uint8_t other = 0; other < TK_NOTES; ++other)
            if ((retrig_keys & (1u << other)) && retrig_track[other] == owner)
                owner_held = true;
        if (!owner_held)
            tk_service_manual_retrig(owner, false);
    }
    if (track < TK_TRACKS && (registered & (1u << track)) && kind[track] != TK_NATIVE_MIDI) {
        tk_panel_off(key);
        retrig_track[key] = (uint8_t)track;
        retrig_keys |= mask;
        tk_service_manual_retrig((uint8_t)track, true);
        tk_native_drain();
    }
    return held;
}
