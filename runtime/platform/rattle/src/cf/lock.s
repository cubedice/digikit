/* DT2 1.17 hooks of core/rattle's parameter locks (docs/plans/rattle-track-fx.md, step 4f; finding 389). lock.c does the work.
 *
 * The one-lane writer 0x400dc94e (dest, src, -, index, track) asks RATTLE first: RATTLE's lane goes out as an unused entry (1), any
 * other through the stock body (its displaced prologue replayed). The all-lanes writer 0x400dc804 (dest, src) is RATTLE's
 * (rattle_lanes_write: the stock's loop with RATTLE's lanes as unused entries); the one-lane writer's branch to it for a freed lane
 * comes here too. The snapshot 0x40047d00 (a0 the result; project, track, step) runs whole, then RATTLE fixes the saved Sound. */
    .text
    .even

    .globl rt_lanes_one_entry
rt_lanes_one_entry:
    move.l 20(%sp),-(%sp)       /* track */
    move.l 20(%sp),-(%sp)       /* index */
    move.l 16(%sp),-(%sp)       /* src */
    move.l 16(%sp),-(%sp)       /* dest */
    jsr rattle_lanes_write_one
    lea 16(%sp),%sp
    tst.l %d0
    beq.s 1f
    moveq #1,%d0
    rts
1:
    lea -16(%sp),%sp
    movem.l %d2-%d3/%a2-%a3,(%sp)
    jmp rt_lanes_one_resume

    .globl rt_lanes_all_entry
rt_lanes_all_entry:
    move.l 8(%sp),-(%sp)        /* src */
    move.l 8(%sp),-(%sp)        /* dest */
    jsr rattle_lanes_write
    addq.l #8,%sp
    rts

    .globl rt_snapshot_entry
rt_snapshot_entry:
    lea -12(%sp),%sp
    movem.l %d2/%a2-%a3,(%sp)
    move.l %a0,%a2              /* the result */
    move.l 24(%sp),-(%sp)       /* step */
    move.l 24(%sp),-(%sp)       /* track */
    move.l 24(%sp),-(%sp)       /* project */
    move.l %a2,%a0
    bsr.s 1f
    lea 12(%sp),%sp
    move.l %d0,%d2
    move.l 24(%sp),-(%sp)       /* step */
    move.l 24(%sp),-(%sp)       /* track */
    move.l 24(%sp),-(%sp)       /* project */
    move.l %a2,-(%sp)
    jsr rattle_lock_snapshot
    lea 16(%sp),%sp
    move.l %d2,%d0
    movem.l (%sp),%d2/%a2-%a3
    lea 12(%sp),%sp
    rts
1:
    link.w %a6,#-0x3c
    moveq #15,%d0
    jmp rt_snapshot_resume
