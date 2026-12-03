// test/rattle-probe (docs/plans/rattle-track-fx.md, step 1a): emulator-only observers at the two RATTLE insert sites of DT2 1.17.
// _rp_pre replaces PC 0x1c6bab, the first instruction after the chain driver's pre-filter overdrive scan of the 32 voices; _rp_post
// replaces PC 0x1c6ee8, after the post-filter overdrive scan and before AMP. Each runs once a block. I5 holds the table of the 32 voice
// block pointers (normal-word addresses; voice 2t is the L lane and 2t + 1 the R lane of track t) and R15 the block length.
// One control block per site, byte offsets: +0 on (0 leaves every block untouched), +4 calls, +8 the last block length, +16 the 32
// gains (floats, one a voice), +144 the 32 block pointers of the last call, +272 the 32 biases (floats added after the gain). Each sample
// of voice v becomes x * gain[v] + bias[v]. Non-reentrant: every register it uses is saved in a static slot and restored before the
// displaced instruction runs.
.SECTION/PM seg_pmco;
.GLOBAL _rp_pre;
.GLOBAL _rp_post;
.EXTERN _rp_pre_next;
.EXTERN _rp_post_next;

_rp_pre:
    DM(_rp_sv_r0) = R0;
    R0 = _rp_pre_ctl;
    CALL _rp_run;
    R0 = DM(_rp_sv_r0);
    R7 = PASS R5;               // the displaced instruction of 0x1c6bab: R7 = PASS R5, I2 = MODIFY(I5, M5)
    I2 = I5;
    MODIFY(I2, M5);
    JUMP _rp_pre_next;

_rp_post:
    DM(_rp_sv_r0) = R0;
    R0 = _rp_post_ctl;
    CALL _rp_run;
    R0 = DM(_rp_sv_r0);
    I3 = I5;                    // the displaced instruction of 0x1c6ee8: I3 = MODIFY(I5, M5)
    MODIFY(I3, M5);
    JUMP _rp_post_next;

// R0 = the site's control block. Every other register, the status and the mode are as on entry when it returns.
_rp_run:
    DM(_rp_sv_r1) = R1;
    DM(_rp_sv_r2) = R2;
    DM(_rp_sv_r3) = R3;
    DM(_rp_sv_r4) = R4;
    R1 = I0;
    DM(_rp_sv_i0) = R1;
    R1 = L0;
    DM(_rp_sv_l0) = R1;
    R1 = I1;
    DM(_rp_sv_i1) = R1;
    R1 = L1;
    DM(_rp_sv_l1) = R1;
    R1 = I2;
    DM(_rp_sv_i2) = R1;
    R1 = L2;
    DM(_rp_sv_l2) = R1;
    R1 = I3;
    DM(_rp_sv_i3) = R1;
    R1 = L3;
    DM(_rp_sv_l3) = R1;
    R1 = I4;
    DM(_rp_sv_i4) = R1;
    R1 = L4;
    DM(_rp_sv_l4) = R1;
    R1 = MODE1;
    DM(_rp_sv_mode1) = R1;
    R1 = ASTATX;
    DM(_rp_sv_astatx) = R1;
    R1 = ASTATY;
    DM(_rp_sv_astaty) = R1;
    R1 = STKYX;
    DM(_rp_sv_stkyx) = R1;
    R1 = STKYY;
    DM(_rp_sv_stkyy) = R1;
    BIT CLR MODE1 0x202000;
    L0 = 0;
    L1 = 0;
    L2 = 0;
    L3 = 0;
    L4 = 0;
    I0 = R0;                    // the control block is byte-addressed: a DM(n, I0) offset counts words, MODIFY and R arithmetic bytes
    R1 = DM(1, I0);
    R1 = R1 + 1;
    DM(1, I0) = R1;             // calls, byte offset 4
    DM(2, I0) = R15;            // the block length, byte offset 8
    R1 = DM(0, I0);
    R1 = PASS R1;
    IF EQ JUMP _rp_restore;
    R1 = 144;
    R1 = R0 + R1;
    I3 = R1;                    // the block pointers seen
    R1 = 16;
    R1 = R0 + R1;
    I0 = R1;                    // the gains
    R1 = 272;
    R1 = R0 + R1;
    I2 = R1;                    // the biases
    I1 = I5;
    LCNTR = 32, DO _rp_voice UNTIL LCE;
    R2 = DM(I1, M6);            // this voice's block
    DM(0, I3) = R2;
    MODIFY(I3, 4);
    F3 = DM(0, I0);
    MODIFY(I0, 4);
    F4 = DM(0, I2);
    MODIFY(I2, 4);
    I4 = R2;
    LCNTR = R15, DO _rp_sample UNTIL LCE;
    F2 = DM(I4, M5);
    F2 = F2 * F3;
    F2 = F2 + F4;
_rp_sample:
    DM(I4, M6) = F2;
_rp_voice:
    NOP;
_rp_restore:
    R1 = DM(_rp_sv_i0);
    I0 = R1;
    R1 = DM(_rp_sv_l0);
    L0 = R1;
    R1 = DM(_rp_sv_i1);
    I1 = R1;
    R1 = DM(_rp_sv_l1);
    L1 = R1;
    R1 = DM(_rp_sv_i2);
    I2 = R1;
    R1 = DM(_rp_sv_l2);
    L2 = R1;
    R1 = DM(_rp_sv_i3);
    I3 = R1;
    R1 = DM(_rp_sv_l3);
    L3 = R1;
    R1 = DM(_rp_sv_i4);
    I4 = R1;
    R1 = DM(_rp_sv_l4);
    L4 = R1;
    R1 = DM(_rp_sv_mode1);
    MODE1 = R1;
    R1 = DM(_rp_sv_astatx);
    ASTATX = R1;
    R1 = DM(_rp_sv_astaty);
    ASTATY = R1;
    R1 = DM(_rp_sv_stkyx);
    STKYX = R1;
    R1 = DM(_rp_sv_stkyy);
    STKYY = R1;
    R1 = DM(_rp_sv_r1);
    R2 = DM(_rp_sv_r2);
    R3 = DM(_rp_sv_r3);
    R4 = DM(_rp_sv_r4);
    RTS;

.PKDATA _rp_pre_ctl, 400;
.PKDATA _rp_post_ctl, 400;
.PKDATA _rp_sv_r0, 8;
.PKDATA _rp_sv_r1, 8;
.PKDATA _rp_sv_r2, 8;
.PKDATA _rp_sv_r3, 8;
.PKDATA _rp_sv_r4, 8;
.PKDATA _rp_sv_i0, 8;
.PKDATA _rp_sv_l0, 8;
.PKDATA _rp_sv_i1, 8;
.PKDATA _rp_sv_l1, 8;
.PKDATA _rp_sv_i2, 8;
.PKDATA _rp_sv_l2, 8;
.PKDATA _rp_sv_i3, 8;
.PKDATA _rp_sv_l3, 8;
.PKDATA _rp_sv_i4, 8;
.PKDATA _rp_sv_l4, 8;
.PKDATA _rp_sv_mode1, 8;
.PKDATA _rp_sv_astatx, 8;
.PKDATA _rp_sv_astaty, 8;
.PKDATA _rp_sv_stkyx, 8;
.PKDATA _rp_sv_stkyy, 8;
