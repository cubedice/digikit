"""core/sound-watch's loader and writer entries on ColdFire, around the real DT2 1.17 Sound deserializer and writer
(docs/plans/rattle-track-fx.md step 4b): the stock result and bytes are unchanged, CANOPY's clients are called in the order of
core/instrument-play's former entries, and RATTLE's payload area is its own. Synthetic RAM records."""

import hashlib
import json
import os
import subprocess
from pathlib import Path

import pytest

from tools.patchkit import patchkit

pytestmark = pytest.mark.integration

ROOT = Path(__file__).resolve().parents[2]
FW = ROOT / "firmware/Digitakt_II_OS1.17.syx"
MOD = ROOT / "runtime/platform/sound-watch/src/cf"


def test_sound_watch_entries_keep_the_stock_loader_and_writer(tmp_path):
    runner = Path(
        os.environ.get("DIGIKIT_CF_SCRIPT", ROOT / "target/release/examples/cf_script")
    )
    if not runner.exists():
        pytest.skip("cf_script must be built explicitly")
    assert (
        hashlib.sha256(FW.read_bytes()).hexdigest()
        == "26c22f6652625ac2cfd47f7ee970d388ed8b6427dae3563c0a6a2f2d334350d5"
    )
    linked = patchkit.cf_link(
        [
            MOD / "sound-watch.c",
            MOD / "sound-watch.s",
            ROOT / "tests/support/sound_watch_probe.c",
        ],
        0x47E00000,
        {
            # the resume addresses: each site plus its displaced bytes (ports/fw/machine.toml)
            "sw_load_resume": 0x400DB3BA,
            "sw_save_resume": 0x400DBA9C,
            "sw_init_resume": 0x400E65D0,
            "sw_type_resume": 0x400517A4,
        },
    )
    ops = [
        {
            "op": "poke",
            "addr": linked.base,
            "hex": (linked.image + bytes(linked.bss_size)).hex(),
        }
    ]
    for case in range(2):
        ops.append(
            {
                "op": "call",
                "pc": linked.symbols["sw_load_case"],
                "args": [case],
                "max": 400000,
                "tag": f"load-{case}",
            }
        )
    for flag in range(2):
        ops.append(
            {
                "op": "call",
                "pc": linked.symbols["sw_save_case"],
                "args": [flag],
                "max": 400000,
                "tag": f"save-{flag}",
            }
        )
    script = tmp_path / "script.json"
    script.write_text(json.dumps(ops))
    result = subprocess.run(
        [str(runner), str(FW), str(script)], capture_output=True, text=True, timeout=60
    )
    assert result.returncode == 0, result.stderr + result.stdout[-3000:]
    rows = [
        json.loads(line) for line in result.stdout.splitlines() if line.startswith("{")
    ]
    calls = [r for r in rows if r.get("op") == "call"]
    assert len(calls) == 4
    for row in calls:
        assert row["ok"] and not row.get("error") and row["d0"] == 0, json.dumps(calls)
