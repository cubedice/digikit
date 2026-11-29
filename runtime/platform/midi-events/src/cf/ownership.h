/* Internal CF contract. No firmware addresses or DSP pointers in the ledger.
 * Caller serializes MIDI, configuration and consumer access under one critical
 * section. Runtime routing stays disabled until the V2 consumer is ready. */
#ifndef DK_MIDI_OWNERSHIP_H
#define DK_MIDI_OWNERSHIP_H
#include <stdint.h>

#define MI_PANEL 2u
#define MI_ROUTES 33u /* USB/DIN channels, then the local panel (channel zero). */
#define MI_KEYS 128u
#define MI_EVENTS 128u
#define MI_TRACKS 16u
#define MI_NONE 255u
#define MI_NOTE_ON 1u
#define MI_NOTE_OFF 2u
#define MI_CC 3u
#define MI_BEND 4u
/* Mapper-only phrase commit; never accepted from physical MIDI. */
#define MI_COMMIT 5u
#define MI_LOCKS 5u
/* Recorded chord intervals are consumed by the CF mapper. */
#define MI_LOCK_MAPPER_FIRST 53u
#define MI_LOCK_MAPPER_LAST 55u
#define MI_SOURCE_VALUES 17u
/* Sound presets carry the effective wave followed by DRIFT, ATK, REL and MIX
 * (3 + 4 x 7 bits). The top bit distinguishes a Sound from a WAVE-only bank. */
#define MI_SOUND_VALID UINT32_C(0x80000000)
/* Sound snapshots use the spare high tune bit for the fourth WAVE bit. */
#define MI_SOUND_SYNC_TUNE UINT16_C(0x8000)
static inline uint32_t mi_sound_wave(uint32_t controls, uint16_t tune)
{
    return (controls & 7u) | ((tune & MI_SOUND_SYNC_TUNE) >> 12);
}

typedef struct {
    uint32_t epoch, sequence, token, generation;
    uint8_t kind, port, channel, track, note, value;
    /* Private sequencer snapshot retained with the source note until ACK.
     * Other events always have lock_valid=0. Pairs are id:6/value:10. */
    uint8_t lock_valid, lock_count;
    uint16_t locks[MI_LOCKS];
    uint8_t source_valid, shared_lanes, glide_ticket;
    uint16_t source[MI_SOURCE_VALUES];
    uint16_t sound_tune;
    uint32_t sound_controls;
} MiEvent;
typedef struct {
    uint32_t token, generation, identity;
    uint8_t used, port, channel, note, track, tombstone;
} MiKey;
typedef struct {
    uint32_t generation;
    uint8_t track, enabled, sequencer, quarantined;
} MiRoute;
typedef struct {
    MiRoute routes[MI_ROUTES];
    MiKey keys[MI_KEYS];
    MiEvent events[MI_EVENTS];
    uint32_t head, count, next_token, next_sequence;
    uint32_t reset_mask, overruns, epoch, generations[MI_TRACKS];
    /* Tracks whose instrument accepts local panel keys (route 32 mirrors the
     * lowest one). Each panel key carries its own track. */
    uint32_t panel_mask;
    /* One-shot instance slot hint (slot + 1) for the next reset of a track,
     * cleared by its ACK. Zero leaves the DSP's existing binding. */
    uint8_t reset_slot[MI_TRACKS];
} MiLedger;

/* Volatile byte copy keeps freestanding CF code independent of libc helpers. */
static inline void mi_event_copy(MiEvent *to, const MiEvent *from)
{
    volatile uint8_t *d = (volatile uint8_t *)to;
    const volatile uint8_t *s = (const volatile uint8_t *)from;
    for (uint32_t i = 0; i < sizeof(*to); ++i)
        d[i] = s[i];
}
void mi_init(MiLedger *m);
/* Disable/reset the old track before publishing a route. Returns -1 for invalid
 * input, -2 while quarantined. Caller must obtain DSP reset ACK before enabling
 * the new generation. track=MI_NONE removes a route. */
int mi_route(MiLedger *m, uint32_t port, uint32_t channel, uint32_t track, uint32_t generation,
             int sequencer);
/* Invalidate an instance, retaining FIFO tombstones. Disables its routes and
 * requests a priority reset, independent of ordinary ring capacity. */
void mi_reset_track(MiLedger *m, uint32_t track);
/* Reset a track and bind DSP instance slot `slot` (0-based) to it. */
void mi_reset_bind(MiLedger *m, uint32_t track, uint32_t slot);
/* A controller of a track the track keyboard plays: MI_CC (CC1 or CC121) or MI_BEND (`note` the LSB, `value` the MSB), on the
 * route of its notes (USB channel 1, shared-notes.h) in the track's generation; no route or key takes part. 0 when it does not fit. */
int mi_track_control(MiLedger *m, uint32_t track, uint32_t kind, uint32_t note, uint32_t value);
int mi_reset_ack(MiLedger *m, uint32_t epoch, uint32_t track, uint32_t generation);
/* Explicit panic/recovery with physical keys released; no automatic recovery
 * from lost ownership. Reset ACK and a subsequent route call are still needed. */
void mi_recover(MiLedger *m);
/* Session boundary with keys possibly held: retain tokens/tombstones and route
 * quarantine, discard queued events, and require reset ACKs in a fresh epoch. */
int mi_session_begin(MiLedger *m);
/* Fully normalized channel messages only. 1 consumed, 0 stock fallthrough.
 * Unsupported controllers, system messages and malformed messages fall through. */
int mi_message(MiLedger *m, uint32_t port, const uint8_t *msg, uint32_t len);
/* Claim a matching prior note only, including a tombstone after a route handoff. */
int mi_release_known(MiLedger *m, uint8_t port, uint8_t channel, uint8_t note, uint8_t velocity);
/* Resolved local keys have an identity independent of pitch. Key-up releases
 * exactly the pitches captured at key-down, including across scale changes. */
int mi_panel_down(MiLedger *m, uint32_t key, uint32_t note, uint32_t velocity, uint32_t track);
void mi_panel_up(MiLedger *m, uint32_t key);
void mi_panel_cancel(MiLedger *m);
/* Sequencer trigs on a local-key track (panel_mask): one note per track, as
 * stock audio tracks are monophonic. A trig releases the track's previous
 * sequencer note first; panel cancel leaves sequencer notes sounding. */
#define MI_SEQ_KEY 0x100u
int mi_seq_trig(MiLedger *m, uint32_t track, uint32_t note, uint32_t velocity);
/* Attach an exact step snapshot to the just-enqueued sequencer note. Caller
 * holds the ledger lock. An empty snapshot explicitly clears previous locks. */
int mi_seq_attach_locks(MiLedger *m, uint32_t track, const uint16_t *locks, uint32_t count);
int mi_seq_attach_source(MiLedger *m, uint32_t track, const uint16_t source[MI_SOURCE_VALUES]);
void mi_seq_release(MiLedger *m, uint32_t track);
/* Peek leaves the ring intact for retransmission. ACK must match its exact head
 * sequence; a duplicate or stale ACK cannot consume a different message. */
int mi_peek(MiLedger *m, MiEvent *out);
int mi_ack(MiLedger *m, uint32_t epoch, uint32_t sequence);
#endif
