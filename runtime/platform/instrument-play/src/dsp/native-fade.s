// The DT2 dispatcher's stock end-of-block fade handles a single voice restart.
// CANOPY's per-note AMP already shapes both sides of a retrigger, so that
// extra fade would drive sample 31 to zero and jump up again on the next block.
.SECTION/PM seg_pmco;
.GLOBAL _iv_native_fade;
.GLOBAL _iv_native_reset;
.EXTERN _iv_native_fade_next;
.EXTERN _iv_native_fade_skip;
.EXTERN _iv_native_reset_take;
.EXTERN _iv_native_reset_skip;
.EXTERN _iv_native_type_cache;
.EXTERN _ir_process_rows;
.EXTERN _mi_native_owner;
.EXTERN _mi_carrier_stamp;
.EXTERN _mi_carrier_pairs;
_iv_native_fade:
    IF SV JUMP _iv_native_fade_skip; // original zero restart/fade option
    CALL _nf_save;
    // I4 has just fetched one byte from workspace + 0xdde4 + voice.
    // I9 is the workspace base. The pair of voices shares a track.
    R2 = I4;
    R1 = I9;
    R2 = R2 - R1;
    R1 = 0xdde5;
    R2 = R2 - R1;
    R2 = LSHIFT R2 BY -1;
    CALL _nf_owner_stamp;
    R0 = PASS R0;
    IF EQ JUMP _nf_stock;
    // Match the earlier AMP interposer's current, valid carrier pair.
    R1 = LSHIFT R2 BY 1;
    R1 = R1 + R2;
    R2 = _mi_carrier_pairs;
    R1 = R1 + R2;
    I0 = R1;
    R1 = DM(0, I0);
    COMP(R1, R0);
    IF NE JUMP _nf_stock;
    R1 = DM(2, I0);
    R1 = PASS R1;
    IF EQ JUMP _nf_stock;
    CALL _nf_restore;
    JUMP _iv_native_fade_skip;
_nf_stock:
    CALL _nf_restore;
    JUMP _iv_native_fade_next;
// The corresponding AMP RST history clear happens before the carrier render.
// The early instrument pass has already stamped native AMP for this block;
// the stock type cache distinguishes a track that has just changed machines.
_iv_native_reset:
    IF SV JUMP _iv_native_reset_skip;
    CALL _nf_save;
    R2 = LSHIFT R13 BY -1; // voice to track
    CALL _nf_owner_stamp;
    R0 = PASS R0;
    IF EQ JUMP _nf_stock_reset;
    R0 = BCLR R2 BY 2;
    R0 = LSHIFT R0 BY -1; // the cached 32-bit word for this even/odd pair
    R1 = _iv_native_type_cache;
    R0 = R0 + R1;
    I0 = R0;
    R0 = DM(0, I0);
    R1 = FEXT R2 BY 2:1;
    R1 = PASS R1;
    IF NE R0 = LSHIFT R0 BY -16;
    R0 = FEXT R0 BY 0:16;
    I0 = _ir_process_rows;
    R1 = DM(2, I0);
    COMP(R0, R1);
    IF NE JUMP _nf_stock_reset;
    CALL _nf_restore;
    JUMP _iv_native_reset_skip;
_nf_stock_reset:
    CALL _nf_restore;
    JUMP _iv_native_reset_take;

// R2 = track in, byte offset out. R0 = this track's current AMP stamp or zero.
_nf_owner_stamp:
    R1 = 32;
    COMP(R15, R1);
    IF NE JUMP _nf_no_owner;
    R1 = 16;
    COMP(R2, R1);
    IF GE JUMP _nf_no_owner;
    R2 = LSHIFT R2 BY 2;
    R0 = DM(_mi_carrier_stamp);
    R0 = PASS R0;
    IF EQ RTS;
    R1 = _mi_native_owner;
    R1 = R1 + R2;
    I0 = R1;
    R1 = DM(0, I0);
    COMP(R1, R0);
    IF EQ RTS;
_nf_no_owner:
    R0 = 0;
    RTS;
_nf_save:
    DM(_nf_r0) = R0;
    DM(_nf_r1) = R1;
    DM(_nf_r2) = R2;
    R0 = MODE1;
    DM(_nf_mode1) = R0;
    R0 = ASTATX;
    DM(_nf_astatx) = R0;
    R0 = ASTATY;
    DM(_nf_astaty) = R0;
    R0 = STKYX;
    DM(_nf_stkyx) = R0;
    R0 = STKYY;
    DM(_nf_stkyy) = R0;
    BIT CLR MODE1 0x202000;
    R0 = I0;
    DM(_nf_i0) = R0;
    R0 = L0;
    DM(_nf_l0) = R0;
    L0 = 0;
    RTS;
_nf_restore:
    R0 = DM(_nf_i0);
    I0 = R0;
    R0 = DM(_nf_l0);
    L0 = R0;
    R0 = DM(_nf_mode1);
    MODE1 = R0;
    R0 = DM(_nf_astatx);
    ASTATX = R0;
    R0 = DM(_nf_astaty);
    ASTATY = R0;
    R0 = DM(_nf_stkyx);
    STKYX = R0;
    R0 = DM(_nf_stkyy);
    STKYY = R0;
    R1 = DM(_nf_r1);
    R2 = DM(_nf_r2);
    R0 = DM(_nf_r0);
    RTS;

.PKDATA _nf_r0, 8;
.PKDATA _nf_r1, 8;
.PKDATA _nf_r2, 8;
.PKDATA _nf_mode1, 4;
.PKDATA _nf_astatx, 4;
.PKDATA _nf_astaty, 4;
.PKDATA _nf_stkyx, 4;
.PKDATA _nf_stkyy, 4;
.PKDATA _nf_i0, 4;
.PKDATA _nf_l0, 4;
