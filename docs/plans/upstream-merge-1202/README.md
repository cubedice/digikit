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
2. **Stage 2**: #948, the port of the fork to the new contract, then the 64 commits after it. Stopped: the merged system package does not
   fit the fork's package block (below).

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

## Stage 2: #948 and the port (stopped)

The merge of `7f4e21b2f` onto stage 1 has 56 conflicts. They are resolved, and the port is far enough that every Rust crate and every
ColdFire object builds and the host suites pass, on the local branch `wip/upstream-362bc6d-stage2` (`e0cdb9cf2` the merge, `7bed8ad15` the
port so far; not on the integration branch).

**The stop: the system package.** The merged package needs **453,272 bytes** placed (image 358,952, bss 94,288), over the fork's
`PACKAGE_BYTES` of 409,600, so patchkit refuses to build it. It is the sum of the two sides: against the package at `f99590d23`
(303,451 bytes of sections in the object), the fork adds 70,549 (its instrument host) and #948 adds 47,093 (the ledger, the platform
tables, wider boot tables: `provider_max` 8 to 12 and `boot_table_max` 896 bytes for each of `selection + provider_max` packages);
upstream's own package is 381,736 placed in its 393,216 block (383,192 at `362bc6df4`). The owner's rule was to stop rather than raise the
block.

An experiment, not committed: with the block at 466,944 bytes (456 KiB) the package builds, the DT2 hardware image still passes preflight
(446.9 KB of the container free: the DT2 takes the block from the firmware heap at the package's placed size) and the DN2 `device` set
applies (125.1 KB free; the DN2's block is static bss).

### Port decisions taken so far (on the WIP branch)

- **CANOPY's instrument limits**: option (a). `services/instrument` declares the pools `instrument.rows` (8, the registry's `MAX_ROWS`)
  and `instrument.tracks` (4, `IP_INSTANCES` of core/instrument-play) as numbers in its manifest, with a host test that holds them equal
  (`services/instrument/tests/pools.rs`). An `init` limit would not do: the ledger declares such a pool with limit 0 until the service's
  start, so CANOPY would be refused at the plan. The packer writes CANOPY's claims on them (`instrument.rows` 1, `instrument.tracks` 4).
  The rule of one instrument file a boot stays the host's own check. The capacity kinds `INSTRUMENT_ROWS` (18) and `INSTRUMENT_TRACKS`
  (19) stay kinds without a pool (the runtime's own figures), and `HEAP` stays 20.
- **`runtime/core/fit/src/lib.rs`**: the fork's `CAPK_INSTRUMENT_*` lines stay; they no longer feed an admission (upstream's ledger
  admits), only the DIGIKIT menu's fit verdict and the live capacity check, which upstream keeps on `dkrt_fit`.
- **The machine-type lookup**: `dk_machines_id_taken` reads the owner of a row from upstream's machine-type table (`RowTable::consumer`,
  through a shared copy of the table that `start_in` opens and `stop` closes) and the row's name from the image, the rule it had;
  `dk_machines_planned_ids` and `MF_EXT` (CANOPY's SRC pages and MOD routes, `mf_srcpage_ext`) are unchanged. The rank hook went with
  upstream's list getter.
- **Modules**: CANOPY, RELAY, Overloop and PRISM use the renamed imports and pool-named `[uses]`; Overloop claims `fx.param_rows` 5 and
  PRISM `fx.param_rows` 1 and `fx.send_rows` 1 (the rows their builder calls take). A machine record claims a voice row in the ledger
  (upstream's rule), so CANOPY counts one in `machines.voice_rows` though it uses none.
- **Parameter rows**: core/rows takes upstream's 128; the fork's named MOD rows of instrument-play and relay-track stay beside the tables.
- RATTLE, sound-watch, lock-watch and dsp-link needed no change.

Not done yet: the merge of the 64 commits after #948, the regenerated snapshots and baselines of stage 2, the Python and TypeScript
fork code (`pk_modcheck.py`, `fit.ts` and the hosts' needs fields), the device tests, the seven-module boot, modules-capacity and the
464 KiB fit.

## Open decisions

- **The package block.** Raise `PACKAGE_BYTES` (456 KiB fits with about 12 KB to spare after upstream's later 1.5 KB), take bytes out of
  the package (the fork's instrument host into `services/instrument.dks`, which costs arena on every CANOPY boot, or smaller ledger and
  boot-table budgets, which are upstream's values), or a block limit per device.
- Then finish stage 2 from `wip/upstream-362bc6d-stage2`.
