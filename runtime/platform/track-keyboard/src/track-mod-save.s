    .text
    .even

    | The stock save and load tables both map index zero (NONE) to zero.
    | Keep the Track Keyboard tags only on that index.
    .equ TK_MOD_CHORD_MEMORY, 0xa7
    .equ TK_MOD_ARP_PATTERN, 0xaa

    .globl tk_mod_sound_load
tk_mod_sound_load:
    lea     -8(%sp),%sp
    movem.l %d1/%a1,(%sp)
    lea     0x1c(%a2),%a1
    bsr.s   .Lremap_word
    lea     0x2c(%a2),%a1
    bsr.s   .Lremap_word
    lea     0x3c(%a2),%a1
    bsr.s   .Lremap_word
    movem.l (%sp),%d1/%a1
    lea     8(%sp),%sp
    jmp     tk_mod_sound_load_resume

    .globl tk_mod_sound_save
tk_mod_sound_save:
    lea     -8(%sp),%sp
    movem.l %d1/%a1,(%sp)
    lea     0x36(%a2),%a1
    bsr.s   .Lremap_word
    lea     0x38(%a2),%a1
    bsr.s   .Lremap_word
    lea     0x3a(%a2),%a1
    bsr.s   .Lremap_word
    movem.l (%sp),%d1/%a1
    lea     8(%sp),%sp
    jmp     tk_mod_sound_save_resume

.Lremap_word:
    mvs.b   (%a1),%d0
    move.l  (%a0,%d0.l*4),%d0
    lsl.l   #8,%d0
    tst.b   (%a1)
    bne.s   .Lwrite_word

    mvz.b   1(%a1),%d1
    cmpi.l  #TK_MOD_CHORD_MEMORY,%d1
    bcs.s   .Lwrite_word
    cmpi.l  #TK_MOD_ARP_PATTERN,%d1
    bhi.s   .Lwrite_word
    or.l    %d1,%d0
.Lwrite_word:
    move.w  %d0,(%a1)
    rts
