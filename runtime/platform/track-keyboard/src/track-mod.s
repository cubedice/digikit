    .text

| The keyboard selectors (0xa7..0xaa) use the native NONE index with a private low
| byte. Publish their signed, depth-scaled sample in the normal LFO state.
| The negative tag cannot be produced by a stock signed-byte selector.
| In the MIDI engine it also fails the native CC eligibility check.
    .macro keyboard_sample word, depth, dest, out, stock, tail
    mvz.w   \word,%d1
    subi.l  #0xa7,%d1
    cmpi.l  #3,%d1
    bhi.s   \stock
    cmpi.l  #2,%d1              | retired 0xa9 follows stock NONE
    beq.s   \stock
    neg.l   %d1
    subi.l  #0xa7,%d1
    mvs.w   \depth,%d2
    subi.l  #0x4000,%d2
    add.l   %d2,%d2
    mac.l   %d2,%d0,%acc0
    movclr.l %acc0,%d0
    move.l  %d0,\out
    move.l  %d1,\dest
    jmp     \tail
    .endm

    .globl tk_mod_audio
tk_mod_audio:
    keyboard_sample (%a3),8(%a3),-12(%a2),-8(%a2),1f,tk_mod_audio_tail
1:  mvs.b   (%a3),%d1
    moveq   #0x46,%d7
    mvs.w   %d1,%d2
    move.l  %d2,-12(%a2)
    move.l  %d2,%d1
    cmp.l   %d2,%d7
    bcs.s   2f
    jmp     tk_mod_audio_resume
2:  jmp     tk_mod_audio_tail

    .globl tk_mod_midi
tk_mod_midi:
    keyboard_sample 0x28(%a4),0x30(%a4),0x68(%a2),0x6c(%a2),1f,tk_mod_midi_tail
1:  mvs.b   0x28(%a4),%d1
    moveq   #0x46,%d6
    mvs.w   %d1,%d3
    move.l  %d3,0x68(%a2)
    cmp.l   %d3,%d6
    bcs.s   2f
    jmp     tk_mod_midi_resume
2:  jmp     tk_mod_midi_tail
