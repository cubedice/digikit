"""Compare CANOPY's note AMP against the pinned stock DSP instructions."""

import hashlib
import math
import struct

import pytest
from support.paths import REPO_ROOT
from test_canopy_v2 import canopy_object as canopy_object

from modules.machine.digikit.canopy.tools import carrier_probe as stock
from tools.patchkit import pk_sharc
from tools.sharc_dev.sharc_core.encoding import SV_BIT, UREG_CODES
from tools.sharc_dev.sharc_run import Runner, st
from tools.sharc_dev.sharcldr import LoadedMemory

pytestmark = pytest.mark.integration


def _float(word):
    return struct.unpack("<f", word.to_bytes(4, "little"))[0]


@pytest.fixture(scope="module")
def stock_amp_image():
    path = REPO_ROOT / "out/sections/dt2-1.17/section_7_BLOB.bin"
    if not path.exists():
        pytest.skip("requires the local pinned DT2 1.17 DSP extraction")
    blob = path.read_bytes()
    assert hashlib.sha256(blob).hexdigest() == stock.BLOB_SHA
    return LoadedMemory.from_stream(blob)


@pytest.fixture(scope="module")
def hooked_amp_image(stock_amp_image):
    _, memory, initial, symbols = stock.carrier_policy(stock_amp_image.data)
    return memory, initial, symbols


@pytest.mark.parametrize("mode", [1, 2])
@pytest.mark.parametrize("ownership", ["native", "post", "v5", "unowned", "stale"])
def test_shared_amp_hook_changes_only_current_native_output(
    stock_amp_image, hooked_amp_image, mode, ownership
):
    memory, initial, symbols = hooked_amp_image
    reference = Runner(stock_amp_image, stock.ENVELOPE, breakpoints=[stock.END])
    hooked = Runner(memory, stock.ENVELOPE, breakpoints=[stock.END])
    for address, value in initial.items():
        stock.put(hooked, address, value)
    for current in (reference, hooked):
        for base, count in ((stock.STACK - 256, 128), (stock.RECORD, 11)):
            for i in range(count):
                stock.put(current, base + 4 * i, 0)
    hooked = stock.bind_workspace(hooked, stock.RECORD - 0xD604)
    config = dict(
        mode=mode,
        attack=3 / 127,
        hold=2 / 127,
        decay=7 / 127,
        sustain=0.375,
        release=9 / 127,
    )
    reference = stock.configure_from_dispatcher(reference, **config)
    hooked = stock.configure_from_dispatcher(hooked, **config)
    # Per-track owner tables, track 0: the native owner's stamp and its gains.
    gains_at = symbols["_probe_post_gains"]
    stock.put(
        hooked,
        symbols["_mi_native_owner"],
        0 if ownership == "v5" else 40 if ownership == "stale" else 41,
    )
    stock.put(hooked, symbols["_mi_post_ptr"], 0 if ownership == "native" else gains_at)
    for i in range(32):
        stock.put(hooked, gains_at + 4 * i, stock.bits(0.5))
    stock.put(hooked, symbols["_mi_carrier_stamp"], 41)
    pairs = symbols["_mi_carrier_pairs"]
    stock.put(hooked, pairs, 41)
    stock.put(hooked, pairs + 8, ownership != "unowned")
    incoming = [stock.bits(0.25 + i / 1024) for i in range(32)]
    for block in range(12):
        trigger, release = block == 0, block == 5
        stock.put(hooked, pairs + 4, int(trigger) | (int(release) << 1))
        for current in (reference, hooked):
            for i, value in enumerate(incoming):
                stock.put(current, stock.BUFFER + i * 4, value)
        before = stock.record(hooked)
        reference = stock.call(
            reference, stock.ENVELOPE, trigger=trigger, release=release
        )
        hooked = stock.call(hooked, stock.ENVELOPE, trigger=trigger, release=release)
        output = [stock.get(hooked, stock.BUFFER + i * 4) for i in range(32)]
        if ownership in ("native", "post"):
            assert output == (
                incoming
                if ownership == "native"
                else [stock.bits(_float(word) * 0.5) for word in incoming]
            )
            assert stock.record(hooked) == before
        else:
            assert output == [
                stock.get(reference, stock.BUFFER + i * 4) for i in range(32)
            ]
            assert stock.record(hooked) == stock.record(reference)


@pytest.fixture(scope="module")
def hooked_edge_image(stock_amp_image):
    _, memory, initial, symbols = stock.carrier_policy(
        stock_amp_image.data, native_amp_edges=True
    )
    return memory, initial, symbols


@pytest.mark.parametrize("voice", [0, 22, 29, 31])
@pytest.mark.parametrize("condition", ["native", "foreign_type", "stale", "zero_rst"])
def test_native_amp_bypasses_only_its_own_stock_history_reset(
    stock_amp_image, hooked_edge_image, voice, condition
):
    memory, initial, symbols = hooked_edge_image
    track = voice // 2
    regs = dict(
        R13=voice,
        R15=32,
        PCSTK=stock.END,
        PCSTKP=1,
        R0=0x3F800000,
        R1=0x82,
        R2=32 if condition == "zero_rst" else 31,
        I0=0x200741FC,
        I4=0x20080000,
        I9=0x20070000,
        L0=64,
        MODE1=0x1011800,
        ASTATX=0x40000 | ((1 << SV_BIT) if condition == "zero_rst" else 0),
        ASTATY=0x404,
        STKYX=0x80000,
        STKYY=0x40,
        **{f"S{i}": 0x3F000000 + i for i in range(16)},
    )
    stops = [stock.RESET_TAKE, stock.RESET_SKIP]
    reference = Runner(
        stock_amp_image, stock.RESET_GATE, regs=regs, breakpoints=stops
    ).fresh_call(stock.RESET_GATE, return_address=stock.END)
    observed = Runner(
        memory, stock.RESET_GATE, regs=regs, breakpoints=stops
    ).fresh_call(stock.RESET_GATE, return_address=stock.END)
    for address, value in initial.items():
        stock.put(observed, address, value)
    stock.put(observed, symbols["_mi_carrier_stamp"], 41)
    owner = symbols["_mi_native_owner"] + 4 * track
    stock.put(observed, owner, 40 if condition == "stale" else 41)
    stock.put(observed, symbols["_probe_process_rows"] + 8, 16)
    stock.put(
        observed,
        stock.TYPE_CACHE + 4 * (track // 2),
        (9 if condition == "foreign_type" else 16) << (16 * (track & 1)),
    )

    ref_result = reference.run(1)
    result = observed.run(200)
    assert result.halt.reason == "breakpoint"
    assert result.final_pc_sw == (
        stock.RESET_SKIP if condition == "native" else ref_result.final_pc_sw
    )
    assert observed.state.uregs == reference.state.uregs


@pytest.mark.parametrize("track", [0, 10, 15])
@pytest.mark.parametrize(
    "ownership", ["native", "legacy", "stale", "no_pair", "stale_pair"]
)
def test_native_amp_bypasses_only_its_own_exact_stock_fade(
    stock_amp_image, hooked_edge_image, track, ownership
):
    memory, initial, symbols = hooked_edge_image
    workspace = 0x20070000
    pointer_table = 0x20080000
    voice_buffers = 0x20080100
    fade_start, fade_end = 0x1C6F92, 0x1C700C
    inputs = [stock.bits(0.25 + i / 1024) for i in range(32)]

    def run(image, state, unflagged_track=None):
        runner = Runner(
            image,
            fade_start,
            breakpoints=[fade_end],
            regs=dict(
                I5=pointer_table,
                I9=workspace,
                R15=32,
                M5=0,
                M6=1,
                M7=0xFFFFFFFF,
                MODE1=0x1011800,
                ASTATX=0x84100,
                ASTATY=0x704,
                STKYX=0x80000,
                STKYY=0x40,
                I0=0x200741FC,
                L0=64,
                R3=0x80808080,
                **{f"S{i}": 0x3F000000 + i for i in range(16)},
            ),
        )
        for address, value in state.items():
            stock.put(runner, address, value)
        for word in range(8):
            stock.put(runner, workspace + 0xDDE4 + 4 * word, 0x01010101)
        for voice in range(32):
            buffer = voice_buffers + 128 * voice
            stock.put(runner, pointer_table + 4 * voice, buffer)
            stock.put(
                runner, workspace + 0xD618 + 44 * voice, voice // 2 != unflagged_track
            )
            for i, sample in enumerate(inputs):
                stock.put(runner, buffer + i * 4, sample)
        result = runner.run(9000)
        assert result.halt.reason == "breakpoint" and result.final_pc_sw == fade_end
        output = [
            [stock.get(runner, voice_buffers + 128 * voice + 4 * i) for i in range(32)]
            for voice in range(32)
        ]
        return output, runner.state.uregs

    state = dict(initial)
    state[symbols["_mi_carrier_stamp"]] = 41
    state[symbols["_mi_native_owner"] + 4 * track] = (
        0 if ownership == "legacy" else 40 if ownership == "stale" else 41
    )
    state[symbols["_mi_carrier_pairs"] + 12 * track] = (
        40 if ownership == "stale_pair" else 41
    )
    state[symbols["_mi_carrier_pairs"] + 12 * track + 8] = int(ownership != "no_pair")
    stock_shape, _ = run(stock_amp_image, {})
    assert all(
        samples[0] == inputs[0] and abs(_float(samples[-1])) < 1e-6
        for samples in stock_shape
    )
    expected_pcm, expected_regs = run(
        stock_amp_image, {}, track if ownership == "native" else None
    )
    pcm, regs = run(memory, state)
    assert pcm == expected_pcm
    if ownership == "native" and track == 15:
        # Using a zero word in the stock comparison sets SV before it
        # skips the final voice. The bridge preserves LEFTZ(1) and its flags.
        expected_regs[UREG_CODES["R2"]] = st.Const(31)
        astat = UREG_CODES["ASTATX"]
        expected_regs[astat] = st.Const(expected_regs[astat].value & ~(1 << SV_BIT))
    assert regs == expected_regs
    for voice in (2 * track, 2 * track + 1):
        assert pcm[voice] == (inputs if ownership == "native" else stock_shape[voice])


def _bit_reduce(runner, raw):
    """Call the pinned stock BR stage with its separate one-word record."""
    br_record = stock.RECORD + 256
    stock.put(runner, br_record, stock.bits(raw / 127))
    stock.put(runner, stock.STACK - 4, stock.END - 1)
    stock.put(runner, stock.STACK, stock.STACK + 256)
    stock.put(runner, stock.STACK + 4, 32)
    runner = runner.fresh_call(
        0x1CDD8B,
        regs=dict(
            R4=br_record,
            R8=stock.BUFFER,
            R12=stock.BUFFER,
            I6=stock.STACK,
            I7=stock.STACK,
            M5=0,
            M6=1,
            M7=0xFFFFFFFF,
            M13=0,
            M14=1,
            M15=0xFFFFFFFF,
            MODE1=0x1011800,
            **{f"L{i}": 0 for i in range(16)},
        ),
        return_address=stock.END,
    )
    result = runner.run(2000)
    assert result.halt.reason == "breakpoint" and result.final_pc_sw == stock.END
    return runner


@pytest.mark.parametrize("raw_br", [4.85, 64])
def test_post_amp_keeps_late_release_exponential_after_actual_stock_bit_reduction(
    hooked_amp_image, raw_br
):
    memory, initial, symbols = hooked_amp_image
    curves = {}
    for post in (False, True):
        runner = Runner(memory, stock.ENVELOPE, breakpoints=[stock.END])
        for address, value in initial.items():
            stock.put(runner, address, value)
        for base, count in ((stock.STACK - 256, 128), (stock.RECORD, 11)):
            for i in range(count):
                stock.put(runner, base + 4 * i, 0)
        runner = stock.bind_workspace(runner, stock.RECORD - 0xD604)
        runner = stock.configure_from_dispatcher(
            runner, mode=2, attack=0, hold=0, decay=0, sustain=1, release=80 / 127
        )
        record = stock.record(runner)
        q = -_float(stock.get(runner, 0x26AF30 + 4 * record[4]))
        assert 0 < q < 1
        gains_at = symbols["_probe_post_gains"]
        for name, value in (
            ("_mi_native_owner", 41),
            ("_mi_post_ptr", gains_at if post else 0),
            ("_mi_carrier_stamp", 41),
        ):
            stock.put(runner, symbols[name], value)
        pairs = symbols["_mi_carrier_pairs"]
        stock.put(runner, pairs, 41)
        stock.put(runner, pairs + 8, 1)
        peaks = []
        for seconds in (14, 18):
            gains = [q ** (48000 * seconds + i) for i in range(32)]
            for i, gain in enumerate(gains):
                source = 0.25 if i % 2 else -0.25
                stock.put(
                    runner,
                    stock.BUFFER + 4 * i,
                    stock.bits(source if post else source * gain),
                )
                stock.put(runner, gains_at + 4 * i, stock.bits(gain))
            runner = _bit_reduce(runner, raw_br)
            reduced = [
                _float(stock.get(runner, stock.BUFFER + 4 * i)) for i in range(32)
            ]
            runner = stock.call(runner, stock.ENVELOPE)
            output = [
                _float(stock.get(runner, stock.BUFFER + 4 * i)) for i in range(32)
            ]
            assert stock.record(runner) == record
            if post:
                assert output == pytest.approx(
                    [
                        sample * gain
                        for sample, gain in zip(reduced, gains, strict=True)
                    ],
                    rel=2e-7,
                    abs=1e-12,
                )
            else:
                assert output == reduced
            peaks.append(math.sqrt(sum(sample * sample for sample in output) / 32))
        curves[post] = peaks
        if post:
            assert peaks[1] / peaks[0] == pytest.approx(q ** (48000 * 4), rel=2e-6)
            for i in range(32):
                stock.put(runner, gains_at + 4 * i, 0)
            runner = stock.call(runner, stock.ENVELOPE)
            assert [stock.get(runner, stock.BUFFER + 4 * i) for i in range(32)] == [
                0
            ] * 32
    assert curves[False][0] > 0
    assert curves[False][1] == curves[False][0]  # The old pre-BR tail plateaus.
    assert curves[True][1] < curves[True][0] * 0.1


# CANOPY keeps every onset at least 256 samples long (voice.s `_cp_amp_begin`; test_canopy_v2
# pins that ramp), so it matches the stock instructions sample for sample only for attacks of
# 256 samples or more. Raw attack 13 is the fastest: 272 samples, about 8.5 blocks.
ATTACK = 13


@pytest.mark.parametrize(
    "mode,hold,release,flag,off_block",
    [
        (1, 2, 9, 0, 1),  # Finite AHD ignores early note-off, then decays.
        (1, 127, 9, 0, 14),  # Infinite HOLD turns note-off into decay.
        (2, 2, 9, 0, 16),  # ADSR uses its independent release parameter.
        (2, 2, 127, 1, 11),  # Native restart shape and infinite release.
    ],
)
def test_native_note_curve_matches_stock_instructions(
    canopy_object, stock_amp_image, mode, hold, release, flag, off_block
):
    linked, _, initial, _, symbols, _ = canopy_object
    session = pk_sharc.CallSession([linked], 0xBCF100)
    for address, value in initial.items():
        session.poke(address, value)
    state, input_base = 0x20050000, 0x20011000
    for i in range(744):
        session.poke(state // 4 + i, 0)
    session.poke(state // 4, 1)
    session.poke(state // 4 + 1, 1)
    for name, value in (
        ("_cp_amp_state", state),
        ("_cp_amp_input", input_base),
        ("_cp_amp_mode", mode),
    ):
        session.poke(symbols[name] // 4, value)

    reference = Runner(stock_amp_image, stock.ENVELOPE, breakpoints=[stock.END])
    for base, count in ((stock.STACK - 256, 128), (stock.RECORD, 11)):
        for i in range(count):
            stock.put(reference, base + 4 * i, 0)
    reference = stock.configure_from_dispatcher(
        reference,
        mode=mode,
        attack=ATTACK / 127,
        hold=hold / 127,
        decay=7 / 127,
        sustain=0.375,
        release=release / 127,
        flag=flag,
    )
    configured = stock.record(reference)
    assert -_float(stock.get(reference, 0x26AD30 + 4 * configured[0])) <= 1 / 256
    native = [
        configured[6],
        stock.bits(-_float(stock.get(reference, 0x26AD30 + 4 * configured[0]))),
        0xFFFFFFFF
        if configured[1] == 127
        else stock.get(reference, 0x26B130 + 4 * configured[1]),
        stock.bits(-_float(stock.get(reference, 0x26AF30 + 4 * configured[2]))),
        configured[3],
        stock.bits(-_float(stock.get(reference, 0x26AF30 + 4 * configured[4]))),
        int(configured[5] != 0),
        0,
    ]
    for i, value in enumerate(native, 24):
        session.poke(input_base // 4 + i, value)

    native_curve, stock_curve = [], []
    for block in range(32):
        if block == off_block:
            session.poke(state // 4 + 1, 0)
        for i in range(32):
            stock.put(reference, stock.BUFFER + 4 * i, stock.bits(1.0))
        reference = stock.call(
            reference, stock.ENVELOPE, trigger=block == 0, release=block == off_block
        )
        result = session.call(
            "_cp_amp_begin",
            {
                "I0": state,
                "M5": 0,
                "M6": 1,
                "L0": 0,
                "L1": 0,
                "L2": 0,
                "MODE1": 0x1011800,
            },
            max_steps=2000,
        )
        assert result["halt"]["reason"] == "breakpoint", result
        native_curve += [
            _float(session.peek(symbols["_cp_amp_samples"] // 4 + i)) for i in range(32)
        ]
        stock_curve += [
            _float(stock.get(reference, stock.BUFFER + 4 * i)) for i in range(32)
        ]
        session.poke(state // 4 + 7, session.peek(symbols["_cp_amp_end"] // 4))
    assert native_curve == pytest.approx(stock_curve, rel=2e-6, abs=2e-7)
    assert max(native_curve) > 0.5
    if mode == 2 and release == 127:
        assert native_curve[-1] == pytest.approx(native_curve[off_block * 32], abs=2e-7)
