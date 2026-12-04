/* DT2 1.17: both custom machines bypass sampler bank/slot splitting so their
 * mirror 28 retains all sixteen bits. CANOPY also sends the three exact
 * per-frame LFO DEST selectors, including p-locks, in otherwise unused
 * sampler aliases 29 and 30. Every stock track replays its displaced path.
 * The split loop keeps its track in d7, the recombine loop in d6. */
    .text
    .globl ip_mod_split
ip_mod_split:
    lea     -16(%sp),%sp
    movem.l %d0-%d1/%a0-%a1,(%sp)
    move.l  %d7,-(%sp)
    jsr     instrument_mod_carrier
    addq.l  #4,%sp
    tst.l   %d0
    beq.s   2f
    cmpi.l  #2,%d0
    bne.s   3f
    bsr.w   ip_mod_prepare_routes
3:  movem.l (%sp),%d0-%d1/%a0-%a1
    lea     16(%sp),%sp
    jmp     ip_mod_split_skip
2:  movem.l (%sp),%d0-%d1/%a0-%a1
    lea     16(%sp),%sp
1:  move.w  0x5a(%a4),%d0
    move.l  %d0,%d1
    jmp     ip_mod_split_next

    .globl ip_mod_recombine
ip_mod_recombine:
    lea     -16(%sp),%sp
    movem.l %d0-%d1/%a0-%a1,(%sp)
    move.l  %d6,-(%sp)
    jsr     instrument_mod_carrier
    addq.l  #4,%sp
    tst.l   %d0
    beq.s   2f
    cmpi.l  #2,%d0
    bne.s   3f
    bsr.w   ip_mod_finish_routes
3:  movem.l (%sp),%d0-%d1/%a0-%a1
    lea     16(%sp),%sp
    jmp     ip_mod_recombine_skip
2:  movem.l (%sp),%d0-%d1/%a0-%a1
    lea     16(%sp),%sp
1:  mvs.w   0x5a(%a4),%d0
    cmpi.l  #0x400,%d0
    jmp     ip_mod_recombine_next

| Operate on the private smoothed row, which is regenerated every frame.
| A legacy selector means its old SRC slot, even while another LFO uses the
| expanded list. Keep that meaning in a temporary token (40..45), and give
| it a private carrier to avoid colliding with an expanded LFO. The DSP
| resolves the token against the effective Sound after its trig overlays.
ip_mod_prepare_routes:
    lea     -8(%sp),%sp
    movem.l %d2-%d3,(%sp)
    lea     0x2a(%a4),%a0
    moveq   #26,%d1
    moveq   #3,%d2
1:  mvz.b   1(%a0),%d0
    beq.s   2f
    cmpi.l  #36,%d0
    bhi.s   2f
    cmp.b   (%a0),%d1
    beq.s   3f
2:  lea     16(%a0),%a0
    addq.l  #1,%d1
    subq.l  #1,%d2
    bne.s   1b
    bra.s   8f
3:  lea     0x2a(%a4),%a0
    move.l  #0x1a00,%d3
    moveq   #3,%d2
4:  tst.b   1(%a0)
    bne.s   7f
    mvz.b   (%a0),%d0
    moveq   #26,%d1
    sub.l   %d1,%d0
    cmpi.l  #2,%d0
    bls.s   6f
    subq.l  #5,%d0
    cmpi.l  #2,%d0
    bhi.s   7f
    addq.l  #3,%d0
6:  addi.l  #40,%d0
    or.l    %d3,%d0
    move.w  %d0,(%a0)
7:  lea     16(%a0),%a0
    addi.l  #0x100,%d3
    subq.l  #1,%d2
    bne.s   4b
8:  movem.l (%sp),%d2-%d3
    lea     8(%sp),%sp
    rts

| Stamp a zero route word as well: a locked stock destination can override
| the last expanded LFO from the base Sound. Publish before the frame copy.
ip_mod_finish_routes:
    lea     -8(%sp),%sp
    movem.l %d2-%d3,(%sp)
    lea     0x4a(%a4),%a0
    moveq   #28,%d1
    moveq   #3,%d3
    moveq   #0,%d2
1:  lsl.l   #6,%d2
    cmp.b   (%a0),%d1
    bne.s   2f
    mvz.b   1(%a0),%d0
    cmpi.l  #36,%d0
    bls.s   3f
    cmpi.l  #40,%d0
    blo.s   2f
    cmpi.l  #45,%d0
    bhi.s   2f
3:  or.l    %d0,%d2
2:  lea     -16(%a0),%a0
    subq.l  #1,%d1
    subq.l  #1,%d3
    bne.s   1b
    move.w  %d2,0x5e(%a4)
    swap    %d2
    ori.l   #0xca00,%d2
    move.w  %d2,0x5c(%a4)
    movem.l (%sp),%d2-%d3
    lea     8(%sp),%sp
    rts
