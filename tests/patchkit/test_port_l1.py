"""dsp.l1: the device's `[patch] dsp_l1_lo`, `dsp_l1_hi` as a port region, refused when a stock block loads any of it."""

import tomllib
from types import SimpleNamespace

import pytest

from tools.patchkit import port_resolve as R
from tools.patchkit.port_resolve import ROOT, ResolveError, dsp_l1_region

DT2_L1 = {"dsp_l1_lo": 0x300000, "dsp_l1_hi": 0x31C000}


def stream(*blocks):
    """A stand-in for the parsed stock stream: (target, count) of each block."""
    return SimpleNamespace(
        mem=SimpleNamespace(
            blocks=[{"target_address": t, "byte_count": n} for t, n in blocks]
        )
    )


def test_a_device_without_the_keys_has_no_region():
    assert dsp_l1_region(stream(), {}) is None


def test_the_region_takes_the_range_when_no_block_loads_it():
    # the stock stream loads L1 blocks 0, 1 and 3 through the 0x28000000 alias, and DDR and L2, none of block 2
    s = stream(
        (0x282403F0, 0x2848),
        (0x282C0000, 0xA268),
        (0x28380000, 0x8),
        (0x20000000, 0x1000),
        (0x80A00000, 0x100),
        (0x28300000, 0),
    )
    assert dsp_l1_region(s, DT2_L1) == {
        "name": "dsp.l1",
        "cpu": "sharc",
        "start": 0x300000,
        "end": 0x31C000,
        "excludes": [],
        "mark": "D",
    }


@pytest.mark.parametrize(
    "block",
    [(0x28300000, 4), (0x2831BFFC, 4), (0x282FFFFC, 8), (0x2831BFF0, 0x100)],
)
def test_a_stock_block_in_the_range_is_refused(block):
    with pytest.raises(ResolveError):
        dsp_l1_region(stream(block), DT2_L1)


@pytest.mark.parametrize(
    "lo,hi",
    [
        (0x200000, 0x210000),
        (0x3F0000, 0x400008),
        (0x300004, 0x31C000),
        (0x31C000, 0x300000),
    ],
)
def test_a_range_outside_l1_or_unaligned_is_refused(lo, hi):
    with pytest.raises(ResolveError):
        dsp_l1_region(stream(), {"dsp_l1_lo": lo, "dsp_l1_hi": hi})


def test_each_port_holds_its_devices_l1():
    # The port files are generated; this keeps a port and its device entry from drifting apart (DT2 has the region, DN2 none).
    seen = set()
    for prof in R.load_profiles().values():
        path = ROOT / "ports" / f"{prof['device']}-{prof['version']}.toml"
        if not prof["port"] or not path.exists():
            continue
        regions = [
            r
            for r in tomllib.loads(path.read_text())["region"]
            if r["name"] == "dsp.l1"
        ]
        patch = prof["patch"]
        if "dsp_l1_lo" in patch:
            assert [(r["start"], r["end"]) for r in regions] == [
                (patch["dsp_l1_lo"], patch["dsp_l1_hi"])
            ], path.name
            seen.add(prof["device"])
        else:
            assert regions == [], path.name
    assert "dt2" in seen
