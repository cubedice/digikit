    .text

| The native vector builder keeps shared_ptr's destination in A3 and the
| parameter set in A5. Add the extra descriptors before the stock sort.
    .globl ip_dest_append_hook
ip_dest_append_hook:
    lea     -16(%sp),%sp
    movem.l %d0-%d1/%a0-%a1,(%sp)
    move.l  0x44(%sp),-(%sp)
    move.l  %a5,-(%sp)
    move.l  (%a3),-(%sp)
    jsr     ip_dest_append
    lea     12(%sp),%sp
    movem.l (%sp),%d0-%d1/%a0-%a1
    lea     16(%sp),%sp
    jmp     ip_dest_append_tail

| The iterator's first lookup still has the original low byte in D0.
    .globl ip_dest_turn_lookup_hook
ip_dest_turn_lookup_hook:
    move.l  %d0,-(%sp)
    move.l  %a2,-(%sp)
    jsr     ip_dest_lookup
    jmp     ip_dest_turn_lookup_next

    .globl ip_dest_midi_turn_lookup_hook
ip_dest_midi_turn_lookup_hook:
    move.l  %d0,-(%sp)
    move.l  %a2,-(%sp)
    jsr     ip_dest_lookup
    jmp     ip_dest_midi_turn_lookup_next

| The native iterator found the selected logical code at (A0). Write the
| full native DEST value, then destroy the temporary vector as stock does.
    .globl ip_dest_turn_encode_hook
ip_dest_turn_encode_hook:
    move.l  0x14(%a6),-(%sp)
    move.l  (%a0),-(%sp)
    jsr     ip_dest_encode
    lea     8(%sp),%sp
    move.l  %d0,%d2
    pea     -4(%a6)
    jsr     ip_dest_vector_release
    addq.l  #4,%sp
    jmp     ip_dest_turn_return

    .globl ip_dest_midi_turn_encode_hook
ip_dest_midi_turn_encode_hook:
    move.l  0x14(%a6),-(%sp)
    move.l  (%a0),-(%sp)
    jsr     ip_dest_encode
    lea     8(%sp),%sp
    move.l  %d0,%d2
    pea     -4(%a6)
    jsr     ip_dest_vector_release
    addq.l  #4,%sp
    jmp     ip_dest_midi_turn_return

| Both setters consult their class's destination validator before writing
| or preparing a trig lock. Return through the class's stock entry on a miss.
    .macro validate_hook entry, tail
    .globl \entry
\entry:
    move.l  12(%sp),-(%sp)
    move.l  12(%sp),-(%sp)
    move.l  12(%sp),-(%sp)
    jsr     ip_dest_valid
    lea     12(%sp),%sp
    tst.l   %d0
    beq.s   1f
    rts
1:  jmp     \tail
    .endm

    validate_hook ip_dest_validate_hook, ip_dest_validate_tail
    validate_hook ip_dest_midi_validate_hook, ip_dest_midi_validate_tail

| The grouped picker receives the raw value (including a held trig value).
| Stage the original selection, which is committed only at construction.
    .globl ip_dest_popup_lookup_hook
ip_dest_popup_lookup_hook:
    move.l  %a6,%d5
    lea     0x198(%a2),%a4
    sub.l   #12,%d5
    lea     ip_dest_weak_empty,%a5
    move.l  %a5,%d7
    move.l  -0x28(%a6),-(%sp)
    move.l  %d3,-(%sp)
    move.l  %d0,-(%sp)
    move.l  %a3,-(%sp)
    jsr     ip_dest_open
    addq.l  #8,%sp
    jmp     ip_dest_popup_lookup_next

    .globl ip_dest_popup_construct_hook
ip_dest_popup_construct_hook:
    lea     -16(%sp),%sp
    movem.l %d0-%d1/%a0-%a1,(%sp)
    jsr     ip_dest_opened
    movem.l (%sp),%d0-%d1/%a0-%a1
    lea     16(%sp),%sp
    jsr     ip_dest_popup_construct_stock
    jmp     ip_dest_popup_construct_next

| Native cancel calls this with the native setter context in A2. Supply the
| full original word before its normal setter and notification.
    .globl ip_dest_cancel_hook
ip_dest_cancel_hook:
    move.l  16(%sp),-(%sp)
    move.l  %a2,-(%sp)
    jsr     ip_dest_cancel_raw
    addq.l  #4,%sp
    pea     1
    pea     1
    pea     1
    move.l  %d2,-(%sp)
    jmp     ip_dest_cancel_next

| The MOD cell resolves its current raw word to the stock group's icon and
| our row's short name through the same descriptor lookup as the popup.
    .globl ip_dest_label_lookup_hook
ip_dest_label_lookup_hook:
    move.l  %d0,-(%sp)
    move.l  %a2,-(%sp)
    jsr     ip_dest_lookup
    jmp     ip_dest_label_lookup_next

| FUNC+DEST jumps by group via a second native iterator.
    .globl ip_dest_group_lookup_hook
ip_dest_group_lookup_hook:
    move.l  8(%a6),-(%sp)
    move.l  %a2,-(%sp)
    jsr     ip_dest_lookup
    jmp     ip_dest_group_lookup_next

    .globl ip_dest_group_encode_hook
ip_dest_group_encode_hook:
    move.l  0x10(%a6),-(%sp)
    move.l  (%a0),-(%sp)
    jsr     ip_dest_encode
    addq.l  #8,%sp
    jmp     ip_dest_group_return

    .globl ip_dest_group_stay_hook
ip_dest_group_stay_hook:
    move.l  8(%a6),%d0
    jmp     ip_dest_group_return

| Sound randomization uses the same destination list. Give its choice the
| correct carrier word too, using the destination parameter in D2.
    .globl ip_dest_random_encode_hook
ip_dest_random_encode_hook:
    move.l  %d2,-(%sp)
    move.l  (%a0,%d3.l*4),-(%sp)
    jsr     ip_dest_encode_parameter
    lea     8(%sp),%sp
    move.l  %d0,%d3
    jmp     ip_dest_random_return
