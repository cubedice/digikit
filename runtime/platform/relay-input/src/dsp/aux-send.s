// Resident AUX v1 reservation. PRISM's send callback precedes the master tick.
// FX_WAS is written after the adapter's finite check, cleared on failure and
// fade-out. The PRISM status is also required because a broken control link
// intentionally returns a *successful*, silent callback.
#include "dk_aux.inc"
#include "dk_phrase.inc"
#include "dk_fx.inc"
.SECTION/PM seg_pmco;
.GLOBAL _aux_begin_v1;
.GLOBAL _aux_commit_v1;
.EXTERN _phrase_status;
.EXTERN _phrase_control_info;
.EXTERN _fx_table;
.EXTERN _fx_blk;
.EXTERN _pattern_position_info;

// Master callback, before capture. R4 params, R5 current selection, R6 block,
// R8 held, R9 engine ticket. Returns R0 fresh window, R1 engine ticket,
// R2 status. Clobbers R0-R4, R10-R12, I0, I1, I4. Keeps I5 and the block.
_aux_begin_v1:
    I0 = _aux_v1;
    R0 = 0;
    DM(AX_READY,I0) = R0;
    DM(AX_STAGED,I0) = R0;
    R10 = 0;
    R11 = AX_EXT_LOCK;
    I4 = _pattern_position_info;
    R0 = DM(0,I4);
    R1 = 0x50504f53;
    COMP(R0,R1);
    IF NE JUMP _ax_moving;
    R0 = DM(1,I4);
    R1 = 2;
    COMP(R0,R1);
    IF NE JUMP _ax_moving;
    R0 = DM(14,I4);
    R1 = DM(5,I4);
    R2 = 2;
    R1 = R1 AND R2;
    R0 = R0 OR R1;
    IF EQ JUMP _ax_position;
_ax_moving:
    R11 = BSET R11 BY 7;
_ax_position:
    R0 = _phrase_control_info;
    R0 = PASS R0;
    IF EQ JUMP _ax_missing;
    I4 = R0;
    R0 = DM(PH_C_MAGIC / 4,I4);
    R1 = PH_CONTROL_MAGIC;
    COMP(R0,R1);
    IF NE JUMP _ax_missing;
    R0 = DM(PH_C_VERSION / 4,I4);
    R1 = PH_VERSION;
    COMP(R0,R1);
    IF NE JUMP _ax_missing;
    R12 = DM(PH_C_AUX / 4,I4);
    R0 = 0xfc000000;
    R0 = R12 AND R0;
    R1 = AX_TAG;
    COMP(R0,R1);
    IF NE JUMP _ax_missing;
    R0 = AX_TICKET;
    R0 = R12 AND R0;
    R0 = R0 + 1;
    R1 = DM(AX_EPOCH,I0);
    COMP(R0,R1);
    IF EQ JUMP _ax_keep;
    // New command: never change the assignment during play. Confirming OFF
    // requires a deliberate release even if the PRISM owner went away.
    R1 = AX_MOVING;
    R1 = R11 AND R1;
    IF NE JUMP _ax_reject;
    R1 = LSHIFT R12 BY -24;
    R2 = AX_ROUTE;
    R1 = R1 AND R2;
    IF EQ JUMP _ax_change;
    COMP(R1,R2);
    IF EQ JUMP _ax_reject;
    R8 = PASS R8;
    IF NE JUMP _ax_reject;
_ax_change:
    DM(AX_EPOCH,I0) = R0;
    DM(AX_MODE,I0) = R1;
    R10 = 1;
    R2 = 0;
    DM(AX_FAULT,I0) = R2;
    DM(AX_LEVEL,I0) = R2;
    DM(AX_TARGET,I0) = R2;
    DM(AX_RAMP,I0) = R2;
    DM(AX_PEAK_HOLD,I0) = R2;
    R1 = DM(PH_C_OWNER_GENERATION / 4,I4);
    DM(AX_OWNER,I0) = R1;
    R2 = 16;
    R1 = R4 - R2;
    DM(AX_MASTER,I0) = R1;
    JUMP _ax_check;
_ax_reject:
    DM(AX_EPOCH,I0) = R0;
    JUMP _ax_missing;
_ax_keep:
    R0 = DM(AX_MODE,I0);
    R0 = PASS R0;
    IF EQ JUMP _ax_report;
    R1 = DM(AX_EPOCH,I0);
    COMP(R9,R1);
    IF NE JUMP _ax_missing;
    R1 = DM(AX_MASTER,I0);
    R2 = 16;
    R1 = R1 + R2;
    COMP(R1,R4);
    IF NE JUMP _ax_missing;
_ax_check:
    R0 = DM(AX_MODE,I0);
    R0 = PASS R0;
    IF EQ JUMP _ax_report;
    R0 = 0xff00;  // panic or nonzero RTN without a verified isolated EXT path
    R0 = R12 AND R0;
    IF NE JUMP _ax_missing;
    R0 = DM(AX_FAULT,I0);
    R0 = PASS R0;
    IF NE JUMP _ax_report;
    R0 = DM(PH_C_ENABLED / 4,I4);
    R0 = R0 AND R5;
    IF EQ JUMP _ax_missing;
    R0 = DM(PH_C_OWNER_GENERATION / 4,I4);
    R1 = DM(AX_OWNER,I0);
    COMP(R0,R1);
    IF NE JUMP _ax_missing;
    R1 = _phrase_status;
    R1 = PASS R1;
    IF EQ JUMP _ax_missing;
    I1 = R1;
    R1 = DM(PH_S_OWNER_GENERATION / 4,I1);
    COMP(R0,R1);
    IF NE JUMP _ax_missing;
    R0 = DM(PH_S_MAGIC / 4,I1);
    R1 = PH_STATUS_MAGIC;
    COMP(R0,R1);
    IF NE JUMP _ax_missing;
    R0 = DM(PH_S_VERSION / 4,I1);
    R1 = PH_VERSION;
    COMP(R0,R1);
    IF NE JUMP _ax_missing;
    R0 = DM(PH_S_ERROR / 4,I1);
    R0 = PASS R0;
    IF NE JUMP _ax_missing;
    R0 = DM(PH_S_HEARTBEAT / 4,I1);
    COMP(R0,R6);
    IF NE JUMP _ax_missing;
    R0 = DM(PH_S_SEQ_END / 4,I1);
    COMP(R0,R6);
    IF NE JUMP _ax_missing;
    R0 = DM(PH_C_OWNER_ROW / 4,I4);
    R1 = DK_FX_MAX;
    COMP(R0,R1);
    IF GE JUMP _ax_missing;
    R0 = PASS R0;
    IF LT JUMP _ax_missing;
    R1 = LSHIFT R0 BY 6;
    R0 = LSHIFT R0 BY 5;
    R0 = R0 + R1;
    R1 = _fx_table;
    R0 = R0 + R1;
    DM(AX_SEND_ROW,I0) = R0;
    I4 = R0;
    R3 = 1;
    CALL _ax_row;
    R0 = PASS R0;
    IF EQ JUMP _ax_missing;
    // Half-scale send at 127. A cut ramps only the output, never the tape.
    R0 = 127;
    R0 = R12 AND R0;
    R1 = AX_CUT;
    R1 = R12 AND R1;
    IF NE R0 = R0 - R0;
    F0 = FLOAT R0;
    R1 = 0x3c010204;
    F0 = F0 * F1;
    F0 = F0 * F0;
    R1 = 0x3f000000;
    F0 = F0 * F1;
    R1 = DM(AX_TARGET,I0);
    COMP(R0,R1);
    IF EQ JUMP _ax_ready;
    DM(AX_TARGET,I0) = R0;
    R1 = DM(AX_LEVEL,I0);
    F0 = F0 - F1;
    R1 = 0x3b888889;
    F0 = F0 * F1;
    DM(AX_STEP,I0) = R0;
    R0 = 240;
    DM(AX_RAMP,I0) = R0;
_ax_ready:
    R0 = 1;
    DM(AX_READY,I0) = R0;
    JUMP _ax_report;
_ax_missing:
    R11 = BSET R11 BY 3;
    R0 = DM(AX_MODE,I0);
    R0 = PASS R0;
    IF EQ JUMP _ax_report;
    R0 = AX_SAFE;
    DM(AX_FAULT,I0) = R0;
_ax_report:
    R2 = DM(AX_MODE,I0);
    R2 = R2 OR R11;
    R1 = DM(AX_FAULT,I0);
    R2 = R2 OR R1;
    R0 = DM(AX_PEAK_HOLD,I0);
    R0 = PASS R0;
    IF LE JUMP _ax_report_end;
    R2 = BSET R2 BY 5;
    R0 = R0 - 1;
    DM(AX_PEAK_HOLD,I0) = R0;
_ax_report_end:
    R0 = R10;
    R1 = DM(AX_EPOCH,I0);
    RTS;

// Adapter row (services/fx/dks/dsp/fx-rows.inc), route R3. No dereference
// of a row's code or state pointer. Reject free, disabled and faulted rows.
_ax_row:
    R0 = DM(0,I4);
    R0 = PASS R0;
    IF EQ RTS;
    R0 = R0 + 1;
    IF EQ RTS;
    R0 = DM(18,I4);
    R0 = R0 XOR R3;
    R1 = DM(14,I4);
    R0 = R0 OR R1;
    IF NE JUMP _ax_invalid;
    R1 = DM(3,I4);
    R0 = DM(12,I4);
    R0 = R0 AND R1;
    RTS;
_ax_invalid:
    R0 = 0;
    RTS;

// Converter callback with SIMD off, M6=1 and L0/L1=0. Clobbers R0..R3,
// I0, I1, I4, flags, LCNTR. The hook saves all live state. No master writes.
_aux_commit_v1:
    I0 = _aux_v1;
    R0 = DM(AX_MODE,I0);
    R0 = PASS R0;
    IF EQ RTS;
    R0 = DM(AX_STAGED,I0);
    R1 = 0;
    DM(AX_STAGED,I0) = R1;
    R1 = DM(AX_READY,I0);
    R0 = R0 AND R1;
    IF EQ JUMP _ax_fail;
    R0 = DM(AX_BLOCK,I0);
    R1 = DM(_fx_blk);
    COMP(R0,R1);
    IF NE JUMP _ax_fail;
    I4 = DM(AX_MASTER,I0);
    R3 = 0;
    CALL _ax_row;
    R0 = PASS R0;
    IF EQ JUMP _ax_fail;
    I4 = DM(AX_SEND_ROW,I0);
    R3 = 1;
    CALL _ax_row;
    R0 = PASS R0;
    IF EQ JUMP _ax_fail;
    I1 = _aux_v1;
    MODIFY(I1,AX_LEFT) (NW);
    R2 = 0x7fffffff;
    R3 = 0;
    LCNTR = DK_FX_BLOCK, DO _ax_mag UNTIL LCE;
        R0 = DM(I1,M6);
        R0 = R0 AND R2;
_ax_mag: R3 = MAX(R3,R0);
    R0 = 0x7f800000;
    COMP(R3,R0);
    IF GE JUMP _ax_fail;
    R0 = DM(AX_BLOCK,I0);
    DM(AX_COMMITTED,I0) = R0;
    RTS;
_ax_fail:
    R0 = AX_SAFE;
    DM(AX_FAULT,I0) = R0;
    R0 = 0;
    DM(AX_LEVEL,I0) = R0;
    DM(AX_TARGET,I0) = R0;
    DM(AX_RAMP,I0) = R0;
    DM(AX_READY,I0) = R0;
    // Keep the reservation. Never emit the dry mix on a cabled send.
    MODIFY(I0,AX_LEFT) (NW);
    LCNTR = DK_FX_BLOCK, DO _ax_zero UNTIL LCE;
_ax_zero: DM(I0,M6) = R0;
    RTS;
.SECTION/DM seg_dmda;
.PKDATA _aux_v1, 320;
