// core/rattle: the RATTLE track insert of docs/plans/rattle-track-fx.md, DT2 1.17 (finding 380 for the sites).
// _rt_pre replaces PC 0x1c6bab (after the chain driver's pre-filter overdrive scan), _rt_post PC 0x1c6ee8 (after the post-filter
// one, before AMP). Each runs once a block with I5 = the table of the 32 voice block pointers and R15 = the block length (32);
// track t is voice blocks 2t and 2t + 1. Every address here is a byte address: a DM(n, Ia) offset and an M6 step count words.
//
// Records, 16 words a track. The control link writes _rt_stage; at the start of each block (the PRE call) a staged record
// whose head and tail sequence words agree, differ from the published one and name its own track is copied to _rt_rec:
// a torn, repeated or misdirected record waits.
//   0 version << 24 | sequence (the head); version 1, any other is an absent record (zero mix)
//   1 flags: bit 0 the route (0 PRE, 1 POST), bits 1-2 the cabinet (0 OPEN, 1 BOX, 2 RADIO)
//   2 mix 0..1, 3 drive gain, 4 bias, 5 sag depth, 6 (low gain - high gain) * out, 7 high gain * out (floats)
//   8 owner: pattern << 8 | track (the DSP checks the track; the sender checks the pattern); 15 the tail, equal to word 0
// State, _rt_state, 32 words a track:
//   0 mix now, 1 sag envelope, 2 drive gain now, 3 route now, 4 cabinet now, 5 next cabinet, 6 crossfade 0..1,
//   7 live (0: the next engaged block clears the filters); 8 and 16: the filters of the track's two blocks:
//   +0 pre-emphasis x1, +1 DC x1, +2 DC y1, +3 tilt lp, +4 z1, +5 z2 (cabinet now), +6 z1, +7 z2 (next cabinet).
//
// Per block and track: the target mix is the record's, or 0 while the record's route is not the route now (the route
// switches, and the filters clear, at mix 0). The mix moves at most RT_STEP a block, linearly across the block; a track
// at mix 0 with target 0 costs a few tests and no sample loop. A cabinet change runs both cabinets and crossfades them
// over 8 blocks. The drive gain is the record's divided by (1 + sag depth * envelope), smoothed per block; the envelope is
// the previous block's input peak with a 0.97-a-block release.
// Per sample: e = x + 0.5 (x - x1); u = clip(g e + b, 1); y = u (1.5 - 0.5 u^2); the same on y + b; d = y - dcx +
// 0.995 dcy; tilt lp += a (d - lp), v = th d + (tl - th) lp; cabinet biquad (transposed direct form II); out = x + m (w - x).
.SECTION/PM seg_pmco;
.GLOBAL _rt_pre;
.GLOBAL _rt_post;
.EXTERN _rt_pre_next;
.EXTERN _rt_post_next;

_rt_pre:
    DM(_rt_sv_r0) = R0;
    R0 = 0;                     // the route of this site
    CALL _rt_run;
    R0 = DM(_rt_sv_r0);
    R7 = PASS R5;               // the displaced instruction of 0x1c6bab: R7 = PASS R5, I2 = MODIFY(I5, M5)
    I2 = I5;
    MODIFY(I2, M5);
    JUMP _rt_pre_next;

_rt_post:
    DM(_rt_sv_r0) = R0;
    R0 = 1;
    CALL _rt_run;
    R0 = DM(_rt_sv_r0);
    I3 = I5;                    // the displaced instruction of 0x1c6ee8: I3 = MODIFY(I5, M5)
    MODIFY(I3, M5);
    JUMP _rt_post_next;

// R0 = the route of the site. Every register, the status and the mode are as on entry when it returns.
_rt_run:
    DM(_rt_sv_r1) = R1;
    DM(_rt_sv_r2) = R2;
    DM(_rt_sv_r3) = R3;
    DM(_rt_sv_r4) = R4;
    DM(_rt_sv_r5) = R5;
    DM(_rt_sv_r6) = R6;
    DM(_rt_sv_r7) = R7;
    DM(_rt_sv_r8) = R8;
    DM(_rt_sv_r9) = R9;
    DM(_rt_sv_r10) = R10;
    DM(_rt_sv_r11) = R11;
    DM(_rt_sv_r12) = R12;
    DM(_rt_sv_r13) = R13;
    DM(_rt_sv_r14) = R14;
    R1 = I0;
    DM(_rt_sv_i0) = R1;
    R1 = I1;
    DM(_rt_sv_i1) = R1;
    R1 = I2;
    DM(_rt_sv_i2) = R1;
    R1 = I3;
    DM(_rt_sv_i3) = R1;
    R1 = I4;
    DM(_rt_sv_i4) = R1;
    R1 = L0;
    DM(_rt_sv_l0) = R1;
    R1 = L1;
    DM(_rt_sv_l1) = R1;
    R1 = L2;
    DM(_rt_sv_l2) = R1;
    R1 = L3;
    DM(_rt_sv_l3) = R1;
    R1 = L4;
    DM(_rt_sv_l4) = R1;
    R1 = MODE1;
    DM(_rt_sv_mode1) = R1;
    R1 = ASTATX;
    DM(_rt_sv_astatx) = R1;
    R1 = ASTATY;
    DM(_rt_sv_astaty) = R1;
    R1 = STKYX;
    DM(_rt_sv_stkyx) = R1;
    R1 = STKYY;
    DM(_rt_sv_stkyy) = R1;
    BIT CLR MODE1 0x202000;
    L0 = 0;
    L1 = 0;
    L2 = 0;
    L3 = 0;
    L4 = 0;
    DM(_rt_site) = R0;
    R1 = I5;
    DM(_rt_tptr) = R1;          // walked with M6 steps: two entries a track
    R1 = DM(_rt_calls);
    R1 = R1 + 1;
    DM(_rt_calls) = R1;
    R0 = PASS R0;
    IF EQ CALL _rt_publish;     // once a block, before either site reads a record
    R13 = 0;                    // the track, kept in _rt_k_t: the passes use every register but R15
    DM(_rt_k_t) = R13;
_rt_track:
    CALL _rt_one;
    R13 = DM(_rt_k_t);
    R13 = R13 + 1;
    DM(_rt_k_t) = R13;
    R1 = 16;
    COMP(R13, R1);
    IF LT JUMP _rt_track;
    R1 = DM(_rt_sv_i0);
    I0 = R1;
    R1 = DM(_rt_sv_i1);
    I1 = R1;
    R1 = DM(_rt_sv_i2);
    I2 = R1;
    R1 = DM(_rt_sv_i3);
    I3 = R1;
    R1 = DM(_rt_sv_i4);
    I4 = R1;
    R1 = DM(_rt_sv_l0);
    L0 = R1;
    R1 = DM(_rt_sv_l1);
    L1 = R1;
    R1 = DM(_rt_sv_l2);
    L2 = R1;
    R1 = DM(_rt_sv_l3);
    L3 = R1;
    R1 = DM(_rt_sv_l4);
    L4 = R1;
    R1 = DM(_rt_sv_mode1);
    MODE1 = R1;
    R1 = DM(_rt_sv_astatx);
    ASTATX = R1;
    R1 = DM(_rt_sv_astaty);
    ASTATY = R1;
    R1 = DM(_rt_sv_stkyx);
    STKYX = R1;
    R1 = DM(_rt_sv_stkyy);
    STKYY = R1;
    R1 = DM(_rt_sv_r1);
    R2 = DM(_rt_sv_r2);
    R3 = DM(_rt_sv_r3);
    R4 = DM(_rt_sv_r4);
    R5 = DM(_rt_sv_r5);
    R6 = DM(_rt_sv_r6);
    R7 = DM(_rt_sv_r7);
    R8 = DM(_rt_sv_r8);
    R9 = DM(_rt_sv_r9);
    R10 = DM(_rt_sv_r10);
    R11 = DM(_rt_sv_r11);
    R12 = DM(_rt_sv_r12);
    R13 = DM(_rt_sv_r13);
    R14 = DM(_rt_sv_r14);
    RTS;

// Publish the staged records (the header): words 0..8 of each that is whole, new and its own track's.
_rt_publish:
    R13 = 0;
_rt_pub_t:
    R1 = LSHIFT R13 BY 6;       // 64 bytes a record
    R2 = _rt_stage;
    R2 = R1 + R2;
    I0 = R2;
    R2 = _rt_rec;
    R2 = R1 + R2;
    I4 = R2;
    R1 = DM(0, I0);             // the head
    R2 = DM(15, I0);            // the tail
    COMP(R1, R2);
    IF NE JUMP _rt_pub_next;    // torn: the sender is still writing it
    R2 = DM(0, I4);
    COMP(R1, R2);
    IF EQ JUMP _rt_pub_next;    // published already
    R2 = DM(8, I0);
    R3 = 255;
    R2 = R2 AND R3;
    COMP(R2, R13);
    IF NE JUMP _rt_pub_next;    // another track's record
    LCNTR = 9, DO _rt_pub_w UNTIL LCE;
    R1 = DM(I0, M6);
    NOP;
    NOP;
_rt_pub_w:
    DM(I4, M6) = R1;
_rt_pub_next:
    R13 = R13 + 1;
    R1 = 16;
    COMP(R13, R1);
    IF LT JUMP _rt_pub_t;
    RTS;

// One track, R13 = t (= _rt_k_t; the block passes overwrite R13). I3 = its record and I1 = its state while it runs.
_rt_one:
    R1 = DM(_rt_tptr);
    I0 = R1;
    R1 = DM(I0, M6);
    DM(_rt_k_blk0) = R1;        // voice block 2t
    R1 = DM(I0, M6);
    DM(_rt_k_blk1) = R1;        // voice block 2t + 1
    R1 = I0;
    DM(_rt_tptr) = R1;
    R1 = LSHIFT R13 BY 6;       // 64 bytes a record
    R2 = _rt_rec;
    R1 = R1 + R2;
    I3 = R1;
    R1 = LSHIFT R13 BY 7;       // 128 bytes a state
    R2 = _rt_state;
    R1 = R1 + R2;
    I1 = R1;
    R1 = DM(0, I3);
    R1 = LSHIFT R1 BY -24;
    R2 = 1;
    F8 = 0.0;                   // the target mix
    COMP(R1, R2);
    IF NE JUMP _rt_target;      // an absent record: zero mix
    F8 = DM(2, I3);
_rt_target:
    R4 = DM(1, I3);
    R5 = 1;
    R5 = R4 AND R5;             // the record's route
    R6 = DM(3, I1);             // the route now
    F7 = DM(0, I1);             // the mix now
    COMP(R5, R6);
    IF EQ JUMP _rt_routed;
    F8 = 0.0;                   // fade to dry before the route changes
    F7 = PASS F7;
    IF NE JUMP _rt_routed;
    DM(3, I1) = R5;             // switch at mix 0; the filters clear when the track engages
    R6 = PASS R5;
    R1 = 0;
    DM(7, I1) = R1;
_rt_routed:
    R1 = DM(_rt_site);
    COMP(R6, R1);
    IF NE RTS;                  // the other site runs this track
    F8 = PASS F8;
    IF NE JUMP _rt_engaged;
    F7 = PASS F7;
    IF NE JUMP _rt_engaged;
    R1 = 0;
    DM(7, I1) = R1;             // dry and settled: nothing to do
    RTS;
_rt_engaged:
    R1 = DM(7, I1);
    R1 = PASS R1;
    IF NE JUMP _rt_warm;
    CALL _rt_clear;             // the first engaged block after a dry spell or a route switch
_rt_warm:
    // the mix of this block: from F7 to F7 clamped toward F8 by RT_STEP
    F1 = 0.0666667;             // RT_STEP: 15 blocks (10 ms) from dry to full
    F2 = F7 + F1;
    F3 = F7 - F1;
    F9 = MIN(F8, F2);
    F9 = MAX(F9, F3);           // the mix at the end of the block
    DM(0, I1) = F9;
    F2 = F9 - F7;
    F1 = 0.03125;
    F2 = F2 * F1;
    DM(_rt_k_m0) = F7;
    DM(_rt_k_ms) = F2;
    // the cabinet: start a crossfade when the record names another one and none runs
    R2 = LSHIFT R4 BY -1;
    R1 = 3;
    R2 = R2 AND R1;             // the record's cabinet
    R1 = 2;
    R2 = MIN(R2, R1);
    F3 = DM(6, I1);             // the crossfade
    F3 = PASS F3;
    IF NE JUMP _rt_fading;
    R1 = DM(4, I1);
    COMP(R2, R1);
    IF EQ JUMP _rt_fading;
    DM(5, I1) = R2;
    R1 = 0;
    DM(14, I1) = R1;            // the next cabinet's filters start clear
    DM(15, I1) = R1;
    DM(22, I1) = R1;
    DM(23, I1) = R1;
_rt_fading:
    F1 = 0.125;
    F4 = F3 + F1;
    F1 = 1.0;
    F4 = MIN(F4, F1);           // the crossfade at the end of the block (0 when none runs)
    R1 = DM(4, I1);
    COMP(R2, R1);
    IF NE JUMP _rt_xf;
    F3 = PASS F3;
    IF NE JUMP _rt_xf;
    F4 = 0.0;
_rt_xf:
    DM(_rt_k_x0) = F3;
    F2 = F4 - F3;
    F1 = 0.03125;
    F2 = F2 * F1;
    DM(_rt_k_xs) = F2;
    DM(_rt_k_x1) = F4;
    // the drive gain: record gain / (1 + sag depth * envelope), half way toward it a block
    F1 = DM(5, I3);
    F2 = DM(1, I1);
    F1 = F1 * F2;
    F2 = 1.0;
    F1 = F1 + F2;               // d >= 1
    F0 = RECIPS F1;
    F2 = 2.0;
    F5 = F1 * F0;
    F5 = F2 - F5;
    F0 = F0 * F5;
    F5 = F1 * F0;
    F5 = F2 - F5;
    F0 = F0 * F5;               // 1 / d
    F1 = DM(3, I3);
    F0 = F0 * F1;
    F1 = DM(2, I1);
    F0 = F0 - F1;
    F2 = 0.5;
    F0 = F0 * F2;
    F0 = F0 + F1;
    DM(2, I1) = F0;
    DM(_rt_k_g) = F0;
    R1 = 0;
    DM(_rt_k_pk) = R1;
    // the two blocks
    R1 = DM(_rt_k_blk0);
    DM(_rt_k_blk) = R1;
    R1 = 32;                    // the first block's filters: state word 8
    CALL _rt_block;
    R1 = DM(_rt_k_blk1);
    DM(_rt_k_blk) = R1;
    R1 = 64;                    // state word 16
    CALL _rt_block;
    // the envelope for the next block, and the end of a crossfade
    F1 = DM(1, I1);
    F2 = 0.97;
    F1 = F1 * F2;
    F2 = DM(_rt_k_pk);
    F1 = MAX(F1, F2);
    DM(1, I1) = F1;
    F4 = DM(_rt_k_x1);
    DM(6, I1) = F4;
    F1 = 1.0;
    COMP(F4, F1);
    IF LT RTS;
    R1 = DM(5, I1);
    DM(4, I1) = R1;             // the next cabinet is the cabinet now
    R1 = DM(14, I1);
    DM(12, I1) = R1;
    R1 = DM(15, I1);
    DM(13, I1) = R1;
    R1 = DM(22, I1);
    DM(20, I1) = R1;
    R1 = DM(23, I1);
    DM(21, I1) = R1;
    R1 = 0;
    DM(6, I1) = R1;
    RTS;

// Clear the track's filters (I1 = its state) and take the record's cabinet without a crossfade.
_rt_clear:
    R1 = 0;
    R3 = 32;                    // byte offset of state word 8
    R2 = I1;
    R3 = R3 + R2;
    I0 = R3;
    LCNTR = 16, DO _rt_clear_w UNTIL LCE;
    NOP;
    NOP;
    NOP;
_rt_clear_w:
    DM(I0, M6) = R1;
    DM(6, I1) = R1;
    R2 = LSHIFT R4 BY -1;
    R3 = 3;
    R2 = R2 AND R3;
    R3 = 2;
    R2 = MIN(R2, R3);
    DM(4, I1) = R2;
    DM(5, I1) = R2;
    R1 = DM(3, I3);
    DM(2, I1) = R1;             // the drive gain starts at the record's
    R1 = 1;
    DM(7, I1) = R1;
    RTS;

// One voice block: _rt_k_blk = its pointer, R1 = the byte offset of its filters in the state (I1), I3 = the record.
_rt_block:
    R2 = I1;
    R1 = R1 + R2;
    DM(_rt_k_flt) = R1;
    I2 = R1;
    // pass 1: pre-emphasis, the two stages, the DC blocker and the peak; the block to _rt_s1
    R1 = DM(_rt_k_blk);
    I4 = R1;
    I0 = _rt_s1;
    F6 = DM(_rt_k_g);
    F7 = DM(4, I3);             // b
    F8 = 1.0;
    F9 = 0.5;
    F10 = 1.5;
    F11 = 0.995;
    F1 = DM(0, I2);             // x1
    F12 = DM(1, I2);            // dcx
    F13 = DM(2, I2);            // dcy
    F14 = DM(_rt_k_pk);
    LCNTR = R15, DO _rt_p1 UNTIL LCE;
    F0 = DM(I4, M6);            // x
    F2 = F0 - F1;
    F1 = PASS F0;
    F2 = F2 * F9;
    F2 = F0 + F2;               // e
    F3 = F2 * F6;
    F3 = F3 + F7;
    F3 = CLIP F3 BY F8;         // u
    F4 = F3 * F3;
    F4 = F4 * F9;
    F4 = F10 - F4;
    F5 = F3 * F4;               // stage 1
    F3 = F5 + F7;
    F3 = CLIP F3 BY F8;
    F4 = F3 * F3;
    F4 = F4 * F9;
    F4 = F10 - F4;
    F5 = F3 * F4;               // stage 2
    F2 = F5 - F12;
    F12 = PASS F5;
    F13 = F13 * F11;
    F13 = F13 + F2;             // d
    F2 = ABS F0;
    F14 = MAX(F14, F2);
_rt_p1:
    DM(I0, M6) = F13;
    DM(0, I2) = F1;
    DM(1, I2) = F12;
    DM(2, I2) = F13;
    DM(_rt_k_pk) = F14;
    // pass 2: the tilt, out folded in, in place
    I0 = _rt_s1;
    F6 = DM(6, I3);             // (tl - th) out
    F7 = DM(7, I3);             // th out
    F8 = 0.0875571;             // 1 - exp(-2 pi 700 / 48000)
    F3 = DM(3, I2);             // lp
    LCNTR = R15, DO _rt_p2 UNTIL LCE;
    F0 = DM(I0, M5);
    F2 = F0 - F3;
    F2 = F2 * F8;
    F3 = F3 + F2;
    F4 = F0 * F7;
    F5 = F3 * F6;
    F4 = F4 + F5;
_rt_p2:
    DM(I0, M6) = F4;
    DM(3, I2) = F3;
    // pass 3: the cabinet now to _rt_s2; while a crossfade runs, the next cabinet to _rt_s3 and the blend of the two
    R1 = DM(4, I1);
    I4 = _rt_s2;
    R2 = 16;                    // filters +4
    CALL _rt_cab;
    F3 = DM(_rt_k_x1);
    F3 = PASS F3;
    IF EQ JUMP _rt_mix;
    R1 = DM(5, I1);
    I4 = _rt_s3;
    R2 = 24;                    // filters +6
    CALL _rt_cab;
    I0 = _rt_s2;
    I4 = _rt_s3;
    F6 = DM(_rt_k_x0);
    F7 = DM(_rt_k_xs);
    LCNTR = R15, DO _rt_p3 UNTIL LCE;
    F0 = DM(I0, M5);
    F1 = DM(I4, M6);
    F1 = F1 - F0;
    F1 = F1 * F6;
    F6 = F6 + F7;
    F0 = F0 + F1;
_rt_p3:
    DM(I0, M6) = F0;
_rt_mix:
    // pass 4: out = x + m (w - x) into the voice block
    R1 = DM(_rt_k_blk);
    I4 = R1;
    I0 = _rt_s2;
    F6 = DM(_rt_k_m0);
    F7 = DM(_rt_k_ms);
    LCNTR = R15, DO _rt_p4 UNTIL LCE;
    F0 = DM(I4, M5);            // x
    F1 = DM(I0, M6);            // w
    F1 = F1 - F0;
    F1 = F1 * F6;
    F6 = F6 + F7;
    F0 = F0 + F1;
_rt_p4:
    DM(I4, M6) = F0;
    RTS;

// A cabinet: R1 = its index (0..2), R2 = the byte offset of its z1, z2 in the block's filters (_rt_k_flt); _rt_s1 to I4.
_rt_cab:
    R3 = 20;                    // 5 coefficients of 4 bytes
    R1 = R1 * R3 (SSI);
    R3 = _rt_cabs;
    R1 = R1 + R3;
    I0 = R1;
    F8 = DM(0, I0);             // b0
    F9 = DM(1, I0);             // b1
    F10 = DM(2, I0);            // b2
    F11 = DM(3, I0);            // a1
    F12 = DM(4, I0);            // a2
    R1 = DM(_rt_k_flt);
    R1 = R1 + R2;
    I2 = R1;
    F1 = DM(0, I2);             // z1
    F2 = DM(1, I2);             // z2
    I0 = _rt_s1;
    LCNTR = R15, DO _rt_cab_s UNTIL LCE;
    F0 = DM(I0, M6);            // v
    F3 = F0 * F8;
    F3 = F3 + F1;               // y = b0 v + z1
    F4 = F0 * F9;
    F5 = F3 * F11;
    F4 = F4 - F5;
    F1 = F4 + F2;               // z1 = b1 v - a1 y + z2
    F4 = F0 * F10;
    F5 = F3 * F12;
    F2 = F4 - F5;               // z2 = b2 v - a2 y
_rt_cab_s:
    DM(I4, M6) = F3;
    DM(0, I2) = F1;
    DM(1, I2) = F2;
    R1 = DM(_rt_k_flt);
    I2 = R1;
    RTS;

.SECTION/DM seg_dmda;
// The cabinets at 48 kHz, b0 b1 b2 a1 a2 each: OPEN a 7.5 kHz lowpass (Q 0.707), BOX a 2.2 kHz lowpass (Q 2, +6 dB at
// 2.2 kHz), RADIO a 1.8 kHz bandpass (Q 1, 0 dB at the peak).
.PKHEX _rt_cabs, 314a0f3e314a8f3e314a0f3e781f33bf52d3843ee97d9d3ce97d1d3de97d9d3c522fe5bf620e5e3fe90fd63d00000000e90fd6bd83e8debf067c4a3f;
.GLOBAL _rt_stage;
.VAR _rt_stage[256];
.VAR _rt_rec[256];
.VAR _rt_state[512];
.VAR _rt_s1[32];
.VAR _rt_s2[32];
.VAR _rt_s3[32];
.VAR _rt_calls;
.VAR _rt_site;
.VAR _rt_tptr;
.VAR _rt_k_t;
.VAR _rt_k_blk0;
.VAR _rt_k_blk1;
.VAR _rt_k_blk;
.VAR _rt_k_flt;
.VAR _rt_k_g;
.VAR _rt_k_pk;
.VAR _rt_k_m0;
.VAR _rt_k_ms;
.VAR _rt_k_x0;
.VAR _rt_k_xs;
.VAR _rt_k_x1;
.PKDATA _rt_sv_r0, 8;
.PKDATA _rt_sv_r1, 8;
.PKDATA _rt_sv_r2, 8;
.PKDATA _rt_sv_r3, 8;
.PKDATA _rt_sv_r4, 8;
.PKDATA _rt_sv_r5, 8;
.PKDATA _rt_sv_r6, 8;
.PKDATA _rt_sv_r7, 8;
.PKDATA _rt_sv_r8, 8;
.PKDATA _rt_sv_r9, 8;
.PKDATA _rt_sv_r10, 8;
.PKDATA _rt_sv_r11, 8;
.PKDATA _rt_sv_r12, 8;
.PKDATA _rt_sv_r13, 8;
.PKDATA _rt_sv_r14, 8;
.PKDATA _rt_sv_i0, 8;
.PKDATA _rt_sv_i1, 8;
.PKDATA _rt_sv_i2, 8;
.PKDATA _rt_sv_i3, 8;
.PKDATA _rt_sv_i4, 8;
.PKDATA _rt_sv_l0, 8;
.PKDATA _rt_sv_l1, 8;
.PKDATA _rt_sv_l2, 8;
.PKDATA _rt_sv_l3, 8;
.PKDATA _rt_sv_l4, 8;
.PKDATA _rt_sv_mode1, 8;
.PKDATA _rt_sv_astatx, 8;
.PKDATA _rt_sv_astaty, 8;
.PKDATA _rt_sv_stkyx, 8;
.PKDATA _rt_sv_stkyy, 8;
