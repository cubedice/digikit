# Loop storage reservation

This experimental, patch-time DT2 1.17 module reserves 24 MiB: the original 8 MiB stereo-loop buffer and two separate 8 MiB phrase banks. It reduces the stock sample allocator from 400 MiB to 376 MiB. The original loop address and descriptor remain unchanged and still hold 21.845 seconds at 48 kHz float32 stereo. Each phrase bank holds 1,032,192 stereo frames (21.504 seconds), phase stamps and 2048 guard bytes. Consumers choose their own lengths.

Selecting [core/relay-storage](../relay-storage/README.md) adds 32 MiB below phrase bank 0. Selecting [core/phrase-control](../phrase-control/README.md) adds two 8 MiB send banks below the other reservations. The same six allocator operands remove the combined reservation from the stock capacity.

| Linked providers besides loop storage | Stock sample capacity | First send bank |
| --- | ---: | --- |
| Neither | 376 MiB | — |
| RELAY storage | 344 MiB | — |
| Phrase control | 360 MiB | `0x9aa2b9c8` |
| Phrase control and RELAY storage | 328 MiB | `0x98a2b9c8` |

The firmware is selected by the existing port SHA-256. Six writes use the `cf.main` anchor, which verifies the complete original MAIN image before patching. This is a firmware reservation, not a claim that unused sample memory is free. No firmware bytes are included in this module.

| DT2 1.17 operand | Purpose | New value |
| --- | --- | --- |
| `0x40153ae2` | End used by nonempty free-space getter | `0x17800400` |
| `0x40153af2` | Empty free-space getter | `0x17800000` |
| `0x40153afc` | Total capacity getter | `0x17800000` |
| `0x4015470c` | Tail-allocation end bound | `0x17800400` |
| `0x40154764` | Empty-pool preflight size bound | `0x17800000` |
| `0x40154aec` | Empty-pool allocation size bound | `0x17800000` |

The coordinate systems differ by the ColdFire sample offset bias. The sender at `0x40153a10` subtracts `0x400` from the destination before dividing by 4096. The DSP page copier adds `page * 4096` to `0x8422b9c8`. Thus CF end offset `0x17800400` maps to DSP `0x9ba2b9c8`, and stock preview starts at DSP `0x9d22b9c8`. Adding the bias a second time would overwrite 1024 preview bytes.

The two preview destination operands at `0x401541fc` and `0x40154228`, the stereo preview addresses, and the unrelated numeric-table value at `0x401e9c74` are untouched. The existing LP0 bound remains `0x19200`, because preview occupies the last 2 MiB above the original 400 MiB sample pool. Reducing that bound globally would break preview. This module does not provide general memory write protection.

`_loop_buffer_info` is the unchanged four-word DSP descriptor: magic `0x4c425546` (LBUF), version 1, byte address `0x9ca2b9c8`, byte length 8 MiB. Its consumer is the loop effect (Overloop), which uses it as one of its two buffers.

`_phrase_storage_info` is a separate six-word descriptor: magic `0x50484231` (PHB1), version 1, bank0 `0x9ba2b9c8`, bank1 `0x9c22b9c8`, 8 MiB per bank, and 1,032,192 frames per bank. Audio is planar: left frames, right frames, then one Q16 master-phase stamp per 32 frames. The remaining 2048 bytes are reserved guards. Bank 0 is the phrase engine's tape (PRISM uses the audio part of it only). Bank 1 is the loop effect's second buffer: Overloop keeps a rolling record in one of its two buffers and the loop in the other, and they change roles at every armed pattern change ([finding 360](../../../docs/findings/360-overloop-automatic-loop.md)). It reads the descriptor for bank 1's address and the frames of a bank, and uses the bank as plain planar audio (left, then right; no phase stamps). The two effects therefore need the same provider and no other: Overloop works in an image without the phrase adapters.

The send banks hold the selected PRISM input alongside the master capture, with the same planar float audio capacity.
`_loop_send_base` returns the first bank's address in R0 and clobbers R1 and flags. The second bank is 8 MiB above the first.
A zero return means the send banks are absent. The master loop, the two original phrase banks and the RELAY pool retain
their original addresses.

Four 68-word mailboxes start as zero (`sdk/dsp/contract/dk_loop.inc`). Overloop writes `_loop_tap` with the master loop
at the crossfader's level. PRISM writes `_loop_send` with its live send before the repeater. Overloop publishes the stored
send as `_loop_send_tap` with the same block stamp as `_loop_tap`. PRISM writes its wet return to `_loop_wet`, which
Overloop adds after its crossfader while it runs.

DigiKit's DT2 import table exposes the descriptors only when this provider is present; a consumer must fail to load when its descriptor is absent. Consumers keep capture-valid metadata separately, invalidate it on activation and fault, and never read uninitialized audio. The buffers are neither transferred nor synchronously cleared. One provider coordinates all six allocator writes, so multiple independent capacity patches cannot overlap.

The stock allocator's observed valid-file paths preserve the reservation: the first allocation uses the patched size bound, later allocations either consume an existing free gap or pass the patched tail bound. Reset empties the allocation vector. Static inspection alone does not establish every possible writer. Full sample load, delete, compaction, project reload, recording, preview, restart, and hardware timing need integration checks with buffer canaries. This reservation is experimental until those checks pass.

Build with `python -m tools.patchkit.pk_build build runtime/platform/loop-storage`. Patch a private stock image with `core/loop-storage` selected. The bounded allocator proof, `python -m tools.patchkit.pk_loop_storage_proof --help`, compares real stock and patched ColdFire helper execution using synthetic allocation records. Pass `--relay` for a linked RELAY pool and `--prism` for linked phrase control. The probe models allocation boundaries with synthetic records. Generated scripts, patched firmware, logs and reports belong under `out/`.
