# 386. RATTLE values with every Sound: the shared hooks and the store in RAM (steps 4b and 4c)

Steps 4b and 4c of the [RATTLE plan](../plans/rattle-track-fx.md). Digitakt II OS 1.17, 2026-12-02. Tested on the host, in the
ColdFire emulator (`cf_script`) and in the emulator with the SHARC core; nothing here ran on hardware. Marks as in
`docs/FINDINGS.md`: every result is **[D]** unless it is marked otherwise.

## Step 4b: the Sound and due hooks shared

**What moved.** The four Sound entries of core/instrument-play (`sound-load.s`: the loader `0x400db3b2`; `sound-persist.s`: the
writer `0x400dba94`, the initializer `0x400e65c8`, the machine-type write `0x4005179e`; finding 351) are the image module
core/sound-watch (`runtime/platform/sound-watch`). Its two due entries (`src-lock-capture.s`: `0x4002e348` and `0x4002e5c2`,
findings 347 and 385) are core/lock-watch (`runtime/platform/lock-watch`). The register use and the replayed stock instructions
are unchanged. The entries call C dispatchers whose clients are optional symbols:

| Stock event | CANOPY's client (as before) | RATTLE's client |
| --- | --- | --- |
| Sound load, before the stock body | `ip_sa_load_begin` (48 payload bytes of the frame), then `ip_sound_begin` | `rattle_sound_load_begin` (16 bytes after CANOPY's), between the two |
| Sound load, after it | `ip_sa_load_end`, then `ip_sound_end` | `rattle_sound_load_end`, between the two |
| Sound writer, after the stock body | `ip_sa_saved` (may refuse: result 0) | `rattle_sound_saved` (step 4d), after CANOPY's |
| Sound initializer | `ip_sa_reset` | `rattle_sound_init` |
| Machine-type write | `ip_sa_reset` | none: stock keeps a Sound's Track FX |
| Due event, both paths | `ip_lock_capture(track, lock list)` | `rattle_due(track, event, path)` (steps 4e and 4f) |

core/instrument-play requires both modules and keeps its C and its seam forwarders. The instrument seam (`seam.toml` version 8)
did not change, so the image needs no new `services/instrument.dks`. The long-copy filter is where it was (core/copy-watch's
length test and `sound-assoc.c`'s range and page tests).

**The stock writer returns a C bool.** Only the low byte of d0 is defined: a direct call and the call through the entry gave the same
low byte and record bytes while the upper bytes differed. The callers test the low byte; CANOPY's clients already did.

**Proof.**
- Host dispatch (`runtime/platform/{sound,lock}-watch/tests/dispatch.test.ts`): with both clients, each alone and none, the calls,
  their order and arguments, and the writer's result.
- ColdFire emulator (`tests/patchkit/test_sound_watch_cf.py`, the real 1.17 loader and writer on synthetic RAM records): through the
  entries the loader gives the stock result and Sound bytes for an accepted and a refused record, and the writer the stock record
  bytes and result. The clients are called in order with the destination, the record and the result, and RATTLE's 16 bytes survive
  CANOPY's 48 and the stock body.
- Emulator A/B (`runtime/platform/sound-watch/tests/watch.device.test.ts`): an image with core/instrument-play and no service
  file, so CANOPY's image part runs (its Sound store, `sound-persist.c`) and nothing else of CANOPY. The stock panel plays trigs with a
  trigless lock trig, pastes a track Sound, changes a machine, saves and loads a +Drive preset and a pool Sound, and saves the project.
  The same test ran on the image before the move (fd5388e9b) and after it. Every step gave the same CANOPY store words
  (`ip_sa_info`: the store made by the first Sound load, 524 temporaries), the same Sounds in the live kit and the same machine types.
  Only the count of long copies and fills differs, by a few dozen in about 26,000, as it does between two runs of the same image.
  The new counters show each hook at work:

  | Step | Loads | Writes | Type writes | Due, path 1 | Due, path 2 |
  | --- | ---: | ---: | ---: | ---: | ---: |
  | boot | 2,192 | 4,400 | 0 | 0 | 0 |
  | trigs played | 2,192 | 4,400 | 0 | 1 | 51 |
  | machine change | 2,192 | 4,409 | 1 | 1 | 51 |
  | +Drive save, load | 2,195 | 4,413 | 1 | 1 | 51 |
  | project save | 2,195 | 8,801 | 1 | 1 | 51 |

  The boot loads every kit-track and pool Sound once (129 x 16 + 128 = 2,192). The project save writes each of them twice. No step
  called the Sound initializer. Evidence: `out/sound-watch/counters.json`.
- The owner's image set (`patchkit apply` with the modules of the installed images) applies with the two modules, with and without
  core/rattle.

**CANOPY's own device tests cannot run on this branch [O].** `persistence.device.test.ts` of
`modules/machine/digikit/canopy/tests` fails before the move (fd5388e9b) and after it, at the first read of the instrument service's
symbols. A boot of the same selection shows why: the runtime refuses `canopy.dkm` (result -73, boot detail E_MISSING with the name
hash of `track-keyboard`), because the track keyboard service does not load beside `instrument.dks` and `machines.dks`. ARENA
(442,656 bytes free) and STAGE (109,568 for a 99,628-byte file) have room. The service files and the port file rebuilt from this branch
are byte-identical to the ones on the card, and the track keyboard service loads in RATTLE's tests without CANOPY. The cause is
open. `canopy-plock` and `canopy-lock` of `tests/regression/runtime` need proof images (`out/patch/canopy-multi-release.syx`) that
no longer exist. The CANOPY ColdFire tests of `tests/patchkit` (`test_canopy_sound_load`, `test_canopy_load_bracket_cf`,
`test_canopy_copy_guard_cf`) pass with a `cf_script` built in this worktree.
