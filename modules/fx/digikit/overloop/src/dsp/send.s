// Capture PRISM's selected send alongside the loop. Its two planes are the same size as the master's planes, so a
// held range, its preserved prefix and its seam use the existing loop indices. The send never enters the dry mix.
#include "dk_fx.inc"
#include "dk_loop_imports.inc"
#include "overloop.h"

.SECTION/PM seg_pmco;
.GLOBAL _ol_send_init;
.GLOBAL _ol_send_check;
.GLOBAL _ol_send_record;
.GLOBAL _ol_send_preserve;
.GLOBAL _ol_send_mix;
.EXTERN _ol_mix_block;

_ol_send_init:
    R0 = 0;
    DM(OL_AUX_TICKET,I5) = R0;
    CALL _loop_send_base;
    R1 = DM(OL_N,I5);
    R2 = LI_BANK_BYTES / 8;
    COMP(R1,R2);
    IF GT R0 = R0 - R0;
    DM(OL_SEND0,I5) = R0;
    R1 = LI_BANK_BYTES;
    R1 = R0 + R1;
    R0 = PASS R0;
    IF EQ R1 = PASS R0;
    DM(OL_SEND1,I5) = R1;
    R0 = 0;
    DM(OL_SEND_VALID,I5) = R0;
    DM(OL_SEND_SILENT,I5) = R0;
    DM(OL_SEND_PRE,I5) = R0;
    RTS;

_ol_send_check:
    R0 = 0;
    DM(OL_SEND_NOW,I5) = R0;
    DM(OL_SEND_SET,I5) = R0;
    R0 = DM(OL_SEND0,I5);
    R0 = PASS R0;
    IF EQ RTS;
    I4 = _loop_send;
    R0 = DM(LI_MAGIC,I4);
    R1 = LI_MAGIC_VALUE;
    COMP(R0,R1);
    IF NE RTS;
    // SEND runs before MASTER advances the framework's block counter.
    R0 = DM(LI_BLOCK,I4);
    R0 = R0 + 1;
    R1 = DM(OL_BLOCK,I5);
    COMP(R0,R1);
    IF NE RTS;
    R0 = 1;
    DM(OL_SEND_NOW,I5) = R0;
    RTS;

// Source from the same block's raw send, destination at the rolling record's write position. Clobbers R0/R1 and I0..I3.
_ol_send_pointers:
    I0 = _loop_send;
    MODIFY(I0,LI_LEFT) (NW);
    I1 = _loop_send;
    MODIFY(I1,LI_RIGHT) (NW);
    R0 = DM(OL_W,I5);
    R0 = LSHIFT R0 BY 2;
    R1 = DM(OL_SEND0,I5);
    R0 = R0 + R1;
    I2 = R0;
    R1 = DM(OL_N,I5);
    R1 = LSHIFT R1 BY 2;
    R0 = R0 + R1;
    I3 = R0;
    RTS;

_ol_send_record:
    R0 = DM(OL_SEND_NOW,I5);
    R0 = PASS R0;
    IF EQ RTS;
    CALL _ol_send_pointers;
    LCNTR = DK_BLOCK, DO _ol_send_record_end UNTIL LCE;
        R0 = DM(I0,M6);
        R1 = DM(I1,M6);
        DM(I2,M6) = R0;
_ol_send_record_end: DM(I3,M6) = R1;
    RTS;

// The master's preserve pass has advanced OL_BACKED, but neither recorder has overwritten this block yet.
_ol_send_preserve:
    R0 = DM(OL_SEND0,I5);
    R0 = PASS R0;
    IF EQ RTS;
    R0 = DM(OL_SEND_SILENT,I5);
    R1 = DM(OL_L,I5);
    COMP(R0,R1);
    IF GE RTS;
    R1 = DM(OL_SEND_PRE,I5);
    R2 = DM(OL_COPY_FLOOR,I5);
    R1 = PASS R1;
    IF NE R0 = PASS R2;
    R1 = DM(OL_BACKED,I5);
    COMP(R1,R0);
    IF LE RTS;
    R0 = DM(OL_W,I5);
    R0 = LSHIFT R0 BY 2;
    R1 = DM(OL_SEND0,I5);
    R2 = DM(OL_SEND1,I5);
    R1 = R1 + R0;
    R2 = R2 + R0;
    I0 = R1;
    I1 = R2;
    M2 = DM(OL_N,I5);
    LCNTR = DK_BLOCK, DO _ol_send_preserve_end UNTIL LCE;
        R8 = DM(M2,I0);
        R4 = DM(I0,M6);
        DM(M2,I1) = R8;
_ol_send_preserve_end: DM(I1,M6) = R4;
    RTS;

// Render the selected feed with the same fader and transport weights, including what is heard at a re-arm. The tap is
// already at pre-master level. Save the master state that this pass borrows so both starts and seams line up exactly.
_ol_send_mix:
    R0 = DM(OL_BUF0,I5); DM(OL_MAIN_BUF0,I5) = R0;
    R0 = DM(OL_BUF1,I5); DM(OL_MAIN_BUF1,I5) = R0;
    R0 = DM(OL_SILENT,I5); DM(OL_MAIN_SILENT,I5) = R0;
    R0 = DM(OL_PRE,I5); DM(OL_MAIN_PRE,I5) = R0;
    R0 = DM(OL_JUMP,I5); DM(OL_MAIN_JUMP,I5) = R0;
    R0 = DM(OL_OLD,I5); DM(OL_MAIN_OLD,I5) = R0;
    R0 = DM(OL_TF,I5); DM(OL_MAIN_TF,I5) = R0;
    R0 = DM(OL_SEND0,I5); DM(OL_BUF0,I5) = R0;
    R0 = DM(OL_SEND1,I5); DM(OL_BUF1,I5) = R0;
    R0 = DM(OL_SEND_SILENT,I5); DM(OL_SILENT,I5) = R0;
    R0 = DM(OL_SEND_PRE,I5); DM(OL_PRE,I5) = R0;
    R0 = 0x3f800000;
    DM(OL_INV,I5) = R0;
    CALL _ol_send_pointers;
    R12 = _loop_send_tap;
    CALL _ol_mix_block;
    R0 = DM(OL_MAIN_BUF0,I5); DM(OL_BUF0,I5) = R0;
    R0 = DM(OL_MAIN_BUF1,I5); DM(OL_BUF1,I5) = R0;
    R0 = DM(OL_MAIN_SILENT,I5); DM(OL_SILENT,I5) = R0;
    R0 = DM(OL_MAIN_PRE,I5); DM(OL_PRE,I5) = R0;
    R0 = DM(OL_MAIN_JUMP,I5); DM(OL_JUMP,I5) = R0;
    R0 = DM(OL_MAIN_OLD,I5); DM(OL_OLD,I5) = R0;
    R0 = DM(OL_MAIN_TF,I5); DM(OL_TF,I5) = R0;
    R0 = 1;
    DM(OL_SEND_SET,I5) = R0;
    RTS;

// Stage the record itself (live or already crossfaded), not the held-only
// tap. OL_W has not advanced yet. Keep R7 and the waveform extrema R9..R12.
#include "dk_aux.inc"
.GLOBAL _ol_stage;
.EXTERN _aux_v1;
_ol_stage:
    I4 = _aux_v1;
    R0 = DM(AX_READY,I4);
    R0 = PASS R0;
    IF EQ RTS;
    CALL _ol_send_pointers;
    I0 = _aux_v1;
    MODIFY(I0,AX_LEFT) (NW);
    I1 = _aux_v1;
    MODIFY(I1,AX_RIGHT) (NW);
    R3 = DM(AX_LEVEL,I4);
    R4 = DM(AX_STEP,I4);
    R5 = DM(AX_RAMP,I4);
    R6 = 0x3f7ae148;
    R8 = 0xbf7ae148;
    R13 = 0;
    R14 = 0x7fffffff;
    LCNTR = DK_BLOCK, DO _ol_stage_end UNTIL LCE;
        R5 = PASS R5;
        IF LE JUMP _ol_stage_pair;
        F3 = F3 + F4;
        R5 = R5 - 1;
        IF EQ R3 = DM(AX_TARGET,I4);
_ol_stage_pair:
        R0 = DM(I2,M6);
        R1 = DM(I3,M6);
        F0 = F0 * F3;
        F1 = F1 * F3;
        R2 = R0 AND R14;
        R13 = MAX(R13,R2);
        R2 = R1 AND R14;
        R13 = MAX(R13,R2);
        F0 = MAX(F0,F8);
        F1 = MAX(F1,F8);
        F0 = MIN(F0,F6);
        F1 = MIN(F1,F6);
        DM(I0,M6) = R0;
_ol_stage_end: DM(I1,M6) = R1;
    DM(AX_RAMP,I4) = R5;
    DM(AX_LEVEL,I4) = R3;
    R0 = 0x7f800000;
    COMP(R13,R0);
    IF GE RTS;
    R0 = 375;
    COMP(R13,R6);
    IF GE DM(AX_PEAK_HOLD,I4) = R0;
    R0 = DM(OL_BLOCK,I5);
    DM(AX_BLOCK,I4) = R0;
    R0 = 1;
    DM(AX_STAGED,I4) = R0;
    RTS;
