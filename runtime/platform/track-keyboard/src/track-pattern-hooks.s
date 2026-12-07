/* DTII 1.17. Replay the complete displaced prologue and preserve the
 * stock return value. The save callback may fail the native transaction if
 * the new record would not fit. */
    .text
    .even

    .macro track_record_entry symbol, callback, frame, registers, resume, saving
    .globl \symbol
\symbol:
    lea -16(%sp),%sp
    movem.l %d2/%a2-%a3,(%sp)
    move.l 20(%sp),%a2
    move.l 24(%sp),%a3
    .if !\saving
    /* Prepare before the native loader updates the pattern. Keep the owned
     * scratch on this invocation's stack until the native call returns. */
    move.l %a3,-(%sp)
    move.l %a2,-(%sp)
    jsr tk_pattern_fw_prepare_load
    addq.l #8,%sp
    move.l %d0,12(%sp)
    .endif
    move.l 28(%sp),-(%sp)
    move.l %a3,-(%sp)
    move.l %a2,-(%sp)
    bsr.s 1f
    lea 12(%sp),%sp
    move.l %d0,%d2
    .if !\saving
    move.l 12(%sp),-(%sp)
    .endif
    move.l %d2,-(%sp)
    move.l %a3,-(%sp)
    move.l %a2,-(%sp)
    jsr \callback
    .if !\saving
    lea 16(%sp),%sp
    move.l %d2,%d0
    .else
    lea 12(%sp),%sp
    .endif
    movem.l (%sp),%d2/%a2-%a3
    lea 16(%sp),%sp
    rts
1:
    lea \frame(%sp),%sp
    movem.l \registers,(%sp)
    jmp \resume
    .endm

    track_record_entry tk_pattern_save_entry, tk_pattern_fw_save, -24, %d2-%d6/%a2, tk_pattern_save_resume, 1
    track_record_entry tk_pattern_load_entry, tk_pattern_fw_load, -32, %d2-%d5/%a2-%a5, tk_pattern_load_resume, 0

    .globl tk_pattern_reset_entry
tk_pattern_reset_entry:
    lea -8(%sp),%sp
    movem.l %d2/%a2,(%sp)
    move.l 12(%sp),%a2
    move.l 16(%sp),-(%sp)
    move.l %a2,-(%sp)
    bsr.s 1f
    addq.l #8,%sp
    move.l %d0,%d2
    move.l %a2,-(%sp)
    jsr tk_pattern_fw_reset
    addq.l #4,%sp
    move.l %d2,%d0
    movem.l (%sp),%d2/%a2
    lea 8(%sp),%sp
    rts
1:
    lea -24(%sp),%sp
    movem.l %d2-%d5/%a2-%a3,(%sp)
    jmp tk_pattern_reset_resume

    .even
    .globl tk_pattern_track_clear_entry
tk_pattern_track_clear_entry:
    lea -16(%sp),%sp
    movem.l %d0-%d1/%a0-%a1,(%sp)
    move.l 24(%sp),-(%sp)        /* native track data */
    move.l 24(%sp),-(%sp)        /* native track index */
    jsr tk_pattern_fw_track_clear
    addq.l #8,%sp
    movem.l (%sp),%d0-%d1/%a0-%a1
    lea 16(%sp),%sp
    jmp tk_pattern_track_clear_tail

    /* Both call sites already have (destination, source, 0x6a5) on SP.
     * Four bytes from the virtual destination getter remain underneath. */
    .macro track_paste_check refusal
    move.l 4(%sp),-(%sp)
    move.l 4(%sp),-(%sp)
    jsr tk_pattern_fw_paste_allowed
    addq.l #8,%sp
    tst.l %d0
    bne.s 1f
    lea 16(%sp),%sp
    jmp \refusal
1:
    .endm

    .globl tk_pattern_track_restore_check
tk_pattern_track_restore_check:
    track_paste_check tk_pattern_track_restore_refuse
    jsr memcpy
    jmp tk_pattern_track_restore_resume

    .globl tk_pattern_track_paste_check
tk_pattern_track_paste_check:
    track_paste_check tk_pattern_track_paste_refuse
    jsr (%a3)
    movea.l 0x2c(%a2),%a0
    jmp tk_pattern_track_paste_resume
