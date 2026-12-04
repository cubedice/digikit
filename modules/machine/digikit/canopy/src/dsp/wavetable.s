// CANOPY factory wavetable renderer. All persistent history belongs to the
// instance. The existing rotating oscillator remains the phase authority, so
// note stealing, bending and same-pitch pad/arp alignment retain their ABI.
// Added state: words200..231 eight {token,env,route,block-start-env} records;
// 232..263 shared scan/transition history;264..295 USB/DIN wheel routes.
// CPSB PM reuses words41..45 in each of the eight FM histories296..679;
// FOLD keeps the voice's DC estimate in word 46.
.SECTION/PM seg_pmco;
.GLOBAL _wt_prepare;
.GLOBAL _wt_begin_slot;
.GLOBAL _wt_render_block;
.GLOBAL _wt_fold;
.EXTERN _cp_fold_active;
.EXTERN _cp_fold_block;
.EXTERN _cp_fold_dc;
.GLOBAL _wt_pm_block;
.GLOBAL _wt_validate;
.EXTERN _wt_factory_half;
.EXTERN _cp_envelopes;
.EXTERN _cp_angles;
.EXTERN _fm_bank;
.EXTERN _sync_bank;
.EXTERN _sync_note;
.EXTERN _sync_window_target;
.EXTERN _sync_window_start;
.EXTERN _sync_shape;
.EXTERN _fm_ratios;
.EXTERN _fm_sines;
.GLOBAL _wt_atan;

// R4 original 32-word CPS9 bank. Return R0=1 and I0 a low-word validation
// copy, or R0=0. No instance or user input is written during validation.
_wt_validate:
    I0 = R4;
    I1 = _wt_low_controls;
    R2 = 16;
_wt_copy_header:
    R0 = DM(I0, M6);
    DM(I1, M6) = R0;
    R2 = R2 - 1;
    IF NE JUMP _wt_copy_header;
    I2 = R4;
    R5 = DM(0,I2);
    R5 = FEXT R5 BY 0:8;
    // Only extended CPSB SYNC uses bit 9. Unmarked SYNC may contain any
    // valid remembered WT bank and must retain its original sound.
    R7 = 0;
    R3 = DM(16,I2);
    R3 = FEXT R3 BY 25:1;
    R3 = PASS R3;
    IF EQ JUMP _wt_legacy_limits;
    R3 = DM(1,I2);
    R6 = 4;
    COMP(R3,R6);
    IF NE JUMP _wt_invalid;
    R6 = 11;
    COMP(R5,R6);
    IF NE JUMP _wt_invalid;
    R7 = 1;
    R3 = DM(16,I2);
    R6 = FEXT R3 BY 24:1;
    R6 = PASS R6;
    IF NE JUMP _sync_waveform_limits;
    I2 = _sync_limits;
    JUMP _wt_limits_ready;
_sync_waveform_limits:
    R3 = LSHIFT R3 BY -16;
    R6 = 0x303;
    R3 = R3 AND R6;
    R6 = DM(16,I2);
    R6 = LSHIFT R6 BY -16;
    COMP(R3,R6);
    IF NE JUMP _wt_invalid;
    R7 = 2;
    I2 = _sync_new_limits;
    JUMP _wt_limits_ready;
_wt_legacy_limits:
    I2 = _wt_limits;
_wt_limits_ready:
    R2 = 16;
_wt_validate_control:
    R0 = DM(I0, M6);
    R1 = LSHIFT R0 BY -16;
    R3 = DM(I2, M6);
    R6 = 4;
    COMP(R2,R6);
    IF GT JUMP _wt_validate_limit;
    R6 = 11;
    COMP(R5,R6);
    R6 = 0;
    IF NE R3 = R6;
_wt_validate_limit:
    COMP(R1, R3);
    IF GT JUMP _wt_invalid;
    R0 = FEXT R0 BY 0:16;
    DM(I1, M6) = R0;
    R2 = R2 - 1;
    IF NE JUMP _wt_validate_control;
    R7 = PASS R7;
    IF EQ JUMP _wt_validate_clock;
    R7 = R7 - 1;
    IF EQ JUMP _wt_valid;
    I0 = R4;
    R0 = DM(19,I0);
    R1 = DM(20,I0);
    R0 = LSHIFT R0 BY -16;
    R1 = LSHIFT R1 BY -16;
    R0 = MIN(R0,R1);
    R1 = 5;
    COMP(R0,R1);
    IF LT JUMP _wt_invalid;
    JUMP _wt_valid;
_wt_validate_clock:
    I0 = R4;
    R0 = DM(19, I0);
    R0 = LSHIFT R0 BY -16;
    R0 = PASS R0;
    IF EQ JUMP _wt_invalid;
    R1 = DM(22, I0);
    R1 = LSHIFT R1 BY -16;
    R1 = PASS R1;
    IF EQ JUMP _wt_valid;
    R1 = 7;
    COMP(R0, R1);
    IF GT JUMP _wt_invalid;
_wt_valid:
    I0 = _wt_low_controls;
    R0 = 1;
    RTS;
_wt_invalid:
    R0 = 0;
    RTS;

// R4=instance, R8=normalized process input, called once after event commit.
_wt_prepare:
    CALL _wt_expand_step;
    DM(_wt_state) = R4;
    DM(_wt_input) = R8;
    R0 = 0;
    DM(_wt_enabled) = R0;
    DM(_wt_pm_active) = R0;
    DM(_wt_pure) = R0;
    I0 = R4;
    I1 = R8;
    R0 = DM(10, I1);
    R1 = 32;
    COMP(R0, R1);
    IF NE RTS;
    R0 = DM(9, I1);
    R1 = DM(_fm_bank);
    R1 = PASS R1;
    IF NE R0 = R1;
    I2 = R0;
    R0 = DM(0, I2);
    R0 = FEXT R0 BY 0:8;
    R1 = 11;
    COMP(R0,R1);
    IF NE JUMP _wt_old_version;
    R1 = 1;
    DM(_wt_pm_active) = R1;
    JUMP _wt_version_ready;
_wt_old_version:
    R1 = 10;
    COMP(R0, R1);
    IF EQ JUMP _wt_version_ready;
    R1 = 9;
    COMP(R0, R1);
    IF NE RTS;
_wt_version_ready:
    R0 = DM(1,I2);
    R1 = 4;
    COMP(R0,R1);
    IF EQ JUMP _sync_prepare;
    R1 = 3;
    COMP(R0,R1);
    IF EQ RTS;
    R0 = DM(1, I2);
    R1 = 2;
    COMP(R0, R1);
    R0 = 0;
    R1 = 1;
    IF EQ R0 = R1;
    DM(_wt_enabled) = R0;
    F0 = FLOAT R0;
    F1 = DM(232, I0);
    DM(_wt_source_start) = F1;
    F0 = F0 - F1;
    F2 = 0.0327838995;
    F0 = F0 * F2;
    F1 = F1 + F0;
    DM(232, I0) = F1;
    DM(_wt_source_mix) = F1;
    F2 = 0.03125;
    F0 = F0 * F2;
    DM(_wt_source_step) = F0;
    // The mix has settled on the wavetable when this block no longer moves it and it is within 0.00001 of one (it
    // approaches one and stops some 0.000001 short, where its step falls under half an ulp). The pad oscillator then
    // reaches the output at -100 dB or less: the voices skip it and render the wavetable alone (_wt_pure).
    F2 = DM(_wt_source_start);
    COMP(F1, F2);
    IF NE JUMP _wt_mixed;
    F2 = 0.99999;
    COMP(F1, F2);
    IF LE JUMP _wt_mixed;
    R0 = 1;
    DM(_wt_pure) = R0;
_wt_mixed:
    R0 = DM(_wt_enabled);
    // Finish tiny source-transition residue.
    R1 = DM(232, I0);
    R2 = 0x35800000;
    COMP(R1, R2);
    IF GT R0 = R1;
    DM(_wt_enabled) = R0;
    R0 = DM(_wt_enabled);
    R0 = PASS R0;
    IF EQ RTS;
    MODIFY(I2, 16) (NW);
    I1 = _wt_controls;
    R2 = 16;
_wt_unpack:
    R0 = DM(I2, M6);
    R0 = LSHIFT R0 BY -16;
    DM(I1, M6) = R0;
    R2 = R2 - 1;
    IF NE JUMP _wt_unpack;
    CALL _wt_pm_prepare;
    // Record beginning-of-block timbre envelopes for the arp's parent.
    I1 = R4;
    MODIFY(I1, 200) (NW);
    R2 = 8;
_wt_envelope_snapshot:
    R0 = DM(1, I1);
    DM(3, I1) = R0;
    MODIFY(I1, 4) (NW);
    R2 = R2 - 1;
    IF NE JUMP _wt_envelope_snapshot;
    I1 = R4;
    MODIFY(I1, 248) (NW);
    I2 = _wt_expr_starts;
    R2 = 8;
_wt_expr_snapshot:
    R0 = DM(I1, M6);
    DM(I2, M6) = R0;
    R2 = R2 - 1;
    IF NE JUMP _wt_expr_snapshot;
    I1 = _wt_controls;
    R0 = DM(1, I1);
    F0 = FLOAT R0;
    F1 = 0.01;
    F0 = F0 * F1;
    F1 = DM(233, I0);
    R3 = DM(234, I0);
    R3 = PASS R3;
    IF EQ R1 = R0;
    F0 = F0 - F1;
    F2 = 0.0327838995;
    F0 = F0 * F2;
    F1 = F1 + F0;
    DM(233, I0) = F1;
    R0 = DM(0, I1);
    R1 = DM(234, I0);
    R1 = PASS R1;
    IF NE JUMP _wt_table_existing;
    DM(235, I0) = R0;
    DM(236, I0) = R0;
    R1 = 1;
    DM(234, I0) = R1;
    F1 = 1.0;
    DM(237, I0) = F1;
    // Start smooth-random movement in its first cycle, from zero toward
    // the first deterministic endpoint (the LCG seeded with zero).
    R1 = 1013904223;
    DM(244, I0) = R1;
    F1 = 0.0;
    DM(245, I0) = F1;
    F1 = -0.5278640985;
    DM(246, I0) = F1;
_wt_table_existing:
    // One transition at a time. New requests replace the pending destination.
    DM(238, I0) = R0;
    F0 = DM(237, I0);
    DM(_wt_table_start) = F0;
    F1 = 1.0;
    COMP(F0, F1);
    IF LT JUMP _wt_crossfade_advance;
    R0 = DM(236, I0);
    DM(235, I0) = R0;
    R1 = DM(238, I0);
    COMP(R0, R1);
    IF EQ JUMP _wt_crossfade_ready;
    DM(236, I0) = R1;
    F0 = 0.0;
_wt_crossfade_advance:
    DM(_wt_table_start) = F0;
    F1 = 0.03333333333; // 20ms linear table transition
    F0 = F0 + F1;
    F1 = 1.0;
    F0 = MIN(F0, F1);
    DM(237, I0) = F0;
_wt_crossfade_ready:
    // Both tables this block reads are whole before their bases are taken.
    R0 = DM(235, I0);
    CALL _wt_expand_table;
    R0 = DM(236, I0);
    CALL _wt_expand_table;
    R0 = DM(235, I0);
    DM(_wt_table_a) = R0;
    R1 = 18544; // 9272 16-bit samples per factory table
    R1 = R0 * R1 (SSI);
    R2 = _wt_factory;
    R1 = R1 + R2;
    DM(_wt_table_base_a) = R1;
    R0 = DM(236, I0);
    DM(_wt_table_b) = R0;
    R1 = 18544;
    R1 = R0 * R1 (SSI);
    R2 = _wt_factory;
    R1 = R1 + R2;
    DM(_wt_table_base_b) = R1;
    R0 = DM(237, I0);
    DM(_wt_table_mix) = R0;
    F1 = DM(_wt_table_start);
    F0 = F0 - F1;
    F1 = 0.03125;
    F0 = F0 * F1;
    DM(_wt_table_step) = F0;
    // Shared phrase restart: only zero-to-held transition resets the scan.
    R2 = 4;
    I2 = R4;
    R3 = 0;
_wt_count_held:
    R0 = DM(0, I2);
    R0 = PASS R0;
    IF EQ JUMP _wt_count_next;
    R0 = DM(1, I2);
    R1 = 3;
    R0 = R0 AND R1;
    R1 = 1;
    COMP(R0, R1);
    IF EQ R3 = R1;
_wt_count_next:
    MODIFY(I2, 8) (NW);
    R2 = R2 - 1;
    IF NE JUMP _wt_count_held;
    I1 = _wt_controls;
    R0 = DM(5, I1);
    R1 = 1;
    COMP(R0, R1);
    IF NE JUMP _wt_pattern_reset;
    R0 = DM(240, I0);
    R0 = PASS R0;
    IF NE JUMP _wt_reset_done;
    R3 = PASS R3;
    IF EQ JUMP _wt_reset_done;
    R0 = 0;
    DM(239, I0) = R0;
    JUMP _wt_reset_done;
_wt_pattern_reset:
    R1 = 2;
    COMP(R0, R1);
    IF NE JUMP _wt_reset_done;
    R0 = DM(_wt_input);
    I2 = R0;
    R0 = DM(0, I2);
    R1 = 3;
    COMP(R0, R1);
    IF LT JUMP _wt_reset_done;
    R0 = DM(12, I2);
    R1 = 3;
    R0 = R0 AND R1;
    COMP(R0, R1);
    IF NE JUMP _wt_reset_done;
    R0 = DM(13, I2);
    R1 = DM(241, I0);
    COMP(R0, R1);
    DM(241, I0) = R0;
    IF NE JUMP _wt_reset_pattern_phase;
    R0 = DM(19, I2);
    R1 = DM(257, I0);
    COMP(R0, R1);
    DM(257, I0) = R0;
    IF NE JUMP _wt_reset_pattern_phase;
    R0 = DM(14, I2);
    R1 = DM(256, I0);
    COMP(R0, R1);
    DM(256, I0) = R0;
    IF EQ JUMP _wt_reset_done;
    R0 = DM(15, I2);
    R0 = PASS R0;
    IF NE JUMP _wt_reset_done;
_wt_reset_pattern_phase:
    R0 = 0;
    DM(239, I0) = R0;
    R0 = DM(14, I2);
    DM(256, I0) = R0;
    R0 = DM(19, I2);
    DM(257, I0) = R0;
_wt_reset_done:
    DM(240, I0) = R3;
    R0 = DM(3, I1);
    F0 = FLOAT R0;
    F1 = 0.000006666666667; // .01Hz ×32/48000
    F0 = F0 * F1;
    R3 = DM(6, I1);
    R3 = PASS R3;
    IF NE JUMP _wt_scan_master;
    R3 = 0;
    DM(258, I0) = R3;
    JUMP _wt_scan_advance;
_wt_scan_master:
    // Use measured fine-clock progress; loss/stopped clock holds phase.
    R0 = DM(_wt_input);
    I2 = R0;
    R0 = DM(0, I2);
    R1 = 4;
    COMP(R0, R1);
    IF LT JUMP _wt_scan_hold;
    R1 = 5;
    COMP(R0, R1);
    IF LT JUMP _wt_master_capable; // V5/V6/V7 all carry capability flags.
    R0 = DM(12, I2);
    R1 = 512;
    R0 = R0 AND R1;
    IF EQ JUMP _wt_scan_hold;
_wt_master_capable:
    R0 = DM(12, I2);
    R1 = 3;
    R0 = R0 AND R1;
    COMP(R0, R1);
    IF NE JUMP _wt_scan_hold;
    R0 = DM(20, I2);
    R1 = DM(242, I0);
    DM(242, I0) = R0;
    R2 = DM(258, I0);
    R3 = 1;
    DM(258, I0) = R3;
    R4 = DM(13, I2);
    R5 = DM(259, I0);
    DM(259, I0) = R4;
    COMP(R4, R5);
    IF NE JUMP _wt_scan_observed;
    R2 = PASS R2;
    IF EQ JUMP _wt_scan_observed;
    R0 = R0 - R1;
    R1 = 0;
    COMP(R0, R1);
    IF LT JUMP _wt_scan_hold;
    R1 = 21600000;
    COMP(R0, R1);
    IF GT JUMP _wt_scan_hold;
    F0 = FLOAT R0;
    F1 = 0.000000002893518519; // ticks / (16quarters×21600000)
    F0 = F0 * F1;
    R2 = DM(3, I1);
    R2 = R2 - 1;
    R3 = 1;
    R3 = LSHIFT R3 BY R2;
    F1 = FLOAT R3;
    F0 = F0 * F1;
    JUMP _wt_scan_advance;
_wt_scan_hold:
    R0 = 0;
    DM(258, I0) = R0;
_wt_scan_observed:
    F0 = 0.0;
_wt_scan_advance:
    F1 = DM(239, I0);
    F0 = F0 + F1;
    R2 = TRUNC F0;
    DM(_wt_scan_wraps) = R2;
    F2 = FLOAT R2;
    F0 = F0 - F2;
    DM(239, I0) = F0;
    // Triangle in [-1,1], then smooth sine-like easing or random interpolation.
    F1 = 0.5;
    F0 = F0 - F1;
    F0 = ABS F0;
    F1 = 4.0;
    F0 = F0 * F1;
    F1 = 1.0;
    F0 = F0 - F1;
    R6 = DM(4, I1);
    R7 = 1;
    COMP(R6, R7);
    IF EQ JUMP _wt_scan_shape_ready;
    // sin(pi/2 * triangle), ninth order (<4e-6 endpoint error).
    F1 = F0 * F0;
    F2 = 0.0001604411848;
    F2 = F2 * F1;
    F3 = -0.004681754136;
    F2 = F2 + F3;
    F2 = F2 * F1;
    F3 = 0.07969262625;
    F2 = F2 + F3;
    F2 = F2 * F1;
    F3 = -0.6459640975;
    F2 = F2 + F3;
    F2 = F2 * F1;
    F3 = 1.570796327;
    F2 = F2 + F3;
    F0 = F0 * F2;
    R7 = 2;
    COMP(R6, R7);
    IF NE JUMP _wt_scan_shape_ready;
    // Advance every elapsed cycle, including exact/multiple master-clock
    // cycles whose fractional phase does not decrease. At most four cycles
    // can pass the validated quarter-note delta at the fastest division.
    R6 = DM(_wt_scan_wraps);
    R6 = PASS R6;
    IF EQ JUMP _wt_random_ready;
_wt_random_advance:
    R0 = DM(244, I0);
    R1 = 1664525;
    R0 = R0 * R1 (SSI);
    R1 = 1013904223;
    R0 = R0 + R1;
    DM(244, I0) = R0;
    R0 = LSHIFT R0 BY -8;
    F2 = FLOAT R0;
    F3 = 0.0000001192092896;
    F2 = F2 * F3;
    F3 = 1.0;
    F2 = F2 - F3;
    R0 = DM(246, I0);
    DM(245, I0) = R0;
    DM(246, I0) = F2;
    R6 = R6 - 1;
    IF NE JUMP _wt_random_advance;
_wt_random_ready:
    F1 = DM(239, I0);
    DM(243, I0) = F1;
    F2 = F1 * F1;
    F3 = 2.0;
    F3 = F3 * F1;
    F4 = 3.0;
    F3 = F4 - F3;
    F2 = F2 * F3;
    F0 = DM(246, I0);
    F3 = DM(245, I0);
    F0 = F0 - F3;
    F0 = F0 * F2;
    F0 = F0 + F3;
_wt_scan_shape_ready:
    R6 = DM(2, I1);
    F1 = FLOAT R6;
    F2 = 0.035;
    F1 = F1 * F2;
    F0 = F0 * F1;
    F1 = DM(247, I0);
    DM(_wt_scan_start) = F1;
    DM(247, I0) = F0;
    F0 = F0 - F1;
    F1 = 0.03125;
    F0 = F0 * F1;
    DM(_wt_scan_step) = F0;
    F0 = DM(233, I0);
    DM(_wt_position) = F0;
    RTS;

// REPLACE keeps old timbre until its last tail sample, then invalidates
// ownership before a new generation can reuse its low token serials.
.GLOBAL _wt_finish;
_wt_finish:
    R0 = DM(_wt_state);
    I0 = R0;
    R0 = DM(263, I0);
    R0 = PASS R0;
    IF EQ RTS;
    R0 = DM(136, I0);
    R0 = PASS R0;
    IF NE RTS;
    R2 = 6;
_wt_finish_slots:
    R0 = DM(0, I0);
    R0 = PASS R0;
    IF NE RTS;
    MODIFY(I0, 8) (NW);
    R2 = R2 - 1;
    IF NE JUMP _wt_finish_slots;
    R0 = DM(_wt_state);
    I0 = R0;
    R0 = 0;
    DM(263, I0) = R0;
    MODIFY(I0, 200) (NW);
    R2 = 32;
_wt_finish_aux:
    DM(I0, M6) = R0;
    R2 = R2 - 1;
    IF NE JUMP _wt_finish_aux;
    MODIFY(I0, 16) (NW);
    R2 = 8;
_wt_finish_expression:
    DM(I0, M6) = R0;
    R2 = R2 - 1;
    IF NE JUMP _wt_finish_expression;
    RTS;

// SYNC shares the wavetable voice buffer, tuned master phase and stock AMP
// path. It has no table history and no free-running slave state.
_sync_prepare:
    DM(_wt_enabled) = R1;
    R0 = 1;
    DM(_wt_pure) = R0;
    R0 = 0;
    DM(_wt_pm_active) = R0;
    DM(_sync_advanced) = R0;
    R0 = DM(16,I2);
    R0 = FEXT R0 BY 25:1;
    DM(_sync_extended) = R0;
    R0 = PASS R0;
    IF EQ JUMP _sync_old_bank;
    R0 = DM(16,I2);
    R0 = FEXT R0 BY 24:1;
    R0 = PASS R0;
    IF NE CALL _sync_waveforms;
    JUMP _sync_bank;
_sync_old_bank:
    DM(_sync_shape) = R0;
    DM(_sync_window_target) = R0;
    DM(_sync_window_start) = R0;
    RTS;

// Direct CPSB high-word fields. Pulse widths outside pulse modes are parked.
// A neutral saw reset with sine/triangle retains the original render path.
_sync_waveforms:
    R0 = DM(16,I2);
    R0 = FEXT R0 BY 16:2;
    DM(_sync_carrier) = R0;
    R1 = DM(18,I2);
    R1 = LSHIFT R1 BY -16;
    R6 = DM(26,I2);
    R6 = LSHIFT R6 BY -16;
    R3 = 768;
    R6 = R6 - R3;
    R3 = LSHIFT R0 BY -1;
    R3 = R3 OR R1;
    R3 = R3 OR R6;
    IF EQ RTS;
    DM(_sync_advanced) = R3;
    F0 = 1.0;
    R1 = PASS R1;
    IF EQ JUMP _sync_source_width;
    R0 = DM(19,I2);
    R0 = LSHIFT R0 BY -16;
    F0 = FLOAT R0;
    F1 = 0.01;
    F0 = F0 * F1;
_sync_source_width:
    DM(_sync_source_pw) = F0;
    R0 = DM(20,I2);
    R0 = LSHIFT R0 BY -16;
    F0 = FLOAT R0;
    F1 = 0.01;
    F0 = F0 * F1;
    DM(_sync_carrier_pw) = F0;
    // Center the pulse on its falling edge so a low carrier ratio cannot
    // trap every reset interval on a constant part of the pulse.
    F1 = 0.5;
    R2 = DM(_sync_carrier);
    R3 = 3;
    COMP(R2,R3);
    IF EQ F1 = PASS F0;
    DM(_sync_phase_center) = F1;
    F1 = 1.0;
    F1 = F1 - F0;
    F1 = MAX(F0,F1);
    F2 = RECIPS F1;
    F0 = F1 * F2;
    F1 = 2.0;
    F0 = F1 - F0;
    F2 = F2 * F0;
    DM(_sync_pulse_gain) = F2;
    // Interpolate the existing pitch-angle table once for the entire block.
    // Whole semitones use the exact rotation frequency of that MIDI note.
    R0 = ASHIFT R6 BY -6;
    R1 = 60;
    R0 = R0 + R1;
    R0 = LSHIFT R0 BY 2;
    R1 = _cp_angles;
    R0 = R0 + R1;
    I1 = R0;
    F0 = DM(0,I1);
    F1 = DM(1,I1);
    F1 = F1 - F0;
    R2 = FEXT R6 BY 0:6;
    F2 = FLOAT R2;
    F3 = 0.015625;
    F2 = F2 * F3;
    F1 = F1 * F2;
    F0 = F0 + F1;
    F1 = 29.199889;
    F0 = F0 * F1;
    R6 = PASS R6;
    F1 = 1.0;
    IF EQ F0 = PASS F1;
    DM(_sync_detune) = F0;
    RTS;

// atan2(F0,F1)/(2pi), normalized to [0,1). Range reduction confines the
// Taylor series to |z|<=tan(pi/8); 13th order keeps error below float32 noise.
// Scratch R0..7. Two Newton reciprocal refinements avoid seed precision error.
_wt_atan:
    R6 = PASS R0;
    R7 = PASS R1;
    F0 = ABS F0;
    F1 = ABS F1;
    F2 = MIN(F0, F1);
    F3 = MAX(F0, F1);
    F4 = RECIPS F3;
    F5 = F3 * F4;
    F0 = 2.0;
    F5 = F0 - F5;
    F4 = F4 * F5;
    F5 = F3 * F4;
    F5 = F0 - F5;
    F4 = F4 * F5;
    F2 = F2 * F4;
    F5 = 0.0;
    F3 = 0.4142135624;
    COMP(F2, F3);
    IF LE JUMP _wt_atan_poly;
    F3 = 1.0;
    F4 = F2 + F3;
    F2 = F2 - F3;
    F0 = RECIPS F4;
    F1 = F4 * F0;
    F3 = 2.0;
    F1 = F3 - F1;
    F0 = F0 * F1;
    F1 = F4 * F0;
    F1 = F3 - F1;
    F0 = F0 * F1;
    F2 = F2 * F0;
    F5 = 0.7853981634;
_wt_atan_poly:
    F3 = F2 * F2;
    F4 = 0.07692307692;
    F4 = F4 * F3;
    F0 = -0.09090909091;
    F4 = F4 + F0;
    F4 = F4 * F3;
    F0 = 0.1111111111;
    F4 = F4 + F0;
    F4 = F4 * F3;
    F0 = -0.1428571429;
    F4 = F4 + F0;
    F4 = F4 * F3;
    F0 = 0.2;
    F4 = F4 + F0;
    F4 = F4 * F3;
    F0 = -0.3333333333;
    F4 = F4 + F0;
    F4 = F4 * F3;
    F0 = 1.0;
    F4 = F4 + F0;
    F4 = F4 * F2;
    F4 = F4 + F5;
    F0 = ABS F6;
    F1 = ABS F7;
    COMP(F0, F1);
    F0 = 1.570796327;
    IF GT F4 = F0 - F4;
    F7 = PASS F7;
    F0 = 3.141592654;
    IF LT F4 = F0 - F4;
    F6 = PASS F6;
    F0 = 6.283185307;
    IF LT F4 = F0 - F4;
    F0 = 0.1591549431;
    F0 = F4 * F0;
    RTS;

_wt_begin_slot:
    R0 = DM(_wt_enabled);
    R0 = PASS R0;
    IF EQ RTS;
    CALL _wt_save_regs;
    CALL _wt_slot;
    CALL _wt_restore_regs;
    RTS;
_wt_slot:
    R0 = 0;
    DM(_wt_is_new) = R0;
    DM(_wt_pm_parent) = R0;
    R0 = DM(_wt_source_start);
    DM(_wt_source_cursor) = R0;
    R0 = DM(_wt_table_start);
    DM(_wt_table_cursor) = R0;
    R0 = DM(_wt_scan_start);
    DM(_wt_scan_cursor) = R0;
    R0 = I0;
    DM(_wt_slot_address) = R0;
    R0 = DM(1, I0);
    DM(_wt_gate) = R0;
    R1 = 4;
    R0 = R0 AND R1;
    R0 = LSHIFT R0 BY 6;
    DM(_wt_lane) = R0;
    R0 = DM(_wt_state);
    R1 = 544;
    R0 = R0 + R1;
    R1 = I0;
    COMP(R0, R1);
    IF NE JUMP _wt_lane_ready;
    R0 = 256;
    DM(_wt_lane) = R0;
_wt_lane_ready:
    F0 = PASS F2;
    F1 = PASS F3;
    CALL _wt_atan;
    DM(_wt_phase) = F0;
    R0 = DM(_wt_r4);
    R1 = DM(_wt_r5);
    CALL _wt_atan;
    DM(_wt_increment) = F0;
    R0 = DM(_wt_enabled);
    R1 = 4;
    COMP(R0,R1);
    IF EQ RTS;
    // PM broadens every carrier harmonic; resolve its conservative frequency
    // bound after ownership is known, immediately before the mip selection.
    JUMP _wt_mip_later;
_wt_choose_mip:
    // Mip starts filtering at .20/H cycles/sample and reaches the next
    // level by .40/H. The richer band is gone well before Nyquist.
    I1 = _wt_mip_sizes;
    I2 = _wt_mip_offsets;
    R6 = 0;
    F1 = 64.0;
_wt_mip_find:
    F2 = F0 * F1;
    F3 = 0.4;
    COMP(F2, F3);
    IF LT JUMP _wt_mip_found;
    R6 = R6 + 1;
    MODIFY(I1, 1) (NW);
    MODIFY(I2, 1) (NW);
    F3 = 0.5;
    F1 = F1 * F3;
    R7 = 6;
    COMP(R6, R7);
    IF LT JUMP _wt_mip_find;
_wt_mip_found:
    R0 = DM(0, I1);
    F0 = FLOAT R0;
    DM(_wt_size_a) = F0;
    R0 = DM(0, I2);
    DM(_wt_offset_a) = R0;
    R0 = DM(1, I1);
    F0 = FLOAT R0;
    DM(_wt_size_b) = F0;
    R0 = DM(1, I2);
    DM(_wt_offset_b) = R0;
    F0 = 0.2;
    F2 = F2 - F0;
    F0 = 5.0;
    F2 = F2 * F0;
    F0 = 0.0;
    F2 = MAX(F2, F0);
    F0 = 1.0;
    F2 = MIN(F2, F0);
    DM(_wt_mip_mix) = F2;
    RTS;
_wt_mip_later:
    // Resolve token history; prune only records no longer sounding anywhere.
    R0 = DM(_wt_slot_address);
    I0 = R0;
    R8 = DM(0, I0);
    R0 = DM(_wt_state);
    I1 = R0;
    MODIFY(I1, 200) (NW);
    R2 = 8;
    R3 = 0;
_wt_find_token:
    R0 = DM(0, I1);
    COMP(R0, R8);
    IF NE JUMP _wt_token_not_match;
    R0 = DM(2, I1);
    R1 = 256;
    R0 = R0 AND R1;
    R1 = DM(_wt_lane);
    COMP(R0, R1);
    IF EQ JUMP _wt_resolve_parent;
    R0 = DM(0, I1);
_wt_token_not_match:
    R0 = PASS R0;
    IF NE JUMP _wt_token_next;
    R3 = I1;
_wt_token_next:
    MODIFY(I1, 4) (NW);
    R2 = R2 - 1;
    IF NE JUMP _wt_find_token;
    R3 = PASS R3;
    IF NE JUMP _wt_new_token;
    R0 = DM(_wt_state);
    I1 = R0;
    MODIFY(I1, 200) (NW);
    R2 = 8;
_wt_find_stale:
    R9 = DM(0, I1);
    R7 = DM(2, I1);
    R0 = 256;
    R7 = R7 AND R0;
    R0 = DM(_wt_state);
    I2 = R0;
    R10 = 6;
_wt_token_liveness:
    R0 = DM(0, I2);
    COMP(R0, R9);
    IF NE JUMP _wt_liveness_next;
    R0 = DM(1, I2);
    R1 = 4;
    R0 = R0 AND R1;
    R0 = LSHIFT R0 BY 6;
    COMP(R0, R7);
    IF EQ JUMP _wt_record_next;
_wt_liveness_next:
    MODIFY(I2, 8) (NW);
    R10 = R10 - 1;
    IF NE JUMP _wt_token_liveness;
    R0 = DM(_wt_state);
    I2 = R0;
    R0 = DM(136, I2);
    COMP(R0, R9);
    IF NE JUMP _wt_use_stale;
    R0 = 256;
    COMP(R7, R0);
    IF NE JUMP _wt_use_stale;
_wt_record_next:
    MODIFY(I1, 4) (NW);
    R2 = R2 - 1;
    IF NE JUMP _wt_find_stale;
    // Eight records for seven sounding groups always leave a reclaimable one.
_wt_use_stale:
    R3 = I1;
_wt_new_token:
    R0 = 1;
    DM(_wt_is_new) = R0;
    I1 = R3;
    DM(0, I1) = R8;
    R0 = 0;
    DM(1, I1) = R0;
    DM(3, I1) = R0;
    R0 = DM(_wt_lane);
    R1 = 32;
    R0 = R0 OR R1;
    DM(2, I1) = R0;
    // A reused WT record also invalidates its independent PM history
    // and restarts its FOLD DC estimate.
    R0 = I1;
    CALL _wt_pm_address;
    R0 = 0;
    DM(0,I2) = R0;
    DM(5,I2) = R0;
_wt_find_route:
    R0 = DM(_wt_state);
    I2 = R0;
    MODIFY(I2, 73) (NW);
    R2 = 10;
_wt_route:
    R0 = DM(0, I2);
    COMP(R0, R8);
    IF EQ JUMP _wt_route_found;
    MODIFY(I2, 2) (NW);
    R2 = R2 - 1;
    IF NE JUMP _wt_route;
    JUMP _wt_resolve_parent;
_wt_route_found:
    R0 = DM(1, I2);
    R0 = FEXT R0 BY 0:6;
    R1 = DM(_wt_lane);
    R0 = R0 OR R1;
    DM(2, I1) = R0;
_wt_resolve_parent:
    // The active arp articulates its parent's evolving timbre even while its
    // amplitude gate releases. Shared tails retain their captured history.
    R0 = DM(_wt_slot_address);
    R1 = DM(_wt_state);
    R2 = 544;
    R1 = R1 + R2;
    COMP(R0, R1);
    IF NE JUMP _wt_token_ready;
    R0 = DM(_wt_state);
    I2 = R0;
    R9 = DM(155, I2);
    R2 = 4;
_wt_parent_gate:
    R0 = DM(0, I2);
    COMP(R0, R9);
    IF EQ JUMP _wt_parent_gate_found;
    MODIFY(I2, 8) (NW);
    R2 = R2 - 1;
    IF NE JUMP _wt_parent_gate;
    JUMP _wt_token_ready;
_wt_parent_gate_found:
    R0 = DM(1, I2);
    DM(_wt_gate) = R0;
    R0 = DM(_wt_state);
    I2 = R0;
    MODIFY(I2, 200) (NW);
    R2 = 8;
_wt_parent:
    R0 = DM(0, I2);
    COMP(R0, R9);
    IF NE JUMP _wt_parent_next;
    R0 = DM(2, I2);
    R1 = 256;
    R0 = R0 AND R1;
    IF EQ JUMP _wt_parent_found;
_wt_parent_next:
    MODIFY(I2, 4) (NW);
    R2 = R2 - 1;
    IF NE JUMP _wt_parent;
    JUMP _wt_token_ready;
_wt_parent_found:
    R0 = I2;
    DM(_wt_pm_parent) = R0;
    R0 = DM(3, I2);
    DM(1, I1) = R0;
    R0 = DM(2, I2);
    R1 = 256;
    R0 = R0 OR R1;
    DM(2, I1) = R0;
    R0 = I2;
    R1 = DM(_wt_state);
    R0 = R0 - R1;
    R1 = 800;
    R0 = R0 - R1;
    R0 = LSHIFT R0 BY -2;
    R1 = _wt_expr_starts;
    R0 = R0 + R1;
    I2 = R0;
    R2 = DM(0, I2);
    R0 = I1;
    R1 = DM(_wt_state);
    R0 = R0 - R1;
    R1 = 800;
    R0 = R0 - R1;
    R0 = LSHIFT R0 BY -2;
    R1 = DM(_wt_state);
    R0 = R0 + R1;
    I2 = R0;
    DM(248, I2) = R2;
    R0 = 0;
    DM(_wt_is_new) = R0;
_wt_token_ready:
    R0 = I1;
    DM(_wt_aux) = R0;
    R0 = DM(1, I1);
    DM(_wt_env) = R0;
    R0 = DM(2, I1);
    R0 = FEXT R0 BY 0:6;
    R1 = 32;
    COMP(R0, R1);
    R1 = 0;
    IF GE JUMP _wt_wheel_ready;
    R0 = LSHIFT R0 BY 2;
    R1 = DM(_wt_state);
    R0 = R0 + R1;
    I2 = R0;
    R1 = DM(264, I2);
_wt_wheel_ready:
    DM(_wt_pm_wheel) = R1;
    F0 = FLOAT R1;
    F1 = 0.0005511811024; // wheel/127 ×7/100
    F0 = F0 * F1;
    I1 = _wt_controls;
    R4 = DM(11, I1);
    R5 = 100;
    R4 = R4 - R5;
    F1 = FLOAT R4;
    F0 = F0 * F1;
    F2 = DM(_wt_position);
    F0 = F0 + F2;
    F2 = DM(_wt_r6); // normalized velocity
    R4 = DM(10, I1);
    R4 = R4 - R5;
    F1 = FLOAT R4;
    F3 = 0.07;
    F1 = F1 * F3;
    F1 = F1 * F2;
    F0 = F0 + F1;
    // Smooth expression edits per owner, then interpolate every sample.
    R2 = DM(_wt_aux);
    R3 = DM(_wt_state);
    R2 = R2 - R3;
    R3 = 800;
    R2 = R2 - R3;
    R2 = LSHIFT R2 BY -2; // aux record byte stride16 -> position byte stride4
    R3 = DM(_wt_state);
    R2 = R2 + R3;
    I2 = R2;
    F1 = DM(248, I2);
    R4 = DM(_wt_is_new);
    R4 = PASS R4;
    IF NE R1 = R0;
    DM(_wt_note_position) = F1;
    // Also publish a new owner's initial expression for a same-block arp.
    R3 = DM(_wt_aux);
    R4 = DM(_wt_state);
    R3 = R3 - R4;
    R4 = 800;
    R3 = R3 - R4;
    R3 = LSHIFT R3 BY -2;
    R4 = _wt_expr_starts;
    R3 = R3 + R4;
    I0 = R3;
    DM(0, I0) = F1;
    F0 = F0 - F1;
    F2 = 0.0327838995;
    F0 = F0 * F2;
    F1 = F1 + F0;
    DM(248, I2) = F1;
    F1 = 0.03125;
    F0 = F0 * F1;
    DM(_wt_position_step) = F0;
    R1 = 100;
    R0 = DM(7, I1);
    R0 = R0 - R1;
    F0 = FLOAT R0;
    F1 = 0.07;
    F0 = F0 * F1;
    DM(_wt_env_amount) = F0;
    R0 = DM(_wt_gate);
    R1 = 3;
    R0 = R0 AND R1;
    R1 = 1;
    COMP(R0, R1);
    IF EQ JUMP _wt_env_attack;
    R0 = DM(9, I1);
    R0 = LSHIFT R0 BY 3;
    R1 = _cp_envelopes;
    R0 = R0 + R1;
    I1 = R0;
    R0 = DM(1, I1);
    JUMP _wt_env_step_ready;
_wt_env_attack:
    R0 = DM(8, I1);
    R0 = LSHIFT R0 BY 3;
    R1 = _cp_envelopes;
    R0 = R0 + R1;
    I1 = R0;
    R0 = DM(0, I1);
_wt_env_step_ready:
    DM(_wt_env_step) = R0;
    CALL _wt_pm_slot;
    F0 = DM(_wt_pm_frequency);
    CALL _wt_choose_mip;
    RTS;

// A centered odd slave has zero DC at fractional ratios. At phase zero its
// jump is twice the shaped sine at half the ratio. A two-sample polynomial
// BLEP corrects it. An integer ratio has no reset discontinuity.
_sync_render:
    R0 = DM(_sync_extended);
    R0 = PASS R0;
    IF EQ JUMP _sync_plain_amount;
    R0 = DM(_wt_slot_address);
    I0 = R0;
    CALL _sync_note;
    R0 = I0;
    R1 = 184; // word 46 of the note's history: FOLD DC
    R0 = R0 + R1;
    DM(_cp_fold_dc) = R0;
    JUMP _sync_master;
_sync_plain_amount:
    // Without a note history FOLD keeps its DC.
    R0 = 0;
    DM(_cp_fold_dc) = R0;
    F11 = DM(_sync_amount_start);
    F12 = DM(_sync_amount_end);
_sync_master:
    F8 = DM(_wt_phase);
    F9 = DM(_wt_increment);
    F4 = 0.5;
    F15 = 1.0;
    F0 = 0.0000001;
    F1 = MAX(F9,F0);
    F10 = RECIPS F1;
    F0 = F1 * F10;
    F2 = 2.0;
    F0 = F2 - F0;
    F10 = F10 * F0;
    F0 = F1 * F10;
    F0 = F2 - F0;
    F10 = F10 * F0;
    F0 = 0.4;
    F1 = F0 * F10;
    F1 = MAX(F1,F15); // slave below 0.4 cycles/sample unless master exceeds it
    F0 = 7.0;
    F11 = F11 * F0;
    F12 = F12 * F0;
    F11 = F11 + F15;
    F12 = F12 + F15;
    R0 = DM(_sync_advanced);
    R0 = PASS R0;
    IF EQ JUMP _sync_ratio_limit;
    F0 = DM(_sync_detune);
    F11 = F11 * F0;
    F12 = F12 * F0;
_sync_ratio_limit:
    F11 = MIN(F11,F1);
    F12 = MIN(F12,F1);
    // Round triangle: 0.9*sin(x) - 0.1*sin(3x), normalized to unit peak.
    // Fade its third partial out from .40 to .45 cycles/sample, using the
    // higher slave endpoint so even a quickly sweeping block stays bounded.
    R0 = DM(_sync_shape);
    R0 = PASS R0;
    IF EQ JUMP _sync_shape_ready;
    F0 = MAX(F11,F12);
    F0 = F0 * F9;
    F1 = 3.0;
    F0 = F0 * F1;
    F1 = 0.45;
    F0 = F1 - F0;
    F1 = 20.0;
    F0 = F0 * F1;
    F1 = 0.0;
    F0 = MAX(F0,F1);
    F0 = MIN(F0,F15);
    F1 = DM(_sync_shape);
    F0 = F0 * F1;
    F1 = 0.4;
    F0 = F0 * F1;
_sync_shape_ready:
    DM(_sync_third) = F0;
    R0 = DM(_sync_advanced);
    R0 = PASS R0;
    IF NE JUMP _sync_advanced_block;
    F0 = F4 * F11;
    CALL _sync_slave;
    F13 = PASS F0;
    F0 = F4 * F12;
    CALL _sync_slave;
    F14 = F0 - F13;
    F12 = F12 - F11;
    F0 = 0.03125;
    F12 = F12 * F0;
    F14 = F14 * F0;
    F5 = F15 - F9;
    F7 = 0.0;
    I0 = _wt_blk;
    MODIFY(I0,4) (NW);
    LCNTR = 32, DO _sync_last UNTIL LCE;
    F8 = F8 + F9;
    COMP(F8,F15);
    IF GE F8 = F8 - F15;
    F11 = F11 + F12;
    F13 = F13 + F14;
    F0 = F8 - F4;
    F0 = F0 * F11;
    F0 = F0 + F4;
    CALL _sync_slave;
    F6 = PASS F0;
    F0 = F8 * F10;
    F0 = F15 - F0;
    F0 = MAX(F0,F7);
    F1 = F8 - F5;
    F1 = MAX(F1,F7);
    F1 = F1 * F10;
    F0 = F0 * F0;
    F1 = F1 * F1;
    F1 = F1 - F0;
    F1 = F13 * F1;
    F0 = F6 + F1;
_sync_last:
    DM(I0,M4) = F0;
_sync_window:
    R0 = DM(_cp_fold_active);
    R0 = PASS R0;
    IF EQ JUMP _sync_apply_window;
    // F11 is the final ratio and F12 its per-sample step. Taper using the
    // largest slave frequency of the block, with at least the master rate.
    F0 = 32.0;
    F0 = F12 * F0;
    F0 = F11 - F0;
    F0 = MAX(F0,F11);
    F0 = F0 * F9;
    F0 = MAX(F0,F9);
    CALL _wt_fold_carrier;
    F9 = DM(_wt_increment);
    F15 = 1.0;
_sync_apply_window:
    // Multiply the corrected master cycle by 1 - w*(2p-1)^2. The window
    // is symmetric, preserving zero DC. Slew edits across the full block.
    F11 = DM(_sync_window_start);
    F12 = DM(_sync_window_target);
    R0 = R11 OR R12;
    IF EQ RTS;
    F12 = F12 - F11;
    F0 = 0.03125;
    F12 = F12 * F0;
    F8 = DM(_wt_phase);
    I0 = _wt_blk;
    MODIFY(I0,4) (NW);
    LCNTR = 32, DO _sync_window_last UNTIL LCE;
    F8 = F8 + F9;
    COMP(F8,F15);
    IF GE F8 = F8 - F15;
    F11 = F11 + F12;
    F1 = F8 + F8;
    F1 = F1 - F15;
    F1 = F1 * F1;
    F1 = F1 * F11, F0 = DM(I0,M5);
    F1 = F15 - F1;
    F0 = F0 * F1;
_sync_window_last:
    DM(I0,M4) = F0;
    RTS;

// Use the same curve for the sample and its reset jump. TRI's fundamental
// and third harmonic share one sine lookup via sin(3x) = 3s - 4s^3.
_sync_slave:
    R1 = DM(_sync_third);
    R1 = PASS R1;
    IF EQ JUMP _fm_sine;
    CALL _fm_sine;
    F1 = DM(_sync_third);
    F2 = F0 * F0;
    F2 = F2 - F15;
    F2 = F2 * F1;
    F2 = F2 * F0;
    F0 = F0 + F2;
    RTS;

// New waveforms still reconstruct phase from the stock master's rotation.
// A saw resets once; a square adds a second reset at its pulse width.
// Center the carrier in each reset interval, including unequal intervals.
_sync_advanced_block:
    F12 = F12 - F11;
    F0 = 0.03125;
    F12 = F12 * F0;
    F13 = DM(_sync_source_pw);
    F14 = F15 - F13;
    F14 = PASS F14;
    IF EQ F14 = PASS F15;
    R0 = 0;
    DM(_sync_dc) = R0;
    R2 = DM(_sync_carrier);
    R3 = 3;
    COMP(R2,R3);
    IF EQ CALL _sync_pulse_mean;
    I0 = _wt_blk;
    MODIFY(I0,4) (NW);
    LCNTR = 32, DO _sync_advanced_last UNTIL LCE;
    F8 = F8 + F9;
    COMP(F8,F15);
    IF GE F8 = F8 - F15;
    F11 = F11 + F12;
    CALL _sync_advanced_sample;
_sync_advanced_last:
    DM(I0,M4) = F0;
    JUMP _sync_window;

_sync_advanced_sample:
    F6 = PASS F13;
    F7 = 0.0;
    COMP(F8,F13);
    IF GE F6 = PASS F15;
    IF GE F7 = PASS F13;
    F0 = F6 + F7;
    F0 = F0 * F4;
    F0 = F8 - F0;
    F0 = F0 * F11;
    F1 = DM(_sync_phase_center);
    F0 = F0 + F1;
    R2 = DM(_sync_carrier);
    R3 = 2;
    COMP(R2,R3);
    IF GE JUMP _sync_advanced_edges;
    CALL _sync_slave;
    F6 = PASS F0;
    JUMP _sync_reset_edges;

_sync_advanced_edges:
    // Bounds in carrier cycles suppress natural edges beyond a reset.
    F1 = F8 - F7;
    F2 = F6 - F8;
    F1 = F1 * F11;
    F2 = F2 * F11;
    DM(_sync_before) = F1;
    DM(_sync_after) = F2;
    F1 = RECIPS F11;
    F2 = F11 * F1;
    F3 = 2.0;
    F2 = F3 - F2;
    F1 = F1 * F2;
    F1 = F1 * F10;
    DM(_sync_inverse_carrier) = F1;
    CALL _sync_phase_wrap;
    F5 = PASS F0;
    CALL _sync_discontinuous;
    F6 = PASS F0;
    R0 = DM(_sync_carrier);
    R1 = 2;
    COMP(R0,R1);
    IF EQ JUMP _sync_saw_edge;
    F0 = 0.0;
    F1 = DM(_sync_pulse_gain);
    F1 = F1 * F4;
    CALL _sync_natural_blep;
    F6 = F6 + F0;
    F0 = DM(_sync_carrier_pw);
    F1 = DM(_sync_pulse_gain);
    F1 = F1 * F4;
    F1 = -F1;
    JUMP _sync_correct_edge;
_sync_saw_edge:
    F0 = 0.0;
    F1 = -1.0;
_sync_correct_edge:
    CALL _sync_natural_blep;
    F6 = F6 + F0;

_sync_reset_edges:
    F0 = 0.0;
    F3 = PASS F14;
    F5 = PASS F13;
    CALL _sync_reset_blep;
    F6 = F6 + F0;
    COMP(F13,F15);
    IF EQ JUMP _sync_sample_ready;
    F0 = PASS F13;
    F3 = PASS F13;
    F5 = PASS F14;
    CALL _sync_reset_blep;
    F6 = F6 + F0;
_sync_sample_ready:
    F0 = DM(_sync_dc);
    F0 = F6 - F0;
    RTS;

// A carrier edge is present only if it lands strictly inside the current
// reset segment. The reset kernel accounts for coincident edges.
_sync_natural_blep:
    F0 = F5 - F0;
    F2 = -F4;
    COMP(F0,F4);
    IF GT F0 = F0 - F15;
    COMP(F0,F2);
    IF LT F0 = F0 + F15;
    F2 = DM(_sync_before);
    COMP(F0,F2);
    IF GE JUMP _sync_blep_zero;
    F2 = DM(_sync_after);
    F2 = -F2;
    COMP(F0,F2);
    IF LE JUMP _sync_blep_zero;
    F2 = DM(_sync_inverse_carrier);
    F0 = F0 * F2;
    JUMP _sync_blep;

// F0 reset position, F3 preceding interval length, F5 next interval length.
// Read the two one-sided carrier values only within one sample of the edge.
_sync_reset_blep:
    F1 = F8 - F0;
    F2 = -F4;
    COMP(F1,F4);
    IF GT F1 = F1 - F15;
    COMP(F1,F2);
    IF LT F1 = F1 + F15;
    F7 = F1 * F10;
    F2 = ABS F7;
    COMP(F2,F15);
    IF GE JUMP _sync_blep_zero;
    F0 = F3 * F11;
    F0 = F0 * F4;
    F1 = DM(_sync_phase_center);
    F0 = F0 + F1;
    F1 = 0.000001;
    F0 = F0 - F1;
    CALL _sync_wave_raw;
    F1 = F5 * F11;
    F1 = F1 * F4;
    F2 = DM(_sync_phase_center);
    F1 = F2 - F1;
    F5 = PASS F0;
    F2 = 0.000001;
    F0 = F1 + F2;
    CALL _sync_wave_raw;
    F1 = F0 - F5;
    F1 = F1 * F4;
    F0 = PASS F7;
_sync_blep:
    // F0 signed sample distance and F1 half the signed step.
    F2 = ABS F0;
    F2 = F15 - F2;
    F3 = 0.0;
    COMP(F2,F3);
    IF LE JUMP _sync_blep_zero;
    F2 = F2 * F2;
    F1 = F1 * F2;
    COMP(F0,F3);
    IF GE F1 = -F1;
    F0 = PASS F1;
    RTS;
_sync_blep_zero:
    F0 = 0.0;
    RTS;

// A pulse's ordinary zero-mean waveform can gain an offset when a reset
// truncates its cycle. Integrate the actual segments at the block ratio and
// subtract their held mean. The periodic integral is min(p,d)-p*d.
_sync_pulse_mean:
    F6 = 0.0;
    F7 = DM(_sync_carrier_pw);
    F0 = PASS F13;
    CALL _sync_pulse_interval;
    COMP(F13,F15);
    IF EQ JUMP _sync_pulse_mean_ready;
    F0 = PASS F14;
    CALL _sync_pulse_interval;
_sync_pulse_mean_ready:
    F0 = RECIPS F11;
    F1 = F11 * F0;
    F2 = 2.0;
    F1 = F2 - F1;
    F0 = F0 * F1;
    F1 = DM(_sync_pulse_gain);
    F0 = F0 * F1;
    F0 = F0 * F6;
    DM(_sync_dc) = F0;
    RTS;
_sync_pulse_interval:
    F3 = F0 * F11;
    F3 = F3 * F4;
    F0 = F7 + F3;
    CALL _sync_pulse_integral;
    F6 = F6 + F0;
    F0 = F7 - F3;
    CALL _sync_pulse_integral;
    F6 = F6 - F0;
    RTS;
_sync_pulse_integral:
    CALL _sync_phase_wrap;
    F1 = MIN(F0,F7);
    F2 = F0 * F7;
    F0 = F1 - F2;
    RTS;

// Carrier phase with no edge correction. Only F0..3 and I1 are scratch.
_sync_wave_raw:
    R2 = DM(_sync_carrier);
    R3 = 2;
    COMP(R2,R3);
    IF LT JUMP _sync_slave;
    CALL _sync_phase_wrap;
_sync_discontinuous:
    R2 = DM(_sync_carrier);
    R3 = 2;
    COMP(R2,R3);
    IF EQ JUMP _sync_saw_raw;
    F1 = DM(_sync_carrier_pw);
    F2 = -F1;
    COMP(F0,F1);
    IF LT F2 = F2 + F15;
    F1 = DM(_sync_pulse_gain);
    F0 = F2 * F1;
    RTS;
_sync_saw_raw:
    F0 = F0 + F0;
    F0 = F0 - F15;
    RTS;
_sync_phase_wrap:
    R2 = TRUNC F0;
    F1 = FLOAT R2;
    F0 = F0 - F1;
    F1 = 0.0;
    COMP(F0,F1);
    IF LT F0 = F0 + F15;
    RTS;

// Sync folds before WIND, while WT folds its mixed oscillator here.
_wt_fold:
    R0 = DM(_wt_enabled);
    R1 = 4;
    COMP(R0,R1);
    IF EQ RTS;
    R0 = DM(_wt_aux);
    CALL _wt_pm_address;
    R0 = I2;
    R1 = 20; // word 46: FOLD DC
    R0 = R0 + R1;
    DM(_cp_fold_dc) = R0;
    F0 = DM(_wt_pm_frequency);
_wt_fold_carrier:
    I1 = _wt_blk;
    MODIFY(I1,4) (NW);
    R1 = 32;
    F2 = 0.03125;
    JUMP _cp_fold_block;

// Wavetable rendering of one voice block (replaces the per-sample tick).
// The voice leaves its 32 pad-oscillator samples in word 4 of the 8-word
// records of _wt_blk; this routine replaces them with the wavetable output.
// Record: 0 frame byte offset, 1 envelope, 2 frame mix, 3 read phase,
// 4 audio, 5 table A sample, 6 table B sample, 7 unused. Record 32 pads the
// one-ahead loads of the last iteration. The passes keep every per-sample
// float operation and its operand order from the per-sample tick, so the
// output is bit-identical; only the schedule and the call overhead change.
// Needs M4 = 8 (record stride), M5 = 0, M6 = 1, L0..L2 = 0.
// Clobbers R0..R15, I0..I2.
_wt_render_block:
    R0 = DM(_wt_enabled);
    R1 = 4;
    COMP(R0,R1);
    IF EQ JUMP _sync_render;
    // Pass 1: scan cursor, note position, phase, envelope, frame position.
    F8 = DM(_wt_scan_cursor);
    F12 = DM(_wt_scan_step);
    F9 = DM(_wt_note_position);
    F13 = DM(_wt_position_step);
    F10 = DM(_wt_phase);
    F14 = DM(_wt_increment);
    F11 = DM(_wt_env);
    F15 = DM(_wt_env_step);
    F3 = DM(_wt_env_amount);
    F4 = 0.0;
    F5 = 1.0;
    F6 = 7.0;
    R7 = 2318; // frame stride in bytes
    I0 = _wt_blk;
    // Scan and note position sometimes stand still for a whole block. If
    // the envelope is also stationary or has zero position depth, its frame
    // and interpolation fraction are identical across the 32 records.
    R0 = R12 OR R13;
    IF NE JUMP _wt_control_moving;
    R0 = PASS R3;
    IF EQ JUMP _wt_control_fixed;
    R0 = PASS R15;
    IF NE JUMP _wt_control_moving;
_wt_control_fixed:
    F8 = F8 + F12;
    F9 = F9 + F13;
    F0 = F11 + F15;
    F0 = MAX(F0, F4);
    F0 = MIN(F0, F5);
    F0 = F0 * F3;
    F0 = F0 + F9;
    F0 = F0 + F8;
    F0 = MAX(F0, F4);
    F0 = MIN(F0, F6);
    R1 = TRUNC F0;
    F2 = FLOAT R1;
    F0 = F0 - F2;
    R1 = R1 * R7 (SSI);
    LCNTR = 32, DO _wt_control_fixed_last UNTIL LCE;
    F10 = F10 + F14;
    COMP(F10, F5);
    IF GE F10 = F10 - F5;
    F11 = F11 + F15, DM(3,I0) = F10;
    F11 = MAX(F11, F4), DM(2,I0) = F0;
    F11 = MIN(F11, F5);
    DM(1,I0) = F11;
_wt_control_fixed_last:
    DM(I0,M4) = R1;
    JUMP _wt_control_done;
_wt_control_moving:
    LCNTR = 32, DO _wt_control_last UNTIL LCE;
    F8 = F8 + F12;
    F9 = F9 + F13;
    F10 = F10 + F14;
    COMP(F10, F5);
    IF GE F10 = F10 - F5;
    F11 = F11 + F15;
    F11 = MAX(F11, F4);
    F11 = MIN(F11, F5);
    F0 = F11 * F3, DM(3,I0) = F10;
    F0 = F0 + F9, DM(1,I0) = F11;
    F0 = F0 + F8;
    F0 = MAX(F0, F4);
    F0 = MIN(F0, F6);
    R1 = TRUNC F0;
    F2 = FLOAT R1;
    F0 = F0 - F2;
    R1 = R1 * R7 (SSI), DM(2,I0) = F0;
_wt_control_last:
    DM(I0,M4) = R1;
_wt_control_done:
    DM(_wt_scan_cursor) = F8;
    DM(_wt_note_position) = F9;
    DM(_wt_phase) = F10;
    DM(_wt_read_phase) = F10;
    DM(_wt_env) = F11;
    DM(_wt_frame_mix) = F0;
    R1 = LSHIFT R1 BY -1;
    DM(_wt_frame) = R1;
    R0 = DM(_wt_aux);
    I1 = R0;
    DM(1,I1) = F11;
    // Pass 2: phase modulation of the read phase.
    R0 = DM(_wt_pm_active);
    R0 = PASS R0;
    IF NE CALL _wt_pm_block;
    // Pass 3: table reads. Each table's address is its mip offset and base
    // folded into one constant; integer sums are unchanged by reassociation.
    R0 = DM(_wt_offset_a);
    R0 = LSHIFT R0 BY 1;
    R1 = DM(_wt_offset_b);
    R1 = LSHIFT R1 BY 1;
    R2 = DM(_wt_table_base_a);
    R10 = R0 + R2;
    R11 = R1 + R2;
    R2 = DM(_wt_table_base_b);
    R12 = R0 + R2;
    R13 = R1 + R2;
    F8 = DM(_wt_size_a);
    F9 = DM(_wt_size_b);
    F6 = DM(_wt_mip_mix);
    I0 = _wt_blk;
    // The frame mix is zero in every sample (R2 = 1) when it is zero in the last one and nothing moved the frame
    // position in this block: no scan step, no position step, and no envelope step or no envelope amount.
    R2 = 0;
    R1 = DM(_wt_frame_mix);
    R3 = DM(_wt_scan_step);
    R1 = R1 OR R3;
    R3 = DM(_wt_position_step);
    R1 = R1 OR R3;
    IF NE JUMP _wt_frames_ready;
    R1 = DM(_wt_env_step);
    R1 = PASS R1;
    IF EQ JUMP _wt_frames_flat;
    R1 = DM(_wt_env_amount);
    R1 = PASS R1;
    IF NE JUMP _wt_frames_ready;
_wt_frames_flat:
    R2 = 1;
_wt_frames_ready:
    R0 = DM(_wt_table_base_b);
    R1 = DM(_wt_table_base_a);
    COMP(R0, R1);
    R0 = DM(I0,M4); // frame offset of record 0; each iteration loads the next
    IF EQ JUMP _wt_tables_one;
    R2 = PASS R2;
    IF NE JUMP _wt_tables_two_flat;
    LCNTR = 32, DO _wt_tables_two_last UNTIL LCE;
    F1 = DM(-5,I0); // read phase
    F2 = F8 * F1, F7 = DM(-6,I0); // frame mix
    R3 = TRUNC F2;
    F4 = FLOAT R3;
    F4 = F2 - F4;
    R3 = LSHIFT R3 BY 1;
    R14 = R3 + R0;
    F2 = F9 * F1;
    R3 = TRUNC F2;
    F5 = FLOAT R3;
    F5 = F2 - F5;
    R3 = LSHIFT R3 BY 1;
    R15 = R3 + R0;
    R1 = R14 + R10;
    R2 = R15 + R11, I1 = R1;
    I2 = R2;
    R3 = 16226; // final frame 7*1159 samples, as bytes: no read past the table
    COMP(R0, R3);
    IF EQ JUMP _wt_two_final;
    R0 = DM(M5,I1) (SWSE);
    R1 = DM(M6,I1) (SWSE);
    R2 = DM(M5,I2) (SWSE);
    R3 = DM(M6,I2) (SWSE);
    F0 = FLOAT R0;
    F1 = FLOAT R1;
    F2 = FLOAT R2;
    F3 = FLOAT R3;
    F1 = F1 - F0;
    F1 = F4 * F1;
    F0 = F1 + F0;
    F3 = F3 - F2;
    F3 = F5 * F3;
    F2 = F3 + F2;
    F2 = F2 - F0;
    F2 = F2 * F6;
    F0 = F2 + F0;
    DM(-3,I0) = F0; // first frame; the next frame follows
    MODIFY(I1,2318); // the next frame: 1159 samples of 2 bytes
    MODIFY(I2,2318);
    R0 = DM(M5,I1) (SWSE);
    R1 = DM(M6,I1) (SWSE);
    R2 = DM(M5,I2) (SWSE);
    R3 = DM(M6,I2) (SWSE);
    F0 = FLOAT R0;
    F1 = FLOAT R1;
    F2 = FLOAT R2;
    F3 = FLOAT R3;
    F1 = F1 - F0;
    F1 = F4 * F1;
    F0 = F1 + F0;
    F3 = F3 - F2;
    F3 = F5 * F3;
    F2 = F3 + F2;
    F2 = F2 - F0;
    F2 = F2 * F6;
    F0 = F2 + F0;
    F1 = DM(-3,I0);
    F0 = F0 - F1;
    F0 = F0 * F7;
    F0 = F0 + F1;
    DM(-3,I0) = F0;
    R1 = R14 + R12;
    R2 = R15 + R13, I1 = R1;
    I2 = R2;
    R0 = DM(M5,I1) (SWSE);
    R1 = DM(M6,I1) (SWSE);
    R2 = DM(M5,I2) (SWSE);
    R3 = DM(M6,I2) (SWSE);
    F0 = FLOAT R0;
    F1 = FLOAT R1;
    F2 = FLOAT R2;
    F3 = FLOAT R3;
    F1 = F1 - F0;
    F1 = F4 * F1;
    F0 = F1 + F0;
    F3 = F3 - F2;
    F3 = F5 * F3;
    F2 = F3 + F2;
    F2 = F2 - F0;
    F2 = F2 * F6;
    F0 = F2 + F0;
    DM(-2,I0) = F0; // first frame; the next frame follows
    MODIFY(I1,2318); // the next frame: 1159 samples of 2 bytes
    MODIFY(I2,2318);
    R0 = DM(M5,I1) (SWSE);
    R1 = DM(M6,I1) (SWSE);
    R2 = DM(M5,I2) (SWSE);
    R3 = DM(M6,I2) (SWSE);
    F0 = FLOAT R0;
    F1 = FLOAT R1;
    F2 = FLOAT R2;
    F3 = FLOAT R3;
    F1 = F1 - F0;
    F1 = F4 * F1;
    F0 = F1 + F0;
    F3 = F3 - F2;
    F3 = F5 * F3;
    F2 = F3 + F2;
    F2 = F2 - F0;
    F2 = F2 * F6;
    F0 = F2 + F0;
    F1 = DM(-2,I0);
    F0 = F0 - F1;
    F0 = F0 * F7;
    F0 = F0 + F1;
    JUMP _wt_two_join;
_wt_two_final:
    R0 = DM(M5,I1) (SWSE);
    R1 = DM(M6,I1) (SWSE);
    R2 = DM(M5,I2) (SWSE);
    R3 = DM(M6,I2) (SWSE);
    F0 = FLOAT R0;
    F1 = FLOAT R1;
    F2 = FLOAT R2;
    F3 = FLOAT R3;
    F1 = F1 - F0;
    F1 = F4 * F1;
    F0 = F1 + F0;
    F3 = F3 - F2;
    F3 = F5 * F3;
    F2 = F3 + F2;
    F2 = F2 - F0;
    F2 = F2 * F6;
    F0 = F2 + F0;
    DM(-3,I0) = F0;
    R1 = R14 + R12;
    R2 = R15 + R13, I1 = R1;
    I2 = R2;
    R0 = DM(M5,I1) (SWSE);
    R1 = DM(M6,I1) (SWSE);
    R2 = DM(M5,I2) (SWSE);
    R3 = DM(M6,I2) (SWSE);
    F0 = FLOAT R0;
    F1 = FLOAT R1;
    F2 = FLOAT R2;
    F3 = FLOAT R3;
    F1 = F1 - F0;
    F1 = F4 * F1;
    F0 = F1 + F0;
    F3 = F3 - F2;
    F3 = F5 * F3;
    F2 = F3 + F2;
    F2 = F2 - F0;
    F2 = F2 * F6;
    F0 = F2 + F0;
_wt_two_join:
    DM(-2,I0) = F0;
_wt_tables_two_last:
    R0 = DM(I0,M4);
    JUMP _wt_blend;
_wt_tables_one:
    R2 = PASS R2;
    IF NE JUMP _wt_tables_one_flat;
    LCNTR = 32, DO _wt_tables_one_last UNTIL LCE;
    F1 = DM(-5,I0); // read phase
    F2 = F8 * F1, F7 = DM(-6,I0); // frame mix
    R3 = TRUNC F2;
    F4 = FLOAT R3;
    F4 = F2 - F4;
    R3 = LSHIFT R3 BY 1;
    R14 = R3 + R0;
    F2 = F9 * F1;
    R3 = TRUNC F2;
    F5 = FLOAT R3;
    F5 = F2 - F5;
    R3 = LSHIFT R3 BY 1;
    R15 = R3 + R0;
    R1 = R14 + R10;
    R2 = R15 + R11, I1 = R1;
    I2 = R2;
    R3 = 16226; // final frame 7*1159 samples, as bytes: no read past the table
    COMP(R0, R3);
    IF EQ JUMP _wt_one_final;
    R0 = DM(M5,I1) (SWSE);
    R1 = DM(M6,I1) (SWSE);
    R2 = DM(M5,I2) (SWSE);
    R3 = DM(M6,I2) (SWSE);
    F0 = FLOAT R0;
    F1 = FLOAT R1;
    F2 = FLOAT R2;
    F3 = FLOAT R3;
    F1 = F1 - F0;
    F1 = F4 * F1;
    F0 = F1 + F0;
    F3 = F3 - F2;
    F3 = F5 * F3;
    F2 = F3 + F2;
    F2 = F2 - F0;
    F2 = F2 * F6;
    F0 = F2 + F0;
    DM(-3,I0) = F0; // first frame; the next frame follows
    MODIFY(I1,2318); // the next frame: 1159 samples of 2 bytes
    MODIFY(I2,2318);
    R0 = DM(M5,I1) (SWSE);
    R1 = DM(M6,I1) (SWSE);
    R2 = DM(M5,I2) (SWSE);
    R3 = DM(M6,I2) (SWSE);
    F0 = FLOAT R0;
    F1 = FLOAT R1;
    F2 = FLOAT R2;
    F3 = FLOAT R3;
    F1 = F1 - F0;
    F1 = F4 * F1;
    F0 = F1 + F0;
    F3 = F3 - F2;
    F3 = F5 * F3;
    F2 = F3 + F2;
    F2 = F2 - F0;
    F2 = F2 * F6;
    F0 = F2 + F0;
    F1 = DM(-3,I0);
    F0 = F0 - F1;
    F0 = F0 * F7;
    F0 = F0 + F1;
    JUMP _wt_one_join;
_wt_one_final:
    R0 = DM(M5,I1) (SWSE);
    R1 = DM(M6,I1) (SWSE);
    R2 = DM(M5,I2) (SWSE);
    R3 = DM(M6,I2) (SWSE);
    F0 = FLOAT R0;
    F1 = FLOAT R1;
    F2 = FLOAT R2;
    F3 = FLOAT R3;
    F1 = F1 - F0;
    F1 = F4 * F1;
    F0 = F1 + F0;
    F3 = F3 - F2;
    F3 = F5 * F3;
    F2 = F3 + F2;
    F2 = F2 - F0;
    F2 = F2 * F6;
    F0 = F2 + F0;
_wt_one_join:
    DM(-3,I0) = F0;
_wt_tables_one_last:
    R0 = DM(I0,M4);
    JUMP _wt_blend;
// A frame position that stands on a whole frame for the block (_wt_flat): the second frame's weight is zero in every
// sample, so each table is read in one frame, as the final frame is.
_wt_tables_two_flat:
    LCNTR = 32, DO _wt_tables_two_flat_last UNTIL LCE;
    F1 = DM(-5,I0); // read phase
    F2 = F8 * F1, F7 = DM(-6,I0); // frame mix
    R3 = TRUNC F2;
    F4 = FLOAT R3;
    F4 = F2 - F4;
    R3 = LSHIFT R3 BY 1;
    R14 = R3 + R0;
    F2 = F9 * F1;
    R3 = TRUNC F2;
    F5 = FLOAT R3;
    F5 = F2 - F5;
    R3 = LSHIFT R3 BY 1;
    R15 = R3 + R0;
    R1 = R14 + R10;
    R2 = R15 + R11, I1 = R1;
    I2 = R2;
    R0 = DM(M5,I1) (SWSE);
    R1 = DM(M6,I1) (SWSE);
    R2 = DM(M5,I2) (SWSE);
    R3 = DM(M6,I2) (SWSE);
    F0 = FLOAT R0;
    F1 = FLOAT R1;
    F2 = FLOAT R2;
    F3 = FLOAT R3;
    F1 = F1 - F0;
    F1 = F4 * F1;
    F0 = F1 + F0;
    F3 = F3 - F2;
    F3 = F5 * F3;
    F2 = F3 + F2;
    F2 = F2 - F0;
    F2 = F2 * F6;
    F0 = F2 + F0;
    DM(-3,I0) = F0;
    R1 = R14 + R12;
    R2 = R15 + R13, I1 = R1;
    I2 = R2;
    R0 = DM(M5,I1) (SWSE);
    R1 = DM(M6,I1) (SWSE);
    R2 = DM(M5,I2) (SWSE);
    R3 = DM(M6,I2) (SWSE);
    F0 = FLOAT R0;
    F1 = FLOAT R1;
    F2 = FLOAT R2;
    F3 = FLOAT R3;
    F1 = F1 - F0;
    F1 = F4 * F1;
    F0 = F1 + F0;
    F3 = F3 - F2;
    F3 = F5 * F3;
    F2 = F3 + F2;
    F2 = F2 - F0;
    F2 = F2 * F6;
    F0 = F2 + F0;
    DM(-2,I0) = F0;
_wt_tables_two_flat_last:
    R0 = DM(I0,M4);
    JUMP _wt_blend;
_wt_tables_one_flat:
    LCNTR = 32, DO _wt_tables_one_flat_last UNTIL LCE;
    F1 = DM(-5,I0); // read phase
    F2 = F8 * F1, F7 = DM(-6,I0); // frame mix
    R3 = TRUNC F2;
    F4 = FLOAT R3;
    F4 = F2 - F4;
    R3 = LSHIFT R3 BY 1;
    R14 = R3 + R0;
    F2 = F9 * F1;
    R3 = TRUNC F2;
    F5 = FLOAT R3;
    F5 = F2 - F5;
    R3 = LSHIFT R3 BY 1;
    R15 = R3 + R0;
    R1 = R14 + R10;
    R2 = R15 + R11, I1 = R1;
    I2 = R2;
    R0 = DM(M5,I1) (SWSE);
    R1 = DM(M6,I1) (SWSE);
    R2 = DM(M5,I2) (SWSE);
    R3 = DM(M6,I2) (SWSE);
    F0 = FLOAT R0;
    F1 = FLOAT R1;
    F2 = FLOAT R2;
    F3 = FLOAT R3;
    F1 = F1 - F0;
    F1 = F4 * F1;
    F0 = F1 + F0;
    F3 = F3 - F2;
    F3 = F5 * F3;
    F2 = F3 + F2;
    F2 = F2 - F0;
    F2 = F2 * F6;
    F0 = F2 + F0;
    DM(-3,I0) = F0;
_wt_tables_one_flat_last:
    R0 = DM(I0,M4);
_wt_blend:
    // Pass 4: table transition and source blend into the audio word.
    F8 = DM(_wt_source_cursor);
    F12 = DM(_wt_source_step);
    F9 = DM(_wt_table_cursor);
    F13 = DM(_wt_table_step);
    I0 = _wt_blk;
    MODIFY(I0,4) (NW); // audio word at offset 0
    R0 = DM(_wt_pure);
    R0 = PASS R0;
    IF NE JUMP _wt_blend_pure;
    R0 = DM(_wt_table_base_b);
    R1 = DM(_wt_table_base_a);
    COMP(R0, R1);
    IF EQ JUMP _wt_blend_one;
    F2 = 0.00006103515625; // 2^-14: the 16-bit table scale
    LCNTR = 32, DO _wt_blend_two_last UNTIL LCE;
    F8 = F8 + F12;
    F9 = F9 + F13, F1 = DM(1,I0); // table A sample (x 2^14)
    F0 = DM(2,I0); // table B sample (x 2^14)
    F0 = F0 - F1;
    F0 = F0 * F9;
    F0 = F0 + F1;
    F0 = F0 * F2, F1 = DM(0,I0); // unit scale; pad oscillator
    F0 = F0 - F1;
    F0 = F0 * F8;
    F0 = F0 + F1;
_wt_blend_two_last:
    DM(I0,M4) = F0;
    JUMP _wt_blend_done;
_wt_blend_one:
    F2 = 0.00006103515625; // 2^-14: the 16-bit table scale
    LCNTR = 32, DO _wt_blend_one_last UNTIL LCE;
    F8 = F8 + F12;
    F9 = F9 + F13, F1 = DM(0,I0); // pad oscillator
    F0 = DM(1,I0); // table A sample (x 2^14)
    F0 = F0 * F2;
    F0 = F0 - F1;
    F0 = F0 * F8;
    F0 = F0 + F1;
_wt_blend_one_last:
    DM(I0,M4) = F0;
    JUMP _wt_blend_done;
// A settled source mix (_wt_pure): the audio word is the wavetable alone, and the source cursor stands.
_wt_blend_pure:
    F2 = 0.00006103515625; // 2^-14: the 16-bit table scale
    R0 = DM(_wt_table_base_b);
    R1 = DM(_wt_table_base_a);
    COMP(R0, R1);
    IF EQ JUMP _wt_blend_pure_one;
    LCNTR = 32, DO _wt_blend_pure_two_last UNTIL LCE;
    F9 = F9 + F13, F1 = DM(1,I0); // table A sample (x 2^14)
    F0 = DM(2,I0); // table B sample (x 2^14)
    F0 = F0 - F1;
    F0 = F0 * F9;
    F0 = F0 + F1;
    F0 = F0 * F2;
_wt_blend_pure_two_last:
    DM(I0,M4) = F0;
    JUMP _wt_blend_done;
_wt_blend_pure_one:
    LCNTR = 32, DO _wt_blend_pure_one_last UNTIL LCE;
    F9 = F9 + F13, F0 = DM(1,I0); // table A sample (x 2^14)
    F0 = F0 * F2;
_wt_blend_pure_one_last:
    DM(I0,M4) = F0;
_wt_blend_done:
    DM(_wt_source_cursor) = F8;
    DM(_wt_table_cursor) = F9;
    RTS;
// A WT auxiliary ordinal owns six otherwise reserved words of the mutually
// exclusive FM history: token, phase, ratio, depth, increment, FOLD DC.
// R0 WT auxiliary address -> I2 PM history; scratch R0..3, preserve I0/I1.
_wt_pm_address:
    R1 = DM(_wt_state);
    R0 = R0 - R1;
    R2 = 800;
    R0 = R0 - R2;
    R2 = LSHIFT R0 BY 3;
    R0 = LSHIFT R0 BY 2;
    R0 = R0 + R2;
    R2 = 1348; // (296+41)*4
    R0 = R0 + R2;
    R0 = R0 + R1;
    I2 = R0;
    RTS;

_wt_pm_prepare:
    // Only CPSB interprets the last four high halfwords. Older banks leave
    // audio, history and modulation untouched, even after a newer bank.
    R0 = DM(_wt_pm_active);
    R0 = PASS R0;
    IF EQ RTS;
    I1 = _wt_controls;
    R0 = DM(12,I1);
    F0 = FLOAT R0;
    F1 = 0.01;
    F0 = F0 * F1;
    DM(_wt_pm_depth) = F0;
    R0 = DM(13,I1);
    R0 = LSHIFT R0 BY 2;
    R1 = _fm_ratios;
    R0 = R0 + R1;
    I2 = R0;
    R0 = DM(0,I2);
    DM(_wt_pm_ratio) = R0;
    R0 = DM(14,I1);
    R1 = 100;
    R0 = R0 - R1;
    F0 = FLOAT R0;
    F1 = 0.01;
    F0 = F0 * F1;
    DM(_wt_pm_env_amount) = F0;
    R0 = DM(15,I1);
    R1 = 100;
    R0 = R0 - R1;
    F0 = FLOAT R0;
    F1 = 0.00007874015748; // signed amount/100, wheel/127
    F0 = F0 * F1;
    DM(_wt_pm_wheel_amount) = F0;
    // Snapshots are callback-local; publish each pad's actual beginning below.
    I1 = _wt_pm_snapshots;
    R0 = 0;
    R2 = 8;
_wt_pm_clear_snapshots:
    DM(0,I1) = R0;
    MODIFY(I1,6) (NW);
    R2 = R2 - 1;
    IF NE JUMP _wt_pm_clear_snapshots;
    RTS;

_wt_pm_slot:
    F0 = DM(_wt_increment);
    DM(_wt_pm_frequency) = F0;
    R0 = DM(_wt_pm_active);
    R0 = PASS R0;
    IF EQ RTS;
    R0 = DM(_wt_aux);
    CALL _wt_pm_address;
    R0 = I2;
    DM(_wt_pm_aux) = R0;
    I1 = R0;
    R0 = DM(_wt_aux);
    I0 = R0;
    R3 = DM(0,I0);
    R0 = DM(0,I1);
    COMP(R0,R3);
    IF EQ JUMP _wt_pm_existing;
    DM(0,I1) = R3;
    R0 = 0;
    DM(1,I1) = R0;
    DM(3,I1) = R0;
    DM(5,I1) = R0;
    R0 = DM(_wt_pm_ratio);
    DM(2,I1) = R0;
    // Same-frequency arp starts from the pad's beginning-of-block history.
    // Different pitches keep their own phase; envelope/route still inherit.
    R0 = DM(_wt_pm_parent);
    R0 = PASS R0;
    IF EQ JUMP _wt_pm_existing;
    CALL _wt_pm_address;
    R0 = I2;
    CALL _wt_pm_snapshot_address;
    R0 = DM(0,I2);
    R0 = PASS R0;
    IF EQ JUMP _wt_pm_existing;
    R0 = DM(4,I2);
    R1 = DM(_wt_increment);
    COMP(R0,R1);
    IF NE JUMP _wt_pm_existing;
    R0 = DM(1,I2);
    DM(1,I1) = R0;
    R0 = DM(2,I2);
    DM(2,I1) = R0;
    R0 = DM(3,I2);
    DM(3,I1) = R0;
_wt_pm_existing:
    R0 = DM(_wt_increment);
    DM(4,I1) = R0;
    R0 = DM(_wt_lane);
    R0 = PASS R0;
    IF NE JUMP _wt_pm_depth_target;
    R0 = I1;
    CALL _wt_pm_snapshot_address;
    R2 = 6;
    I0 = I1;
_wt_pm_snapshot:
    R0 = DM(I0,M6);
    DM(I2,M6) = R0;
    R2 = R2 - 1;
    IF NE JUMP _wt_pm_snapshot;
_wt_pm_depth_target:
    R0 = DM(_wt_pm_wheel);
    F0 = FLOAT R0;
    F1 = DM(_wt_pm_wheel_amount);
    F0 = F0 * F1;
    F1 = DM(_wt_pm_depth);
    F0 = F0 + F1;
    DM(_wt_pm_base) = F0;
    // Ratio advances smoothly every sample, preserving continuous phase.
    F0 = DM(2,I1);
    F1 = DM(_wt_pm_ratio);
    F2 = MAX(F0,F1);
    DM(_wt_pm_ratio_bound) = F2;
    F1 = F1 - F0;
    F2 = 0.003900835401; // (1-exp(-32/(48000*.005)))/32
    F1 = F1 * F2;
    DM(_wt_pm_ratio_step) = F1;
    F2 = 32.0;
    F2 = F1 * F2;
    F2 = F2 + F0;
    F2 = MAX(F0,F2);
    F3 = 0.00004; // covers repeated float additions through this block
    F2 = F2 + F3;
    DM(_wt_pm_render_ratio_bound) = F2;
    F0 = DM(_wt_pm_ratio_bound);
    F1 = 1.0;
    F0 = MAX(F0,F1);
    F1 = DM(_wt_increment);
    F3 = F0 * F1; // highest requested/current oscillator /48000
    F0 = 0.2;
    F0 = F0 - F3;
    F1 = 10.0;
    F0 = F0 * F1;
    F1 = 0.0;
    F0 = MAX(F0,F1);
    F1 = 1.0;
    F0 = MIN(F0,F1);
    F2 = RECIPS F3;
    F1 = F3 * F2;
    F4 = 2.0;
    F1 = F4 - F1;
    F2 = F2 * F1;
    F1 = F3 * F2;
    F1 = F4 - F1;
    F2 = F2 * F1;
    F1 = 0.007;
    F2 = F2 * F1;
    F1 = 1.0;
    F2 = MIN(F2,F1);
    F0 = F0 * F2;
    // Depth is squared, so take sqrt here to apply the bandwidth taper once.
    // One reciprocal-square-root refinement stays close to the analytic limit.
    F1 = 0.0;
    COMP(F0,F1);
    IF LE JUMP _wt_pm_scale_ready;
    F3 = RSQRTS F0;
    F2 = F3 * F3;
    F2 = F2 * F0;
    F1 = 0.5;
    F2 = F2 * F1;
    F1 = 1.5;
    F2 = F1 - F2;
    F3 = F3 * F2;
    F0 = F0 * F3;
_wt_pm_scale_ready:
    DM(_wt_pm_key_scale) = F0;
    // DEP is squared in the phase expression (maximum one radian). A mip
    // bound fc*(1+4*d*ratio) includes the significant PM sidebands of every
    // carrier harmonic. Bound only values reachable during this block: using
    // the final requested depth immediately would darken the table before the
    // audible depth ramp. Small margins cover repeated float32 additions.
    F1 = DM(_wt_pm_env_amount);
    F2 = 0.0;
    F1 = MAX(F1,F2);
    F2 = DM(_wt_pm_base);
    F1 = F1 + F2;
    F2 = 0.0;
    F1 = MAX(F1,F2);
    F2 = 1.0;
    F1 = MIN(F1,F2);
    F1 = F1 * F0;
    F0 = DM(3,I1);
    F1 = F1 - F0;
    F2 = 0.124826732846117; // 1-(1-.004158)^32
    F1 = F1 * F2;
    F1 = F1 + F0;
    F1 = MAX(F1,F0);
    F2 = 1.00001;
    F1 = F1 * F2;
    F0 = DM(_wt_pm_render_ratio_bound);
    F1 = F1 * F0;
    F0 = 4.0;
    F1 = F1 * F0;
    F0 = 1.0;
    F1 = F1 + F0;
    F0 = DM(_wt_increment);
    F0 = F0 * F1;
    DM(_wt_pm_frequency) = F0;
    RTS;

// R0 PM record -> I2 matching callback snapshot. Preserve I1.
_wt_pm_snapshot_address:
    R1 = DM(_wt_state);
    R0 = R0 - R1;
    R1 = 1348;
    R0 = R0 - R1;
    R0 = LSHIFT R0 BY -3; // record192bytes -> snapshot24bytes
    R1 = _wt_pm_snapshots;
    R0 = R0 + R1;
    I2 = R0;
    RTS;

// Phase-modulation pass of _wt_render_block: per sample the depth follows
// its target, the ratio and modulator phase advance, and a nonzero depth
// offsets the record's read phase. Same operations as the per-sample tick.
// Needs M4 = 8; clobbers R0..R15, I0..I2.
_wt_pm_block:
    R0 = DM(_wt_pm_aux);
    I2 = R0;
    F8 = DM(3,I2); // depth
    F9 = DM(2,I2); // ratio
    F10 = DM(1,I2); // modulator phase
    F11 = DM(_wt_pm_env_amount);
    F12 = DM(_wt_pm_base);
    F13 = DM(_wt_pm_key_scale);
    F14 = DM(_wt_pm_ratio_step);
    F15 = DM(_wt_increment);
    F3 = 0.0;
    F4 = 1.0;
    F5 = 0.004158;
    F7 = 0.1591549431; // one radian in cycles
    // A depth at zero whose target is zero for the whole block (no key scale, or neither a base depth nor a positive
    // envelope amount) stays zero: the read phases stand, and only the ratio and the modulator phase advance, with the
    // operations of the full loop below, so a later depth starts from the same phase.
    R0 = PASS R8;
    IF NE JUMP _wt_pm_full;
    COMP(F13, F3);
    IF EQ JUMP _wt_pm_idle;
    COMP(F12, F3);
    IF GT JUMP _wt_pm_full;
    COMP(F11, F3);
    IF GT JUMP _wt_pm_full;
_wt_pm_idle:
    LCNTR = 32, DO _wt_pm_idle_last UNTIL LCE;
    F9 = F9 + F14;
    F0 = F9 * F15;
    F0 = F0 + F10;
    R2 = TRUNC F0;
    F1 = FLOAT R2;
_wt_pm_idle_last:
    F10 = F0 - F1;
    DM(_wt_pm_depth_cursor) = F8;
    DM(2,I2) = F9;
    DM(1,I2) = F10;
    RTS;
_wt_pm_full:
    // I0 addresses the read phase word: envelope at -2. F6 holds the
    // envelope, then the read phase, which the join stores and steps past.
    I0 = _wt_blk;
    MODIFY(I0,3) (NW);
    F6 = DM(-2,I0); // envelope of record 0; each iteration loads the next
    LCNTR = 32, DO _wt_pm_last UNTIL LCE;
    F0 = F6 * F11;
    F6 = DM(0,I0); // read phase: unchanged unless modulated
    F0 = F0 + F12;
    F0 = MAX(F0, F3);
    F0 = MIN(F0, F4);
    F0 = F0 * F13;
    F2 = PASS F0;
    F0 = F0 - F8;
    F0 = F0 * F5;
    F0 = F0 + F8;
    F1 = 0.0000001;
    COMP(F0, F1);
    IF GE JUMP _wt_pm_depth_kept;
    COMP(F2, F3);
    IF EQ R0 = R3;
_wt_pm_depth_kept:
    F8 = PASS F0;
    F9 = F9 + F14;
    F0 = F9 * F15;
    F0 = F0 + F10;
    R2 = TRUNC F0;
    F1 = FLOAT R2;
    F10 = F0 - F1;
    R0 = PASS R8;
    IF EQ JUMP _wt_pm_next; // exact unmodulated read phase, including neutral CPSB sounds
    // Linear 1024-point sine of the modulator phase.
    F1 = 1024.0;
    F0 = F10 * F1;
    R2 = TRUNC F0;
    F1 = FLOAT R2;
    F0 = F0 - F1;
    R2 = LSHIFT R2 BY 2;
    R1 = _fm_sines;
    R2 = R2 + R1;
    I1 = R2;
    F1 = DM(0,I1);
    F2 = DM(1,I1);
    F2 = F2 - F1;
    F0 = F0 * F2;
    F0 = F0 + F1;
    F1 = F8 * F8;
    F0 = F0 * F1;
    F0 = F0 * F7;
    F0 = F0 + F6;
    R2 = TRUNC F0;
    F1 = FLOAT R2;
    F0 = F0 - F1;
    COMP(F0, F3);
    IF LT F0 = F0 + F4;
    // Adding one to a tiny negative float can round to exactly one.
    COMP(F0, F4);
    IF GE F0 = F0 - F4;
    F6 = PASS F0;
_wt_pm_next:
    DM(I0,M4) = F6;
_wt_pm_last:
    F6 = DM(-2,I0);
    DM(3,I2) = F8;
    DM(_wt_pm_depth_cursor) = F8;
    DM(2,I2) = F9;
    DM(1,I2) = F10;
    F0 = DM(-8,I0); // read phase of record 31
    DM(_wt_read_phase) = F0;
    RTS;

// The factory tables are stored by half (src/dsp/wavetables.s, tools/wavetables.py
// half_samples): every quantized mip level of N + 1 samples is exactly
// antisymmetric, w[N-n] = -w[n] with w[0], w[N/2] and w[N] zero, so the image
// holds N/4 words of each level and _wt_expand_table rebuilds a table's 4636
// words in _wt_factory, bss that the loader reserves and does not send. It
// writes the words of the generator's full table (test_canopy_wavetables.py
// compares them), so the render reads what the full table held. _wt_prepare
// expands one table a call until all five are whole (the first five calls after
// the image is loaded) and, before it takes their bases, both tables a block
// reads. _wt_expanded and _wt_expand_next are data: zero whenever the image loads.

// The next table no call has expanded yet, if one is left.
_wt_expand_step:
    R0 = DM(_wt_expand_next);
    R1 = 5;
    COMP(R0, R1);
    IF GE RTS;
    R1 = R0 + 1;
    DM(_wt_expand_next) = R1;
    JUMP _wt_expand_table;

// R0 = table 0..4: make it whole in _wt_factory unless bit R0 of _wt_expanded
// says it is. About 10,500 instructions a table, 7 when it is whole. Clobbers
// R0..R3 and ASTAT; saves and restores the other registers it uses (R5..R7,
// R9..R11, I0..I2, M7). Needs M5 = 0, M6 = 1, L0..L2 = 0.
_wt_expand_table:
    R1 = 1;
    R1 = LSHIFT R1 BY R0;
    R2 = DM(_wt_expanded);
    R3 = R1 AND R2;
    IF NE RTS;
    R2 = R1 OR R2;
    DM(_wt_expanded) = R2;
    DM(_wt_xp_save + 0) = R5;
    DM(_wt_xp_save + 4) = R6;
    DM(_wt_xp_save + 8) = R7;
    DM(_wt_xp_save + 12) = R9;
    DM(_wt_xp_save + 16) = R10;
    DM(_wt_xp_save + 20) = R11;
    R1 = I0;
    DM(_wt_xp_save + 24) = R1;
    R1 = I1;
    DM(_wt_xp_save + 28) = R1;
    R1 = I2;
    DM(_wt_xp_save + 32) = R1;
    R1 = M7;
    DM(_wt_xp_save + 36) = R1;
    M7 = -1;
    R1 = 9216; // 2304 stored words a table, as bytes
    R1 = R0 * R1 (SSI);
    R2 = _wt_factory_half;
    R1 = R1 + R2;
    I0 = R1;
    R1 = 18544; // 9272 16-bit samples a table, as bytes
    R1 = R0 * R1 (SSI);
    R2 = _wt_factory;
    R1 = R1 + R2;
    I1 = R1;
    R3 = 0xFFFF0000;
    R7 = 1; // this level starts on an even sample (levels alternate: odd lengths)
    R6 = 8; // frames
    R0 = DM(I0, M6); // the first stored word; each level loads the next one's first
_wt_expand_frame:
    R9 = 128; // N/4 stored words of the first mip level
    R10 = 7; // mip levels
_wt_expand_level:
    // I2 = the level's last word, N/2 - 1 words on (N/2 when it starts even: its
    // last sample is the low half of the word the next level starts in).
    R1 = LSHIFT R9 BY 1;
    R1 = R1 + R7;
    R1 = R1 - 1;
    R1 = LSHIFT R1 BY 2;
    R2 = I1;
    R1 = R1 + R2;
    I2 = R1;
    R11 = 4;
    R11 = R1 + R11; // the next level's first word
    // Each stored word c is the level's next forward word; the backward words run
    // down from I2: (-lo(c), -hi(previous c)) in 16-bit fields, which the mirror
    // w[N-n] = -w[n] puts there. R1 = -(previous c AND 0xFFFF0000), 0 at first.
    R1 = 0;
    LCNTR = R9, DO _wt_expand_word UNTIL LCE;
    R2 = -R0, DM(I1, M6) = R0;
    R1 = R1 OR FDEP R2 BY 0:16;
    R5 = R0 AND R3, DM(I2, M7) = R1;
_wt_expand_word:
    R1 = -R5, R0 = DM(I0, M6);
    R7 = PASS R7;
    IF EQ JUMP _wt_expand_odd;
    DM(I2, M5) = R1; // an even level's middle word: (w[N/2] = 0, -hi(last c))
_wt_expand_odd:
    I1 = R11;
    R1 = 1;
    R7 = R7 XOR R1;
    R9 = LSHIFT R9 BY -1;
    R1 = 16;
    R9 = MAX(R9, R1); // 128, 64, 32, then 16 for the four levels of 64
    R10 = R10 - 1;
    IF NE JUMP _wt_expand_level;
    R6 = R6 - 1;
    IF NE JUMP _wt_expand_frame;
    R1 = DM(_wt_xp_save + 36);
    M7 = R1;
    R1 = DM(_wt_xp_save + 32);
    I2 = R1;
    R1 = DM(_wt_xp_save + 28);
    I1 = R1;
    R1 = DM(_wt_xp_save + 24);
    I0 = R1;
    R11 = DM(_wt_xp_save + 20);
    R10 = DM(_wt_xp_save + 16);
    R9 = DM(_wt_xp_save + 12);
    R7 = DM(_wt_xp_save + 8);
    R6 = DM(_wt_xp_save + 4);
    R5 = DM(_wt_xp_save + 0);
    RTS;

.SECTION/DM seg_dmda;
.PKBSS _wt_factory, 92720; // five tables of 9272 16-bit samples, two to a word
.PKBSS _wt_xp_save, 40;
.VAR _wt_expanded = 0;
.VAR _wt_expand_next = 0;
.GLOBAL _wt_state;
.GLOBAL _wt_enabled;
.VAR _wt_state = 0;
.VAR _wt_enabled = 0;
.GLOBAL _wt_pure;
.VAR _wt_pure = 0;
.VAR _wt_input = 0;
.PKBSS _wt_low_controls, 128;
.PKBSS _wt_controls, 64;
.PKBSS _sync_extended, 4;
.PKBSS _sync_advanced, 4;
.PKBSS _sync_carrier, 4;
.PKBSS _sync_source_pw, 4;
.PKBSS _sync_carrier_pw, 4;
.PKBSS _sync_phase_center, 4;
.PKBSS _sync_dc, 4;
.PKBSS _sync_pulse_gain, 4;
.PKBSS _sync_detune, 4;
.PKBSS _sync_before, 4;
.PKBSS _sync_after, 4;
.PKBSS _sync_inverse_carrier, 4;
.PKBSS _sync_third, 4;
.VAR _sync_limits = 513;
.VAR _sync_limit1 = 127;
.VAR _sync_limit2 = 100;
.VAR _sync_limit3 = 1000;
.VAR _sync_limit4 = 2;
.VAR _sync_limit5 = 127;
.VAR _sync_limit6 = 127;
.VAR _sync_limit7 = 100;
.VAR _sync_limit8 = 127;
.VAR _sync_limit9 = 200;
.VAR _sync_limit10 = 200;
.VAR _sync_limit11 = 200;
.VAR _sync_limit12 = 100;
.VAR _sync_limit13 = 15;
.VAR _sync_limit14 = 200;
.VAR _sync_limit15 = 200;
.VAR _sync_new_limits = 771;
.VAR _sync_new_limit1 = 127;
.VAR _sync_new_limit2 = 1;
.VAR _sync_new_limit3 = 95;
.VAR _sync_new_limit4 = 95;
.VAR _sync_new_limit5 = 127;
.VAR _sync_new_limit6 = 127;
.VAR _sync_new_limit7 = 100;
.VAR _sync_new_limit8 = 127;
.VAR _sync_new_limit9 = 200;
.VAR _sync_new_limit10 = 1536;
.VAR _sync_new_limit11 = 200;
.VAR _sync_new_limit12 = 100;
.VAR _sync_new_limit13 = 15;
.VAR _sync_new_limit14 = 200;
.VAR _sync_new_limit15 = 200;
.VAR _wt_limits = 4;
.VAR _wt_limit1 = 700;
.VAR _wt_limit2 = 100;
.VAR _wt_limit3 = 1000;
.VAR _wt_limit4 = 2;
.VAR _wt_limit5 = 2;
.VAR _wt_limit6 = 1;
.VAR _wt_limit7 = 200;
.VAR _wt_limit8 = 127;
.VAR _wt_limit9 = 127;
.VAR _wt_limit10 = 200;
.VAR _wt_limit11 = 200;
.VAR _wt_limit12 = 100;
.VAR _wt_limit13 = 15;
.VAR _wt_limit14 = 200;
.VAR _wt_limit15 = 200;
.VAR _wt_mip_sizes = 512;
.VAR _wt_size1 = 256;
.VAR _wt_size2 = 128;
.VAR _wt_size3 = 64;
.VAR _wt_size4 = 64;
.VAR _wt_size5 = 64;
.VAR _wt_size6 = 64;
.VAR _wt_size7 = 64;
.VAR _wt_mip_offsets = 0;
.VAR _wt_off1 = 513;
.VAR _wt_off2 = 770;
.VAR _wt_off3 = 899;
.VAR _wt_off4 = 964;
.VAR _wt_off5 = 1029;
.VAR _wt_off6 = 1094;
.VAR _wt_off7 = 1094;

.SECTION/PM seg_pmco;
_wt_save_regs:
    DM(_wt_r0) = R0;
    DM(_wt_r1) = R1;
    DM(_wt_r2) = R2;
    DM(_wt_r3) = R3;
    DM(_wt_r4) = R4;
    DM(_wt_r5) = R5;
    DM(_wt_r6) = R6;
    DM(_wt_r7) = R7;
    DM(_wt_r8) = R8;
    DM(_wt_r9) = R9;
    DM(_wt_r10) = R10;
    DM(_wt_r11) = R11;
    DM(_wt_r12) = R12;
    DM(_wt_r13) = R13;
    DM(_wt_r14) = R14;
    DM(_wt_r15) = R15;
    R0 = I0;
    DM(_wt_i0) = R0;
    R0 = I1;
    DM(_wt_i1) = R0;
    R0 = I2;
    DM(_wt_i2) = R0;
    RTS;
_wt_restore_regs:
    R0 = DM(_wt_i0);
    I0 = R0;
    R0 = DM(_wt_i1);
    I1 = R0;
    R0 = DM(_wt_i2);
    I2 = R0;
    R0 = DM(_wt_r0);
    R1 = DM(_wt_r1);
    R2 = DM(_wt_r2);
    R3 = DM(_wt_r3);
    R4 = DM(_wt_r4);
    R5 = DM(_wt_r5);
    R6 = DM(_wt_r6);
    R7 = DM(_wt_r7);
    R8 = DM(_wt_r8);
    R9 = DM(_wt_r9);
    R10 = DM(_wt_r10);
    R11 = DM(_wt_r11);
    R12 = DM(_wt_r12);
    R13 = DM(_wt_r13);
    R14 = DM(_wt_r14);
    R15 = DM(_wt_r15);
    RTS;
.SECTION/DM seg_dmda;
.PKBSS _wt_source_mix, 4;
.PKBSS _wt_table_a, 4;
.PKBSS _wt_table_b, 4;
.PKBSS _wt_table_base_a, 4;
.PKBSS _wt_table_base_b, 4;
.PKBSS _wt_table_mix, 4;
.PKBSS _wt_position, 4;
.PKBSS _wt_slot_address, 4;
.PKBSS _wt_phase, 4;
.PKBSS _wt_increment, 4;
.PKBSS _wt_size_a, 4;
.PKBSS _wt_size_b, 4;
.PKBSS _wt_offset_a, 4;
.PKBSS _wt_offset_b, 4;
.PKBSS _wt_mip_mix, 4;
.PKBSS _wt_aux, 4;
.PKBSS _wt_env, 4;
.PKBSS _wt_env_step, 4;
.PKBSS _wt_env_amount, 4;
.PKBSS _wt_note_position, 4;
.PKBSS _wt_frame_mix, 4;
.PKBSS _wt_frame, 4;
.PKBSS _wt_r0, 4;
.PKBSS _wt_r1, 4;
.PKBSS _wt_r2, 4;
.PKBSS _wt_r3, 4;
.PKBSS _wt_r4, 4;
.PKBSS _wt_r5, 4;
.PKBSS _wt_r6, 4;
.PKBSS _wt_r7, 4;
.PKBSS _wt_r8, 4;
.PKBSS _wt_r9, 4;
.PKBSS _wt_r10, 4;
.PKBSS _wt_r11, 4;
.PKBSS _wt_r12, 4;
.PKBSS _wt_r13, 4;
.PKBSS _wt_r14, 4;
.PKBSS _wt_r15, 4;
.PKBSS _wt_i0, 4;
.PKBSS _wt_i1, 4;
.PKBSS _wt_i2, 4;
// Contiguous transition triplets permit pipelined compute/load instructions.
// Keep in one data section: individual PKBSS symbols may be relocated apart.
.VAR _wt_source_start = 0;
.VAR _wt_source_step = 0;
.VAR _wt_source_cursor = 0;
.VAR _wt_table_start = 0;
.VAR _wt_table_step = 0;
.VAR _wt_table_cursor = 0;
.VAR _wt_scan_start = 0;
.VAR _wt_scan_step = 0;
.VAR _wt_scan_cursor = 0;
.PKBSS _wt_scan_wraps, 4;
.PKBSS _wt_is_new, 4;
.PKBSS _wt_position_step, 4;
.PKBSS _wt_gate, 4;
.PKBSS _wt_expr_starts, 32;
.PKBSS _wt_lane, 4;
.PKBSS _wt_read_phase, 4;
.PKBSS _wt_pm_active, 4;
.PKBSS _wt_pm_aux, 4;
.PKBSS _wt_pm_parent, 4;
.PKBSS _wt_pm_snapshots, 192;
// PM parameters (read by name in _wt_pm_slot and _wt_pm_block).
.VAR _wt_pm_depth = 0;
.VAR _wt_pm_ratio = 0;
.VAR _wt_pm_env_amount = 0;
.VAR _wt_pm_wheel_amount = 0;
.VAR _wt_pm_wheel = 0;
.VAR _wt_pm_base = 0;
.VAR _wt_pm_ratio_step = 0;
.VAR _wt_pm_ratio_bound = 0;
.VAR _wt_pm_render_ratio_bound = 0;
.VAR _wt_pm_key_scale = 0;
.VAR _wt_pm_frequency = 0;
.VAR _wt_pm_depth_cursor = 0;
.PKBSS _wt_blk, 1056; // 33 records of 8 words: 32 samples and one pad

.GLOBAL _sync_amount_start;
.GLOBAL _sync_amount_end;
.VAR _sync_amount_start = 0;
.VAR _sync_amount_end = 0;
