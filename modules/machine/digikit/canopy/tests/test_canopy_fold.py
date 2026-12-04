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


# Full drive with the original three stages before the signed offsets.
WET_BASELINE = {
    "sync": (
        "f3f8bc02d93f47d79b568839b0d751e404b7e5b31f25168532245e731ea68383",
        "d8d162607ef493f29cd319be78ba17fb77c9398bd68dd3c9eb93e9e54181e14c",
    ),
    "fm": (
        "09db292f5b538da83e8988071e8ec84ab2bcebe351f1fb71f3e009d532813c55",
        "e1b9ece933f8937f400fcafd49cf0a5808adaf5fb1c053ec6bc2ded3bf5379cb",
    ),
    "wavetable": (
        "022474c7f10574412b6740f825cb7426b6f312f32d603accec4b2a2e9a906bd6",
        "ba2a6727c8f1e1ec8114c8709e42895bd14d8b5cf7a6ec170b2fd3176bd24e02",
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
        result = canopy(
            controls=controls, native=amp, post_amp=True, state_edits=state_edits
        )
        assert result["regs"]["R0"] == 0
        return np.array([wt_float(word) for word in result["out"]])

    stationary = capture(before)
    moving = capture(target)
    # Skip the transition with the previous bias already at the target.
    immediate = capture(target, {125: target[BIAS_WORD] & 0x7FFF})
    assert np.linalg.norm((moving - stationary)[:4]) < 0.5 * np.linalg.norm(
        (immediate - stationary)[:4]
    )
    # FM's existing halfband includes the just-finished ramp in its history.
    assert abs(moving[-1] - immediate[-1]) < 0.005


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
