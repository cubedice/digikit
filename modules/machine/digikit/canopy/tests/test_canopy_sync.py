"""Hard sync through CANOPY's direct and protected instrument callbacks."""

import numpy as np
import pytest
from test_canopy_v2 import canopy as canopy
from test_canopy_v2 import canopy_object as canopy_object
from test_canopy_v2 import (
    fm_controls,
    fm_histories,
    native_amp,
    note,
    voices,
    wavetable_fm_controls,
    wt_float,
)

pytestmark = pytest.mark.integration


def sync_controls(amount, *, mix=0, tune=0x4000):
    controls = wavetable_fm_controls(mix=mix)
    controls[0] = (controls[0] & 0xFFFF) | (tune << 16)
    controls[1] = 4
    controls[2] = amount
    controls[18] = (controls[18] & 0xFFFF0000) | amount
    controls[3] = 0
    controls[19] &= 0xFFFF0000
    return controls


def extended_sync(
    amount,
    *,
    shape=0,
    window=0,
    attack=0,
    decay=10,
    sustain=35,
    release=4,
    env=100,
    **kwargs,
):
    controls = sync_controls(amount, **kwargs)
    upper = {
        16: 0x0200 | shape,
        17: window,
        21: attack,
        22: decay,
        23: sustain,
        24: release,
        25: env,
    }
    for index, value in upper.items():
        controls[index] = (controls[index] & 0xFFFF) | (value << 16)
    return controls


def waveform_sync(
    amount,
    *,
    carrier=0,
    source=0,
    source_pw=50,
    carrier_pw=50,
    carrier_tune=0,
    **kwargs,
):
    controls = extended_sync(amount, shape=carrier, **kwargs)
    controls[16] |= 0x0100 << 16
    for index, value in (
        (18, source),
        (19, source_pw),
        (20, carrier_pw),
        (26, carrier_tune + 768),
    ):
        controls[index] = (controls[index] & 65535) | (value << 16)
    return controls


def waveform_capture(canopy, controls, *, pitch=69, token=1, state=0x20050000):
    result = canopy(
        [note(token, pitch, 127)],
        controls=controls,
        native=native_amp(attack=1, decay=1, sustain=1),
        post_amp=True,
        blocks=512,
        capture=True,
        state=state,
    )
    assert result["regs"]["R0"] < 0x80000000
    audio = np.array([wt_float(sample) for sample in result["audio"]])[-12000:]
    assert np.isfinite(audio).all()
    return audio


def partials(audio):
    power = np.abs(np.fft.rfft(audio * np.hanning(audio.size))) ** 2
    nominal = 110 * np.arange(1, 10)
    return np.array([power[i - 2 : i + 3].sum() for i in nominal])


@pytest.mark.parametrize("carrier", [0, 1])
def test_waveform_extension_retains_old_audio_for_neutral_waveforms(canopy, carrier):
    old = extended_sync(62, shape=carrier, window=62, mix=64)
    new = waveform_sync(
        62, carrier=carrier, source_pw=19, carrier_pw=81, window=62, mix=64
    )
    a = waveform_capture(canopy, old)
    b = waveform_capture(canopy, new, state=0x20054000)
    assert np.array_equal(a, b)


def test_sync_selects_two_source_edges_and_changes_duty(canopy):
    equal = waveform_capture(canopy, waveform_sync(0, source=1, source_pw=50))
    uneven = waveform_capture(
        canopy, waveform_sync(0, source=1, source_pw=31), state=0x20054000
    )
    p_equal, p_uneven = partials(equal), partials(uneven)
    assert p_equal[0] < p_equal[1] * 0.001
    assert p_uneven[0] > p_uneven[1] * 0.02


def test_sync_carrier_width_changes_harmonics_independently(canopy):
    equal = waveform_capture(canopy, waveform_sync(0, carrier=3, carrier_pw=50))
    uneven = waveform_capture(
        canopy, waveform_sync(0, carrier=3, carrier_pw=30), state=0x20054000
    )
    p_equal, p_uneven = partials(equal), partials(uneven)
    assert p_equal[1] < p_equal[0] * 0.001
    assert p_uneven[1] > p_uneven[0] * 0.10


def test_sync_saw_uses_distinct_carrier_and_octave_pitch(canopy):
    lower = waveform_capture(canopy, waveform_sync(0, carrier=2))
    upper = waveform_capture(
        canopy, waveform_sync(0, carrier=2, carrier_tune=768), state=0x20054000
    )
    p_lower, p_upper = partials(lower), partials(upper)
    assert p_lower[1] > p_lower[0] * 0.1  # saw's second partial
    assert p_upper[1] > p_upper[0] * 100
    assert p_upper[3] > p_upper[1] * 0.1


@pytest.mark.parametrize(
    "source_pw,carrier_pw,carrier_tune", [(5, 95, -768), (95, 5, 768)]
)
def test_sync_pwm_extremes_have_a_centered_audible_signal(
    canopy, source_pw, carrier_pw, carrier_tune
):
    controls = waveform_sync(
        29,
        source=1,
        carrier=3,
        source_pw=source_pw,
        carrier_pw=carrier_pw,
        carrier_tune=carrier_tune,
    )
    audio = waveform_capture(canopy, controls)
    assert 0.005 < np.std(audio) < 0.30
    assert abs(np.mean(audio)) < 0.015


@pytest.mark.parametrize("carrier", [2, 3])
def test_sync_edges_keep_aliases_below_coupled_audio_limit(canopy, carrier):
    audio = waveform_capture(
        canopy,
        waveform_sync(
            78, source=1, carrier=carrier, source_pw=23, carrier_pw=69, carrier_tune=360
        ),
    )
    power = np.abs(np.fft.rfft(audio * np.hanning(audio.size))) ** 2
    bins = np.arange(power.size)
    nonharmonic = np.abs(bins - (bins / 110).round() * 110) > 2
    assert np.std(audio) > 0.01
    assert power[nonharmonic].sum() / power.sum() < 10 ** (-24 / 10)


def test_sync_high_note_with_overlapping_correction_edges_stays_bounded(canopy):
    audio = waveform_capture(
        canopy,
        waveform_sync(
            127, source=1, carrier=3, source_pw=5, carrier_pw=95, carrier_tune=768
        ),
        pitch=127,
    )
    assert 0.005 < np.std(audio) < 0.30


@pytest.mark.parametrize(
    "index,value",
    [(16, 0x304), (18, 2), (19, 4), (19, 96), (20, 4), (20, 96), (26, 1537)],
)
def test_sync_waveform_bank_bounds_are_atomic(canopy, index, value):
    controls = waveform_sync(21, source=1, carrier=3)
    before = canopy([note(1, 69)], controls=controls)
    assert before["regs"]["R0"] == 0
    controls[index] = (controls[index] & 65535) | value << 16
    bad = canopy([note(2, 72)], controls=controls)
    assert bad["regs"]["R0"] == 0xFFFFFFFF
    assert bad["state"] == before["state"]


def capture(canopy, amount, *, pitch=69, tune=0x4000):
    result = canopy(
        [note(1, pitch, 127)],
        controls=sync_controls(amount, tune=tune),
        native=native_amp(attack=1, decay=1, sustain=1),
        post_amp=True,
        blocks=768,
        capture=True,
    )
    # The multi-block capture helper returns the advanced buffer cursor.
    assert result["regs"]["R0"] < 0x80000000
    assert result["state"][712] == 4
    audio = np.array([wt_float(sample) for sample in result["audio"]])
    assert np.isfinite(audio).all()
    assert 0.01 < np.sqrt(np.mean(audio[-12000:] ** 2)) < 0.5
    return audio[-12000:]


@pytest.mark.parametrize("amount", [0, 49, 103])
def test_sync_locks_the_spectrum_to_the_played_note(canopy, amount):
    # A4 lands exactly on bin 110 of a quarter-second FFT. Fractional
    # slave ratios must still produce partials at integer multiples of A4.
    audio = capture(canopy, amount)
    power = np.abs(np.fft.rfft(audio * np.hanning(audio.size))) ** 2
    bins = np.arange(power.size)
    distance = np.abs(bins - (bins / 110).round() * 110)
    fundamental = power[108:113].sum()
    upper = power[(bins > 112) & (distance <= 2)].sum()
    assert fundamental / power.sum() > 0.00001
    assert power[distance > 2].sum() / power.sum() < 10 ** (-24 / 10)
    if amount == 0:
        assert upper / fundamental < 0.003
    else:
        assert upper / fundamental > 0.10


def test_sync_reaches_eight_to_one_at_full_amount(canopy):
    audio = capture(canopy, 127)
    power = np.abs(np.fft.rfft(audio * np.hanning(audio.size))) ** 2
    assert np.argmax(power[1:]) + 1 == 880  # Eight times 440 Hz.


def test_sync_high_note_at_full_amount_stays_finite(canopy):
    capture(canopy, 127, pitch=127)


def test_sync_uses_native_tune(canopy):
    audio = capture(canopy, 0, tune=0x4C00)
    power = np.abs(np.fft.rfft(audio * np.hanning(audio.size))) ** 2
    assert np.argmax(power[1:]) + 1 == 220  # A4 + 12 semitones is 880 Hz.


@pytest.mark.parametrize("edit", [{0: 8 | (0x4000 << 16)}, {2: 128}, {18: 12}])
def test_sync_rejects_invalid_banks_before_applying_an_event(canopy, edit):
    controls = sync_controls(49)
    previous = canopy([note(1, 60)], controls=controls)
    assert previous["regs"]["R0"] == 0
    for offset, word in edit.items():
        controls[offset] = word
    result = canopy([note(2, 64)], controls=controls)
    assert result["regs"]["R0"] == 0xFFFFFFFF
    assert result["state"] == previous["state"]


@pytest.mark.parametrize(
    "family,pitch",
    [("legacy", 48), ("extended", 48), ("dual-pulse", 48), ("dual-pulse", 98)],
)
def test_sync_keeps_arp_and_tails_under_the_callback_budget(canopy, family, pitch):
    controls = {
        "legacy": sync_controls(103, mix=64),
        "extended": extended_sync(103, mix=64, shape=1, window=127, env=25),
        "dual-pulse": waveform_sync(
            103,
            mix=64,
            carrier=3,
            source=1,
            source_pw=17,
            carrier_pw=81,
            carrier_tune=648,
            window=127,
            env=25,
        ),
    }[family]
    amp = native_amp(attack=1 / 31, sustain=1, release=0.9991)
    initial = [note(i + 1, pitch + 3 * i, 127) for i in range(4)]
    canopy(initial, controls=controls, native=amp, post_amp=True, blocks=12)
    controls[2] = 65
    controls[18] = (controls[18] & 0xFFFF0000) | 65
    busy = canopy(
        [note(i + 5, pitch + 2 + 3 * i, 127) for i in range(8)],
        controls=controls,
        native=amp,
        post_amp=True,
        state_edits={146: 89999},
    )
    assert busy["regs"]["R0"] == 0
    assert len(voices(busy)) == 4
    assert busy["state"][32] and busy["state"][40] and busy["state"][136]
    assert busy["instructions"] <= 90_000
    assert np.isfinite([wt_float(sample) for sample in busy["out"]]).all()
    print("Hard sync seven-group callback instructions", busy["instructions"])


def test_sync_source_handoff_and_pressure_keep_held_notes(canopy):
    controls = sync_controls(49)
    fm = fm_controls(algorithm=3, depth=64)
    amp = native_amp(attack=1, decay=1, sustain=1, release=0.9991)
    notes = [note(i + 1, 48 + 3 * i, 127) for i in range(4)]
    r = canopy(notes, controls=fm, native=amp, post_amp=True, blocks=12)
    held = {token: row[:2] for token, row in voices(r).items()}
    for destination in (controls, fm, controls):
        r = canopy(controls=destination, native=amp, post_amp=True, blocks=12)
        assert r["state"][712] == destination[1]
        assert wt_float(r["state"][713]) == 1
        assert {token: row[:2] for token, row in voices(r).items()} == held
        assert any(r["out"])

    r = canopy(
        controls=controls, native=amp, post_amp=True, edits={12: 7 << 12}, blocks=4
    )
    assert set(voices(r)) == set(held)
    assert not any(r["out"])
    r = canopy(controls=controls, native=amp, post_amp=True, blocks=12)
    assert {token: row[:2] for token, row in voices(r).items()} == held
    assert any(r["out"])


def test_extended_neutral_sync_matches_legacy_pcm(canopy):
    amp = native_amp(attack=1, decay=1, sustain=1)
    legacy = sync_controls(62, mix=64)
    extended = extended_sync(62, mix=64)
    notes = [note(1, 55), note(2, 61), note(3, 72)]
    a = canopy(
        notes, controls=legacy, native=amp, post_amp=True, capture=True, blocks=48
    )
    b = canopy(
        notes,
        controls=extended,
        native=amp,
        post_amp=True,
        capture=True,
        blocks=48,
        state=0x20054000,
    )
    assert a["audio"] == b["audio"]
    assert a["state"][:200] == b["state"][:200]


@pytest.mark.parametrize(
    ("index", "value"),
    [
        (16, 514),
        (17, 128),
        (21, 128),
        (22, 128),
        (23, 101),
        (24, 128),
        (25, 201),
        (1, 2),
        (0, 10),
    ],
)
def test_extended_sync_rejects_invalid_controls_atomically(canopy, index, value):
    controls = extended_sync(49)
    before = canopy([note(1, 60)], controls=controls)
    assert before["regs"]["R0"] == 0
    if index == 0:
        controls[0] = (controls[0] & ~255) | value
    elif index == 1:
        controls[1] = value
    else:
        controls[index] = (controls[index] & 65535) | (value << 16)
    after = canopy([note(2, 64)], controls=controls)
    assert after["regs"]["R0"] == 0xFFFFFFFF
    assert after["state"] == before["state"]


def test_sync_ratio_adsr_is_per_note_and_independent_of_amp(canopy):
    amp = native_amp(attack=1, decay=1, sustain=1, release=0.99995)
    controls = extended_sync(58, env=180, decay=0, sustain=35, release=4)

    def render(events=(), blocks=1):
        return canopy(
            events, controls=controls, native=amp, post_amp=True, blocks=blocks
        )

    first = fm_histories(render([note(1, 60)], 10))[(1, 0)]
    second = fm_histories(render([note(2, 67)]))
    assert (
        0
        < wt_float(second[(2, 0)][5])
        < wt_float(first[5])
        < wt_float(second[(1, 0)][5])
        < 1
    )
    both = render(blocks=48)
    for token in (1, 2):
        timbre = fm_histories(both)[(token, 0)]
        assert timbre[6] == 2
        assert wt_float(timbre[5]) == pytest.approx(0.35)
    released = render([note(1, 60, off=True)], blocks=16)
    h = fm_histories(released)
    assert h[(1, 0)][6] == 3 and 0 < wt_float(h[(1, 0)][5]) < 0.35
    assert h[(2, 0)][5:7] == fm_histories(both)[(2, 0)][5:7]
    assert any(released["out"])


@pytest.mark.parametrize(("depth", "expected_ratio"), [(0, 1), (100, 4.5), (200, 8)])
def test_sync_ratio_envelope_shifts_partials_with_fixed_amp(
    canopy, depth, expected_ratio
):
    # A +-100% ratio envelope reaches either rail. The master remains A4.
    controls = extended_sync(64, env=depth, sustain=100)
    result = canopy(
        [note(1, 69, 127)],
        controls=controls,
        native=native_amp(attack=1, decay=1, sustain=1),
        post_amp=True,
        capture=True,
        blocks=512,
    )
    pcm = np.array([wt_float(word) for word in result["audio"][-12000:]])
    power = abs(np.fft.rfft(pcm * np.hanning(len(pcm)))) ** 2
    peak = np.argmax(power)
    assert int(expected_ratio) * 110 <= peak <= int(np.ceil(expected_ratio)) * 110


@pytest.mark.parametrize("pitch", [69, 127])
def test_sync_triangle_spectrum_and_high_note_taper(canopy, pitch):
    amp = native_amp(attack=1, decay=1, sustain=1)

    def record(state, **controls):
        r = canopy(
            [note(1, pitch, 127)],
            controls=extended_sync(0, **controls),
            state=state,
            native=amp,
            post_amp=True,
            blocks=192,
            capture=True,
        )
        return np.array([wt_float(v) for v in r["audio"][-4096:]])

    sine = record(0x20050000)
    tri = record(0x20054000, shape=1)
    if pitch == 127:  # the slave's third partial is above Nyquist
        np.testing.assert_array_equal(tri, sine)
        return
    # The rounded triangle preserves peaks and introduces a third harmonic.
    n = np.arange(tri.size)

    def component(signal, partial):
        return abs(
            np.sum(
                signal
                * np.hanning(signal.size)
                * np.exp(-2j * np.pi * n * 440 * partial / 48000)
            )
        )

    assert component(tri, 3) / component(tri, 1) == pytest.approx(1 / 9, abs=0.005)
    assert component(sine, 3) < component(sine, 1) * 0.001


def test_reset_window_attenuates_the_edges_and_preserves_the_center(canopy):
    amp = native_amp(attack=1, decay=1, sustain=1)
    # Opening the reset window only attenuates: it cannot introduce a DC bias
    # or change the master period. Record the same held note on both instances.
    w = canopy(
        [note(1, 69, 127)],
        controls=extended_sync(0, window=127),
        state=0x20050000,
        native=amp,
        post_amp=True,
        blocks=192,
        capture=True,
    )
    ref = canopy(
        [note(1, 69, 127)],
        controls=extended_sync(0),
        state=0x20054000,
        native=amp,
        post_amp=True,
        blocks=192,
        capture=True,
    )
    win = np.array([wt_float(v) for v in w["audio"][-4096:]])
    raw = np.array([wt_float(v) for v in ref["audio"][-4096:]])
    assert np.max(np.abs(win) - np.abs(raw)) < 1e-5
    mask = np.abs(raw) > np.max(np.abs(raw)) * 0.1
    fraction = win[mask] / raw[mask]
    assert np.percentile(fraction, 2) < 0.18
    assert np.percentile(fraction, 98) > 0.98
    assert abs(np.mean(win)) < 0.01 * np.max(np.abs(raw))


def test_sync_stolen_notes_release_from_their_own_env_level(canopy):
    controls = extended_sync(48, env=170, attack=0, decay=50)
    amp = native_amp(attack=1, decay=1, sustain=1, release=0.9999)
    before = canopy(
        [note(i + 1, 48 + 3 * i) for i in range(4)],
        controls=controls,
        native=amp,
        post_amp=True,
        blocks=10,
    )
    after = canopy(
        [note(5, 67), note(6, 70)], controls=controls, native=amp, post_amp=True
    )
    tails = {after["state"][i] for i in (32, 40)}
    owners = fm_histories(after)
    assert tails == {1, 2}
    for token in tails:
        h = owners[(token, 0)]
        assert h[6] == 3
        assert 0.65 < wt_float(h[5]) < wt_float(fm_histories(before)[(token, 0)][5])
    for token in (5, 6):
        h = owners[(token, 0)]
        assert h[6] == 0
        assert 0 < wt_float(h[5]) < 0.1


def test_sync_live_envelope_amount_interpolates_from_previous_endpoint(canopy):
    amp = native_amp(attack=1, decay=1, sustain=1)
    neutral = extended_sync(58, env=100, sustain=100)
    for state in (0x20050000, 0x20054000):
        canopy(
            [note(1, 62, 127)],
            controls=neutral,
            native=amp,
            post_amp=True,
            blocks=128,
            state=state,
        )
    locked = canopy(
        controls=extended_sync(58, env=200, sustain=100), native=amp, post_amp=True
    )
    ref = canopy(controls=neutral, native=amp, post_amp=True, state=0x20054000)
    difference = np.abs(
        [
            wt_float(a) - wt_float(b)
            for a, b in zip(locked["out"], ref["out"], strict=True)
        ]
    )
    assert 0 < difference[0] < difference.max() / 4
    assert wt_float(fm_histories(locked)[(1, 0)][9]) == 1.0
