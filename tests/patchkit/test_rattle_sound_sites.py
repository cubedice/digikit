"""Pin the DTII 1.17 facts that RATTLE's Sound values and parameter locks rest on.

docs/plans/rattle-track-fx.md step 4a, finding 385. These checks read the image bytes; they do not run the firmware.
Each block names the routine and the fact the design takes from it.
"""

import hashlib
import struct
from pathlib import Path

import pytest

from tools.patchkit import port_resolve

pytestmark = pytest.mark.integration

ROOT = Path(__file__).resolve().parents[2]
BASE = 0x40000400
# The Sound record positions of CANOPY's extension that stock never writes (formats 4 and 5 add position 0, the dummy parameter's,
# and 90, past the writer's fill; sound-record.h), and the one stock keeps zero.
CANOPY = [*range(4, 29, 4), *range(77, 90)]
RESERVED = 32
# Sound mirror indices (finding 02, the parameter table): Track FX BR 64, SRR 65, SR.RT 66, OVER 67, OD.RT 68.
RATTLE_LANES = [0, 69, 70]


@pytest.fixture(scope="module")
def m():
    fw = ROOT / "firmware/Digitakt_II_OS1.17.syx"
    assert hashlib.sha256(fw.read_bytes()).hexdigest() == (
        "26c22f6652625ac2cfd47f7ee970d388ed8b6427dae3563c0a6a2f2d334350d5"
    )
    return port_resolve.sections_of(fw)[3]


def code(m, addr, raw):
    expected = bytes.fromhex(raw.replace(" ", ""))
    assert m[addr - BASE : addr - BASE + len(expected)] == expected, hex(addr)


def words(m, addr, n):
    return struct.unpack_from(f">{n}I", m, addr - BASE)


def test_a_sound_record_has_no_position_left_for_a_canopy_sound(m):
    # The writer 0x400dba94 zero-fills positions 0..89 and writes 69 parameters through 0x40213a50; the loader 0x400db3b2 reads
    # positions 0..76 through 0x40213b64. Stock's 69 (position 0 is the dummy parameter's), CANOPY's 20 and the reserved position 32
    # take every position of the record; CANOPY's formats 4 and 5 also use 0 and 90.
    code(m, 0x400DBADA, "487800b442a7486a001c4eb9401363d0")
    code(m, 0x400DBAEE, "43f940213a50")
    code(m, 0x400DB426, "43f940213b644280204949f3081c")
    save = words(m, 0x40213A50, 69)
    load = words(m, 0x40213B64, 77)
    used = set(save) | set(CANOPY) | {RESERVED}
    assert (
        used == set(range(90)) and set(save).isdisjoint(CANOPY) and RESERVED not in save
    )
    # RATTLE's own payload (a Sound whose payload CANOPY and RELAY left zero): positions 4..28 step 4, 14 bytes, which stock never
    # writes and loads only into the dummy parameter 0.
    payload = list(range(4, 29, 4))
    assert set(payload).isdisjoint(save) and all(load[p] == 0 for p in payload)


def test_lock_lanes_take_indices_0_to_70_and_the_save_table_maps_69_and_70_onto_stock_ids(
    m,
):
    # set lock 0x40040702 (PatternParamLocksParamChangedInfo): track < 16, step < 128, index < 0x47, one of 80 lanes
    code(m, 0x40040734, "700f b083")
    code(m, 0x4004073A, "727f b285")
    code(m, 0x4004074E, "7e47")
    code(m, 0x40040764, "7528 50a0")  # the lane map at +0x50a0, track * 71 + index
    code(m, 0x4004078E, "7050 b082")
    # the step's locks into the trig event 0x400d6916: every index 0..70
    code(m, 0x400D691A, "7047")
    code(m, 0x400D696E, "7447 b480")
    # the due event's locks 0x400d9368: the row, the locked mask and the smoother target, for any index of the 71
    code(m, 0x400D937A, "7a47")
    code(m, 0x400D93A0, "d3fc 47db 461c")
    code(m, 0x400D93A8, "0682 0000 0022")
    # save lane 0x400dc94e: index <= 0x46, the id byte is the low byte of save_table[index] (no bound check against 69 entries)
    code(m, 0x400DC96E, "740f b481")
    code(m, 0x400DC974, "7646 b689")
    code(m, 0x400DC99E, "47f9 4021 3a50")
    save = words(m, 0x40213A50, 71)
    load = words(m, 0x40213B64, 77)
    # index 0 saves as id 0 and loads back as index 0; 69 saves as id 0 (index 0 again) and 70 as id 1, which loads as LFO1 SPEED
    # (index 1): RATTLE must rewrite its lanes in the record before stock firmware or a later load sees them.
    assert (save[0], save[69], save[70]) == (0, 0, 1)
    assert (load[0], load[1]) == (0, 1)
    # load lanes 0x400dc60a: ids up to 0x4c only (an entry with another id is skipped and its slot stays free)
    code(m, 0x400DC680, "784c 7380 b881")


def test_the_due_event_sites_and_the_source_of_a_trigs_sound(m):
    # vector_191_handler: both applications of a due event's lock list, each behind the list test that CANOPY's capture hooks
    for site in (0x4002E348, 0x4002E5C2):
        code(m, site, "2028 0054 6714 4879 8000 3340 2f00 2f02 4eb9 400d 9368")
    # the event's Sound: +0x40 (a sound lock: the pool Sound), else +0x3c, else the live kit's track Sound
    code(
        m,
        0x4002E242,
        "2639 8000 4704 2268 0040 2d49 ff68 661e 2a68 003c 2d4d ff68 6614 203c 0000 0450 4c02 0800 2243 43f1 0834",
    )
    # a note copies that Sound into the mirror when it differs from the table at 0x8000470c + 4t (0x80003340 + 4 * (t + 0x4f3))
    code(m, 0x4002E4FA, "2602 0683 0000 04f3 2029 0040 6714 2f02 2f00 4eba ef2a")


def test_the_frame_goes_out_before_the_due_events_and_is_built_after_them(m):
    # +0x68: the frame driver sends the TX frame 0x80005348 (core/dsp-link's dl_frame_hook takes this call and writes the tail first)
    code(m, 0x4002DD6A, "4879 8000 5348 4878 0802 4eb9 400c d420")
    # after the due events the handler copies four runs of the smoother's output (halfword 17 + i) into each track page
    runs = []
    for at, length, source, dest in (
        (0x4002EB8C, 0x14, 0x54, 0xDA),
        (0x4002EBA2, 0x1C, 0x68, 0xFA),
        (0x4002EBB4, 0x1A, 0x84, 0x116),
        (0x4002EBCA, 0x0A, 0xA2, 0x130),
    ):
        code(m, at, f"4878 {length:04x} 486d {source:04x} 486c {dest:04x}")
        first = source // 2 - 17
        runs.extend(range(first, first + length // 2))
    assert runs == [*range(25, 35), *range(35, 49), *range(49, 62), *range(64, 69)]
    # so the indices of RATTLE's lanes never reach the DSP, nor do 62 and 63
    assert not set(runs) & {*RATTLE_LANES, 62, 63}
    assert 0x4002DD74 < 0x4002E358 < 0x4002E5D2 < 0x4002EB9C


def test_the_kit_record_tail_and_the_gap_after_the_pool(m):
    # kit serializer 0x400dbdca: version 4, the tail magic at +0x573a; the kit loader 0x400db898 checks both and reads no further
    code(m, 0x400DBEDE, "7004 2540 0004 223c bace f00c 2541 573a")
    code(m, 0x400DB8B4, "7004 b0ab 0004")
    code(m, 0x400DB8BE, "223c bace f00c b2ab 573a")
    # the project file: kits at 0xae0200 in steps of 0x5800, so +0x573e..+0x5800 of each kit record is never written (194 bytes)
    code(m, 0x400DF81E, "287c 00ae 0200")
    code(m, 0x400DF844, "49ec 5800")
    assert 0x5800 - (0x573A + 4) == 194
    # the pool: 128 Sound records of 0x455 after a version word at 0xda5a00; the next block starts at 0xdc8600
    code(m, 0x400DF8D6, "207c 00da 5a00")
    code(m, 0x400DBDA2, "0683 0000 0455 0682 0000 0450")
    code(m, 0x400DBDB2, "0c82 0002 2800")
    code(m, 0x400DF722, "207c 00dc 8600")
    code(m, 0x400DF9DA, "207c 00dc 8600")
    code(m, 0x400DFBDC, "d7fc 00da 5a04")
    code(m, 0x400DFC0E, "0683 0000 0455 49ec 0450 0c83 0002 2a80")
    assert 0xDC8600 - (0xDA5A04 + 128 * 0x455) == 380


def test_a_drive_preset_uses_0x45a_bytes_of_a_4_kib_slot(m):
    # MmcFs::vfunc_13 0x40131cda: a zeroed 0x45a buffer, the Sound record at +5; FUN_401309a6 writes 0x45a bytes to the slot
    code(m, 0x40131D3E, "4878 045a")
    code(m, 0x40131D78, "4eb9 400d ba94")
    code(m, 0x40130A1E, "4878 045a")
    code(m, 0x40130A26, "4eba f56a")
    # FUN_4012f8c0 reads 0x45a bytes back
    code(m, 0x4012F91C, "4878 045a")
    code(m, 0x4012F924, "4eba f3aa")
    # the slot's sector: (slot + 0x2400) * 8, so 4 KiB a slot, of which 2,982 bytes are never written or read
    code(m, 0x4012F8A4, "0c80 0000 07ff 6f06 203c 0000 07ff 0680 0000 2400 e788")
    assert 8 * 512 - 0x45A == 2982


def test_the_preset_save_of_a_held_trig_takes_the_trigs_locks_for_every_index(m):
    # the preset NameView (ENTER PRESET NAME) 0x400b64da: with a step at +0x46c4 it saves the snapshot 0x40047d00
    code(m, 0x400B6610, "2228 46c4 6d2c")
    code(m, 0x400B6628, "4eb9 4004 7d00")
    # the snapshot writes the step's lock of each index 0..70 into the copied Sound's parameter array: RATTLE's lanes too
    code(m, 0x40047EA8, "3180 aa14 528a 7047 b08a")


def test_the_page_views_lock_paths_ask_the_parameters_class_first(m):
    # ParameterPageView: the held-trig lock get (0x40069f24), set (0x4006a6c6) and clear (0x4006a762) call vfunc 35 first,
    # which is 0x4006a3d0: bit 0 or bit 3 of the value class word makes a parameter not lockable (the send cells' class)
    for at in (0x40069F42, 0x4006A6DC, 0x4006A778):
        code(m, at, "2068 008c")
    code(m, 0x4006A3E4, "7201 2040 c290 6618")
    code(m, 0x4006A3F2, "7208 2040 2010 b380 123c 0001 e688 c081")


def test_which_parameter_codes_reach_index_0(m):
    # FUN_400da03c: code -> index through 60-byte rows at 0x4020f59c (index at +4)
    code(m, 0x400DA048, "41f9 4020 f59c")

    def index(c):
        return struct.unpack_from(">i", m, 0x4020F59C + 60 * c + 4 - BASE)[0]

    # an empty machine cell (code 0) has no index; 'None' (0x13) and 'Trig Note' (0x14) are the only rows with index 0
    assert index(0) == -1
    assert [c for c in range(0x113) if index(c) == 0] == [0x13, 0x14]
    # the Track FX page
    assert [index(c) for c in (0xFF, 0x100, 0x101, 0x102, 0x103)] == [
        64,
        65,
        66,
        67,
        68,
    ]
