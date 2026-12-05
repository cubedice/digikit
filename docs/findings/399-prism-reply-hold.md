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
| whole, in order or in swapped pairs | 3 | 20 |
| rows 29 to 31 from 1, 2 or 3 blocks before or after, in order or in swapped pairs | **4,000, no snapshot ever** | 20 to 23 |

The 20 to 23 blocks after the fix are the start, before the first snapshot is whole; no stale period follows it, and no
gap of 750 frames or more. (With the first schedule of the fix, PRISM's packets in three groups, they were 12 to 15; since
section 6 two groups carry them. Either way 84 snapshots are taken in the 4,000 blocks.)

Every copy torn is the worst case. By the counts in section 1 about one copy in ten was whole while playing (a snapshot
needed its three packets whole, and under 1 in 375 was), which is why the status came back for moments.

## 3. The fix [D]

The reply now follows the block's beat (core/dsp-link's `_dl_beat`, passed in R0; RELAY's reply slots follow it too).
A turn of 16 blocks is four groups of four (`PH_REPLY_TURN`, `PH_REPLY_HOLD` in `sdk/dsp/contract/dk_phrase.inc`):

- Group 0 keeps Overloop's carrier and group 3 RELAY's control snapshot, or the carrier (section 6). Groups 1 and 2
  (`PH_REPLY_GROUPS`) hold one packet each, the same cells for all four blocks of the group. A copy whose rows come from
  two blocks of one group is whole: with rows d blocks apart, 4 - d of each group's four copies are.
- Every third turn (`PH_REPLY_TURNS`) latches and signs a new snapshot. Turn t sends part (2t + g - 1) mod 3 in group g:
  each part twice a snapshot, and each also in group 1 (beats 4 to 7), which RELAY leaves to PRISM while it transfers a
  file. (The first schedule of the fix used groups 1 to 3, part (g - 1 + t) mod 3, each part three times.)
- The tag of each packet carries the part (bits 0 and 1), the snapshot's serial (bits 2 to 15) and a check of the
  packet's own twelve words (bits 16 to 31). The ColdFire drops a packet whose check differs before it reaches the
  assembly, and counts it in `phrase_control_link[8]`. The snapshot's own check (`PH_REPLY_CHECK`) stays.

The cost: a new snapshot every 48 blocks (about 31 a second) instead of every 4. The page needs one within 750 blocks.
The status the page shows is now at most about 68 blocks (45 ms) old.

## 4. Tests [D]

- `tests/control_harness.c` (`torn_replies`): the table above; the old schedule fails every torn case, the new one is
  never stale after the first snapshot, drops torn packets by their own check and refuses no snapshot.
  `reordered_replies` runs on the new schedule: as sent, swapped pairs, and a block late now and then.
- `tests/transport.rig.test.ts`: the assembled `_phrase_reply` on the SHARC rig over 72 beats from beat 8: the carrier
  in groups 0 and 3 and before the first latch, each group's packet with its tag and twelve words, the latches 48 blocks
  apart (the status changed between them), the words outside the cells untouched, and R1, R2 and I4 preserved.
- `modules/fx/digikit/prism/tests/link.device.test.ts` (the emulator) still cuts PRISM's status by moving one cell of
  the reply: now every packet fails its own check.

## 5. Overloop's carrier [D]

Overloop's status comes back in the same fourteen cells (the `OVL3` carrier, `sdk/dsp/contract/dk_loop.inc`), with a
check over its twelve words that the ColdFire verifies (`loop_reply_frame`, core/loop-control). core/dsp-link wrote the
carrier anew in every block, and the status changes every block (the heartbeat, the phase, the sample clock), so a copy
that mixes two blocks was refused, the same way as PRISM's packets. The owner's report was about PRISM only, and
Overloop's status was not read on the device. With about one copy in ten whole (section 2) the old carrier still came
now and then: the status lagged, and the waveform lost each 512-frame interval whose carriers were all torn, about two in
three with PRISM (four carrier blocks of sixteen) and one in five without it **[O]**: not seen on the device. The host
harness (`runtime/platform/loop-control/tests/control_harness.c`, `torn_carriers`) replays the carrier for 4,000 blocks,
one UI pass a block: alone, with PRISM's packets in groups 1 and 2, and with RELAY's snapshot in group 3 as well.

| copies | before (anew every block) | held |
| --- | ---: | ---: |
| whole, Overloop alone | a new status every block | every 4 blocks (the latch) |
| whole, with PRISM | 8 blocks of 16 | 2 of 16, at most 11 blocks without one |
| whole, with PRISM and RELAY | 4 blocks of 16 | 1 of 16, at most 15 blocks without one |
| every copy torn (rows 29 to 31 from 1, 2 or 3 blocks before or after), each case | **none in 4,000 blocks** | as whole |
| intervals of the waveform (512 frames) lost of the last 128, every copy torn | all | none |

The fix: core/dsp-link (`src/dsp/loop-status.inc`) latches the carrier in the first block of each group of four beats
(`LS_WIRE_HOLD`, the groups of PRISM's and RELAY's replies) and sends the same carrier in all four. A group whose latch
found no status sends none. With PRISM and RELAY both, the carrier keeps group 0: one status every 16 blocks (94 a
second), each with the one waveform interval completed in those 16 blocks. A UI pass takes the newest. The page needs a
status within 60 passes.

Tests: the harness above, and `runtime/platform/dsp-link/tests/reply-groups-dt2.rig.test.ts` on the SHARC rig: the
latch every fourth beat, the same cells in the group's blocks, no carrier for a group whose latch found no status, and
the latch kept when the status stops after it. The counters `loop_control_carriers` and `loop_control_refused` count, on
the device, the replies with the carrier's marker and those refused.

## 6. RELAY's control snapshot [D]

RELAY's engine (core/relay-track, `_rt_report`) writes its status into a mailbox every block: the focused track's tape,
the sequence of the last command it took, and the peaks of the tape written since the last snapshot, signed with a
16-bit hash that the ColdFire checks (`relay_reply_frame`). core/dsp-link copied the mailbox into the same fourteen
cells in beat 0 of each sixteen and cleared its header, which starts the engine's next waveform window. A single block
never comes whole in a copy that mixes two, so while the transport played only the whole copies carried it: by section
2's estimate about 9 snapshots a second instead of 94. Each snapshot acknowledges the head of the ColdFire's queue of
eight commands (`relay_ui_pass`) and carries one window of the live waveform, so commands would have been acknowledged
late and a recording's live waveform would have lost most of its windows. RELAY's status was not read on the device
**[O]**.

The fix (`runtime/platform/dsp-link/src/dsp/relay-status.inc`): the snapshot takes beats 12 to 15, latched in beat 12
(where the header is now cleared) and sent the same in all four; a group whose latch found none leaves the cells. To
make room, PRISM's packets take groups 1 and 2 only (section 3). During a file transfer only one turn in four latches a
snapshot (one every 64 blocks). The transfer's reply, the pinned response that stays the same until the ColdFire's next
request, takes the rest:

| beats of 16 | before | now |
| --- | --- | --- |
| 0 | RELAY's snapshot when one waited, else Overloop | Overloop; a transfer while Overloop holds no carrier |
| 1 to 3 | Overloop; a transfer without PRISM | as beat 0 |
| 4 to 7 | PRISM; without it Overloop in beat 4 and a transfer in 5 to 7 | PRISM; without it a transfer, else Overloop |
| 8 to 11 | a transfer, else PRISM or Overloop | the same |
| 12 to 15 | a transfer, else PRISM or Overloop | RELAY's snapshot (in a transfer one turn in four), else a transfer, else Overloop |

A transfer gets 11 blocks of 16 with Overloop's carrier and without PRISM (14 before), 7 with PRISM (8 before), and 15
while Overloop has no carrier and PRISM is off.

Tests: `reply-groups-dt2.rig.test.ts`, with PRISM off and on, over 96 beats with a transfer from beat 36: every beat's
cells against the table, the snapshot latched in beat 12 and held to 15, the mailbox's header cleared only in a block
that latched, a group without a snapshot, a transfer turn that latches one and (with PRISM) one whose engine has none,
and beats 0 to 3 going to the transfer while Overloop holds no carrier. The counters `relay_control_replies` and
`relay_control_refused` (core/relay-track's `control.c`, compiled into RELAY's service file) count the replies with the
snapshot's marker and those refused by its check.

## 7. Open [O]

- Not on hardware. On the device: PLAY, and read `phrase_control_link`: taken should stay near 31 a second, and index 8
  counts the torn packets. `loop_control_updates` should keep growing while `loop_control_refused` counts the torn
  carriers. With RELAY on a track, `relay_control_replies` should grow by about 375 a second (four copies of each of 94
  snapshots) while `relay_control_refused` counts the torn ones.
- What PLAY changes in the copy, and why it outlasts STOP.
- How much longer a RELAY file transfer takes with fewer blocks.
