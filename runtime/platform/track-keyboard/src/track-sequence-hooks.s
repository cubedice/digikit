/* OS 1.17 builds note records in the timer and in the per-track START cache.
 * Capture the resolved step after native decisions. Ignore other invocations.
 */
    .text
    .even
    .globl tk_seq_audio_stage
tk_seq_audio_stage:
    move.l %a6,84(%a3)
    move.l 52(%sp),%d0
    cmpi.l #tk_seq_audio_builder_return,%d0
    bne.s 2f
    move.l 28(%a3),-(%sp)
    move.l %d3,-(%sp)
    move.l 16(%a3),-(%sp)
    move.l %a3,-(%sp)
    jsr tk_fw_seq_stage
    lea 16(%sp),%sp
    bra.s 1f
2:
    cmpi.l #tk_seq_audio_start_builder_return,%d0
    bne.s 1f
    move.l 28(%a3),-(%sp)
    move.l %d3,-(%sp)
    move.l 16(%a3),-(%sp)
    move.l %a3,-(%sp)
    jsr tk_fw_seq_start_stage
    lea 16(%sp),%sp
1:
    move.l %a3,%d0
    jmp tk_seq_audio_stage_resume

    .globl tk_seq_midi_stage
tk_seq_midi_stage:
    move.l %d2,16(%a6)
    move.l 52(%sp),%d0
    cmpi.l #tk_seq_midi_builder_return,%d0
    bne.s 2f
    move.l 20(%a6),-(%sp)
    move.l %d4,-(%sp)
    move.l 8(%a6),-(%sp)
    move.l %a6,-(%sp)
    jsr tk_fw_seq_stage_midi
    lea 16(%sp),%sp
    bra.s 1f
2:
    cmpi.l #tk_seq_midi_start_builder_return,%d0
    bne.s 1f
    move.l 20(%a6),-(%sp)
    move.l %d4,-(%sp)
    move.l 8(%a6),-(%sp)
    move.l %a6,-(%sp)
    jsr tk_fw_seq_start_stage
    lea 16(%sp),%sp
1:
    move.l %a3,%d0
    jmp tk_seq_midi_stage_resume

/* Both native start paths have just copied a cached stock record. Source and
 * destination are still the memcpy arguments. Carry its tag to the allocated
 * event that the due hook will actually see. The loop counter is track*4. */
    .macro start_copy track, offset, resume
    lea -16(%sp),%sp
    movem.l %d0-%d1/%a0-%a1,(%sp)
    move.l \track,%d0
    lsr.l #2,%d0
    move.l %d0,-(%sp)
    move.l 24(%sp),-(%sp)
    move.l 24(%sp),-(%sp)
    jsr tk_fw_seq_start_copy
    lea 12(%sp),%sp
    movem.l (%sp),%d0-%d1/%a0-%a1
    lea 16(%sp),%sp
    lea 12(%sp),%sp
    move.b (\offset),%d0
    jmp \resume
    .endm

    .globl tk_seq_start_copy
tk_seq_start_copy:
    start_copy %d3,%a4,tk_seq_start_copy_resume

    .globl tk_seq_sync_start_copy
tk_seq_sync_start_copy:
    start_copy %d2,%a3,tk_seq_sync_start_copy_resume

/* The audio callback has applied native mute/solo and retrig relevance at
 * this point. The site holds its priority check (an event below the source
 * of the note that holds the track is skipped) and the two loads after it.
 * Replay the check and tell the C side its result: a masked event goes on
 * only when the service says so (2), any other event unless it says skip.
 * Preserve the callback's temporaries across the C call.
 */
    .globl tk_seq_audio_due
tk_seq_audio_due:
    lea -20(%sp),%sp
    movem.l %d0-%d1/%a0-%a1,(%sp)
    moveq #0,%d0
    cmpa.l (%a1,%d2.l*4),%a5
    bge.s 1f
    moveq #1,%d0
1:
    move.l %d0,16(%sp)
    move.l %d0,-(%sp)
    move.l %a0,-(%sp)
    jsr tk_fw_seq_audio_due
    addq.l #8,%sp
    tst.l 16(%sp)
    beq.s 2f
    subq.l #2,%d0
    beq.s 3f
    bra.s 4f
2:
    tst.l %d0
    bne.s 4f
3:
    movem.l (%sp),%d0-%d1/%a0-%a1
    lea 20(%sp),%sp
    movea.l 56(%a0),%a1
    move.l 32(%a0),%d0
    jmp tk_seq_audio_due_resume
4:
    movem.l (%sp),%d0-%d1/%a0-%a1
    lea 20(%sp),%sp
    jmp tk_seq_audio_due_skip

/* The MIDI task has already applied the selected route, mute/solo and CC
 * locks. The same cleanup tail releases a consumed record in both paths.
 */
    .globl tk_seq_midi_due
tk_seq_midi_due:
    lea -16(%sp),%sp
    movem.l %d0-%d1/%a0-%a1,(%sp)
    move.l %d7,-(%sp)
    move.l %a2,-(%sp)
    jsr tk_fw_seq_midi_due
    addq.l #8,%sp
    tst.l %d0
    bne.s 1f
    movem.l (%sp),%d0-%d1/%a0-%a1
    lea 16(%sp),%sp
    moveq #1,%d3
    move.w 66(%sp),%d1
    jmp tk_seq_midi_due_resume
1:
    movem.l (%sp),%d0-%d1/%a0-%a1
    lea 16(%sp),%sp
    jmp tk_seq_midi_due_skip

/* Live record placement after the native step and lock update. */
    .globl tk_seq_capture_live
tk_seq_capture_live:
    move.l 20(%a6),-(%sp)
    move.l 16(%a6),-(%sp)
    move.l %d2,-(%sp)
    move.l %d4,-(%sp)
    move.l %d3,-(%sp)
    jsr tk_fw_capture_native_live
    lea 20(%sp),%sp
    jsr tk_seq_capture_clock
    jmp tk_seq_capture_live_resume
