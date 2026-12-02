/* DT2 1.17: both due-event paths of the audio interrupt's handler, including an event with no lock list (finding 347; finding
 * 385). d2 is the track, a0 the stock event record, and record+0x54 its lock list. lock-watch.c hands each event to the clients.
 * Replaying the displaced move and branch keeps the stock result and flags.
 *
 * These entries were core/instrument-play's (src-lock-capture.s). They moved here so that RATTLE can share them
 * (docs/plans/rattle-track-fx.md, step 4b). The first path takes a trigless lock, the second a note's locks. */
    .text
    .even
    .globl lw_due_1
    .globl lw_due_2
    .macro due site
    lea     -16(%sp),%sp
    movem.l %d0-%d1/%a0-%a1,(%sp)
    moveq   #\site,%d0
    move.l  %d0,-(%sp)
    move.l  %a0,-(%sp)
    move.l  0x54(%a0),-(%sp)
    move.l  %d2,-(%sp)
    jsr     lw_due
    lea     16(%sp),%sp
    movem.l (%sp),%d0-%d1/%a0-%a1
    lea     16(%sp),%sp
    move.l  0x54(%a0),%d0
    .endm
lw_due_1:
    due 1
    beq.s   1f
    jmp     lw_due_1_next
1:  jmp     lw_due_1_skip
lw_due_2:
    due 2
    beq.s   2f
    jmp     lw_due_2_next
2:  jmp     lw_due_2_skip
