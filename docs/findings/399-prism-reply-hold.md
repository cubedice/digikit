# 399. PRISM's NO LINK while the transport plays: torn reply copies

The owner's report from their Digitakt II on image `528a18e8` (the track-keyboard MOD build 512ac7124, main 92b36a7f7 and
three commits), OS 1.17, 2026-12-05: RATE's graphic says `NO LINK`, and it "seems to happen when transport plays". The
fix of finding 392 (the ColdFire takes the three packets of a snapshot in any order) was on the device. Marks as in
`docs/FINDINGS.md`: **[D]** measured here, on the device, the host or the SHARC rig; **[O]** open.

## 1. On the device [D]

Read-only PEEKs, every 0.4 s, of core/phrase-control's statics (the counters `phrase_control_link`, the two snapshots in
assembly, the last status) and core/phrase-ui's paint state, first at rest, then with PLAY pressed through the remote key
and STOP 85 s later. Packets are counted in the block interrupt as they arrive, one reply a block (about 1,500 a second).

| | at rest (9 windows of 12.6 s) | playing (8 windows of 10.1 s) |
| --- | ---: | ---: |
| PRISM packets a second | 1,095 | 1,085 |
| snapshots taken a second | 326 | 0 to 0.8 |
| whole snapshots refused a second | 7 | 272 |
| status fresh (`dkrt_phrase_snapshot`; RATE's graphic says `NO LINK` when not) | yes | no, but for moments |

PRISM's page was not on the screen during the run (its draw count did not move), so the graphic itself was not read.
A refused snapshot had all three parts in by its serial, but its heartbeat (status word 2, in the first packet) and its
`SEQ_END` (status word 31, in the third) disagreed: `SEQ_END` read 0 in nearly every one. Word 31 is the packet's tenth
cell, in rows 29 to 31 of the reply; the cell in that place in the first and second packet is a status word that is
always 0. So these copies held rows 17 to 20 of one block's reply and rows 29 to 31 of another block's, the mixed copy
of finding 363 ("PRISM's RATE text blinks at rest"), which at rest was rare and while playing nearly constant.

After STOP the link stayed stale for at least the remaining 10 s of the run. Read again 15 minutes later it was fresh,
and the count of gaps of 750 frames or more had grown by one, so it recovered at some point in between. What PLAY
changes so that the copies mix, and why it outlasts STOP, is open **[O]**.

## 2. Why the schedule could not survive it [D]

The DSP side (`_phrase_reply`) sent Overloop's carrier and then parts 0, 1 and 2 of a snapshot in four blocks in a row:
no two blocks in a row carried the same cells. A copy with rows from block n and block n + d (d of 1 to 3, either way)
always mixed two different packets, and a snapshot needs all three whole. The host harness
(`tests/control_harness.c`) replays the DSP side's packets for 4,000 blocks with every copy torn that way and counts the
most blocks in a row that `dkrt_phrase_snapshot` said the status was not fresh (the page's `NO LINK`):

| copies | before | after |
| --- | ---: | ---: |
| whole, in order or in swapped pairs | 3 | 12 |
| rows 29 to 31 from 1, 2 or 3 blocks before or after, in order or in swapped pairs | **4,000, no snapshot ever** | 12 to 15 |

The 12 to 15 blocks after the fix are the start, before the first snapshot is whole; no stale period follows it, and no
gap of 750 frames or more.

## 3. The fix [D]

The reply now follows the block's beat (core/dsp-link's `_dl_beat`, passed in R0; RELAY's reply slots follow it too).
A turn of 16 blocks is four groups of four (`PH_REPLY_TURN`, `PH_REPLY_HOLD` in `sdk/dsp/contract/dk_phrase.inc`):

- Group 0 keeps Overloop's carrier. Groups 1 to 3 hold one packet each, the same cells for all four blocks of the group.
  A copy whose rows come from two blocks of one group is whole: with rows d blocks apart, 4 - d of each group's four
  copies are.
- Every third turn (`PH_REPLY_TURNS`) latches and signs a new snapshot, so each is sent three times. Turn t sends part
  (g - 1 + t) mod 3 in group g, so that every part also passes through group 1 (beats 4 to 7), which RELAY leaves to PRISM
  while it transfers a file (RELAY's control reply takes beat 0 and its transfer replies beats 8 to 15).
- The tag of each packet carries the part (bits 0 and 1), the snapshot's serial (bits 2 to 15) and a check of the
  packet's own twelve words (bits 16 to 31). The ColdFire drops a packet whose check differs before it reaches the
  assembly, and counts it in `phrase_control_link[8]`. The snapshot's own check (`PH_REPLY_CHECK`) stays.

The cost: a new snapshot every 48 blocks (about 31 a second) instead of every 4. The page needs one within 750 blocks.
The status the page shows is now at most about 64 blocks (43 ms) old. Overloop's carrier keeps a quarter of the blocks,
four in a row instead of every fourth.

## 4. Tests [D]

- `tests/control_harness.c` (`torn_replies`): the table above; the old schedule fails every torn case, the new one is
  never stale after the first snapshot, drops torn packets by their own check and refuses no snapshot.
  `reordered_replies` runs on the new schedule: as sent, swapped pairs, and a block late now and then.
- `tests/transport.rig.test.ts`: the assembled `_phrase_reply` on the SHARC rig over 72 beats from beat 8: the carrier
  in group 0 and before the first latch, each group's packet with its tag and twelve words, the latches 48 blocks apart
  (the status changed between them), the words outside the cells untouched, and R1, R2 and I4 preserved.
- `modules/fx/digikit/prism/tests/link.device.test.ts` (the emulator) still cuts PRISM's status by moving one cell of
  the reply: now every packet fails its own check.

## 5. Open [O]

- Not on hardware. On the device: PLAY, and read `phrase_control_link`: taken should stay near 31 a second, and index 8
  counts the torn packets.
- What PLAY changes in the copy, and why it outlasts STOP.
- Overloop's carrier shares the cells, so its copies are mixed the same way while playing; not looked at here.
