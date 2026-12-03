#include "track-native.h"
#include "track-memory.h"
#include "track-pool.h"

extern void tk_runtime_midi_busy(void) __attribute__((weak));

/* NOTE_HELD: an owner's note whose key is up while hidden voices of its track still sound; its stock note-off waits for them. */
enum NoteState { NOTE_FREE, NOTE_PENDING, NOTE_SOUNDING, NOTE_RELEASE, NOTE_HELD };
enum { UNITS_PER_BYTE = 1500, AUTO_WAIT_BLOCKS = 120 };

typedef struct {
    uint32_t token, order;
    uint32_t shape; /* the chord the destination's voice plays as copies (tk_pool_link_chord) */
    uint8_t pitch, velocity, state, channel, destination, ports, kind;
    uint8_t hidden; /* 1 .. TK_COPIES: the note plays on that hidden voice of its destination */
    bool midi, native_seed, seed_direct, independent_chord;
    uint16_t queued_at;
} NativeNote;

/* Include one extra slot for a new note submitted before the preceding
 * note-off is drained. Offs update an existing slot and need no queue space.
 */
typedef NativeNote NativeTrack[TK_NOTES + 1];
#ifdef __m68k__
extern void *tk_fw_alloc(uint32_t size);
static NativeTrack *notes;

bool tk_native_init(void)
{
    if (notes)
        return true;
    NativeTrack *memory = tk_fw_alloc(sizeof(*memory) * TK_TRACKS);
    if (!memory)
        return false;
    memset(memory, 0, sizeof(*memory) * TK_TRACKS);
    notes = memory;
    return true;
}
#else
static NativeTrack notes[TK_TRACKS];
#endif
static uint32_t serial;
/* Index dispatchable notes by track and slot. */
typedef struct {
    uint32_t slots[TK_TRACKS];
    uint16_t tracks;
} Dispatch;
static Dispatch pending, releasing;
static uint32_t midi_sounding[16][4];
static uint16_t active_helpers;
static uint16_t audio_waiting;
static uint8_t audio_pending[TK_TRACKS];
/* Hidden voices (finding 375): how many a track has, which are taken (bit h), their note serials, and whether the owner's own note was
 * faded (its gate word closed) for them. */
static uint8_t hidden_capacity[TK_TRACKS], hidden_used[TK_TRACKS];
static uint8_t hidden_serial[TK_TRACKS][TK_COPIES + 1];
static bool owner_faded[TK_TRACKS], build_owner_parked[TK_TRACKS];
/* The hidden voice each track took last: the next one starts after it, so a key reuses the voice released longest ago and seldom cuts a
 * release still fading in the DSP. */
static uint8_t hidden_last[TK_TRACKS];
/* Generated audio bypasses the stock audition counter. Report dispatch
 * ownership independently so it can be compared with the stock route.
 */
volatile uint32_t tk_native_audio_active;
static const uint8_t audio_binding = TK_NATIVE_AUDIO;
static const uint8_t midi_binding = TK_NATIVE_MIDI;
static const uint8_t relay_binding = TK_NATIVE_RELAY;
extern uint32_t dkrt_blocks(void);

/* Pay for a release at onset. USB uses four framing bytes per message.
 * The DIN limit leaves 425 bytes per second for stock clock and controllers. */
static uint32_t budget_at;
static uint32_t usb_budget = 256u * UNITS_PER_BYTE;
static uint32_t din_budget = 48u * UNITS_PER_BYTE;

static void replenish_midi(void)
{
    uint32_t now = dkrt_blocks();
    uint32_t elapsed = now - budget_at;
    budget_at = now;
    if (elapsed > 1500)
        elapsed = 1500;
    usb_budget += elapsed * TK_MIDI_USB_BYTES_PER_S;
    din_budget += elapsed * TK_MIDI_DIN_BYTES_PER_S;
    if (usb_budget > 256u * UNITS_PER_BYTE)
        usb_budget = 256u * UNITS_PER_BYTE;
    if (din_budget > 48u * UNITS_PER_BYTE)
        din_budget = 48u * UNITS_PER_BYTE;
}

static bool midi_room(uint8_t ports)
{
    return (!(ports & TK_MIDI_OUT_USB) || usb_budget >= TK_MIDI_USB_PAIR_BYTES * UNITS_PER_BYTE) &&
           (!(ports & TK_MIDI_OUT_DIN) || din_budget >= TK_MIDI_DIN_PAIR_BYTES * UNITS_PER_BYTE);
}

uint16_t tk_native_audio_waiting(void)
{
    return audio_waiting;
}

uint8_t tk_native_audio_pending(uint8_t owner)
{
    return owner < TK_TRACKS ? audio_pending[owner] : 0;
}

/* The 20 low bits of a shape word: the copies in bits 18-19, the intervals (6 bits, signed) in 12-17, 6-11 and 0-5. */
static uint32_t shape_of(const TkNoteEvent *event)
{
    uint8_t copies = event->copies <= TK_COPIES ? event->copies : TK_COPIES;
    uint32_t shape = (uint32_t)copies << 18;
    for (uint8_t i = 0; i < copies; ++i)
        shape |= ((uint32_t)event->intervals[i] & 63u) << (12u - 6u * i);
    return shape;
}

void tk_native_set_hidden(uint8_t track, uint8_t voices)
{
    if (track < TK_TRACKS)
        hidden_capacity[track] = voices <= TK_COPIES ? voices : TK_COPIES;
}

/* The parked voice keeps its envelope running for the hidden notes. PLAY needs a smaller
 * voice limit for stealing, while BUILD must keep its common pitches and can request a helper. */
uint8_t tk_native_voices(uint8_t track, uint8_t limit)
{
    return track < TK_TRACKS && owner_faded[track] && !build_owner_parked[track] && limit > 1
               ? (uint8_t)(limit - 1u)
               : limit;
}

uint8_t tk_native_pending_hidden(uint8_t track)
{
    if (track >= TK_TRACKS || !hidden_capacity[track])
        return 0;
    const NativeNote *first = NULL, *owner = NULL;
    uint8_t pending = 0;
    for (unsigned i = 0; i <= TK_NOTES; ++i) {
        const NativeNote *note = &notes[track][i];
        if (note->state == NOTE_PENDING) {
            if (!first || note->order < first->order)
                first = note;
            pending += note->independent_chord;
        } else if ((note->state == NOTE_SOUNDING || note->state == NOTE_HELD) &&
                   note->destination == track && !note->hidden) {
            owner = note;
        }
    }
    if (!pending || (owner && (owner->shape >> 18)))
        return 0;
    if (!owner) {
        if (!first->independent_chord || (tk_native_audio_active & (1u << track)))
            return 0;
        --pending; /* The first note uses the stock voice. */
    }

    uint8_t slots = 0;
    for (uint8_t h = 1; h <= hidden_capacity[track]; ++h)
        slots += !(hidden_used[track] & (1u << h));
    return pending < slots ? pending : slots;
}

/* The 18 low bits of a hidden-voice word: the gate in bit 17, the serial in 14-16, the pitch in 7-13, the velocity in 0-6. */
static uint32_t hidden_bits(bool gate, uint8_t serial, uint8_t pitch, uint8_t velocity)
{
    return (gate ? UINT32_C(1) << 17 : 0) | (uint32_t)(serial & 7u) << 14 |
           (uint32_t)(pitch & 127u) << 7 | (velocity & 127u);
}

static Dispatch *dispatch_for(uint8_t state)
{
    return state == NOTE_PENDING ? &pending : state == NOTE_RELEASE ? &releasing : NULL;
}

static void set_state(uint8_t track, NativeNote *note, uint8_t state)
{
    uint32_t slot = UINT32_C(1) << (note - notes[track]);
    uint16_t owner = (uint16_t)(1u << track);
    Dispatch *old = dispatch_for(note->state), *next = dispatch_for(state);
    if (old) {
        old->slots[track] &= ~slot;
        if (!old->slots[track])
            old->tracks &= (uint16_t)~owner;
    }
    if (next) {
        next->slots[track] |= slot;
        next->tracks |= owner;
    }
    if (note->midi) {
        uint32_t bit = UINT32_C(1) << (note->pitch % 32u);
        if (note->state == NOTE_SOUNDING)
            midi_sounding[note->channel][note->pitch / 32u] &= ~bit;
        if (state == NOTE_SOUNDING)
            midi_sounding[note->channel][note->pitch / 32u] |= bit;
    }
    if (state == NOTE_FREE)
        *note = (NativeNote){0};
    else
        note->state = state;
}

static void finish_start(uint8_t owner, const NativeNote *note)
{
    if (!note->midi && --audio_pending[owner] == 0)
        audio_waiting &= (uint16_t)~(1u << owner);
}

bool tk_native_event(void *context, uint8_t track, const TkNoteEvent *event)
{
    if (!context || track >= TK_TRACKS || !event->token || event->pitch > 127)
        return false;
    uint8_t kind = *(const uint8_t *)context;
    bool midi = kind == TK_NATIVE_MIDI;
    NativeNote *empty = NULL;
    unsigned active = 0;
    for (unsigned i = 0; i <= TK_NOTES; ++i) {
        NativeNote *entry = &notes[track][i];
        if (entry->state == NOTE_FREE) {
            empty = entry;
            continue;
        }
        if (entry->token == event->token) {
            if (event->on)
                return false;
            if (entry->state == NOTE_PENDING) {
                finish_start(track, entry);
                set_state(track, entry, NOTE_FREE);
            } else if (entry->state == NOTE_SOUNDING) {
                set_state(track, entry, NOTE_RELEASE);
            }
            return true;
        }
        if (entry->state != NOTE_RELEASE &&
            !(entry->state == NOTE_HELD && entry->independent_chord && event->independent_chord))
            ++active;
    }
    if (!event->on)
        return true;
    unsigned limit = midi ? TK_NOTES : 1;
    if (kind == TK_NATIVE_AUDIO || (kind == TK_NATIVE_RELAY && tk_pool_fw_relay_ready()))
        limit = tk_pool_fw_limit(track);
    if (kind == TK_NATIVE_AUDIO)
        limit += hidden_capacity[track];
    if (tk_pool_fw_reserved(track) || !empty || active >= limit || !event->velocity ||
        event->velocity > 127)
        return false;
    bool native_seed = !midi && (event->token & 0x80000000u) && tk_sequence_audio(track);
    *empty = (NativeNote){.token = event->token,
                          .order = ++serial,
                          .shape = kind == TK_NATIVE_AUDIO ? shape_of(event) : 0,
                          .pitch = event->pitch,
                          .velocity = event->velocity,
                          .destination = track,
                          .kind = kind,
                          .midi = midi,
                          .native_seed = native_seed,
                          .seed_direct = native_seed && event->lane == TK_DIRECT,
                          .independent_chord = kind == TK_NATIVE_AUDIO && event->independent_chord,
                          .queued_at = midi ? 0 : (uint16_t)dkrt_blocks()};
    if (!midi) {
        ++audio_pending[track];
        audio_waiting |= (uint16_t)(1u << track);
    }
    set_state(track, empty, NOTE_PENDING);
    return true;
}

static bool seed_waiting(uint8_t track)
{
    if (!tk_pool_fw_waiting_helpers(track))
        return false;
    uint16_t now = (uint16_t)dkrt_blocks();
    for (unsigned i = 0; i <= TK_NOTES; ++i) {
        const NativeNote *entry = &notes[track][i];
        if (entry->state == NOTE_PENDING && entry->seed_direct && entry->kind == TK_NATIVE_AUDIO &&
            (uint16_t)(now - entry->queued_at) < AUTO_WAIT_BLOCKS)
            return true;
    }
    return false;
}

void tk_native_backend(bool midi, TkTrackBackend *out)
{
    *out = (TkTrackBackend){
        .output = tk_native_event,
        .context = (void *)(midi ? &midi_binding : &audio_binding),
        .voices = midi ? TK_NOTES : 1,
        .seed_waiting = midi ? NULL : seed_waiting,
    };
}

void tk_native_relay_backend(TkTrackBackend *out)
{
    *out =
        (TkTrackBackend){.output = tk_native_event, .context = (void *)&relay_binding, .voices = 1};
}

bool tk_native_idle(uint8_t track)
{
    if (track >= TK_TRACKS)
        return false;
    for (unsigned i = 0; i <= TK_NOTES; ++i)
        if (notes[track][i].state != NOTE_FREE)
            return false;
    return true;
}

bool tk_native_sounding(uint8_t track, uint32_t token)
{
    if (track >= TK_TRACKS || !token)
        return false;
    for (unsigned i = 0; i <= TK_NOTES; ++i)
        if (notes[track][i].token == token)
            return notes[track][i].state == NOTE_SOUNDING;
    return false;
}

static NativeNote *oldest(const Dispatch *dispatch, uint8_t *owner, uint16_t skipped)
{
    uint32_t tracks_left = dispatch->tracks & (uint16_t)~skipped;
    NativeNote *first = NULL;
    while (tracks_left) {
        unsigned track = (unsigned)__builtin_ctz(tracks_left);
        tracks_left &= tracks_left - 1u;
        uint32_t slots_left = dispatch->slots[track];
        while (slots_left) {
            unsigned slot = (unsigned)__builtin_ctz(slots_left);
            slots_left &= slots_left - 1u;
            NativeNote *entry = &notes[track][slot];
            if (!first || serial - entry->order > serial - first->order) {
                first = entry;
                *owner = (uint8_t)track;
            }
        }
    }
    return first;
}

static bool midi_collision(const NativeNote *entry, uint8_t channel)
{
    /* A native shared channel/pitch has one track owner. */
    return (midi_sounding[channel][entry->pitch / 32u] & (UINT32_C(1) << (entry->pitch % 32u))) !=
           0;
}

static bool send(uint8_t track, const NativeNote *entry, uint8_t velocity)
{
    if (entry->destination != track)
        return tk_native_try_helper_send(track, entry->destination, entry->pitch, velocity,
                                         entry->native_seed ? tk_sequence_audio(track) : NULL);
    if (entry->native_seed)
        return tk_native_try_seed_send(track, entry->pitch, velocity, tk_sequence_audio(track));
    bool sent = entry->midi ? tk_native_try_midi_send(track, entry->pitch, velocity, entry->ports)
                            : tk_native_try_send(track, false, entry->pitch, velocity);
    if (!sent && entry->midi && tk_runtime_midi_busy)
        tk_runtime_midi_busy();
    return sent;
}

static void retire_unassigned(void)
{
    if (!active_helpers)
        return;
    for (uint8_t track = 0; track < TK_TRACKS; ++track) {
        uint16_t assigned = tk_pool_fw_helpers(track);
        for (unsigned i = 0; i <= TK_NOTES; ++i) {
            NativeNote *note = &notes[track][i];
            if (note->state == NOTE_SOUNDING && note->destination != track &&
                !(assigned & (1u << note->destination))) {
                set_state(track, note, NOTE_RELEASE);
            }
        }
    }
}

/* A hidden voice of the owner (finding 375) for a pitch no track of its group can take: while the owner's own voice sounds a note without
 * copies, a note without copies plays on a free hidden voice instead of a helper track. The hidden voice copies the owner's voice record and
 * plays under its amp envelope, so without the owner's own note it would be silent. */
static bool take_hidden(uint8_t owner, NativeNote *note)
{
    if (note->kind != TK_NATIVE_AUDIO || (note->shape >> 18) || !hidden_capacity[owner])
        return false;
    bool sounds = false;
    for (unsigned i = 0; i <= TK_NOTES; ++i) {
        const NativeNote *own = &notes[owner][i];
        if ((own->state == NOTE_SOUNDING || own->state == NOTE_HELD) && own->destination == owner &&
            !own->hidden) {
            if (own->shape >> 18)
                return false; /* its records play the owner's chord */
            sounds = true;
        }
    }
    if (!sounds)
        return false;
    uint8_t capacity = hidden_capacity[owner];
    for (uint8_t k = 1; k <= capacity; ++k) {
        uint8_t h = (uint8_t)((hidden_last[owner] + k - 1u) % capacity + 1u);
        if (!(hidden_used[owner] & (1u << h))) {
            hidden_last[owner] = h;
            note->destination = owner;
            note->hidden = h;
            return true;
        }
    }
    return false;
}

static void open_owner_gate(uint8_t owner)
{
    if (owner_faded[owner]) {
        tk_pool_link_hidden(owner, 0, hidden_bits(true, 0, 0, 0));
        owner_faded[owner] = build_owner_parked[owner] = false;
    }
}

/* Reusing the parked native pitch lets its hidden notes keep the original envelope. */
static bool resume_build_owner(uint8_t track, NativeNote *note)
{
    if (!note->independent_chord || !build_owner_parked[track] || tk_pool_fw_reserved(track))
        return false;
    for (unsigned i = 0; i <= TK_NOTES; ++i) {
        NativeNote *held = &notes[track][i];
        if (held->state == NOTE_HELD && held->pitch == note->pitch &&
            held->velocity == note->velocity) {
            set_state(track, held, NOTE_FREE);
            open_owner_gate(track);
            finish_start(track, note);
            set_state(track, note, NOTE_SOUNDING);
            return true;
        }
    }
    return false;
}

/* With no hidden voice left the owner's held note gets its stock note-off, and the owner's gate opens again: the DSP keeps fading the
 * released note and plays the owner's next note-on from any source (a key, a trig of the sequencer) at full level. */
static void release_held(uint8_t owner)
{
    if (hidden_used[owner])
        return;
    for (unsigned i = 0; i <= TK_NOTES; ++i)
        if (notes[owner][i].state == NOTE_HELD)
            set_state(owner, &notes[owner][i], NOTE_RELEASE);
    open_owner_gate(owner);
}

static bool choose_audio_destination(uint8_t owner, NativeNote *note, bool automatic, bool expired)
{
    if (tk_pool_fw_reserved(owner))
        return false;
    uint16_t group = (uint16_t)((1u << owner) | tk_pool_fw_helpers(owner));
    uint16_t active = group & tk_native_audio_active;
    /* A stock owner can play alone when helper setup times out. An extra
     * pitch is too late to add, and RELAY needs a mapped head on every start.
     */
    if (automatic && expired && (active || note->kind != TK_NATIVE_AUDIO))
        return active && take_hidden(owner, note);
    if (!active) {
        /* The first note installs the resolved Sound and locks on the owner
         * before subsequent notes inherit that track's live controls. */
        note->destination = owner;
        return !automatic || expired || tk_pool_fw_start_ready(owner, owner);
    }
    if (automatic && note->independent_chord && take_hidden(owner, note))
        return true;
    uint16_t available = group & ~active;
    if (automatic)
        for (uint8_t track = 0; track < TK_TRACKS; ++track)
            if ((available & (1u << track)) && !tk_pool_fw_start_ready(owner, track))
                available &= (uint16_t)~(1u << track);
    if (!available)
        return take_hidden(owner, note);
    uint16_t quiet = available & tk_pool_fw_quiet();
    uint16_t preferred = quiet ? quiet : available;
    if (preferred & (1u << owner)) {
        note->destination = owner;
        return true;
    }
    for (uint8_t track = 0; track < TK_TRACKS; ++track)
        if (preferred & (1u << track)) {
            note->destination = track;
            return true;
        }
    return false;
}

void tk_native_drain(void)
{
    retire_unassigned();
    replenish_midi();
    uint16_t skipped = 0;
    /* The stock audition mailbox owns 16 backing records. Dispatch a bounded
     * batch and yield the task to its consumers. Releases win over new notes.
     */
    for (unsigned n = 0; n < 4 && (pending.tracks || releasing.tracks);) {
        uint8_t track = 0;
        NativeNote *entry = oldest(&releasing, &track, 0);
        if (entry && entry->hidden) {
            /* A hidden voice's key is up: its gate closes (the DSP fades it at the note's own velocity). */
            tk_pool_link_hidden(track, entry->hidden,
                                hidden_bits(false, hidden_serial[track][entry->hidden],
                                            entry->pitch, entry->velocity));
            hidden_used[track] &= (uint8_t)~(1u << entry->hidden);
            set_state(track, entry, NOTE_FREE);
            ++n;
            release_held(track);
            continue;
        }
        if (entry && !entry->midi && entry->destination == track && hidden_used[track]) {
            /* The owner's key is up while hidden voices sound: its sample fades, its stock note-off waits for them. */
            tk_pool_link_hidden(track, 0, 0);
            owner_faded[track] = true;
            build_owner_parked[track] = entry->independent_chord;
            set_state(track, entry, NOTE_HELD);
            ++n;
            continue;
        }
        if (entry) {
            if (!send(track, entry, 0))
                return;
            if (entry->kind == TK_NATIVE_AUDIO && (entry->shape >> 18))
                /* No copies at the destination's next note-on (a trig of its own plays one note); the copies of this one play their
                 * release at the same intervals. */
                tk_pool_link_chord(entry->destination, entry->shape & ~(UINT32_C(3) << 18));
            if (!entry->midi) {
                tk_native_audio_active &= ~(1u << entry->destination);
                active_helpers &= (uint16_t)~(1u << entry->destination);
                tk_pool_fw_note_edge(entry->destination);
            }
            set_state(track, entry, NOTE_FREE);
            ++n;
            continue;
        }
        entry = oldest(&pending, &track, skipped);
        if (!entry)
            return;
        int kind = tk_native_kind(track);
        bool pooled =
            kind == TK_NATIVE_AUDIO || (kind == TK_NATIVE_RELAY && tk_pool_fw_relay_ready());
        if (kind == entry->kind && resume_build_owner(track, entry)) {
            ++n;
            continue;
        }
        bool automatic = pooled && tk_pool_fw_automatic(track);
        bool expired = (uint16_t)(budget_at - entry->queued_at) >= AUTO_WAIT_BLOCKS;
        if (kind != entry->kind ||
            (pooled && !choose_audio_destination(track, entry, automatic, expired))) {
            if (kind == entry->kind && automatic && !expired) {
                /* Later starts on the same track wait behind its oldest. */
                skipped |= (uint16_t)(1u << track);
                continue;
            }
            finish_start(track, entry);
            set_state(track, entry, NOTE_FREE);
            ++n;
            continue;
        }
        if (entry->midi) {
            int channel = tk_native_channel(track);
            uint8_t ports = tk_native_midi_ports();
            bool busy = ports && !midi_room(ports);
            if (!ports || busy || channel < 0 || channel > 15 ||
                midi_collision(entry, (uint8_t)channel)) {
                if (busy && tk_runtime_midi_busy)
                    tk_runtime_midi_busy();
                finish_start(track, entry);
                set_state(track, entry, NOTE_FREE);
                ++n;
                continue;
            }
            entry->channel = (uint8_t)channel;
            entry->ports = ports;
        }
        if (entry->hidden) {
            /* A hidden voice: no stock note, its word starts it (a new serial with the gate open). */
            uint8_t h = entry->hidden;
            hidden_used[track] |= (uint8_t)(1u << h);
            hidden_serial[track][h] = (uint8_t)((hidden_serial[track][h] + 1u) & 7u);
            tk_pool_link_hidden(
                track, h,
                hidden_bits(true, hidden_serial[track][h], entry->pitch, entry->velocity));
            finish_start(track, entry);
            set_state(track, entry, NOTE_SOUNDING);
            ++n;
            continue;
        }
        /* The destination's chord is queued ahead of the note (a note without copies clears it). The frame word may reach the DSP after
         * the note-on; the DSP then takes the copies late. */
        if (entry->kind == TK_NATIVE_AUDIO)
            tk_pool_link_chord(entry->destination, entry->shape);
        if (entry->kind == TK_NATIVE_AUDIO)
            open_owner_gate(entry->destination);
        if (!send(track, entry, entry->velocity))
            return;
        if (entry->midi) {
            if (entry->ports & TK_MIDI_OUT_USB)
                usb_budget -= TK_MIDI_USB_PAIR_BYTES * UNITS_PER_BYTE;
            if (entry->ports & TK_MIDI_OUT_DIN)
                din_budget -= TK_MIDI_DIN_PAIR_BYTES * UNITS_PER_BYTE;
        } else {
            tk_native_audio_active |= 1u << entry->destination;
            if (entry->destination != track)
                active_helpers |= (uint16_t)(1u << entry->destination);
            tk_pool_fw_note_edge(entry->destination);
        }
        finish_start(track, entry);
        set_state(track, entry, NOTE_SOUNDING);
        ++n;
    }
}
