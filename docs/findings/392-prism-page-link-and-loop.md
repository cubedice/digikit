# 392. PRISM's page: NO LINK while playing, ARM and XFAD that do not follow, and INPT's loop symbol

Four reports from the owner's Digitakt II on image `a76201dd` (main as of PR #57), OS 1.17, 2026-12-03: RATE says `NO LINK`
now and then while the transport plays; a press of H (ARM) does not arm at times; the loop symbol looks clipped and its arrow
is wrong; XFAD does not move with H. Marks as in `docs/FINDINGS.md`: **[D]** measured here, on the host or in the emulator;
**[O]** open: nothing here ran on hardware.

## 1. NO LINK while playing

**What the page needs.** RATE's graphic says `NO LINK` when PRISM's status is not fresh (render.c `link_error`), and
`dkrt_phrase_snapshot` calls it fresh only when a whole snapshot was taken within the last 750 blocks (half a second) and its
heartbeat moved within 750 blocks. A snapshot is 32 words in three reply packets: the DSP side (`_phrase_reply`) sends, in
four blocks, Overloop's carrier and then parts 0, 1 and 2 of a snapshot latched and signed at part 0, all in the same cells.
The ColdFire assembles them in the block interrupt (`reply`, `src/control.c`).

**The defect [D].** The assembly took a snapshot only if its part 0 came first and no part 0 came between it and the last
part: part 0 reset the assembly, and a part of another serial was dropped. Any reader that does not see the replies in their
order loses snapshots, and one order loses all of them. The harness `tests/control_harness.c` replays the DSP's own
packets in the orders below, 4,000 blocks each, and counts the most blocks in a row that `dkrt_phrase_snapshot` said the
status was not fresh, the page's NO LINK (3 is the start, before the first snapshot is whole):

| order the ColdFire reads the replies in | before | after |
| --- | ---: | ---: |
| as sent | 3 | 3 |
| swapped pairs, `1 0 3 2 ...` | 3 | 3 |
| swapped pairs, `2 1 4 3 ...` (part 1, part 0, carrier, part 2) | **4,000, no snapshot ever** | 3 |
| the reply of the block before read again in place of this one, one block in three (random) | 4 | 4 |
| part 0 read again between parts 1 and 2 | snapshot lost | taken |
| a whole older snapshot read after a newer one | taken (the page steps back) | ignored |
| two snapshots interleaved | taken | taken |
| the DSP side restarted (serial 1) | taken | taken |

**Why the device reorders [D, from earlier findings].** The reply records alternate and are sent while the next block runs
(core/dsp-link's README: the record of block B can be read after block B+1's hooks); the ColdFire has read replies late,
twice, and one block out of order inside a nine-block gap while playing ([finding 363](363-loop-link-jitter.md),
[finding 367](367-canopy-track-drop.md), [finding 376](376-canopy-session-late-reply.md): a row read just after another can
still hold an older frame). A swap of each two replies in turn, in the alignment where part 1 comes before part 0, stops every
snapshot for as long as it lasts; while it lasts more than half a second the page says NO LINK, and when the alignment
changes the status comes back. That matches "intermittently when transport is playing". Overloop's status is one packet and
its receiver drops an older heartbeat (`loop_reply_frame`), so the same order leaves Overloop's page alone.

**Not reproduced off hardware [D].** The emulator delivers every reply in order: with PRISM on track 1 and the transport
playing, the page was fresh at 30 looks of 30 over three seconds (`link.device.test.ts`). The order above is the strongest
mechanism the evidence supports; it is not observed on the device.

**The fix.** CF keeps two snapshots in assembly, each by its serial; a packet goes to its snapshot's piece in any order, a
packet read again changes nothing, and a snapshot is taken when its three parts are in and its check agrees, unless it is
not newer than the last one taken (1 to 8 serials behind is late; any other distance is newer or a restarted DSP side).
After a take, every piece not ahead of it is cleared. The DSP side (`control.s`) is unchanged. New counters,
`phrase_control_link[8]`: packets, taken, late, refused, early (part 1 or 2 before part 0), again (a part read twice), the
longest gap between two takes in blocks, and the gaps of 750 blocks or more. ColdFire statics +208 bytes (86 words for 34).

**To confirm on the device [O], read only.**

- On the installed image `a76201dd`: while the page says NO LINK, PEEK core/phrase-control's statics from that image's plan
  (`runtime-dt2.plan.json`): `fragments` alternating between 1 and 5 (part 0, then part 2, never part 1) and
  `assembled_seq` not moving while DSP `_ph_reply_serial` moves is the order above.
- On the new image: PEEK `phrase_control_link` while playing. Early (word 4) or again (word 5) climbing shows the reorder;
  word 6 under 750 and word 7 at 0 show that no gap reached NO LINK.

## 2 and 4. ARM and XFAD while PRISM's status is missing

**The repaint [D].** `phrase_ui_tick` repainted the page when PRISM's heartbeat moved by 60 blocks, at an edit, or when PRISM's
freshness changed, and never for Overloop's state. ARMD, the XFAD number and the crossfader are Overloop's: the press or turn
repaints at once, before Overloop's status shows the change, and the change itself was drawn at PRISM's next heartbeat
repaint. While PRISM's status is missing (item 1) there is none, and only the stock view's own redraws come. In the emulator,
with PRISM's status cut on purpose (the check cell of its reply moved, so every snapshot is refused) and the transport
playing, the page drew at 150, 650, 1,000 to 1,300 and 1,650 ms of two seconds, against every 100 ms while fresh. Before the
fix, ARMD was not drawn 550 ms after the press in one run of two, and Overloop's armed change (loop 2, XFAD to LOOP, ARM ended)
was drawn 300 ms after Overloop reported it. The fix repaints also when Overloop's heartbeat moves by 60 or its status comes
or goes. After it, in the same run: the page drew every 50 to 100 ms while PRISM's status was cut, ARMD was drawn, the
crossfader was drawn where Overloop applies it, and the armed change was drawn 100 ms after Overloop reported it (the test
asks for 150 ms at most).

**H through a gap in Overloop's status [D].** The page shows the last loop Overloop reported until `pu_loop` gives it up (60
passes without a status), but H's turn needed a fresh status and a loop (`pu_has_loop`), and its press a fresh status: in
such a gap the page showed XFAD and a slider while a turn did nothing, and a press did nothing. H now acts on the loop the page
shows (`pu_loop_shown`): a turn while the shown state has a loop, a press while Overloop reports or has reported. The host test
`loop_gap` (`tests/ui_harness.c`) turns and presses H in such a gap (both did nothing before) and after the page gave the loop
up (both do nothing).

Overloop's own page is unchanged: it repaints on Overloop's heartbeat (48 blocks) and its status is one packet.

## 3. INPT's loop symbol

With INPT at LOOP, G's graphic was a 13 x 11 box (x 79 to 91, y 43 to 53 on the OLED, cell centre 85) whose left side was
missing while the loop was empty, so that it looked cut off at the left; the "arrow" was one pixel at (82, 44), under the top
line. The cell in the emulator's screens before and after the fix, x 76 to 94 and y 41 to 53 (`#` a lit pixel):

```
    before, no loop      before, a loop       after, no loop       after, a loop
x   6789012345678901234  6789012345678901234  6789012345678901234  6789012345678901234
41  ...................  ...................  ........#..........  ........#..........
42  ...................  ...................  ........##.........  ........##.........
43  ...#############...  ...#############...  ..#.#.#.###.#.#.#..  .#################.
44  ......#........#...  ...#..#........#...  ........##.........  #.......##........#
45  ...............#...  ...#...........#...  #.......#.........#  #.......#.........#
46  ...............#...  ...#...........#...  ...................  #.................#
47  ...............#...  ...#...........#...  #.................#  #.................#
48  ...............#...  ...#...........#...  ...................  #.................#
49  ...............#...  ...#...........#...  #.................#  #.................#
50  ...............#...  ...#...........#...  ...................  #.................#
51  ...............#...  ...#...........#...  #.................#  #.................#
52  ...............#...  ...#...........#...  ...................  #.................#
53  ...#############...  ...#############...  ..#.#.#.#.#.#.#.#..  .#################.
```

The new symbol (`loop_glyph`, render.c) follows `sdk/glyphs/digikit/STYLE.md` and the SDK's `play/fwd-loop` mode glyph (a
bold arrow with a solid head over a return path): a 19 x 11 path round with its corners cut by one pixel, solid while the loop
holds material and dotted while it is empty (every other pixel, none beside the arrowhead), and on its top line a solid
arrowhead five rows high pointing right, its tip on the line. Overloop's page has no such symbol (a ring for ARM and a fader),
so there is nothing to match there. Host test `loop_icon` checks the pixels in both states.

Screens: `~/digikit-data/out/prism-ui-1203/before/` and `after/`, `b-inpt-loop-open` (INPT at LOOP, no loop),
`c-inpt-loop-closed` (a loop), and the other states of the device test (`a` live, `d` NO LINK, `e` ARMD while NO LINK, `f`
loop 2 while NO LINK); `*-cell-g-x12.png` and `*-cell-g.txt` for G's cell.

## What changes on the device

core/phrase-control's ColdFire object (`build/control-cf.dko.json`; its DSP object is unchanged) and core/phrase-ui's
(`build/phrase-ui-cf.dko.json`): both are image adapters, so the DTII image changes. `fx.dks`, `prism.dkm` and Overloop's
files do not.

## Tests

- `runtime/platform/phrase-control/tests/control_harness.c`: the orders in the table, and the counters.
- `runtime/platform/phrase-ui/tests/ui_harness.c`: `loop_gap`, `loop_icon`.
- `modules/fx/digikit/prism/tests/link.device.test.ts` (DTII emulator): fresh while playing; INPT's symbol open and closed;
  PRISM's status cut: NO LINK, then H to 64 and the crossfader drawn where Overloop applies it, ARM drawn, the armed change
  drawn within 150 ms; the status back.
