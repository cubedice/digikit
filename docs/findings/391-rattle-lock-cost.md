# 391. RATTLE step 4h: what the locks and views cost, and the install

Step 4h of the [RATTLE plan](../plans/rattle-track-fx.md): the cost of steps 4f ([finding 389](389-rattle-parameter-locks.md)) and
4g ([finding 390](390-rattle-lock-views.md)) on the owner's image set, a dense pattern, the fix that measurement led to, and the
install of the branch on the owner's Digitakt II rehearsed in the emulator. Digitakt II OS 1.17, 2026-12-03. Marks as in
`docs/FINDINGS.md`: **[D]** measured once with `patchkit apply`, on the host or in the emulator; **[O]** open: nothing here ran on
hardware.

## The owner's image set [D]

`patchkit apply` of the hardware set (core/rows, dyndsp, dynfx, ui, health, input, instrument-play, loop-storage, pattern-position,
loop-display, phrase-ui, track-keyboard, relay-track, rattle) on DT2 1.17, then `preflight`: OK at every step.

| | main `3833e5c8b` | step 4f | step 4g | with the fix below |
| --- | ---: | ---: | ---: | ---: |
| cf.expansion used of 1,396,736 | 553,892 | 571,572 | 572,260 | 595,540 |
| container (free) | 1,638,976 (446.9 KB) | 1,642,656 (443.3 KB) | 1,643,024 (443.0 KB) | 1,643,088 (442.9 KB) |
| `dsp.l1` of 114,688 | 4,560 | 4,560 | 4,560 | 4,560 |
| `dsp.l2` of 922,756 | 658,972 | 658,968 | 658,968 | 658,968 |

- **core/rattle's ColdFire object** (main, then with the fix): text 12,808 and 18,906 bytes, rodata 170 and 251, data 17 and 18, bss
  24,791 and 59,978. The bss is the three `RTLK` buffers (3 x 11,626) and the lock state (the played values without locks, 192; the
  locked mask, 16; the counters and the trace). core/track-keyboard's object: +256 bytes of text.
- **The DSP**: no DSP code changed in steps 4f to 4h (core/rattle's `rattle-dsp` and `rattle-l1` objects as on main), so PM and DM are
  main's and the rig figures are step 4e's (finding 388): an idle block 159 rig instructions, a block with an update +611, the cook 214
  on the SHARC. A lock adds no work of its own: a locked trig whose values differ from what the track plays sends one step update, as a
  trig of another Sound does.
- **The link**: the frame region is step 4e's (48 bits, finding 388); core/dsp-link's chunk payload stays 15 words (largest transfer
  122,880 words).

## A dense pattern [D]

Every step of 16 tracks locked in all three of RATTLE's lanes: 48 lanes of the pattern's 80, 32 left for stock locks.

- **On the card**: `RTLK` is 11,626 bytes (the tag and length 6, the version and count 2, 48 dense lanes of 242, the CRC 2) in the
  12,288 bytes of the 48 lock entries it leaves unused. The host test round-trips it into an empty pattern.
- **The build, measured** (the emulator's instruction count; PC probes at `rattle_lock_entry`, `write_record` and
  `dkrt_irq_restore` in the track keyboard's working-copy writer, 2 s after a held turn; a scratch probe, not committed): step 4f
  built `RTLK` with interrupts masked, as the track keyboard's writers held them for the record write: 8,619 instructions for one
  lane, **1,040,100 for the dense pattern**, several milliseconds on the DTII's ColdFire, during which no block interrupt runs.

## The fix: `RTLK` built with interrupts enabled [D]

Both writers of the track keyboard now build the entry before they mask interrupts (`track-pattern-fw.c` `extra_entries`), each in a
buffer of its own: the save hook runs in the firmware's save task, the working-copy writer in the UI task, and the one can preempt the
other. The loader reads into a third buffer. The scans test a code without dividing and the CRC goes a nibble at a time (step 4f).

| `RTLK` in the working-copy writer | one lane | 48 dense lanes |
| --- | ---: | ---: |
| interrupts masked (step 4f): the build | 8,619 | 1,040,100 |
| interrupts masked now: the write | 2,746 | 8,629 |
| the build now, interrupts enabled (instructions elapsed, the interrupts that ran meanwhile included) | 8,619 | 2,213,700 |

- The emulator tests of step 4f (`rattle-locks-store` and `rattle-locks-cold`: the working copy, the restart with the boot record
  writer alone, the project save and a cold boot) and the track keyboard's storage and working-copy tests pass with it (the runs below).
- **Still masked**: the load's rebuild (`rattle_lock_load`, at a project load or a pattern reload from Temp), which writes the lanes,
  the lane map and the counts while the sequencer can read them. The following reload measurement covers this path.

## Shorter masked reloads [D]

A paired DTII OS 1.17 ColdFire emulator call used the full RATTLE reload handler with
the same native record and RAM lock table on both sides. The dense pattern held all
48 RATTLE lanes and 32 stock lanes. The sparse pattern had three RATTLE locks in one
lane. The handler includes record extraction, CRC validation, decoding and
publication. The counts include the call's entry and return.

| Case | Baseline instructions | Updated instructions | Reduction |
| --- | ---: | ---: | ---: |
| One sparse lane | 3,337 | 2,383 | 28.6% |
| 48 dense lanes | 818,314 | 621,334 | 24.1% |

Both runs produced byte-identical native lane bodies, maps and counts. The loader
validates each lane's extent, checks whether the stock lane is available, and
decodes directly into it. The CRC folds one byte at a time and retains the
existing polynomial and stored representation. The lane bodies, map and counts
still publish within one interrupt mask.

The dense case still spends substantial time under the mask. These instruction
counts do not measure physical missed audio blocks or the Track Keyboard's
separate save and load work.

## The install, rehearsed [D]

The owner's DTII runs `a76201ddc1e15df9` (PR #57, runtime 0.14.1, header v3) with seven modules (canopy, overloop, remote, prism,
relay-machine, debug, ascend). This branch (on main with the upstream integration, runtime 0.15.0, header v4) changes the image and all
14 files of the install set. The build applies the device-only 464 KiB arena overlay in a throwaway worktree (never committed); the
install folder is `~/digikit-data/out/dt2-install-20261203-rattle-locks` (image `6289309d2b509b43`, built with the seam fixed). In the emulator:

- **The new image on the device's store after the install**, with the owner's settings record: the seven modules loaded and active,
  no fault, CANOPY published, the RELAY machine's type 17, the track keyboard bound, every settings entry as before. ARENA 437,088 of
  475,136 (largest free 13,168; debug.dkm loads), PACKAGE 454,888 of 454,896 (the placed size, its block rounded to 16), DSP_AREA
  239,296 of 524,224.
- **The old image with the new files staged** (between staging and the flash): it boots without a fault or a crash; CANOPY, Overloop,
  Remote, PRISM and the RELAY machine are refused for their services (`E_MISSING`), ascend with `E_PLAN_FIT`, debug loads.

## The runs [D]

On the branch with the fix of `RTLK`, in one Nx run (`nx run-many -t test-device` over core/rattle, core/sound-watch, CANOPY's eleven
files, the track keyboard's twelve and the RELAY machine's): 33 of the 35 files passed, `rattle-locks` among them (both halves; then
one file, split since: below).
Two failed:

- `rattle-ui-sends.device.test.ts` at its boot: the defect of the instrument seam below.
- `rattle-facts.device.test.ts` (step 4a's facts of the stock, finding 385) on two of its facts that step 4f changes on purpose: it
  planted lane values whose low byte is not 0, which RATTLE now plays as its codes (the PCM changed), and it expected the save to write
  the lanes of 69 and 70 as ids 0 and 1, which RATTLE's lane writers now write as unused entries. The test now plants values of the
  stock's form (`x << 8`) and expects the lanes of 69 and 70 unused; the stock facts it proves are unchanged.

With the seam fixed, the same Nx run again: 34 files pass, `rattle-locks` and `rattle-facts` among them. `rattle-ui-sends` did not
start in it (its dependency, the pack of `test/dyn-fx-gain-both`, read `machine-hooks-st.dko.json` while a parallel task rewrote it:
"EOF while parsing"); run alone through Nx it passes (the boots, the send cells and the held trig of step 4g).

**The lock tests in seven files.** `rattle-locks.device.test.ts` ran its sections in a row on one emulator with the SHARC core, about
16 minutes. It is now seven files on a shared rig (`tests/locks-rig.ts`) that Nx runs in parallel; each makes the locks its sections
need with the panel actions that made them in the one file (the held turns, the live recording), and every check and screenshot is
kept: `-held` (the held turns and the playback frames), `-copies` (the trig copy), `-pattern` (track and pattern copies), `-live`
(live recording and the 80 lanes), `-store` (the preset save, the working copy, the restart), `-cold` (save, cold boot, load) and
`-canopy`. `-held`, `-copies` and `-canopy` keep the SHARC (the TX frame of each DSP block; the stock OVER lock, which a held turn
recorded as 0 without the DSP; CANOPY's DSP part); the other four check only ColdFire state and run without the DSP, which their checks
pass the same and which halves their time. All seven in one Nx run: 500 s of wall time, about 100 s of it the cached dependencies;
the files took 52 s (`-live`), 83 (`-pattern`), 84 (`-copies`), 94 (`-cold`), 101 (`-store`), 133 (`-held`) and 399 (`-canopy`). Each alone,
fresh: 46, 77, 74, 87, 95, 122 and 399 s. `-canopy` is the critical path, as long alone as beside the others: one boot of CANOPY on
the SHARC, its admission and its recorded lock, as in the one file.

Host: the rattle host tests (17), the Python tests of the task (111) and the seam's, `catalog-check`, `gen --check`,
`objects-check`, layercheck, `pnpm lint`, the C format and the device literals pass, and the gate's test level
(`node tools/nx/gate.mjs --level test` against origin/main) passes; it first failed on `fixed-waits`, the six settles step 4g's
held trig adds to `rattle-ui-sends.device.test.ts` (the baseline now has them).

## Found on the way: legacy DSP loads waited forever without the instrument service [D]

`rattle-ui-sends.device.test.ts` (step 3, extended in 4g) failed at its boot on this branch: its modules (test/sine and the send
effect) stayed DSP_LOADING. The cause was the fork's own seam between core/midi-events and `services/instrument.dks`, not RATTLE;
RATTLE exposed it by requiring core/track-keyboard:

- core/track-keyboard requires core/midi-events, whose forwarders into `services/instrument.dks` include `mi_registry_reply` and
  `mi_registry_expect_session` (`runtime/platform/midi-events/src/cf/seam.s`, generated from `services/instrument/seam.toml` by
  `services/instrument/tools/seam.py`; fork-image-diet section 9.2). With core/dsp-link the image then has all six providers of the
  runtime's V2 instrument coordinator (`DKRT_INSTRUMENT_BINDING`: attempted 1, mask 63, bound 1), and the coordinator binds.
- Without `instrument.dks` loaded, the forwarder of `mi_registry_reply` answered -1 (its absent answer in `seam.toml` was `minus1`).
  The snapshot contract of `Providers::bind` (`runtime/core/sdk/src/instrument_provider.rs`) is 16 for a complete copy, 0 when
  unavailable, -1 for an invalid capacity and -2 when boot trust is lost. The coordinator's boot check (`check_boot`) took the -1 as
  a provider failure and blocked for good (`DKRT_INSTRUMENT_SESSION` phase 5); a blocked coordinator answers `LegacyPolicy::Pause`,
  and the DSP loader (`dsp/mod.rs` `step_with`) never started a legacy DSP part: no transfer was ever submitted (`dl_link` all zero).
- Measured before the fix: an image of core/runtime, rows, dyndsp, dynfx and track-keyboard at main's objects stalls the same way;
  without core/track-keyboard the same module is ACTIVE; with `services/track-keyboard.dks` on the card it still stalls.
- On the DTII: the installed image has core/track-keyboard since 2026-11-24, so a selection without CANOPY and the RELAY machine (the
  modules that load `instrument.dks`) would have left every legacy DSP part loading. The owner's selection has both.
- **The fix, in this branch**: `seam.toml` gives `mi_registry_reply` the absent answer `zero`, as the contract says, and the
  generator rewrote `seam.s` (one instruction). `mi_registry_expect_session` keeps `minus1`: its contract
  (`instrument_coordinator/session.rs` `begin_session`) takes 0 as armed and -2 as lost boot trust and blocks on any other answer,
  and the image's own implementation (`mt_reply_guard_expect`) answers -1 for arguments it refuses; without the service no session
  can be armed, so a refusal is right, and the coordinator asks only once a V2 instrument's load has started.
  `tests/patchkit/test_instrument_service_seam.py` checks both absent answers against the SDK's contract.

## To measure on the DTII [O]

1. **DSP load with locks playing**: debug module, PROFILE_DSP op 1 (start) then op 0 (get), rows 12 to 15 (finding 383): RATTLE on
   16 audio tracks, a pattern with a RATTLE lock on every trig of every track, against the same pattern without them. Expected: the
   per-block figures of step 4e, with more updates (rows 12 and 13: cycles per call).
2. **The build of `RTLK` on the ColdFire** (now with interrupts enabled): the dense pattern above (or the owner's busiest), then a held
   turn of RAT (the working copy rewrites the pattern two seconds later) and a quick save (FUNC + SETTINGS, YES: the save hook). Listen
   for a click and read the DSP stats for late or missed blocks across both moments; compare with the same pattern with stock locks only.
3. **The load's rebuild** (still masked): the dense pattern saved, then the project loaded and the pattern reloaded from Temp (FUNC +
   NO) while another pattern plays. Listen for a click; if there is one, the rebuild moves out of the mask as the build did.
4. **The views**: a held trig on the extension page and in the detail view, a page reload, the trig copy, paste and clear with FX held:
   as in the emulator.
