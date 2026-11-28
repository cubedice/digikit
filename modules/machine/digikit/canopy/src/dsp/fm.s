// Four-operator phase-modulation engine, 2x internal rate with 31-tap halfband.
// Persistent instance words296..679: eight lane-tagged48-word histories.
// token, route|lane256, phaseA/B/C, timbreEnv/stage, delayedB, smoothedDepth,
// 23 FIR histories, five graph weights, ratioA/B, BAL, feedback, six words
// reserved by FM (reused for mutually exclusive WT PM), and bandwidth taper.
// Words680..711 active source bank;712 family,713 gain,714 transition,715 valid.
// No state is shared between instances. Scratch globals are callback-local;
// the instrument callback ABI is non-reentrant. No borrowed DAG3..7 registers.
.SECTION/PM seg_pmco;
.GLOBAL _fm_prepare;
.GLOBAL _fm_render;
.GLOBAL _fm_finish;
.GLOBAL _fm_output;
.GLOBAL _fm_validate;
.GLOBAL _fm_sine;
.GLOBAL _fm_sine_wrapped;
.EXTERN _wt_atan;
.EXTERN _wt_state;
.EXTERN _cp_envelopes;
.EXTERN _cp_level;
.EXTERN _cp_drift;
.EXTERN _fm_sines;
.EXTERN _fm_ratios;
.EXTERN _fm_halfband;
.EXTERN _cp_amp_native;
.EXTERN _cp_amp_samples;
.EXTERN _cp_amp_end;
.EXTERN _cp_post_output;
// Atomic CPSA upper-bank validation. Return low-word validation copy in I0.
_fm_validate:
    I0 = R4;
    I1 = _fm_low;
    R2 = 16;
_fm_header:
    R0 = DM(I0,M6);
    DM(I1,M6) = R0;
    R2 = R2 - 1;
    IF NE JUMP _fm_header;
    I2 = R4;
    R5 = DM(0,I2);
    R5 = FEXT R5 BY 0:8;
    I2 = _fm_limits;
    R2 = 16;
_fm_validate_loop:
    R0 = DM(I0,M6);
    R1 = LSHIFT R0 BY -16;
    R3 = DM(I2,M6);
    R6 = 4;
    COMP(R2,R6);
    IF GT JUMP _fm_validate_limit;
    R6 = 11;
    COMP(R5,R6);
    R6 = 0;
    IF NE R3 = R6;
_fm_validate_limit:
    COMP(R1,R3);
    IF GT JUMP _fm_invalid;
    R0 = FEXT R0 BY 0:16;
    DM(I1,M6) = R0;
    R2 = R2 - 1;
    IF NE JUMP _fm_validate_loop;
    I0 = _fm_low;
    R0 = 1;
    RTS;
_fm_invalid:
    R0 = 0;
    RTS;

// Source transitions involving FM use128-sample fade-out then128-sample fade-in.
// Only one engine runs. Latest requested destination wins at the zero crossing.
// Existing legacy/WT source transitions retain their original renderer.
_fm_prepare:
    DM(_fm_state) = R4;
    DM(_fm_input) = R8;
    R0 = 0;
    DM(_fm_enabled) = R0;
    DM(_fm_bank) = R0;
    DM(_fm_fade_step) = R0;
    F0 = 1.0;
    DM(_fm_fade_start) = F0;
    I2 = R8;
    R0 = DM(10,I2);
    R1 = 32;
    COMP(R0,R1);
    IF NE RTS;
    R0 = DM(9,I2);
    I1 = R0;
    I0 = R4;
    R0 = DM(715,I0);
    R0 = PASS R0;
    IF EQ JUMP _fm_adopt;
    R0 = DM(714,I0);
    R1 = 1;
    COMP(R0,R1);
    IF NE JUMP _fm_check_request;
    F0 = DM(713,I0);
    F1 = 0.0;
    COMP(F0,F1);
    IF LE JUMP _fm_switch;
    JUMP _fm_fade;
_fm_check_request:
    R0 = DM(1,I1);
    R1 = DM(712,I0);
    COMP(R0,R1);
    IF EQ JUMP _fm_copy;
    R2 = 3;
    COMP(R0,R2);
    IF EQ JUMP _fm_start_fade;
    COMP(R1,R2);
    IF NE JUMP _fm_adopt;
_fm_start_fade:
    R0 = 1;
    DM(714,I0) = R0;
    JUMP _fm_fade;
_fm_switch:
    R0 = 2;
    DM(714,I0) = R0;
    // Invalidate every history on entry. _fm_new clears all 48 words before
    // publishing a reused token, so clearing the payload here duplicates work
    // on the busiest source-handoff callback. Held note ownership remains.
    I2 = I0;
    MODIFY(I2,296) (NW);
    R2 = 8;
    R0 = 0;
_fm_clear_histories:
    DM(I2,M5) = R0;
    // WAVETABLE PM reuses reserved words41..46 with independent ownership.
    DM(41,I2) = R0;
    MODIFY(I2,48) (NW);
    R2 = R2 - 1;
    IF NE JUMP _fm_clear_histories;
    JUMP _fm_copy;
_fm_adopt:
    R0 = 1;
    DM(715,I0) = R0;
    F0 = 1.0;
    DM(713,I0) = F0;
    R0 = 0;
    DM(714,I0) = R0;
_fm_copy:
    R0 = DM(1,I1);
    DM(712,I0) = R0;
    I2 = I0;
    MODIFY(I2,680) (NW);
    LCNTR = 32, DO _fm_copy_bank UNTIL LCE;
    R0 = DM(I1,M6);
_fm_copy_bank:
    DM(I2,M6) = R0;
_fm_fade:
    R4 = DM(714,I0);
    R5 = 1;
    COMP(R4,R5);
    F1 = 0.0;
    F2 = -0.0078125;
    IF EQ R1 = R2;
    R5 = 2;
    COMP(R4,R5);
    F2 = 0.0078125;
    IF EQ R1 = R2;
    DM(_fm_fade_step) = F1;
    F0 = DM(713,I0);
    DM(_fm_fade_start) = F0;
    F2 = 32.0;
    F1 = F1 * F2;
    F0 = F0 + F1;
    F1 = 0.0;
    F0 = MAX(F0,F1);
    F1 = 1.0;
    F0 = MIN(F0,F1);
    DM(713,I0) = F0;
    COMP(F0,F1);
    IF NE JUMP _fm_transition_pending;
    R0 = 0;
    DM(714,I0) = R0;
_fm_transition_pending:
    I1 = I0;
    MODIFY(I1,680) (NW);
    R0 = I1;
    DM(_fm_bank) = R0;
    R0 = DM(712,I0);
    R1 = 3;
    COMP(R0,R1);
    IF NE RTS;
    R0 = 1;
    DM(_fm_enabled) = R0;
    R0 = DM(2,I1);
    F0 = FLOAT R0;
    F1 = 0.007874015748;
    F0 = F0 * F1;
    DM(_fm_depth) = F0;
    MODIFY(I1,16) (NW);
    I2 = _fm_controls;
    R2 = 12;
_fm_unpack:
    R0 = DM(I1,M6);
    R0 = LSHIFT R0 BY -16;
    DM(I2,M6) = R0;
    R2 = R2 - 1;
    IF NE JUMP _fm_unpack;
    I1 = _fm_controls;
    R0 = DM(0,I1);
    R0 = LSHIFT R0 BY 2;
    R1 = PASS R0;
    R0 = LSHIFT R0 BY 2;
    R0 = R0 + R1;
    R1 = _fm_graphs;
    R0 = R0 + R1;
    DM(_fm_graph) = R0;
    R0 = DM(2,I1);
    R0 = LSHIFT R0 BY 2;
    R1 = _fm_ratios;
    R0 = R0 + R1;
    I2 = R0;
    R0 = DM(0,I2);
    DM(_fm_ratio_a) = R0;
    R0 = DM(3,I1);
    R0 = LSHIFT R0 BY 2;
    R1 = _fm_ratios;
    R0 = R0 + R1;
    I2 = R0;
    R0 = DM(0,I2);
    DM(_fm_ratio_b) = R0;
    R0 = DM(1,I1);
    F0 = FLOAT R0;
    F1 = 0.01;
    F0 = F0 * F1;
    DM(_fm_balance) = F0;
    R0 = DM(4,I1);
    F0 = FLOAT R0;
    F1 = 0.0025;
    F0 = F0 * F1;
    DM(_fm_feedback) = F0;
    R0 = DM(7,I1);
    F0 = FLOAT R0;
    F1 = 0.01;
    F0 = F0 * F1;
    DM(_fm_sustain) = F0;
    R0 = DM(9,I1);
    R1 = 100;
    R0 = R0 - R1;
    F0 = FLOAT R0;
    F1 = 0.01;
    F0 = F0 * F1;
    DM(_fm_env_amount) = F0;
    R0 = DM(10,I1);
    R1 = 100;
    R0 = R0 - R1;
    F0 = FLOAT R0;
    F1 = 0.01;
    F0 = F0 * F1;
    DM(_fm_vel_amount) = F0;
    R0 = DM(11,I1);
    R1 = 100;
    R0 = R0 - R1;
    F0 = FLOAT R0;
    F1 = 0.01;
    F0 = F0 * F1;
    DM(_fm_wheel_amount) = F0;
    R0 = DM(5,I1);
    R0 = LSHIFT R0 BY 3;
    R1 = _cp_envelopes;
    R0 = R0 + R1;
    I2 = R0;
    F0 = DM(0,I2);
    DM(_fm_attack) = F0;
    R0 = DM(6,I1);
    R0 = LSHIFT R0 BY 3;
    R1 = _cp_envelopes;
    R0 = R0 + R1;
    I2 = R0;
    F0 = DM(0,I2);
    F0 = -F0;
    DM(_fm_decay) = F0;
    R0 = DM(8,I1);
    R0 = LSHIFT R0 BY 3;
    R1 = _cp_envelopes;
    R0 = R0 + R1;
    I2 = R0;
    F0 = DM(1,I2);
    DM(_fm_release) = F0;
    // The pad walk precedes the arp walk. Clear identities here; each sounding
    // foreground pad snapshots its full history immediately before rendering.
    // Never carry callback-local snapshots across instances or quiet blocks.
    I2 = _fm_snapshots_data;
    R0 = 0;
    R2 = 8;
_fm_snapshots:
    DM(0,I2) = R0;
    MODIFY(I2,48) (NW);
    R2 = R2 - 1;
    IF NE JUMP _fm_snapshots;
    RTS;

// R3 active flag is preserved. REPLACE keeps timbre through its tails, then
// invalidates histories before a fresh generation may reuse token1.
_fm_finish:
    R0 = DM(_fm_state);
    I0 = R0;
    R0 = DM(263,I0);
    R0 = PASS R0;
    IF EQ RTS;
    R0 = DM(136,I0);
    R0 = PASS R0;
    IF NE RTS;
    R2 = 6;
_fm_finish_slots:
    R0 = DM(0,I0);
    R0 = PASS R0;
    IF NE RTS;
    MODIFY(I0,8) (NW);
    R2 = R2 - 1;
    IF NE JUMP _fm_finish_slots;
    R0 = DM(_fm_state);
    I0 = R0;
    MODIFY(I0,296) (NW);
    R0 = 0;
    R2 = 8;
_fm_finish_tokens:
    DM(0,I0) = R0;
    DM(41,I0) = R0;
    MODIFY(I0,48) (NW);
    R2 = R2 - 1;
    IF NE JUMP _fm_finish_tokens;
    RTS;
_fm_output:
    R0 = DM(_fm_input);
    I0 = R0;
    R0 = DM(5,I0);
    I0 = R0;
    F1 = DM(_fm_fade_start);
    F2 = DM(_fm_fade_step);
    // A fade that stands at one multiplies every sample by one: the words stay as they are.
    R0 = 0x3f800000;
    COMP(R1, R0);
    IF NE JUMP _fm_output_fade;
    R0 = PASS R2;
    IF EQ RTS;
_fm_output_fade:
    R4 = 32;
    R0 = DM(_cp_post_output);
    R0 = PASS R0;
    IF NE JUMP _fm_post_output;
_fm_output_loop:
    F1 = F1 + F2;
    F0 = DM(I0,M5);
    F0 = F0 * F1;
    DM(I0,M6) = F0;
    R4 = R4 - 1;
    IF NE JUMP _fm_output_loop;
    RTS;
_fm_post_output:
    I1 = R0;
_fm_post_output_loop:
    F1 = F1 + F2, F0 = DM(I0,M5);
    F0 = F0 * F1, F5 = DM(I1,M5);
    F5 = F5 * F1, DM(I0,M6) = F0;
    DM(I1,M6) = F5;
    R4 = R4 - 1;
    IF NE JUMP _fm_post_output_loop;
    RTS;

// Bulk slot renderer saves its caller once; no per-sample register spill.
_fm_render:
    DM(_fm_r0) = R0;
    DM(_fm_r1) = R1;
    DM(_fm_r2) = R2;
    DM(_fm_r3) = R3;
    DM(_fm_r4) = R4;
    DM(_fm_r5) = R5;
    DM(_fm_r6) = R6;
    DM(_fm_r7) = R7;
    DM(_fm_r8) = R8;
    DM(_fm_r9) = R9;
    DM(_fm_r10) = R10;
    DM(_fm_r11) = R11;
    DM(_fm_r12) = R12;
    DM(_fm_r13) = R13;
    DM(_fm_r14) = R14;
    DM(_fm_r15) = R15;
    R0 = I0;
    DM(_fm_i0) = R0;
    R0 = I1;
    DM(_fm_i1) = R0;
    R0 = I2;
    DM(_fm_i2) = R0;
    R0 = I4;
    DM(_fm_i4) = R0;
    R0 = L4;
    DM(_fm_l4) = R0;
    R0 = M4;
    DM(_fm_m4) = R0;
    R0 = 0;
    L4 = R0;
    R0 = DM(0,I0);
    DM(_fm_token) = R0;
    R0 = DM(1,I0);
    DM(_fm_gate) = R0;
    R1 = 4;
    R0 = R0 AND R1;
    R0 = LSHIFT R0 BY 6;
    R1 = DM(_fm_state);
    R2 = 544;
    R1 = R1 + R2;
    R2 = I0;
    COMP(R1,R2);
    R1 = 256;
    IF EQ R0 = R1;
    DM(_fm_lane) = R0;
    R0 = DM(_fm_state);
    I1 = R0;
    MODIFY(I1,296) (NW);
    R2 = 8;
    R3 = 0;
    R8 = DM(_fm_token);
_fm_find:
    R0 = DM(0,I1);
    COMP(R0,R8);
    IF NE JUMP _fm_find_empty;
    R0 = DM(1,I1);
    R1 = 256;
    R0 = R0 AND R1;
    R1 = DM(_fm_lane);
    COMP(R0,R1);
    IF EQ JUMP _fm_found;
    R0 = DM(0,I1);
_fm_find_empty:
    R0 = PASS R0;
    IF EQ R3 = I1;
    MODIFY(I1,48) (NW);
    R2 = R2 - 1;
    IF NE JUMP _fm_find;
    R3 = PASS R3;
    IF NE JUMP _fm_new;
    R0 = DM(_fm_state);
    I1 = R0;
    MODIFY(I1,296) (NW);
    R2 = 8;
_fm_stale:
    R9 = DM(0,I1);
    R7 = DM(1,I1);
    R0 = 256;
    R7 = R7 AND R0;
    R0 = DM(_fm_state);
    I2 = R0;
    R10 = 6;
_fm_live:
    R0 = DM(0,I2);
    COMP(R0,R9);
    IF NE JUMP _fm_live_next;
    R0 = DM(1,I2);
    R1 = 4;
    R0 = R0 AND R1;
    R0 = LSHIFT R0 BY 6;
    COMP(R0,R7);
    IF EQ JUMP _fm_record_next;
_fm_live_next:
    MODIFY(I2,8) (NW);
    R10 = R10 - 1;
    IF NE JUMP _fm_live;
    R0 = DM(_fm_state);
    I2 = R0;
    R0 = DM(136,I2);
    COMP(R0,R9);
    IF NE JUMP _fm_reclaim;
    R0 = 256;
    COMP(R7,R0);
    IF NE JUMP _fm_reclaim;
_fm_record_next:
    MODIFY(I1,48) (NW);
    R2 = R2 - 1;
    IF NE JUMP _fm_stale;
_fm_reclaim:
    R3 = I1;
_fm_new:
    I1 = R3;
    I2 = I1;
    R0 = 0;
    R2 = 12;
_fm_new_clear:
    DM(I2,M6) = R0;
    DM(I2,M6) = R0;
    DM(I2,M6) = R0;
    DM(I2,M6) = R0;
    R2 = R2 - 1;
    IF NE JUMP _fm_new_clear;
    DM(0,I1) = R8;
    R0 = 0xbf800000; // first render adopts its own key scale without a ramp
    DM(47,I1) = R0;
    R0 = DM(_fm_lane);
    R1 = 32;
    R0 = R0 OR R1;
    DM(1,I1) = R0;
    // Pad tokens and arp serials are independent namespaces. Only pad owners
    // use the MIDI owner map. Active arp gets its route from its parent below;
    // an old arp tail newly entering FM has no recoverable MIDI route.
    R0 = DM(_fm_lane);
    R0 = PASS R0;
    IF NE JUMP _fm_new_phase;
    R0 = DM(_fm_state);
    I2 = R0;
    MODIFY(I2,73) (NW);
    R2 = 10;
_fm_route:
    R0 = DM(0,I2);
    COMP(R0,R8);
    IF EQ JUMP _fm_route_found;
    MODIFY(I2,2) (NW);
    R2 = R2 - 1;
    IF NE JUMP _fm_route;
    JUMP _fm_new_phase;
_fm_route_found:
    R0 = DM(1,I2);
    R0 = FEXT R0 BY 0:6;
    R1 = DM(_fm_lane);
    R0 = R0 OR R1;
    DM(1,I1) = R0;
_fm_new_phase:
    F0 = DM(_fm_r2);
    F1 = DM(_fm_r3);
    CALL _wt_atan;
    DM(4,I1) = F0;
    F1 = DM(_fm_ratio_a);
    F1 = F0 * F1;
    DM(2,I1) = F1;
    F1 = DM(_fm_ratio_b);
    F1 = F0 * F1;
    DM(3,I1) = F1;
    R0 = DM(_fm_graph);
    I2 = R0;
    R0 = DM(0,I2);
    DM(32,I1) = R0;
    R0 = DM(1,I2);
    DM(33,I1) = R0;
    R0 = DM(2,I2);
    DM(34,I1) = R0;
    R0 = DM(3,I2);
    DM(35,I1) = R0;
    R0 = DM(4,I2);
    DM(36,I1) = R0;
    R0 = DM(_fm_ratio_a);
    DM(37,I1) = R0;
    R0 = DM(_fm_ratio_b);
    DM(38,I1) = R0;
    R0 = DM(_fm_balance);
    DM(39,I1) = R0;
    R0 = DM(_fm_feedback);
    DM(40,I1) = R0;
    // Only the active same-pitch arp inherits its parent's pre-block history.
    // Old shared arp tails keep their own captured carrier phase on FM entry.
    R0 = DM(_fm_i0);
    R1 = DM(_fm_state);
    R2 = 544;
    R1 = R1 + R2;
    COMP(R0,R1);
    IF NE JUMP _fm_found;
    R0 = DM(_fm_state);
    I2 = R0;
    R9 = DM(155,I2);
    R3 = 0;
    DM(_fm_parent_aligned) = R3;
    R2 = 4;
_fm_parent_pitch:
    R0 = DM(0,I2);
    COMP(R0,R9);
    IF EQ JUMP _fm_parent_pitch_found;
    MODIFY(I2,8) (NW);
    R2 = R2 - 1;
    IF NE JUMP _fm_parent_pitch;
    JUMP _fm_found;
_fm_parent_pitch_found:
    // Compare base coefficients on both sides; saved F4/F5 already include
    // this child's drift. Full FIR/feedback history requires matching drift
    // parity too, unless drift is zero. Carrier onset alignment is independent.
    R0 = DM(_fm_i0);
    I0 = R0;
    R0 = DM(4,I2);
    R1 = DM(4,I0);
    COMP(R0,R1);
    IF NE JUMP _fm_parent_snapshot;
    R0 = DM(5,I2);
    R1 = DM(5,I0);
    COMP(R0,R1);
    IF NE JUMP _fm_parent_snapshot;
    R0 = DM(_cp_drift);
    R1 = 0x7fffffff; // +0.0 and -0.0 are the same instantaneous drift
    R0 = R0 AND R1;
    IF EQ JUMP _fm_parent_same_frequency;
    R0 = DM(0,I2);
    R1 = DM(0,I0);
    R0 = R0 XOR R1;
    R1 = 1;
    R0 = R0 AND R1;
    IF NE JUMP _fm_parent_snapshot;
_fm_parent_same_frequency:
    R0 = 1;
    DM(_fm_parent_aligned) = R0;
_fm_parent_snapshot:
    I2 = _fm_snapshots_data;
    R2 = 8;
_fm_parent:
    R0 = DM(0,I2);
    COMP(R0,R9);
    IF NE JUMP _fm_parent_next;
    R0 = DM(1,I2);
    R1 = 256;
    R1 = R0 AND R1;
    IF NE JUMP _fm_parent_next;
    R1 = 256;
    R0 = R0 OR R1;
    DM(1,I1) = R0;
    R0 = DM(_fm_parent_aligned);
    R0 = PASS R0;
    IF NE JUMP _fm_inherit_aligned;
    // Transposed or opposite-drift arp tones inherit timbre and expression, but
    // retain their own carrier/modulator phase and pitch-specific FIR history.
    R0 = DM(5,I2);
    DM(5,I1) = R0;
    R0 = DM(6,I2);
    DM(6,I1) = R0;
    R0 = DM(8,I2);
    DM(8,I1) = R0;
    R0 = DM(32,I2);
    DM(32,I1) = R0;
    R0 = DM(33,I2);
    DM(33,I1) = R0;
    R0 = DM(34,I2);
    DM(34,I1) = R0;
    R0 = DM(35,I2);
    DM(35,I1) = R0;
    R0 = DM(36,I2);
    DM(36,I1) = R0;
    R0 = DM(37,I2);
    DM(37,I1) = R0;
    R0 = DM(38,I2);
    DM(38,I1) = R0;
    R0 = DM(39,I2);
    DM(39,I1) = R0;
    R0 = DM(40,I2);
    DM(40,I1) = R0;
    JUMP _fm_found;
_fm_inherit_aligned:
    // Preserve child token and lane; copy all signal history from parent.
    R3 = I1;
    MODIFY(I1,2) (NW);
    MODIFY(I2,2) (NW);
    R2 = 46;
_fm_inherit:
    R0 = DM(I2,M6);
    DM(I1,M6) = R0;
    R2 = R2 - 1;
    IF NE JUMP _fm_inherit;
    I1 = R3;
    JUMP _fm_found;
_fm_parent_next:
    MODIFY(I2,48) (NW);
    R2 = R2 - 1;
    IF NE JUMP _fm_parent;
_fm_found:
    R0 = I1;
    DM(_fm_aux) = R0;
    // Only foreground pads can be current arp parents. Tail/arp snapshots
    // would duplicate work and could refer to a released owner.
    R0 = DM(_fm_i0);
    R1 = DM(_fm_state);
    R0 = R0 - R1;
    R1 = 128;
    COMP(R0,R1);
    IF GE JUMP _fm_snapshot_done;
    // Refresh this parent's pre-block history, including newly admitted pads.
    R0 = I1;
    R1 = DM(_fm_state);
    R0 = R0 - R1;
    R1 = 1184;
    R0 = R0 - R1;
    R1 = _fm_snapshots_data;
    R0 = R0 + R1;
    I2 = R0;
    R3 = I1;
    R2 = 12;
_fm_snapshot_owner:
    R0 = DM(I1,M6);
    DM(I2,M6) = R0;
    R0 = DM(I1,M6);
    DM(I2,M6) = R0;
    R0 = DM(I1,M6);
    DM(I2,M6) = R0;
    R0 = DM(I1,M6);
    DM(I2,M6) = R0;
    R2 = R2 - 1;
    IF NE JUMP _fm_snapshot_owner;
    I1 = R3;
_fm_snapshot_done:
    F0 = DM(_fm_r4);
    F1 = DM(_fm_r5);
    CALL _wt_atan;
    F1 = 0.5;
    F0 = F0 * F1;
    DM(_fm_increment) = F0;
    // Conservative upper-register index taper. It also tames feedback before
    // the largest modulator crosses the internal Nyquist. This is not a claim
    // of alias-free arbitrary FM; spectral tests bound representative cases.
    F1 = DM(_fm_ratio_a);
    F2 = DM(_fm_ratio_b);
    F1 = MAX(F1,F2);
    F2 = DM(37,I1);
    F1 = MAX(F1,F2);
    F2 = DM(38,I1);
    F1 = MAX(F1,F2);
    F2 = 1.0;
    F1 = MAX(F1,F2);
    F3 = F1 * F0; // q = largest current/requested operator frequency /96000
    F1 = PASS F3;
    F2 = 0.18;
    F1 = F2 - F1;
    F2 = 8.0;
    F1 = F1 * F2;
    F2 = 0.0;
    F1 = MAX(F1,F2);
    F2 = 1.0;
    F1 = MIN(F1,F2);
    DM(_fm_feedback_scale) = F1; // old high-frequency feedback bound
    // The31-tap2x decimator alone cannot remove high-index serial sidebands.
    // Retain full low-register depth, then impose a common .007/q ceiling.
    // Two reciprocal refinements keep the taper independent of seed precision.
    F2 = RECIPS F3;
    F0 = F3 * F2;
    F7 = 2.0;
    F0 = F7 - F0;
    F2 = F2 * F0;
    F0 = F3 * F2;
    F0 = F7 - F0;
    F2 = F2 * F0;
    F0 = 0.007;
    F2 = F2 * F0;
    F0 = 1.0;
    F2 = MIN(F2,F0);
    F1 = F1 * F2;
    DM(_fm_key_scale) = F1;
    I0 = I1;
    R0 = DM(1,I0);
    R0 = FEXT R0 BY 0:6;
    R1 = 32;
    COMP(R0,R1);
    R1 = 0;
    IF GE JUMP _fm_wheel;
    R0 = LSHIFT R0 BY 2;
    R1 = DM(_fm_state);
    R0 = R0 + R1;
    I2 = R0;
    R1 = DM(264,I2);
_fm_wheel:
    F0 = FLOAT R1;
    F1 = 0.007874015748;
    F0 = F0 * F1;
    F1 = DM(_fm_wheel_amount);
    F0 = F0 * F1;
    F1 = DM(_fm_r6);
    F2 = DM(_fm_vel_amount);
    F1 = F1 * F2;
    F0 = F0 + F1;
    F1 = DM(_fm_depth);
    F0 = F0 + F1;
    DM(_fm_base_depth) = F0;
    // Keep the OR of the step bit patterns as the steps are stored. Only an
    // exact positive zero in every lane selects the stationary coefficient row.
    I2 = _fm_step32;
    R3 = 0;
    F2 = 0.003900835401;
    R0 = DM(_fm_graph);
    I1 = R0;
    F0 = DM(0,I1);
    F1 = DM(32,I0);
    F0 = F0 - F1;
    F0 = F0 * F2;
    R3 = R3 OR R0, DM(I2,M6) = F0;
    F0 = DM(1,I1);
    F1 = DM(33,I0);
    F0 = F0 - F1;
    F0 = F0 * F2;
    R3 = R3 OR R0, DM(I2,M6) = F0;
    F0 = DM(2,I1);
    F1 = DM(34,I0);
    F0 = F0 - F1;
    F0 = F0 * F2;
    R3 = R3 OR R0, DM(I2,M6) = F0;
    F0 = DM(3,I1);
    F1 = DM(35,I0);
    F0 = F0 - F1;
    F0 = F0 * F2;
    R3 = R3 OR R0, DM(I2,M6) = F0;
    F0 = DM(4,I1);
    F1 = DM(36,I0);
    F0 = F0 - F1;
    F0 = F0 * F2;
    R3 = R3 OR R0, DM(I2,M6) = F0;
    F0 = DM(_fm_ratio_a);
    F1 = DM(37,I0);
    F0 = F0 - F1;
    F0 = F0 * F2;
    R3 = R3 OR R0, DM(I2,M6) = F0;
    F0 = DM(_fm_ratio_b);
    F1 = DM(38,I0);
    F0 = F0 - F1;
    F0 = F0 * F2;
    R3 = R3 OR R0, DM(I2,M6) = F0;
    F0 = DM(_fm_balance);
    F1 = DM(39,I0);
    F0 = F0 - F1;
    F0 = F0 * F2;
    R3 = R3 OR R0, DM(I2,M6) = F0;
    F0 = DM(_fm_feedback);
    F1 = DM(40,I0);
    F0 = F0 - F1;
    F0 = F0 * F2;
    R3 = R3 OR R0, DM(I2,M6) = F0;
    DM(_fm_coeff_motion) = R3;
    // Smooth live pitch/ratio bandwidth changes across this32-sample block.
    // The stored endpoint is owner-local and copied only for aligned arp tones.
    F0 = DM(_fm_key_scale);
    F3 = DM(47,I0);
    F1 = 0.0;
    COMP(F3,F1);
    IF LT R3 = R0;
    F1 = F0 - F3;
    F2 = 0.03125;
    F1 = F1 * F2;
    DM(_fm_key_step) = F1;
    DM(47,I0) = F0;
    F12 = DM(_fm_feedback_scale);
    R0 = DM(_fm_gate);
    R1 = 3;
    R0 = R0 AND R1;
    R1 = 1;
    COMP(R0,R1);
    R0 = 0;
    IF EQ R0 = R1;
    DM(_fm_held) = R0;
    F4 = DM(_fm_r7);
    F0 = DM(_fm_r6);
    F1 = DM(_cp_level);
    F0 = F0 * F1;
    DM(_fm_gain) = F0;
    // Halfband history runs in a block buffer of (odd, even) pairs: I4 points
    // at the current pair, older samples at negative offsets. The record keeps
    // its layout; it is read here and written back once per block.
    I4 = _fm_hist;
    MODIFY(I4,30) (NW);
    R0 = DM(9,I0);
    DM(-1,I4) = R0;
    R0 = DM(10,I0);
    DM(-3,I4) = R0;
    R0 = DM(11,I0);
    DM(-5,I4) = R0;
    R0 = DM(12,I0);
    DM(-7,I4) = R0;
    R0 = DM(13,I0);
    DM(-9,I4) = R0;
    R0 = DM(14,I0);
    DM(-11,I4) = R0;
    R0 = DM(15,I0);
    DM(-13,I4) = R0;
    R0 = DM(16,I0);
    DM(-15,I4) = R0;
    R0 = DM(17,I0);
    DM(-17,I4) = R0;
    R0 = DM(18,I0);
    DM(-19,I4) = R0;
    R0 = DM(19,I0);
    DM(-21,I4) = R0;
    R0 = DM(20,I0);
    DM(-23,I4) = R0;
    R0 = DM(21,I0);
    DM(-25,I4) = R0;
    R0 = DM(22,I0);
    DM(-27,I4) = R0;
    R0 = DM(23,I0);
    DM(-29,I4) = R0;
    R0 = DM(24,I0);
    DM(-2,I4) = R0;
    R0 = DM(25,I0);
    DM(-4,I4) = R0;
    R0 = DM(26,I0);
    DM(-6,I4) = R0;
    R0 = DM(27,I0);
    DM(-8,I4) = R0;
    R0 = DM(28,I0);
    DM(-10,I4) = R0;
    R0 = DM(29,I0);
    DM(-12,I4) = R0;
    R0 = DM(30,I0);
    DM(-14,I4) = R0;
    R0 = DM(31,I0);
    DM(-16,I4) = R0;
    // FM renders a block at a time: the per-sample operations of the former
    // sample body run in passes over 12-word control records in _fm_ctl
    // (stride M4 = 12): 0 modulation scale, 1 amplitude, 2 timbre envelope,
    // 3..11 the graph/ratio ramps (record words 32..40 after the sample's
    // step). Every float operation keeps its operand order, so the output is
    // bit-identical; only the schedule and the call overhead change.
    M4 = 12;
    // Pass E: timbre envelope. The stage changes at most twice in a block, so
    // release and sustain blocks run without per-sample branches.
    I1 = _fm_ctl;
    MODIFY(I1,2) (NW); // envelope word at offset 0
    F8 = DM(5,I0);
    R0 = DM(_fm_held);
    R0 = PASS R0;
    IF EQ JUMP _fm_env_release;
    R0 = DM(6,I0);
    R0 = PASS R0;
    IF EQ JUMP _fm_env_attack;
    R1 = 1;
    COMP(R0,R1);
    IF EQ JUMP _fm_env_decay;
    F8 = DM(_fm_sustain);
    LCNTR = 8, DO _fm_env_sustain_last UNTIL LCE;
    DM(I1,M4) = F8;
    DM(I1,M4) = F8;
    DM(I1,M4) = F8;
_fm_env_sustain_last:
    DM(I1,M4) = F8;
    JUMP _fm_env_done;
_fm_env_release:
    F9 = DM(_fm_release);
    F11 = 0.0;
    LCNTR = 16, DO _fm_env_release_last UNTIL LCE;
    F8 = F8 + F9;
    F8 = MAX(F8,F11);
    DM(I1,M4) = F8;
    F8 = F8 + F9;
    F8 = MAX(F8,F11);
_fm_env_release_last:
    DM(I1,M4) = F8;
    R0 = 3;
    DM(6,I0) = R0;
    JUMP _fm_env_done;
_fm_env_attack:
    R13 = 32;
    F9 = DM(_fm_attack);
    F11 = 1.0;
_fm_env_attack_sample:
    F8 = F8 + F9;
    COMP(F8,F11);
    IF LT JUMP _fm_env_attack_keep;
    F8 = PASS F11;
    R0 = 1;
    DM(6,I0) = R0;
    DM(I1,M4) = F8;
    R13 = R13 - 1;
    IF EQ JUMP _fm_env_done;
    JUMP _fm_env_decay_from;
_fm_env_attack_keep:
    DM(I1,M4) = F8;
    R13 = R13 - 1;
    IF NE JUMP _fm_env_attack_sample;
    JUMP _fm_env_done;
_fm_env_decay:
    R13 = 32;
_fm_env_decay_from:
    F9 = DM(_fm_decay);
    F11 = DM(_fm_sustain);
_fm_env_decay_sample:
    F8 = F8 + F9;
    COMP(F8,F11);
    IF GT JUMP _fm_env_decay_keep;
    F8 = PASS F11;
    R0 = 2;
    DM(6,I0) = R0;
    DM(I1,M4) = F8;
    R13 = R13 - 1;
    IF EQ JUMP _fm_env_done;
_fm_env_hold_rest:
    // Sustain reached inside the block: the remaining samples hold it.
    DM(I1,M4) = F8;
    R13 = R13 - 1;
    IF NE JUMP _fm_env_hold_rest;
    JUMP _fm_env_done;
_fm_env_decay_keep:
    DM(I1,M4) = F8;
    R13 = R13 - 1;
    IF NE JUMP _fm_env_decay_sample;
_fm_env_done:
    DM(5,I0) = F8;
    // Pass C: amplitude, key-tracking scale and smoothed depth per sample.
    F5 = DM(_fm_key_step);
    F8 = DM(8,I0);
    F9 = DM(_fm_env_amount);
    F10 = DM(_fm_base_depth);
    F2 = 0.0;
    F7 = 1.0;
    F11 = 0.004158;
    F12 = 0.6366197724; // maximum 4 radians expressed as cycles
    I1 = _fm_ctl;
    // Both the native AMP and the graph reader borrow this DAG.
    R0 = I3;
    DM(_fm_amp_i3) = R0;
    R0 = L3;
    DM(_fm_amp_l3) = R0;
    R0 = 0;
    L3 = R0;
    R0 = DM(_cp_amp_native);
    R0 = PASS R0;
    IF NE JUMP _fm_ctl_native;
    F6 = DM(_fm_r10);
    LCNTR = 32, DO _fm_ctl_last UNTIL LCE;
    F3 = F3 + F5;
    F4 = F4 + F6;
    F4 = MAX(F4,F2);
    F4 = MIN(F4,F7), F0 = DM(2,I1);
    F0 = F0 * F9, DM(1,I1) = F4;
    F0 = F0 + F10;
    F0 = MAX(F0,F2);
    F0 = MIN(F0,F7);
    F0 = F0 - F8;
    F0 = F0 * F11;
    F8 = F0 + F8;
    F0 = F8 * F3;
    F0 = F0 * F12;
_fm_ctl_last:
    DM(I1,M4) = F0;
    JUMP _fm_ctl_done;
_fm_ctl_native:
    I3 = _cp_amp_samples;
    LCNTR = 32, DO _fm_ctl_native_last UNTIL LCE;
    F3 = F3 + F5, F4 = DM(I3,M6);
    F0 = DM(2,I1);
    F0 = F0 * F9, DM(1,I1) = F4;
    F0 = F0 + F10;
    F0 = MAX(F0,F2);
    F0 = MIN(F0,F7);
    F0 = F0 - F8;
    F0 = F0 * F11;
    F8 = F0 + F8;
    F0 = F8 * F3;
    F0 = F0 * F12;
_fm_ctl_native_last:
    DM(I1,M4) = F0;
    F4 = DM(_cp_amp_end);
_fm_ctl_done:
    DM(8,I0) = F8;
    DM(_fm_r7) = F4;
    R0 = M3;
    DM(_fm_saved_m3) = R0;
    R0 = DM(_fm_coeff_motion);
    R0 = PASS R0;
    IF NE JUMP _fm_ramps_moving;
    // Point at the balance word in the voice. All nine values stay fixed.
    R0 = I0;
    I3 = R0;
    MODIFY(I3,39) (NW);
    M3 = 0;
    JUMP _fm_osc_prepare;
_fm_ramps_moving:
    // Each sample has a distinct ramp row. Advance on the last balance read.
    I3 = _fm_ctl;
    MODIFY(I3,10) (NW);
    M3 = 12;
    // Pass R: the nine graph/ratio ramps advance by their per-block steps.
    F0 = DM(32,I0);
    F1 = DM(33,I0);
    F2 = DM(34,I0);
    F3 = DM(35,I0);
    F4 = DM(36,I0);
    F8 = DM(_fm_step32);
    F9 = DM(_fm_step33);
    F10 = DM(_fm_step34);
    F11 = DM(_fm_step35);
    F12 = DM(_fm_step36);
    I1 = _fm_ctl;
    MODIFY(I1,7) (NW); // ramp of word 36 at offset 0
    LCNTR = 32, DO _fm_ramp_a_last UNTIL LCE;
    F0 = F0 + F8;
    F1 = F1 + F9, DM(-4,I1) = F0;
    F2 = F2 + F10, DM(-3,I1) = F1;
    F3 = F3 + F11, DM(-2,I1) = F2;
    F4 = F4 + F12, DM(-1,I1) = F3;
_fm_ramp_a_last:
    DM(I1,M4) = F4;
    DM(32,I0) = F0;
    DM(33,I0) = F1;
    DM(34,I0) = F2;
    DM(35,I0) = F3;
    DM(36,I0) = F4;
    F0 = DM(37,I0);
    F1 = DM(38,I0);
    F2 = DM(39,I0);
    F3 = DM(40,I0);
    F8 = DM(_fm_step37);
    F9 = DM(_fm_step38);
    F10 = DM(_fm_step39);
    F11 = DM(_fm_step40);
    I1 = _fm_ctl;
    MODIFY(I1,11) (NW); // ramp of word 40 at offset 0
    LCNTR = 32, DO _fm_ramp_b_last UNTIL LCE;
    F0 = F0 + F8;
    F1 = F1 + F9, DM(-3,I1) = F0;
    F2 = F2 + F10, DM(-2,I1) = F1;
    F3 = F3 + F11, DM(-1,I1) = F2;
_fm_ramp_b_last:
    DM(I1,M4) = F3;
    DM(37,I0) = F0;
    DM(38,I0) = F1;
    DM(39,I0) = F2;
    DM(40,I0) = F3;
_fm_osc_prepare:
    // Pass O: the operator graph, two internal samples per output sample, into
    // the halfband history pairs (odd at offset 0, even at 1). Phases and the
    // delayed B output stay in registers for the block.
    F5 = 2.0;
    F6 = 1024.0;
    F10 = DM(_fm_increment);
    F12 = DM(_fm_feedback_scale);
    F3 = DM(2,I0); // phase A
    F4 = DM(3,I0); // phase B
    F7 = DM(4,I0); // phase X/Y
    F8 = DM(7,I0); // B output
    // The modifier holds the 10-bit sample index in words. Two fixed bases
    // address the adjacent interpolation samples without rebuilding a byte
    // address eight times per frame. Restore the caller's modifier afterward.
    R0 = I0;
    DM(_fm_rec) = R0;
    R14 = M0;
    I0 = _fm_sines;
    I1 = _fm_sines;
    MODIFY(I1,1) (NW);
    I2 = _fm_ctl;
    I4 = _fm_hist;
    MODIFY(I4,30) (NW);
    LCNTR = 32, DO _fm_osc_last UNTIL LCE;
    F9 = DM(I2,M4); // per-sample modulation scale
    F1 = DM(-2,I3); // ratio A
    F13 = F1 * F10, F1 = DM(-1,I3); // ratio A x increment for both samples; ratio B
    F3 = F3 + F13; // phase A
    F15 = F1 * F10; // ratio B x increment for both samples
    F4 = F4 + F15; // phase B
    F7 = F7 + F10, F1 = DM(1,I3); // phase X/Y; feedback
    // B delayed self feedback; one internal sample delay bounds recursion.
    F0 = F8 * F1;
    F0 = F0 * F12;
    F0 = F0 + F4;
    F0 = F0 + F5;
    F0 = F0 * F6;
    R2 = TRUNC F0;
    R1 = FEXT R2 BY 0:10;
    M0 = R1;
    F1 = FLOAT R2;
    F0 = F0 - F1, F1 = DM(M0,I0);
    F2 = DM(M0,I1);
    F2 = F2 - F1;
    F0 = F0 * F2;
    F0 = F0 + F1, F1 = DM(-7,I3); // B->A;
    F0 = F0 * F1, R8 = R0; // F8 = B
    F0 = F0 * F9;
    F0 = F0 + F3;
    F0 = F0 + F5;
    F0 = F0 * F6;
    R2 = TRUNC F0;
    R1 = FEXT R2 BY 0:10;
    M0 = R1;
    F1 = FLOAT R2;
    F0 = F0 - F1, F1 = DM(M0,I0);
    F2 = DM(M0,I1);
    F2 = F2 - F1;
    F0 = F0 * F2;
    F0 = F0 + F1, F1 = DM(-6,I3); // A->X;
    F0 = F0 * F1, F1 = DM(-5,I3); // B->X
    F1 = F1 * F8;
    F0 = F0 + F1;
    F0 = F0 * F9;
    F0 = F0 + F7;
    F0 = F0 + F5;
    F0 = F0 * F6;
    R2 = TRUNC F0;
    R1 = FEXT R2 BY 0:10;
    M0 = R1;
    F1 = FLOAT R2;
    F0 = F0 - F1, F1 = DM(M0,I0);
    F2 = DM(M0,I1);
    F2 = F2 - F1;
    F0 = F0 * F2;
    F11 = F0 + F1, F1 = DM(-3,I3); // normalized X and X->Y
    F0 = F11 * F1, F1 = DM(-4,I3); // B->Y
    F1 = F1 * F8;
    F0 = F0 + F1;
    F0 = F0 * F9;
    F0 = F0 + F7;
    F0 = F0 + F5;
    F0 = F0 * F6;
    R2 = TRUNC F0;
    R1 = FEXT R2 BY 0:10;
    M0 = R1;
    F1 = FLOAT R2;
    F0 = F0 - F1, F1 = DM(M0,I0);
    F2 = DM(M0,I1);
    F2 = F2 - F1;
    F0 = F0 * F2;
    F0 = F0 + F1;
    F0 = F0 - F11, F1 = DM(0,I3); // balance
    F0 = F0 * F1;
    F0 = F0 + F11;
    DM(0,I4) = F0; // odd internal sample
    F3 = F3 + F13; // phase A
    F4 = F4 + F15; // phase B
    F7 = F7 + F10, F1 = DM(1,I3); // phase X/Y; feedback
    // B delayed self feedback; one internal sample delay bounds recursion.
    F0 = F8 * F1;
    F0 = F0 * F12;
    F0 = F0 + F4;
    F0 = F0 + F5;
    F0 = F0 * F6;
    R2 = TRUNC F0;
    R1 = FEXT R2 BY 0:10;
    M0 = R1;
    F1 = FLOAT R2;
    F0 = F0 - F1, F1 = DM(M0,I0);
    F2 = DM(M0,I1);
    F2 = F2 - F1;
    F0 = F0 * F2;
    F0 = F0 + F1, F1 = DM(-7,I3); // B->A;
    F0 = F0 * F1, R8 = R0; // F8 = B
    F0 = F0 * F9;
    F0 = F0 + F3;
    F0 = F0 + F5;
    F0 = F0 * F6;
    R2 = TRUNC F0;
    R1 = FEXT R2 BY 0:10;
    M0 = R1;
    F1 = FLOAT R2;
    F0 = F0 - F1, F1 = DM(M0,I0);
    F2 = DM(M0,I1);
    F2 = F2 - F1;
    F0 = F0 * F2;
    F0 = F0 + F1, F1 = DM(-6,I3); // A->X;
    F0 = F0 * F1, F1 = DM(-5,I3); // B->X
    F1 = F1 * F8;
    F0 = F0 + F1;
    F0 = F0 * F9;
    F0 = F0 + F7;
    F0 = F0 + F5;
    F0 = F0 * F6;
    R2 = TRUNC F0;
    R1 = FEXT R2 BY 0:10;
    M0 = R1;
    F1 = FLOAT R2;
    F0 = F0 - F1, F1 = DM(M0,I0);
    F2 = DM(M0,I1);
    F2 = F2 - F1;
    F0 = F0 * F2;
    F11 = F0 + F1, F1 = DM(-3,I3); // normalized X and X->Y
    F0 = F11 * F1, F1 = DM(-4,I3); // B->Y
    F1 = F1 * F8;
    F0 = F0 + F1;
    F0 = F0 * F9;
    F0 = F0 + F7;
    F0 = F0 + F5;
    F0 = F0 * F6;
    R2 = TRUNC F0;
    R1 = FEXT R2 BY 0:10;
    M0 = R1;
    F1 = FLOAT R2;
    F0 = F0 - F1, F1 = DM(M0,I0);
    F2 = DM(M0,I1);
    F2 = F2 - F1;
    F0 = F0 * F2;
    F0 = F0 + F1;
    F0 = F0 - F11, F1 = DM(I3,M3); // balance, then advance if the ramps are moving
    F0 = F0 * F1;
    F0 = F0 + F11;
    DM(1,I4) = F0; // even internal sample
_fm_osc_last:
    MODIFY(I4,2) (NW);
    M0 = R14;
    R0 = DM(_fm_amp_i3);
    I3 = R0;
    R0 = DM(_fm_amp_l3);
    L3 = R0;
    R0 = DM(_fm_rec);
    I0 = R0;
    DM(2,I0) = F3;
    DM(3,I0) = F4;
    DM(4,I0) = F7;
    DM(7,I0) = F8;
    // Pass D: halfband decimation (even taps symmetric; the odd branch is only
    // the centre coefficient), amplitude and gain into the output.
    I0 = _fm_ctl;
    MODIFY(I0,1) (NW); // amplitude word at offset 0
    I1 = _fm_halfband;
    I4 = _fm_hist;
    // Point at the centre tap (pair -7). Reading it advances to the next pair.
    MODIFY(I4,16) (NW);
    M3 = 2;
    R0 = DM(_fm_r8);
    I2 = R0;
    F5 = DM(_fm_gain);
    F6 = 0.5;
    LCNTR = 32, DO _fm_dec_last UNTIL LCE;
    F0 = DM(15,I4); // even sample
    F1 = DM(-15,I4);
    F0 = F0 + F1, F2 = DM(0,I1);
    F7 = F0 * F2, F0 = DM(13,I4);
    F1 = DM(-13,I4);
    F0 = F0 + F1, F2 = DM(1,I1);
    F0 = F0 * F2, F1 = DM(-11,I4);
    F7 = F7 + F0, F0 = DM(11,I4);
    F0 = F0 + F1, F2 = DM(2,I1);
    F0 = F0 * F2, F1 = DM(-9,I4);
    F7 = F7 + F0, F0 = DM(9,I4);
    F0 = F0 + F1, F2 = DM(3,I1);
    F0 = F0 * F2, F1 = DM(-7,I4);
    F7 = F7 + F0, F0 = DM(7,I4);
    F0 = F0 + F1, F2 = DM(4,I1);
    F0 = F0 * F2, F1 = DM(-5,I4);
    F7 = F7 + F0, F0 = DM(5,I4);
    F0 = F0 + F1, F2 = DM(5,I1);
    F0 = F0 * F2, F1 = DM(-3,I4);
    F7 = F7 + F0, F0 = DM(3,I4);
    F0 = F0 + F1, F2 = DM(6,I1);
    F0 = F0 * F2, F1 = DM(-1,I4);
    F7 = F7 + F0, F0 = DM(1,I4);
    F0 = F0 + F1, F2 = DM(7,I1);
    F0 = F0 * F2, F1 = DM(I4,M3);
    F7 = F7 + F0;
    F0 = F6 * F1;
    F7 = F7 + F0, F4 = DM(I0,M4); // amplitude
    F7 = F7 * F4;
    F7 = F7 * F5, F0 = DM(I2,M5);
    F7 = F7 + F0;
_fm_dec_last:
    DM(I2,M6) = F7;
    R0 = DM(_fm_rec);
    I0 = R0;
    MODIFY(I4,14) (NW); // restore the end-of-block history cursor
    R0 = DM(_fm_saved_m3);
    M3 = R0;
_fm_samples_done:
    R0 = DM(-1,I4);
    DM(9,I0) = R0;
    R0 = DM(-3,I4);
    DM(10,I0) = R0;
    R0 = DM(-5,I4);
    DM(11,I0) = R0;
    R0 = DM(-7,I4);
    DM(12,I0) = R0;
    R0 = DM(-9,I4);
    DM(13,I0) = R0;
    R0 = DM(-11,I4);
    DM(14,I0) = R0;
    R0 = DM(-13,I4);
    DM(15,I0) = R0;
    R0 = DM(-15,I4);
    DM(16,I0) = R0;
    R0 = DM(-17,I4);
    DM(17,I0) = R0;
    R0 = DM(-19,I4);
    DM(18,I0) = R0;
    R0 = DM(-21,I4);
    DM(19,I0) = R0;
    R0 = DM(-23,I4);
    DM(20,I0) = R0;
    R0 = DM(-25,I4);
    DM(21,I0) = R0;
    R0 = DM(-27,I4);
    DM(22,I0) = R0;
    R0 = DM(-29,I4);
    DM(23,I0) = R0;
    R0 = DM(-2,I4);
    DM(24,I0) = R0;
    R0 = DM(-4,I4);
    DM(25,I0) = R0;
    R0 = DM(-6,I4);
    DM(26,I0) = R0;
    R0 = DM(-8,I4);
    DM(27,I0) = R0;
    R0 = DM(-10,I4);
    DM(28,I0) = R0;
    R0 = DM(-12,I4);
    DM(29,I0) = R0;
    R0 = DM(-14,I4);
    DM(30,I0) = R0;
    R0 = DM(-16,I4);
    DM(31,I0) = R0;
    JUMP _fm_wrap_phases;
_fm_wrap_phases:
    F0 = DM(2,I0);
    CALL _fm_wrap;
    DM(2,I0) = F0;
    F0 = DM(3,I0);
    CALL _fm_wrap;
    DM(3,I0) = F0;
    F0 = DM(4,I0);
    CALL _fm_wrap;
    DM(4,I0) = F0;
    F0 = DM(4,I0);
    CALL _fm_sine;
    DM(_fm_r2) = F0;
    F0 = DM(4,I0);
    F1 = 0.25;
    F0 = F0 + F1;
    CALL _fm_sine;
    DM(_fm_r3) = F0;
    R0 = DM(_fm_i0);
    I0 = R0;
    R0 = DM(_fm_i1);
    I1 = R0;
    R0 = DM(_fm_i2);
    I2 = R0;
    R0 = DM(_fm_i4);
    I4 = R0;
    R0 = DM(_fm_l4);
    L4 = R0;
    R0 = DM(_fm_m4);
    M4 = R0;
    R0 = DM(_fm_r0);
    R1 = DM(_fm_r1);
    R2 = DM(_fm_r2);
    R3 = DM(_fm_r3);
    R4 = DM(_fm_r4);
    R5 = DM(_fm_r5);
    R6 = DM(_fm_r6);
    R7 = DM(_fm_r7);
    R8 = DM(_fm_r8);
    R9 = DM(_fm_r9);
    R10 = DM(_fm_r10);
    R11 = DM(_fm_r11);
    R12 = DM(_fm_r12);
    R13 = DM(_fm_r13);
    R14 = DM(_fm_r14);
    R15 = DM(_fm_r15);
    RTS;
// F0 cycles -> fractional cycles. ScratchR0,F1; bounded for all legal ratios.
_fm_wrap:
    R2 = TRUNC F0;
    F1 = FLOAT R2;
    F0 = F0 - F1;
    F1 = 0.0;
    COMP(F0,F1);
    F1 = 1.0;
    IF LT F0 = F0 + F1;
    RTS;
// Linear1024-point sine lookup; scratchR1..3,F0..3,I1 only.
_fm_sine:
    R2 = TRUNC F0;
    F1 = FLOAT R2;
    F0 = F0 - F1;
    F1 = 0.0;
    COMP(F0,F1);
    F1 = 1.0;
    IF LT F0 = F0 + F1;
_fm_sine_wrapped:
    // Entry for callers that already normalized phase to [0,1).
    F1 = 1024.0;
    F0 = F0 * F1;
    R2 = TRUNC F0;
    F1 = FLOAT R2;
    F0 = F0 - F1;
    R2 = LSHIFT R2 BY 2;
    R3 = _fm_sines;
    R2 = R2 + R3;
    I1 = R2;
    F1 = DM(0,I1);
    F2 = DM(1,I1);
    F2 = F2 - F1;
    F0 = F0 * F2;
    F0 = F0 + F1;
    RTS;
.SECTION/DM seg_dmda;
.GLOBAL _fm_enabled;
.GLOBAL _fm_bank;
.VAR _fm_enabled = 0;
.VAR _fm_bank = 0;
.VAR _fm_state = 0;
.VAR _fm_input = 0;
.VAR _fm_coeff_motion = 0;
.VAR _fm_saved_m3 = 0;
.VAR _fm_amp_i3 = 0;
.VAR _fm_amp_l3 = 0;
.VAR _fm_fade_start = 0;
.VAR _fm_fade_step = 0;
.VAR _fm_depth = 0;
.VAR _fm_graph = 0;
.VAR _fm_ratio_a = 0;
.VAR _fm_ratio_b = 0;
.VAR _fm_balance = 0;
.VAR _fm_feedback = 0;
.VAR _fm_sustain = 0;
.VAR _fm_env_amount = 0;
.VAR _fm_vel_amount = 0;
.VAR _fm_wheel_amount = 0;
.VAR _fm_attack = 0;
.VAR _fm_decay = 0;
.VAR _fm_release = 0;
.VAR _fm_token = 0;
.VAR _fm_gate = 0;
.VAR _fm_lane = 0;
.VAR _fm_aux = 0;
.VAR _fm_increment = 0;
.VAR _fm_key_scale = 0;
.VAR _fm_base_depth = 0;
.VAR _fm_index = 0;
.VAR _fm_r0 = 0;
.VAR _fm_r1 = 0;
.VAR _fm_r2 = 0;
.VAR _fm_r3 = 0;
.VAR _fm_r4 = 0;
.VAR _fm_r5 = 0;
.VAR _fm_r6 = 0;
.VAR _fm_r7 = 0;
.VAR _fm_r8 = 0;
.VAR _fm_r9 = 0;
.VAR _fm_r10 = 0;
.VAR _fm_r11 = 0;
.VAR _fm_r12 = 0;
.VAR _fm_r13 = 0;
.VAR _fm_r14 = 0;
.VAR _fm_r15 = 0;
.VAR _fm_i0 = 0;
.VAR _fm_i4 = 0;
.VAR _fm_l4 = 0;
.VAR _fm_m4 = 0;
.VAR _fm_rec = 0;
.VAR _fm_i1 = 0;
.VAR _fm_i2 = 0;
.VAR _fm_low = 0;
.VAR _fm_low_1 = 0;
.VAR _fm_low_2 = 0;
.VAR _fm_low_3 = 0;
.VAR _fm_low_4 = 0;
.VAR _fm_low_5 = 0;
.VAR _fm_low_6 = 0;
.VAR _fm_low_7 = 0;
.VAR _fm_low_8 = 0;
.VAR _fm_low_9 = 0;
.VAR _fm_low_10 = 0;
.VAR _fm_low_11 = 0;
.VAR _fm_low_12 = 0;
.VAR _fm_low_13 = 0;
.VAR _fm_low_14 = 0;
.VAR _fm_low_15 = 0;
.VAR _fm_low_16 = 0;
.VAR _fm_low_17 = 0;
.VAR _fm_low_18 = 0;
.VAR _fm_low_19 = 0;
.VAR _fm_low_20 = 0;
.VAR _fm_low_21 = 0;
.VAR _fm_low_22 = 0;
.VAR _fm_low_23 = 0;
.VAR _fm_low_24 = 0;
.VAR _fm_low_25 = 0;
.VAR _fm_low_26 = 0;
.VAR _fm_low_27 = 0;
.VAR _fm_low_28 = 0;
.VAR _fm_low_29 = 0;
.VAR _fm_low_30 = 0;
.VAR _fm_low_31 = 0;
.VAR _fm_controls = 0;
.VAR _fm_controls_1 = 0;
.VAR _fm_controls_2 = 0;
.VAR _fm_controls_3 = 0;
.VAR _fm_controls_4 = 0;
.VAR _fm_controls_5 = 0;
.VAR _fm_controls_6 = 0;
.VAR _fm_controls_7 = 0;
.VAR _fm_controls_8 = 0;
.VAR _fm_controls_9 = 0;
.VAR _fm_controls_10 = 0;
.VAR _fm_controls_11 = 0;
.VAR _fm_limits = 3;
.VAR _fm_limits_1 = 100;
.VAR _fm_limits_2 = 15;
.VAR _fm_limits_3 = 15;
.VAR _fm_limits_4 = 100;
.VAR _fm_limits_5 = 127;
.VAR _fm_limits_6 = 127;
.VAR _fm_limits_7 = 100;
.VAR _fm_limits_8 = 127;
.VAR _fm_limits_9 = 200;
.VAR _fm_limits_10 = 200;
.VAR _fm_limits_11 = 200;
.VAR _fm_limits_12 = 100;
.VAR _fm_limits_13 = 15;
.VAR _fm_limits_14 = 200;
.VAR _fm_limits_15 = 200;
.VAR _fm_graphs = 0x00000000;
.VAR _fm_graphs_1 = 0x3f800000;
.VAR _fm_graphs_2 = 0x00000000;
.VAR _fm_graphs_3 = 0x3f800000;
.VAR _fm_graphs_4 = 0x00000000;
.VAR _fm_graphs_5 = 0x3f266666;
.VAR _fm_graphs_6 = 0x3f59999a;
.VAR _fm_graphs_7 = 0x00000000;
.VAR _fm_graphs_8 = 0x00000000;
.VAR _fm_graphs_9 = 0x00000000;
.VAR _fm_graphs_10 = 0x00000000;
.VAR _fm_graphs_11 = 0x3f000000;
.VAR _fm_graphs_12 = 0x3f000000;
.VAR _fm_graphs_13 = 0x00000000;
.VAR _fm_graphs_14 = 0x00000000;
.VAR _fm_graphs_15 = 0x3f19999a;
.VAR _fm_graphs_16 = 0x3f333333;
.VAR _fm_graphs_17 = 0x00000000;
.VAR _fm_graphs_18 = 0x00000000;
.VAR _fm_graphs_19 = 0x3f333333;

// Callback-local, non-reentrant scratch; persistent state remains2976 bytes.
.VAR _fm_snapshots_data = 0;
.VAR _fm_snapshots_data_1 = 0;
.VAR _fm_snapshots_data_2 = 0;
.VAR _fm_snapshots_data_3 = 0;
.VAR _fm_snapshots_data_4 = 0;
.VAR _fm_snapshots_data_5 = 0;
.VAR _fm_snapshots_data_6 = 0;
.VAR _fm_snapshots_data_7 = 0;
.VAR _fm_snapshots_data_8 = 0;
.VAR _fm_snapshots_data_9 = 0;
.VAR _fm_snapshots_data_10 = 0;
.VAR _fm_snapshots_data_11 = 0;
.VAR _fm_snapshots_data_12 = 0;
.VAR _fm_snapshots_data_13 = 0;
.VAR _fm_snapshots_data_14 = 0;
.VAR _fm_snapshots_data_15 = 0;
.VAR _fm_snapshots_data_16 = 0;
.VAR _fm_snapshots_data_17 = 0;
.VAR _fm_snapshots_data_18 = 0;
.VAR _fm_snapshots_data_19 = 0;
.VAR _fm_snapshots_data_20 = 0;
.VAR _fm_snapshots_data_21 = 0;
.VAR _fm_snapshots_data_22 = 0;
.VAR _fm_snapshots_data_23 = 0;
.VAR _fm_snapshots_data_24 = 0;
.VAR _fm_snapshots_data_25 = 0;
.VAR _fm_snapshots_data_26 = 0;
.VAR _fm_snapshots_data_27 = 0;
.VAR _fm_snapshots_data_28 = 0;
.VAR _fm_snapshots_data_29 = 0;
.VAR _fm_snapshots_data_30 = 0;
.VAR _fm_snapshots_data_31 = 0;
.VAR _fm_snapshots_data_32 = 0;
.VAR _fm_snapshots_data_33 = 0;
.VAR _fm_snapshots_data_34 = 0;
.VAR _fm_snapshots_data_35 = 0;
.VAR _fm_snapshots_data_36 = 0;
.VAR _fm_snapshots_data_37 = 0;
.VAR _fm_snapshots_data_38 = 0;
.VAR _fm_snapshots_data_39 = 0;
.VAR _fm_snapshots_data_40 = 0;
.VAR _fm_snapshots_data_41 = 0;
.VAR _fm_snapshots_data_42 = 0;
.VAR _fm_snapshots_data_43 = 0;
.VAR _fm_snapshots_data_44 = 0;
.VAR _fm_snapshots_data_45 = 0;
.VAR _fm_snapshots_data_46 = 0;
.VAR _fm_snapshots_data_47 = 0;
.VAR _fm_snapshots_data_48 = 0;
.VAR _fm_snapshots_data_49 = 0;
.VAR _fm_snapshots_data_50 = 0;
.VAR _fm_snapshots_data_51 = 0;
.VAR _fm_snapshots_data_52 = 0;
.VAR _fm_snapshots_data_53 = 0;
.VAR _fm_snapshots_data_54 = 0;
.VAR _fm_snapshots_data_55 = 0;
.VAR _fm_snapshots_data_56 = 0;
.VAR _fm_snapshots_data_57 = 0;
.VAR _fm_snapshots_data_58 = 0;
.VAR _fm_snapshots_data_59 = 0;
.VAR _fm_snapshots_data_60 = 0;
.VAR _fm_snapshots_data_61 = 0;
.VAR _fm_snapshots_data_62 = 0;
.VAR _fm_snapshots_data_63 = 0;
.VAR _fm_snapshots_data_64 = 0;
.VAR _fm_snapshots_data_65 = 0;
.VAR _fm_snapshots_data_66 = 0;
.VAR _fm_snapshots_data_67 = 0;
.VAR _fm_snapshots_data_68 = 0;
.VAR _fm_snapshots_data_69 = 0;
.VAR _fm_snapshots_data_70 = 0;
.VAR _fm_snapshots_data_71 = 0;
.VAR _fm_snapshots_data_72 = 0;
.VAR _fm_snapshots_data_73 = 0;
.VAR _fm_snapshots_data_74 = 0;
.VAR _fm_snapshots_data_75 = 0;
.VAR _fm_snapshots_data_76 = 0;
.VAR _fm_snapshots_data_77 = 0;
.VAR _fm_snapshots_data_78 = 0;
.VAR _fm_snapshots_data_79 = 0;
.VAR _fm_snapshots_data_80 = 0;
.VAR _fm_snapshots_data_81 = 0;
.VAR _fm_snapshots_data_82 = 0;
.VAR _fm_snapshots_data_83 = 0;
.VAR _fm_snapshots_data_84 = 0;
.VAR _fm_snapshots_data_85 = 0;
.VAR _fm_snapshots_data_86 = 0;
.VAR _fm_snapshots_data_87 = 0;
.VAR _fm_snapshots_data_88 = 0;
.VAR _fm_snapshots_data_89 = 0;
.VAR _fm_snapshots_data_90 = 0;
.VAR _fm_snapshots_data_91 = 0;
.VAR _fm_snapshots_data_92 = 0;
.VAR _fm_snapshots_data_93 = 0;
.VAR _fm_snapshots_data_94 = 0;
.VAR _fm_snapshots_data_95 = 0;
.VAR _fm_snapshots_data_96 = 0;
.VAR _fm_snapshots_data_97 = 0;
.VAR _fm_snapshots_data_98 = 0;
.VAR _fm_snapshots_data_99 = 0;
.VAR _fm_snapshots_data_100 = 0;
.VAR _fm_snapshots_data_101 = 0;
.VAR _fm_snapshots_data_102 = 0;
.VAR _fm_snapshots_data_103 = 0;
.VAR _fm_snapshots_data_104 = 0;
.VAR _fm_snapshots_data_105 = 0;
.VAR _fm_snapshots_data_106 = 0;
.VAR _fm_snapshots_data_107 = 0;
.VAR _fm_snapshots_data_108 = 0;
.VAR _fm_snapshots_data_109 = 0;
.VAR _fm_snapshots_data_110 = 0;
.VAR _fm_snapshots_data_111 = 0;
.VAR _fm_snapshots_data_112 = 0;
.VAR _fm_snapshots_data_113 = 0;
.VAR _fm_snapshots_data_114 = 0;
.VAR _fm_snapshots_data_115 = 0;
.VAR _fm_snapshots_data_116 = 0;
.VAR _fm_snapshots_data_117 = 0;
.VAR _fm_snapshots_data_118 = 0;
.VAR _fm_snapshots_data_119 = 0;
.VAR _fm_snapshots_data_120 = 0;
.VAR _fm_snapshots_data_121 = 0;
.VAR _fm_snapshots_data_122 = 0;
.VAR _fm_snapshots_data_123 = 0;
.VAR _fm_snapshots_data_124 = 0;
.VAR _fm_snapshots_data_125 = 0;
.VAR _fm_snapshots_data_126 = 0;
.VAR _fm_snapshots_data_127 = 0;
.VAR _fm_snapshots_data_128 = 0;
.VAR _fm_snapshots_data_129 = 0;
.VAR _fm_snapshots_data_130 = 0;
.VAR _fm_snapshots_data_131 = 0;
.VAR _fm_snapshots_data_132 = 0;
.VAR _fm_snapshots_data_133 = 0;
.VAR _fm_snapshots_data_134 = 0;
.VAR _fm_snapshots_data_135 = 0;
.VAR _fm_snapshots_data_136 = 0;
.VAR _fm_snapshots_data_137 = 0;
.VAR _fm_snapshots_data_138 = 0;
.VAR _fm_snapshots_data_139 = 0;
.VAR _fm_snapshots_data_140 = 0;
.VAR _fm_snapshots_data_141 = 0;
.VAR _fm_snapshots_data_142 = 0;
.VAR _fm_snapshots_data_143 = 0;
.VAR _fm_snapshots_data_144 = 0;
.VAR _fm_snapshots_data_145 = 0;
.VAR _fm_snapshots_data_146 = 0;
.VAR _fm_snapshots_data_147 = 0;
.VAR _fm_snapshots_data_148 = 0;
.VAR _fm_snapshots_data_149 = 0;
.VAR _fm_snapshots_data_150 = 0;
.VAR _fm_snapshots_data_151 = 0;
.VAR _fm_snapshots_data_152 = 0;
.VAR _fm_snapshots_data_153 = 0;
.VAR _fm_snapshots_data_154 = 0;
.VAR _fm_snapshots_data_155 = 0;
.VAR _fm_snapshots_data_156 = 0;
.VAR _fm_snapshots_data_157 = 0;
.VAR _fm_snapshots_data_158 = 0;
.VAR _fm_snapshots_data_159 = 0;
.VAR _fm_snapshots_data_160 = 0;
.VAR _fm_snapshots_data_161 = 0;
.VAR _fm_snapshots_data_162 = 0;
.VAR _fm_snapshots_data_163 = 0;
.VAR _fm_snapshots_data_164 = 0;
.VAR _fm_snapshots_data_165 = 0;
.VAR _fm_snapshots_data_166 = 0;
.VAR _fm_snapshots_data_167 = 0;
.VAR _fm_snapshots_data_168 = 0;
.VAR _fm_snapshots_data_169 = 0;
.VAR _fm_snapshots_data_170 = 0;
.VAR _fm_snapshots_data_171 = 0;
.VAR _fm_snapshots_data_172 = 0;
.VAR _fm_snapshots_data_173 = 0;
.VAR _fm_snapshots_data_174 = 0;
.VAR _fm_snapshots_data_175 = 0;
.VAR _fm_snapshots_data_176 = 0;
.VAR _fm_snapshots_data_177 = 0;
.VAR _fm_snapshots_data_178 = 0;
.VAR _fm_snapshots_data_179 = 0;
.VAR _fm_snapshots_data_180 = 0;
.VAR _fm_snapshots_data_181 = 0;
.VAR _fm_snapshots_data_182 = 0;
.VAR _fm_snapshots_data_183 = 0;
.VAR _fm_snapshots_data_184 = 0;
.VAR _fm_snapshots_data_185 = 0;
.VAR _fm_snapshots_data_186 = 0;
.VAR _fm_snapshots_data_187 = 0;
.VAR _fm_snapshots_data_188 = 0;
.VAR _fm_snapshots_data_189 = 0;
.VAR _fm_snapshots_data_190 = 0;
.VAR _fm_snapshots_data_191 = 0;
.VAR _fm_snapshots_data_192 = 0;
.VAR _fm_snapshots_data_193 = 0;
.VAR _fm_snapshots_data_194 = 0;
.VAR _fm_snapshots_data_195 = 0;
.VAR _fm_snapshots_data_196 = 0;
.VAR _fm_snapshots_data_197 = 0;
.VAR _fm_snapshots_data_198 = 0;
.VAR _fm_snapshots_data_199 = 0;
.VAR _fm_snapshots_data_200 = 0;
.VAR _fm_snapshots_data_201 = 0;
.VAR _fm_snapshots_data_202 = 0;
.VAR _fm_snapshots_data_203 = 0;
.VAR _fm_snapshots_data_204 = 0;
.VAR _fm_snapshots_data_205 = 0;
.VAR _fm_snapshots_data_206 = 0;
.VAR _fm_snapshots_data_207 = 0;
.VAR _fm_snapshots_data_208 = 0;
.VAR _fm_snapshots_data_209 = 0;
.VAR _fm_snapshots_data_210 = 0;
.VAR _fm_snapshots_data_211 = 0;
.VAR _fm_snapshots_data_212 = 0;
.VAR _fm_snapshots_data_213 = 0;
.VAR _fm_snapshots_data_214 = 0;
.VAR _fm_snapshots_data_215 = 0;
.VAR _fm_snapshots_data_216 = 0;
.VAR _fm_snapshots_data_217 = 0;
.VAR _fm_snapshots_data_218 = 0;
.VAR _fm_snapshots_data_219 = 0;
.VAR _fm_snapshots_data_220 = 0;
.VAR _fm_snapshots_data_221 = 0;
.VAR _fm_snapshots_data_222 = 0;
.VAR _fm_snapshots_data_223 = 0;
.VAR _fm_snapshots_data_224 = 0;
.VAR _fm_snapshots_data_225 = 0;
.VAR _fm_snapshots_data_226 = 0;
.VAR _fm_snapshots_data_227 = 0;
.VAR _fm_snapshots_data_228 = 0;
.VAR _fm_snapshots_data_229 = 0;
.VAR _fm_snapshots_data_230 = 0;
.VAR _fm_snapshots_data_231 = 0;
.VAR _fm_snapshots_data_232 = 0;
.VAR _fm_snapshots_data_233 = 0;
.VAR _fm_snapshots_data_234 = 0;
.VAR _fm_snapshots_data_235 = 0;
.VAR _fm_snapshots_data_236 = 0;
.VAR _fm_snapshots_data_237 = 0;
.VAR _fm_snapshots_data_238 = 0;
.VAR _fm_snapshots_data_239 = 0;
.VAR _fm_snapshots_data_240 = 0;
.VAR _fm_snapshots_data_241 = 0;
.VAR _fm_snapshots_data_242 = 0;
.VAR _fm_snapshots_data_243 = 0;
.VAR _fm_snapshots_data_244 = 0;
.VAR _fm_snapshots_data_245 = 0;
.VAR _fm_snapshots_data_246 = 0;
.VAR _fm_snapshots_data_247 = 0;
.VAR _fm_snapshots_data_248 = 0;
.VAR _fm_snapshots_data_249 = 0;
.VAR _fm_snapshots_data_250 = 0;
.VAR _fm_snapshots_data_251 = 0;
.VAR _fm_snapshots_data_252 = 0;
.VAR _fm_snapshots_data_253 = 0;
.VAR _fm_snapshots_data_254 = 0;
.VAR _fm_snapshots_data_255 = 0;
.VAR _fm_snapshots_data_256 = 0;
.VAR _fm_snapshots_data_257 = 0;
.VAR _fm_snapshots_data_258 = 0;
.VAR _fm_snapshots_data_259 = 0;
.VAR _fm_snapshots_data_260 = 0;
.VAR _fm_snapshots_data_261 = 0;
.VAR _fm_snapshots_data_262 = 0;
.VAR _fm_snapshots_data_263 = 0;
.VAR _fm_snapshots_data_264 = 0;
.VAR _fm_snapshots_data_265 = 0;
.VAR _fm_snapshots_data_266 = 0;
.VAR _fm_snapshots_data_267 = 0;
.VAR _fm_snapshots_data_268 = 0;
.VAR _fm_snapshots_data_269 = 0;
.VAR _fm_snapshots_data_270 = 0;
.VAR _fm_snapshots_data_271 = 0;
.VAR _fm_snapshots_data_272 = 0;
.VAR _fm_snapshots_data_273 = 0;
.VAR _fm_snapshots_data_274 = 0;
.VAR _fm_snapshots_data_275 = 0;
.VAR _fm_snapshots_data_276 = 0;
.VAR _fm_snapshots_data_277 = 0;
.VAR _fm_snapshots_data_278 = 0;
.VAR _fm_snapshots_data_279 = 0;
.VAR _fm_snapshots_data_280 = 0;
.VAR _fm_snapshots_data_281 = 0;
.VAR _fm_snapshots_data_282 = 0;
.VAR _fm_snapshots_data_283 = 0;
.VAR _fm_snapshots_data_284 = 0;
.VAR _fm_snapshots_data_285 = 0;
.VAR _fm_snapshots_data_286 = 0;
.VAR _fm_snapshots_data_287 = 0;
.VAR _fm_snapshots_data_288 = 0;
.VAR _fm_snapshots_data_289 = 0;
.VAR _fm_snapshots_data_290 = 0;
.VAR _fm_snapshots_data_291 = 0;
.VAR _fm_snapshots_data_292 = 0;
.VAR _fm_snapshots_data_293 = 0;
.VAR _fm_snapshots_data_294 = 0;
.VAR _fm_snapshots_data_295 = 0;
.VAR _fm_snapshots_data_296 = 0;
.VAR _fm_snapshots_data_297 = 0;
.VAR _fm_snapshots_data_298 = 0;
.VAR _fm_snapshots_data_299 = 0;
.VAR _fm_snapshots_data_300 = 0;
.VAR _fm_snapshots_data_301 = 0;
.VAR _fm_snapshots_data_302 = 0;
.VAR _fm_snapshots_data_303 = 0;
.VAR _fm_snapshots_data_304 = 0;
.VAR _fm_snapshots_data_305 = 0;
.VAR _fm_snapshots_data_306 = 0;
.VAR _fm_snapshots_data_307 = 0;
.VAR _fm_snapshots_data_308 = 0;
.VAR _fm_snapshots_data_309 = 0;
.VAR _fm_snapshots_data_310 = 0;
.VAR _fm_snapshots_data_311 = 0;
.VAR _fm_snapshots_data_312 = 0;
.VAR _fm_snapshots_data_313 = 0;
.VAR _fm_snapshots_data_314 = 0;
.VAR _fm_snapshots_data_315 = 0;
.VAR _fm_snapshots_data_316 = 0;
.VAR _fm_snapshots_data_317 = 0;
.VAR _fm_snapshots_data_318 = 0;
.VAR _fm_snapshots_data_319 = 0;
.VAR _fm_snapshots_data_320 = 0;
.VAR _fm_snapshots_data_321 = 0;
.VAR _fm_snapshots_data_322 = 0;
.VAR _fm_snapshots_data_323 = 0;
.VAR _fm_snapshots_data_324 = 0;
.VAR _fm_snapshots_data_325 = 0;
.VAR _fm_snapshots_data_326 = 0;
.VAR _fm_snapshots_data_327 = 0;
.VAR _fm_snapshots_data_328 = 0;
.VAR _fm_snapshots_data_329 = 0;
.VAR _fm_snapshots_data_330 = 0;
.VAR _fm_snapshots_data_331 = 0;
.VAR _fm_snapshots_data_332 = 0;
.VAR _fm_snapshots_data_333 = 0;
.VAR _fm_snapshots_data_334 = 0;
.VAR _fm_snapshots_data_335 = 0;
.VAR _fm_snapshots_data_336 = 0;
.VAR _fm_snapshots_data_337 = 0;
.VAR _fm_snapshots_data_338 = 0;
.VAR _fm_snapshots_data_339 = 0;
.VAR _fm_snapshots_data_340 = 0;
.VAR _fm_snapshots_data_341 = 0;
.VAR _fm_snapshots_data_342 = 0;
.VAR _fm_snapshots_data_343 = 0;
.VAR _fm_snapshots_data_344 = 0;
.VAR _fm_snapshots_data_345 = 0;
.VAR _fm_snapshots_data_346 = 0;
.VAR _fm_snapshots_data_347 = 0;
.VAR _fm_snapshots_data_348 = 0;
.VAR _fm_snapshots_data_349 = 0;
.VAR _fm_snapshots_data_350 = 0;
.VAR _fm_snapshots_data_351 = 0;
.VAR _fm_snapshots_data_352 = 0;
.VAR _fm_snapshots_data_353 = 0;
.VAR _fm_snapshots_data_354 = 0;
.VAR _fm_snapshots_data_355 = 0;
.VAR _fm_snapshots_data_356 = 0;
.VAR _fm_snapshots_data_357 = 0;
.VAR _fm_snapshots_data_358 = 0;
.VAR _fm_snapshots_data_359 = 0;
.VAR _fm_snapshots_data_360 = 0;
.VAR _fm_snapshots_data_361 = 0;
.VAR _fm_snapshots_data_362 = 0;
.VAR _fm_snapshots_data_363 = 0;
.VAR _fm_snapshots_data_364 = 0;
.VAR _fm_snapshots_data_365 = 0;
.VAR _fm_snapshots_data_366 = 0;
.VAR _fm_snapshots_data_367 = 0;
.VAR _fm_snapshots_data_368 = 0;
.VAR _fm_snapshots_data_369 = 0;
.VAR _fm_snapshots_data_370 = 0;
.VAR _fm_snapshots_data_371 = 0;
.VAR _fm_snapshots_data_372 = 0;
.VAR _fm_snapshots_data_373 = 0;
.VAR _fm_snapshots_data_374 = 0;
.VAR _fm_snapshots_data_375 = 0;
.VAR _fm_snapshots_data_376 = 0;
.VAR _fm_snapshots_data_377 = 0;
.VAR _fm_snapshots_data_378 = 0;
.VAR _fm_snapshots_data_379 = 0;
.VAR _fm_snapshots_data_380 = 0;
.VAR _fm_snapshots_data_381 = 0;
.VAR _fm_snapshots_data_382 = 0;
.VAR _fm_snapshots_data_383 = 0;
.VAR _fm_step32 = 0;
.VAR _fm_step33 = 0;
.VAR _fm_step34 = 0;
.VAR _fm_step35 = 0;
.VAR _fm_step36 = 0;
.VAR _fm_step37 = 0;
.VAR _fm_step38 = 0;
.VAR _fm_step39 = 0;
.VAR _fm_step40 = 0;

.VAR _fm_parent_aligned = 0;

.VAR _fm_gain = 0;

.VAR _fm_held = 0;

.VAR _fm_feedback_scale = 0;

.VAR _fm_key_step = 0;
.PKBSS _fm_hist, 376; // 47 (odd, even) pairs: 15 history + 32 samples
.PKBSS _fm_ctl, 1536; // 32 control records of 12 words
