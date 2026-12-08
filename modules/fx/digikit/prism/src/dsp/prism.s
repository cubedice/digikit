// PRISM: a stereo repeater on one tape. The tape is the first leased bank (two planes of float frames); the block's input
// and the feedback are written to it, and two read heads a side play it back. Audio comes from the effect framework, the
// controls from the control mailbox of a versioned provider; no stock address is embedded here.
//
// One block:
//   plan (this file)    the controls become the two sides' times, the hold state and each side's head program
//   heads (heads.s)     the heads read the tape as the last block left it: PS_Y
//   colour (loop.s)     the colour filter, in place
//   halo (halo.s)       the diffusion network, in place: PS_Y is now the wet signal
//   loop (loop.s)       output = wet * MIX; feedback = limit(wet * gain); the tape takes input + feedback
//   late (halo.s)       a damped stereo reverb added to the wet output, after the tape write
//
// Before the plan, the input (this file): the tracks' send bus (INPT LIVE) or the loop effect's selected-send tap
// (INPT LOOP), crossfaded. Overloop records a copy of the original send before the repeater mixes or rests.
// After the loop, the route (this file): while the loop effect runs, the output goes to the wet mailbox, which the loop
// effect adds behind its crossfader in the same block, instead of the FX return (dk_loop.inc).
//
// Rest (this file, "Rest"): when the whole written tape and everything behind the heads hold silence and nothing is left to
// finish, a block does none of the above. It checks the link, the controls and the input, writes silence to the tape and
// to the output and publishes the status; a control that changed or an input that sounds runs the block in full.
//
// The colour filter and HALO sit between the heads and the tape, so each pass through the loop adds to them. While HOLD
// stands the tape is not written: what it holds repeats unchanged, and colour and HALO work on the output only.
#include "dk_fx.inc"
#include "dk_phrase_imports.inc"
#include "prism.h"

.SECTION/PM seg_pmco;
.GLOBAL _prism_process;
.GLOBAL _pr_recip;
.GLOBAL _pr_smooth;
.EXTERN _prism_program;
.EXTERN _prism_heads;
.EXTERN _prism_colour;
.EXTERN _prism_halo;
.EXTERN _prism_halo_late;
.EXTERN _prism_loop;

_prism_process:
    I5 = R4;
    I4 = R8;
    R0 = DM(DK_FX_IN_W_IN,I4);
    DM(PS_INPUT,I5) = R0;
    R0 = DM(DK_FX_IN_W_OUT,I4);
    DM(PS_OUTPUT,I5) = R0;
    R0 = DM(DK_FX_IN_W_BLOCK,I4);
    DM(PS_BLOCK,I5) = R0;
    I4 = _loop_wet;
    R0 = DM(LW_TAKEN,I4);
    R1 = DM(PS_SEND_SEEN,I5);
    DM(PS_SEND_SEEN,I5) = R0;
    COMP(R0,R1);
    IF NE CALL _prism_capture_send;
    I4 = _phrase_control_info;
    R0 = DM(PH_C_MAGIC / 4,I4);
    R1 = PH_CONTROL_MAGIC;
    COMP(R0,R1);
    IF NE JUMP _prism_bad_link;
    R0 = DM(PH_C_VERSION / 4,I4);
    R1 = PH_VERSION;
    COMP(R0,R1);
    IF NE JUMP _prism_bad_link;
    R0 = DM(PH_C_SIZE / 4,I4);
    R1 = PH_CONTROL_WORDS * 4;
    COMP(R0,R1);
    IF NE JUMP _prism_bad_link;
    R0 = DM(PH_C_ENABLED / 4,I4);
    R0 = PASS R0;
    IF EQ JUMP _prism_bad_link;
    R6 = DM(PH_C_SEQ / 4,I4);
    R0 = DM(PH_C_SEQ_END / 4,I4);
    COMP(R6,R0);
    IF NE JUMP _prism_bad_link;
    // The snapshot is immutable for this call. The provider updates before the FX callback; the second sequence read
    // rejects a mixed publication. It holds the words the engine reads: the ten from ZONE to INPUT and the owner's
    // generation (the other words of PS_CONTROL stay 0).
    R0 = I4;
    R1 = PH_C_ZONE;
    R0 = R0 + R1;
    I4 = R0;
    R0 = I5;
    R1 = PC_ZONE * 4;
    R0 = R0 + R1;
    I3 = R0;
    LCNTR = PRISM_IDLE_KEYS, DO _prism_control_copy UNTIL LCE;
        R0 = DM(I4,M6);
_prism_control_copy: DM(I3,M6) = R0;
    I4 = _phrase_control_info;
    R0 = DM(PH_C_OWNER_GENERATION / 4,I4);
    DM(PC_OWNER,I5) = R0;
    R0 = DM(PH_C_SEQ / 4,I4);
    COMP(R0,R6);
    IF NE JUMP _prism_bad_link;
    DM(PS_CONTROL_SEQ,I5) = R6;
    // A float control that is not finite is refused before it reaches a filter or an index.
    R1 = 0x7f800000;
    R0 = DM(PC_RATE,I5);
    R2 = R0 AND R1;
    COMP(R2,R1);
    IF EQ JUMP _prism_bad_link;
    R0 = I5;
    R2 = PC_RPTS * 4;
    R0 = R0 + R2;
    I3 = R0;
    R3 = 5;
_prism_finite_control:
    R0 = DM(0,I3);
    R2 = R0 AND R1;
    COMP(R2,R1);
    IF EQ JUMP _prism_bad_link;
    MODIFY(I3,1) (NW);
    R3 = R3 - 1;
    IF GT JUMP _prism_finite_control;

    // The tape is the first bank of the lease: two planes of FRAMES floats.
    I4 = _phrase_storage_info;
    R0 = DM(PH_STORAGE_MAGIC_OFF / 4,I4);
    R1 = PH_STORAGE_MAGIC;
    COMP(R0,R1);
    IF NE JUMP _prism_bad_storage;
    R0 = DM(PH_STORAGE_VERSION / 4,I4);
    R1 = PH_STORAGE_FORMAT;
    COMP(R0,R1);
    IF NE JUMP _prism_bad_storage;
    R6 = DM(PH_STORAGE_BANK0 / 4,I4);
    R8 = DM(PH_STORAGE_BANK_BYTES / 4,I4);
    R9 = DM(PH_STORAGE_FRAMES / 4,I4);
    R0 = 31;
    R1 = R9 AND R0;
    R1 = PASS R1;
    IF NE JUMP _prism_bad_storage;
    R0 = 4096;
    COMP(R9,R0);
    IF LT JUMP _prism_bad_storage;
    R0 = 1032192;
    COMP(R9,R0);
    IF GT JUMP _prism_bad_storage;
    // A lease cannot move under the heads. A reload supplies a fresh zeroed state; a descriptor that changes in place
    // fails closed.
    R0 = DM(PS_INIT,I5);
    R0 = PASS R0;
    IF EQ JUMP _prism_storage_extent;
    R0 = DM(PS_BANK,I5);
    COMP(R0,R6);
    IF NE JUMP _prism_bad_storage;
    R0 = DM(PS_CAPACITY,I5);
    COMP(R0,R9);
    IF NE JUMP _prism_bad_storage;
    R0 = DM(PS_BANK_BYTES,I5);
    COMP(R0,R8);
    IF NE JUMP _prism_bad_storage;
_prism_storage_extent:
    R0 = LSHIFT R9 BY 3;
    COMP(R8,R0);
    IF LT JUMP _prism_bad_storage;
    // The bank lies in external memory, and its end does not wrap.
    R0 = 3;
    R1 = R6 AND R0;
    R1 = PASS R1;
    IF NE JUMP _prism_bad_storage;
    R0 = 0x80000000;
    R1 = R6 XOR R0;
    R3 = 0x20000000;
    R1 = PASS R1;
    IF LT JUMP _prism_bad_storage;
    COMP(R1,R3);
    IF GE JUMP _prism_bad_storage;
    R4 = R3 - R1;
    COMP(R8,R4);
    IF GT JUMP _prism_bad_storage;
    R0 = DM(PS_INIT,I5);
    R0 = PASS R0;
    IF EQ JUMP _prism_initialize;
    R0 = DM(PS_OWNER,I5);
    R1 = DM(PC_OWNER,I5);
    COMP(R0,R1);
    // another owner (the provider bound the effect again): a fault, so that the adapter zeroes the state and the engine
    // starts anew for it in the next block
    IF NE JUMP _prism_new_owner;
    JUMP _prism_run;
_prism_initialize:
    // The state is zero: both heads silent, no tape yet.
    R0 = 1;
    DM(PS_INIT,I5) = R0;
    DM(PS_BANK,I5) = R6;
    DM(PS_CAPACITY,I5) = R9;
    DM(PS_BANK_BYTES,I5) = R8;
    R0 = DM(PC_OWNER,I5);
    DM(PS_OWNER,I5) = R0;
    R0 = PRISM_XFADE;
    DM(PS_XFADE,I5) = R0;
    R0 = 0x3f800000;
    DM(PS_HALO_C,I5) = R0;
    R0 = 1;
    DM(PS_FIRST,I5) = R0;
    DM(PS_CH_L + CH_A_DIR,I5) = R0;
    DM(PS_CH_L + CH_B_DIR,I5) = R0;
    DM(PS_CH_R + CH_A_DIR,I5) = R0;
    DM(PS_CH_R + CH_B_DIR,I5) = R0;
_prism_run:
    CALL _pi_head;
    R0 = DM(PS_IDLE,I5);
    R0 = PASS R0;
    IF NE JUMP _prism_rest;
_prism_awake:
    CALL _pi_mix;
    CALL _prism_plan;
    CALL _prism_heads;
    CALL _prism_colour;
    CALL _prism_halo;
    CALL _prism_loop;
    CALL _prism_halo_late;
    CALL _prism_route;
    R0 = 0;
    DM(PS_FIRST,I5) = R0;
    // a block that ran has no error: a link that came back clears the one it left
    DM(PS_ERROR,I5) = R0;
    CALL _prism_settle;
    CALL _prism_publish;
    R0 = DK_FX_OK;
    JUMP (M13,I13);

// The send framework runs before Overloop in this DSP block. Copy the original 32 left then 32 right words, including
// silence, before the delay engine checks its link or changes PS_INPUT. Publish the stamp and magic after the
// samples, so a skipped callback cannot supply stale audio. Uses R0 to R3, I0, I1 and I4.
_prism_capture_send:
    I0 = DM(PS_INPUT,I5);
    R0 = _loop_send;
    I4 = R0;
    I1 = R0;
    MODIFY(I1,LI_LEFT) (NW);
    LCNTR = DK_FX_BLOCK / 4, DO _prism_send_copy UNTIL LCE;
        R0 = DM(I0,M6);
        R1 = DM(I0,M6);
        R2 = DM(I0,M6);
        R3 = DM(I0,M6);
        DM(I1,M6) = R0;
        DM(I1,M6) = R1;
        DM(I1,M6) = R2;
_prism_send_copy: DM(I1,M6) = R3;
    R0 = DM(PS_BLOCK,I5);
    DM(LI_BLOCK,I4) = R0;
    R0 = LI_MAGIC_VALUE;
    DM(LI_MAGIC,I4) = R0;
    RTS;

_prism_new_owner:
    R0 = PH_ERROR_LINK;
    JUMP _prism_fault;
_prism_bad_storage:
    R0 = PH_ERROR_STORAGE;
_prism_fault:
    DM(PS_ERROR,I5) = R0;
    CALL _prism_publish;
    R0 = -1;
    JUMP (M13,I13);
// A control mailbox that is missing, of another provider or not enabled is the link's state, not the engine's: the block
// is silent and the engine waits for its controls with its state as it is. As a fault it would count toward the guard's
// limit, and a link that drops a few blocks in a second (a late frame interrupt on the device) would switch the effect
// off until the next start.
_prism_bad_link:
    R0 = PH_ERROR_LINK;
    DM(PS_ERROR,I5) = R0;
    I0 = DM(PS_OUTPUT,I5);
    R0 = 0;
    LCNTR = 64, DO _prism_silent UNTIL LCE;
_prism_silent: DM(I0,M6) = R0;
    CALL _prism_publish;
    R0 = DK_FX_OK;
    JUMP (M13,I13);

// ---- The input. Whether the loop effect runs: it finished a block since this engine's last one (its count LW_TAKEN moved;
// in the first block after a start nothing is known yet). The loop feeds the input while it runs and its tap carries a
// loop; else the loop's side is silence, never older memory. INPT (PC_INPUT) moves the loop's share c of the input toward 0 or
// 1 by PRISM_SWITCH_STEP a sample: input = send * (1 - w) + tap * PRISM_LOOP_TRIM * w, w = c c (3 - 2 c), written to PS_IN,
// which the tape then takes. While c is 0 and stays 0 the send bus is the input as it is. Uses R0 to R5, R8 to R13, I0 to I4.
// Two parts. _pi_head: what the loop effect does and where the switch stands, every block; it leaves R4 (the loop feeds the
// input), R5 (the selected tap's address), R12 (the switch's target, the bits of 0.0 or 1.0) and R13 (where it stands)
// to _pi_mix, which makes the input.
_pi_head:
    I4 = _loop_wet;
    R0 = DM(LW_TAKEN,I4);
    R1 = DM(PS_OL_LAST,I5);
    DM(PS_OL_LAST,I5) = R0;
    R2 = 0;
    R3 = 1;
    COMP(R0,R1);
    IF NE R2 = PASS R3;
    R0 = DM(PS_FIRST,I5);
    R0 = PASS R0;
    IF NE R2 = R2 - R2;
    DM(PS_ALIVE,I5) = R2;
    R4 = 0;
    R5 = _loop_tap;
    R2 = PASS R2;
    IF EQ JUMP _pi_feed;
    I4 = R5;
    R0 = DM(LT_MAGIC,I4);
    R1 = LT_MAGIC_VALUE;
    COMP(R0,R1);
    IF NE JUMP _pi_feed;
    R0 = DM(LT_VERSION,I4);
    R1 = LT_VERSION_VALUE;
    COMP(R0,R1);
    IF NE JUMP _pi_feed;
    R0 = DM(LT_FLAGS,I4);
    R1 = LT_AUDIBLE;
    R4 = R0 AND R1;
    // a new loop (the count moved since a count was seen, and the loop is mixed): the input is the loop from this block on,
    // at once
    R0 = LSHIFT R0 BY -LT_COUNT_SHIFT;
    R0 = R0 + 1;
    R1 = DM(PS_LOOP_SEEN,I5);
    DM(PS_LOOP_SEEN,I5) = R0;
    R4 = PASS R4;
    IF EQ JUMP _pi_feed;
    R1 = PASS R1;
    IF EQ JUMP _pi_selected_tap;
    COMP(R0,R1);
    IF EQ JUMP _pi_selected_tap;
    R0 = PRISM_AUTO_BLOCKS;
    DM(PS_AUTO,I5) = R0;
    R0 = 0x3f800000;
    DM(PS_INPT,I5) = R0;
_pi_selected_tap:
    // Keep the master tap for older Overloop engines. A current selected-send tap can be silent: its flag then
    // suppresses the loop input without letting the legacy master mix through. The loop count above still drives INPT.
    R2 = DM(LT_BLOCK,I4);
    I4 = _loop_send_tap;
    R0 = DM(LT_MAGIC,I4);
    R1 = LT_MAGIC_VALUE;
    COMP(R0,R1);
    IF NE JUMP _pi_feed;
    R0 = DM(LT_VERSION,I4);
    R1 = LT_VERSION_VALUE;
    COMP(R0,R1);
    IF NE JUMP _pi_feed;
    R0 = DM(LT_BLOCK,I4);
    COMP(R0,R2);
    IF NE JUMP _pi_feed;
    R5 = I4;
    R0 = DM(LT_FLAGS,I4);
    R1 = LT_AUDIBLE;
    R4 = R0 AND R1;
    // The producer may leave old samples in a silent tap. Read zeros so even stale nonfinite samples stay out.
    R1 = _prism_zero_tap;
    R4 = PASS R4;
    IF EQ R5 = PASS R1;
_pi_feed:
    DM(PS_FEED,I5) = R4;
    // the switch's target (R12): LOOP when INPT says so, or for a while after a new loop until it does; where it stands (R13)
    R12 = 0;
    R2 = DM(PS_AUTO,I5);
    R0 = DM(PC_INPUT,I5);
    R0 = PASS R0;
    IF EQ JUMP _pi_auto;
    R12 = 0x3f800000;
    R2 = 0;
    JUMP _pi_target;
_pi_auto:
    R2 = PASS R2;
    IF LE JUMP _pi_target;
    R12 = 0x3f800000;
    R2 = R2 - 1;
_pi_target:
    DM(PS_AUTO,I5) = R2;
    R0 = 0;
    R1 = 1;
    R12 = PASS R12;
    IF NE R0 = PASS R1;
    DM(PS_INPUT_ON,I5) = R0;
    R13 = DM(PS_INPT,I5);
    RTS;
_pi_mix:
    R0 = R12 OR R13;
    R0 = PASS R0;
    IF EQ RTS;
    // the loop's side: the tap times the trim, or silence
    R11 = PRISM_LOOP_TRIM;
    R4 = PASS R4;
    IF EQ R11 = R11 - R11;
    R8 = 0x3f800000;
    I0 = DM(PS_INPUT,I5);
    I2 = R5;
    MODIFY(I2,LT_LEFT) (NW);
    R0 = I5;
    R1 = PS_IN * 4;
    R0 = R0 + R1;
    I1 = R0;
    DM(PS_INPUT,I5) = R0;
    COMP(R12,R13);
    IF EQ JUMP _pi_loop;
    R9 = PRISM_SWITCH_STEP;
    R10 = PASS R13;
    CALL _pi_side;
    R13 = PASS R10;
    CALL _pi_side;
    DM(PS_INPT,I5) = R13;
    RTS;
// Both shares are already at LOOP. The send times zero and the sum preserve the signed-zero behavior of the ramp.
// The tap still uses the same trim, including zero when the provider reports no current loop.
_pi_loop:
    F4 = F8 - F8;
    CALL _pi_loop_side;
    CALL _pi_loop_side;
    RTS;
_pi_loop_side:
    LCNTR = 32, DO _pi_loop_sample UNTIL LCE;
        F2 = DM(I0,M6);
        F3 = DM(I2,M6);
        F3 = F3 * F11;
        F2 = F2 * F4;
        F2 = F2 + F3;
_pi_loop_sample: DM(I1,M6) = R2;
    RTS;

// One side: I0 the send bus, I2 the tap, I1 the input (each advanced by 32); F13 the share before the first sample, F12 its
// target, F9 its step, F11 the tap's factor, F8 1.0. The share moves in steps of 1/256 from 0 or 1, so it lands on its target
// exactly; the mix takes the weight w = c c (3 - 2 c), which has no corner at either end and is exactly 0 and 1 there.
// Uses F0 to F5.
_pi_side:
    LCNTR = 32, DO _pi_sample UNTIL LCE;
        F0 = F12 - F13;
        F1 = -F9;
        F0 = MAX(F0,F1);
        F0 = MIN(F0,F9);
        F13 = F13 + F0;
        F1 = F13 + F13;
        R0 = 0x40400000;
        F1 = F0 - F1;
        F5 = F13 * F13;
        F5 = F5 * F1;
        F2 = DM(I0,M6);
        F3 = DM(I2,M6);
        F3 = F3 * F11;
        F3 = F3 * F5;
        F4 = F8 - F5;
        F2 = F2 * F4;
        F2 = F2 + F3;
_pi_sample: DM(I1,M6) = R2;
    RTS;

// ---- The route. Without the loop effect the output is the effect's output block, which the framework adds to the FX return.
// While the loop effect runs, the share a of each sample goes to the wet mailbox instead, and the loop effect adds it behind
// its crossfader in the same block; a moves toward 1 by PRISM_SWITCH_STEP a sample, so the two ways crossfade. When the loop
// effect has stopped (no block finished since this engine's last one), a is 0 at once and the output block fades in over
// this block from the return's last share 1 - a: what went to the mailbox in the block the loop effect did not finish is
// the one block that is lost. The mailbox's count LW_SEQ moves after its samples, and only in a block that wrote them.
// Uses R0 to R2, R8 to R13, I0, I1, I4.
_prism_route:
    R13 = DM(PS_DIVERT,I5);
    R0 = DM(PS_ALIVE,I5);
    R0 = PASS R0;
    IF NE JUMP _pr_divert;
    R13 = PASS R13;
    IF EQ RTS;
    R0 = 0;
    DM(PS_DIVERT,I5) = R0;
    R12 = 0x3d000000;
    F12 = F13 * F12;
    R11 = 0x3f800000;
    F11 = F11 - F13;
    I0 = DM(PS_OUTPUT,I5);
    CALL _pr_fade_side;
    CALL _pr_fade_side;
    RTS;
// One side of the fade: I0 the output block (advanced by 32), F11 the weight before the first sample, F12 its step. Uses
// F0, F10.
_pr_fade_side:
    F10 = PASS F11;
    LCNTR = 32, DO _pr_fade_sample UNTIL LCE;
        F10 = F10 + F12;
        F0 = DM(I0,M5);
        F0 = F0 * F10;
_pr_fade_sample: DM(I0,M6) = R0;
    RTS;
_pr_divert:
    I4 = _loop_wet;
    R0 = LW_MAGIC_VALUE;
    DM(LW_MAGIC,I4) = R0;
    R0 = LW_VERSION_VALUE;
    DM(LW_VERSION,I4) = R0;
    R12 = 0x3f800000;
    R9 = PRISM_SWITCH_STEP;
    R10 = PASS R13;
    I0 = DM(PS_OUTPUT,I5);
    R0 = _loop_wet;
    R1 = LW_LEFT * 4;
    R0 = R0 + R1;
    I1 = R0;
    // The share stands at 1, where the move below leaves it: the mailbox takes each word as it is (y times 1) and the
    // output block is +0 (y - y), both sides in one run.
    COMP(R13,R12);
    IF EQ JUMP _pr_divert_whole;
    CALL _pr_divert_side;
    R13 = PASS R10;
    CALL _pr_divert_side;
    DM(PS_DIVERT,I5) = R13;
_pr_divert_count:
    R0 = DM(LW_SEQ,I4);
    R0 = R0 + 1;
    DM(LW_SEQ,I4) = R0;
    RTS;
_pr_divert_whole:
    R1 = 0;
    LCNTR = 64, DO _pr_divert_word UNTIL LCE;
        R0 = DM(I0,M5);
        DM(I1,M6) = R0;
_pr_divert_word: DM(I0,M6) = R1;
    JUMP _pr_divert_count;
// One side: I0 the output block (read y, write y - a y), I1 the mailbox (a y), F13 the share before the first sample, F12 its
// target, F9 its step. At a = 1 the mailbox holds y and the output block 0, both exactly. Uses F0 to F2.
_pr_divert_side:
    LCNTR = 32, DO _pr_divert_sample UNTIL LCE;
        F0 = F12 - F13;
        F1 = -F9;
        F0 = MAX(F0,F1);
        F0 = MIN(F0,F9);
        F13 = F13 + F0;
        F0 = DM(I0,M5);
        F1 = F0 * F13;
        F0 = F0 - F1;
        DM(I0,M6) = R0;
_pr_divert_sample: DM(I1,M6) = R1;
    RTS;

// ---- Rest (docs/findings/377). A block of the engine costs the same with or without sound. _prism_settle, at the end of a
// block that ran, lets the next block rest (PS_IDLE 1) when every one of these holds:
//   - the whole written tape is silence: the frames written in a row under PRISM_IDLE_LEVEL (PS_TAPE_QUIET, loop.s) are
//     at least PS_VALID. A tape that stands (HOLD) is not written and keeps its count, so HOLD on a tape that sounds never
//     rests; repeats at or above unity keep the written frames above the level while anything circulates.
//   - after that the wet signal was silence for PRISM_IDLE_QUIET frames in a row, PRISM_IDLE_LATE while HALO's late
//     network runs (PS_QUIET, loop.s): the filters, HALO's lines and the late network have played out.
//   - nothing is left to finish: no crossfade of the heads, no write crossfade after a release (PS_WFADE), no frames
//     still to take after HOLD (PS_POST), both sides' heads playing (a side still filling changes by itself), and the
//     input's switch at one end.
// A resting block (_prism_rest) runs after the link's and the lease's checks and after _pi_head. It runs in full instead
// (_rs_wake) when a control word differs from the block that set PS_IDLE (the plan and the status follow every change),
// when the input's switch has to move, or when a sample of the input (the send bus, or the loop's tap at INPT LOOP)
// reaches PRISM_IDLE_LEVEL. Else it writes 32 frames of silence to the tape, as the engine would have (the write position
// and PS_VALID go on, so the status is the same as without rest; a standing tape is left alone), clears the output block
// and publishes. It does not write the wet mailbox and leaves LW_SEQ alone: the loop effect then adds nothing.
// In its first resting block the engine empties what it does not run any more: the filters, HALO's lines and the late
// network's rings, so the block that wakes starts from silence; and it lands a head that still glides on its target. The
// smoothed controls take their values at once in the block that wakes (PS_FIRST), as after a start. What stands still
// while the engine rests: the drift's phase and the turn of a reverse segment or a held loop.
_prism_settle:
    R0 = DM(PS_CH_L + CH_FADE_LEFT,I5);
    R1 = DM(PS_CH_R + CH_FADE_LEFT,I5);
    R0 = R0 OR R1;
    R1 = DM(PS_WFADE,I5);
    R0 = R0 OR R1;
    R1 = DM(PS_POST,I5);
    R0 = R0 OR R1;
    R0 = PASS R0;
    IF NE RTS;
    R0 = DM(PS_CH_L + CH_A_KIND,I5);
    R0 = PASS R0;
    IF EQ RTS;
    R0 = DM(PS_CH_R + CH_A_KIND,I5);
    R0 = PASS R0;
    IF EQ RTS;
    // the switch stands at the end its target names: PS_INPT is exactly 0.0 or 1.0 there
    R0 = DM(PS_INPT,I5);
    R1 = DM(PS_INPUT_ON,I5);
    R2 = 0;
    R3 = 0x3f800000;
    R1 = PASS R1;
    IF NE R2 = PASS R3;
    COMP(R0,R2);
    IF NE RTS;
    R0 = DM(PS_TAPE_QUIET,I5);
    R1 = DM(PS_VALID,I5);
    COMP(R0,R1);
    IF LT RTS;
    R0 = DM(PS_QUIET,I5);
    R1 = PRISM_IDLE_QUIET;
    R2 = PRISM_IDLE_LATE;
    R3 = DM(PS_LATE + PL_VALID,I5);
    R3 = PASS R3;
    IF NE R1 = PASS R2;
    COMP(R0,R1);
    IF LT RTS;
    R0 = 1;
    DM(PS_IDLE,I5) = R0;
    // the controls of this block: a block that differs runs
    R0 = I5;
    R1 = PC_ZONE * 4;
    R0 = R0 + R1;
    I0 = R0;
    R0 = I5;
    R1 = PS_IDLE_KEY * 4;
    R0 = R0 + R1;
    I1 = R0;
    LCNTR = PRISM_IDLE_KEYS, DO _ps_key UNTIL LCE;
        R0 = DM(I0,M6);
_ps_key: DM(I1,M6) = R0;
    RTS;

// A block at rest. From _pi_head: R4 the loop feeds the input, R5 the selected tap, R12 the switch's target,
// R13 where it stands; kept for
// _pi_mix when the block runs after all. Uses R0 to R3, R10, I0 to I4.
_prism_rest:
    R0 = I5;
    R1 = PC_ZONE * 4;
    R0 = R0 + R1;
    I0 = R0;
    R0 = I5;
    R1 = PS_IDLE_KEY * 4;
    R0 = R0 + R1;
    I1 = R0;
    R2 = 0;
    LCNTR = PRISM_IDLE_KEYS, DO _rs_key UNTIL LCE;
        R0 = DM(I0,M6);
        R1 = DM(I1,M6);
        R0 = R0 XOR R1;
_rs_key: R2 = R2 OR R0;
    R2 = PASS R2;
    IF NE JUMP _rs_wake;
    COMP(R12,R13);
    IF NE JUMP _rs_wake;
    // the input: the send bus, or the loop's tap (silence while it carries no loop)
    I0 = DM(PS_INPUT,I5);
    R13 = PASS R13;
    IF EQ JUMP _rs_scan;
    R4 = PASS R4;
    IF EQ JUMP _rs_silent;
    I0 = R5;
    MODIFY(I0,LT_LEFT) (NW);
_rs_scan:
    R2 = 0;
    R0 = DM(I0,M6);
    LCNTR = 63, DO _rs_scan_last UNTIL LCE;
        F1 = ABS F0, R0 = DM(I0,M6);
_rs_scan_last: F2 = MAX(F2,F1);
    F1 = ABS F0;
    F2 = MAX(F2,F1);
    R0 = PRISM_IDLE_LEVEL;
    COMP(F2,F0);
    IF GE JUMP _rs_wake;
_rs_silent:
    R0 = DM(PS_IDLE,I5);
    R1 = 2;
    COMP(R0,R1);
    IF EQ JUMP _rs_tape;
    // the first block at rest
    DM(PS_IDLE,I5) = R1;
    R0 = 0;
    DM(PS_FILT_L + FL_HIGH,I5) = R0;
    DM(PS_FILT_L + FL_LOW,I5) = R0;
    DM(PS_FILT_R + FL_HIGH,I5) = R0;
    DM(PS_FILT_R + FL_LOW,I5) = R0;
    R1 = DM(PS_HALO_ON,I5);
    R1 = PASS R1;
    IF EQ JUMP _rs_late;
    R1 = I5;
    R2 = PS_LINE0 * 4;
    R1 = R1 + R2;
    I2 = R1;
    LCNTR = 1024, DO _rs_lines UNTIL LCE;
_rs_lines: DM(I2,M6) = R0;
_rs_late:
    // The late network keeps its count of valid samples (a reset would fade the next sound's excitation in); its rings
    // and its filters are emptied instead.
    R1 = DM(PS_LATE + PL_VALID,I5);
    R1 = PASS R1;
    IF EQ JUMP _rs_heads;
    DM(PS_LATE + PL_DAMP_L,I5) = R0;
    DM(PS_LATE + PL_DAMP_R,I5) = R0;
    DM(PS_LATE + PL_PRIOR_L,I5) = R0;
    DM(PS_LATE + PL_PRIOR_R,I5) = R0;
    R1 = I5;
    R2 = PS_LATE_LINE_L * 4;
    R1 = R1 + R2;
    I2 = R1;
    LCNTR = 2 * PRISM_LATE_RING, DO _rs_rings UNTIL LCE;
_rs_rings: DM(I2,M6) = R0;
_rs_heads:
    R0 = I5;
    R1 = PS_CH_L * 4;
    R0 = R0 + R1;
    I3 = R0;
    CALL _rs_land;
    MODIFY(I3,PS_CH_R - PS_CH_L) (NW);
    CALL _rs_land;
_rs_tape:
    // the tape goes on with silence, unless it stands
    R0 = DM(PS_HOLD,I5);
    R0 = PASS R0;
    IF NE JUMP _rs_out;
    R10 = DM(PS_WPOS,I5);
    R0 = LSHIFT R10 BY 2;
    R1 = DM(PS_BANK,I5);
    R0 = R0 + R1;
    I1 = R0;
    R1 = DM(PS_CAPACITY,I5);
    R2 = LSHIFT R1 BY 2;
    R0 = R0 + R2;
    I2 = R0;
    R0 = 0;
    LCNTR = 32, DO _rs_frames UNTIL LCE;
        DM(I1,M6) = R0;
_rs_frames: DM(I2,M6) = R0;
    R0 = 32;
    R10 = R10 + R0;
    COMP(R10,R1);
    IF GE R10 = R10 - R1;
    DM(PS_WPOS,I5) = R10;
    R2 = DM(PS_VALID,I5);
    R2 = R2 + R0;
    R2 = MIN(R2,R1);
    DM(PS_VALID,I5) = R2;
    R2 = DM(PS_TAPE_QUIET,I5);
    R2 = R2 + R0;
    R2 = MIN(R2,R1);
    DM(PS_TAPE_QUIET,I5) = R2;
_rs_out:
    I0 = DM(PS_OUTPUT,I5);
    R0 = 0;
    LCNTR = 64, DO _rs_zero UNTIL LCE;
_rs_zero: DM(I0,M6) = R0;
    // the route: the share of the output the loop effect takes is where it would stand, without a move to hear
    R1 = 0x3f800000;
    R2 = DM(PS_ALIVE,I5);
    R2 = PASS R2;
    IF NE R0 = PASS R1;
    DM(PS_DIVERT,I5) = R0;
    R0 = 0;
    DM(PS_ERROR,I5) = R0;
    CALL _prism_publish;
    R0 = DK_FX_OK;
    JUMP (M13,I13);
_rs_wake:
    R0 = 0;
    DM(PS_IDLE,I5) = R0;
    R0 = 1;
    DM(PS_FIRST,I5) = R0;
    JUMP _prism_awake;

// I3 one side: a head A that glides (forward, on the running tape) lands where its glide ends, its target plus the drift,
// at rest. The tape is silence, so the move is not heard. Uses R0 to R2.
_rs_land:
    R0 = DM(CH_GLIDE,I3);
    R0 = PASS R0;
    IF EQ RTS;
    F0 = DM(CH_DRIFT,I3);
    R1 = TRUNC F0;
    F2 = FLOAT R1;
    F0 = F0 - F2;
    R2 = 0;
    COMP(F0,F2);
    IF GE JUMP _rs_land_whole;
    R2 = 0x3f800000;
    F0 = F0 + F2;
    R1 = R1 - 1;
_rs_land_whole:
    R2 = DM(CH_TARGET,I3);
    R1 = R1 + R2;
    R2 = PRISM_TIME_MIN;
    COMP(R1,R2);
    IF GE JUMP _rs_land_set;
    R1 = R2;
    R0 = 0;
_rs_land_set:
    DM(CH_A_DINT,I3) = R1;
    DM(CH_A_FRAC,I3) = R0;
    R0 = 0;
    DM(CH_VEL,I3) = R0;
    RTS;

// The controls become this block's plan: the two sides' times in frames (PS_TIME_L, PS_TIME_R), the hold state, the frame
// the heads' delays count from, and each side's head program (heads.s).
_prism_plan:
    R15 = DM(PC_FLAGS,I5);
    // ---- the base time. SYNC: the frames the provider gives. Free: low * exp(RATE * ln(high / low)) of the zone.
    R0 = PH_F_SYNC;
    R0 = R15 AND R0;
    R0 = PASS R0;
    IF EQ JUMP _pl_free;
    R4 = DM(PC_SYNC_TIME,I5);
    JUMP _pl_base;
_pl_free:
    R0 = DM(PC_ZONE,I5);
    R1 = 1;
    COMP(R0,R1);
    IF LT R0 = PASS R1;
    R1 = PH_ZONES;
    COMP(R0,R1);
    IF GT R0 = PASS R1;
    R0 = R0 - 1;
    R0 = LSHIFT R0 BY 3;
    R1 = _prism_zones;
    R0 = R0 + R1;
    I4 = R0;
    F6 = DM(0,I4);
    F7 = DM(1,I4);
    F0 = DM(PC_RATE,I5);
    R1 = 0;
    F0 = MAX(F0,F1);
    R1 = 0x3f800000;
    F0 = MIN(F0,F1);
    F0 = F0 * F7;
    CALL _pr_exp;
    F0 = F0 * F6;
    R1 = 0x3f000000;
    F0 = F0 + F1;
    R4 = TRUNC F0;
_pl_base:
    R0 = PRISM_TIME_MIN;
    COMP(R4,R0);
    IF LT R4 = PASS R0;
    R0 = DM(PS_CAPACITY,I5);
    R0 = LSHIFT R0 BY -1;
    COMP(R4,R0);
    IF GT R4 = PASS R0;
    // ---- the key: a change of zone, of SYNC or of the SYNC time that changes the base time is a jump (the heads
    // crossfade); any other change of the time is a glide.
    R5 = DM(PC_ZONE,I5);
    R6 = 0;
    R7 = 0;
    R0 = PH_F_SYNC;
    R0 = R15 AND R0;
    R0 = PASS R0;
    IF EQ JUMP _pl_key;
    R5 = 0;
    R6 = 1;
    R7 = DM(PC_SYNC_TIME,I5);
_pl_key:
    R0 = DM(PS_KEY_ZONE,I5);
    COMP(R0,R5);
    IF NE JUMP _pl_key_new;
    R0 = DM(PS_KEY_SYNC,I5);
    COMP(R0,R6);
    IF NE JUMP _pl_key_new;
    R0 = DM(PS_KEY_TIME,I5);
    COMP(R0,R7);
    IF EQ JUMP _pl_key_done;
_pl_key_new:
    DM(PS_KEY_ZONE,I5) = R5;
    DM(PS_KEY_SYNC,I5) = R6;
    DM(PS_KEY_TIME,I5) = R7;
    R0 = DM(PS_BASE,I5);
    COMP(R0,R4);
    IF EQ JUMP _pl_key_done;
    R0 = DM(PS_KEYGEN,I5);
    R0 = R0 + 1;
    DM(PS_KEYGEN,I5) = R0;
_pl_key_done:
    DM(PS_BASE,I5) = R4;
    // ---- SKEW: one side time / ratio, the other time * ratio, ratio 1 .. 1.5.
    F8 = FLOAT R4;
    F0 = DM(PC_SKEW,I5);
    R1 = 0x3f800000;
    F0 = MIN(F0,F1);
    R1 = 0xbf800000;
    F0 = MAX(F0,F1);
    DM(PS_TEMP,I5) = R0;
    F0 = ABS F0;
    R1 = 0x3f000000;
    F0 = F0 * F1;
    R1 = 0x3f800000;
    F0 = F0 + F1;
    F9 = F8 * F0;
    CALL _pr_recip;
    F8 = F8 * F0;
    R1 = 0x3f000000;
    F8 = F8 + F1;
    R2 = TRUNC F8;
    F9 = F9 + F1;
    R3 = TRUNC F9;
    // Both sides stay on the tape: a forward head reads its time back, a reverse head twice its time and the crossfade.
    R0 = DM(PS_CAPACITY,I5);
    R1 = 256;
    R0 = R0 - R1;
    R1 = PH_F_FLIP;
    R1 = R15 AND R1;
    R1 = PASS R1;
    IF EQ JUMP _pl_longest;
    R0 = LSHIFT R0 BY -1;
_pl_longest:
    R1 = DM(PS_XFADE,I5);
    R0 = R0 - R1;
    COMP(R2,R0);
    IF GT R2 = PASS R0;
    COMP(R3,R0);
    IF GT R3 = PASS R0;
    R1 = PRISM_TIME_MIN;
    COMP(R2,R1);
    IF LT R2 = PASS R1;
    COMP(R3,R1);
    IF LT R3 = PASS R1;
    // SKEW above 0: the left side is the shorter one.
    R0 = DM(PS_TEMP,I5);
    R0 = PASS R0;
    IF GE JUMP _pl_sides;
    R0 = R2;
    R2 = R3;
    R3 = R0;
_pl_sides:
    DM(PS_TIME_L,I5) = R2;
    DM(PS_TIME_R,I5) = R3;

    // ---- HOLD. Taken: the heads' delays count from the frame where the tape will stand, PRISM_WFADE frames on; the
    // tape takes those frames (what follows the loop) and stops. Released: the write goes back to the loop's end and
    // crossfades from those frames into the new signal. While a forward head crossfades, taking waits: that head would
    // run on toward the standing tape's end.
    R14 = DM(PS_HOLD,I5);
    R0 = PH_F_HOLD;
    R0 = R15 AND R0;
    R0 = PASS R0;
    IF EQ JUMP _pl_no_hold;
    R14 = PASS R14;
    IF NE JUMP _pl_hold_done;
    R0 = I5;
    R1 = PS_CH_L * 4;
    R0 = R0 + R1;
    I3 = R0;
    CALL _pl_forward_busy;
    R0 = PASS R0;
    IF NE JUMP _pl_hold_done;
    R0 = I5;
    R1 = PS_CH_R * 4;
    R0 = R0 + R1;
    I3 = R0;
    CALL _pl_forward_busy;
    R0 = PASS R0;
    IF NE JUMP _pl_hold_done;
    R14 = 1;
    R0 = PRISM_WFADE;
    DM(PS_POST,I5) = R0;
    R1 = DM(PS_WPOS,I5);
    R1 = R1 + R0;
    R2 = DM(PS_CAPACITY,I5);
    COMP(R1,R2);
    IF GE R1 = R1 - R2;
    DM(PS_HOLD_W,I5) = R1;
    R4 = DM(PS_TIME_R,I5);
    CALL _pl_take;
    R0 = I5;
    R1 = PS_CH_L * 4;
    R0 = R0 + R1;
    I3 = R0;
    R4 = DM(PS_TIME_L,I5);
    CALL _pl_take;
    JUMP _pl_hold_done;
_pl_no_hold:
    R14 = PASS R14;
    IF EQ JUMP _pl_hold_done;
    // While the tape still runs there is nothing to splice: the heads' delays count from the write position again.
    R4 = DM(PS_POST,I5);
    R4 = PASS R4;
    IF NE JUMP _pl_release_heads;
    R4 = PRISM_WFADE;
    R1 = DM(PS_CAPACITY,I5);
    R0 = DM(PS_HOLD_W,I5);
    R0 = R0 - R4;
    IF LT R0 = R0 + R1;
    DM(PS_WPOS,I5) = R0;
    R0 = DM(PS_VALID,I5);
    R0 = R0 - R4;
    R1 = 0;
    COMP(R0,R1);
    IF LT R0 = PASS R1;
    DM(PS_VALID,I5) = R0;
    DM(PS_WFADE,I5) = R4;
_pl_release_heads:
    R0 = I5;
    R1 = PS_CH_L * 4;
    R0 = R0 + R1;
    I3 = R0;
    R0 = -R4;
    CALL _pl_shift;
    R0 = I5;
    R1 = PS_CH_R * 4;
    R0 = R0 + R1;
    I3 = R0;
    R0 = -R4;
    CALL _pl_shift;
    R14 = 0;
    DM(PS_POST,I5) = R14;
_pl_hold_done:
    DM(PS_HOLD,I5) = R14;

    // ---- this block's mode, reference frame and the deepest delay that reads written tape
    R0 = PM_FORWARD;
    R1 = PH_F_FLIP;
    R1 = R15 AND R1;
    R1 = PASS R1;
    IF EQ JUMP _pl_mode;
    R0 = PM_REVERSE;
_pl_mode:
    R14 = PASS R14;
    IF EQ JUMP _pl_running;
    R1 = PM_HOLD;
    R0 = R0 + R1;
    DM(PS_MODE,I5) = R0;
    R0 = DM(PS_HOLD_W,I5);
    DM(PS_REF,I5) = R0;
    R0 = 0;
    DM(PS_WADV,I5) = R0;
    R0 = DM(PS_VALID,I5);
    R1 = DM(PS_POST,I5);
    R0 = R0 + R1;
    JUMP _pl_reach;
_pl_running:
    DM(PS_MODE,I5) = R0;
    R0 = DM(PS_WPOS,I5);
    DM(PS_REF,I5) = R0;
    R0 = 1;
    DM(PS_WADV,I5) = R0;
    R0 = DM(PS_VALID,I5);
_pl_reach:
    R1 = DM(PS_CAPACITY,I5);
    R2 = 64;
    R1 = R1 - R2;
    COMP(R0,R1);
    IF GT R0 = PASS R1;
    DM(PS_LIMIT,I5) = R0;

    // ---- the slow drift below the uncoloured point of COLR (as last block left it), by the square of the distance
    // from it: a triangle, the left side against the right. None while the tape stands or plays backwards, and none from
    // the uncoloured point up.
    F0 = DM(PS_LFO,I5);
    R1 = PRISM_DRIFT_STEP;
    F0 = F0 + F1;
    R1 = 0x3f800000;
    COMP(F0,F1);
    IF LT JUMP _pl_lfo;
    F0 = F0 - F1;
_pl_lfo:
    DM(PS_LFO,I5) = R0;
    R1 = 0x3f000000;
    F0 = F0 - F1;
    F0 = ABS F0;
    R1 = 0x40800000;
    F0 = F0 * F1;
    R1 = 0x3f800000;
    F4 = F0 - F1;
    F1 = DM(PS_COLOUR,I5);
    R5 = PRISM_COLOUR_CLEAN;
    F5 = F5 - F1;
    R1 = PRISM_DRIFT_REACH;
    F5 = F5 * F1;
    R1 = 0x3f800000;
    F5 = MIN(F5,F1);
    R1 = 0;
    COMP(F5,F1);
    IF LE JUMP _pl_no_drift;
    F5 = F5 * F5;
    R0 = DM(PS_MODE,I5);
    R0 = PASS R0;
    IF NE JUMP _pl_no_drift;
    F4 = F4 * F5;
    R0 = DM(PS_TIME_L,I5);
    F0 = FLOAT R0;
    R1 = PRISM_DRIFT_SHARE;
    F0 = F0 * F1;
    R1 = PRISM_DRIFT_FRAMES;
    F0 = MIN(F0,F1);
    F0 = F0 * F4;
    DM(PS_CH_L + CH_DRIFT,I5) = R0;
    R0 = DM(PS_TIME_R,I5);
    F0 = FLOAT R0;
    R1 = PRISM_DRIFT_SHARE;
    F0 = F0 * F1;
    R1 = PRISM_DRIFT_FRAMES;
    F0 = MIN(F0,F1);
    F0 = F0 * F4;
    F0 = -F0;
    DM(PS_CH_R + CH_DRIFT,I5) = R0;
    JUMP _pl_programs;
_pl_no_drift:
    R0 = 0;
    DM(PS_CH_L + CH_DRIFT,I5) = R0;
    DM(PS_CH_R + CH_DRIFT,I5) = R0;
_pl_programs:
    R0 = I5;
    R1 = PS_CH_L * 4;
    R0 = R0 + R1;
    I3 = R0;
    R0 = DM(PS_TIME_L,I5);
    DM(PS_ARG_T,I5) = R0;
    CALL _prism_program;
    R0 = I5;
    R1 = PS_CH_R * 4;
    R0 = R0 + R1;
    I3 = R0;
    R0 = DM(PS_TIME_R,I5);
    DM(PS_ARG_T,I5) = R0;
    CALL _prism_program;
    RTS;

// I3 one side: R0 is not 0 while one of its forward heads crossfades. Uses R1.
_pl_forward_busy:
    R0 = DM(CH_FADE_LEFT,I3);
    R0 = PASS R0;
    IF EQ RTS;
    R0 = 1;
    R1 = DM(CH_A_DIR,I3);
    R1 = PASS R1;
    IF GT RTS;
    R1 = DM(CH_B_DIR,I3);
    R1 = PASS R1;
    IF GT RTS;
    R0 = 0;
    RTS;

// I3 one side, R4 its time: HOLD is taken. The held loop starts where a forward head A reads now, else the side's time
// back; the delays then count from the frame where the tape will stand.
_pl_take:
    R0 = R4;
    R1 = DM(CH_A_KIND,I3);
    R1 = PASS R1;
    IF EQ JUMP _pl_take_span;
    R1 = DM(CH_A_DIR,I3);
    R1 = PASS R1;
    IF LE JUMP _pl_take_span;
    R0 = DM(CH_A_DINT,I3);
_pl_take_span:
    DM(CH_HOLD_SPAN,I3) = R0;
    R0 = 0;
    DM(CH_VEL,I3) = R0;
    R0 = PRISM_WFADE;
    CALL _pl_shift;
    RTS;

// I3 one side, R0 frames: the reference moved, so both heads' delays, the seam and the turning point move with it. Uses R1.
_pl_shift:
    R1 = DM(CH_A_DINT,I3);
    R1 = R1 + R0;
    DM(CH_A_DINT,I3) = R1;
    R1 = DM(CH_B_DINT,I3);
    R1 = R1 + R0;
    DM(CH_B_DINT,I3) = R1;
    R1 = DM(CH_SEAM,I3);
    R1 = R1 + R0;
    DM(CH_SEAM,I3) = R1;
    R1 = DM(CH_HARD,I3);
    R1 = R1 + R0;
    DM(CH_HARD,I3) = R1;
    RTS;

// F0 = exp(F0) for 0 <= F0 <= 2.4: the series to the fifth power of F0 / 8, then squared three times. Uses F1, F2.
_pr_exp:
    R1 = 0x3e000000;
    F0 = F0 * F1;
    R1 = 0x3c088889; // 1/120
    F2 = F0 * F1;
    R1 = 0x3d2aaaab; // 1/24
    F2 = F2 + F1;
    F2 = F2 * F0;
    R1 = 0x3e2aaaab; // 1/6
    F2 = F2 + F1;
    F2 = F2 * F0;
    R1 = 0x3f000000;
    F2 = F2 + F1;
    F2 = F2 * F0;
    R1 = 0x3f800000;
    F2 = F2 + F1;
    F2 = F2 * F0;
    F2 = F2 + F1;
    F2 = F2 * F2;
    F2 = F2 * F2;
    F0 = F2 * F2;
    RTS;

// A smoothed control. F0 the value asked for, F1 the first stage, F2 the value now: F1 the first stage and F0 the value at
// the end of this block. Each stage moves by PRISM_SMOOTH of its distance; both take the value asked for when they are near
// it, and in the first block after the start. Uses F3, F8.
_pr_smooth:
    R8 = DM(PS_FIRST,I5);
    R8 = PASS R8;
    IF NE JUMP _pr_smooth_there;
    R8 = PRISM_SMOOTH_NEAR;
    F3 = F0 - F2;
    F3 = ABS F3;
    COMP(F3,F8);
    IF GE JUMP _pr_smooth_move;
    F3 = F0 - F1;
    F3 = ABS F3;
    COMP(F3,F8);
    IF GE JUMP _pr_smooth_move;
_pr_smooth_there:
    R1 = R0;
    RTS;
_pr_smooth_move:
    R8 = PRISM_SMOOTH;
    F3 = F0 - F1;
    F3 = F3 * F8;
    F1 = F1 + F3;
    F3 = F1 - F2;
    F3 = F3 * F8;
    F0 = F2 + F3;
    RTS;

// F0 = 1 / F0 (two refinements of the seed). Uses F1, F12, F13.
_pr_recip:
    F1 = RECIPS F0;
    R13 = 0x40000000;
    F12 = F0 * F1;
    F12 = F13 - F12;
    F1 = F1 * F12;
    F12 = F0 * F1;
    F12 = F13 - F12;
    F0 = F1 * F12;
    RTS;

// The engine writes every status word (dk_phrase.inc). The sequence is published last; a block that was not processed
// leaves no fresh heartbeat.
_prism_publish:
    I4 = _phrase_status;
    R0 = 0;
    DM(PH_S_SEQ_END / 4,I4) = R0;
    R0 = PH_STATUS_MAGIC;
    DM(PH_S_MAGIC / 4,I4) = R0;
    R0 = PH_VERSION;
    DM(PH_S_VERSION / 4,I4) = R0;
    R0 = DM(PS_BLOCK,I5);
    R0 = R0 + 1;
    DM(PH_S_HEARTBEAT / 4,I4) = R0;
    // FILLING while a side has no tape to read yet, HELD while HOLD stands, else READY.
    R1 = PH_READY;
    R2 = PH_FILLING;
    R0 = DM(PS_CH_L + CH_A_KIND,I5);
    R0 = PASS R0;
    IF EQ R1 = PASS R2;
    R0 = DM(PS_CH_R + CH_A_KIND,I5);
    R0 = PASS R0;
    IF EQ R1 = PASS R2;
    R2 = PH_HELD;
    R0 = DM(PS_HOLD,I5);
    R0 = PASS R0;
    IF NE R1 = PASS R2;
    DM(PH_S_STATE / 4,I4) = R1;
    R1 = DM(PS_ERROR,I5);
    DM(PH_S_ERROR / 4,I4) = R1;
    // Every word the layout does not name reads as zero, ARMED included.
    R0 = 0;
    R1 = I4;
    R2 = PH_S_ERROR + 4;
    R1 = R1 + R2;
    I3 = R1;
    LCNTR = (PH_S_SEQ_END - PH_S_ERROR - 4) / 4, DO _prism_status_clear UNTIL LCE;
_prism_status_clear: DM(I3,M6) = R0;
    R1 = DM(PS_TIME_L,I5);
    DM(PH_S_TIME_L / 4,I4) = R1;
    R1 = DM(PS_TIME_R,I5);
    DM(PH_S_TIME_R / 4,I4) = R1;
    R1 = DM(PS_HOLD,I5);
    DM(PH_S_HOLD / 4,I4) = R1;
    R1 = DM(PS_VALID,I5);
    DM(PH_S_TAPE / 4,I4) = R1;
    // the input (LOOP as INPT asks for it, or by itself after a new loop), whether the loop feeds it, whether the loop effect
    // takes the output
    R1 = DM(PS_INPUT_ON,I5);
    DM(PH_S_INPUT / 4,I4) = R1;
    R1 = DM(PS_FEED,I5);
    DM(PH_S_LOOP / 4,I4) = R1;
    R1 = DM(PS_ALIVE,I5);
    DM(PH_S_ROUTE / 4,I4) = R1;
    R1 = DM(PS_OWNER,I5);
    DM(PH_S_OWNER_GENERATION / 4,I4) = R1;
    R0 = DM(PS_BLOCK,I5);
    R0 = R0 + 1;
    DM(PH_S_SEQ_END / 4,I4) = R0;
    RTS;

.SECTION/DM seg_dmda;
.VAR _prism_zero_tap[LT_WORDS];
.GLOBAL _prism_desc;
.VAR _prism_desc = DK_FX_MAGIC;
.VAR _prism_desc1 = DK_FX_V1;
.VAR _prism_desc2 = 0;
.VAR _prism_desc3 = PRISM_STATE_BYTES;
.VAR _prism_desc4 = PRISM_CALL_DEPTH;
.VAR _prism_desc5 = 0;
// The zones: the low end in frames and ln(high / low), two floats each. 1 to 10 ms, 5 to 40 ms, 20 to 120 ms, 60 to
// 350 ms, 150 ms to 1 s, 0.5 to 2.7 s, 1.3 to 5.4 s, 2.7 to 10.7 s (tests/engine.rig.test.ts checks the table).
.PKHEX _prism_zones, 000040428e5d13400000704392150540000070446058e53f0000344545bde13f0000e145d4d4f23f0080bb46ecdbd73f00c07347c546b63f0020fd474641b03f;
