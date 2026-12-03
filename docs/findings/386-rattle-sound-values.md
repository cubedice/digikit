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

**CANOPY's own device tests booted a stale image.** They failed on this branch because they never ran on its image. CANOPY's tests
take a ready-made image (`prepareRuntimePlanListedOffline`: the roots `core/instrument-play,core/track-keyboard,core/health` of
`tests/regression/runtime/image-roots.json`, copied from `dist/bytes/images/dt2/fork-instrument-play-track-keyboard.syx`), and only
`patchkit:device-images` (`tools/nx/device-images.mjs`) writes that file. In this worktree it dated from 2026-12-01 10:45, before
this branch. Its `tk_image` table (core/track-keyboard) had seam version 12 and 71 words, but `services/track-keyboard.dks` needs
version 14 and 107 words. The service's `setup` refused the table (`E_NO_REGISTRY`). The loader reports any failed `init` of a file
as `E_INIT` (`loader/load.rs`), so the runtime's ring said `provider trac res -9 E_INIT`. It said so at every boot, also the first
one with no module selected: the track keyboard did not run in any of these tests. CANOPY needs the service, so the boot refused
`canopy.dkm` (-73, `E_MISSING` with the hash of `track-keyboard`). It then took down the instrument and machines services, which no
other package needed, hence "service instrument is not in the load table". RATTLE's tests and `watch.device.test.ts` build their
image when they run (`prepareRuntimePlanModulesOffline`), so they were not affected. After `node tools/nx/device-images.mjs` the
same boot has the v14 table and loads the port file, machines, track keyboard, instrument and `canopy.dkm` (result 0). No source
changed. `persistence`, `pattern-copy`, `copy-handoff`, `sound-transfer` and `track-keyboard` of `modules/machine/digikit/canopy/tests`
then pass on this branch (2026-12-02, at 2769be496). `canopy-plock` and `canopy-lock` of `tests/regression/runtime` need proof
images (`out/patch/canopy-multi-release.syx`) that no longer exist. The CANOPY ColdFire tests of `tests/patchkit`
(`test_canopy_sound_load`, `test_canopy_load_bracket_cf`, `test_canopy_copy_guard_cf`) pass with a `cf_script` built in this worktree.

**Why the images were stale.** The Nx project graph fails, so no `nx run` has reached `patchkit:device-images` since then. The cause is
`tools/nx/modules.mjs`: it refuses a project whose device tests have no `metadata.runtimeAcceptance` record. On this branch three
projects have none: `tests/fixtures/modules/rattle-probe` (since 6582ca47d), `runtime/platform/rattle` (since 25c206e9b; its
two untracked tests count too) and `runtime/platform/sound-watch` (since fd4b3ca4f). In this worktree there are also three
ignored files in `runtime/platform/track-keyboard/tests/out/` (2026-12-01 10:51). The plugin's test glob finds them although git
ignores `out/`. With placeholder records for the three projects and that folder moved aside, `nx show project patchkit` builds the
graph (both undone). Until the records exist, run `node tools/nx/device-images.mjs` after a change to an image module, and
before a test that takes a listed image.

## Step 4c: the values with every Sound in RAM

**The store** (core/rattle `src/cf/store.c`), in bss: one slot of 8 bytes for each kit-track Sound (129 kits of 16) and each pool
Sound (128), 2,192 slots, and 256 temporaries of 20 bytes for Sounds copied elsewhere, 22,940 bytes with the page marks. A slot holds
DRIVE, TONE, SAG, CAB, OUT, ROUT, RAT and a set flag; all zero means the initial values. A temporary is sealed with the hash of the
copied Sound's first 0x140 bytes (header, parameters, machine fields and name) and used only while that hash matches. The code
follows CANOPY's `sound-assoc.c` but is a copy: CANOPY's slot carries the sequence number its instances follow (`sa_seq`, `sa_put`,
words of the instrument seam's image table), and RATTLE's slot is the payload alone, so a shared version would have changed
installed CANOPY code and the seam.

| Stock operation | Path | RATTLE |
| --- | --- | --- |
| a copy of whole Sounds (a kit, a track Sound, the pool, a clipboard, an undo buffer) | core/copy-watch, `rattle_copied` | carries the values; into memory with no slot, a sealed temporary |
| a fill of whole Sounds | core/copy-watch, `rattle_cleared` | none |
| the Sound initializer | core/sound-watch, `rattle_sound_init` | none |
| a successful Sound load | core/sound-watch, `rattle_sound_load_*` | the record's values: none until step 4d |
| a machine-type write | none | kept |

The first call of any client reads the kit table and pool literals (`cf.project.site.kit_table_lit`, `sound_pool_lit`) and then
asks core/copy-watch for every long copy and fill (`cw_long_watch`). The filter of `sound-assoc.c` keeps a copy that touches neither
a slot nor a page holding a temporary to a few compares.

**The live kit is `*0x80004704`.** The views edit the track's Sound at `*0x80004704 + 0x34 + 0x450 t`, as finding 61 found for the
fx pages. The object that `cf.project.fn.active_kit` returns is the project's Kit, whose tracks give their Sound through a getter
(CANOPY's `sound.c`); the first build used it as a kit-table address, so its edits found no slot. Until step 4e `rattle_follow`
sends a track the values of that Sound through the window-5 link when they change.

**The values do not reach the card yet.** A successful Sound load clears them, since no record has a RATTLE payload before step 4d:
the boot's project load (2,192 Sound loads), a kit reload, a +Drive load and the temporary kit of the page and sound reloads.

**What went.** The 18,692-byte heap store of step 4, the `RTTL` entry with its writer and reader (core/track-keyboard's save,
working-copy and load hooks), the calls of the pattern reset and track clear hooks, the playing-table follow and the pattern
working-copy write. The typed entries after the track keyboard's `TKPT` record stay, for RATTLE's lock entry (`RTLK`, step 4f).

**Proof.**
- Host (`runtime/platform/rattle/tests/cf.test.ts`, the store through the real dispatch of `copy-watch.c` and `sound-watch.c`):
  nothing before the literals hold the store's bases; the slots of the kit table and the pool and nothing else; a value, the initial
  values as none; kit and Sound copies; a clipboard's sealed temporary giving the copy-time values, a broken seal giving none, a
  change past the sealed bytes keeping it; a kit through a kit-sized clipboard and an undo buffer; the pool; fills of a kit and of a
  clipboard; the initializer clears, a machine-type write keeps, a successful load clears and a failed one keeps; a load into memory
  with no slot drops its temporary; a long copy away from every Sound passes, a short one is not seen; the 257th temporary evicts
  the oldest; the follow of the live kit and a view's edit.
- Emulator (`runtime/platform/rattle/tests/rattle-values.device.test.ts`, image core/rattle and core/health with `fx.dks`; it
  replaces `rattle-persist`). Results in `out/rattle-values/values.json`:
  - The boot loads 2,192 Sounds and leaves every slot empty. About 26,000 long copies and fills pass the filter by then.
  - The views put RAT 100 and DRIVE 90 into kit 0's track 1 Sound, and the DSP takes them.
  - A track Sound copy (TRK + TRIG 1 + RECORD), then RAT 50 on track 1, then the paste onto track 2 (TRK + TRIG 2 + STOP): track 2
    has RAT 100 and DRIVE 90 through one sealed temporary, track 1 keeps 50, and the DSP follows track 2.
  - A machine change on track 1 (type 0 to 1) keeps RAT 50 and DRIVE 90.
  - A pool save of track 1 fills pool slot 001's values. After RAT 20 on track 1, the pool load onto track 3 gives track 3 RAT 50.
  - A pattern copy of A01 and its paste onto A03 carry each track's values with the kit (kit 2's tracks 1 to 3: RAT 20, 100 and 50),
    and the DSP follows. The undo leaves kit 2 without values, and a second paste brings them back.
  - The page's copy and paste carry H alone (track 4: RAT 20, DRIVE 40), and a repeat undoes it. The clear sets RAT 0 and keeps
    DRIVE, and a repeat undoes it. Randomize leaves the values.
  - A +Drive save of track 1 and its load onto track 2 go through the Sound loader (3 loads), and track 2 has no values after it, as
    expected before step 4d.
  - No step called the Sound initializer (0 initializations), as in step 4b's runs. The Sound init is proved on the host only.
- `rattle`, `rattle-link`, `rattle-ui`, `rattle-ui-sends` and `rattle-facts` pass: the L1 boot and region, the window-5 records, the cell, the detail view, a track
  change, the trig-held turn, the cell beside send cells and step 4a's lane facts. Step 4b's `watch.device.test.ts` passes again with
  this step's core/copy-watch. The known failures of `track-clipboard.device.test.ts:61` and `trig-clipboard.device.test.ts:84`
  (core/track-keyboard) are unchanged: the same lines and messages before and after this step.
- The owner's image set with core/rattle applies: cf.expansion 541,704 of 1,396,736 bytes (step 4: 519,304).

## Open [O]

- Hardware.
- ~~The `runtimeAcceptance` records of core/rattle, core/sound-watch and test/rattle-probe~~: added in c0fd8f067 (with core/lock-watch, core/rattle and core/sound-watch among the fork adapters of `tools/nx/modules.mjs` and the owner-selected excludes of `tools/nx/runtime-areas.json`); `nx show project patchkit` builds the graph again.
- A stock path that calls the Sound initializer, in the emulator.
- The values on the card: step 4d, [finding 387](387-rattle-card-values.md).

