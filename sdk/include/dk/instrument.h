/* Experimental persistent instruments. Runtime packing requires the optional
 * DT2 1.17 single-instance V2 playback adapter. DK_PARAM/DK_PAGE are V1 records and
 * cannot be attached to this declaration yet. */
#ifndef DK_INSTRUMENT_H
#define DK_INSTRUMENT_H
#include <dk/shared/instrument.h>
#include <dk/page/page.h>

/* Optional input extension used by the single-instance playback adapter.
 * Descriptor/reset ABI remains V2. A process callback accepts version=3 and
 * size_bytes=80 only if it implements this extension; legacy version=2/72
 * inputs remain valid. The first 72 bytes retain their V2 meanings, including
 * event word 5 as a sample offset (currently zero).
 * movement: committed mapper phrase (low 31 bits, nonzero), generated chord
 * flag (bit 31), or zero for an unmapped/legacy event batch. It remains stable
 * on idle blocks and is replaced atomically with the associated event batch.
 * kind=5 is a metadata-only commit: owner/token/pitch/value/offset are zero.
 * pattern: opaque committed pattern identity. Use only when timing flags
 * report valid; stopped frames can retain the last committed identity.
 * These fields are borrowed, read-only values, not addresses to dereference. */
#define DK_INSTRUMENT_INPUT_V3 3u
#define DK_INSTRUMENT_INPUT_V3_BYTES 80u
typedef struct dk_instrument_in_v3 {
    dk_instrument_in base;
    uint32_t movement;
    uint32_t pattern;
} dk_instrument_in_v3;

/* V4 is present only with a valid version-1 transport phase capability.
 * Phase and the committed boundary deadline share a wrapping u32 domain of
 * 21600000 ticks per quarter note. Neither is an audio sample timestamp.
 * Transport generation changes invalidate prior phase comparisons. */
#define DK_INSTRUMENT_INPUT_V4 4u
#define DK_INSTRUMENT_INPUT_V4_BYTES 88u
typedef struct dk_instrument_in_v4 {
    dk_instrument_in_v3 base;
    uint32_t phase;
    uint32_t boundary_phase;
} dk_instrument_in_v4;

/* V5 is sent only to a descriptor opting into STATUS_OUTPUT. V2..V4 remain
 * valid inputs. It retains V4's layout, with zero timing fields when absent.
 * V5 timing flags retain valid/running in bits0/1 and add provider information:
 * bit8 coherent grid provider, bit9 phase provider, bit10 explicitly stopped.
 * A version2 clock provider additionally supplies bit11 selected-tempo valid
 * and bits16..31 tempo in 1/120 BPM (3600..36000). The tempo remains available
 * while explicitly stopped, allowing an instrument's held-key arpeggiator to
 * advance at the selected pattern/master BPM independently of transport.
 * Tempo availability does not make a running external clock healthy: phase
 * scheduling still requires low valid/running bits and its provider. A skipped
 * frame clears grid/phase/stopped capabilities but retains an authenticated
 * selected tempo. A rejected or missing frame clears all capabilities; tempo
 * consumers may retain their last accepted BPM independently of phase health.
 * These high bits are absent from V2..V4 inputs.
 * Bits12..14 are the adapter's load pressure, 0..7 (0: none). The adapter
 * raises it while the DSP block costs more than its budget and lowers it when
 * the load has stayed under it, the same value for every instance. A callback
 * may shed work in steps as the value rises (fewer release tails first, held
 * voices last), each step without a discontinuity in its output, and restore
 * it as the value falls. The bits are advisory and carry no timing meaning: a
 * callback that ignores them stays valid, and a test for "no provider" must
 * mask them. They are absent (zero) in V2..V4 inputs.
 * status is an adapter-owned, aligned L2 buffer of exactly 13 words: ready,
 * then twelve normalized UI payload words. The adapter clears ready before
 * every process call. A successful callback may fill all payload words then
 * publish ready=1 last. No pointer may escape the call. Negative/invalid process
 * results suppress publication. Neither ready nor payload acknowledges MIDI.
 * The adapter must provide disjoint input/output/event/control/state storage. */
#define DK_INSTRUMENT_STATUS_OUTPUT 1u
#define DK_INSTRUMENT_INPUT_V5 5u
#define DK_INSTRUMENT_INPUT_V5_BYTES 96u
#define DK_INSTRUMENT_STATUS_WORDS 13u
typedef struct dk_instrument_in_v5 {
    dk_instrument_in_v4 base;
    uint32_t *status;
    uint32_t status_words;
} dk_instrument_in_v5;

/* V6 is sent only to descriptors with STATUS_OUTPUT | NATIVE_AMP.
 * V2..V5 remain valid fallback inputs. A valid native AMP snapshot lets an
 * instrument apply the track's envelope per note; the adapter then bypasses
 * the shared carrier envelope for that successfully rendered block only.
 * All appended fields are scalars, with no firmware addresses or lifetime.
 * mode: 0 unavailable (use legacy/shared AMP), 1 AHD, 2 ADSR.
 * Attack is a positive per-sample increment. Decay/release are multipliers
 * in [0,1]; hold is a sample count or UINT32_MAX for gate-controlled hold.
 * AHD snapshots have sustain=0 and release_multiplier=decay_multiplier.
 * options bit0 reflects native amplitude restart; other bits/reserved are0.
 * A callback must validate the snapshot before using it. Native coefficients
 * may change between blocks, including during a sounding note. */
#define DK_INSTRUMENT_NATIVE_AMP 2u
#define DK_INSTRUMENT_INPUT_V6 6u
#define DK_INSTRUMENT_INPUT_V6_BYTES 128u
typedef struct dk_instrument_in_v6 {
    dk_instrument_in_v5 base;
    uint32_t amp_mode;
    float amp_attack_increment;
    uint32_t amp_hold_samples;
    float amp_decay_multiplier;
    float amp_sustain;
    float amp_release_multiplier;
    uint32_t amp_options;
    uint32_t reserved;
} dk_instrument_in_v6;

/* V7 requires STATUS_OUTPUT | NATIVE_AMP | POST_AMP.
 * V2..V6 remain valid fallback inputs. post_amp is an adapter-owned, aligned
 * L2 output buffer of exactly 32 per-sample common gains in [0,1]. The ordinary
 * mono output retains its per-note envelopes; these gains are not audio. The
 * adapter normalizes output/gain (zero gain produces zero), then applies the
 * gain in place of shared AMP at the original stock AMP position for the owned
 * stereo pair. Normalized audio must be finite with magnitude at most 8.
 * The gain buffer is disjoint from the input, ordinary output, status, events,
 * controls and instance state.
 * The adapter initializes every gain to NaN before each callback. The callback
 * must write all 32 finite gains, even when returning QUIET. The adapter uses
 * them only after a successful process result and complete validation. With an
 * unavailable native snapshot (mode=0), return legacy PCM and unity gains; the
 * adapter retains the shared AMP path without normalization or post-AMP gain.
 * The pointer is borrowed for this call only.
 * POST_AMP requires both STATUS_OUTPUT and NATIVE_AMP; supported descriptor
 * flags are exactly 0, 1, 3, 7, 15 and 31. */
#define DK_INSTRUMENT_POST_AMP 4u
#define DK_INSTRUMENT_INPUT_V7 7u
#define DK_INSTRUMENT_INPUT_V7_BYTES 136u
#define DK_INSTRUMENT_POST_AMP_SAMPLES 32u

typedef struct dk_instrument_in_v7 {
    dk_instrument_in_v6 base;
    float *post_amp;
    uint32_t post_amp_samples;
} dk_instrument_in_v7;

/* V8 adds the current native portamento delta in signed Q8 semitones, in
 * [-32768, 32767]. Add it to the played pitch independently of tune and bend.
 * Zero is neutral, including when the adapter has no native glide snapshot.
 * Requires all three V7 flags; V2..V7 remain valid fallback inputs. */
#define DK_INSTRUMENT_PORTAMENTO 8u
#define DK_INSTRUMENT_INPUT_V8 8u
#define DK_INSTRUMENT_INPUT_V8_BYTES 140u

typedef struct dk_instrument_in_v8 {
    dk_instrument_in_v7 base;
    int32_t portamento_delta;
} dk_instrument_in_v8;

/* V9 adds an exact live portamento gesture (1..255). Zero identifies the
 * ordinary sequencer lane. Event word5 carries the matching gesture for live
 * note-on events and is zero for legacy notes, note-offs and controllers.
 * Apply the V8 delta only to held notes that belong to the current gesture.
 * V2..V8 remain valid fallback inputs. */
#define DK_INSTRUMENT_PORTAMENTO_GESTURE 16u
#define DK_INSTRUMENT_INPUT_V9 9u
#define DK_INSTRUMENT_INPUT_V9_BYTES 144u
typedef struct dk_instrument_in_v9 {
    dk_instrument_in_v8 base;
    uint32_t portamento_gesture;
} dk_instrument_in_v9;

/* ID is a C identifier, unique among all instruments, machines and effects.
 * Required initializers: .name, .short_name, .reset, .process and .desc.
 * Callbacks and descriptor name SHARC+ symbols in this module, not CF pointers. */
#define DK_INSTRUMENT(ID, ...)                                                                     \
    DK_DESC_OVERRIDE_BEGIN                                                                         \
    static const dk_desc_instrument dk_desc_instrument_##ID DK_DESC = {                            \
        .kind = DK_DESC_INSTRUMENT, .size = sizeof(dk_desc_instrument), .id = #ID, __VA_ARGS__};   \
    DK_DESC_OVERRIDE_END
#endif
