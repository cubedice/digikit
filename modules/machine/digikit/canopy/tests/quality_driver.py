"""Render a CANOPY Workbench case through the V7 protected instrument test rig."""

import hashlib
import json
import sys

from test_canopy_budget import take
from test_canopy_v2 import (
    build_canopy_object,
    fm_controls,
    make_canopy,
    native_amp,
    note,
    wt_float,
)


def integer(value, name, low, high):
    if type(value) is not int or not low <= value <= high:
        raise ValueError(f"{name} must be an integer in {low}..{high}")
    return value


def fm_note(canopy, case):
    controls = fm_controls(depth=0)
    release = case.get("amp_release", 0.999)
    if not isinstance(release, (float, int)) or not 0 < release < 1:
        raise ValueError("amp_release must be between zero and one")
    amp = native_amp(attack=1, decay=1, sustain=1, release=release)
    steps = case.get("step", [])
    if not steps:
        raise ValueError("an FM note case needs a step")
    out, instructions, step_of = [], [], []
    pitch = None
    token = 0
    for index, step in enumerate(steps):
        blocks = integer(step.get("blocks", 1), "step blocks", 1, 1500)
        events = []
        if step.get("release"):
            if pitch is None or "note" in step:
                raise ValueError("release requires a held note and no new note")
            events.append(note(token, pitch, off=True))
            pitch = None
        elif "note" in step:
            if pitch is not None:
                raise ValueError("release the held note before playing another")
            pitch = integer(step["note"], "note", 0, 127)
            velocity = integer(step.get("vel", 100), "velocity", 1, 127)
            token += 1
            events.append(note(token, pitch, velocity))
        for block in range(blocks):
            result = canopy(
                events if block == 0 else [],
                controls=controls,
                native=amp,
                post_amp=True,
                edits={4: len(out)},
            )
            if result["regs"]["R0"] not in (0, 1):
                raise RuntimeError(f"protected callback refused block {len(out)}")
            out.append(result["out"])
            instructions.append(result["instructions"])
            step_of.append(index)
    return out, instructions, step_of


def main():
    case = json.load(sys.stdin)
    obj = build_canopy_object(protected=True)
    canopy = make_canopy(obj)
    if case.get("workload") == "fm-note":
        out, instructions, step_of = fm_note(canopy, case)
    elif case.get("workload") == "wavetable-fm-voice-stealing":
        # The same six-note, arp and release workload as the load-budget rig.
        out, _, instructions = take(canopy, "wavetable-fm")
        step_of = [0] * len(out)
    else:
        raise ValueError(f"unknown CANOPY workload {case.get('workload')!r}")
    linked, _, initial, _, _, _ = obj
    digest = hashlib.sha256(linked.code_boot)
    for address, word in sorted(initial.items()):
        digest.update(address.to_bytes(4, "little"))
        digest.update(word.to_bytes(4, "little"))
    json.dump(
        {
            "kind": "machine",
            "out": [[wt_float(word) for word in block] for block in out],
            "input": [],
            "master": [],
            "instructions": instructions,
            "active": [],
            "failure": None,
            "linkedSha256": digest.hexdigest(),
            "stepOf": step_of,
        },
        sys.stdout,
        allow_nan=False,
    )


if __name__ == "__main__":
    main()
