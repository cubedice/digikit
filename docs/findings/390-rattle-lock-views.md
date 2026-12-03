# 390. RATTLE step 4g: the views of locks, the trig operations and the page reload

Step 4g of the [RATTLE plan](../plans/rattle-track-fx.md): the Track FX extension page's H and the RATTLE detail view show what a held
trig plays and which of its controls are locked, the page keys with trigs held are the stock's trig operations, and the page reload
restores RATTLE's values from Temp. Digitakt II OS 1.17, 2026-12-03. Marks as in `docs/FINDINGS.md`: **[D]** read in this branch's
sources or the firmware database, or measured once in the emulator; nothing here ran on hardware.

## Held trigs [D]

- **The values**: with trigs held (or while live recording, on the playing step) the cells show the first held trig's values: its
  RATTLE locks (finding 389) over the Sound's values (`ui.c` `shown_values`). The help header of a turned cell shows the same value.
- **The highlight**: a locked cell's value box is inverted, as a stock locked value is drawn (and as CANOPY's cells show theirs):
  `dk_fw_draw_fill_rect` with colour -1 over the value's box (x - 1 .. x + 21, y + 6 .. y + 24 in the firmware's coordinates). With no
  trig held, or a held trig without RATTLE locks, the page draws as in step 4b.
- **Beside the send cells**: RATTLE's lanes of indices 69 and 70 are the Sound indices of the fx service's send amounts (finding
  385), which the page's cells A and B show. A held trig with RATTLE locks in lanes 69 and 70 draws A and B exactly as with no trig
  held (the emulator compares their pixels): the send cells show the send effect's amounts, not the lanes, while H shows its lock.

## The page keys with trigs held [D]

With a trig held, the stock reads RECORD, STOP and PLAY on the page as trig copy, paste ("PASTE 1 TRIG") and clear (every lock of the
trig), measured in the emulator: they carry RATTLE's lanes with the trig's other locks, and the Sound stays. RATTLE's page operation
(step 3: copy, paste and clear of RAT on the Sound) runs only with no trig held (`page_operation` returns when a trig is held).

## The page reload [D]

FX + NO on the Track FX pages is the stock page reload, `FUN_400484dc(kit, track, list)`: it loads the kit from Temp into a temporary
kit, copies the page's parameters (the list, a vector of indices) from the temporary kit's Sound into the live one, and releases the
temporary kit at `0x40048726` (`pea -4(a6); jsr 0x40197d26`, the shared pointer's release). A hook there (`cf.project.hook.reload_release`,
10 bytes; `card.s` `rt_page_reload_site`) calls `rattle_page_reload(kit, track, list, temp, result)` first, with the temporary kit still
held:

- on the extension page it restores RAT, in the detail view all seven values, from the temporary kit's Sound, whose values came from
  Temp through the kit loader's hooks (step 4d) when that load succeeded (`rattle_card_kit_ok`, the last kit load card.c saw);
- the sound reload (TRK + TRIG + NO, an empty list) is left alone: its stock copy of the whole Sound brings the values with it (step 4d);
- a view of another track, or no RATTLE view, changes nothing.

## Tests [D]

- `tests/rattle-ui.device.test.ts` (emulator, DT2 1.17 with the SHARC core): with step 1 held, H shows the lock's value with its box
  inverted (`rattle_ui_debug[8]`, the cells drawn locked, and the frame) and nothing is drawn locked once it is released; the detail
  view with DRIVE and RAT locked on the held trig draws both locked; A pressed and released with the trig held clears DRIVE's lock and
  keeps RAT's; RECORD, STOP and PLAY with step 1 and FX held copy the trig, paste it on step 3 and clear step 3: the lanes move, the
  Sound and RATTLE's page operations stay; FX + NO in the detail view after edits restores all seven values from Temp, on the
  extension page RAT (`rattle_ui_debug[9]`).
- `tests/rattle-ui-sends.device.test.ts`: with two send effects, step 1 takes RATTLE locks in lanes 0, 69 and 70 (RAT on H, TONE and
  OUT in the detail view); with it held H is drawn locked, the send cells' pixels equal those with no trig held, and the send amounts
  stay 40 and 30. This test passed only with a one-line change of core/midi-events outside this branch: in its image (core/rattle on
  core/dynfx, now with core/track-keyboard and so core/midi-events) the send effects' DSP parts never finish loading
  ([finding 391](391-rattle-lock-cost.md), "Found on the way").

## Cost [D]

The owner's image set: cf.expansion 572,260 of 1,396,736 bytes (step 4f: 571,572; +688), container 443.0 KB free, `preflight`
OK; one hook more (`cf.project.hook.reload_release`, 10 bytes). No seam changed.

## Differs from the plan

- **Page copy, paste and clear with trigs held** are the stock's trig operations, not RATTLE's page operations on the held trigs: that is
  what the stock does with these keys while a trig is held (measured), and the trig operations already carry RATTLE's lanes.
