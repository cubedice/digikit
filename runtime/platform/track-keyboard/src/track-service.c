#include "../../instrument-play/src/cf/glide.h"
#include "track-service.h"
#include "split-play.h"
#include "track-midi.h"
#include "live-chord.h"
#include "track-capture.h"
#include "track-sequence.h"
#include "track-native.h"
#include "track-pattern-fw.h"
#include "tk-seam.h"

#include "track-memory.h"

typedef struct {
    uint32_t id;
    uint8_t source, channel, type;
} TkBuildModifier;

typedef struct {
    TkState live;
    TkState sequence;
    const TkPattern *sequence_pattern;
    TkPatternChord onset_chord; /* A retrig repeats its onset, even after a chord change. */
    uint32_t sequence_address;
    TkTrackBackend backend;
    TkVoice manual_voice;
    uint16_t sequence_pinned;
    uint16_t lead_tracks; /* Destinations with keys that began on this keyboard. */
    TkBuildModifier modifiers[8];
    TkBuild base_build; /* The controls and recorder see the unmodulated chord. */
    int8_t memory_delta, key_delta, pattern_delta;
    TkBuild variation; /* Temporary edits of a recalled slot, never saved over it. */
    uint8_t selected_type, selected_extension; /* Last held MIDI overrides, or zero. */
    bool following;
    uint8_t memory_slot, latched_type;
    uint8_t modifier_count, last_root;
    uint8_t number, sequence_step, sequence_progression_step, progression_mode;
    bool played_build;
    bool live_has_priority, early_seed;
} TkTrack;

#ifdef __m68k__
extern void *tk_fw_alloc(uint32_t size);
static TkTrack *tracks;
#else
static TkTrack tracks[TK_TRACKS];
#endif

bool tk_service_init(void)
{
#ifdef __m68k__
    if (!tracks) {
        TkTrack *memory = tk_fw_alloc(sizeof(TkTrack) * TK_TRACKS);
        if (!memory)
            return false;
        memset(memory, 0, sizeof(TkTrack) * TK_TRACKS);
        tracks = memory;
    }
#endif
    return true;
}
static const TkPattern *editing;
static TkPattern *writable;
static uint32_t editing_address, playing_address;
static const TkPattern *playing;
static uint32_t edit_generation;
static uint16_t progression_tracks;
static uint16_t followers[TK_TRACKS]; /* Source to target tracks. No per-tick routing work. */
static void follow_changes(TkTrack *source);
static uint8_t progression_step;
static uint32_t preview_us;
static uint8_t preview_track;
/* A stopped preview borrows this track's live clock, never the transport or
 * the editor cursor. The only chord we need to copy is the unsaved one. */
static struct {
    uint64_t next;
    uint32_t ticks;
    TkPatternChord draft;
    uint8_t track, pitch, step, length; /* Zero length when inactive. */
    bool loop;
} listen;
static void listen_tick(TkTrack *t, uint32_t elapsed_us);
static void listen_restore(void);
enum { PREVIEW_CHANNEL = 15 }; /* Ordinary panel presses use channel zero. */

static const TkPatternChord *current_chord(uint8_t step)
{
    return tk_pattern_chord_at(playing ? playing : editing,
                               step < TK_STEPS ? step : progression_step);
}

bool tk_service_follows_progression(uint8_t track)
{
    return track < TK_TRACKS && (progression_tracks & (1u << track));
}

uint8_t tk_service_progression_mode(uint8_t track)
{
    return track < TK_TRACKS && (playing || editing) ? tracks[track].progression_mode
                                                     : TK_CHORD_PLAY;
}

/* The progression stores the original voicing. Each track can open or
 * invert it locally without changing the shared note set. */
static TkChordMemory progression_memory(const TkPatternChord *chord, uint8_t voicing, uint8_t mode)
{
    if (!chord || mode != TK_CHORD_PROG || voicing == TK_VOICE_LEAD)
        return (TkChordMemory){.count = 1};
    const TkChordMemory source = chord->voicing;
    if (voicing == TK_VOICE_CLOSE || source.count < 2)
        return source;
    unsigned moved = voicing == TK_VOICE_INV1 ? 1u : 2u;
    TkChordMemory result = {0};
    for (uint8_t i = 0; i < source.count; ++i) {
        int interval = source.intervals[i];
        if (voicing == TK_VOICE_OPEN ? i == 1 : i < moved)
            interval += 12;
        if (interval > INT8_MAX)
            continue;
        uint8_t out = 0;
        while (out < result.count && result.intervals[out] < interval)
            ++out;
        if (out < result.count && result.intervals[out] == interval)
            continue;
        for (uint8_t pos = result.count; pos > out; --pos)
            result.intervals[pos] = result.intervals[pos - 1u];
        result.intervals[out] = (int8_t)interval;
        ++result.count;
    }
    return result.count ? result : source;
}

static uint8_t progression_pitch(uint8_t pitch, const TkPatternChord *chord)
{
    if (!chord)
        return pitch;
    unsigned root = 12u * (pitch / 12u) + chord->root;
    return (uint8_t)(root <= 127u ? root : root - 12u);
}

/* A TONE key names a chord note by its place above C: C is the root, C# the
 * next note of the chord, and so on up through the octaves. A line written
 * that way keeps its contour while the chords change under it. */
static uint8_t progression_tone(uint8_t pitch, const TkPatternChord *chord)
{
    if (!chord)
        return pitch;
    uint16_t classes = 0;
    for (uint8_t i = 0; i < chord->voicing.count; ++i)
        classes |= (uint16_t)(1u << ((chord->voicing.intervals[i] + 132) % 12));
    uint8_t offsets[12], count = 0;
    for (uint8_t semitone = 0; semitone < 12u; ++semitone)
        if (classes & (1u << semitone))
            offsets[count++] = semitone;
    if (!count)
        return pitch;
    unsigned degree = pitch % 12u;
    unsigned tone =
        12u * (pitch / 12u) + chord->root + 12u * (degree / count) + offsets[degree % count];
    while (tone > 127u)
        tone -= 12u;
    return (uint8_t)tone;
}

/* OCT of a following track: the note of the trig or key in that octave. */
static uint8_t follow_pitch(const TkParams *params, uint8_t pitch)
{
    return params->follow_octave ? (uint8_t)(12u * params->follow_octave + pitch % 12u) : pitch;
}

static TkRecipe progression_recipe(const TkPatternChord *chord, uint8_t voicing, uint8_t *pitch)
{
    if (voicing == TK_VOICE_LEAD) {
        TkChordMemory window = tk_window_memory(tk_pattern_chord_classes(chord), *pitch);
        return tk_memory_chord(&window, *pitch, TK_BUILD_NOTES);
    }
    *pitch = progression_pitch(*pitch, chord);
    TkChordMemory memory = progression_memory(chord, voicing, TK_CHORD_PROG);
    return tk_memory_chord(&memory, *pitch, TK_BUILD_NOTES);
}
static bool plays_edit(void)
{
    return !playing || (editing_address ? editing_address == playing_address : playing == editing);
}

static bool same_live_pattern(uint32_t before_address, const TkPattern *before,
                              uint32_t after_address, const TkPattern *after)
{
    if (before && after && (before_address || after_address))
        return before_address == after_address;
    return before == after && before_address == after_address;
}

static void clear_build_latches(void)
{
    for (unsigned track = 0; track < TK_TRACKS; ++track) {
        tracks[track].latched_type = TK_BUILD_AUTO;
        tracks[track].variation = (TkBuild){0};
        tracks[track].modifier_count = 0;
    }
}

static TkPattern *edit_for_write(void)
{
#ifdef __m68k__
    if (!writable && editing_address) {
        writable = tk_pattern_fw_get(editing_address);
        if (writable) {
            if (playing && plays_edit()) {
                for (uint8_t i = 0; i < TK_TRACKS; ++i)
                    if (tracks[i].sequence_pattern == playing &&
                        tracks[i].sequence_address == playing_address)
                        tracks[i].sequence_pattern = writable;
                playing = writable;
            }
            editing = writable;
        }
    }
#endif
    return writable;
}

static void edit_dirty(void)
{
#ifdef __m68k__
    tk_pattern_fw_dirty(editing_address);
#endif
}

static uint16_t tempo;
static volatile uint16_t manual_retrig_tracks;
static volatile uint32_t manual_retrig_generation[TK_TRACKS];
volatile uint32_t tk_canopy_sequence_retrigs;
/* The stock held-note list takes one owner per pitch. Keep its releases
 * independent of backend rebuilds and retain them across temporary queue pressure. */
extern void ip_glide_live_event(uint32_t track, uint32_t ticket, uint32_t kind)
    __attribute__((weak));
#ifndef __m68k__
#pragma weak tk_native_try_canopy_shadow
#pragma weak tk_native_canopy_retrig_rate
#endif
typedef struct {
    uint8_t sent[128];
    uint8_t serial;
    bool pending;
} LiveShadow;
static LiveShadow live_shadows[TK_TRACKS];
volatile uint32_t tk_canopy_live_retrigs;
volatile uint32_t tk_canopy_live_native_onsets;

static void glide_event(uint8_t track, uint8_t ticket, uint32_t kind)
{
    if (TK_HAVE(ip_glide_live_event))
        ip_glide_live_event(track, ticket, kind);
}

static void sync_live_shadow(TkTrack *t)
{
    LiveShadow *shadow = &live_shadows[t->number];
#ifndef __m68k__
    if (!tk_native_try_canopy_shadow)
        return;
#endif
    uint8_t desired[128] = {0};
    for (uint8_t i = 0; i < t->live.key_count; ++i) {
        const TkKey *key = &t->live.keys[i];
        if (key->glide_ticket && !key->stolen)
            desired[key->pitch] = i + 1u;
    }
    shadow->pending = false;
    for (uint8_t pitch = 0; pitch < 128u; ++pitch) {
        uint8_t ticket = shadow->sent[pitch];
        if (ticket && !desired[pitch]) {
            if (tk_native_try_canopy_shadow(t->number, pitch, 0, -1, ticket))
                shadow->sent[pitch] = 0;
            else
                shadow->pending = true;
        }
    }
    /* Stock glide and repeats take the most recent note, so emit in press
     * order, even when a tick is retrying multiple deferred roots. */
    for (uint8_t i = 0; i < t->live.key_count; ++i) {
        const TkKey *key = &t->live.keys[i];
        if (desired[key->pitch] != i + 1u)
            continue;
        if (shadow->sent[key->pitch]) {
            if (shadow->sent[key->pitch] != key->glide_ticket)
                glide_event(t->number, key->glide_ticket, LIVE_GLIDE_SKIP);
            continue;
        }
        if (!tk_native_try_canopy_shadow(t->number, key->pitch, key->velocity, key->retrig_rate,
                                         key->glide_ticket)) {
            shadow->pending = true;
            break;
        }
        shadow->sent[key->pitch] = key->glide_ticket;
    }
}

static uint8_t next_glide_ticket(TkTrack *t)
{
    LiveShadow *shadow = &live_shadows[t->number];
    /* 255 identifies an unscoped live note on the instrument side. */
    for (;;) {
        if (++shadow->serial == LIVE_GLIDE_UNSCOPED)
            shadow->serial = 1;
        uint8_t ticket = shadow->serial;
        bool used = false;
        for (uint8_t i = 0; i < t->live.key_count && !used; ++i)
            used = t->live.keys[i].glide_ticket == ticket;
        for (uint8_t pitch = 0; pitch < 128u && !used; ++pitch)
            used = shadow->sent[pitch] == ticket;
        if (!used)
            return ticket;
    }
}

void tk_service_live_shadow_due(uint8_t track, uint8_t ticket, uint8_t pitch, bool on)
{
    (void)pitch;
    if (on)
        ++tk_canopy_live_native_onsets;
    glide_event(track, ticket, on ? LIVE_GLIDE_ON : LIVE_GLIDE_OFF);
}

void tk_service_live_shadow_clear(uint8_t track, bool sequenced)
{
    glide_event(track, 0, sequenced ? LIVE_GLIDE_SEQ : LIVE_GLIDE_NEUTRAL);
}

void tk_service_live_retrig(uint8_t track, uint32_t ticket, uint8_t pitch)
{
    if (track >= TK_TRACKS || pitch > 127u || !ticket ||
        live_shadows[track].sent[pitch] != ticket || (manual_retrig_tracks & (1u << track)))
        return;
    TkTrack *t = &tracks[track];
    if (t->backend.live_native && tk_retrig_live(&t->live, pitch))
        ++tk_canopy_live_retrigs;
}

static const uint32_t sequence_token_bit = UINT32_C(0x80000000);
static void live_priority(TkTrack *t, bool muting);
static TkTrackConfig track_settings(uint8_t track);
static void configure_live(TkTrack *t);
static void configure_build(TkTrack *t, TkBuild build);
enum LeadEnd { LEAD_KEY, LEAD_PEDAL, LEAD_CLEAR, LEAD_ALL };
static bool end_leads(TkTrack *owner, enum LeadEnd how, uint8_t source, uint8_t channel,
                      uint32_t id);

static bool send_live(void *context, const TkNoteEvent *event)
{
    TkTrack *t = context;
    if (event->on && event->lane == TK_ARP && (manual_retrig_tracks & (1u << t->number)))
        return false;
    return t->backend.output && t->backend.output(t->backend.context, t->number, event);
}

static bool send_sequence(void *context, const TkNoteEvent *event)
{
    TkTrack *t = context;
    /* The two schedulers use different token spaces for the same destination. */
    TkNoteEvent sequenced = *event;
    sequenced.token ^= sequence_token_bit;
    return send_live(t, &sequenced);
}

bool tk_pattern_set_seed(TkPattern *p, uint8_t track, uint8_t step, const TkSeed *seed)
{
    if (!p || track >= TK_TRACKS || step >= TK_STEPS ||
        (seed && (seed->length_ticks || !tk_seed_valid(seed))))
        return false;
    uint16_t index = (uint16_t)(track * TK_STEPS + step + 1);
    TkPatternSeed *available = NULL;
    for (unsigned i = 0; i < TK_RECORDED_STEPS; ++i) {
        TkPatternSeed *slot = &p->seeds[i];
        if (slot->index == index) {
            if (seed)
                slot->seed = *seed;
            else
                slot->index = 0;
            return true;
        }
        if (!available && !slot->index)
            available = slot;
    }
    if (!seed)
        return true;
    if (!available)
        return false;
    available->seed = *seed;
    available->index = index;
    return true;
}

static const TkStepLocks *find_step(const TkPattern *p, uint8_t track, uint8_t step)
{
    uint16_t index = (uint16_t)(track * TK_STEPS + step + 1);
    for (unsigned i = 0; i < TK_LOCKED_STEPS; ++i)
        if (p->steps[i].index == index)
            return &p->steps[i].locks;
    return NULL;
}

static bool store_step(TkPattern *p, uint8_t track, uint8_t step, const TkStepLocks *locks)
{
    uint16_t index = (uint16_t)(track * TK_STEPS + step + 1);
    TkPatternStep *slot = NULL;
    for (unsigned i = 0; i < TK_LOCKED_STEPS; ++i) {
        if (p->steps[i].index == index) {
            slot = &p->steps[i];
            break;
        }
        if (!slot && !p->steps[i].index)
            slot = &p->steps[i];
    }
    if (!locks->mask) {
        if (slot && slot->index == index)
            *slot = (TkPatternStep){0};
        return true;
    }
    if (!slot)
        return false;
    *slot = (TkPatternStep){.index = index, .locks = *locks};
    return true;
}

static bool capture_locks(TkStepLocks *locks, const TkRecordedShape *shape)
{
    if (!tk_set_lock(locks, TK_CTL_CHORD, shape->chord) ||
        !tk_set_lock(locks, TK_CTL_VOICING, shape->voicing) ||
        !tk_set_lock(locks, TK_CTL_STRUM, shape->strum_ms))
        return false;
    locks->mask &= (uint16_t)~TK_RECIPE_OVERRIDE;
    if (shape->chord == TK_CHORD_USER && tk_valid_recipe(&shape->user)) {
        locks->user = shape->user;
        locks->mask |= TK_RECIPE_OVERRIDE;
    }
    return true;
}

bool tk_service_store_edit_seed(uint8_t track, uint8_t step, const TkSeed *seed,
                                const TkRecordedShape *shape)
{
    if (!editing || track >= TK_TRACKS || step >= TK_STEPS || !shape)
        return false;
    const TkStepLocks *existing = find_step(editing, track, step);
    TkStepLocks previous = existing ? *existing : (TkStepLocks){0};
    TkStepLocks next = previous;
    if (!capture_locks(&next, shape))
        return false;
    TkPattern *pattern = edit_for_write();
    if (!pattern || !store_step(pattern, track, step, &next))
        return false;
    if (tk_pattern_set_seed(pattern, track, step, seed)) {
        edit_dirty();
        return true;
    }
    store_step(pattern, track, step, &previous);
    return false;
}

bool tk_service_capture_slot(uint8_t track, uint8_t step)
{
    if (!editing || track >= TK_TRACKS || step >= TK_STEPS)
        return false;
    TkStepAttachment existing;
    if (tk_pattern_step_attachment(editing, track, step, &existing))
        return false;
    int32_t position = step;
    TkStepAttachment needed = {.locks.mask = TK_RECIPE_OVERRIDE, .seed.count = 1};
    bool changed;
    return writable && tk_pattern_attach_batch(writable, track, &position, 1, &needed, false,
                                               &changed) == TK_ATTACH_OK;
}

bool tk_service_capture_split(uint8_t track, const int32_t steps[2], TkStepAttachment parts[2],
                              const TkRecordedShape shapes[2])
{
    if (!editing || track >= TK_TRACKS || steps[0] < 0 || steps[0] >= TK_STEPS || steps[1] < 0 ||
        steps[1] >= TK_STEPS || steps[0] == steps[1])
        return false;
    if (find_step(editing, track, (uint8_t)steps[1]) ||
        tk_pattern_seed(editing, track, (uint8_t)steps[1]))
        return false;
    const TkStepLocks *source = find_step(editing, track, (uint8_t)steps[0]);
    if (!source || !tk_pattern_seed(editing, track, (uint8_t)steps[0]))
        return false;
    parts[0].locks = *source;
    for (unsigned i = 0; i < 2; ++i) {
        if (parts[i].seed.length_ticks || !tk_seed_valid(&parts[i].seed) ||
            !capture_locks(&parts[i].locks, &shapes[i]))
            return false;
    }
    bool changed;
    if (!writable ||
        tk_pattern_attach_batch(writable, track, steps, 2, parts, true, &changed) != TK_ATTACH_OK)
        return false;
    if (changed)
        edit_dirty();
    return true;
}

static const TkChordMemory *memory_at(const TkTrackConfig *config, uint8_t slot)
{
    return config && slot && slot <= TK_CHORD_MEMORIES ? &config->memory[slot - 1u] : NULL;
}

static const TkChordMemory *modulated_memory(const TkTrackConfig *config, uint8_t base,
                                             int8_t delta)
{
    int slot = (int)base + delta;
    if (slot <= 0)
        return NULL;
    if (slot > TK_CHORD_MEMORIES)
        slot = TK_CHORD_MEMORIES;
    const TkChordMemory *target = memory_at(config, (uint8_t)slot);
    return target && target->count ? target : memory_at(config, base);
}

static TkBuild modulated_key(TkBuild build, int8_t delta)
{
    if (build.key && delta) {
        int first = build.key >= TK_BUILD_MINOR_C ? TK_BUILD_MINOR_C : 1;
        int tone = ((int)build.key - first + delta) % 12;
        build.key = (uint8_t)(first + (tone < 0 ? tone + 12 : tone));
    }
    return build;
}

static TkChordMemory variant(const TkTrack *t, const TkChordMemory *memory)
{
    if (!memory || !memory->count)
        return (TkChordMemory){0};
    return tk_variant(memory, t->selected_type ? t->selected_type : t->variation.type,
                      t->selected_extension ? t->selected_extension : t->variation.extension,
                      t->variation.inversion);
}

static void apply_live_harmony(TkTrack *t)
{
    const TkTrackConfig *config = tk_service_active_config(t->number);
    TkBuild build = modulated_key(t->base_build, t->key_delta);
    if (t->selected_extension)
        build.extension = t->selected_extension;
    tk_set_build(&t->live, build);
    if (!tk_service_follows_progression(t->number)) {
        TkChordMemory m = variant(t, modulated_memory(config, t->memory_slot, t->memory_delta));
        tk_set_memory(&t->live, &m);
    }
}

/* A PROG track with VOIC LEAD: each key is the floor of its own voicing. */
static bool leads(const TkTrack *t)
{
    return t->progression_mode == TK_CHORD_PROG && t->live.params.voicing == TK_VOICE_LEAD;
}

static void update_progression(TkTrack *t, const TkPatternChord *chord)
{
    if (leads(t)) {
        tk_revoice_window(&t->live, tk_pattern_chord_classes(chord));
    } else {
        TkChordMemory voicing =
            progression_memory(chord, t->live.params.voicing, t->progression_mode);
        tk_revoice_progression(&t->live, chord ? chord->root : 12u, &voicing);
    }
    if (t->backend.live_native && t->live.key_count)
        sync_live_shadow(t);
    follow_changes(t);
}

static void refresh_progression(void)
{
    if (!progression_tracks)
        return;
    const TkPatternChord *chord = current_chord(TK_STEPS);
    for (uint8_t track = 0; track < TK_TRACKS; ++track)
        if (tk_service_follows_progression(track))
            update_progression(&tracks[track], chord);
}

void tk_service_progression_position(uint8_t step)
{
    if (step >= TK_STEPS)
        step = 0;
    if (step == progression_step)
        return;
    const TkPatternChord *before = progression_tracks ? current_chord(TK_STEPS) : NULL;
    progression_step = step;
    if (progression_tracks && before != current_chord(TK_STEPS))
        refresh_progression();
}

static void progression_changed(void)
{
    edit_dirty();
    if (plays_edit())
        refresh_progression();
}

uint8_t tk_trig_snap(uint8_t grid)
{
    if (!editing)
        return 0;
    if (!grid || grid == editing->net.grid)
        return editing->net.grid;
    if (!tk_net_config_valid((TkNetConfig){.grid = grid}))
        return 0;
    TkPattern *p = edit_for_write();
    if (!p)
        return 0;
    p->net.grid = grid;
    edit_dirty();
    return grid;
}

bool tk_service_edit_shape(uint8_t track, TkRecordedShape *shape)
{
    if (!tk_trig_ready(track) || !shape)
        return false;
    const TkTrackConfig config = track_settings(track);
    *shape = (TkRecordedShape){.chord = config.params.chord,
                               .voicing = config.params.voicing,
                               .strum_ms = config.params.strum_ms,
                               .user = config.user};
    if (config.params.chord == TK_CHORD_BUILD) {
        const TkTrack *t = &tracks[track];
        bool live = plays_edit();
        shape->build = live ? t->base_build : config.build;
        shape->build_limit = tk_build_limit(&t->live);
        if (live)
            shape->build_reference = t->live.build_reference;
        const TkChordMemory *memory =
            memory_at(&config, live ? t->memory_slot : config.selected_memory);
        if (memory)
            shape->memory = live ? variant(t, memory) : *memory;
        if (live && t->selected_extension)
            shape->build.extension = t->selected_extension;
    }
    return true;
}

const TkTrackConfig *tk_service_active_config(uint8_t track)
{
    const TkPattern *p = playing ? playing : editing;
    return p && track < TK_TRACKS ? &p->tracks[track] : NULL;
}

/* The settings track `track` of `p` plays and shows: its own once it has an override, else, for a backend that inherits (CANOPY),
 * the performance settings its Sound carries. So the track keyboard plays every track of such a backend, edited or not; `*inherited`
 * says whether the Sound's settings were taken (false: the track's own, or none to inherit yet). */
static TkTrackConfig settings_of(const TkPattern *p, uint8_t track, bool *inherited)
{
    TkTrackConfig config = p->tracks[track];
    TkTrackInherit inherit = tracks[track].backend.inherit;
    *inherited = false;
    if (!config.override && inherit) {
        TkTrackConfig legacy;
        if (inherit(track, &legacy)) {
            legacy.helpers = config.helpers;
            legacy.performance = config.performance;
            if (config.selector_octave >= 0 || config.selector_channel >= 0) {
                legacy.selector_octave = config.selector_octave;
                legacy.selector_channel = config.selector_channel;
            }
            config = legacy;
            *inherited = true;
        }
    }
    return config;
}

/* Inheriting tracks read their Sound under the mapper lock. Keep just its
 * sequence signature bits for this poll, never the Sound or its settings. */
static uint8_t lane_hints[TK_TRACKS];
static bool hinting;

void tk_service_lane_hints(bool active)
{
    hinting = active;
    if (active)
        memset(lane_hints, 0, sizeof lane_hints);
}

static uint8_t lane_flags(const TkParams *params)
{
    return (uint8_t)(params->arp << 2 | params->poly << 3);
}

unsigned tk_service_sync_lanes(uint8_t track)
{
    const TkPattern *p = playing ? playing : editing;
    bool inherited;
    if (!p || track >= TK_TRACKS)
        return 0;
    TkTrackConfig config = settings_of(p, track, &inherited);
    if (hinting)
        lane_hints[track] = inherited ? lane_flags(&config.params) : 0;
    if (!config.override && !inherited)
        return 0;
    TkTrack *t = &tracks[track];
    TkParams *params = &config.params;
    if (inherited && (params->poly != t->live.params.poly || params->arp != t->live.params.arp)) {
        /* SRC MIX crossed an endpoint or the Sound just became available.
         * Keep a follower's held chord and its link to the source intact. */
        if (t->following)
            params->chord = t->live.params.chord;
        tk_configure(&t->live, params, &config.user);
    }
    unsigned lanes = params->poly | (unsigned)params->arp << 1;
    return lanes ? lanes : 1;
}

static TkTrackConfig track_settings(uint8_t track)
{
    bool inherited;
    return settings_of(editing, track, &inherited);
}

static bool apply_track_settings(uint8_t track, const TkTrackConfig *config)
{
    TkPattern *pattern = edit_for_write();
    if (!pattern)
        return false;
    pattern->tracks[track] = *config;
    edit_dirty();
    if (plays_edit()) {
        TkTrack *t = &tracks[track];
        configure_live(t);
        if (t->live.performance.source)
            follow_changes(&tracks[t->live.performance.source - 1u]);
        follow_changes(t);
        live_priority(t, t->live.key_count != 0);
    }
    return true;
}

/* Single-note modes work with POLY off. SCALE maps pitches at the panel
 * only, so held notes, MIDI and the sequence use the ordinary PLAY engine. */
static void single_note_lane(TkParams *params)
{
    if (tk_chord_single(params->chord) && !params->arp)
        params->poly = 1;
    if (params->chord == TK_CHORD_PROG_SCALE)
        params->chord = TK_CHORD_PLAY;
}

static bool resolve_mode(const TkTrack *t, const TkTrackConfig *c, TkParams *params)
{
    single_note_lane(params);
    if (params->poly || params->arp)
        return true;
    if (!t->backend.inherit || !c->override)
        return false;
    params->poly = 1;
    params->voices = 1;
    params->chord = TK_CHORD_PLAY;
    return true;
}

static void configure_build(TkTrack *t, TkBuild build)
{
    t->selected_type = t->selected_extension = 0;
    if (build.key)
        build.type = t->latched_type;
    else
        t->latched_type = TK_BUILD_AUTO;
    for (uint8_t i = 0; i < t->modifier_count; ++i) {
        uint8_t type = t->modifiers[i].type;
        if (type > TK_BUILD_SUS)
            t->selected_extension = type - TK_BUILD_SUS;
        else
            t->selected_type = type;
    }
    if (t->selected_type && build.key)
        build.type = t->selected_type;
    t->base_build = build;
    apply_live_harmony(t);
}

static void revoice_build(TkTrack *t, TkBuild build)
{
    configure_build(t, build);
    tk_revoice_build(&t->live);
    follow_changes(t);
    if (t->live.params.chord != TK_CHORD_BUILD || !t->live.key_count)
        return;
    for (unsigned i = t->live.key_count; i; --i) {
        const TkKey *root = &t->live.keys[i - 1];
        if (root->tone || root->stolen)
            continue;
        TkRecipe voiced = tk_held_build(&t->live, root->pitch);
        tk_capture_revoice(t->number, root, &voiced);
        break;
    }
}

static uint8_t mod_pattern(const TkTrack *t, uint8_t pattern)
{
    return (uint8_t)tk_clamp((int)pattern + t->pattern_delta, 0, TK_PATTERN_USER);
}

/* A locked ordinary order wins for the entire trig, including subsequent
 * knob turns and modulation updates. PATT locks can recall a parked phrase. */
static uint8_t sequence_rhythm(const TkTrack *t, const TkPerformance *p, uint16_t pinned,
                               uint8_t order)
{
    if (pinned & (1u << TK_CTL_ORDER))
        return order == TK_ORDER_PATTERN ? mod_pattern(t, tk_pattern_choice(p)) : TK_PATTERN_OFF;
    return mod_pattern(t, p->pattern);
}

static void unlink_track(TkTrack *t)
{
    uint8_t source = t->live.performance.source;
    if (source)
        followers[source - 1] &= (uint16_t)~(1u << t->number);
    if (t->following) {
        tk_clear_source(&t->live, TK_PANEL, TK_FOLLOW_CHANNEL);
        t->following = false;
        live_priority(t, false);
    }
}

static void configure_live(TkTrack *t)
{
    if (!t->backend.output)
        return;
    unlink_track(t);
    const TkPattern *p = playing ? playing : editing;
    uint16_t bit = (uint16_t)(1u << t->number);
    progression_tracks &= (uint16_t)~bit;
    t->progression_mode = TK_CHORD_PLAY;
    if (p) {
        bool inherited;
        const TkTrackConfig config = settings_of(p, t->number, &inherited);
        TkParams params = config.params;
        t->live.performance = config.performance;
        t->live.performance.pattern = mod_pattern(t, config.performance.pattern);
        if (config.performance.source)
            followers[config.performance.source - 1] |= bit;
        if (tk_chord_follows(params.chord))
            t->progression_mode = params.chord;
        bool enabled = resolve_mode(t, &config, &params);
        bool progression = tk_chord_follows(params.chord);
        if (progression) {
            t->live.performance.zone = t->live.performance.split = 0;
            progression_tracks |= bit;
            params.chord = TK_CHORD_BUILD;
        }
        if (progression || params.chord != TK_CHORD_BUILD)
            t->modifier_count = 0;
        if (progression || !enabled || params.chord != TK_CHORD_BUILD)
            t->latched_type = TK_BUILD_AUTO;
        if (t->memory_slot != config.selected_memory)
            t->variation = (TkBuild){0};
        t->memory_slot = config.selected_memory;
        configure_build(t, config.build);
        tk_configure(&t->live, &params, &config.user);
        if (progression)
            update_progression(t, current_chord(TK_STEPS));
    } else {
        tk_panic(&t->live);
        t->live.performance = (TkPerformance){0};
    }
}

void tk_service_edit_address(uint32_t address, const TkPattern *p)
{
    if (listen.length)
        tk_notes_stop_audition();
    if (!playing && !same_live_pattern(editing_address, editing, address, p)) {
        clear_build_latches();
        progression_step = 0;
    }
    ++edit_generation;
    editing_address = address;
    editing = p;
    writable = NULL;
    if (!playing)
        for (unsigned i = 0; i < TK_TRACKS; ++i)
            configure_live(&tracks[i]);
}

void tk_service_edit_pattern(TkPattern *p)
{
    tk_service_edit_address(0, p);
    writable = p;
}

void tk_service_play_address_at(uint32_t address, const TkPattern *p, uint8_t position)
{
    if (p && listen.length)
        tk_notes_stop_audition();
    if (playing == p && playing_address == address) {
        tk_service_progression_position(position);
        return;
    }
    bool changed =
        !same_live_pattern(playing ? playing_address : editing_address, playing ? playing : editing,
                           p ? address : editing_address, p ? p : editing);
    if (changed)
        clear_build_latches();
    playing = p;
    playing_address = address;
    progression_step = position;
    for (unsigned i = 0; i < TK_TRACKS; ++i) {
        TkTrack *t = &tracks[i];
        if (!t->backend.output)
            continue;
        /* A negative-microtimed destination note can already be sounding. */
        if (!p || t->sequence_pattern != p || t->sequence_address != address) {
            tk_stop_transport(&t->sequence);
            t->sequence_pattern = NULL;
        }
        configure_live(t);
        live_priority(t, t->live.key_count != 0);
    }
}

void tk_service_play_address(uint32_t address, const TkPattern *p)
{
    tk_service_play_address_at(address, p, progression_step);
}

void tk_service_play_pattern(const TkPattern *p)
{
    tk_service_play_address(0, p);
}

bool tk_service_set_backend(uint8_t track, const TkTrackBackend *backend)
{
    if (track >= TK_TRACKS ||
        (backend && (!backend->output || !backend->voices || backend->voices > TK_NOTES)))
        return false;
    lane_hints[track] = 0;
    if (listen.length && listen.track == track)
        tk_notes_stop_audition();
    TkTrack *t = &tracks[track];
    tk_service_manual_retrig(track, false);
    if (t->lead_tracks)
        end_leads(t, LEAD_ALL, 0, 0, 0);
    t->number = track;
    unlink_track(t);
    t->modifier_count = 0;
    configure_build(t, t->base_build);
    tk_panic(&t->live);
    follow_changes(t);
    if (t->backend.live_native)
        sync_live_shadow(t);
    tk_panic(&t->sequence);
    int8_t memory_delta = t->memory_delta, key_delta = t->key_delta,
           pattern_delta = t->pattern_delta;
    memset(t, 0, sizeof *t);
    t->number = track;
    t->memory_delta = memory_delta;
    t->key_delta = key_delta;
    t->pattern_delta = pattern_delta;
    if (!backend) {
        progression_tracks &= (uint16_t)~(1u << track);
        return true;
    }
    t->backend = *backend;
    tk_init(&t->live, send_live, t);
    tk_init(&t->sequence, send_sequence, t);
    tk_set_backend(&t->live, backend->voices, backend->blend);
    tk_set_backend(&t->sequence, backend->voices, backend->blend);
    tk_tick(&t->live, 0, tempo);
    tk_tick(&t->sequence, 0, tempo);
    configure_live(t);
    return true;
}

void tk_service_set_voice_capacity(uint8_t track, uint8_t voices)
{
    if (track >= TK_TRACKS || !voices || voices > TK_NOTES)
        return;
    TkTrack *t = &tracks[track];
    if (!t->backend.output || t->backend.voices == voices)
        return;
    t->backend.voices = voices;
    tk_set_backend(&t->live, voices, t->backend.blend);
    tk_set_backend(&t->sequence, voices, t->backend.blend);
}

void tk_service_set_copies(uint8_t track, uint8_t copies)
{
    if (track >= TK_TRACKS || !tracks[track].backend.output)
        return;
    tk_set_copies(&tracks[track].live, copies);
    tk_set_copies(&tracks[track].sequence, copies);
}

uint16_t tk_service_helpers(uint8_t track)
{
    return tk_trig_ready(track) ? editing->tracks[track].helpers : 0;
}

bool tk_service_assign_helpers(uint8_t track, uint16_t request, uint16_t selectable)
{
    if (!tk_trig_ready(track) || tracks[track].backend.inherit)
        return false;
    TkTrackConfig config = editing->tracks[track];
    if (!tk_assign_helpers(&config, track, request, UINT16_MAX, selectable | config.helpers, 0))
        return false;
    if (config.helpers == editing->tracks[track].helpers)
        return true;
    TkPattern *pattern = edit_for_write();
    if (!pattern)
        return false;
    pattern->tracks[track].helpers = config.helpers;
    edit_dirty();
    return true;
}

static bool available(uint8_t track)
{
    const TkTrackBackend *backend = &tracks[track].backend;
    return backend->output && (!backend->available || backend->available(track));
}

/* Walk a forest of one-parent links. A held local key takes priority over
 * the incoming link. Never send a generated key back through recording. */
static void follow_changes(TkTrack *source)
{
    uint16_t pending = followers[source->number], visited = 0;
    while (pending) {
        unsigned i = 0;
        while (!(pending & (1u << i)))
            ++i;
        visited |= (uint16_t)(1u << i);
        TkTrack *dst = &tracks[i];
        uint8_t parent = dst->live.performance.source;
        if (parent && dst->backend.output && (dst->following || !dst->live.key_count)) {
            const TkState *src = tk_service_enabled(i) ? &tracks[parent - 1].live : NULL;
            if (tk_follow_chord(&dst->live, src, dst->following)) {
                dst->following = true;
                live_priority(dst, true);
            } else if (dst->following) {
                configure_live(dst);
            }
            pending |= followers[i];
        }
        pending &= (uint16_t)~visited;
    }
}

void tk_service_cancel_track(uint8_t track)
{
    if (track >= TK_TRACKS || !tracks[track].backend.output)
        return;
    if (listen.length && listen.track == track)
        tk_notes_stop_audition();
    TkTrack *t = &tracks[track];
    if (t->lead_tracks)
        end_leads(t, LEAD_ALL, 0, 0, 0);
    tk_service_manual_retrig(track, false);
    t->modifier_count = 0;
    t->latched_type = TK_BUILD_AUTO;
    t->variation = (TkBuild){0};
    if (t->following)
        configure_live(t);
    configure_build(t, t->base_build);
    tk_panic(&t->live);
    follow_changes(t);
    if (t->backend.live_native)
        sync_live_shadow(t);
    tk_stop_transport(&t->sequence);
    t->sequence_pattern = NULL;
    live_priority(t, false);
}

bool tk_service_enabled(uint8_t track)
{
    return track < TK_TRACKS && (playing || editing) && available(track) &&
           (tracks[track].live.params.arp || tracks[track].live.params.poly);
}

void tk_service_harmony_mod(uint8_t track, int8_t memory_delta, int8_t key_delta)
{
    if (track >= TK_TRACKS)
        return;
    TkTrack *t = &tracks[track];
    if (t->memory_delta == memory_delta && t->key_delta == key_delta)
        return;
    t->memory_delta = memory_delta;
    t->key_delta = key_delta;
    if (t->backend.output && !t->following && t->live.params.chord == TK_CHORD_BUILD &&
        !tk_service_follows_progression(track)) {
        apply_live_harmony(t);
        /* Automatic modulation does not add recorded chord changes. */
        tk_revoice_build(&t->live);
        follow_changes(t);
    }
}

void tk_service_pattern_mod(uint8_t track, int8_t delta)
{
    if (track >= TK_TRACKS || tracks[track].pattern_delta == delta)
        return;
    TkTrack *t = &tracks[track];
    t->pattern_delta = delta;
    const TkTrackConfig *c = tk_service_active_config(track);
    if (c)
        t->live.performance.pattern = mod_pattern(t, c->performance.pattern);
    if (t->sequence_pattern)
        t->sequence.performance.pattern =
            sequence_rhythm(t, &t->sequence_pattern->tracks[track].performance, t->sequence_pinned,
                            t->sequence.params.order);
}

int tk_fold_pitch(uint16_t pitch_classes, uint8_t base, uint8_t key)
{
    pitch_classes &= 0xfffu;
    if (key >= 16u || !pitch_classes)
        return -1;

    uint8_t tonic = base % 12u;
    uint16_t relative = (pitch_classes >> tonic) | (pitch_classes << (12u - tonic));
    uint8_t offsets[12], count = 0;
    for (uint8_t semitone = 0; semitone < 12u; ++semitone)
        if (relative & (1u << semitone))
            offsets[count++] = semitone;

    /* The lower row starts at the tonic. The upper row skips up to an octave
     * of degrees, even when some of those notes also occur on the lower row. */
    uint8_t degree = key < 8u ? key + (count < 8u ? count : 8u) : key - 8u;
    int pitch = base + 12 * (degree / count) + offsets[degree % count];
    return pitch <= 127 ? pitch : -1;
}

uint16_t tk_service_build_keys(uint8_t track, uint8_t *type)
{
    if (!tk_service_enabled(track) || tk_service_follows_progression(track) ||
        tracks[track].live.params.chord != TK_CHORD_BUILD)
        return 0;
    const TkTrack *t = &tracks[track];
    TkBuild build = t->base_build;
    if (type) {
        *type = t->memory_slot                              ? TK_BUILD_AUTO
                : !build.key && build.type == TK_BUILD_AUTO ? TK_BUILD_MAJ
                                                            : build.type;
        TkBuild shown;
        TkRecipe voiced;
        int root;
        /* The type keys show the quality the KEY gave the chord last played. */
        if (*type == TK_BUILD_AUTO && tk_trig_build_display(track, &shown, &root, &voiced))
            *type = tk_recipe_type(&voiced);
    }
    return t->memory_slot ? 0xfffu : tk_build_scale(build.key);
}

/* Match pitch classes, so inversions and octave doublings give the same
 * scale. Prefer a familiar scale when the voicing leaves degrees open. */
static uint16_t chord_scale(uint16_t chord, uint8_t root)
{
    static const uint16_t scales[] = {
        0xab5, /* major */
        0x5ad, /* natural minor */
        0x6b5, /* Mixolydian (dominant seventh) */
        0x6ad, /* Dorian (minor sixth) */
        0x9ad, /* harmonic minor (minor major seventh) */
        0x56b, /* Locrian (diminished, half diminished) */
        0x66b, /* Locrian natural six (diminished seventh) */
        0xb35, /* major with raised fifth (augmented) */
        0xad5, /* Lydian */
        0x5ab, /* Phrygian */
    };
    uint16_t relative = ((chord >> root) | (chord << (12 - root))) & 0xfffu;
    for (unsigned i = 0; i < sizeof scales / sizeof scales[0]; ++i)
        if ((relative & scales[i]) == relative)
            return ((scales[i] << root) | (scales[i] >> (12 - root))) & 0xfffu;

    /* A custom cluster can fit none of the above. Keep every chord tone,
     * then fill from the major scale until the octave still spans seven pads. */
    uint16_t notes = relative | 1u;
    unsigned count = 0;
    for (uint16_t bits = notes; bits; bits &= bits - 1u)
        ++count;
    uint16_t candidates = scales[0] & ~notes;
    for (; count < 7u; ++count) {
        notes |= candidates & -candidates;
        candidates &= candidates - 1u;
    }
    return ((notes << root) | (notes >> (12 - root))) & 0xfffu;
}

uint16_t tk_service_fold_notes(uint8_t track, uint8_t step, TkFold *fold)
{
    *fold = (TkFold){0};
    if (!tk_service_enabled(track))
        return 0;
    const TkTrack *t = &tracks[track];
    if (tk_chord_follows(t->progression_mode)) {
        const TkPatternChord *chord =
            step < TK_STEPS ? tk_pattern_chord_at(editing, step) : current_chord(TK_STEPS);
        if (!chord)
            return 0xfffu;
        fold->chord = tk_pattern_chord_classes(chord);
        fold->tonic = fold->root = chord->root;
        if (t->progression_mode == TK_CHORD_PROG_SCALE)
            return chord_scale(fold->chord, fold->root);
        uint8_t key = tk_service_active_config(track)->build.key;
        if (key && key <= TK_BUILD_LAST_KEY) {
            fold->tonic = (uint8_t)((key - 1u) % 12u);
            return tk_build_scale(key) | fold->chord;
        }
        return fold->chord;
    }
    if (t->live.params.chord != TK_CHORD_BUILD)
        return 0;
    TkBuild build = t->live.build;
    uint8_t key_tonic = build.key ? (uint8_t)((build.key - 1u) % 12u) : 0;
    const TkChordMemory *memory = &t->live.memory;
    if (memory && !memory->count)
        memory = NULL;
    if (!memory && build.key && build.type == TK_BUILD_AUTO) {
        fold->tonic = key_tonic;
        return tk_build_scale(build.key);
    }
    /* A played BUILD root sets the chord's tonic. Folding a pad to a single
     * note leaves that root alone, so its neighbours keep their pitches. */
    fold->tonic = t->played_build ? (uint8_t)(t->last_root % 12u) : key_tonic;
    uint8_t root = (uint8_t)(60u + fold->tonic);
    TkRecipe recipe = memory ? tk_memory_chord(memory, root, TK_BUILD_NOTES)
                             : tk_build_chord(build, root, TK_BUILD_NOTES);
    uint16_t notes = 0;
    for (uint8_t i = 0; i < recipe.count; ++i)
        notes |= (uint16_t)(1u << ((root + recipe.notes[i].interval) % 12));
    return notes;
}

static void live_priority(TkTrack *t, bool muting)
{
    muting = muting && (t->live.params.arp || t->live.params.poly);
    if (t->live_has_priority == muting)
        return;
    t->live_has_priority = muting;
    tk_mute_output(&t->sequence, muting);
}

bool tk_service_free_note(uint8_t track, uint8_t pitch)
{
    if (track >= TK_TRACKS)
        return false;
    const TkState *s = &tracks[track].live;
    return s->performance.zone && s->params.chord == TK_CHORD_BUILD &&
           !tk_service_follows_progression(track) && (pitch / 12 + 1 != s->performance.zone);
}

int tk_service_split(uint8_t track, uint8_t base, uint8_t pad)
{
    if (track >= TK_TRACKS || pad >= TK_NOTES)
        return -2;
    const TkTrack *t = &tracks[track];
    if (!t->live.performance.split || !tk_service_enabled(track) ||
        tk_service_follows_progression(track) || t->live.params.chord != TK_CHORD_BUILD)
        return -2;
    return tk_split_note(&t->live, t->played_build ? t->last_root : 255, base, pad);
}

/* Each physical panel key or MIDI note retains its original track, port
 * and channel even if LEAD changes before its release. */
static uint32_t lead_key(uint8_t track, uint8_t source, uint8_t channel, uint32_t id)
{
    return (uint32_t)track << 24 | (uint32_t)source << 20 | (uint32_t)channel << 16 | id;
}

static bool press_live(uint8_t track, uint8_t source, uint8_t channel, uint32_t id, uint8_t pitch,
                       uint8_t velocity, bool performance, int rate, bool tone)
{
    if (!tk_service_enabled(track))
        return false;
    TkTrack *t = &tracks[track];
    bool zone = (source == TK_USB || source == TK_DIN) && tk_service_free_note(track, pitch);
    if (zone)
        tone = true;
    uint8_t lead = t->live.performance.lead;
    if (lead && lead <= TK_TRACKS && lead != track + 1 && tone &&
        (zone || (source == TK_PANEL && !channel && id < 8 && t->live.performance.split &&
                  t->live.params.chord == TK_CHORD_BUILD)) &&
        channel < 16 && id <= UINT16_MAX && available(lead - 1u)) {
        /* One hop only. Never feed a lead through another keyboard's zone,
         * chord generator or input selector. Keep panel focus on the owner. */
        uint8_t destination = (uint8_t)(lead - 1u);
        t->lead_tracks |= (uint16_t)(1u << destination);
        id = lead_key(track, source, channel, id);
        source = TK_PANEL;
        channel = TK_LEAD_CHANNEL;
        track = destination;
        t = &tracks[track];
        rate = TK_RETRIG_TRACK_DEFAULT;
    }
    if (t->following)
        configure_live(t);
    /* A folded pad is a note of its own and keeps its octave. */
    if (!tone && tk_service_follows_progression(track))
        pitch = follow_pitch(&t->live.params, pitch);
    if (!tone && tk_service_progression_mode(track) == TK_CHORD_PROG_TONE) {
        pitch = progression_tone(pitch, current_chord(TK_STEPS));
        tone = true;
    } else if (!tone && tk_service_follows_progression(track) && leads(t)) {
        TkChordMemory window =
            tk_window_memory(tk_pattern_chord_classes(current_chord(TK_STEPS)), pitch);
        tk_set_memory(&t->live, &window);
    } else if (!tone && tk_service_follows_progression(track)) {
        pitch = progression_pitch(pitch, current_chord(TK_STEPS));
    } else if (!tone && t->live.params.chord == TK_CHORD_BUILD) {
        t->last_root = pitch;
        t->played_build = true;
    }
    bool native = performance && t->backend.live_native;
#ifndef __m68k__
    native = native && tk_native_canopy_retrig_rate && tk_native_try_canopy_shadow;
#endif
    live_priority(t, true);
    uint8_t ticket = 0;
    int8_t retrig_rate = -1;
    if (native) {
        if (rate == TK_RETRIG_TRACK_DEFAULT)
            rate = tk_native_canopy_retrig_rate(track);
        if (rate >= -1 && rate <= INT8_MAX && !t->live.params.arp)
            retrig_rate = (int8_t)rate;
        ticket = next_glide_ticket(t);
        glide_event(track, ticket, LIVE_GLIDE_EXPECT);
    }
    bool accepted =
        tone
            ? tk_press_tone(&t->live, source, channel, id, pitch, velocity, ticket, retrig_rate)
            : tk_press_gesture(&t->live, source, channel, id, pitch, velocity, ticket, retrig_rate);
    if (native) {
        if (accepted)
            sync_live_shadow(t);
        else
            glide_event(track, ticket, LIVE_GLIDE_SKIP);
    }
    live_priority(t, t->live.key_count != 0);
    if (accepted && !tone)
        follow_changes(t);
    /* Capacity declines still belong here so stock cannot start an unowned note. */
    return true;
}

bool tk_service_press(uint8_t track, uint8_t source, uint8_t channel, uint32_t id, uint8_t pitch,
                      uint8_t velocity)
{
    return press_live(track, source, channel, id, pitch, velocity, false, -1, false);
}

bool tk_service_play_press(uint8_t track, uint8_t source, uint8_t channel, uint32_t id,
                           uint8_t pitch, uint8_t velocity, int rate)
{
    return press_live(track, source, channel, id, pitch, velocity, true, rate, false);
}

bool tk_service_panel_tone(uint8_t track, uint32_t id, uint8_t pitch, uint8_t velocity,
                           bool performance, int rate)
{
    return press_live(track, TK_PANEL, 0, id, pitch, velocity, performance, rate, true);
}

static void after_release(TkTrack *t)
{
    /* A local phrase can temporarily take over a linked instrument. Rejoin
     * the held source chord as soon as its last local key or pedal lifts. */
    uint8_t parent = t->live.performance.source;
    if (parent && !t->live.key_count)
        follow_changes(&tracks[parent - 1]);
    else
        follow_changes(t);
}

/* Search only destinations actually played by this source, never all live
 * tracks on the tick path. The source pedal owns sustained virtual keys. */
static bool end_leads(TkTrack *owner, enum LeadEnd how, uint8_t source, uint8_t channel,
                      uint32_t id)
{
    uint32_t wanted = lead_key(owner->number, source, channel, id);
    bool matched = false;
    for (unsigned i = 0; i < TK_TRACKS; ++i) {
        uint16_t bit = (uint16_t)(1u << i);
        if (!(owner->lead_tracks & bit))
            continue;
        TkTrack *dst = &tracks[i];
        bool changed = false, held = false;
        for (unsigned j = dst->live.key_count; j; --j) {
            TkKey *key = &dst->live.keys[j - 1u];
            if (key->source != TK_PANEL || key->channel != TK_LEAD_CHANNEL ||
                key->id >> 24 != owner->number)
                continue;
            if ((how != LEAD_ALL && (key->id >> 16) != (wanted >> 16)) ||
                (how == LEAD_PEDAL && key->down) ||
                (how == LEAD_KEY && (key->id != wanted || !key->down))) {
                held = true;
                continue;
            }
            matched = true;
            if (how == LEAD_KEY && (owner->live.pedal[source] & (1u << channel))) {
                key->down = false;
                held = true;
                continue;
            }
            tk_release(&dst->live, TK_PANEL, TK_LEAD_CHANNEL, key->id);
            changed = true;
        }
        if (!held)
            owner->lead_tracks &= (uint16_t)~bit;
        if (changed) {
            after_release(dst);
            if (dst->backend.live_native)
                sync_live_shadow(dst);
            live_priority(dst, dst->live.key_count != 0);
        }
    }
    return matched;
}

void tk_service_release(uint8_t track, uint8_t source, uint8_t channel, uint32_t id)
{
    if (track >= TK_TRACKS || !tracks[track].backend.output)
        return;
    TkTrack *t = &tracks[track];
    if (t->lead_tracks && source < TK_SEQUENCER && channel < 16 && id <= UINT16_MAX &&
        end_leads(t, LEAD_KEY, source, channel, id))
        return;
    tk_release(&t->live, source, channel, id);
    after_release(t);
    if (t->backend.live_native)
        sync_live_shadow(t);
    live_priority(t, t->live.key_count != 0);
}

void tk_service_pedal(uint8_t track, uint8_t source, uint8_t channel, bool down)
{
    if (track >= TK_TRACKS || !tracks[track].backend.output)
        return;
    TkTrack *t = &tracks[track];
    if (!down && t->lead_tracks)
        end_leads(t, LEAD_PEDAL, source, channel, 0);
    tk_pedal(&t->live, source, channel, down);
    if (!down)
        after_release(t);
    if (t->backend.live_native)
        sync_live_shadow(t);
    live_priority(t, t->live.key_count != 0);
}

void tk_service_clear_source(uint8_t track, uint8_t source, uint8_t channel)
{
    if (track >= TK_TRACKS || !tracks[track].backend.output)
        return;
    TkTrack *t = &tracks[track];
    if (t->lead_tracks)
        end_leads(t, LEAD_CLEAR, source, channel, 0);
    uint8_t kept = 0;
    for (uint8_t i = 0; i < t->modifier_count; ++i) {
        TkBuildModifier modifier = t->modifiers[i];
        if (source != modifier.source || channel != modifier.channel)
            t->modifiers[kept++] = modifier;
    }
    bool removed_modifier = kept != t->modifier_count;
    t->modifier_count = kept;
    uint8_t before = t->live.key_count;
    tk_clear_source(&t->live, source, channel);
    if (removed_modifier && t->live.params.chord == TK_CHORD_BUILD)
        revoice_build(t, t->base_build);
    /* A preview timeout or MIDI reset can lift the last local key. Rejoin
     * its parent just like a normal release. Empty resets after a track
     * cancellation must not restart a held chord. */
    if (before != t->live.key_count)
        after_release(t);
    if (t->backend.live_native)
        sync_live_shadow(t);
    live_priority(t, t->live.key_count != 0);
}

bool tk_service_selector(uint8_t track, bool active, int8_t *octave, int8_t *channel)
{
    const TkPattern *p = active && playing ? playing : editing;
    if (!p || track >= TK_TRACKS)
        return false;
    const TkTrackConfig *config = &p->tracks[track];
    bool enable = !active || (tracks[track].live.params.chord != TK_CHORD_PLAY &&
                              !tk_service_follows_progression(track));
    *octave = enable ? config->selector_octave : -1;
    *channel = enable ? config->selector_channel : -1;
    return true;
}

bool tk_service_write_selector(uint8_t track, int8_t octave, int8_t channel)
{
    if (!tk_trig_ready(track) || octave < -1 || octave > 10 || channel < -1 || channel > 15 ||
        (octave >= 0 && channel >= 0))
        return false;
    if (editing->tracks[track].selector_octave == octave &&
        editing->tracks[track].selector_channel == channel)
        return true;
    TkPattern *pattern = edit_for_write();
    if (!pattern)
        return false;
    pattern->tracks[track].selector_octave = octave;
    pattern->tracks[track].selector_channel = channel;
    edit_dirty();
    return true;
}

void tk_service_select_chord(uint8_t track, enum TkChord chord)
{
    if (!tk_service_enabled(track) || chord < TK_CHORD_MAJ || chord >= TK_CHORD_BUILD)
        return;
    TkTrack *t = &tracks[track];
    if (t->live.params.chord == TK_CHORD_PLAY || t->live.params.chord == TK_CHORD_BUILD)
        return;
    if (editing && (plays_edit())) {
        tk_trig_write(track, TK_CTL_CHORD, chord);
        return;
    }
    TkParams params = t->live.params;
    params.chord = (uint8_t)chord;
    tk_configure(&t->live, &params, &t->live.user);
}

bool tk_service_build_type(uint8_t track, uint8_t source, uint8_t channel, uint32_t id,
                           uint8_t type, bool down)
{
    if (!tk_service_enabled(track) || tk_service_follows_progression(track) ||
        type < TK_BUILD_DIM || type > TK_BUILD_SUS + TK_BUILD_9)
        return false;
    TkTrack *t = &tracks[track];
    if (t->live.params.chord != TK_CHORD_BUILD)
        return false;
    TkBuild build = t->base_build;
    if (source == TK_PANEL && t->memory_slot) {
        if (down) {
            t->variation.type = t->variation.type == type ? 0 : type;
            revoice_build(t, build);
        }
        return true;
    }
    if (!build.key && type <= TK_BUILD_SUS && !t->memory_slot) {
        if (down) {
            build.type = type;
            if (!plays_edit())
                revoice_build(t, build);
            else
                tk_trig_build_write(track, &build);
        }
        return true;
    }
    if (source == TK_PANEL) {
        if (down) {
            t->latched_type = t->latched_type == type ? TK_BUILD_AUTO : type;
            revoice_build(t, build);
        }
        return true;
    }
    for (uint8_t i = 0; i < t->modifier_count; ++i) {
        const TkBuildModifier *modifier = &t->modifiers[i];
        if (modifier->source == source && modifier->channel == channel && modifier->id == id) {
            if (!down) {
                for (uint8_t j = i + 1u; j < t->modifier_count; ++j)
                    t->modifiers[j - 1u] = t->modifiers[j];
                --t->modifier_count;
                revoice_build(t, build);
            }
            return true;
        }
    }
    if (down && t->modifier_count < sizeof t->modifiers / sizeof t->modifiers[0]) {
        t->modifiers[t->modifier_count++] = (TkBuildModifier){id, source, channel, type};
        revoice_build(t, build);
    }
    return true;
}

bool tk_service_select_key(uint8_t track, uint8_t source, uint8_t channel, uint32_t id,
                           uint8_t pitch, bool down)
{
    if (!tk_service_enabled(track) || tk_service_follows_progression(track))
        return false;
    if (tracks[track].live.params.chord != TK_CHORD_BUILD) {
        if (down)
            tk_service_select_chord(track, (enum TkChord)(TK_CHORD_MAJ + pitch % 12u));
        return false;
    }
    /* The first four semitones mirror the type pads. The next four
     * temporarily override the extension, with last-held priority. */
    uint8_t offset = pitch % 12u;
    if (offset < 4u)
        tk_service_build_type(track, source, channel, id, TK_BUILD_DIM + offset, down);
    else if (offset < 8u) {
        static const uint8_t extensions[] = {TK_BUILD_6, TK_BUILD_7, TK_BUILD_M7, TK_BUILD_9};
        tk_service_build_type(track, source, channel, id, TK_BUILD_SUS + extensions[offset - 4u],
                              down);
    }
    return true;
}

uint64_t tk_service_sequence_backends(const TkPattern *p)
{
    if (!p)
        p = playing ? playing : editing;
    uint64_t signature = 0;
    for (uint8_t track = 0; track < TK_TRACKS; ++track) {
        signature <<= 4;
        if (!available(track))
            continue;
        unsigned flags = 1;
        TkTrackInherit inherit = tracks[track].backend.inherit;
        if (inherit) {
            flags |= 2;
            if (p && !p->tracks[track].override) {
                /* A prepared pattern can inherit even when the active one overrides. */
                unsigned lanes = hinting ? lane_hints[track] : 0;
                TkTrackConfig legacy;
                if (!lanes && inherit(track, &legacy))
                    lanes = lane_flags(&legacy.params);
                flags |= lanes;
            }
        }
        signature |= flags;
    }
    return signature;
}

void tk_service_sequence_policy_for(TkSequencePolicy *policy, const TkPattern *p)
{
    memset(policy, 0, sizeof *policy);
    if (!p)
        return;
    bool inherited;
    for (uint8_t track = 0; track < TK_TRACKS; ++track) {
        const TkTrackConfig settings = settings_of(p, track, &inherited);
        TkParams params = settings.params;
        if (available(track) && resolve_mode(&tracks[track], &settings, &params))
            for (unsigned i = 0; i < TK_STEPS / 32u; ++i)
                policy->steps[track][i] = UINT32_MAX;
    }
    for (unsigned i = 0; i < TK_LOCKED_STEPS; ++i) {
        const TkPatternStep *entry = &p->steps[i];
        if (!entry->index || entry->index > TK_TRACKS * TK_STEPS ||
            !(entry->locks.mask &
              ((1u << TK_CTL_ARP) | (1u << TK_CTL_POLY) | (1u << TK_CTL_CHORD))))
            continue;
        uint8_t track = (uint8_t)((entry->index - 1u) / TK_STEPS);
        uint8_t step = (uint8_t)((entry->index - 1u) % TK_STEPS);
        if (!available(track))
            continue;
        TkParams params;
        TkRecipe recipe;
        uint32_t bit = UINT32_C(1) << (step % 32u);
        const TkTrackConfig settings = settings_of(p, track, &inherited);
        if (tk_resolve_step(&settings, &entry->locks, &params, &recipe) &&
            resolve_mode(&tracks[track], &settings, &params))
            policy->steps[track][step / 32u] |= bit;
        else
            policy->steps[track][step / 32u] &= ~bit;
    }
}

void tk_service_sequence_policy(TkSequencePolicy *policy)
{
    tk_service_sequence_policy_for(policy, playing ? playing : editing);
}

void tk_service_end_seed(uint8_t track)
{
    if (track < TK_TRACKS && tracks[track].backend.output) {
        tk_stop_seed(&tracks[track].sequence);
        tracks[track].sequence_pattern = NULL;
    }
}

static bool seed_for(const TkPattern *p, uint32_t address, uint8_t track, uint8_t step,
                     uint8_t position, const TkSeed *seed, int8_t velocity_delta,
                     bool inherited_length, bool retrig)
{
    if (!p || track >= TK_TRACKS || step >= TK_STEPS || !available(track))
        return false;
    TkTrack *t = &tracks[track];
    const TkStepLocks *locked = find_step(p, track, step);
    TkParams params;
    TkRecipe recipe;
    bool inherited;
    const TkTrackConfig settings = settings_of(p, track, &inherited);
    if (!tk_resolve_step(&settings, locked, &params, &recipe))
        return false;
    if (!tk_seed_valid(seed))
        return false;
    TkSeed effective = *seed;
    single_note_lane(&params); /* before the mode is replaced by the chord it resolves to */
    const uint8_t progression = tk_chord_follows(params.chord) ? params.chord : 0;
    const TkSeed *recorded = tk_pattern_seed(p, track, step);
    bool revoice = recorded && recorded->change_count && locked &&
                   (locked->mask & TK_RECIPE_OVERRIDE) && params.chord == TK_CHORD_USER;
    if (revoice && inherited_length && effective.length_ticks) {
        /* Keep the recorded root held through its last change when the step
         * inherits a shorter default LEN. An explicit step LEN still wins. */
        uint32_t last_change = recorded->revoice.changes[recorded->change_count - 1u].ticks;
        uint64_t recorded_gate = recorded->notes[0].gate_ticks;
        if (effective.length_ticks <= last_change && recorded_gate > last_change)
            effective.length_ticks = recorded_gate;
    }
    if (recorded) {
        bool linked =
            locked && (locked->mask & TK_RECIPE_OVERRIDE) && params.chord == TK_CHORD_USER;
        if (linked) {
            effective.previous_step = recorded->previous_step;
            effective.next_step = recorded->next_step;
        }
        /* Group a tightly played chord into one attack without changing its
         * stored timing or flattening a longer roll. */
        bool together = !revoice && recorded->notes[recorded->count - 1u].delay_us <= 12000u;
        effective.count = recorded->count;
        for (uint8_t i = 0; i < recorded->count; ++i) {
            TkSeedNote note = recorded->notes[i];
            if (together)
                note.delay_us = 0;
            if (effective.length_ticks && note.gate_ticks > effective.length_ticks)
                note.gate_ticks = effective.length_ticks;
            effective.notes[i] = note;
        }
        if (revoice) {
            effective.change_count = recorded->change_count;
            memcpy(effective.revoice.changes, recorded->revoice.changes,
                   recorded->change_count * sizeof recorded->revoice.changes[0]);
        }
    }
    uint16_t pinned = locked ? locked->mask : 0;
    if (t->backend.prepare_seed &&
        !t->backend.prepare_seed(track, &params, &recipe, &effective, recorded != NULL, &pinned))
        return false;
    if (progression) {
        if (!retrig) {
            const TkPatternChord *onset = tk_pattern_chord_at(p, position);
            t->onset_chord = onset ? *onset : (TkPatternChord){0};
        }
        const TkPatternChord *chord = t->onset_chord.voicing.count ? &t->onset_chord : NULL;
        effective.count = 1;
        effective.notes[0] = seed->notes[0];
        effective.notes[0].pitch = follow_pitch(&params, effective.notes[0].pitch);
        effective.change_count = effective.previous_step = effective.next_step = 0;
        params.chord = chord && progression == TK_CHORD_PROG ? TK_CHORD_USER : TK_CHORD_PLAY;
        if (progression == TK_CHORD_PROG_TONE)
            effective.notes[0].pitch = progression_tone(effective.notes[0].pitch, chord);
        else if (progression == TK_CHORD_PROG_ROOT) /* whatever VOIC the track keeps for PROG */
            effective.notes[0].pitch = progression_pitch(effective.notes[0].pitch, chord);
        else if (chord)
            recipe = progression_recipe(chord, params.voicing, &effective.notes[0].pitch);
    } else if (revoice) {
        params.chord = TK_CHORD_USER;
    }
    if (!resolve_mode(t, &settings, &params)) {
        tk_stop_transport(&t->sequence);
        t->sequence_pattern = NULL;
        return false;
    }
    if (params.chord != TK_CHORD_PLAY)
        effective.count = 1;
    if (params.chord != TK_CHORD_USER)
        effective.change_count = 0;
    if (params.chord != TK_CHORD_USER || params.arp) {
        effective.previous_step = effective.next_step = 0;
    } else {
        if (effective.previous_step) {
            const TkSeed *previous = tk_pattern_seed(p, track, effective.previous_step - 1u);
            if (!previous || previous->next_step != step + 1u)
                effective.previous_step = 0;
        }
        if (effective.next_step) {
            const TkSeed *next = tk_pattern_seed(p, track, effective.next_step - 1u);
            if (!next || next->previous_step != step + 1u ||
                (effective.length_ticks && recorded->notes[0].gate_ticks > effective.length_ticks))
                effective.next_step = 0; /* A missing successor or shorter LEN ends normally. */
            else
                effective.notes[0].gate_ticks = 0;
        }
    }
    if (velocity_delta)
        for (uint8_t i = 0; i < effective.count; ++i) {
            int velocity = effective.notes[i].velocity + velocity_delta;
            effective.notes[i].velocity = (uint8_t)(velocity < 1     ? 1
                                                    : velocity > 127 ? 127
                                                                     : velocity);
        }
    bool same_pattern = t->sequence_pattern == p && t->sequence_address == address;
    t->sequence.performance = settings.performance;
    t->sequence.performance.pattern =
        sequence_rhythm(t, &settings.performance, pinned, params.order);
    bool handoff = same_pattern && t->sequence.seed.count &&
                   t->sequence.seed.next_step == step + 1u &&
                   effective.previous_step == t->sequence_step + 1u && !params.arp &&
                   !t->sequence.params.arp && params.chord == TK_CHORD_USER &&
                   t->sequence.params.chord == TK_CHORD_USER;
    if (handoff) {
        if (!tk_valid(&params) || !tk_valid_recipe(&recipe))
            return false;
        t->sequence.params = params;
        t->sequence.user = recipe;
    } else {
        if (t->sequence_pattern && !same_pattern)
            tk_stop_transport(&t->sequence);
        else
            tk_stop_seed(&t->sequence);
        t->sequence_pattern = NULL;
        TkBuild build = settings.build;
        if (build.key)
            build.type = TK_BUILD_AUTO;
        bool modulate = params.chord == TK_CHORD_BUILD;
        if (modulate)
            build = modulated_key(build, t->key_delta);
        tk_set_build(&t->sequence, build);
        tk_set_memory(&t->sequence, modulated_memory(&settings, settings.selected_memory,
                                                     modulate ? t->memory_delta : 0));
        if (!tk_configure(&t->sequence, &params, &recipe))
            return false;
    }
    if (!tk_seed(&t->sequence, &effective))
        return false;
    t->sequence_pattern = p;
    t->sequence_address = address;
    t->sequence_step = step;
    t->sequence_progression_step = position;
    t->sequence_pinned = pinned;
    t->early_seed = playing && (p != playing || address != playing_address);
    tk_tick(&t->sequence, 0, tempo);
    return true;
}

bool tk_service_seed_at(const TkPattern *p, uint32_t address, uint8_t track, uint8_t step,
                        const TkSeed *seed, bool inherited_length)
{
    return tk_service_seed_at_position(p, address, track, step, step, seed, inherited_length);
}

bool tk_service_seed_at_position(const TkPattern *p, uint32_t address, uint8_t track, uint8_t step,
                                 uint8_t position, const TkSeed *seed, bool inherited_length)
{
    return seed_for(p         ? p
                    : playing ? playing
                              : editing,
                    address, track, step, position, seed, 0, inherited_length, false);
}

bool tk_service_seed_for(const TkPattern *p, uint8_t track, uint8_t step, const TkSeed *seed,
                         bool inherited_length)
{
    uint32_t address = (!p && playing) || (p && p == playing) ? playing_address : editing_address;
    return tk_service_seed_at(p, address, track, step, seed, inherited_length);
}

void tk_service_retrig_seed(const TkPattern *p, uint8_t track, uint8_t step, const TkSeed *seed,
                            int8_t velocity_delta, bool inherited_length)
{
    if (track >= TK_TRACKS)
        return;
    TkTrack *t = &tracks[track];
    /* The first seed's resolved ARP setting decides who owns repeats. */
    if (t->sequence_pattern && !t->sequence.params.arp && !(manual_retrig_tracks & (1u << track)) &&
        seed_for(p         ? p
                 : playing ? playing
                           : editing,
                 t->sequence_address, track, step, t->sequence_progression_step, seed,
                 velocity_delta, inherited_length, true))
        ++tk_canopy_sequence_retrigs;
}

bool tk_service_seed(uint8_t track, uint8_t step, const TkSeed *seed)
{
    return tk_service_seed_for(NULL, track, step, seed, false);
}

/* Tracks whose seed hands its notes to a trig whose hit is queued (tk_service_seed_due). */
static uint16_t seeds_due;

void tk_service_seed_due(uint32_t address, uint8_t track, uint8_t step)
{
    if (track >= TK_TRACKS)
        return;
    const TkTrack *t = &tracks[track];
    if (t->sequence_pattern && t->sequence_address == address && t->sequence.seed.count &&
        t->sequence.seed.next_step == step + 1u && !t->sequence.params.arp)
        seeds_due |= (uint16_t)(1u << track);
}

void tk_service_tick(uint32_t elapsed_us, uint16_t bpm)
{
    if (preview_us) {
        if (elapsed_us >= preview_us)
            tk_notes_stop_audition();
        else
            preview_us -= elapsed_us;
    }
    if (tk_valid_tempo(bpm))
        tempo = bpm;
    unsigned listening = listen.length ? listen.track : TK_TRACKS;
    for (unsigned i = 0; i < TK_TRACKS; ++i) {
        TkTrack *t = &tracks[i];
        if (live_shadows[i].pending)
            sync_live_shadow(t);
        if (!t->backend.output)
            continue;
        tk_tick(&t->live, elapsed_us, tempo);
        if (i == listening) {
            if (t->live.key_count || t->sequence_pattern)
                tk_notes_stop_audition();
            else {
                listen_tick(t, elapsed_us);
                continue;
            }
        }
        /* Direct notes can be queued before a physical helper is ready. Let
         * their seed gates run from the first dispatch opportunity. ARP and
         * the live clock keep their time on the native transport. */
        bool waiting = t->sequence.params.poly && !t->sequence.params.arp &&
                       t->backend.seed_waiting && t->backend.seed_waiting((uint8_t)i);
        /* A linked trig's seed outlasts its LEN by 1/32 of a quarter note, for the next trig to take its notes over
         * (advance_seed). A playing pattern is polled a display frame apart, which is longer: a poll a frame late would
         * end the seed in this tick and the next trig, whose hit the drain after it delivers, would start every note anew. */
        bool handing = (seeds_due & (1u << i)) != 0;
        tk_tick(&t->sequence, waiting || handing ? 0 : elapsed_us, tempo);
    }
    seeds_due = 0;
}

void tk_service_manual_retrig(uint8_t track, bool held)
{
    if (track >= TK_TRACKS)
        return;
    uint16_t mask = (uint16_t)(1u << track);
    TkTrack *t = &tracks[track];
    if (held) {
        if (!(manual_retrig_tracks & mask)) {
            if (!++manual_retrig_generation[track])
                ++manual_retrig_generation[track];
            manual_retrig_tracks |= mask;
        }
        tk_retire_arp(&t->live);
        tk_retire_arp(&t->sequence);
    } else {
        manual_retrig_tracks &= (uint16_t)~mask;
        tk_manual_retrig_voice(&t->live, &t->manual_voice, 0, 0);
    }
}

uint32_t tk_service_manual_retrig_id(uint8_t track)
{
    return track < TK_TRACKS && (manual_retrig_tracks & (1u << track))
               ? manual_retrig_generation[track]
               : 0;
}

void tk_service_manual_retrig_note(uint8_t track, uint32_t id, uint8_t pitch, uint8_t velocity)
{
    if (id && id == tk_service_manual_retrig_id(track) && available(track)) {
        TkTrack *t = &tracks[track];
        tk_manual_retrig_voice(&t->live, &t->manual_voice, pitch, velocity);
    }
}

void tk_service_boundary(void)
{
    for (unsigned i = 0; i < TK_TRACKS; ++i) {
        TkTrack *t = &tracks[i];
        if (!t->backend.output)
            continue;
        tk_pattern_boundary(&t->live);
        uint8_t cursor = t->sequence.cursor;
        tk_pattern_boundary(&t->sequence);
        if (playing && t->early_seed && t->sequence_pattern == playing &&
            t->sequence_address == playing_address) {
            /* The first destination onset already advanced its traversal.
             * Record the actual cycle origin without replaying that note. */
            t->sequence.cursor = cursor;
            t->early_seed = false;
        }
    }
}

void tk_service_stop(void)
{
    tk_notes_stop_audition();
    tk_service_play_pattern(NULL);
    for (unsigned i = 0; i < TK_TRACKS; ++i) {
        if (!tracks[i].backend.output)
            continue;
        tk_stop_transport(&tracks[i].live);
        tk_stop_transport(&tracks[i].sequence);
        tracks[i].sequence_pattern = NULL;
    }
}

bool tk_trig_ready(uint8_t track)
{
    return editing && track < TK_TRACKS && tracks[track].backend.output;
}

uint8_t tk_trig_voice_capacity(uint8_t track)
{
    return tk_trig_ready(track) ? tracks[track].backend.voices : 0;
}

/* The pitch classes a sent note sounds: its own, and those of the chord notes the backend plays as copies of its voice (finding 375). */
static uint16_t sounding_classes(const TkNoteEvent *note)
{
    uint16_t classes = (uint16_t)(1u << (note->pitch % 12u));
    for (unsigned k = 0; k < note->copies && k < TK_COPIES; ++k)
        /* An interval is -32 .. 31 (rebuild): 120 keeps the sum positive. */
        classes |= (uint16_t)(1u << ((unsigned)(note->pitch + 120 + note->intervals[k]) % 12u));
    return classes;
}

static const TkState *sounding_state(uint8_t track)
{
    if (!tk_trig_ready(track))
        return NULL;
    const TkTrack *t = &tracks[track];
    return t->live_has_priority ? &t->live : &t->sequence;
}

/* Expose notes, not pointers into the running player's state. An absent
 * service and an empty chord both have the same result at the seam. */
uint8_t tk_trig_pitches(uint8_t track, TkPitch notes[TK_NOTES])
{
    const TkState *s = sounding_state(track);
    return s && s->key_count ? tk_pattern_pitches(s, notes) : 0;
}

uint16_t tk_trig_pitch_display(uint8_t track, uint16_t *held)
{
    *held = 0;
    if (!tk_trig_ready(track))
        return 0;
    const TkTrack *t = &tracks[track];
    for (unsigned i = 0; i < t->live.key_count; ++i)
        *held |= (uint16_t)(1u << (t->live.keys[i].pitch % 12u));
    uint16_t sounding = 0;
    const TkState *state = t->live_has_priority ? &t->live : &t->sequence;
    for (unsigned i = 0; i < TK_NOTES; ++i)
        if (state->voices[i].sent)
            sounding |= sounding_classes(&state->voices[i].note);
    if (state->arp_voice.sent)
        sounding |= sounding_classes(&state->arp_voice.note);
    for (unsigned i = 0; i < state->arp_extras; ++i)
        if (state->arp_extra[i].sent)
            sounding |= sounding_classes(&state->arp_extra[i].note);
    return sounding;
}

int tk_trig_arp_pitch(uint8_t track, uint32_t *token)
{
    const TkState *state = sounding_state(track);
    if (!state || !state->arp_voice.sent)
        return -1;
    *token = state->arp_voice.note.token;
    if (state == &tracks[track].sequence)
        *token ^= sequence_token_bit;
    return state->arp_voice.note.pitch;
}

uint8_t tk_trig_held_pitches(uint8_t track, uint8_t pitches[TK_NOTES])
{
    if (!tk_trig_ready(track))
        return 0;
    const TkState *live = &tracks[track].live;
    uint8_t count = 0;
    for (uint8_t i = 0; i < live->key_count && count < TK_NOTES; ++i) {
        const TkKey *key = &live->keys[i];
        if (key->stolen)
            continue;
        uint8_t j = 0;
        while (j < count && pitches[j] != key->pitch)
            ++j;
        if (j == count)
            pitches[count++] = key->pitch;
    }
    return count;
}

bool tk_trig_display(uint8_t track, TkParams *out)
{
    if (!tk_trig_ready(track))
        return false;
    TkTrackConfig config = track_settings(track);
    *out = config.params;
    if (config.performance.pattern)
        out->order = TK_ORDER_PATTERN;
    return true;
}

bool tk_split_settings(TkSplitConfig *config, bool write)
{
    if (!config || !editing)
        return false;
    if (!write) {
        *config = editing->split;
        if (!tk_split_used(config)) {
            uint8_t track = 0;
#ifdef __m68k__
            track = tk_midi_selected_track();
#endif
            *config = tk_split_defaults(track < TK_TRACKS ? track : 0);
        }
        return true;
    }
    if (!tk_split_valid(config))
        return false;
    TkPattern *p = edit_for_write();
    if (!p)
        return false;
    p->split = *config;
    edit_dirty();
    return true;
}

bool tk_split_sound(uint8_t track, uint32_t id, uint8_t pitch, uint8_t velocity,
                    const TkChordMemory *chord)
{
    if (track >= TK_TRACKS || !available(track))
        return false;
    TkTrack *t = &tracks[track];
    if (t->following)
        configure_live(t);
    live_priority(t, true);
    bool played = tk_press_row(&t->live, id, pitch, velocity, chord);
    if (played && t->backend.live_native)
        sync_live_shadow(t);
    live_priority(t, t->live.key_count != 0);
    if (played && chord->count)
        follow_changes(t);
    return played;
}

bool tk_trig_performance(uint8_t track, TkPerformance *p, bool write)
{
    if (!p || !tk_trig_ready(track))
        return false;
    if (!write) {
        *p = editing->tracks[track].performance;
        return true;
    }
    if (!tk_performance_valid(p) || !tk_follow_valid(editing->tracks, track, p->source))
        return false;
    TkTrackConfig config = editing->tracks[track];
    if (tk_bytes_equal(&config.performance, p, sizeof *p))
        return true;
    TkTrack *t = &tracks[track];
    bool routing = config.performance.source != p->source;
    if (routing && p->source) {
        TkTrackConfig current = track_settings(track);
        if (!current.params.arp && !current.params.poly) {
            config = current;
            config.params.poly = 1;
            config.override = true;
        }
    }
    config.performance = *p;
    TkPattern *pattern = edit_for_write();
    if (!pattern)
        return false;
    pattern->tracks[track] = config;
    edit_dirty();
    if (plays_edit()) {
        if (routing)
            configure_live(t);
        t->live.performance = *p;
        if (tk_service_follows_progression(track))
            t->live.performance.zone = t->live.performance.split = 0;
        t->live.performance.pattern = mod_pattern(t, p->pattern);
        if (p->source)
            follow_changes(&tracks[p->source - 1]);
        else if (routing)
            follow_changes(t);
    }
    if (t->sequence_pattern == editing && t->sequence_address == editing_address) {
        t->sequence.performance = *p;
        t->sequence.performance.pattern =
            sequence_rhythm(t, p, t->sequence_pinned, t->sequence.params.order);
    }
    return true;
}

/* Changes are ordered. Do not anticipate a chord beyond the pattern end,
 * or carry the final chord across a rest at the start of the next pass. */
static const TkPatternChord *following_chord(const TkPatternChord *current, unsigned length)
{
    const TkPatternChord *next = current + 1;
    if (next < playing->chords + playing->chord_count && next->step < length)
        return next;
    return tk_pattern_chord_exact(playing, 0);
}

bool tk_trig_progression_read(uint8_t step, bool exact, uint8_t *root, TkChordMemory *voicing)
{
    const TkPatternChord *chord;
    if (!exact && (step == TK_PROG_CURRENT || step == TK_PROG_NEXT)) {
        chord = playing ? current_chord(TK_STEPS) : NULL;
        if (chord && step == TK_PROG_NEXT)
            chord = following_chord(chord, (unsigned)tk_trig_progression_now() >> 8);
    } else
        chord = exact ? tk_pattern_chord_exact(editing, step) : tk_pattern_chord_at(editing, step);
    if (!chord)
        return false;
    *root = chord->root;
    *voicing = chord->voicing;
    return true;
}

TkRecipe tk_trig_progression_recipe(uint8_t position, uint8_t voicing, uint8_t *pitch)
{
    return progression_recipe(tk_pattern_chord_at(editing, position), voicing, pitch);
}

bool tk_trig_progression_write(uint8_t step, uint8_t root, const TkChordMemory *voicing)
{
    TkPattern *p = edit_for_write();
    const TkPatternChord *current =
        p && !voicing && listen.length && listen.loop ? tk_pattern_chord_at(p, listen.step) : NULL;
    bool erase_current = current && current->step == step;
    if (!p || !tk_pattern_set_chord(p, step, root, voicing))
        return false;
    progression_changed();
    /* Strikes audition their own voicing. Erasing the change under the
     * playhead restores the previous chord or the opening rest. */
    if (erase_current)
        listen_restore();
    return true;
}

bool tk_trig_progression_memory(uint8_t track, uint8_t slot, TkChordMemory *out)
{
    if (!tk_trig_ready(track) || slot >= TK_CHORD_MEMORIES)
        return false;
    TkTrackConfig config = track_settings(track);
    if (!config.memory[slot].count)
        return false;
    *out = config.memory[slot];
    return true;
}

uint8_t tk_trig_progression_key(uint8_t track)
{
    if (!tk_trig_ready(track))
        return 0;
    TkTrackConfig config = track_settings(track);
    return config.build.key <= TK_BUILD_LAST_KEY ? config.build.key : 0;
}

int tk_trig_progression_now(void)
{
    if (!playing)
        return -1;
    return (int)(tk_progression_length(playing_address) << 8 | progression_step);
}

/* Slot 53 is part of the shipped service ABI. Old panels cannot write a fill. */
bool tk_trig_progression_fill(uint8_t track, uint8_t every)
{
    (void)track;
    (void)every;
    return false;
}

static TkPatternChord progression_clip[TK_PATTERN_CHORDS];
static uint8_t progression_clip_count;

int tk_trig_progression_edit(uint8_t edit, uint8_t step, int amount)
{
    if (edit == TK_PROG_PLAY_SPAN) {
        const TkPatternChord *chord = playing ? current_chord(TK_STEPS) : NULL;
        if (!chord || !tempo)
            return -1;
        unsigned end = (unsigned)tk_trig_progression_now() >> 8;
        const TkPatternChord *next = following_chord(chord, end);
        if (next && next->step)
            end = next->step;
        unsigned ticks = TK_TICKS_PER_QUARTER / 4u;
#ifdef __m68k__
        ticks = tk_progression_step_ticks(playing_address);
#endif
        unsigned rate = 3u * tempo;
        unsigned ms = (ticks + rate / 2) / rate;
        return (int)((ms << 16) | (end << 8) | chord->step);
    }
    if (!editing || step >= TK_STEPS || editing->chord_count > TK_PATTERN_CHORDS)
        return -1;
    uint8_t count = editing->chord_count;
    if (edit == TK_PROG_PREVIEW_STEP)
        return listen.length ? listen.step : -1;
    if (edit == TK_PROG_PREVIEW_TIME) {
        if (!listen.length || !tempo)
            return -1;
        /* The display reads the same deadline as listen_tick. A tick of
         * one millisecond advances the live clock by 3 * tempo. */
        unsigned rate = 3u * tempo;
        unsigned left = (unsigned)(listen.next - tracks[listen.track].live.clock);
        unsigned step_ms = (listen.ticks + rate / 2) / rate;
        return (int)((step_ms << 16) | ((left + rate - 1) / rate));
    }
    const int length = (int)tk_progression_length(editing_address);
    if (edit == TK_PROG_LENGTH)
        return length;
    if (edit == TK_PROG_COPY) {
        memcpy(progression_clip, editing->chords, sizeof progression_clip);
        progression_clip_count = count;
        return count;
    }
    /* Check the whole edit against the stored pattern before the first write. */
    TkPatternChord next[TK_PATTERN_CHORDS];
    uint8_t changes = 0;
    switch (edit) {
    case TK_PROG_PASTE: {
        unsigned added = 0;
        for (uint8_t i = 0; i < progression_clip_count; ++i) {
            unsigned target = (unsigned)step + progression_clip[i].step;
            if (target >= (unsigned)length)
                break;
            next[changes] = progression_clip[i];
            next[changes++].step = (uint8_t)target;
            added += !tk_pattern_chord_exact(editing, (uint8_t)target);
        }
        if (count + added > TK_PATTERN_CHORDS || (progression_clip_count && !changes))
            return -1;
        break;
    }
    case TK_PROG_TRANSPOSE:
        for (uint8_t i = 0; i < count; ++i) {
            /* Round the twelve notes: a chord has no octave, the tracks that play it give one. */
            next[changes] = editing->chords[i];
            next[changes++].root = (uint8_t)(((editing->chords[i].root + amount) % 12 + 12) % 12);
        }
        break;
    case TK_PROG_NUDGE: {
        const TkPatternChord *chord = tk_pattern_chord_exact(editing, step);
        int target = step + amount;
        /* A change left past the end by a shorter length can still move back. */
        if (!chord || !amount || target < 0 || target >= (amount > 0 ? length : TK_STEPS) ||
            tk_pattern_chord_exact(editing, (uint8_t)target))
            return -1;
        next[0] = *chord;
        next[0].step = (uint8_t)target;
        changes = 1;
        break;
    }
    case TK_PROG_ROTATE:
        for (uint8_t i = 0; i < count; ++i) {
            if (editing->chords[i].step >= length)
                return -1;
            next[changes] = editing->chords[i];
            next[changes++].step =
                (uint8_t)(((editing->chords[i].step + amount) % length + length) % length);
        }
        break;
    default:
        return -1;
    }
    if (!changes)
        return 0;
    TkPattern *p = edit_for_write();
    if (!p)
        return -1;
    if (edit == TK_PROG_NUDGE)
        tk_pattern_set_chord(p, step, 0, NULL);
    if (edit == TK_PROG_ROTATE)
        p->chord_count = 0; /* Every change returns at its new step. */
    for (uint8_t i = 0; i < changes; ++i)
        tk_pattern_set_chord(p, next[i].step, next[i].root, &next[i].voicing);
    progression_changed();
    return edit == TK_PROG_NUDGE ? next[0].step : changes;
}

/* Edits start from the underlying controls. A held MIDI selector should
 * neither become a persistent setting nor get copied into a slot variation. */
bool tk_trig_build_edit(uint8_t track, TkBuild *out)
{
    if (!out || !tk_trig_ready(track))
        return false;
    TkTrackConfig config = track_settings(track);
    if (config.params.chord != TK_CHORD_BUILD)
        return false;
    TkTrack *t = &tracks[track];
    *out = config.build;
    if (config.selected_memory) {
        *out = plays_edit() ? t->variation : (TkBuild){0};
        out->key = config.build.key;
    } else if (out->key)
        out->type = plays_edit() ? t->latched_type : TK_BUILD_AUTO;
    return true;
}

bool tk_trig_build_display(uint8_t track, TkBuild *build, int *root, TkRecipe *voiced)
{
    if (!tk_trig_ready(track))
        return false;
    TkTrackConfig config = track_settings(track);
    if (config.params.chord != TK_CHORD_BUILD)
        return false;
    TkTrack *t = &tracks[track];
    *build = config.build;
    if (build->key)
        build->type = TK_BUILD_AUTO;
    if (plays_edit())
        *build = t->base_build;
    if (plays_edit() && t->memory_slot) {
        build->type = t->selected_type ? t->selected_type : t->variation.type;
        build->extension = t->variation.extension;
        build->inversion = t->variation.inversion;
    }
    if (plays_edit() && t->selected_extension)
        build->extension = t->selected_extension;
    *voiced = (TkRecipe){0};
    *root = t->played_build ? t->last_root : -1;
    for (uint8_t i = t->live.key_count; i > 0; --i) {
        const TkKey *key = &t->live.keys[i - 1u];
        if (!key->stolen && !key->tone) {
            *root = key->pitch;
            *voiced = tk_held_build(&t->live, key->pitch);
            break;
        }
    }
    if (*root >= 0 && !voiced->count) {
        uint8_t limit = tk_build_limit(&t->live);
        const TkChordMemory *memory =
            memory_at(&config, plays_edit() ? t->memory_slot : config.selected_memory);
        if (memory && memory->count) {
            TkChordMemory m = plays_edit() ? variant(t, memory) : *memory;
            *voiced = tk_memory_chord(&m, (uint8_t)*root, limit);
        } else {
            TkBuild preview =
                tk_resolve_build(*build, (uint8_t)*root, limit, &t->live.build_reference);
            *voiced = tk_build_chord(preview, (uint8_t)*root, limit);
        }
    }
    return true;
}

bool tk_trig_build_write(uint8_t track, const TkBuild *build)
{
    if (!tk_trig_ready(track) || !build || !tk_valid_build(*build))
        return false;
    TkTrackConfig config = track_settings(track);
    if (config.params.chord != TK_CHORD_BUILD)
        return false;
    if (config.selected_memory && plays_edit() && config.build.key == build->key) {
        TkTrack *t = &tracks[track];
        t->variation = *build;
        revoice_build(t, config.build);
        return true;
    }
    TkPattern *pattern = edit_for_write();
    if (!pattern)
        return false;
    bool live = plays_edit();
    /* TYPE under a key shares the panel latch. Keep the underlying AUTO
     * rule in the saved shape, including when a MIDI override is held. */
    if (live && !config.selected_memory && config.build.key && build->key == config.build.key)
        tracks[track].latched_type = build->type;
    if (live && (!config.build.key != !build->key))
        tracks[track].modifier_count = 0;
    /* KEY belongs to the track. Changing it under a recalled slot must
     * not promote the slot's temporary quality and extension to defaults. */
    if (config.selected_memory)
        config.build.key = build->key;
    else
        config.build = *build;
    if (build->key)
        config.build.type = TK_BUILD_AUTO;
    config.override = true;
    pattern->tracks[track] = config;
    edit_dirty();
    if (live) {
        tracks[track].memory_slot = config.selected_memory;
        if (!config.selected_memory)
            tracks[track].variation = (TkBuild){0};
        revoice_build(&tracks[track], config.build);
    }
    return true;
}

uint8_t tk_trig_memories(uint8_t track, uint8_t *selected)
{
    *selected = 0;
    if (!tk_trig_ready(track))
        return 0;
    TkTrackConfig config = track_settings(track);
    uint8_t filled = 0;
    for (uint8_t i = 0; i < TK_CHORD_MEMORIES; ++i)
        if (config.memory[i].count)
            filled |= (uint8_t)(1u << i);
    *selected = config.selected_memory;
    return filled;
}

bool tk_trig_memory_store(uint8_t track, uint8_t slot)
{
    TkBuild build;
    TkRecipe voiced;
    int root;
    if (slot >= TK_CHORD_MEMORIES || !tk_trig_build_display(track, &build, &root, &voiced) ||
        !voiced.count || voiced.count > TK_BUILD_NOTES)
        return false;
    TkChordMemory memory = {.count = voiced.count};
    for (uint8_t i = 0; i < memory.count; ++i)
        memory.intervals[i] = voiced.notes[i].interval;
    if (!tk_valid_memory(&memory))
        return false;
    TkPattern *pattern = edit_for_write();
    if (!pattern)
        return false;
    pattern->tracks[track].memory[slot] = memory;
    edit_dirty();
    if (plays_edit() && (tracks[track].memory_delta || tracks[track].memory_slot == slot + 1u)) {
        if (tracks[track].memory_slot == slot + 1u)
            tracks[track].variation = (TkBuild){0};
        apply_live_harmony(&tracks[track]);
        tk_revoice_build(&tracks[track].live);
        follow_changes(&tracks[track]);
    }
    return true;
}

bool tk_trig_memory_recall(uint8_t track, uint8_t slot)
{
    if (slot >= TK_CHORD_MEMORIES || !tk_trig_ready(track))
        return false;
    TkTrackConfig config = track_settings(track);
    if (config.params.chord != TK_CHORD_BUILD || !config.memory[slot].count)
        return false;
    uint8_t next = (uint8_t)(slot + 1u);
    const TkBuild *v = &tracks[track].variation;
    bool changed = plays_edit() && (v->type || v->extension || v->inversion);
    config.selected_memory = config.selected_memory == next && !changed ? 0 : next;
    config.override = true;
    TkPattern *pattern = edit_for_write();
    if (!pattern)
        return false;
    pattern->tracks[track] = config;
    edit_dirty();
    if (plays_edit()) {
        tracks[track].variation = (TkBuild){0};
        tracks[track].memory_slot = config.selected_memory;
        revoice_build(&tracks[track], config.build);
    }
    return true;
}

bool tk_trig_write(uint8_t track, enum TkControl control, int value)
{
    if (!tk_trig_ready(track))
        return false;
    TkTrackConfig config = track_settings(track);
    TkTrack *t = &tracks[track];
    if (control == TK_CTL_ORDER) {
        /* Keep the ordinary traversal underneath PATT for the editor's OFF
         * position and for pre-existing projects with a selected rhythm. */
        TkPerformance *p = &config.performance;
        if (value == TK_ORDER_PATTERN) {
            p->pattern = tk_pattern_choice(p);
            p->parked_pattern = 0;
            value = config.params.order;
        } else if (p->pattern) {
            p->parked_pattern = p->pattern;
            p->pattern = TK_PATTERN_OFF;
        }
    }
    if (control == TK_CTL_ARP && value == 1 && !config.params.arp && config.params.poly &&
        t->backend.blend && t->backend.inherit) {
        /* A pad-only Sound would mute a newly enabled arp. Select just the
         * arp at that endpoint, without rewriting the Sound's MIX control. */
        TkTrackConfig sound;
        if (t->backend.inherit(track, &sound) && !sound.canopy_mix)
            config.params.poly = 0;
    }
    if (!tk_set_control(&config.params, control, value))
        return false;
    /* BUILD and PROG are chords and switch POLY on. ROOT and TONE do not need it. */
    if (control == TK_CTL_CHORD && value >= TK_CHORD_BUILD && !tk_chord_single((uint8_t)value) &&
        !config.params.arp)
        config.params.poly = 1;
    config.override = true;
    bool arp_setting = control == TK_CTL_GATE || control == TK_CTL_RATE ||
                       control == TK_CTL_ORDER || control == TK_CTL_OCTAVES;
    if (arp_setting && (editing->tracks[track].override || !t->backend.inherit)) {
        TkPattern *pattern = edit_for_write();
        if (!pattern)
            return false;
        pattern->tracks[track] = config;
        edit_dirty();
        if (plays_edit()) {
            if (control == TK_CTL_ORDER)
                t->live.performance.pattern = mod_pattern(t, config.performance.pattern);
            tk_arp_traversal(&t->live, &config.params);
        }
    } else if (!apply_track_settings(track, &config)) {
        return false;
    }
    if (arp_setting && t->sequence_pattern == editing && t->sequence_address == editing_address &&
        !(t->sequence_pinned & (1u << control))) {
        TkParams params = t->sequence.params;
        tk_set_control(&params, control, value);
        if (control == TK_CTL_ORDER)
            t->sequence.performance.pattern = mod_pattern(t, config.performance.pattern);
        tk_arp_traversal(&t->sequence, &params);
    }
    return true;
}

bool tk_trig_lock_display(uint8_t track, uint8_t step, TkParams *out, uint16_t *lock_mask)
{
    if (!tk_trig_ready(track) || step >= TK_STEPS)
        return false;
    const TkStepLocks *locks = find_step(editing, track, step);
    TkRecipe ignored;
    TkTrackConfig config = track_settings(track);
    if (!tk_resolve_step(&config, locks, out, &ignored))
        return false;
    *lock_mask = locks ? locks->mask : 0;
    if (config.performance.pattern && !(*lock_mask & (1u << TK_CTL_ORDER)))
        out->order = TK_ORDER_PATTERN;
    return true;
}

bool tk_trig_lock_write(uint8_t track, uint8_t step, enum TkControl control, int value, bool clear)
{
    if (!tk_trig_ready(track) || step >= TK_STEPS || control < 0 || control >= TK_CTL_VOICES)
        return false;
    const TkStepLocks *prev = find_step(editing, track, step);
    TkStepLocks next = prev ? *prev : (TkStepLocks){0};
    if (clear) {
        tk_clear_lock(&next, control);
        if (control == TK_CTL_CHORD)
            next.mask &= (uint16_t)~TK_RECIPE_OVERRIDE;
    } else if (!tk_set_lock(&next, control, value)) {
        return false;
    }
    if (clear && (!prev || (prev->mask == next.mask && !next.mask)))
        return true;
    TkPattern *pattern = edit_for_write();
    if (!pattern || !store_step(pattern, track, step, &next))
        return false;
    if (!clear && !editing->tracks[track].override && tracks[track].backend.inherit) {
        TkTrackConfig config = track_settings(track);
        config.override = true;
        return apply_track_settings(track, &config);
    }
    edit_dirty();
    return true;
}

bool tk_trig_lock_batch(uint8_t track, const uint32_t steps[4], enum TkControl control, int value,
                        bool clear)
{
    if (!tk_trig_ready(track) || !steps || control < 0 || control >= TK_CTL_VOICES)
        return false;
    if (!clear) {
        TkStepLocks validated = {0};
        if (!tk_set_lock(&validated, control, value))
            return false;
        unsigned available = 0, needed = 0;
        for (unsigned i = 0; i < TK_LOCKED_STEPS; ++i)
            available += editing->steps[i].index == 0;
        for (unsigned step = 0; step < TK_STEPS; ++step)
            if ((steps[step / 32u] & (1u << (step % 32u))) &&
                !find_step(editing, track, (uint8_t)step))
                ++needed;
        if (needed > available || (needed && !edit_for_write()))
            return false;
    }
    for (unsigned step = 0; step < TK_STEPS; ++step)
        if (steps[step / 32u] & (1u << (step % 32u)))
            tk_trig_lock_write(track, (uint8_t)step, control, value, clear);
    return true;
}

bool tk_notes_open(uint8_t track, uint8_t step, bool step_scope, TkNotesDraft *draft)
{
    if (!tk_trig_ready(track) || (step_scope && step >= TK_STEPS))
        return false;
    const TkStepLocks *locks = step_scope ? find_step(editing, track, step) : NULL;
    TkRecipe recipe;
    TkParams ignored;
    TkTrackConfig config = track_settings(track);
    if (!tk_resolve_step(&config, locks, &ignored, &recipe))
        return false;
    *draft = (TkNotesDraft){.pattern = editing,
                            .edit_generation = edit_generation,
                            .recipe = recipe,
                            .track = track,
                            .step = step,
                            .open = true,
                            .step_scope = step_scope};
    return true;
}

void tk_notes_learn(TkNotesDraft *draft)
{
    if (!draft->open)
        return;
    draft->learn = true;
    draft->clear = false;
    draft->recipe.count = 0;
}

bool tk_notes_append(TkNotesDraft *draft, uint8_t pitch, uint8_t velocity)
{
    if (!draft->open || !draft->learn || pitch > 127 || !velocity || velocity > 127 ||
        draft->recipe.count == TK_NOTES)
        return false;
    if (!draft->recipe.count)
        draft->first_pitch = pitch;
    draft->recipe.notes[draft->recipe.count++] =
        (TkRecipeNote){(int8_t)(pitch - draft->first_pitch), velocity};
    return true;
}

static bool notes_current(const TkNotesDraft *draft)
{
    return draft->open && draft->edit_generation == edit_generation && tk_trig_ready(draft->track);
}

bool tk_notes_commit(TkNotesDraft *draft)
{
    if (!notes_current(draft) || (!draft->recipe.count && !draft->clear) ||
        !tk_valid_recipe(&draft->recipe))
        return false;
    enum TkChord chord = draft->recipe.count ? TK_CHORD_USER : TK_CHORD_PLAY;
    TkPattern *pattern = edit_for_write();
    if (!pattern)
        return false;
    if (draft->step_scope) {
        const TkStepLocks *prev = find_step(editing, draft->track, draft->step);
        TkStepLocks next = prev ? *prev : (TkStepLocks){0};
        next.user = draft->recipe;
        next.mask |= TK_RECIPE_OVERRIDE;
        if (!tk_set_lock(&next, TK_CTL_CHORD, chord) ||
            !store_step(pattern, draft->track, draft->step, &next))
            return false;
        if (!editing->tracks[draft->track].override && tracks[draft->track].backend.inherit) {
            TkTrackConfig config = track_settings(draft->track);
            config.override = true;
            apply_track_settings(draft->track, &config);
        } else {
            edit_dirty();
        }
    } else {
        TkTrackConfig config = track_settings(draft->track);
        config.user = draft->recipe;
        config.params.chord = chord;
        config.override = true;
        if (!apply_track_settings(draft->track, &config))
            return false;
    }
    draft->open = false;
    return true;
}

bool tk_notes_play_commit(TkNotesDraft *draft, const TkSeed *expected, const TkSeed *edited)
{
    if (!draft->step_scope || !notes_current(draft) || !tk_seed_valid(edited) ||
        edited->change_count || edited->length_ticks)
        return false;
    TkStepAttachment attachment;
    tk_pattern_step_attachment(editing, draft->track, draft->step, &attachment);
    const TkSeed *current = attachment.seed.count ? &attachment.seed : NULL;
    if (!!current != !!expected)
        return false;
    if (current) {
        if (current->count != expected->count || current->change_count)
            return false;
        for (unsigned i = 0; i < current->count; ++i) {
            TkSeedNote a = current->notes[i], b = expected->notes[i];
            if (a.pitch != b.pitch || a.velocity != b.velocity || a.delay_us != b.delay_us ||
                a.gate_ticks != b.gate_ticks)
                return false;
        }
    }
    if (!tk_set_lock(&attachment.locks, TK_CTL_CHORD, TK_CHORD_PLAY))
        return false;
    attachment.locks.mask &= (uint16_t)~TK_RECIPE_OVERRIDE;
    attachment.seed = *edited;
    TkPattern *pattern = edit_for_write();
    if (!pattern || !tk_pattern_set_attachment(pattern, draft->track, draft->step, &attachment))
        return false;
    edit_dirty();
    draft->open = false;
    return true;
}

static const TkSeed *notes_timeline(const TkNotesDraft *draft)
{
    if (!draft->step_scope || !notes_current(draft))
        return NULL;
    const TkSeed *seed = tk_pattern_seed(editing, draft->track, draft->step);
    const TkStepLocks *locks = find_step(editing, draft->track, draft->step);
    uint16_t needed = TK_RECIPE_OVERRIDE | (1u << TK_CTL_CHORD);
    if (!seed || !seed->change_count || !locks || (locks->mask & needed) != needed ||
        locks->values[TK_CTL_CHORD] != TK_CHORD_USER)
        return NULL;
    return seed;
}

bool tk_notes_timeline_read(const TkNotesDraft *draft, TkSeed *seed)
{
    const TkSeed *recorded = notes_timeline(draft);
    if (!recorded)
        return false;
    if (seed)
        *seed = *recorded;
    return true;
}

bool tk_notes_timeline_commit(TkNotesDraft *draft, const TkSeed *expected, const TkSeed *edited)
{
    const TkSeed *current = notes_timeline(draft);
    if (!current || current->change_count != expected->change_count ||
        !tk_bytes_equal(current->revoice.changes, expected->revoice.changes,
                        current->change_count * sizeof current->revoice.changes[0]) ||
        current->notes[0].pitch != expected->notes[0].pitch ||
        current->notes[0].velocity != expected->notes[0].velocity ||
        current->notes[0].gate_ticks != expected->notes[0].gate_ticks ||
        edited->change_count > TK_MAX_VOICING_CHANGES || !draft->recipe.count ||
        !tk_valid_recipe(&draft->recipe))
        return false;
    TkStepAttachment attachment = {.locks = *find_step(editing, draft->track, draft->step),
                                   .seed = *current};
    attachment.locks.user = draft->recipe;
    attachment.seed.change_count = edited->change_count;
    memcpy(attachment.seed.revoice.changes, edited->revoice.changes,
           edited->change_count * sizeof edited->revoice.changes[0]);
    TkPattern *pattern = edit_for_write();
    if (!pattern || !tk_seed_valid(&attachment.seed) ||
        !tk_pattern_set_attachment(pattern, draft->track, draft->step, &attachment))
        return false;
    edit_dirty();
    draft->open = false;
    return true;
}

static uint8_t audition_track = TK_TRACKS;

static void release_audition(void)
{
    if (preview_us) {
        preview_us = 0;
        tk_service_clear_source(preview_track, TK_PANEL, PREVIEW_CHANNEL);
    }
    if (audition_track < TK_TRACKS) {
        TkTrack *t = &tracks[audition_track];
        if (!playing && t->backend.output && !t->sequence_pattern)
            tk_stop_seed(&t->sequence);
    }
    audition_track = TK_TRACKS;
}

void tk_notes_stop_audition(void)
{
    listen.length = 0;
    release_audition();
}

static bool audition(const TkNotesDraft *draft, const TkRecipe *recipe, const TkSeedNote *root,
                     const TkParams *settings)
{
    if (!notes_current(draft) || playing || !recipe->count || !tk_valid_recipe(recipe))
        return false;
    uint8_t track = draft->track;
    TkTrack *t = &tracks[track];
    if (!available(track) || t->live.key_count || t->sequence_pattern)
        return false;
    uint16_t bpm = tk_valid_tempo(tempo) ? tempo : 120u * 120u;
    TkSeed seed = {.count = 1,
                   .length_ticks = listen.length               ? 0
                                   : settings && settings->arp ? 2u * TK_TICKS_PER_QUARTER
                                                               : 900u * bpm,
                   .notes = {{.pitch = root->pitch, .velocity = root->velocity}}};
    if (!tk_seed_valid(&seed))
        return false;
    release_audition();
    TkParams params = settings ? *settings : tk_defaults();
    params.chord = TK_CHORD_USER;
    params.poly = true;
    TkRecipe preview = *recipe;
    uint16_t pinned = 0;
    if (t->backend.prepare_seed &&
        !t->backend.prepare_seed(track, &params, &preview, &seed, true, &pinned))
        return false;
    params.chord = TK_CHORD_USER;
    params.poly = true;
    params.arp = settings && settings->arp;
    params.strum_ms = settings ? settings->strum_ms : 0;
    tk_tick(&t->sequence, 0, bpm);
    if (!tk_configure(&t->sequence, &params, &preview) || !tk_seed(&t->sequence, &seed))
        return false;
    audition_track = track;
    return true;
}

bool tk_notes_audition(const TkNotesDraft *draft, const TkRecipe *recipe, const TkSeedNote *root)
{
    if (listen.length)
        tk_notes_stop_audition();
    return audition(draft, recipe, root, NULL);
}

static bool sound_chord(uint8_t track, uint8_t pitch, const TkPatternChord *chord)
{
    if (!tk_trig_ready(track))
        return false;
    TkTrackConfig config = track_settings(track);
    if (tk_chord_follows(config.params.chord) && config.params.chord != TK_CHORD_PROG_SCALE)
        pitch = follow_pitch(&config.params, pitch);
    TkRecipe recipe = progression_recipe(chord, config.params.voicing, &pitch);
    if (playing) {
        /* Leave the sequencer's seed and any physically held keys alone. */
        tk_notes_stop_audition();
        for (uint8_t i = 0; i < recipe.count; ++i) {
            int note = pitch + recipe.notes[i].interval;
            if (note >= 0 && note <= 127 &&
                press_live(track, TK_PANEL, PREVIEW_CHANNEL, i, (uint8_t)note, 100, false, -1,
                           true)) {
                preview_track = track;
                preview_us = 450000;
            }
        }
        return preview_us != 0;
    }
    TkNotesDraft draft = {.track = track, .edit_generation = edit_generation, .open = true};
    TkSeedNote note = {.pitch = pitch, .velocity = 100};
    return audition(&draft, &recipe, &note, &config.params);
}

/* Hold through empty steps. After a late tick only the newest change is
 * audible, even when the poll crossed several closely spaced changes. */
static const TkPatternChord *listen_change(uint8_t first)
{
    const TkPatternChord *chord = tk_pattern_chord_at(editing, listen.step);
    if (listen.draft.voicing.count && listen.draft.step <= listen.step &&
        (!chord || listen.draft.step >= chord->step))
        chord = &listen.draft;
    return chord && chord->step >= first ? chord : NULL;
}

static bool listen_sound(uint8_t pitch, const TkPatternChord *chord)
{
    if (!chord)
        return true;
    if (!sound_chord(listen.track, pitch, chord)) {
        tk_notes_stop_audition();
        return false;
    }
    TkTrack *t = &tracks[listen.track];
    if (t->sequence.params.arp)
        tk_tick(&t->sequence, 0, tempo);
    return true;
}

static void listen_restore(void)
{
    release_audition();
    listen_sound(listen.pitch, listen_change(0));
}

static void listen_tick(TkTrack *t, uint32_t elapsed_us)
{
    /* Stop the old seed before dispatching any ARP or strum due on the
     * boundary. The incoming chord starts on the advanced sequence clock. */
    const TkPatternChord *change = NULL;
    if (t->live.clock >= listen.next) {
        uint8_t first = listen.step + 1u;
        do {
            if (++listen.step == listen.length) {
                if (!listen.loop) {
                    tk_notes_stop_audition();
                    break;
                }
                first = listen.step = 0;
            }
            listen.next += listen.ticks;
        } while (t->live.clock >= listen.next);
        if (listen.length) {
            change = listen_change(first);
            if (change || !first) /* A leading rest must silence the previous pass. */
                release_audition();
        }
    }
    tk_tick(&t->sequence, elapsed_us, tempo);
    if (change)
        listen_sound(listen.pitch, change);
}

bool tk_trig_progression_audition(uint8_t track, uint8_t pitch, const TkPatternChord *chord)
{
    if (!(track & TK_AUDITION_SEQUENCE)) {
        if (listen.length && listen.loop && track == listen.track)
            return chord && listen_sound(pitch, chord);
        if (listen.length)
            tk_notes_stop_audition();
        return chord && sound_chord(track, pitch, chord);
    }
    bool loop = (track & TK_AUDITION_LOOP) != 0;
    track &= ~(TK_AUDITION_SEQUENCE | TK_AUDITION_LOOP);
    if (playing || !tk_trig_ready(track) || !available(track) || tracks[track].live.key_count ||
        tracks[track].sequence_pattern)
        return false;
    int length = tk_trig_progression_edit(TK_PROG_LENGTH, 0, 0);
    unsigned ticks = TK_TICKS_PER_QUARTER / 4u;
#ifdef __m68k__
    ticks = tk_progression_step_ticks(editing_address);
#endif
    if (!ticks || length <= 0 || length > TK_STEPS)
        return false;
    if (loop || (chord && (chord->step >= length || !chord->voicing.count)))
        chord = NULL;
    if (!loop && !chord && !tk_pattern_chord_at(editing, (uint8_t)(length - 1)))
        return false;
    tk_notes_stop_audition();
    listen.track = track;
    listen.pitch = pitch;
    listen.loop = loop;
    listen.length = (uint8_t)length;
    listen.step = 0;
    listen.draft = chord ? *chord : (TkPatternChord){0};
    listen.ticks = ticks;
    listen.next = tracks[track].live.clock + ticks;
    return listen_sound(listen.pitch, listen_change(0));
}
