# Upstream merge of 2026-12-02 (upstream `362bc6df4`)

The fork (`main`, `1fbcdb739`, after RATTLE in #57) takes upstream `main` at `362bc6df4`: upstream's #888 to #953, 409 commits past the
last integration (`f99590d23`, fork PR #52). Branch `integrate/upstream-362bc6d`, tree `~/digikit-up-362bc6d` on the WSL disk. Nothing is
pushed or installed.

Upstream's #948 ("Extensibility phases 1-2", `7f4e21b2f`) rewrote the contract between modules, services and the runtime: the header
table of every package is version 4 only (`dkneeds` became `dkheader`), admission goes through a resource ledger of pools, a service
declares its record kinds and pools in its manifest, the platform's tables (machine types, parameter rows, key subscribers, LFO waves) have
one owner, and the runtime is 0.15.0. The owner chose (2026-12-02) to take all of it and port the fork, in two stages, so that the history
stays bisectable:

1. **Stage 1**: upstream through `1fbdc20ac` (#941), the 344 commits before #948. Done, green.
2. **Stage 2**: #948, the port of the fork to the new contract, then the 34 commits after it (65 commits with #948's own). Done, green,
   with the package block raised to 456 KiB (the owner's decision of 2026-12-03).

## Stage 1: upstream through `1fbdc20ac`

Upstream's work in this range, as far as it touches the fork: the test architecture (the gate's host and device chains overlap, the
`-all` twins are gone and the full tier runs `test-device` with `DIGIKIT_TIER=full`, the per-test reporter and history, the emulator
snapshot store, the read audit), `TESTING.md` cut down to day-to-day testing with its tool sections moved into the packages' READMEs,
Syntakt work (`core/sdhc-large`, the project service), the Workbench lifecycle, `core/ui` retiring a module's menus (#897), `core/usb-bulk`
and `core/usb-bulk-audio` in the `emulator` set, and `wb screen` in place of `tools/device/dkscreen.py`. The system package's code is the
same as on `main`.

### The merge (`8c0d9a664`)

26 conflicts:

- `devices/digitakt-ii.toml`: upstream's `emulator` set (with the two USB modules) and its comment; the fork's `relay-track` set and its
  hardware sets as they were. `default_modules` went upstream.
- `ports/fw/mem.toml`: the firmware's free has both new users (`core/ui`, upstream's menu retire; `core/services/track-keyboard`).
- `ports/dt2-1.17.toml`: both new anchors (the fork's `cf.project.site.sound_pool_lit` and `track_clear`, upstream's
  `cf.project.value.rec_base`).
- `runtime/core/tests/lfo/project.json`: upstream's record (the debug module as `incidental`, which is what the fork's extra
  `implicitDependencies` entry did).
- `tools/project.json`: the integration target keeps the fork's `PATCHKIT_BIN` and takes upstream's `--gate skip` and `origin/main`.
- `tools/patchkit/pk_modcheck.py`: upstream's target names (`test-device`, no `-all` twin), its full tier and `--skip-nx-cache`; the
  fork's parallel owners (no `--parallel=1`).
- `tools/device/dkscreen.py` and its test: deleted, as upstream did. The fork's reassembly of a screen reply that WinMM delivers in
  1024-byte pieces moved into `tools/device/devprobe.py`'s screenshot, the one rtmidi screenshot left, with its test
  (`tests/digikit/test_devprobe.py`).
- Docs: `docs/FINDINGS.md` (both sides' rows), `docs/DEVELOPMENT.md` (upstream's new references, the fork's listening tools);
  `docs/TESTING.md` is upstream's shorter file with the fork's own paragraphs applied again, three of them (the V2 instrument and
  `rig_skip` rules of the conformance suites, `module:check` running owners through Nx, the `peak-frame` and `stereo-correlation` check
  kinds) in `packages/sharc-rig-kit/README.md`, where upstream moved those sections.
- 13 generated objects, the two boot-effects snapshots, `ports/bindings/reference.json` and the device-literal and fixed-wait baselines:
  upstream's side in the merge commit, regenerated in the next.

### After the merge

- `345853f03`: `patchkit gen` (`ports/bindings/reference.json`), the objects (`patchkit build --tree runtime` and `--tree services`), the
  boot-effects snapshots (`UPDATE_GOLDENS`: flush and arena block sizes only) and the two baselines. RATTLE's ColdFire object is rebuilt
  with identical code (`patchkit objdiff`: 84 functions, 39 data objects).
- `e97734da1`: upstream's new setup-only path of the runtime rig calls the fork's `presetBaselines`, which takes the relaxed file-system
  flag; `devprobe.py` as `ruff format` writes it.

### Checks (2026-12-02, DT2 1.17 emulator; nothing ran on a device)

- **The PR job**: `DIGI_GATE_BASE=origin/main DIGI_NX_REMOTE=0 BENCHLOCK=0 node tools/nx/gate.mjs --level test` passes (75 affected
  tasks and the cached Rust tests; 3.8 min). `pnpm lint` passes. The first run found the two issues `e97734da1` fixes, and one test that
  needs `dist/native-target/nogen/release/patchkit` (a fresh tree's missing build, not the merge).
- **Device tests** (one Nx run, 14 files in parallel; the times are each file's tests under that load):

  | Test | Result | Time |
  | --- | --- | ---: |
  | `core/rattle` rattle-follow | pass | 298 s |
  | `core/rattle` rattle | pass | 42 s |
  | `core/rattle` rattle-ui | pass | 221 s |
  | `core/rattle` rattle-values | pass | 227 s |
  | `core/rattle` rattle-card (plain and CANOPY) | pass | 616 s |
  | `core/rattle` rattle-facts | pass | 186 s |
  | `core/sound-watch` watch | pass | 293 s |
  | CANOPY persistence | pass | 271 s |
  | CANOPY sound-transfer | pass | 453 s |
  | track keyboard panel | pass | 328 s |
  | track keyboard midi | pass | 75 s |
  | track keyboard working-copy | pass | 172 s |
  | RELAY pages (3 tests) | pass | 269 s |
  | `core/runtime-tests` modules-capacity (dt2) | pass | 38 s |

- `core/runtime:test-assembly` passes. `test_dsplink.py` 101 passed (89 s), `test_rattle_sound_sites.py` 9 passed (1 s),
  `test_sound_watch_cf.py` 1 passed (4 s, with `cf_script` built). `patchkit catalog-check`, `gen --check` and the objects check
  (`build --check --tree runtime` and `services`) pass.
- **Hardware fit** (`patchkit apply` of the 14 hardware modules, then `preflight`): PREFLIGHT OK, container 1,638,960 of 2,096,640 bytes,
  447.0 KB free; system package 405,544 bytes placed of the 409,600-byte block.
- **What an install of stage 1 changes against `main`**: the image (`core/ui`, upstream's menu retire) and `services/project.dks`
  (`project.dko.json` differs; `machines-peer` too, which the DT2 does not load). The system package's code, the other services, the
  fork's services and modules and every seam are unchanged (`patchkit objdiff`).

The emulator needs, in a fresh tree: `out/runs/patchkit/samples` (`tools.emulator.card_check.make_samples`), the shared `out/` data
(`cfdb`, `firmware`, `native`, `sections`, `snapshots`) and `DIGI_SHARC_CORE_STORE=$HOME/.cache/digikit/sharc-core-cache` (the store in
the git directory on drvfs refuses the rename that publishes a core library).


## Stage 2: #948, the port, the rest of upstream

The 65 commits past stage 1: #948 (`7f4e21b2f`, 31 commits) and the 34 after it (#945 to #953). The history keeps the steps apart:

| Commit | What |
| --- | --- |
| `2459959b2` | Merge upstream #948: conflict resolutions only |
| `d2183ced1` | Port the fork to upstream's extensibility contract |
| `45b78ac3d` | Raise the system package block to 456 KiB (the owner's decision) |
| `1ef7c37a6` | Merge upstream through `362bc6df4` |
| `524c0d3d4` | Regenerate objects, snapshots and baselines |
| `45f149e65` | Fix format and a test the port left |
| `7fcbbeb95` | Keep every platform module of the fork's image in the package graph |
| `f6127b852` | Claim no voice row for a V2 instrument's machine record |
| `0869831f7` | Read the view stack in the fork's `sessionRt` |
| `be7222efa` | Take the instrument's voice row out where machine records claim it (narrows `f6127b852`) |
| `659abaa60` | Wait for RELAY's tape region after a LEN turn, bounded |

### The merge of #948 (`2459959b2`)

56 conflicts, resolved without the port, so that the port is a commit of its own:

- `dkneeds` is `dkheader`: the fork's `instrument.rs` and `fixtures.rs` move with the crate; its V2 needs (`needs_of_v2`) stay beside
  upstream's `needs_of`.
- `sdk/sdk.toml`: the fork's internal machines queries (`dk_machines_planned_ids`, `dk_machines_id_taken`) beside upstream's renamed builder
  imports; the capacity kinds `INSTRUMENT_ROWS` and `INSTRUMENT_TRACKS` claim the instrument service's pools.
- `runtime/core/abi.toml`: upstream's `CAP_MAX` 32; the fork's package block, arena and stage.
- `core/rows`: upstream's 128 parameter rows (the fork needed 72).
- machines: upstream's row tables and list getter; the fork's SRC page extension (`mf_srcpage_ext`), its runtime queries and the sound
  hooks stay; the rank hook and the list sites went with upstream's getter.
- patchkit `dkm.rs`: the fork's served needs and instrument claims on upstream's v4 table writer.
- Generated objects, snapshots, bindings and generated SDK files: upstream's side, regenerated after the port.

### The port (`d2183ced1`)

- **CANOPY's instrument limits**: option (a). `services/instrument` declares the pools `instrument.rows` (8, the registry's `MAX_ROWS`)
  and `instrument.tracks` (4, `IP_INSTANCES` of core/instrument-play) as numbers in its manifest, with a host test that holds them equal
  (`services/instrument/tests/pools.rs`). An `init` limit would not do: the ledger declares such a pool with limit 0 until the service's
  start, so CANOPY would be refused at the plan. The packer writes CANOPY's claims on them (`instrument.rows` 1, `instrument.tracks` 4);
  a claim a module states replaces the inferred one of its pool. The rule of one instrument file a boot stays the host's own check. The
  capacity kinds `INSTRUMENT_ROWS` (18) and `INSTRUMENT_TRACKS` (19) name the pools; `HEAP` stays 20.
- **`runtime/core/fit/src/lib.rs`**: the fork's `CAPK_INSTRUMENT_*` lines stay; they no longer feed an admission (upstream's ledger
  admits), only the DIGIKIT menu's fit verdict and the live capacity check, which upstream keeps on `dkrt_fit`.
- **The machine-type lookup**: `dk_machines_id_taken` reads the owner of a row from upstream's machine-type table (`RowTable::consumer`,
  through a shared copy of the table that `start_in` opens and `stop` closes) and the row's name from the image, the rule it had;
  `dk_machines_planned_ids` and `MF_EXT` (CANOPY's SRC pages and MOD routes, `mf_srcpage_ext`) are unchanged.
- **Modules**: CANOPY, RELAY, Overloop and PRISM use the renamed imports and pool-named `[uses]`; Overloop claims `fx.param_rows` 5 and
  PRISM `fx.param_rows` 1 and `fx.send_rows` 1 (the rows their builder calls take).
- **Hosts**: the Python and TypeScript fork code (`pk_modcheck.py`'s instrument needs lines and real-DSP measuring boot, `fit.ts` and
  `dkneeds.py`'s `INSTRUMENT_*` fields) came through the merge as they were; `dkproto.py` has the instrument kinds' pools; the
  `settings-retry` host test builds `dkheader`; the design notes name `dkheader`.
- RATTLE, sound-watch, lock-watch and dsp-link needed no change.

### The package block (`45b78ac3d`)

The merged system package needs more than the fork's 400 KiB block: against the package at `f99590d23` (303,451 bytes of sections), the
fork adds about 70.5 KB (its instrument host) and #948 about 47.1 KB (the ledger, the platform tables, wider boot tables: `provider_max` 8
to 12, `boot_table_max` 896 bytes for each of `selection + provider_max` packages). **The owner chose (2026-12-03) to raise
`PACKAGE_BYTES` to 466,944 (456 KiB)**, over taking bytes out of the package. `patchkit syspkg build` refuses a package over the block
while any device with the runtime has static buffers (the Digitone II). The Digitakt II claims only the placed size, rounded up to 16,
from the firmware heap, so the constant does not change what it takes; the Digitone II's static reserve grows by 57,344 bytes.

The package at the branch head: **454,888 bytes placed** (image 360,296, bss 94,560), 12,056 under the block. Upstream's own package is
383,192 placed at `362bc6df4`.

### The rest of upstream (`1ef7c37a6`) and after

- Conflicts: `docs/FINDINGS.md` (upstream's row of finding 186 in the fork's list), `tests/patchkit/test_patchkit_expansion.py`
  (upstream's cave bound, the cave use of `core/rows` equal to `core/expansion`'s own, replaces the fork's fixed 76-byte bound for the
  same growth of the loader) and the two runtime objects.
- `524c0d3d4`: the runtime objects, the boot-effects snapshots (flush and arena block sizes only) and the device-literal baseline (the
  fork's files again, `dkneeds` renamed). `patchkit gen` had nothing to write.
- `45f149e65`: rustfmt over the port (objects rebuilt for their source hashes; code identical by `patchkit objdiff`), and the fork's
  SRC-page start test of the machines service starts it the way upstream's tests do (`start_in_as_service`: the core issues a table
  handle only while a provider starts).
- `7fcbbeb95`: **a fix the seven-module boot found.** Upstream's package graph meets a `requires` of a platform module (an adapter of the
  image) from the image's `platform_set` entry, which the runtime read into a set of at most 32 capabilities: the six services built into
  the runtime, then the adapters, dropping the rest. The fork's DT2 hardware image has 30 adapters, so the last four
  (`core/instrument-play`, `core/phrase-ui`, `core/relay-track`, `core/track-keyboard`) were dropped and the boot plan refused CANOPY,
  PRISM and the RELAY machine with `E_MISSING`. `PLATFORM_MAX` is now an `abi.toml` budget of 64 (256 bytes more package bss);
  `patchkit apply` refuses an image whose adapters do not fit, and `packages/patchkit/tests/platform_set.rs` holds every patch set of every
  device to it (the DT2 `canopy-overloop-prism-relay` set has 29). The test would have failed on the old budget (26 adapters).
- `f6127b852`: under upstream's ledger every machine record claims a voice row (`machines.voice_rows`) except a peer voice's. CANOPY's
  machine record plays in core/instrument-play and takes none, so the claim showed a voice row CANOPY does not use and kept it from
  another module (CANOPY's needs device test: `VOICE_ROWS` 1 used, 0 needed). The packer writes a claim of 0 for a DSP section of V2
  instruments, which replaces the record's claim; a claim of 0 is not written. `be7222efa` narrows it (below).
- `0869831f7`: upstream's menu flows (stage 1, `d41ce548b`) end a view-changing key on the firmware's view stack; the fork's `sessionRt`
  (the wait API over a session a test started itself) now has the view stack reader `withWaitApi` has, so CANOPY's needs test opens the
  DIGIKIT menu again.
- `be7222efa`: `f6127b852` also stopped `table_with_needs` from writing any claim of 0, which upstream writes. The voice row now leaves
  where it is made: the header table's derived `machines.voice_rows` claim counts a module's machines less its V2 instruments
  (`instrument = true`), and `merged_claims` leaves out a 0 as it always did; `table_with_needs` is upstream's again. A stated 0 never
  reached the table of a module in either version (upstream's `merged_claims` drops every 0 before the writer), and a written 0 would be
  a want of 0 units on a declared pool (`pool_sheet.rs`): it fits, starts no service and adds nothing to the capacity report. Packs of
  tb303, the fadedlimes analog, pd and bd, pluck, shot, freqshift, ascend, CANOPY, RELAY, Overloop and PRISM are byte for byte what
  `f6127b852`'s packer made, and their header tables equal those of upstream `362bc6df4`'s packer (`patchkit decode --json`; their
  ColdFire images differ from upstream's by the fork's linker, as before this integration).
- `659abaa60`: the RELAY pages test waited a fixed 35 ms (120 ms for the page-2 trim and the restore) after a LEN turn before it read
  the tape's region word, and failed under load (below). It now waits for the word, bounded at 500 ms.

### Checks (2026-12-03, DT2 1.17 emulator; nothing ran on a device)

- **The PR job** at `659abaa60`: `DIGI_GATE_BASE=origin/main DIGI_NX_REMOTE=0 BENCHLOCK=0 node tools/nx/gate.mjs --level test` passes
  (77 affected tasks, then the Rust tests; 2.6 min). `pnpm lint` passes. The first runs found what `45f149e65` fixes (rustfmt, the
  machines start test) and two device names in new test lines (folded into their commits).
- **Device tests** (one Nx run, 35 files in parallel; the times are each file's tests under that load): every RATTLE, CANOPY,
  track-keyboard and RELAY device test, sound-watch and modules-capacity.

  | Test | Result | Time |
  | --- | --- | ---: |
  | `core/rattle` rattle | pass | 38 s |
  | `core/rattle` rattle-alias (2 tests) | pass | 164 s |
  | `core/rattle` rattle-card (plain and CANOPY) | pass | 721 s |
  | `core/rattle` rattle-facts | pass | 197 s |
  | `core/rattle` rattle-follow | pass | 298 s |
  | `core/rattle` rattle-stats | pass | 29 s |
  | `core/rattle` rattle-ui | pass | 228 s |
  | `core/rattle` rattle-ui-sends | pass | 278 s |
  | `core/rattle` rattle-values | pass | 250 s |
  | `core/sound-watch` watch | pass | 295 s |
  | CANOPY copy-handoff | pass | 101 s |
  | CANOPY load-budget | pass | 177 s |
  | CANOPY needs | failed (`VOICE_ROWS`, then the view stack); passes alone after `f6127b852` and `0869831f7` | 70 s |
  | CANOPY pattern-copy | pass | 222 s |
  | CANOPY persistence | pass | 260 s |
  | CANOPY sound-transfer | pass | 507 s |
  | CANOPY step-audition | pass | 149 s |
  | CANOPY track-keyboard | pass | 330 s |
  | CANOPY track-switch | pass | 137 s |
  | CANOPY trig-audition | pass | 156 s |
  | CANOPY wheel-bend | pass | 102 s |
  | track keyboard arp-phase | pass | 21 s |
  | track keyboard keys-latency | pass | 10 s |
  | track keyboard midi | pass | 78 s |
  | track keyboard panel | pass | 325 s |
  | track keyboard pool | pass | 152 s |
  | track keyboard sequence | pass | 45 s |
  | track keyboard sequence-transition | pass | 24 s |
  | track keyboard stock-chord | pass | 109 s |
  | track keyboard storage | pass | 124 s |
  | track keyboard track-clipboard | pass | 13 s |
  | track keyboard trig-clipboard | pass | 15 s |
  | track keyboard working-copy | pass | 148 s |
  | RELAY pages (3 tests) | 2 of 3 under load; 3 of 3 alone, twice; 3 of 3 after `659abaa60` (below) | 263 s |
  | `core/runtime-tests` modules-capacity (dt2) | **fails: upstream's test** (below) | 44 s |

  The CANOPY files ran again after `f6127b852` (with the RELAY and capacity files): all pass but needs, which then stopped on the view
  stack (`0869831f7`, after which it passes). The other files ran before `f6127b852`, which changes only how a file of V2 instruments
  (CANOPY) is packed.

  - **RELAY pages**: "records on the first SRC page and shares controls with the larger waveform" failed in both parallel runs at the
    same check ("LEN sets the playback region during capture": the tape's region word read 0, not 32768, 35 ms after the LEN turn) and
    passed both times alone. Measured with a probe that polls every emulated millisecond and traces RELAY's command queue: RELAY's
    control takes a turn at the UI task's next pass, and the DSP takes the command it queues within 1 ms. The passes are about 37 ms
    apart, so a turn takes 2 to 37 ms by where it falls. Turns after the same delays (0, then 4 to 28 ms) take the same time on stage 1
    (`cd216043e`) and stage 2: 2/37, 29, 26, 21, 17, 14, 9, 5 against 34/33, 29, 26, 21, 17, 14, 9, 5 ms. The capture turn: stage 1
    alone 2 and 8 ms; stage 2 alone 34 and 34 ms, and 34 ms in the 35-file run. The page-2 trim 23, 23 against 19, 19, 19 ms; the
    restore 14, 13 against 14, 14, 14 ms. Nothing is slower: the capture turn lands just after a pass on stage 2, and 35 ms is under
    the 37 a turn can take. After `659abaa60`: the 35-file run passes every file but modules-capacity, CANOPY's eleven and RELAY's
    among them, and two runs of the CANOPY, track-keyboard and RELAY files (24 in parallel) pass every file.
  - **modules-capacity**: upstream's test, unchanged by the fork, expects the `MACHINE_ROWS` limit to be the device file's `machine_rows`
    (8), but upstream's `6388759c9` (in this stage) limits the machines `types` pool by `machine_type_rows`, 16 on the DT2. The test,
    the device file and the pool are upstream's as they are at `362bc6df4`; left as upstream's, as earlier integrations left upstream's
    own failures.
  - The RATTLE probe tests of `tests/fixtures/modules/rattle-probe` (`rattle-sites`, `rattle-matrix`, the measurements of finding 380)
    have no Nx target and did not run.

- **Host**: `core/runtime:test-assembly` passes (124 tests). Once, while Nx was still building,
  `a_packed_effect_module_is_reloaded_twice_through_the_plan` failed on the DN2 with `E_IMPORT`; it passed alone and in three later
  full runs (upstream's test, an ordering or load effect). `test_dsplink.py` 101 passed (24 s), `test_rattle_sound_sites.py` 9 passed
  (1 s), `test_sound_watch_cf.py` 1 passed (5 s). patchkit's tests with `record-rules` pass, the seven system-package tests among them
  (they need the 456 KiB block). `patchkit catalog-check`, `gen --check` and the objects check (`build --check --tree runtime` and
  `services`) pass.
- **The seven modules on the device's store** (`canopy`, `overloop`, `remote`, `prism`, `relay-machine`, `debug`, `ascend`; the
  hardware image, the owner's settings record, every other file of the card as the device has it; emulator boot):

  | Build | Arena | Loaded | Arena used / largest free | Package block (limit = claim) / placed | HEAP taken / largest free |
  | --- | ---: | --- | --- | --- | --- |
  | `main` | 440 KiB | 6 of 7: `debug.dkm` `E_NOMEM` | 380,848 / 41,872 | 405,552 / 405,544 | 6,967,376 / 16,777,216 |
  | `main` (the device's build) | 464 KiB | 7, 0 faults | 427,776 / 19,520 | 405,552 / 405,544 | 6,967,376 / 16,777,216 |
  | this branch | 440 KiB | 6 of 7: `debug.dkm` `E_NOMEM` | 390,160 / 37,264 | 454,896 / 454,888 | 6,966,832 / 16,777,216 |
  | this branch, 464 KiB overlay | 464 KiB | 7, 0 faults | 437,088 / 13,168 | 454,896 / 454,888 | 6,966,832 / 16,777,216 |

  The branch rows are at `0869831f7`; the 464 KiB boot at `659abaa60` gives the same figures. The heap took the package: the capacity
  report's `PACKAGE` limit is `package_block_bytes`, non-zero and the placed size rounded up to 16 in every boot. The `HEAP` row (the
  health report's last heap walk: 32 MiB in all, about 26.59 MB free) reads the same within 544 bytes on `main` and here, and the same at
  440 and 464 KiB, so the walk does not count the runtime's arena and package block; the block's growth is 49,344 bytes. In every boot
  CANOPY published its machine type (16), the RELAY machine its type (17), the track keyboard bound, no module faulted and the settings
  entries were the device's. The 464 KiB arena was the overlay of `install-candidate-464/metadata/arena-overlay.diff` (`ARENA_BYTES` and
  the device files' `arena_bytes` 450,560 to 475,136) in a throwaway worktree, patchkit rebuilt there; it is not committed. `main` at 464
  KiB is the rehearsal of the RATTLE install (`dt2-install-20261202-rattle-main/rehearsal.json`).
- **Hardware fit** (`patchkit apply` of the 14 hardware modules, then `preflight`): PREFLIGHT OK, container 1,638,976 of 2,096,640 bytes,
  446.9 KB free (`main` 447.3 KB, stage 1 447.0 KB); runtime 0.15.0; the same with the 464 KiB overlay.
- **What an install changes against the device** (the store of the RATTLE install): the image and every file of the install set:
  `digikit/system.dksp`, the seven modules, `services/fx.dks`, `instrument.dks`, `machines.dks`, `relay.dks`, `track-keyboard.dks` and
  `ports/dt2-1.17.dkport`. The other five files of the card stay.

### What the owner would notice on the device

From the emulator boots of the seven modules on the device's store, against `main`'s; nothing ran on a device.

- **An install replaces everything.** The image (runtime 0.15.0) and every file of the install set change: `digikit/system.dksp`, the
  seven modules, the five services (`fx`, `instrument`, `machines`, `relay`, `track-keyboard`) and the port file. The header table is
  version 4 only, so the new files need the new runtime, and the old-format files that stay on the card (`relay.dkm`,
  `relay-machine-05.dkm`, `relay-machine-051.dkm`, `debug-canopy-6ae957eb.dkm`, `canopy-bpm.dkm`, none of them selected) cannot load on it.
- **Memory.** The package block the DT2 takes from the firmware heap grows by 49,344 bytes (405,552 to 454,896). The module arena
  holds about 9.3 KB more of the same seven modules (upstream's services grew: `machines.dks` needs 7,120 bytes more, `fx.dks` 1,952):
  with the 464 KiB arena, 437,088 used and 13,168 bytes the largest free block (`main`: 427,776 and 19,520). At 440 KiB `debug.dkm`
  still does not fit, as on `main`.
- **The capacity report** (the CAPACITY reply): `MACHINE_ROWS` has a limit of 16 (upstream's `machines.types` pool is the
  rows of the machine-type table, `machine_type_rows`; the voice rows stay 8), `PARAM_ROWS` 32 (16 on `main`), and `SEND_SLOTS`
  shows 0 used with PRISM and ASCEND on the send route (the row counts claims on the ledger's `fx.send_slots` pool now, and no effect
  claims one; upstream's own modules the same). The routes, CANOPY's machine type (16), the RELAY machine's (17), the voice rows (1
  used), the instrument rows and tracks, the DSP area and cost and the settings entries are as on `main`.
- **Refusals say why** (#952): a module the boot plan refuses carries what it was refused on (the pool, the kind or the module it
  needs), and a module loaded live (without a boot) starts the services it needs.
- Upstream's other changes in stage 2 are host tooling and the emulator (snapshot keys, LED state in snapshots, the gate's safety net).

## Left open

- Upstream's modules-capacity test on the DT2 (above).
- Nothing is installed. An install is every card file of the install set plus the image (above), staged and flashed together.
