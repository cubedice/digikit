"""CANOPY FOLD through direct and protected SHARC callbacks."""

import hashlib
import struct

import numpy as np
import pytest
from test_canopy_sync import waveform_sync
from test_canopy_v2 import canopy as canopy
from test_canopy_v2 import canopy_object as canopy_object
from test_canopy_v2 import (
    fm_controls,
    make_canopy,
    native_amp,
    note,
    voices,
    wavetable_fm_controls,
    wt_bits,
    wt_float,
)

from tools.patchkit import pk_sharc

pytestmark = pytest.mark.integration

SOURCES = ("sync", "fm", "wavetable")
FOLD_WORD = 28
BIAS_WORD = 29
PROCESS_LIMIT = 90_000

# Raw PCM and instance state from db844b343 with all three existing sources,
# before adding FOLD. Test inputs deliberately exercise a real onset and a
# steal with both shared tails and the independent arp slot active.
BASELINE = {
    "sync": (
        "d4052a513281c47c696bb18834992e83097fa2fd1d90fb7183d0edaa7daec23c",
        "6d738d4d6c3fcf95f983eb40bdea05a20a88ff58386631440f8c0d66cfaed648",
    ),
    "fm": (
        "55775a5cc3c06524ec62979230c1f2bd2e9477de845cfe0577b635e9163c34a0",
        "4f261acd0426d6506a86d731bc06aff7a0aec659ddf8804c815026835adae286",
    ),
    "wavetable": (
        "a488c3dff945d058668045ce1458686fe58c9213f9fa6c8db82f69f20ffdb6fd",
        "dc5d25f76306954f8e2a4fad3306b95eab52c9fa2e8091e9490fda2ab4ccc033",
    ),
}


# Full drive with zero offsets: three rounded stages and the per-voice DC
# blocker, whose estimate is part of each note's history in the state.
WET_BASELINE = {
    "sync": (
        "e0e04386126152d67e33633a8000ba1afcfdadf85069c192596b7cc3af5dccb3",
        "daea9aa097872913e9af0fc3f1829a0ca8a48160ec234aa5e8140f7049b72798",
    ),
    "fm": (
        "79cb7562d696292ff1a5b78a8841e905f5485942a7b50b33cf75309d64e7428c",
        "4ca16b8404f0f769b1946e8c5f9584847427e32c5e6360ce4f6368aae8a9c77e",
    ),
    "wavetable": (
        "ab61f26524613a818d6f8ae613c98748c9d32a2db03f38f76c7c2468560c07b0",
        "1ceb3e924b59256dea4e28d51cc70d51568bbd780c19d79361d95d6b5e617367",
    ),
}


def cpsb_fold(controls, amount, biases=(0, 0, 0)):
    bank = controls.copy()
    bank[0] = (bank[0] & ~255) | 11
    bank[FOLD_WORD] = (bank[FOLD_WORD] & 0xFFFF0000) | amount
    bank[BIAS_WORD] = (bank[BIAS_WORD] & 0xFFFF0000) | sum(
        (bias & 31) << (5 * stage) for stage, bias in enumerate(biases)
    )
    return bank


def stress_bank(source, amount, biases):
    if source == "sync":
        controls = waveform_sync(
            103,
            mix=64,
            source=1,
            carrier=3,
            source_pw=17,
            carrier_pw=81,
            carrier_tune=648,
            window=127,
            env=25,
        )
    elif source == "fm":
        controls = fm_controls(
            algorithm=3,
            feedback=100,
            depth=127,
            mix=64,
            env=200,
            velocity=200,
            wheel=200,
        )
    else:
        controls = wavetable_fm_controls(
            fm_depth=100,
            ratio=15,
            fm_env=200,
            fm_wheel=200,
            table=0,
            position=345,
            depth=0,
            rate=1000,
            shape=2,
            env=100,
            wheel=100,
            mix=64,
        )
    # Three downward arp octaves, reverse order, drift and expression stress
    # the existing sort, timbre and ownership paths alongside FOLD.
    controls[3] = 127
    controls[10] = 4
    controls[11] = 0
    for index, value in ((19, 127), (23, 4), (24, 0)):
        controls[index] = (controls[index] & 0xFFFF0000) | value
    return cpsb_fold(controls, amount, biases)


def steal_trace(canopy, source, amount, biases=(0, 0, 0)):
    initial = stress_bank(source, amount, biases)
    amp = native_amp(attack=1 / 31, sustain=1, release=0.9991)
    notes = [note(i + 1, 48 + 3 * i, 127) for i in range(4)]
    expression = [[3, 0, 0, 1, 127, 0], [4, 0, 0, 0, 16383, 0]]
    settled = canopy(
        notes + expression,
        controls=initial,
        native=amp,
        post_amp=True,
        blocks=12,
        capture=True,
    )
    # Move all three offsets on the same budgeted block as the eight new notes.
    changed = cpsb_fold(initial, amount, tuple(-bias for bias in biases))
    if source != "sync":
        # Change WT table or FM graph on the busy block so FOLD competes
        # with two interpolated timbres rather than an idle oscillator.
        index = 4 if source == "wavetable" else 0
        changed[16] = (changed[16] & 0xFFFF) | (index << 16)
    busy = canopy(
        [note(i + 5, 50 + 3 * i, 127) for i in range(8)],
        controls=changed,
        native=amp,
        post_amp=True,
        state_edits={146: 89999},
    )
    tail = canopy(controls=changed, native=amp, post_amp=True)
    assert settled["regs"]["R0"] == 0x200B0000 + 12 * 32 * 4
    assert busy["regs"]["R0"] == tail["regs"]["R0"] == 0
    assert len(voices(busy)) == 4
    assert all(busy["state"][slot] for slot in (32, 40, 136))
    return settled, busy, tail


def digest_trace(trace):
    pcm = hashlib.sha256()
    state = hashlib.sha256()
    for result in trace:
        for key in ("out", "audio", "common_amp"):
            words = result.get(key, ())
            pcm.update(struct.pack(f"<{len(words)}I", *words))
        words = result["state"]
        state.update(struct.pack(f"<{len(words)}I", *words))
    return pcm.hexdigest(), state.hexdigest()


@pytest.mark.parametrize("source", SOURCES)
def test_fold_zero_preserves_the_prior_pcm_and_state(canopy_object, source):
    assert (
        digest_trace(steal_trace(make_canopy(canopy_object), source, 0))
        == BASELINE[source]
    )
    parked = steal_trace(make_canopy(canopy_object), source, 0, (-15, 15, -15))
    assert digest_trace(parked)[0] == BASELINE[source][0]


@pytest.mark.parametrize("source", SOURCES)
def test_zero_bias_preserves_existing_fold_pcm_and_state(canopy, source):
    assert digest_trace(steal_trace(canopy, source, 127)) == WET_BASELINE[source]


def stationary_bank(source, amount, biases=(0, 0, 0)):
    if source == "sync":
        controls = waveform_sync(0)
    elif source == "fm":
        controls = fm_controls(depth=0)
    else:
        controls = wavetable_fm_controls(table=0, position=0, fm_depth=0)
    return cpsb_fold(controls, amount, biases)


@pytest.mark.parametrize("amount", [0, 1, 31, 32, 63, 64, 95, 96, 127])
def test_fold_updates_detail_without_changing_fast_flags(canopy, amount):
    controls = stationary_bank("wavetable", amount)
    edits = {0: 5, 1: 96}
    fast = canopy([note(1, 60)], track=10, controls=controls, edits=edits)["status"]
    assert fast[0] == 1
    flags = fast[2]
    assert flags & ~(0x7F << 16) == 10  # Track 11 with no unrelated status flags.
    assert ((flags >> 16) & 15).bit_count() == (flags >> 20) & 7 == 1

    # CPSB detail fragment 2 begins at value 12, the FOLD parameter.
    detail = canopy(
        track=10, controls=controls, edits=edits, state_edits={188: 2 * 8 + 4}
    )["status"]
    assert detail[0] == 1 and detail[5] == 0x50B02
    assert detail[7] == amount


def stationary_capture(canopy, source, amount, pitch, state, biases=(0, 0, 0)):
    result = canopy(
        [note(1, pitch, 127)],
        controls=stationary_bank(source, amount, biases),
        native=native_amp(attack=1, decay=1, sustain=1),
        post_amp=True,
        blocks=512,
        capture=True,
        state=state,
        # The wavetable path already warmed up for this stationary note.
        state_edits={232: wt_bits(1.0)} if source == "wavetable" else None,
    )
    assert result["regs"]["R0"] == 0x200B0000 + 512 * 32 * 4
    assert set(voices(result)) == {1}
    audio = np.array([wt_float(word) for word in result["audio"][-12000:]])
    assert np.isfinite(audio).all()
    assert 0.005 < np.sqrt(np.mean(audio**2)) < 0.3
    assert np.max(np.abs(audio)) < 1
    return audio


def spectrum(audio, pitch):
    # Every tested pitch is an A. Its multiples land exactly on DFT bins
    # for 12000 samples at 48 kHz. A Hann-windowed +/-2-bin neighborhood
    # contains each harmonic, even after the taper changes its level.
    spacing = 110 * 2 ** ((pitch - 69) / 12)
    power = np.abs(np.fft.rfft(audio * np.hanning(audio.size))) ** 2
    bins = np.arange(power.size)
    return power / power.sum(), spacing, bins


@pytest.mark.parametrize("source", SOURCES)
def test_fold_adds_even_and_upper_harmonics(canopy, source):
    pitch = 57
    dry = stationary_capture(canopy, source, 0, pitch, 0x20050000)
    wet = stationary_capture(canopy, source, 127, pitch, 0x20054000)
    before, spacing, bins = spectrum(dry, pitch)
    after, _, _ = spectrum(wet, pitch)
    harmonics = np.asarray(
        [np.abs(bins - frequency) <= 2 for frequency in spacing * np.arange(1, 25)]
    )
    dry_harmonics = harmonics @ before
    wet_harmonics = harmonics @ after
    delta = np.abs(wet_harmonics[:8] - dry_harmonics[:8]).sum()
    assert delta > 0.03, (source, delta)
    # The serial stages add bite at the top of the sweep while keeping
    # most of the power in the first eight harmonics of the note.
    assert wet_harmonics[:8].sum() > 0.60
    assert wet_harmonics[8:].sum() > 0.09
    # First-stage bias adds even harmonics without a large DC component.
    assert wet_harmonics[1:8:2].sum() > 0.02
    assert abs(wet.mean()) < 0.15 * np.sqrt(np.mean(wet**2))


@pytest.mark.parametrize("source", SOURCES)
def test_each_fold_stage_bias_changes_the_oscillator_independently(
    canopy_object, source
):
    pitch = 57
    state = 0x20050000
    audio = [stationary_capture(make_canopy(canopy_object), source, 127, pitch, state)]
    for stage in range(3):
        for bias in (15, -15):
            offsets = tuple(bias if i == stage else 0 for i in range(3))
            wave = stationary_capture(
                make_canopy(canopy_object), source, 127, pitch, state, offsets
            )
            assert all(np.std(wave - other) > 0.001 for other in audio), (
                source,
                stage,
                bias,
            )
            audio.append(wave)


@pytest.mark.parametrize("source", SOURCES)
def test_bias_change_slews_through_one_block(canopy_object, source):
    before = stationary_bank(source, 127, (15, -15, 15))
    target = stationary_bank(source, 127, (-15, 15, -15))
    amp = native_amp(attack=1, decay=1, sustain=1)
    wave_ready = {232: wt_bits(1.0)} if source == "wavetable" else None

    def capture(controls, state_edits=None):
        canopy = make_canopy(canopy_object)
        canopy(
            [note(1, 57)],
            controls=before,
            native=amp,
            post_amp=True,
            blocks=16,
            state_edits=wave_ready,
        )
        blocks = []
        for edits in (state_edits, None):
            result = canopy(
                controls=controls, native=amp, post_amp=True, state_edits=edits
            )
            assert result["regs"]["R0"] == 0
            blocks.append(np.array([wt_float(word) for word in result["out"]]))
        return blocks

    stationary, _ = capture(before)
    moving, moving_next = capture(target)
    # Skip the transition with the previous bias already at the target.
    immediate, immediate_next = capture(target, {125: target[BIAS_WORD] & 0x7FFF})
    assert np.linalg.norm((moving - stationary)[:4]) < 0.5 * np.linalg.norm(
        (immediate - stationary)[:4]
    )
    # The ramp reaches the target on the block's last sample. FM's halfband
    # still holds the ramp's steeper folds there and settles a few samples
    # into the next block. After that only the DC blocker's estimate, which
    # followed a slightly different wave through the ramp, tells them apart.
    if source != "fm":
        assert abs(moving[-1] - immediate[-1]) < 0.005
    assert abs(moving_next[-1] - immediate_next[-1]) < 0.005


@pytest.mark.parametrize("source", SOURCES)
def test_fold_high_note_keeps_nonharmonic_energy_bounded(canopy, source):
    pitch = 93
    folded = stationary_capture(canopy, source, 127, pitch, 0x20050000)
    power, spacing, bins = spectrum(folded, pitch)
    residual = power[np.abs(bins - np.round(bins / spacing) * spacing) > 2].sum()
    # The established Sync ceiling (-24 dB) is also a maximum for an
    # enabled Fold stage. This is a stationary nonharmonic residual
    # measurement, not a blanket alias-free claim.
    assert residual < 10 ** (-24 / 10), (source, 10 * np.log10(residual))


def nonharmonic_db(audio, pitch):
    # Power more than four bins from every harmonic, relative to the total.
    # The 4-term Blackman-Harris window keeps each harmonic, on a bin or
    # between bins, inside +/-4 bins with sidelobes near -92 dB, so what is
    # left is aliasing rather than leakage from the strong low harmonics.
    spacing = 110 * 2 ** ((pitch - 69) / 12)
    phase = 2 * np.pi * np.arange(audio.size) / (audio.size - 1)
    window = (
        0.35875
        - 0.48829 * np.cos(phase)
        + 0.14128 * np.cos(2 * phase)
        - 0.01168 * np.cos(3 * phase)
    )
    power = np.abs(np.fft.rfft(audio * window)) ** 2
    bins = np.arange(power.size)
    far = np.abs(bins - np.round(bins / spacing) * spacing) > 4
    return 10 * np.log10(power[far].sum() / power.sum())


ALIAS_CEILING_DB = {"sync": -29, "fm": -40, "wavetable": -39}


@pytest.mark.parametrize("pitch", [76, 81])
@pytest.mark.parametrize("source", SOURCES)
def test_fold_aliasing_stays_under_the_source_ceiling(canopy, source, pitch):
    # E5 and A5 at full drive fold harmonics past Nyquist before the taper
    # cuts in. Each ceiling is about 3 dB above the worst of the two notes
    # for its source; a hard-cornered second stage exceeds most of them.
    # FOLD 0 leaves these notes 30 dB or more below the ceilings.
    folded = stationary_capture(canopy, source, 127, pitch, 0x20050000)
    level = nonharmonic_db(folded, pitch)
    assert level < ALIAS_CEILING_DB[source], (source, pitch, level)


@pytest.mark.parametrize("amount", [32, 127])
@pytest.mark.parametrize("source", SOURCES)
def test_fold_offsets_leave_no_dc(canopy_object, source, amount):
    # Offsets of one sign push every stage the same way and leave the folded
    # wave well off center. Each voice's 10 Hz DC blocker removes that.
    for biases in ((15, -15, 15), (-15, -15, -15)):
        audio = stationary_capture(
            make_canopy(canopy_object), source, amount, 57, 0x20050000, biases
        )
        rms = np.sqrt(np.mean(audio**2))
        assert abs(audio.mean()) < 0.01 * rms, (source, amount, biases)


@pytest.mark.parametrize("source", SOURCES)
def test_fold_keeps_eight_onsets_and_seven_groups_under_budget(canopy_object, source):
    _, original, _ = steal_trace(make_canopy(canopy_object), source, 0)
    _, busy, tail = steal_trace(make_canopy(canopy_object), source, 127, (-15, 15, -15))
    assert busy["out"] != original["out"]
    peak = max(busy["instructions"], tail["instructions"])
    assert peak <= PROCESS_LIMIT, (source, peak)
    for block in (busy, tail):
        audio = np.array([wt_float(word) for word in block["out"]])
        assert np.isfinite(audio).all() and 0.001 < np.max(np.abs(audio)) < 1
    print("CANOPY FOLD eight-onset/seven-group instructions", source, peak)


def test_fold_outside_the_control_range_is_atomic(canopy):
    controls = stationary_bank("sync", 127)
    accepted = canopy([note(1, 69)], controls=controls)
    assert accepted["regs"]["R0"] == 0
    rejected = canopy([note(2, 72)], controls=cpsb_fold(controls, 128))
    assert rejected["regs"]["R0"] == 0xFFFFFFFF
    assert rejected["state"] == accepted["state"]


FOLD_KAPPA = 0.0125 / 0.29
FOLD_BUFFER = 0x20041000
FOLD_DC_WORD = 0x20042000
FOLD_DC_STEP = 0.041887902  # 2*pi*10 Hz / 1500 blocks per second
FOLD_CASES = [
    pytest.param(
        dict(samples=64, stride=1, start=1.0, end=0.8, bandwidth=0.004, slew=True),
        (-0.23, 0.23, -0.23),
        (0.23, -0.23, 0.23),
        0.1,
        True,
        id="double-rate-slew",
    ),
    pytest.param(
        dict(samples=32, stride=8, start=0.15, end=0.25, bandwidth=0.004, slew=False),
        (0.23, 0.23, 0.23),
        (0.23, 0.23, 0.23),
        -0.05,
        True,
        id="dry-wet-mix",
    ),
    pytest.param(
        dict(samples=32, stride=8, start=0.5, end=0.5, bandwidth=0.03, slew=True),
        (0.23, -0.23, 0.23),
        (-0.23, 0.23, -0.23),
        0.2,
        True,
        id="tapered-slew",
    ),
    pytest.param(
        dict(samples=32, stride=8, start=0.6, end=0.6, bandwidth=0.004, slew=False),
        (0.11, 0.05, -0.14),
        (0.11, 0.05, -0.14),
        0.3,
        False,
        id="no-history",
    ),
    pytest.param(
        dict(samples=32, stride=8, start=0.6, end=0.6, bandwidth=0.05, slew=False),
        (0.0, 0.0, 0.0),
        (0.0, 0.0, 0.0),
        0.3,
        True,
        id="bypassed",
    ),
]


def fold_reference(dry, block, rows, dc, step):
    """Float model of _cp_fold_block: the output and the new DC estimate."""
    depth = 1.25 - 28 * block["bandwidth"]
    if depth <= 0:
        return dry.copy(), dc
    depth = 4 * min(depth, 1.0)
    rise = (block["end"] - block["start"]) * depth / dry.size

    def reflect(u):
        return 2 * min(max(u, -1.0), 1.0) - u

    out = np.empty(dry.size)
    for n, (sample, (b1, b2, b3)) in enumerate(zip(dry, rows, strict=True)):
        drive = block["start"] * depth + (n + 1) * rise
        gain = 0.5 + 0.1175 * drive
        mix = min(drive, 1.0)
        clipped = min(max(sample, -1.25), 1.25)
        r = reflect((1 + 0.29 * drive) * clipped + 0.0125 * drive + b1)
        r = reflect(gain * r * (3 - r * r) + b2)
        r = reflect(gain * r * (3 - r * r) + b3)
        wet = 0.5 * mix * r * (3 - r * r) - dc
        out[n] = (1 - mix) * sample + wet
        dc += step * wet
    return out, dc


@pytest.mark.parametrize("canopy_object", [False], indirect=True)
@pytest.mark.parametrize("block, old, new, dc, history", FOLD_CASES)
def test_fold_block_matches_the_float_model(
    canopy_object, block, old, new, dc, history
):
    linked, _, initial, _, symbols, _ = canopy_object
    samples, stride = block["samples"], block["stride"]
    dry = np.random.default_rng(1).normal(0, 0.6, samples).clip(-1.4, 1.4)
    dry = dry.astype(np.float32).astype(float)

    def word(name):
        return symbols[name] // 4

    # The voice's samples sit stride words apart between two guard words.
    base = FOLD_BUFFER // 4
    dm = dict(initial)
    dm.update({base + i: 0 for i in range(samples * stride)})
    dm.update({base + i * stride: wt_bits(x) for i, x in enumerate(dry)})
    dm[base - 1] = dm[base + samples * stride] = 0xDEADBEEF
    dm[word("_cp_fold_start")] = wt_bits(block["start"])
    dm[word("_cp_fold_end")] = wt_bits(block["end"])
    dm[word("_cp_fold_slew")] = int(block["slew"])
    # Both tables hold the first stage's bias less kappa. The prepared ramp
    # has 64 rows from the old biases to the new ones; 1x uses every other row.
    old, new = np.array(old), np.array(new)
    ramp = [old + (r + 1) * (new - old) / 64 for r in range(64)]
    lift = np.array([FOLD_KAPPA, 0.0, 0.0])
    for k in range(3):
        dm[word("_cp_fold_bias") + k] = wt_bits(new[k] - lift[k])
        for r, row in enumerate(ramp):
            dm[word("_cp_fold_bias_ramp") + 3 * r + k] = wt_bits(row[k] - lift[k])
    if not block["slew"]:
        rows = [new] * samples
    else:
        rows = ramp if samples == 64 else ramp[1::2]
    dm[FOLD_DC_WORD // 4] = wt_bits(dc)
    dm[word("_cp_fold_dc")] = FOLD_DC_WORD if history else 0

    result = pk_sharc.run_call(
        linked,
        "_cp_fold_block",
        regs={
            "R0": wt_bits(block["bandwidth"]),
            "R1": samples,
            "R2": wt_bits(1 / samples),
            "I1": FOLD_BUFFER,
            "M4": stride,
            "M0": 0x55,
            "M5": 0,
            "M6": 1,
            "L0": 0,
            "L1": 0,
            "L2": 0,
            "MODE1": 0x1011800,
        },
        dm_words=dm,
        reads={
            "buffer": (base - 1, samples * stride + 2),
            "dc": (FOLD_DC_WORD // 4, 1),
            "pointer": (word("_cp_fold_dc"), 1),
            "spare": (word("_cp_fold_dc_none"), 1),
        },
        read_regs=("M0",),
        max_steps=20000,
    )
    assert result["halt"]["reason"] == "breakpoint", result["halt"]
    buffer = result["buffer"]
    assert buffer[0] == buffer[-1] == 0xDEADBEEF
    # The other voices' interleaved samples stay untouched.
    assert all(buffer[1 + i] == 0 for i in range(samples * stride) if i % stride)
    if history:
        want, settled = fold_reference(dry, block, rows, dc, FOLD_DC_STEP / samples)
    else:
        # The kernel folds against its spare zero word and leaves this one alone.
        want, _ = fold_reference(dry, block, rows, 0.0, 0.0)
        settled = dc
    got = np.array([wt_float(buffer[1 + i * stride]) for i in range(samples)])
    assert np.max(np.abs(got - want)) < 1e-4
    assert abs(wt_float(result["dc"][0]) - settled) < 1e-5
    # Every call consumes the pointer. Without a history the spare word stays zero.
    assert result["pointer"] == [0] and result["spare"] == [0]
    assert result["regs"]["M0"] == 0x55
