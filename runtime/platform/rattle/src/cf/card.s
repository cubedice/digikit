/* DT2 1.17 hooks of core/rattle's card format (docs/plans/rattle-track-fx.md, step 4d; finding 387). card.c does the work.
 *
 * The kit loader, the pool serializer and the project loader are wrapped as core/track-keyboard wraps the pattern serializer: the
 * displaced prologue is replayed, the stock body runs, and RATTLE's client gets the first two arguments and the stock result, which
 * the wrapper returns unchanged. The kit serializer's site sits before its tail magic's store. The preset slot's writer and reader
 * sites replace the push of the length 0x45a and of the sector. A hook returns to the end of the whole instructions it displaces
 * (`hook.<site>.return`), which is not always the site's declared length: here six bytes of the twelve. */
    .text
    .even

    .macro rt_wrap symbol, callback, frame, registers, resume
    .globl \symbol
\symbol:
    lea -12(%sp),%sp
    movem.l %d2/%a2-%a3,(%sp)
    move.l 16(%sp),%a2
    move.l 20(%sp),%a3
    move.l 24(%sp),-(%sp)
    move.l %a3,-(%sp)
    move.l %a2,-(%sp)
    bsr.s 1f
    lea 12(%sp),%sp
    move.l %d0,%d2
    move.l %d2,-(%sp)
    move.l %a3,-(%sp)
    move.l %a2,-(%sp)
    jsr \callback
    lea 12(%sp),%sp
    move.l %d2,%d0
    movem.l (%sp),%d2/%a2-%a3
    lea 12(%sp),%sp
    rts
1:
    lea \frame(%sp),%sp
    movem.l \registers,(%sp)
    jmp \resume
    .endm

    /* the kit loader (kit, record), the pool serializer (block, pool, flag) and the project loader (project, image, progress) */
    rt_wrap rt_kit_load_entry, rattle_kit_loaded, -32, %d2-%d4/%a2-%a6, rt_kit_load_resume
    rt_wrap rt_pool_save_entry, rattle_pool_saved, -16, %d2-%d3/%a2-%a3, rt_pool_save_resume
    rt_wrap rt_project_load_entry, rattle_project_loaded, -36, %d2-%d5/%a2-%a6, rt_project_load_resume

/* The kit serializer after its 16 Sound records, record a2 and kit a3: RATTLE writes the record's tail. d0, d1, a0 and a1 are dead
 * here (d1 is loaded next, d0 is set before the return, a0 and a1 are not read again). */
    .globl rt_kit_save_site
rt_kit_save_site:
    move.l %a3,-(%sp)
    move.l %a2,-(%sp)
    jsr rattle_kit_saved
    addq.l #8,%sp
    move.l #0xbacef00c,%d1
    jmp rt_kit_save_resume

/* The preset slot writer, in place of `pea (0x45a).w; move.l d0,-(sp)`: 0(sp) is the buffer (d3), d0 the slot's sector. RATTLE answers
 * the buffer and the length to write (rattle_preset_out); the buffer argument is replaced, the length and the sector pushed, and the
 * stock pushes the MmcFs and calls the sector write at site+6. d1, a0 and a1 are dead (that call clobbers them). */
    .globl rt_preset_write_site
rt_preset_write_site:
    move.l %d0,-(%sp)
    subq.l #4,%sp
    pea (%sp)
    move.l %d3,-(%sp)
    jsr rattle_preset_out
    addq.l #8,%sp
    move.l (%sp)+,%d1
    move.l %d0,4(%sp)
    move.l (%sp)+,%d0
    move.l %d1,-(%sp)
    move.l %d0,-(%sp)
    jmp rt_preset_write_resume

/* The preset slot reader, in place of `pea (0x45a).w; move.l d0,-(sp)`: 0(sp) is the caller's buffer (d3), d0 the slot's sector, d2 the
 * MmcFs. The hook calls the sector read itself, into the buffer RATTLE answers (rattle_preset_in); rattle_preset_read then copies the
 * record into the caller's buffer and keeps the trailer. It leaves after the stock call's place (cf.storage.site.preset_read_done) with
 * the read's result in d0 and the call's five arguments on the stack, as the stock call leaves them. */
    .globl rt_preset_read_site
rt_preset_read_site:
    move.l %d0,-(%sp)
    subq.l #4,%sp
    pea (%sp)
    move.l %d3,-(%sp)
    jsr rattle_preset_in
    addq.l #8,%sp
    move.l (%sp)+,%d1
    move.l %d0,4(%sp)
    move.l (%sp)+,%d0
    move.l %d1,-(%sp)
    move.l %d0,-(%sp)
    move.l %d2,-(%sp)
    jsr rt_fw_fs_read
    move.l %d0,-(%sp)
    move.l %d0,-(%sp)
    move.l %d3,-(%sp)
    jsr rattle_preset_read
    addq.l #8,%sp
    move.l (%sp)+,%d0
    jmp rt_preset_read_done

/* The stock reloads FUN_400484dc (project, from Temp, kit, track, parameter list), where they release the temporary kit they loaded
 * from the card (`pea -4(a6); jsr` the shared_ptr release): RATTLE's page reload (rattle_page_reload, ui.c, step 4g) reads the
 * temporary kit's Sound first. a6 is the stock frame: the kit at 16(a6), the track at 20(a6), the list at 24(a6), the temporary kit
 * at -8(a6); d2 is the result. d0, d1, a0 and a1 are dead here (the release clobbers them). The hook replays the release and resumes
 * after it. */
    .globl rt_page_reload_site
rt_page_reload_site:
    move.l %d2,-(%sp)
    move.l -8(%a6),-(%sp)
    move.l 24(%a6),-(%sp)
    move.l 20(%a6),-(%sp)
    move.l 16(%a6),-(%sp)
    jsr rattle_page_reload
    lea 20(%sp),%sp
    pea -4(%a6)
    jsr rt_fw_sp_release
    jmp rt_page_reload_resume
