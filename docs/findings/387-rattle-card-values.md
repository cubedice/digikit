# 387. RATTLE values with the Sound on the card (step 4d)

Step 4d of the [RATTLE plan](../plans/rattle-track-fx.md). Digitakt II OS 1.17, 2026-12-02. Tested on the host and in the emulator with
the SHARC core; nothing here ran on hardware. Marks as in `docs/FINDINGS.md`: every result is **[D]** unless it is marked otherwise.

## The format

No byte goes into a field that stock firmware reads or defines (finding 385). Every value set is DRIVE, TONE, SAG, CAB, OUT (a signed
byte), ROUT and RAT; a set at the initial values is no set (as in the store, finding 386), and a decoder refuses a value out of its range.

| Where | What | Who writes it | Who reads it |
| --- | --- | --- | --- |
| A Sound record's positions 4..28 step 4 (record + 0x24 + 8 i, two bytes each, i = 0..6), when CANOPY and RELAY left them zero | the payload, 14 bytes: `0xd2 'R' 'T' 'L'`, version 1, the seven values, CRC-16/CCITT (init 0xffff) of the 12 bytes before it | the Sound writer's client `rattle_sound_saved`, after CANOPY's | the Sound loader's client `rattle_sound_load_begin` (RATTLE's 16 bytes of the loader frame), applied at `rattle_sound_load_end` |
| The kit record's tail, `+0x573e..+0x5800` (194 bytes) | `RTKT`: tag, a big-endian length of the rest, version, a track mask, for each track in it the values and a seal (9 bytes), CRC-16 of all before it: at most 155 bytes | the kit serializer, before its tail magic's store (`0x400dbee4`); the tail is cleared first | the kit loader's return (`0x400db898` wrapped) |
| The pool block's gap after its 128 records, `block + 0x22a84..+0x22c00` (380 bytes; the project file's `0xdc8484..0xdc8600`) | `RTPL`: tag, length, version, a count, for each Sound its index, values and seal (10 bytes), CRC: 37 Sounds | the pool serializer's return (`0x400dbd7c` wrapped); the gap is cleared first | the project loader's return (`0x400df95a` wrapped), from image + 0xdc8484 |
| A +Drive preset slot after its 0x45a bytes (slot + 0x45a..+0x46c, in the slot's third sector) | `RTPR`: tag, length, version, values, seal, CRC: 18 bytes | the slot writer (`0x401309a6`, its sector write at `0x40130a1e`) | the slot reader (`0x4012f8c0`, its sector read at `0x4012f91c`), applied at the Sound load that follows |

A Sound whose positions are taken (any nonzero byte that is not RATTLE's magic: CANOPY's formats, RELAY's `0xd1 'RLY'`) has its values in
the entry of its container. The seal is FNV-1a over the 0x455 bytes of the Sound record as written, folded to 16 bits: a Sound that a
firmware without RATTLE saved over a stale entry (a reused buffer, the working copy, a re-saved preset slot) no longer matches it and
takes none.

## The sites

- **The kit serializer** `0x400dbdca` (record a2, kit a3) has eight callers, and each gives it a record of 0x5800 bytes: the project
  serializer (image + 0xae0200 + 0x5800 k), the kit's mirror job (`KitActive::vfunc_25` posts `FUN_40035770`: the working copy), the Temp
  kit save `FUN_400437a2` (the fixed buffer `0x40996ce4`, written to the card as 0x5800 bytes), the kit file `MmcFs::vfunc_29` (a zeroed
  heap block of 0x5800), the two SysEx dumps (`kitStorageContainer_t`, `FUN_400e2faa`: zeroed 0x5800 buffers), the directory listing
  (`FileSystemDirectory`, a stack buffer of exactly 0x5800 at a6 - 0x5800) and the new project's default kit (`FUN_400354f8`, from
  `FUN_4004234e` and the project builder `FUN_4013155e`, both at a 0x5800 stride). So the tail is always the record's own memory. The site
  `0x400dbee4` (`move.l #0xbacef00c,d1`, six bytes) runs after the 16 Sound records; d0, d1, a0 and a1 are dead there.
- **The pool serializer** `0x400dbd7c` has two callers: the project serializer (image + 0xda5a00, flag 0x10) and the pool's mirror job
  (`FUN_40052e76`: the working copy). The plan named the project serializer's header store; that store runs only with flag 0x40 and the
  mirror never reaches it, so the serializer's return is the site.
- **The project loader** `0x400df95a` (project, image, progress) loads 128 patterns, 129 kits through the kit loader (so `RTKT` comes with
  each), then the pool records from image + 0xda5a04 into project + 0x119cade (the store's pool base, `0x4291377a`).
- **The kit loader** `0x400db898` (kit, record) has six callers: the project load, the kit reload (`FUN_40044536`), the reloads' temporary
  kit (`FUN_400484dc`), `FUN_400488c8`, `FUN_400dfdaa` and `FUN_400e1528`.
- The three wrapped functions start `lea (-N,sp),sp; movem.l ...,(sp)`; the wrappers replay that and call the stock body, as the track
  keyboard's pattern hooks do, and return its result unchanged.

## The +Drive slot and its last sector

- `MmcFs::vfunc_13` saves a preset from a heap block of 0x46c bytes whose data starts at +0x10: the 0x45a bytes have 2 to spare, so the
  trailer cannot be appended in place. The reader's callers (`MmcFs::vfunc_12`, `vfunc_15`) read into heap blocks of exactly 0x45a bytes.
  The hooks therefore replace the sector write's and read's buffer and length: the writer copies the 0x45a bytes and the trailer into
  RATTLE's own 16-byte aligned buffer and writes 0x46c bytes from it; the reader reads 0x46c bytes into it, copies 0x45a back into the
  caller's buffer and keeps the trailer. Both run under the MmcFs lock (`+0x1e034`), so one buffer serves.
- **A hook returns where its displaced instructions end, not where its site's rule ends.** patchkit writes the 6-byte `jmp` over the
  fewest whole instructions that hold it and resolves `hook.<site>.return` to their end: at both preset sites (rules of 12 bytes:
  `pea (0x45a).w; move.l d0,-(sp); move.l aN,-(sp); jsr`) that is site + 6. The first build jumped back to site + 12, past a call the
  stock then made twice with a broken stack, and the UI task stopped at the +Drive save. The writer's hook now pushes the length and
  the sector, swaps the buffer argument and resumes at site + 6, where the stock pushes the MmcFs and calls; the reader's hook makes the
  call itself and leaves at a declared address after it (`cf.storage.site.preset_read_done`, site + 12).
- **The last sector.** The MmcFs sector write `0x4012ff92` writes through the block write `0x4012e39c`, which always transfers whole sectors:
  ceil(bytes / 512) of them. From a 16-byte aligned buffer the DMA reads the sectors straight from memory, so the rest of the last sector is
  whatever lies after the buffer; from an unaligned one it copies `bytes` into the bounce buffer `0x4fe69300` and sends whole sectors from
  there, so the rest is that buffer's earlier content. A stock preset save therefore writes three sectors, 0x45a bytes of the record and
  422 bytes of leftover memory, and never touches sectors 3..7 of the slot. The read `0x4012e1b6` reads whole sectors into the bounce
  buffer and copies `bytes` out. A trailer of 18 bytes inside the third sector (0x45a..0x46c) changes neither the number of sectors nor
  their place, and a stock save over the slot puts leftover memory there, which the CRC and the seal refuse. So the hooks stand, and the
  fallback (losing a CANOPY or RELAY preset's values) is not needed.
- A preset copy keeps the values: it loads the Sound (the read's trailer) and saves it again through the Sound writer, whose taken
  record the slot writer then sends with the trailer of that Sound's values. **[C]** The first version also let the writer take the
  last read trailer for any record it sealed; that went with the fix below.

## The trailer belongs to the load of its own read (fixed after review)

**[C]** The first version kept the last read trailer (`rc_read`) until the next read and applied it to *any* later Sound load of a taken
record with the same seal. The failing case, now in `rattle-card.device.test.ts` (CANOPY tracks, step 3b): a CANOPY preset with RAT 100
and DRIVE 90 loaded onto track 2, track 2 set back to the initial values (no values, so no `RTKT` entry for it), a project save and a
kit reload (FUNC + NO) in the same session. Track 2's record in Temp is the preset's record (same seal), so its load took RAT 100 and
DRIVE 90 back (run before the fix: `rat 100, set 1`).

The stock +Drive load is one read and one load: `MmcFs::vfunc_12` (`0x40130f4e`) reads the slot into a heap block of 0x45a bytes with
`FUN_4012f8c0` and at once, under the MmcFs lock, loads the Sound from block + 5 into a heap Sound with `0x400db3b2`, then frees the
block. The only other caller of the reader, `vfunc_15`, reads type 1 records (`FUN_400dafec`, no Sound load). The LOAD menu's three
reads per load (finding 387 above) are three such pairs. Every stock write of a Sound record into a slot runs the Sound writer first
(`vfunc_13` `0x40131cda`); the other slot writers (`vfunc_16`, type 1, and the SysEx receivers `0x400a7ff0`, `0x400a80ae`,
`presetStorageContainer_t`) write received or type-1 bytes.

So `rattle_preset_read` keeps the trailer with the record address of its load (buffer + 5), and `rattle_sound_load_begin` applies it
only to a load from that address, which consumes it (any load from there, applied or not). The slot writer takes only the last saved
Sound's values (`rc_saved`). Host (`cf_harness.c`): a second load of the same record from another buffer and a second load from the
read's buffer take nothing; a copy (the read's load, then the Sound writer) keeps the values; the same Sound saved again without values
writes no trailer; a new read's load takes it again. Emulator: the failing case above passes, with `trailerLoads` unchanged by the kit
reload, and the CANOPY preset load (three reads, three loads) still takes the trailer.

## The working copy

A view's edit (`rattle_sound_put`, the only path that changes values without a stock change) marks its kit or the pool. Two seconds after
the last edit the image tick `rattle_card_tick` writes the marked kits' records in the firmware's working copy (arena `0x4099d588` + 0x110 +
0xae0200 + 0x5800 k, refused unless its magic words and version 4 are there) and the pool block (+ 0xda5a00, version 3): each free
Sound record takes its payload (a record whose Sound lost its values loses RATTLE's), then the kit or pool entry. The record write is
masked against the firmware's save task. Stock changes (pastes, loads, reloads) are left to the firmware's own mirror, which runs the
serializer hooks; RATTLE writes nothing for them, so it never puts new values on a record the firmware has not updated.

## Not here

- **The page reload** (the page key and NO, `FUN_400484dc` with a parameter list) copies the page's stock parameters a halfword at a time
  from a temporary kit loaded from Temp, so RAT keeps its value (measured below). Its restore needs the view (RAT on the extension page,
  all seven in the detail view) and is step 4g's. What 4d gives it: the temporary kit's Sounds take their values from Temp through the
  kit loader's hooks, as sealed temporaries; the kit is released (`FUN_40197d26`) before `FUN_400484dc` returns, so a 4g hook must take
  them before that.
- **Locks** (`RTLK`, step 4f) and the DSP following a Sound at a trig (step 4e).

## Proof

- **Host** (`runtime/platform/rattle/tests/cf.test.ts`, 15 pass; the card cases of `tests/cf_harness.c` through core/sound-watch's real
  dispatch): the payload's layout, CRC, version, range and initial-values refusals; the writer puts it at positions 4..28 step 4 (32 stays
  zero) only into a free record and leaves CANOPY's and a failed save alone; the loader's values, none for a free or taken record; a kit
  with CANOPY tracks 2, 5 and 11 (11 without values): `RTKT` with tracks 2 and 5, the stale tail cleared, every track back through the
  loader and the entry, a broken record seal and a failed load refusing; the pool with 40 taken records: `RTPL` fills its 380 bytes with
  37, the 38th is left out and counted; the trailer through a write and a read into another buffer, a preset copy keeping it, a stock save
  (leftover bytes) and a failed read giving none; the working copy two seconds after the last edit (not at 1.999), its payloads, a
  payload removed with the values, the kit entry for a taken record, the pool, a refusal where no kit record is.
- **Emulator** (`runtime/platform/rattle/tests/rattle-card.device.test.ts`; image core/rattle and core/health with `fx.dks`, plain half
  209 s; image core/rattle, core/instrument-play, core/track-keyboard and core/health with `canopy.dkm` and its services, CANOPY half 212 s;
  results in `out/rattle-card/plain.json` and `canopy.json`):
  - The views put RAT 100 and DRIVE 90 on track 1 and RAT 30 on track 2 (kit 0). Two seconds later the working copy's kit 0 record holds
    their payloads (`d2 52 54 4c 01 5a 40 14 01 00 00 64 ..`; one write, no refusal). DigiKit's restart with `DKRT_SAVE_MODE` 2 (the boot
    record writer alone) brings both back through the payload (2 payload loads).
  - A pool save of track 1 gives pool Sound 001 its values. A +Drive save of track 1 and its load onto track 3 give track 3 RAT 100 and
    DRIVE 90 through the payload.
  - A project save (FUNC + SETTINGS, YES) writes the payloads. RAT 20 on track 1, then FUNC + NO on the main screen (the pattern reload
    from Temp, whose kit path is the PATTERN menu's kit reload `FUN_40044536`: 16 Sound loads): RAT 100 again, track 2 kept 30. RAT 60 on
    track 2, then TRK + TRIG 2 + NO (the track sound reload, 16 Sound loads into the temporary kit, then the Sound's copy): RAT 30 again.
    RAT 50 on track 2, then FX + NO (the page reload): still 50 (step 4g).
  - A fresh emulator on the card the guest wrote, and the stock project load (SETTINGS, YES four times): tracks 1 to 3 and pool Sound 001
    have their saved values.
  - The same card on an image without core/rattle (core/health alone): the project loads, track 1's Sound has the same 71 parameters as in
    the run with RATTLE and as before the save (parameter 0, which positions 4..32 load into, is 0), and PLAY and STOP leave no fault.
  - CANOPY on track 1, its values RAT 100 and DRIVE 90 set in the store. The project save writes the kit entry (2 kit-entry tracks written
    during the save; the plain tracks have no values, so no payload). RAT 20, then FUNC + NO: the entry restores RAT 100 (1 applied).
  - A +Drive save of the CANOPY track writes the trailer (1). The card's overlay holds it at sector 0x12002, the third sector of slot 0
    (`(slot + 0x2400) * 8`), at +0x5a: `RTPR` with DRIVE 90 and RAT 100. Its load onto track 2 makes track 2 a CANOPY track with RAT 100
    and DRIVE 90 through the trailer (the LOAD menu read the slot 3 times and loaded the Sound 3 times, each with the trailer).
  - A fresh emulator on the written card with `canopy.dkm` selected, and the stock project load: the CANOPY track 1 has RAT 100 and
    DRIVE 90 through the kit entry.
- `rattle-values.device.test.ts` (step 4c) now expects the +Drive load onto track 2 to take the record's payload (RAT 20, DRIVE 90).
- The owner's image set with core/rattle applies: cf.expansion 546,740 of 1,396,736 bytes (step 4c: 541,704). core/rattle's object has
  3,746 bytes more text (card.c and card.s), 22 more of rodata and 1,234 more of bss (the preset buffer is 1,138 of them): 16,322 of
  text and 25,915 of bss in all.
- No seam changed: `rattle_fx` stays version 1, and `services/fx.dks`, `instrument.dks` and `track-keyboard.dks` are unchanged. The image
  installs alone.

## Open [O]

- Hardware.
- A RELAY Sound (its payload lives in CANOPY's store, so it takes the same entries; not driven).
- The pool entry in the emulator: no pool Sound in these runs was a CANOPY Sound with values (the host covers `RTPL` and its limit).
- The emulator's +Drive is the stock block layer on the emulated eMMC; that a real card writes the third sector as the emulator does is
  read from the code, not measured.
- A stock firmware's save over a slot or a kit record with a stale entry: the host covers the seal; no emulator run had a stock image save
  over a RATTLE project.
- The page reload's restore (step 4g).
