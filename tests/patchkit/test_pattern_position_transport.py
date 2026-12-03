"""Bounded per-frame position receiver, optional imports, and tail ownership.

A refused frame (repeated, late, backward or corrupt) keeps the last good record; only
PP_RX_GRACE refusals in a row clear its magic and flags (docs/findings/363).
"""

import json
import struct
import tomllib
from functools import reduce
from operator import xor
from pathlib import Path

import pytest

from tools.patchkit import pk_sharc, pk_toolchains

pytestmark = pytest.mark.integration

ROOT = Path(__file__).resolve().parents[2]
PROVIDER = ROOT / "runtime/platform/pattern-position"
LINK = ROOT / "runtime/platform/dsp-link"
MAGIC, SALT = 0x50504F53, 0x7B91D6E3
RX, DATA, BASE, BACK = 0x200A0000, 0x20090000, 0xB90000, 0xB9F000
SUFFIX = 0xA7C
GRACE = 750  # PP_RX_GRACE of the receiver
SAVED = tuple(
    [f"R{i}" for i in range(16)]
    + [f"S{i}" for i in range(16)]
    + [
        "I0",
        "I1",
        "I2",
        "I3",
        "M0",
        "M1",
        "L0",
        "L1",
        "MODE1",
        "ASTATX",
        "ASTATY",
        "STKYX",
        "STKYY",
    ]
)


def wire(sequence=7):
    words = [MAGIC, 2, sequence, 4, 2, 3, 0x47123456, 5, 0, 11, 0, 37, 50, 6, 1]
    return words + [reduce(xor, words, SALT)]


def test_tail_ranges_do_not_overlap():
    link_start, link_words, position_words = 0x804, 174 - 16, 16
    assert link_start + link_words * 4 == SUFFIX
    assert SUFFIX + position_words * 4 == 0xABC
    assert link_words - 3 == 155
    # PUSHR entry coordinates are halfwords, with data at entry*4+2.
    assert (0xABC // 2 - 2 * position_words) * 2 == SUFFIX


def test_direct_optional_symbols_are_consistent():
    manifest = tomllib.loads((LINK / "module.toml").read_text())
    cf = next(o for o in manifest["object"] if o["place"] == "cf.expansion")
    dt2 = next(o for o in manifest["object"] if o.get("devices") == ["dt2"])
    dn2 = next(o for o in manifest["object"] if o.get("devices") == ["dn2"])
    assert "pp_write_frame" in cf["optional"]
    assert "pp_write_frame" not in cf.get("externs", {})
    assert "_pattern_position_info" in dt2["optional"]
    assert "_pattern_position_info" not in dn2["optional"]
    dyndsp = tomllib.loads((ROOT / "runtime/platform/dyndsp/module.toml").read_text())
    obj = next(o for o in dyndsp["object"] if o["devices"] == ["dt2"])
    assert "_pattern_position_info" in obj["optional"]
    assert "_pattern_position_info" not in obj.get("externs", {})
    provider = tomllib.loads((PROVIDER / "module.toml").read_text())
    assert provider["module"]["ports"] == ["dt2-1.17"]
    decls = tomllib.loads((ROOT / "ports/fw/dsp/pattern.toml").read_text())
    rule = next(
        r["rule"] for r in decls["site"] if r["name"] == "dsp.pattern.site.block_entry"
    )
    assert rule["offset"] == 0x34 and rule["len"] == 6


@pytest.mark.parametrize(
    "name", ["_pattern_position_info", "_loop_tap", "_loop_ui_status"]
)
def test_built_import_uses_the_provider_name(name):
    path = ROOT / "runtime/platform/dyndsp/build/dyndsp-dt2.dko.json"
    obj = json.loads(path.read_text())
    data = bytes.fromhex(
        next(s["hex"] for s in obj["sections"] if s["name"] == ".rodata")
    )
    count = struct.unpack_from(">I", data, 36)[0]
    offsets = [
        68 + i * 32
        for i in range(count)
        if data[40 + i * 32 : 68 + i * 32].split(b"\0", 1)[0] == name.encode()
    ]
    assert len(offsets) == 1, "rebuild core/dyndsp after adding a provider import"
    assert any(
        r["section"] == ".rodata" and r["offset"] == offsets[0] and r["symbol"] == name
        for r in obj["relocs"]
    )


@pytest.fixture(scope="module")
def receiver():
    if pk_toolchains.selache_dir() is None:
        pytest.skip("Selache is not installed")
    obj = pk_sharc.assemble((PROVIDER / "src/dsp/pattern_position.s").read_text())
    sections, address, dm = {}, DATA, {}
    for name, (blob, align, _bss) in obj.data.items():
        address = (address + align - 1) // align * align
        sections[name] = address
        dm.update(
            {
                address // 4 + i: int.from_bytes(blob[4 * i : 4 * i + 4], "little")
                for i in range(len(blob) // 4)
            }
        )
        address += len(blob)
    syms = {
        name: sections[sec] + offset
        for name, (sec, offset, _global) in obj.data_symbols.items()
    }
    linked = pk_sharc.link(
        obj,
        BASE,
        {
            "_pp_block_back": BACK,
            "_instrument_block": 0,
            "_phrase_receive": 0,
            "_relay_receive": 0,
            "_tk_pool_receive": 0,
            "_rattle_receive": 0,
            **syms,
        },
    )
    return linked, syms, dm


def receive(
    receiver,
    words,
    *,
    previous=None,
    previous_clock=None,
    seen=False,
    refused=0,
    mode=0x1011800,
    clock=False,
    state=False,
):
    """One block. SEEN: 0 nothing taken yet, 1 following, 2 after the grace. STATE: also
    return the receiver's own words (seen, refusals in a row)."""
    linked, syms, initial = receiver
    dm = dict(initial)
    record = syms["_pattern_position_info"] // 4
    dm.update({(RX + SUFFIX) // 4 + i: value for i, value in enumerate(words)})
    dm[(RX + SUFFIX) // 4 - 1] = 0x99118822
    dm[(RX + SUFFIX) // 4 + 16] = 0x33774466
    if previous is not None:
        dm.update({record + i: value for i, value in enumerate(previous)})
    if previous_clock is not None:
        at = syms["_pattern_clock_info"] // 4
        dm.update({at + i: value for i, value in enumerate(previous_clock)})
    dm[syms["_pp_seen"] // 4] = int(seen)
    dm[syms["_pp_refused"] // 4] = refused
    regs = {f"R{i}": 0x12340000 + i for i in range(16)}
    regs.update({f"S{i}": 0x76540000 + i for i in range(16)})
    regs.update(
        I0=0x20080000,
        I1=0x20081000,
        I2=0x20082000,
        I3=RX,
        M0=7,
        M1=0xFFFFFFFD,
        L0=64,
        L1=128,
        MODE1=mode,
        ASTATX=0,
        ASTATY=0,
        STKYX=0,
        STKYY=0,
    )
    out = pk_sharc.run_call(
        linked,
        "_pp_block_entry",
        regs=regs,
        dm_words=dm,
        reads={
            "record": (record, 20),
            "wire": ((RX + SUFFIX) // 4 - 1, 18),
            "clock": (syms["_pattern_clock_info"] // 4, 5),
            "seen": (syms["_pp_seen"] // 4, 1),
            "refused": (syms["_pp_refused"] // 4, 1),
        },
        read_regs=SAVED,
        max_steps=500,
        return_sw=BACK,
    )
    assert out["halt"]["reason"] == "breakpoint" and out["halt"]["pc_sw"] == BACK, out
    assert out["instructions"] < 400
    for name in SAVED:
        assert out["regs"][name] == regs[name], (name, out["regs"][name], regs[name])
    assert out["wire"] == [0x99118822, *words, 0x33774466]
    if state:
        return out["record"], out["clock"], out["seen"][0], out["refused"][0]
    return (out["record"], out["clock"]) if clock else out["record"]


@pytest.mark.parametrize("mode", [0x1011800, 0x1013800, 0x1213800])
def test_receiver_publishes_before_return_and_preserves_context(receiver, mode):
    words = wire()
    record = receive(receiver, words, mode=mode)
    assert record == words + [1, 0, 1, 0]


CLOCK = [0x50434C4B, 2, 0x1234, 37, 3]


@pytest.mark.parametrize("index", [0, 1, 5, 14, 15])
def test_bad_header_or_checksum_keeps_the_last_good_record(receiver, index):
    previous = wire() + [30, 2, 28, 1]
    bad = wire(8)
    bad[index] ^= 1
    record, clock, seen, refused = receive(
        receiver,
        bad,
        previous=previous,
        previous_clock=CLOCK,
        seen=True,
        refused=3,
        state=True,
    )
    # the record and the clock stay; the counters count the refusal
    assert record == wire() + [31, 3, 28, 1]
    assert clock == CLOCK
    assert (seen, refused) == (1, 4)


def test_duplicate_kept_and_counter_wrap_accepted(receiver):
    previous = wire(0xFFFFFFFF) + [0xFFFFFFFF, 2, 5, 1]
    duplicate = receive(receiver, wire(0xFFFFFFFF), previous=previous, seen=True)
    # a frame that came twice: the same record again, nothing new for its readers
    assert duplicate == wire(0xFFFFFFFF) + [0, 3, 5, 1]
    wrapped, _, _, refused = receive(
        receiver, wire(0), previous=previous, seen=True, refused=9, state=True
    )
    assert wrapped[:16] == wire(0)
    assert wrapped[16:] == [0, 2, 6, 1]
    assert refused == 0  # a good frame ends the run of refusals


def test_backward_transmit_sequence_is_refused_and_the_record_kept(receiver):
    previous = wire(10) + [42, 2, 40, 1]
    record = receive(receiver, wire(9), previous=previous, seen=True)
    assert record == wire(10) + [43, 3, 40, 1]


def test_the_grace_clears_the_record_once_and_a_new_sequence_starts_anew(receiver):
    previous = wire(10) + [42, 2, 40, 2]
    # the 749th refusal in a row keeps it
    record, clock, seen, refused = receive(
        receiver,
        wire(10),
        previous=previous,
        previous_clock=CLOCK,
        seen=True,
        refused=GRACE - 2,
        state=True,
    )
    assert record == wire(10) + [43, 3, 40, 2]
    assert clock == CLOCK and (seen, refused) == (1, GRACE - 1)
    # the 750th clears magic and flags of both records; the rest stays as it was
    record, clock, seen, refused = receive(
        receiver,
        wire(10),
        previous=previous,
        previous_clock=CLOCK,
        seen=True,
        refused=GRACE - 1,
        state=True,
    )
    cleared = wire(10)
    cleared[0] = cleared[5] = 0
    assert record == cleared + [43, 3, 40, 2]
    assert clock == [0, 2, 0x1234, 37, 0]
    assert (seen, refused) == (2, GRACE)
    # more refusals change nothing but the counters
    record, _, seen, refused = receive(
        receiver,
        wire(10),
        previous=cleared + [43, 3, 40, 2],
        seen=2,
        refused=GRACE,
        state=True,
    )
    assert record == cleared + [44, 4, 40, 2]
    assert (seen, refused) == (2, GRACE)
    # after the grace a frame with another sequence, even an earlier one (a sender that
    # started again), is a first frame
    record, _, seen, refused = receive(
        receiver,
        wire(3),
        previous=cleared + [44, 4, 40, 2],
        seen=2,
        refused=GRACE,
        state=True,
    )
    assert record == wire(3) + [45, 4, 41, 0]
    assert (seen, refused) == (1, 0)


def test_a_good_frame_after_refusals_restores_the_stream(receiver):
    previous = wire(10) + [42, 7, 40, 1]
    record, _, seen, refused = receive(
        receiver, wire(12), previous=previous, seen=True, refused=5, state=True
    )
    # a frame was missed while the others were refused: the gap is in the delta
    assert record == wire(12) + [43, 7, 41, 2]
    assert (seen, refused) == (1, 0)


def test_gap_count_and_semantically_invalid_snapshot_are_explicit(receiver):
    previous = wire(10) + [42, 0, 40, 1]
    words = wire(13)
    words[5] = 0
    words[15] = reduce(xor, words[:15], SALT)
    record = receive(receiver, words, previous=previous, seen=True)
    assert record[:16] == words
    assert record[16:] == [43, 0, 41, 3]
    assert record[5] == 0  # valid wire does not fabricate valid sequencer semantics


@pytest.mark.parametrize("mode", [0x1011800, 0x1213800])
@pytest.mark.parametrize("stale", [False, True])
def test_phase_extension_normalizes_legacy_position(receiver, mode, stale):
    words = wire()
    words[1], words[9] = 3, 0xFFFF1234
    if stale:
        words[5] |= 4
    words[15] = reduce(xor, words[:15], SALT)
    record, clock = receive(receiver, words, mode=mode, clock=True)
    legacy = words[:15]
    legacy[1], legacy[9] = 2, 0
    legacy[5] &= 3
    assert record[:16] == legacy + [reduce(xor, legacy, SALT)]
    assert clock == [0x50434C4B, 1, 0xFFFF1234, words[11], 0 if stale else 3]
    assert receive(receiver, wire(), clock=True)[1][0] == 0
    words[15] ^= 1
    assert receive(receiver, words, clock=True)[1][0] == 0


@pytest.mark.parametrize("tempo", [0, 3599, 3600, 12240, 36000, 36001, 65535])
@pytest.mark.parametrize("flags", [0, 3, 7])
def test_selected_tempo_preserves_legacy_position_and_clock_health(
    receiver, tempo, flags
):
    words = wire()
    words[1], words[9], words[5] = 4, 0xFFFF1234, (tempo << 16) | flags
    words[14] = 0 if not flags else 1
    words[15] = reduce(xor, words[:15], SALT)
    record, clock = receive(receiver, words, clock=True)
    legacy = words[:15]
    legacy[1], legacy[9], legacy[5] = 2, 0, flags & 3
    assert record[:16] == legacy + [reduce(xor, legacy, SALT)]
    expected_tempo = tempo if 3600 <= tempo <= 36000 else 0
    expected_flags = (expected_tempo << 16) | (0 if flags & 4 else flags & 3)
    assert clock == [0x50434C4B, 2, 0xFFFF1234, words[11], expected_flags]
    words[15] ^= 1
    assert receive(receiver, words, clock=True)[1][0] == 0
