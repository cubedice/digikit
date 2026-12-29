# Phrase FX controls

DTII 1.17 provider for one dynamically loaded phrase effect. The fx service recognizes the `_phrase_control_info`
import, validates one effect and no voices, and reserves the capability before it publishes any DSP row; a second
phrase effect is refused. The effect is otherwise an ordinary effect of the framework: its route is the one its record
allows (PRISM: a send effect). Its level is the control `PH_C_MIX` here, so the framework keeps the row's own MIX at
unity and reads no kit value for it.

## The layout

`sdk/dsp/contract/dk_phrase.inc` is the one home of the layout, version 3: the provider and the page include it through
`<dk/phrase.h>`, the engine through `dk_phrase_imports.inc`. The control mailbox is 64 words; status is 32 words. All
offsets in that header are bytes.

| Raw value (`PH_P_*`) | Range | Control word (`PH_C_*`) |
| --- | --- | --- |
| ZONE | 0..7 | `ZONE`, 1..8 |
| RATE | 0..1016 | `RATE`, float 0..1 |
| SYNC, FLIP, HOLD | 0, 1 | bits of `FLAGS` |
| RATIO | 0..12, 6 the 1/1 | `SYNC_TIME`, with ZONE: frames of the ratio of the zone's 1/1 at the tempo |
| RPTS | 0..127 | `RPTS`, float: 0..96 is 0..0.75 (a repeat at its level), 96..127 is 0.75..1 |
| COLR | 0..127, 96 the uncoloured point | float: 0..96 is -1..0.5 (uncoloured), 96..127 is 0.5..1 |
| SKEW | 0..127, 64 the centre | float -1..1 |
| ROUTE | 0 SKEW, 1 PONG, 2 SWAP | routing bits in `FLAGS`; PONG makes the published `SKEW` zero |
| HALO, MIX | 0..127 | float 0..1 |
| INPT | 0 LIVE, 1 LOOP, also without a loop (the engine then hears silence); not saved | `INPUT` |
| XFAD | unused: the crossfader is Overloop's (`core/loop-control`) | `XFADE` and `ARM_SEQ` stay zero; a set of XFAD is refused (-2) |

The status words `PH_S_INPUT` (the input as the engine takes it), `PH_S_LOOP` (the loop feeds it) and `PH_S_ROUTE` (Overloop
takes the output) are step 4's ([finding 361](../../../docs/findings/361-prism-loop-input-and-return.md)); `PH_S_ARMED`
stays 0.

SYNC follows the Mimeophon ([finding 364](../../../docs/findings/364-prism-sync-zones.md)): the beat, `345,600,000 / tempo`
frames with the tempo in 1/120 BPM from word 5 of the position suffix (`core/pattern-position`), is the 1/1 of the zone Z0
whose centre (the geometric mean of its free range) is nearest it in log terms, which is the zone between whose edges
`PH_SYNC_EDGE_*` (`sdk/dsp/contract/dk_phrase.inc`) it lies. Each zone above doubles the 1/1 and each below halves it;
RATIO multiplies it by 1/2, 4/7, 3/5, 2/3, 3/4, 4/5, 1, 5/4, 4/3, 3/2, 5/3, 7/4 or 2. `SYNC_TIME` is
`beat * 2 ^ (ZONE - Z0) * ratio` frames to the nearest, in 32-bit integers with the beat's remainder kept, at most
`PH_SYNC_MAX` (513,600 frames, 10.7 s, the top zone's high end). Without a valid tempo the last tempo stays (120 BPM
before any).

The values are kept in the runtime settings under `phrase/<module id>` (a header with format number 5 and a count, then
the values). A record of format 3 or 4 had COLR uncoloured at 64: its COLR loads at the same share of the way to
either end (64 as 96). A format 3 record with ping-pong enabled loads as PONG if its saved skew is centred or SWAP otherwise.
The defaults are ZONE ECHO, RATE in the middle, RPTS 48, COLR uncoloured (96), SKEW at the centre, HALO 0, MIX 100, SYNC off at the
1/1, and straight feedback. A stored RATIO above 12 is read as 12. HOLD is transient. These settings are global and
independent of Elektron kits, sounds, and projects.

SCENES can offset free RATE, RPTS, COLR, HALO, SKEW and MIX for the bound effect. The provider adds
these signed offsets just before converting the outgoing control words,
clamped to 0–127. The raw knobs, route and settings record stay unchanged.
Bypass sets all offsets to zero. Unbinding the owner also clears them.

## Transport

CF writes the 64-word control packet into DTII's frame suffix at 0x8b4, once a block in the block interrupt
(`phrase_write_frame`, called by `core/dsp-link`). The position, instrument and note-lock suffixes retain their
positions. A per-frame sequence, the same sequence at the end and a checksum gate the DSP side's copy into
`_phrase_control_info` (`src/dsp/control.s`, called from the position hook); an invalid or repeated frame leaves the last
good mailbox, and only `PH_RX_GRACE` (750) refusals in a row clear the magic and the enable word, which an engine checks
before it uses the words.

The existing loop telemetry carrier (rows 17-20 and 29-31, words +0x44/+0x48) is multiplexed by the block's beat
(`core/dsp-link`'s `_dl_beat`, passed to `_phrase_reply` in R0; `sdk/dsp/contract/dk_phrase.inc` has the schedule). A turn
of 16 blocks is four groups of four: the first keeps the legacy loop status, the last RELAY's control snapshot (or the
loop status; `core/dsp-link` holds both the same way), and each of the middle two (`PH_REPLY_GROUPS`) holds one packet of
a latched 32-word snapshot of `_phrase_status` for all four of its blocks. Every third turn latches a new snapshot, so
each part is sent twice, and turn t sends part (2t + g - 1) mod 3 in group g, so that each part also passes through beats
4 to 7, which RELAY leaves to PRISM while it transfers a file. The latch signs the snapshot (`PH_REPLY_CHECK`,
the word after the status in the third packet: the reply's magic rotated left by `PH_REPLY_ROT` and XORed with each status
word), and each packet's tag carries the part, the snapshot's serial and a check of the packet's own twelve words.
Overloop's and RELAY's replies use the same cells, and on the device a copy of the reply can hold rows 17-20 of one block's
reply and rows 29-31 of another's (finding 363, "PRISM's RATE text blinks at rest"); while the transport played on the
owner's DTII most copies did, and with a different packet in every block almost no snapshot came whole (finding 399,
"PRISM's NO LINK while the transport plays"). With each packet held for four blocks, a copy whose rows come from two
blocks of one group is whole; CF drops a packet whose own check differs and takes a snapshot only when its check agrees.
CF assembles it in the audio interrupt, so UI-task scheduling cannot lose a page. The three packets may come in any order,
twice, or after a packet of the next snapshot: CF keeps two snapshots in assembly, each by its serial, and takes one
whole when its three parts are in, unless it is older than the last one taken (finding 392, "PRISM's RATE says NO LINK
while playing"; a reader that took only part 0 first lost every snapshot when the device read the replies in swapped
pairs). The counters `phrase_control_link` (packets, taken, late, refused, early, again, longest gap in frames, gaps of
750 frames or more, packets dropped by their own check) can be read from the device to see how the replies arrive. The UI
copies the completed snapshot with interrupts masked briefly (`dkrt_phrase_snapshot`). No allocation, drawing or settings
write occurs in the interrupt.

## Tests

- `tests/control.test.ts` compiles `src/control.c` with stand-ins for the settings: values to control words, the ranges,
  SYNC's zone of the beat at every tempo and its frames for every zone and ratio against the formula, the bound at the top,
  the checksum, persistence (HOLD not kept, another format ignored, values clamped),
  the status assembly, and copies that mix two replies (the times from Overloop's carrier or from the snapshot's own
  second packet, the error word from the carrier, a wrong check): the last whole snapshot stays; and replies read out of
  order (swapped pairs in both alignments, a block late now and then, part 0 again between parts 1 and 2, a whole late
  older snapshot, two snapshots interleaved, a restart of the serial): the status never goes stale for more than a few
  blocks, and an older snapshot is not taken after a newer one; and copies that hold rows 29-31 of a block one to three
  before or after (in order and in swapped pairs): with the schedule before finding 399 no snapshot came whole, now the
  status is stale only until the first one is.
- `tests/transport.rig.test.ts` runs the assembled receiver and reply on the concrete SHARC rig
  (`tools/patchkit/pk_phrase_transport_probe.py`): a valid frame is copied, each kind of invalid frame is refused and the
  next valid one accepted, the reply follows the beat (the carrier in the first group of each turn and before the first
  latch, each packet held for its group with its tag, a new snapshot every third turn, the third part carrying the
  snapshot's check), and the register context is preserved.

```bash
pnpm nx:pilot run core/phrase-control:test-host
pnpm nx:pilot run core/phrase-control:test-dsp
```
