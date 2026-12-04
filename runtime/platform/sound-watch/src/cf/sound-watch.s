/* DT2 1.17 stock Sound hooks of core/sound-watch: the Sound loader `0x400db3b2`, the Sound writer `0x400dba94`, the Sound
 * initializer `0x400e65c8` and the machine-type write `0x4005179e`. sound-watch.c hands each event to the clients.
 *
 * These entries were core/instrument-play's (sound-load.s and sound-persist.s, finding 351). They moved here so that RATTLE can
 * share them (docs/plans/rattle-track-fx.md, step 4b). The register use and the replayed stock instructions are unchanged. */
    .text
    .even

/* Sound loader, C ABI (destination, record), with the boolean result in d0. The stock result and every callee-saved register are
 * kept, and the whole call is bracketed. The 68 bytes at sp+16 hold each client's copy of the record's payload from before the
 * stock body until its result is known: 52 bytes for CANOPY at sp+16, then 16 for RATTLE at sp+68. The original eight-byte
 * prologue is replayed only by sw_load_original. */
    .globl sw_load_entry
sw_load_entry:
    lea -84(%sp),%sp
    movem.l %d2-%d3/%a2-%a3,(%sp)
    move.l 88(%sp),%a2
    move.l 92(%sp),%a3
    pea 16(%sp)
    move.l %a3,-(%sp)
    move.l %a2,-(%sp)
    jsr sw_load_begin
    lea 12(%sp),%sp
    move.l %d0,%d2
    move.l %a3,-(%sp)
    move.l %a2,-(%sp)
    bsr.w sw_load_original
    addq.l #8,%sp
    move.l %d0,%d3
    move.l %d2,-(%sp)
    pea 20(%sp)
    move.l %d3,-(%sp)
    move.l %a2,-(%sp)
    jsr sw_load_end
    lea 16(%sp),%sp
    move.l %d3,%d0
    movem.l (%sp),%d2-%d3/%a2-%a3
    lea 84(%sp),%sp
    rts
sw_load_original:
    lea -32(%sp),%sp
    movem.l %d2-%d4/%a2-%a6,(%sp)
    jmp sw_load_resume

/* Sound writer, C ABI (record, Sound, flag). The clients see the stock result after the stock body and may write their payloads
 * into the record. The result they return is the writer's. */
    .globl sw_save_entry
sw_save_entry:
    lea -8(%sp),%sp
    movem.l %a2-%a3,(%sp)
    move.l 12(%sp),%a2
    move.l 16(%sp),%a3
    move.l 20(%sp),-(%sp)
    move.l %a3,-(%sp)
    move.l %a2,-(%sp)
    bsr.w sw_save_original
    lea 12(%sp),%sp
    move.l %d0,-(%sp)
    move.l %a3,-(%sp)
    move.l %a2,-(%sp)
    jsr sw_saved
    lea 12(%sp),%sp
    movem.l (%sp),%a2-%a3
    lea 8(%sp),%sp
    rts
sw_save_original:
    lea -36(%sp),%sp
    movem.l %d2-%d5/%a2-%a6,(%sp)
    jmp sw_save_resume

/* Sound initializer, a2 = the Sound. Every register is kept. The replayed CLR sets the stock CCR; MOVEM, LEA and ADDQ to An leave
 * the CCR alone. */
    .globl sw_init_site
sw_init_site:
    lea -16(%sp),%sp
    movem.l %d0-%d1/%a0-%a1,(%sp)
    move.l %a2,-(%sp)
    jsr sw_sound_init
    addq.l #4,%sp
    movem.l (%sp),%d0-%d1/%a0-%a1
    lea 16(%sp),%sp
    clr.l 0x13c(%a2)
    lea 0x140(%a2),%a2
    jmp sw_init_resume

/* Machine-type write, a0 = the Sound, d2 = the new type and d6 = the old one. Every register is kept. The replayed compare sets the
 * flags that stock tests next. A write of the same type calls nothing. */
    .globl sw_type_site
sw_type_site:
    cmp.l %d6,%d2
    beq.s 1f
    lea -16(%sp),%sp
    movem.l %d0-%d1/%a0-%a1,(%sp)
    move.l %a0,-(%sp)
    jsr sw_sound_type
    addq.l #4,%sp
    movem.l (%sp),%d0-%d1/%a0-%a1
    lea 16(%sp),%sp
1:
    move.b %d2,0xa2(%a0)
    cmp.l %d6,%d2
    jmp sw_type_resume
