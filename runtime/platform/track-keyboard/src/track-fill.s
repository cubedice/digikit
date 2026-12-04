/* core/track-keyboard: the memset of this object's C code (track-memory.h). The stock memset is firmware code, so the runtime
 * proof's write watch counted its stores into this object's RAM as strays (the step editor's state, cleared when the
 * track-keyboard service starts). The C ABI is kept: the destination, the value and the size on the stack, d0-d1/a0-a1 scratch,
 * d2 saved, the destination returned in d0 and a0. */
    .text
    .even

    .globl memset
memset:
    move.l %d2,-(%sp)
    move.l 8(%sp),%a0
    move.l 16(%sp),%d1
    moveq #0,%d0
    move.b 15(%sp),%d0
    /* the value's low byte in each byte of d0 */
    move.l %d0,%d2
    lsl.l #8,%d2
    or.l %d2,%d0
    move.l %d0,%d2
    swap %d2
    or.l %d2,%d0
    /* bytes up to a long boundary */
1:  tst.l %d1
    beq.s 9f
    move.l %a0,%d2
    andi.l #3,%d2
    beq.s 2f
    move.b %d0,(%a0)+
    subq.l #1,%d1
    bra.s 1b
    /* longs */
2:  cmpi.l #4,%d1
    bcs.s 3f
    move.l %d0,(%a0)+
    subq.l #4,%d1
    bra.s 2b
    /* the bytes after the last long */
3:  tst.l %d1
    beq.s 9f
    move.b %d0,(%a0)+
    subq.l #1,%d1
    bra.s 3b
9:  move.l (%sp)+,%d2
    move.l 4(%sp),%d0
    move.l %d0,%a0
    rts
