"""Hard sync through CANOPY's direct and protected instrument callbacks."""

import numpy as np
import pytest
from test_canopy_v2 import canopy as canopy
from test_canopy_v2 import canopy_object as canopy_object
from test_canopy_v2 import (
    fm_controls,
    native_amp,
    note,
    voices,
    wavetable_fm_controls,
    wt_float,
)


def sync_controls(amount, *, mix=0, tune=0x4000):
    controls = wavetable_fm_controls(mix=mix)
    controls[0] = (controls[0] & 0xFFFF) | (tune << 16)
    controls[1] = 4
    controls[2] = amount
    controls[18] = (controls[18] & 0xFFFF0000) | amount
    controls[3] = 0
    controls[19] &= 0xFFFF0000
    return controls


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


def test_sync_keeps_arp_and_tails_under_the_callback_budget(canopy):
    controls = sync_controls(103, mix=64)
    amp = native_amp(attack=1 / 31, sustain=1, release=0.9991)
    initial = [note(i + 1, 48 + 3 * i, 127) for i in range(4)]
    canopy(initial, controls=controls, native=amp, post_amp=True, blocks=12)
    controls[2] = 65
    controls[18] = (controls[18] & 0xFFFF0000) | 65
    busy = canopy(
        [note(i + 5, 50 + 3 * i, 127) for i in range(8)],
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
