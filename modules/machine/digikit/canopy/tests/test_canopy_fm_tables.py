"""Reproducibility and numerical properties of CANOPY's original FM assets."""

import math
import struct

import numpy as np
import pytest
from canopy_paths import DSP

from modules.machine.digikit.canopy.tools.fm_tables import (
    assembly,
    halfband,
    sine_cycle,
)


def test_fm_generated_assets_are_reproducible():
    actual = DSP / "fm-tables.s"
    assert actual.read_text() == assembly()


def test_fm_halfband_has_unity_dc_symmetric_phase_and_stopband_rejection():
    taps = np.array(halfband())
    assert sum(taps) == pytest.approx(1, abs=1e-14)
    assert taps == pytest.approx(taps[::-1], abs=1e-14)
    assert taps[15] == 0.5 and np.count_nonzero(taps[1::2]) == 1
    frequencies = np.linspace(0.35, 0.5, 1000)
    response = np.exp(-2j * np.pi * frequencies[:, None] * np.arange(31)) @ taps
    assert max(abs(response)) < 0.0003


def test_fm_sine_interpolation_error_is_below_float_audio_budget():
    phases = np.arange(1024)
    a = np.sin(2 * math.pi * phases / 1024)
    b = np.sin(2 * math.pi * (phases + 1) / 1024)
    expected = np.sin(2 * math.pi * (phases + 0.5) / 1024)
    assert max(abs((a + b) / 2 - expected)) < 0.000005


@pytest.mark.integration
def test_fm_expansion_restores_the_prior_sine_words():
    from test_canopy_v2 import build_canopy_object

    from tools.patchkit import pk_sharc

    linked, _, initial, _, symbols, _ = build_canopy_object(protected=False)
    table = symbols["_fm_sines"] // 4
    expected = [
        struct.unpack("<I", struct.pack("<f", sample))[0] for sample in sine_cycle()
    ]
    guard = 0xDEADBEEF
    template = pk_sharc.CallSession([linked], 0xB9F000, fresh_registers=True)
    for word, value in initial.items():
        template.poke(word, value)
    for index in range(len(expected)):
        template.poke(table + index, 0xA5A5A5A5)
    template.poke(table - 1, guard)
    template.poke(table + len(expected), guard)

    session = template.fork(pk_sharc.session_backend())
    kept = {"R4": 0x20050000, "R8": 0x20013000}
    regs = {"M5": 0, "M6": 1, "L0": 0, "L1": 0, "L2": 0, "MODE1": 0x1011800, **kept}
    first = session.call(
        "_fm_sines_expand", regs=regs, max_steps=3500, read_regs=tuple(kept)
    )
    assert first["halt"]["reason"] == "breakpoint"
    assert {name: first["regs"][name] for name in kept} == kept
    assert session.peek(table - 1) == session.peek(table + len(expected)) == guard
    assert [session.peek(table + index) for index in range(len(expected))] == expected

    repeated = session.call("_fm_sines_expand", regs=regs, max_steps=12)
    assert repeated["halt"]["reason"] == "breakpoint"
    assert repeated["instructions"] <= 4
