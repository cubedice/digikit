// Native MOD consumes the stock SRC mirrors once per audio block. Expanded
// routes use the first three mirrors, one per LFO. Legacy Sounds keep all six.
// Base configuration and presets are immutable. The callback sees a scratch bank
// with bounded effective values and the ordinary unchanged revision/schema.
// R4=base controls, R8=count. R0=base or scratch. Clobbers R0..15/I0..2.
// The completed stock frame is the same stable copy used by V1 instruments.
// It is refreshed later in render_frame: MOD deliberately has one-block latency.
// Reset, lost admission and a foreign frame invalidate that copy; the first
// valid block stays neutral so the previous owner's offsets cannot leak in.
.SECTION/PM seg_pmco;
.GLOBAL _iv_modulate;
.EXTERN _iv_mod_frame;
.EXTERN _ir_process_rows;
.EXTERN _iv_track;
_iv_modulate:
    R0 = PASS R4;
    R1 = 32;
    COMP(R8, R1);
    IF NE JUMP _iv_mod_invalid;
    I0 = R4;
    R1 = DM(0, I0);
    R1 = FEXT R1 BY 0:8;
    R2 = 11;
    COMP(R1, R2);
    IF NE JUMP _iv_mod_invalid; // Older diagnostic schemas stay unchanged.
    // Frame halfword 74 + track (byte 0x94 + 2t) holds that track's type.
    R1 = DM(_iv_track);
    R2 = LSHIFT R1 BY -4; // unsigned: only tracks 0..15 have a frame row
    R2 = PASS R2;
    IF NE JUMP _iv_mod_invalid;
    R2 = 74;
    R1 = R1 + R2;
    R2 = LSHIFT R1 BY 1;
    R3 = 0xfffffffc;
    R2 = R2 AND R3;
    R3 = _iv_mod_frame;
    R2 = R2 + R3;
    I0 = R2;
    R2 = DM(0, I0);
    R3 = FEXT R1 BY 0:1;
    R3 = LSHIFT R3 BY 4;
    R3 = -R3;
    R2 = LSHIFT R2 BY R3;
    R1 = FEXT R2 BY 0:16;
    I1 = _ir_process_rows;
    R2 = DM(2, I1);
    COMP(R1, R2);
    IF NE JUMP _iv_mod_invalid; // Never borrow a replacement track's modulation.
    R1 = DM(_iv_mod_ready);
    R1 = PASS R1;
    IF NE JUMP _iv_mod_current;
    R1 = 1;
    DM(_iv_mod_ready) = R1;
    RTS;
_iv_mod_invalid:
    R1 = 0;
    DM(_iv_mod_ready) = R1;
    RTS;
_iv_mod_current:
    DM(_iv_mod_base) = R4;
    R12 = DM(_iv_track);
    R13 = 48; // stock frame parameters: 48 halfwords (0x60 bytes) per track
    R12 = R12 * R13 (SSI);
    R15 = DM(_iv_mod_routes);
    CALL _iv_mod_frame_routes;
    I0 = _iv_mod_mirrors;
    I1 = _iv_mod_delta;
    R15 = PASS R15;
    R10 = 6;
    R0 = 3;
    IF NE R10 = R0;
    R11 = 0;
_iv_mod_read:
    R2 = DM(I0, M6);
    R2 = R2 + R12;
    R3 = FEXT R2 BY 0:1;
    R3 = LSHIFT R3 BY 4;
    R3 = -R3;
    R1 = 0xfffffffe;
    R2 = R2 AND R1;
    R2 = LSHIFT R2 BY 1;
    R1 = _iv_mod_frame;
    R2 = R2 + R1;
    I2 = R2;
    R2 = DM(0, I2);
    R2 = LSHIFT R2 BY R3;
    R2 = FEXT R2 BY 0:16;
    R1 = 0x7f00;
    COMP(R2, R1);
    R1 = 0x4000;
    IF GT R2 = R1;
    R2 = R2 - R1;
    DM(I1, M6) = R2;
    R11 = R11 OR R2;
    R10 = R10 - 1;
    IF NE JUMP _iv_mod_read;
    R0 = DM(_iv_mod_base);
    R11 = PASS R11;
    IF EQ RTS;
    I0 = R0;
    I1 = _iv_mod_controls;
    R2 = 32;
_iv_mod_copy:
    R1 = DM(I0, M6);
    DM(I1, M6) = R1;
    R2 = R2 - 1;
    IF NE JUMP _iv_mod_copy;
    R15 = PASS R15;
    IF NE JUMP _iv_mod_expanded;
    I0 = _iv_mod_controls;
    R0 = DM(1, I0);
    R1 = 2;
    R11 = _iv_mod_pad;
    COMP(R0, R1);
    IF EQ JUMP _iv_mod_wt;
    R1 = 4;
    COMP(R0, R1);
    IF EQ JUMP _iv_mod_sync_bank;
    R1 = 3;
    COMP(R0, R1);
    IF NE JUMP _iv_mod_begin;
    R11 = _iv_mod_fm;
    JUMP _iv_mod_begin;
_iv_mod_sync_bank:
    R0 = DM(16, I0);
    R0 = FEXT R0 BY 24:1; // waveform extension marker in the packed CARR word
    R0 = PASS R0;
    IF EQ JUMP _iv_mod_begin;
    R11 = _iv_mod_sync;
    JUMP _iv_mod_begin;
_iv_mod_wt:
    R11 = _iv_mod_wavetable;
_iv_mod_begin:
    I0 = _iv_mod_controls;
    R9 = DM(29, I0);
    R9 = FEXT R9 BY 15:1; // Fold MOD bank choice travels with the Sound.
    R0 = DM(1, I0);
    R1 = 2;
    COMP(R0, R1);
    IF LT R9 = R9 XOR R9; // Velvet and Reed retain their own destinations.
    R10 = 0;
_iv_mod_lane:
    R0 = LSHIFT R10 BY 2;
    R1 = _iv_mod_delta;
    R0 = R0 + R1;
    I0 = R0;
    R8 = DM(0, I0);
    R8 = PASS R8;
    IF EQ JUMP _iv_mod_next;
    R9 = PASS R9;
    IF EQ JUMP _iv_mod_family_lane;
    R0 = 3;
    COMP(R10, R0);
    IF GE JUMP _iv_mod_legacy_bias;
_iv_mod_family_lane:
    I0 = R11;
    R4 = DM(0, I0); // packed control word
    R5 = DM(1, I0); // bit shift (0 or16)
    R6 = DM(2, I0); // minimum
    R7 = DM(3, I0); // maximum
    R13 = DM(4, I0); // duplicate scalar word, or -1
    // Synchronized scan rate is a bounded discrete choice (1..7), not Hz.
    I0 = _iv_mod_controls;
    R0 = DM(1, I0);
    R1 = 2;
    COMP(R0, R1);
    IF NE JUMP _iv_mod_pad_constraint;
    COMP(R10, R1);
    IF NE JUMP _iv_mod_apply;
    R0 = DM(22, I0);
    R0 = LSHIFT R0 BY -16;
    R0 = PASS R0;
    R1 = 7;
    IF NE R7 = R1;
    JUMP _iv_mod_apply;
_iv_mod_pad_constraint:
    R1 = 4;
    COMP(R0, R1);
    IF NE JUMP _iv_mod_other_family;
    R0 = DM(16, I0);
    R0 = FEXT R0 BY 24:1;
    R0 = PASS R0;
    IF NE JUMP _iv_mod_apply; // Sync waveform lanes never carry swing.
    JUMP _iv_mod_pad_clock;
_iv_mod_other_family:
    R1 = 2;
    COMP(R0, R1);
    IF GE JUMP _iv_mod_apply;
_iv_mod_pad_clock:
    R1 = 5;
    COMP(R10, R1);
    IF NE JUMP _iv_mod_apply;
    R0 = DM(13, I0);
    R1 = 1;
    COMP(R0, R1);
    IF EQ JUMP _iv_mod_next; // MASTER GRID deliberately forbids swing.
_iv_mod_apply:
    R0 = LSHIFT R4 BY 2;
    R1 = _iv_mod_controls;
    R0 = R0 + R1;
    I1 = R0;
    R12 = DM(0, I1);
    R0 = -R5;
    R1 = LSHIFT R12 BY R0;
    R1 = FEXT R1 BY 0:16;
    R2 = R7 - R6;
    F2 = FLOAT R2;
    F8 = FLOAT R8;
    F3 = 0.00006103515625; // native bipolar carrier scale: 1/16384
    F8 = F8 * F3;
    F8 = F8 * F2;
    R8 = TRUNC F8;
    R1 = R1 + R8;
    COMP(R1, R6);
    IF LT R1 = R6;
    COMP(R1, R7);
    IF GT R1 = R7;
    R2 = 0xffff;
    R2 = LSHIFT R2 BY R5;
    R2 = NOT R2;
    R12 = R12 AND R2;
    R2 = LSHIFT R1 BY R5;
    R12 = R12 OR R2;
    DM(0, I1) = R12;
    // Legacy/FM depth controls also have scalar copies in the wire contract.
    R2 = PASS R13;
    IF LT JUMP _iv_mod_next;
    R0 = 15;
    COMP(R2, R0);
    IF NE JUMP _iv_mod_duplicate;
    R0 = LSHIFT R1 BY 1;
    R1 = R1 + R0;
    R1 = LSHIFT R1 BY -1; // strum's transport-unit conversion
_iv_mod_duplicate:
    R2 = LSHIFT R2 BY 2;
    R0 = _iv_mod_controls;
    R2 = R2 + R0;
    I0 = R2;
    DM(0, I0) = R1;
_iv_mod_next:
    R15 = PASS R15;
    IF NE JUMP _iv_mod_expanded_next;
    R0 = 20;
    R11 = R11 + R0;
    R10 = R10 + 1;
    R0 = 6;
    COMP(R10, R0);
    IF LT JUMP _iv_mod_lane;
    R0 = _iv_mod_controls;
    RTS;


// Read the exact native selectors from the same completed frame as their
// LFO values. Older frames carry no stamp and retain the Sound-side route
// fallback. A stamped zero deliberately selects the legacy mirror layout.
_iv_mod_frame_routes:
    R0 = 112; // halfword 113 = mirror 29, above carrier 28 in the same word
    R0 = R0 + R12;
    R0 = LSHIFT R0 BY 1;
    R1 = _iv_mod_frame;
    R0 = R0 + R1;
    I2 = R0;
    R0 = DM(0, I2);
    R1 = FEXT R0 BY 18:14;
    R2 = 0x3280; // 0xca00 >> 2
    COMP(R1, R2);
    IF NE RTS;
    R0 = FEXT R0 BY 16:2;
    R1 = DM(1, I2); // halfword 114 = mirror 30
    R0 = LSHIFT R0 BY 16;
    R1 = FEXT R1 BY 0:16;
    R15 = R0 OR R1;
    R1 = 0x20820; // bit 5 in each of the three packed selector IDs
    R0 = R15 AND R1;
    R0 = PASS R0;
    IF EQ RTS;
    // Tokens 40..45 denote the old six SRC slots. Resolve them against
    // the effective family and legacy Fold bank before combining duplicates.
    I0 = R4;
    R0 = DM(1, I0);
    R1 = 1;
    R2 = R0 - 1;
    COMP(R0, R1);
    R0 = 0;
    IF GT R0 = R2;
    R0 = LSHIFT R0 BY 3;
    R1 = _iv_mod_legacy_ids;
    R0 = R0 + R1;
    I2 = R0;
    R11 = DM(0, I2);
    R14 = DM(1, I2);
    R0 = DM(1, I0);
    R1 = 2;
    COMP(R0, R1);
    IF LT JUMP _iv_mod_resolve_ids;
    R0 = DM(29, I0);
    R0 = FEXT R0 BY 15:1;
    R0 = PASS R0;
    R1 = 0xa248; // BIA1, BIA2, BIA3
    IF NE R14 = R1;
_iv_mod_resolve_ids:
    R8 = PASS R15;
    R15 = 0;
    R9 = 0;
_iv_mod_resolve_id:
    R0 = FEXT R8 BY 0:6;
    R1 = 40;
    COMP(R0, R1);
    IF LT JUMP _iv_mod_resolved_id;
    R2 = 45;
    COMP(R0, R2);
    IF GT JUMP _iv_mod_resolved_id;
    R0 = R0 - R1;
    R2 = 3;
    R3 = PASS R11;
    COMP(R0, R2);
    IF GE JUMP _iv_mod_resolve_high;
    JUMP _iv_mod_legacy_id;
_iv_mod_resolve_high:
    R0 = R0 - R2;
    R3 = PASS R14;
_iv_mod_legacy_id:
    R1 = -6;
    R0 = R0 * R1 (SSI);
    R0 = LSHIFT R3 BY R0;
    R0 = FEXT R0 BY 0:6;
_iv_mod_resolved_id:
    R0 = LSHIFT R0 BY R9;
    R15 = R15 OR R0;
    R8 = LSHIFT R8 BY -6;
    R1 = 6;
    R9 = R9 + R1;
    R0 = 18;
    COMP(R9, R0);
    IF LT JUMP _iv_mod_resolve_id;
    RTS;

_iv_mod_legacy_bias:
    R5 = 3;
    R5 = R10 - R5;
    JUMP _iv_mod_fold_bias;

_iv_mod_expanded:
    R10 = 0;
_iv_mod_expanded_lane:
    R0 = LSHIFT R10 BY 2;
    R1 = _iv_mod_delta;
    R0 = R0 + R1;
    I0 = R0;
    R8 = DM(0, I0);
    R8 = PASS R8;
    IF EQ JUMP _iv_mod_expanded_next;
    R1 = 6;
    R0 = R10 * R1 (SSI);
    R0 = -R0;
    R14 = LSHIFT R15 BY R0;
    R14 = FEXT R14 BY 0:6;
    R0 = 36;
    COMP(R14, R0);
    IF GT JUMP _iv_mod_expanded_next;
    R14 = PASS R14;
    IF EQ JUMP _iv_mod_expanded_next;
    // Combine repeated destinations before applying parameter bounds.
    R3 = R10 + 1;
_iv_mod_expanded_sum:
    R0 = 3;
    COMP(R3, R0);
    IF GE JUMP _iv_mod_expanded_target;
    R1 = 6;
    R0 = R3 * R1 (SSI);
    R0 = -R0;
    R0 = LSHIFT R15 BY R0;
    R0 = FEXT R0 BY 0:6;
    COMP(R0, R14);
    IF NE JUMP _iv_mod_expanded_sum_next;
    R0 = LSHIFT R3 BY 2;
    R1 = _iv_mod_delta;
    R0 = R0 + R1;
    I0 = R0;
    R0 = DM(0, I0);
    R8 = R8 + R0;
    R0 = 0;
    DM(0, I0) = R0;
_iv_mod_expanded_sum_next:
    R3 = R3 + 1;
    JUMP _iv_mod_expanded_sum;
_iv_mod_expanded_target:
    R8 = PASS R8;
    IF EQ JUMP _iv_mod_expanded_next;
    R0 = LSHIFT R14 BY 2;
    R1 = _iv_mod_catalog;
    R0 = R0 + R1;
    I0 = R0;
    R0 = DM(0, I0);
    I0 = _iv_mod_controls;
    R2 = DM(1, I0); // family may have changed in this trig's lock overlay
    R1 = FEXT R0 BY 11:5;
    R3 = 1;
    R3 = LSHIFT R3 BY R2;
    R1 = R1 AND R3;
    R1 = PASS R1;
    IF EQ JUMP _iv_mod_expanded_next;
    R4 = FEXT R0 BY 0:5;
    R5 = FEXT R0 BY 5:1;
    R5 = LSHIFT R5 BY 4;
    R6 = FEXT R0 BY 27:3;
    R7 = FEXT R0 BY 16:11;
    R13 = FEXT R0 BY 6:5;
    R13 = R13 - 1;
    // Sync timbre and pulse widths require their respective extensions.
    R1 = FEXT R0 BY 30:2;
    R3 = 4;
    COMP(R2, R3);
    IF NE JUMP _iv_mod_expanded_limits;
    R3 = DM(16, I0);
    R3 = FEXT R3 BY 24:2;
    R3 = R3 AND R1;
    COMP(R3, R1);
    IF NE JUMP _iv_mod_expanded_next;
_iv_mod_expanded_limits:
    R0 = 13;
    COMP(R14, R0);
    IF NE JUMP _iv_mod_expanded_swing;
    R0 = DM(22, I0);
    R0 = LSHIFT R0 BY -16;
    R0 = PASS R0;
    R1 = 7;
    IF NE R7 = R1;
    JUMP _iv_mod_apply;
_iv_mod_expanded_swing:
    R0 = 6;
    COMP(R14, R0);
    IF NE JUMP _iv_mod_expanded_bias;
    R0 = DM(13, I0);
    R1 = 1;
    COMP(R0, R1);
    IF EQ JUMP _iv_mod_expanded_next;
    JUMP _iv_mod_apply;
_iv_mod_expanded_bias:
    R0 = 8;
    COMP(R14, R0);
    IF LT JUMP _iv_mod_apply;
    R1 = 10;
    COMP(R14, R1);
    IF GT JUMP _iv_mod_apply;
    R5 = R14 - R0;
    JUMP _iv_mod_fold_bias;
_iv_mod_expanded_next:
    R10 = R10 + 1;
    R0 = 3;
    COMP(R10, R0);
    IF LT JUMP _iv_mod_expanded_lane;
    R0 = _iv_mod_controls;
    RTS;

_iv_mod_fold_bias:
    // Signed five-bit fields occupy CPSB word 29 below the WT FM ratio.
    R2 = 5;
    R5 = R5 * R2 (SSI);
    I0 = _iv_mod_controls;
    R12 = DM(29, I0);
    R0 = -R5;
    R1 = LSHIFT R12 BY R0;
    R1 = LSHIFT R1 BY 27;
    R1 = ASHIFT R1 BY -27;
    F8 = FLOAT R8;
    F2 = 0.0018310546875; // signed span 30 at the native 1/16384 scale
    F8 = F8 * F2;
    R8 = TRUNC F8;
    R1 = R1 + R8;
    R2 = -15;
    R1 = MAX(R1, R2);
    R2 = 15;
    R1 = MIN(R1, R2);
    R2 = 31;
    R1 = R1 AND R2;
    R2 = LSHIFT R2 BY R5;
    R2 = NOT R2;
    R12 = R12 AND R2;
    R1 = LSHIFT R1 BY R5;
    R12 = R12 OR R1;
    DM(29, I0) = R12;
    JUMP _iv_mod_next;

// External note scheduling only. Apply the lane mask after lock and MOD
// overlays, while preserving the Sound's blend when both lanes are active.
.GLOBAL _iv_shared_keyboard;
.EXTERN _iv_lock_shared_lanes;
_iv_shared_keyboard:
    I0 = R0;
    R1 = DM(0, I0);
    R1 = FEXT R1 BY 14:1;
    R1 = PASS R1;
    IF EQ RTS;
    I1 = _iv_shared_controls;
    LCNTR = 32, DO _iv_shared_copy UNTIL LCE;
    R1 = DM(I0, M6);
_iv_shared_copy:
    DM(I1, M6) = R1;
    I0 = _iv_shared_controls;
    R1 = DM(0, I0);
    R3 = FEXT R1 BY 11:3;
    R2 = DM(_iv_lock_shared_lanes);
    R2 = PASS R2;
    IF EQ JUMP _iv_shared_base_lanes;
    R3 = BSET R2 BY 2;
_iv_shared_base_lanes:
    R1 = BCLR R1 BY 11;
    R1 = BCLR R1 BY 12;
    R1 = BCLR R1 BY 14;
    DM(0, I0) = R1;
    R1 = 127;
    R2 = 6;
    COMP(R3, R2);
    IF EQ JUMP _iv_shared_mix;
    R1 = 0;
    R2 = 7;
    COMP(R3, R2);
    IF NE JUMP _iv_shared_mix;
    R1 = DM(6, I0);
_iv_shared_mix:
    DM(6, I0) = R1;
    R3 = R1;
    R1 = 0;
    DM(15, I0) = R1;
    R2 = 0xffff0000;
    R1 = DM(20, I0);
    R1 = R1 AND R2;
    DM(20, I0) = R1;
    R1 = DM(21, I0);
    R1 = R1 AND R2;
    R1 = R1 OR R3;
    DM(21, I0) = R1;
    R0 = _iv_shared_controls;
    RTS;

// Restore only normalized base-control fields in a successful CPSB detail
// fragment. UI ACK/pending feedback must describe the accepted base revision,
// not constantly moving LFO samples. Voice identity and fast telemetry stay real.
// R4=base controls, R8=process input. No borrowed pointer survives this call.
.GLOBAL _iv_mod_status;
_iv_mod_status:
    I0 = R8;
    R0 = DM(9, I0);
    R1 = _iv_shared_controls;
    COMP(R0, R1);
    IF EQ JUMP _iv_mod_status_scratch;
    R1 = _iv_mod_controls;
    COMP(R0, R1);
    IF EQ JUMP _iv_mod_status_scratch;
    R1 = _iv_lock_controls;
    COMP(R0, R1);
    IF NE RTS;
_iv_mod_status_scratch:
    R0 = DM(0, I0);
    R1 = 5;
    COMP(R0, R1);
    IF LT RTS;
    R0 = DM(22, I0);
    I1 = R0;
    R0 = DM(0, I1);
    R1 = 1;
    COMP(R0, R1);
    IF NE RTS;
    R0 = DM(2, I1);
    R0 = LSHIFT R0 BY -30;
    COMP(R0, R1);
    IF NE RTS;
    R0 = DM(6, I1);
    R1 = DM(11, I0);
    COMP(R0, R1);
    IF NE RTS;
    R0 = DM(5, I1);
    R1 = LSHIFT R0 BY -8;
    R2 = 0x50b;
    COMP(R1, R2);
    IF NE RTS;
    R0 = FEXT R0 BY 0:8;
    R1 = 10;
    COMP(R0, R1);
    IF GT RTS;
    R1 = 6;
    R5 = R0 * R1 (SSI);
    R6 = 6;
    MODIFY(I1, 7) (NW);
_iv_mod_status_word:
    R0 = 32;
    COMP(R5, R0);
    IF GE RTS;
    R0 = 16;
    COMP(R5, R0);
    IF GE JUMP _iv_mod_status_high;
    R0 = R5 + R0;
    R0 = LSHIFT R0 BY 2;
    R0 = R0 + R4;
    I0 = R0;
    R0 = DM(0, I0);
    R0 = FEXT R0 BY 0:16;
    JUMP _iv_mod_status_store;
_iv_mod_status_high:
    R0 = LSHIFT R5 BY 2;
    R0 = R0 + R4;
    I0 = R0;
    R0 = DM(0, I0);
    R0 = LSHIFT R0 BY -16;
_iv_mod_status_store:
    DM(I1, M6) = R0;
    R5 = R5 + 1;
    R6 = R6 - 1;
    IF NE JUMP _iv_mod_status_word;
    RTS;

.SECTION/DM seg_dmda;
.PKBSS _iv_mod_ready, 4;
.PKBSS _iv_mod_routes, 4;
.PKBSS _iv_mod_base, 4;
.PKBSS _iv_mod_delta, 24;
.PKBSS _iv_mod_controls, 128;
.PKBSS _iv_shared_controls, 128;
// Table rows: word,shift,min,max,duplicate (0xffffffff means none).
.VAR _iv_mod_mirrors = 110;
.VAR _iv_mod_mirrors_1 = 111;
.VAR _iv_mod_mirrors_2 = 112;
.VAR _iv_mod_mirrors_3 = 115;
.VAR _iv_mod_mirrors_4 = 116;
.VAR _iv_mod_mirrors_5 = 117;
// Legacy tables contain two three-ID groups per family in slot order.
#define MOD_TRIPLE(a, b, c) ((a) + 64 * (b) + 4096 * (c))
.VAR _iv_mod_legacy_ids[8] = MOD_TRIPLE(1, 2, 3), MOD_TRIPLE(4, 5, 6),
    MOD_TRIPLE(11, 12, 13), MOD_TRIPLE(14, 18, 20),
    MOD_TRIPLE(21, 22, 25), MOD_TRIPLE(26, 27, 30),
    MOD_TRIPLE(32, 2, 3), MOD_TRIPLE(34, 35, 36);

.VAR _iv_mod_pad = 18;
.VAR _iv_mod_pad_1 = 0;
.VAR _iv_mod_pad_2 = 0;
.VAR _iv_mod_pad_3 = 127;
.VAR _iv_mod_pad_4 = 2;
.VAR _iv_mod_pad_5 = 19;
.VAR _iv_mod_pad_6 = 0;
.VAR _iv_mod_pad_7 = 0;
.VAR _iv_mod_pad_8 = 127;
.VAR _iv_mod_pad_9 = 3;
.VAR _iv_mod_pad_10 = 21;
.VAR _iv_mod_pad_11 = 0;
.VAR _iv_mod_pad_12 = 0;
.VAR _iv_mod_pad_13 = 127;
.VAR _iv_mod_pad_14 = 6;
.VAR _iv_mod_pad_15 = 20;
.VAR _iv_mod_pad_16 = 0;
.VAR _iv_mod_pad_17 = 0;
.VAR _iv_mod_pad_18 = 500;
.VAR _iv_mod_pad_19 = 15;
.VAR _iv_mod_pad_20 = 25;
.VAR _iv_mod_pad_21 = 0;
.VAR _iv_mod_pad_22 = 1;
.VAR _iv_mod_pad_23 = 100;
.VAR _iv_mod_pad_24 = 9;
.VAR _iv_mod_pad_25 = 26;
.VAR _iv_mod_pad_26 = 0;
.VAR _iv_mod_pad_27 = 0;
.VAR _iv_mod_pad_28 = 75;
.VAR _iv_mod_pad_29 = 12;
.VAR _iv_mod_wavetable = 17;
.VAR _iv_mod_wavetable_1 = 16;
.VAR _iv_mod_wavetable_2 = 0;
.VAR _iv_mod_wavetable_3 = 700;
.VAR _iv_mod_wavetable_4 = 0xffffffff;
.VAR _iv_mod_wavetable_5 = 18;
.VAR _iv_mod_wavetable_6 = 16;
.VAR _iv_mod_wavetable_7 = 0;
.VAR _iv_mod_wavetable_8 = 100;
.VAR _iv_mod_wavetable_9 = 0xffffffff;
.VAR _iv_mod_wavetable_10 = 19;
.VAR _iv_mod_wavetable_11 = 16;
.VAR _iv_mod_wavetable_12 = 1;
.VAR _iv_mod_wavetable_13 = 1000;
.VAR _iv_mod_wavetable_14 = 0xffffffff;
.VAR _iv_mod_wavetable_15 = 23;
.VAR _iv_mod_wavetable_16 = 16;
.VAR _iv_mod_wavetable_17 = 0;
.VAR _iv_mod_wavetable_18 = 200;
.VAR _iv_mod_wavetable_19 = 0xffffffff;
.VAR _iv_mod_wavetable_20 = 28;
.VAR _iv_mod_wavetable_21 = 16;
.VAR _iv_mod_wavetable_22 = 0;
.VAR _iv_mod_wavetable_23 = 100;
.VAR _iv_mod_wavetable_24 = 0xffffffff;
.VAR _iv_mod_wavetable_25 = 30;
.VAR _iv_mod_wavetable_26 = 16;
.VAR _iv_mod_wavetable_27 = 0;
.VAR _iv_mod_wavetable_28 = 200;
.VAR _iv_mod_wavetable_29 = 0xffffffff;
.VAR _iv_mod_fm = 18;
.VAR _iv_mod_fm_1 = 0;
.VAR _iv_mod_fm_2 = 0;
.VAR _iv_mod_fm_3 = 127;
.VAR _iv_mod_fm_4 = 2;
.VAR _iv_mod_fm_5 = 17;
.VAR _iv_mod_fm_6 = 16;
.VAR _iv_mod_fm_7 = 0;
.VAR _iv_mod_fm_8 = 100;
.VAR _iv_mod_fm_9 = 0xffffffff;
.VAR _iv_mod_fm_10 = 20;
.VAR _iv_mod_fm_11 = 16;
.VAR _iv_mod_fm_12 = 0;
.VAR _iv_mod_fm_13 = 100;
.VAR _iv_mod_fm_14 = 0xffffffff;
.VAR _iv_mod_fm_15 = 25;
.VAR _iv_mod_fm_16 = 16;
.VAR _iv_mod_fm_17 = 0;
.VAR _iv_mod_fm_18 = 200;
.VAR _iv_mod_fm_19 = 0xffffffff;
.VAR _iv_mod_fm_20 = 21;
.VAR _iv_mod_fm_21 = 16;
.VAR _iv_mod_fm_22 = 0;
.VAR _iv_mod_fm_23 = 127;
.VAR _iv_mod_fm_24 = 0xffffffff;
.VAR _iv_mod_fm_25 = 24;
.VAR _iv_mod_fm_26 = 16;
.VAR _iv_mod_fm_27 = 0;
.VAR _iv_mod_fm_28 = 127;
.VAR _iv_mod_fm_29 = 0xffffffff;
// Sync keeps its first three mirrors and substitutes the two widths and tune.
.VAR _iv_mod_sync = 18;
.VAR _iv_mod_sync_1 = 0;
.VAR _iv_mod_sync_2 = 0;
.VAR _iv_mod_sync_3 = 127;
.VAR _iv_mod_sync_4 = 2;
.VAR _iv_mod_sync_5 = 19;
.VAR _iv_mod_sync_6 = 0;
.VAR _iv_mod_sync_7 = 0;
.VAR _iv_mod_sync_8 = 127;
.VAR _iv_mod_sync_9 = 3;
.VAR _iv_mod_sync_10 = 21;
.VAR _iv_mod_sync_11 = 0;
.VAR _iv_mod_sync_12 = 0;
.VAR _iv_mod_sync_13 = 127;
.VAR _iv_mod_sync_14 = 6;
.VAR _iv_mod_sync_15 = 19;
.VAR _iv_mod_sync_16 = 16;
.VAR _iv_mod_sync_17 = 5;
.VAR _iv_mod_sync_18 = 95;
.VAR _iv_mod_sync_19 = 0xffffffff;
.VAR _iv_mod_sync_20 = 20;
.VAR _iv_mod_sync_21 = 16;
.VAR _iv_mod_sync_22 = 5;
.VAR _iv_mod_sync_23 = 95;
.VAR _iv_mod_sync_24 = 0xffffffff;
.VAR _iv_mod_sync_25 = 26;
.VAR _iv_mod_sync_26 = 16;
.VAR _iv_mod_sync_27 = 0;
.VAR _iv_mod_sync_28 = 1536;
.VAR _iv_mod_sync_29 = 0xffffffff;

// Stable DEST IDs, in index order. Packed row:
// control word (5), upper-half flag (1), duplicate scalar plus one (5),
// family mask (5), maximum (11), minimum (3), Sync marker mask (2).
// Bias IDs use the signed path. Their row holds only the family mask.
#define MOD_ROW(family, word, upper, scalar, lo, hi, sync) ((word) + 32 * (upper) + 64 * (scalar) + 2048 * (family) + 65536 * (hi) + 0x08000000 * (lo) + 0x40000000 * (sync))
#define MOD_PAD 3
#define MOD_WT 4
#define MOD_FM 8
#define MOD_SYNC 16
#define MOD_TIMBRE 24
#define MOD_FOLD 28
#define MOD_ALL 31
.VAR _iv_mod_catalog = 0;
.VAR _iv_mod_catalog_color = MOD_ROW(MOD_PAD, 18, 0, 3, 0, 127, 0);
.VAR _iv_mod_catalog_drift = MOD_ROW(MOD_ALL, 19, 0, 4, 0, 127, 0);
.VAR _iv_mod_catalog_mix = MOD_ROW(MOD_ALL, 21, 0, 7, 0, 127, 0);
.VAR _iv_mod_catalog_strum = MOD_ROW(MOD_PAD, 20, 0, 16, 0, 500, 0);
.VAR _iv_mod_catalog_gate = MOD_ROW(MOD_PAD, 25, 0, 10, 1, 100, 0);
.VAR _iv_mod_catalog_swing = MOD_ROW(MOD_PAD, 26, 0, 13, 0, 75, 0);
.VAR _iv_mod_catalog_fold = MOD_ROW(MOD_FOLD, 28, 0, 0, 0, 127, 0);
.VAR _iv_mod_catalog_bias_1 = MOD_ROW(MOD_FOLD, 29, 0, 0, 0, 0, 0);
.VAR _iv_mod_catalog_bias_2 = MOD_ROW(MOD_FOLD, 29, 0, 0, 0, 0, 0);
.VAR _iv_mod_catalog_bias_3 = MOD_ROW(MOD_FOLD, 29, 0, 0, 0, 0, 0);
.VAR _iv_mod_catalog_wt_pos = MOD_ROW(MOD_WT, 17, 1, 0, 0, 700, 0);
.VAR _iv_mod_catalog_wt_scan_depth = MOD_ROW(MOD_WT, 18, 1, 0, 0, 100, 0);
.VAR _iv_mod_catalog_wt_scan_rate = MOD_ROW(MOD_WT, 19, 1, 0, 1, 1000, 0);
.VAR _iv_mod_catalog_wt_env = MOD_ROW(MOD_WT, 23, 1, 0, 0, 200, 0);
.VAR _iv_mod_catalog_wt_attack = MOD_ROW(MOD_WT, 24, 1, 0, 0, 127, 0);
.VAR _iv_mod_catalog_wt_release = MOD_ROW(MOD_WT, 25, 1, 0, 0, 127, 0);
.VAR _iv_mod_catalog_wt_velocity = MOD_ROW(MOD_WT, 26, 1, 0, 0, 200, 0);
.VAR _iv_mod_catalog_wt_fm_depth = MOD_ROW(MOD_WT, 28, 1, 0, 0, 100, 0);
.VAR _iv_mod_catalog_wt_fm_ratio = MOD_ROW(MOD_WT, 29, 1, 0, 0, 15, 0);
.VAR _iv_mod_catalog_wt_fm_env = MOD_ROW(MOD_WT, 30, 1, 0, 0, 200, 0);
.VAR _iv_mod_catalog_fm_depth = MOD_ROW(MOD_FM, 18, 0, 3, 0, 127, 0);
.VAR _iv_mod_catalog_fm_bal = MOD_ROW(MOD_FM, 17, 1, 0, 0, 100, 0);
.VAR _iv_mod_catalog_fm_ratio_a = MOD_ROW(MOD_FM, 18, 1, 0, 0, 15, 0);
.VAR _iv_mod_catalog_fm_ratio_b = MOD_ROW(MOD_FM, 19, 1, 0, 0, 15, 0);
.VAR _iv_mod_catalog_fm_feedback = MOD_ROW(MOD_FM, 20, 1, 0, 0, 100, 0);
.VAR _iv_mod_catalog_timbre_env = MOD_ROW(MOD_TIMBRE, 25, 1, 0, 0, 200, 2);
.VAR _iv_mod_catalog_timbre_attack = MOD_ROW(MOD_TIMBRE, 21, 1, 0, 0, 127, 2);
.VAR _iv_mod_catalog_timbre_decay = MOD_ROW(MOD_TIMBRE, 22, 1, 0, 0, 127, 2);
.VAR _iv_mod_catalog_timbre_sustain = MOD_ROW(MOD_TIMBRE, 23, 1, 0, 0, 100, 2);
.VAR _iv_mod_catalog_timbre_release = MOD_ROW(MOD_TIMBRE, 24, 1, 0, 0, 127, 2);
.VAR _iv_mod_catalog_fm_velocity = MOD_ROW(MOD_FM, 26, 1, 0, 0, 200, 0);
.VAR _iv_mod_catalog_sync_amount = MOD_ROW(MOD_SYNC, 18, 0, 3, 0, 127, 0);
.VAR _iv_mod_catalog_sync_window = MOD_ROW(MOD_SYNC, 17, 1, 0, 0, 127, 2);
.VAR _iv_mod_catalog_sync_source_pw = MOD_ROW(MOD_SYNC, 19, 1, 0, 5, 95, 1);
.VAR _iv_mod_catalog_sync_carrier_pw = MOD_ROW(MOD_SYNC, 20, 1, 0, 5, 95, 1);
.VAR _iv_mod_catalog_sync_carrier_tune = MOD_ROW(MOD_SYNC, 26, 1, 0, 0, 1536, 1);
