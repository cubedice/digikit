// A track's tape motor runs in the input tap even when its stock AMP is closed.
// The voice consumes the resulting stereo block. Only pool address-cache misses
// traverse the directory. Caches are discarded before a revision can change.
#include "../relay-mod-targets.inc"

#define T_WRITE_COUNT 26
#define T_WRITE_POSITION 27
#define T_WRITE_DIRECTION 28
#define T_WRITE_SUM_L 29
#define T_WRITE_SUM_R 30
#define T_WRITE_FEEDBACK_L 96
#define T_WRITE_FEEDBACK_R 97
#define T_TONE_ALPHA 98
#define T_TONE_L 99
#define T_TONE_R 100
#define T_CUE_WRITE 102
#define T_CUE_READ 103
// Absolute E/F starts on recorded tape, independent of the running phase.
#define T_START_WRITE 109
#define T_START_READ 110
// Float32 amplitude at +6 dB.
#define T_GAIN_MAX 0x3fff64c1
_tape_row:
    R2 = LSHIFT R8 BY T_STRIDE_SHIFT; R3 = _rtm_tapes; R2 = R2 + R3; I5 = R2; RTS;
_tape_settings:
    CALL _tape_row;
    R0 = DM(4,I0); R1 = 31; R1 = R0 AND R1;
    R2 = RT_INPUT_MAIN; COMP(R1,R2); R2 = 0; IF GT R1 = PASS R2; DM(RT_SOURCE,I4) = R1;
    R2 = LSHIFT R0 BY -26; R1 = DM(T_MOD_TYPE,I5); COMP(R1,R2); R1 = 0;
    IF NE DM(T_MOD_PRIMED,I5) = R1; DM(T_MOD_TYPE,I5) = R2;
    R3 = DM(5,I0); R1 = DM(T_RATE,I5); COMP(R1,R3); IF NE CALL _tape_transition;
    DM(T_RATE,I5) = R3;
    R3 = DM(6,I0); R3 = FEXT R3 BY 0:17;
    R1 = DM(T_SPACING,I5); COMP(R1,R3); IF EQ JUMP _tape_spacing_ready;
    CALL _tape_transition; R1 = 0; DM(T_SLIP,I5) = R1;
_tape_spacing_ready:
    DM(T_SPACING,I5) = R3;
    R2 = DM(6,I0); R2 = FEXT R2 BY RT_THROW_SHIFT:1;
    DM(T_THROW,I5) = R2;
    R3 = 0x3c23d70a;
    R2 = DM(6,I0); R2 = FEXT R2 BY RT_GAIN_DB_SHIFT:5; R2 = PASS R2;
    IF EQ JUMP _tape_legacy_gain;
    R1 = RT_GAIN_DB_STEPS; R2 = MIN(R2,R1); R2 = R2 - 1; R2 = LSHIFT R2 BY 2;
    R1 = _t_gain_db; R2 = R1 + R2; I1 = R2; R2 = DM(0,I1);
    JUMP _tape_gain_ready;
_tape_legacy_gain:
    R2 = FEXT R0 BY 5:7; F2 = FLOAT R2; F2 = F2 * F3;
_tape_gain_ready:
    DM(T_GAIN,I5) = R2; DM(T_EFF_GAIN,I5) = R2;
    R1 = 127;
    R2 = LSHIFT R0 BY -12; R2 = R2 AND R1; F2 = FLOAT R2; F2 = F2 * F3; DM(T_FEEDBACK,I5) = R2;
    R2 = LSHIFT R0 BY -19; R2 = R2 AND R1;
    F2 = FLOAT R2; F2 = F2 * F3; DM(T_MIX,I5) = R2;
    // RT_SETTINGS carries brightness loss above the 17-bit head spacing.
    // Zero means open. A one-pole return ranges from nearly flat to about 390 Hz at unity speed.
    R2 = DM(6,I0); R2 = FEXT R2 BY 17:7; R2 = PASS R2;
    IF NE JUMP _tape_tone_cutoff;
    DM(T_TONE_L,I5) = R2; DM(T_TONE_R,I5) = R2;
    JUMP _tape_tone_set;
_tape_tone_cutoff:
    R3 = 100; R2 = MIN(R2,R3);
    F2 = FLOAT R2; R3 = 0x3c1ba5e3; F2 = F2 * F3; // 0.0095 per step
    R3 = 0x3f800000; F2 = F3 - F2;
_tape_tone_set:
    DM(T_TONE_ALPHA,I5) = R2;
    R0 = 1; DM(T_ACTIVE,I5) = R0;
    R0 = DM(7,I0); R1 = FEXT R0 BY 0:15; R1 = PASS R1; IF EQ JUMP _tape_loop_setting;
    DM(T_ARM_GRID,I5) = R1;
    R2 = RT_ARM_GRID; R2 = R0 AND R2; IF NE JUMP _tape_loop_setting;
    DM(T_GRID,I5) = R1;
_tape_loop_setting:
    R0 = LSHIFT R0 BY -16; R1 = DM(T_LOOP_Q16,I5); COMP(R0,R1); IF EQ JUMP _tape_arm_setting;
    R7 = R0; CALL _tape_length; DM(T_LOOP_Q16,I5) = R7;
    // Only timed commands count _rt_written. A live LEN cut can put the
    // end behind that clock. Latched WRITE just fits the heads below.
    // Publish before printing even one more sample into the shorter loop.
    R0 = DM(_rt_mode); R1 = 1; COMP(R0,R1); IF NE JUMP _tape_resize;
    R0 = DM(_rt_writer); COMP(R0,R8); IF NE JUMP _tape_resize;
    R0 = DM(T_THROW,I5); R0 = PASS R0; IF NE JUMP _tape_resize;
    R0 = DM(_rt_written); R0 = PASS R0; IF EQ JUMP _tape_resize;
    R6 = R3; CALL _tape_length; R0 = DM(_rt_written); COMP(R0,R3); R3 = R6;
    IF LT JUMP _tape_resize;
    DM(_t_span) = R3;
    CALL _tape_close; R8 = DM(_rt_writer); CALL _rt_row; CALL _tape_row;
    R3 = DM(_t_span);
_tape_resize:
    R3 = PASS R3; IF GT CALL _tape_fit_heads;
_tape_arm_setting:
    I0 = _rtm_command;
    // Every settings packet repeats the desired latch. Only a rising RESET
    // arm requests a new pass, so editing a knob cannot reopen a finished take.
    R1 = 1; R1 = LSHIFT R1 BY R8; R2 = DM(_rt_throw_tracks);
    R3 = R2 AND R1; R4 = NOT R1; R2 = R2 AND R4; DM(_rt_throw_tracks) = R2;
    R4 = R8 + 1; R5 = DM(_rt_reset_track); R6 = DM(6,I0); R6 = FEXT R6 BY RT_ARM_SHIFT:1;
    COMP(R4,R5); IF NE JUMP _tape_check_enable;
    // Keep a pending restart across ordinary edits, but release it on a
    // direct transition from a completed, still-armed RESET take to THROW.
    R0 = DM(T_THROW,I5); R0 = PASS R0; IF NE JUMP _tape_drop_reset;
    R6 = PASS R6; IF NE JUMP _rt_schedule;
_tape_drop_reset:
    R3 = 1; R5 = 0; DM(_rt_reset_track) = R5; DM(_rt_restart) = R5;
_tape_check_enable:
    R6 = PASS R6; IF EQ JUMP _tape_disable;
    R0 = DM(T_THROW,I5); R0 = PASS R0; IF EQ JUMP _tape_enable_reset;
    R2 = R2 OR R1; DM(_rt_throw_tracks) = R2; JUMP _rt_schedule;
_tape_enable_reset:
    DM(_rt_reset_track) = R4; DM(_rt_restart) = R4;
    JUMP _rt_schedule;
_tape_disable:
    R3 = PASS R3; IF EQ JUMP _rt_schedule;
    R0 = DM(_rt_writer); COMP(R0,R8); IF EQ JUMP _rt_cmd_finish;
    JUMP _rt_schedule;
// R3 is the previous wrap length. Preserve each head's absolute frame
// independently. The reader is stored as an offset from the moving writer.
_tape_fit_heads:
    R1 = DM(RT_POS,I4); R2 = DM(T_READ_OFFSET,I5); R2 = R2 + R1; CALL _tape_fold; R7 = R2;
    CALL _tape_length; CALL _tape_transition;
    CALL _tape_fit_starts;
    R0 = 0; R1 = DM(RT_POS,I4); COMP(R1,R3); IF LT JUMP _tape_fit_reader;
    DM(RT_POS,I4) = R0;
    // Both heads ride one tape phase. An in-range reader keeps its interpolation.
    COMP(R7,R3); IF GE DM(T_FRAC,I5) = R0;
_tape_fit_reader:
    COMP(R7,R3); IF GE R7 = PASS R0;
    R1 = DM(RT_POS,I4); R2 = R7 - R1; CALL _tape_fold; R7 = R2;
    R0 = DM(T_EFF_RATE,I5); R1 = DM(T_EFF_SPACING,I5); CALL _tape_rate_offset;
    F0 = DM(T_EFF_POSITION,I5); F1 = FLOAT R3; F0 = F0 * F1; R0 = FIX F0;
    R2 = R2 + R0; CALL _tape_fold;
    R2 = R7 - R2; CALL _tape_fold; DM(T_SLIP,I5) = R2; RTS;
_tape_transition:
    R1 = 0; DM(T_WRITE_COUNT,I5) = R1;
    R1 = 16; DM(T_RESET,I5) = R1;
    R1 = DM(T_LAST_L,I5); DM(12,I5) = R1; R1 = DM(T_LAST_R,I5); DM(13,I5) = R1; RTS;
// A replacement take has no live head edits. Blank-tape cues remain separate.
_tape_clear_starts:
    R0 = 0; DM(T_REWIND,I5) = R0; DM(T_START_WRITE,I5) = R0; DM(T_START_READ,I5) = R0; RTS;
_tape_fit_starts:
    R0 = 0;
    R1 = DM(T_START_WRITE,I5); COMP(R1,R3); IF GE R1 = PASS R0; DM(T_START_WRITE,I5) = R1;
    R1 = DM(T_START_READ,I5); COMP(R1,R3); IF GE R1 = PASS R0; DM(T_START_READ,I5) = R1; RTS;
// STOP, PLAY and a fired RESET note share the same discontinuity. Leave
// the active write gate alone and begin a fresh waveform window at E.
_tape_rewind:
    CALL _tape_transition;
    R0 = DM(_rt_writer); COMP(R0,R8); IF EQ CALL _rt_wave_reset;
    R0 = 0; DM(T_REWIND,I5) = R0; DM(RT_PREVIEW_END,I4) = R0; DM(T_FRAC,I5) = R0;
    CALL _tape_length;
_tape_place_starts:
    R1 = DM(T_START_WRITE,I5); DM(RT_POS,I4) = R1;
    R2 = DM(T_START_READ,I5);
    // With no cues, preserve the saved sound's default head spacing.
    R0 = R1 OR R2; IF EQ DM(T_SLIP,I5) = R0; IF EQ RTS;
    JUMP _tape_place_read;
_tape_open:
    R0 = DM(_rt_mode); R1 = 1; COMP(R0,R1); IF NE JUMP _tape_clone;
    R0 = DM(_t_arm_grid); R1 = DM(_rt_running); R1 = PASS R1; IF EQ JUMP _tape_grid_ready;
    // PLAY can precede the first valid step marker. Keep the armed grid
    // until the clock packet actually carries a valid master length.
    I0 = _pattern_position_info; R1 = DM(5,I0); R2 = 1; R1 = R1 AND R2;
    IF NE R0 = DM(8,I0);
_tape_grid_ready:
    R1 = 1; R0 = MAX(R0,R1); DM(T_GRID,I5) = R0;
    R0 = 0; DM(T_SLIP,I5) = R0; DM(T_FRAC,I5) = R0; DM(RT_POS,I4) = R0; DM(T_LAST_L,I5) = R0; DM(T_LAST_R,I5) = R0;
    R8 = -1; JUMP _tape_prepare;
_tape_clone:
    R8 = DM(_rt_target);
_tape_prepare:
    R4 = RLY_TAPE; CALL _relay_pool; R0 = PASS R0; IF LT JUMP _rt_full_abort;
    R8 = DM(_rt_writer); CALL _rt_row;
    CALL _tape_row; R0 = 0; DM(T_STOPPED,I5) = R0; DM(T_WRITE_COUNT,I5) = R0;
    DM(T_TONE_L,I5) = R0; DM(T_TONE_R,I5) = R0;
    DM(_t_punch_started) = R0;
    R0 = DM(_rt_goal); DM(RT_LENGTH,I4) = R0;
    R0 = RLY_WRITER; DM(RT_SLOT,I4) = R0;
    R0 = 0; DM(_rt_armed) = R0; DM(RT_PREVIEW_END,I4) = R0;
    // A transport start and an armed punch can share this block. Keep the
    // pending native voice launch until its note-on acknowledges it.
    R1 = DM(RT_PLAYING,I4); R0 = 1; R1 = PASS R1; IF EQ DM(RT_LAUNCH,I4) = R0;
    DM(RT_PLAYING,I4) = R0;
    R0 = DM(_rt_mode); R1 = 1; COMP(R0,R1); IF NE JUMP _rt_advance;
    // WRITE cues are stored against the full take, PLAY cues against LEN.
    R3 = DM(RT_LENGTH,I4); R1 = DM(T_CUE_WRITE,I5); CALL _tape_cue_frames; DM(T_START_WRITE,I5) = R2;
    CALL _tape_length; R1 = DM(T_CUE_READ,I5); CALL _tape_cue_frames; DM(T_START_READ,I5) = R2;
    CALL _tape_fit_starts; CALL _tape_place_starts;
    // Keep the elapsed blank-tape phase when a late THROW claims the writer.
    R0 = 1; R0 = LSHIFT R0 BY R8; R1 = DM(_rt_throw_tracks); R0 = R0 AND R1;
    IF EQ JUMP _rt_advance;
    CALL _tape_length;
    R1 = DM(T_BLANK_POS,I5); COMP(R1,R3); R0 = 0; IF GE R1 = R0;
    R2 = DM(RT_POS,I4); R2 = R2 + R1; CALL _tape_fold; DM(RT_POS,I4) = R2;
    R1 = DM(T_BLANK_FRAC,I5); DM(T_FRAC,I5) = R1;
    JUMP _rt_advance;
_tape_finish_write:
    // An untriggered THROW or a parked arm has no writes to publish.
    R0 = DM(_t_punch_started); R0 = PASS R0; IF EQ JUMP _rt_abort;
_tape_close:
    // Publish the complete private tape even for a punch lasting one frame.
    R8 = DM(_rt_writer); CALL _rt_row; CALL _tape_row;
    CALL _tape_slow_close;
    R0 = DM(RT_POS,I4); DM(_t_resume_pos) = R0;
    R0 = DM(_rt_goal); DM(_rt_written) = R0; CALL _rt_commit;
    R8 = DM(_rt_writer); CALL _rt_row;
    R0 = DM(_t_resume_pos); DM(RT_POS,I4) = R0; RTS;
_tape_share:
    R0 = DM(_rt_mode); R0 = PASS R0; IF NE JUMP _rt_busy;
    R0 = DM(_rt_load); R0 = PASS R0; IF GE JUMP _rt_busy;
    R8 = DM(6,I0); R1 = 15; COMP(R8,R1); IF GT JUMP _rt_invalid;
    R0 = DM(_rt_focus); COMP(R8,R0); IF EQ JUMP _rt_invalid;
    CALL _rt_row; R0 = DM(RT_DIRTY,I4); R0 = PASS R0; IF NE JUMP _rt_busy;
    R0 = DM(RT_LENGTH,I4); R0 = PASS R0; IF LE JUMP _rt_empty;
    DM(_t_share_length) = R0;
    R1 = RLY_TRACK_MAIN; R12 = R8 + R1; R8 = DM(_rt_focus); R8 = R8 + R1;
    R4 = RLY_SHARE; CALL _relay_pool; R0 = PASS R0; IF LT JUMP _rt_empty;
    R8 = DM(_rt_focus); R1 = RLY_TRACK_UNDO; R8 = R8 + R1; R4 = RLY_CLEAR; CALL _relay_pool;
    R8 = DM(_rt_focus); R1 = RLY_TRACK_T1; R8 = R8 + R1; R4 = RLY_CLEAR; CALL _relay_pool;
    R8 = DM(_rt_focus); R1 = RLY_TRACK_T2; R8 = R8 + R1; R4 = RLY_CLEAR; CALL _relay_pool;
    R8 = DM(_rt_focus); CALL _rt_row; CALL _tape_row;
    R0 = 0; DM(RT_PLAYING,I4) = R0; DM(RT_DIRTY,I4) = R0; DM(RT_POS,I4) = R0;
    DM(RT_UNDOABLE,I4) = R0; DM(RT_UNDONE,I4) = R0; DM(RT_AUDITION,I4) = R0;
    DM(RT_PREVIEW_END,I4) = R0; DM(RT_ARM_PLAY,I4) = R0; DM(RT_LANES,I4) = R0; DM(T_FRAC,I5) = R0; DM(T_SLIP,I5) = R0;
    CALL _tape_clear_starts;
    R1 = RLY_TRACK_MAIN; R1 = R8 + R1; DM(RT_SLOT,I4) = R1;
    R0 = DM(_t_share_length); DM(RT_LENGTH,I4) = R0;
    R0 = DM(RT_REVISION,I4); R0 = R0 + 1; DM(RT_REVISION,I4) = R0; JUMP _rt_schedule;
// R2 is at most one lap outside the tape, R3 is its length.
_tape_fold:
    COMP(R2,R3); IF GE R2 = R2 - R3;
    R2 = PASS R2; IF LT R2 = R2 + R3; RTS;
// Return the unsigned read offset from the writer at the configured spacing.
_tape_base_offset:
    R1 = DM(T_SPACING,I5); R0 = DM(T_RATE,I5);
_tape_rate_offset:
    F1 = FLOAT R1;
    R2 = 0x37800000; F1 = F1 * F2; F2 = FLOAT R3; F2 = F2 * F1; R2 = FIX F2;
    R0 = PASS R0; IF GE R2 = -R2;
    JUMP _tape_fold;
// R3 returns the active prefix length without changing its underlying stored tape.
_tape_length:
    R3 = DM(RT_LENGTH,I4);
_tape_length_frames:
    R0 = 4; COMP(R3,R0); IF LE RTS;
    R1 = DM(T_LOOP_Q16,I5); R1 = PASS R1; IF EQ RTS;
    R2 = FEXT R3 BY 0:16; R2 = R2 * R1 (SSI); R2 = LSHIFT R2 BY -16;
    R3 = LSHIFT R3 BY -16; R3 = R3 * R1 (SSI); R3 = R3 + R2;
    R3 = MAX(R3,R0); RTS;
// Scale the length in R3 by the Q16 cue in R1. Return frames in R2.
_tape_cue_frames:
    R2 = FEXT R3 BY 0:16; R2 = R2 * R1 (SSI); R2 = LSHIFT R2 BY -16;
    R0 = LSHIFT R3 BY -16; R0 = R0 * R1 (SSI); R2 = R2 + R0; RTS;
// Place the reader at R2 without changing the writer. R3 is the wrap length.
_tape_place_read:
    R1 = DM(RT_POS,I4); R2 = R2 - R1; CALL _tape_fold; R4 = R2;
    CALL _tape_base_offset; R2 = R4 - R2; CALL _tape_fold; DM(T_SLIP,I5) = R2; RTS;
// On CLEAR, the last live edits become the new blank-tape positions.
_tape_restore_cues:
    CALL _tape_row;
    R0 = DM(5,I0); R1 = FEXT R0 BY 0:16; DM(T_CUE_WRITE,I5) = R1;
    R0 = LSHIFT R0 BY -16; DM(T_CUE_READ,I5) = R0; RTS;
// A cue saved before the track was focused may have no absolute position.
_tape_restore_heads:
    CALL _tape_restore_cues;
    R3 = DM(RT_LENGTH,I4); R3 = PASS R3; IF EQ JUMP _rt_schedule;
    R2 = DM(6,I0); R2 = PASS R2; IF LT CALL _tape_cue_frames; DM(T_START_WRITE,I5) = R2;
    CALL _tape_length;
    R1 = DM(T_CUE_READ,I5); R2 = DM(7,I0); R2 = PASS R2; IF LT CALL _tape_cue_frames;
    DM(T_START_READ,I5) = R2;
    CALL _tape_fit_starts; CALL _tape_rewind; JUMP _rt_schedule;
// Seek end=0 carries an absolute blank-tape cue. Positive end is a live span.
_tape_seek:
    CALL _tape_row;
    R1 = RT_HOME_READ; COMP(R6,R1); IF EQ JUMP _tape_seek_live;
    R0 = DM(7,I0); R0 = PASS R0; IF EQ JUMP _tape_stage_cue;
_tape_seek_live:
    CALL _tape_length;
    R3 = PASS R3; IF LE JUMP _rt_schedule;
    R1 = DM(7,I0); COMP(R1,R3); IF NE JUMP _rt_schedule;
    R1 = DM(RT_PREVIEW_END,I4); R1 = PASS R1; IF NE JUMP _rt_schedule;
    R1 = RT_HOME_READ; COMP(R6,R1); IF EQ JUMP _tape_home;
    R4 = DM(6,I0); R1 = ABS R4; COMP(R1,R3); IF GT JUMP _rt_schedule;
    R1 = RT_SEEK_WRITE; COMP(R6,R1); IF NE JUMP _tape_seek_read;
    R2 = DM(T_START_WRITE,I5); R2 = R2 + R4; CALL _tape_fold; DM(T_START_WRITE,I5) = R2;
    R2 = DM(RT_POS,I4); R2 = R2 + R4; CALL _tape_fold; DM(RT_POS,I4) = R2;
    R0 = DM(_rt_writer); COMP(R0,R8); IF EQ CALL _rt_wave_reset;
    R4 = -R4; JUMP _tape_move_read;
_tape_seek_read:
    R2 = DM(T_START_READ,I5); R2 = R2 + R4; CALL _tape_fold; DM(T_START_READ,I5) = R2;
_tape_move_read:
    R2 = DM(T_SLIP,I5); R2 = R2 + R4; CALL _tape_fold; JUMP _tape_store_slip;
_tape_home:
    R0 = 0; DM(T_START_READ,I5) = R0;
    CALL _tape_base_offset; R1 = DM(RT_POS,I4); R2 = R2 + R1; CALL _tape_fold;
    R2 = -R2; CALL _tape_fold;
_tape_store_slip:
    DM(T_SLIP,I5) = R2; CALL _tape_transition; JUMP _rt_schedule;
_tape_stage_cue:
    R0 = DM(RT_LENGTH,I4); R0 = PASS R0; IF NE JUMP _rt_schedule;
    R0 = DM(6,I0); R0 = FEXT R0 BY 0:16;
    R1 = RT_SEEK_WRITE; COMP(R6,R1); IF NE JUMP _tape_stage_read;
    DM(T_CUE_WRITE,I5) = R0; JUMP _rt_schedule;
_tape_stage_read:
    DM(T_CUE_READ,I5) = R0; JUMP _rt_schedule;
// Resolve one 256-frame window, shared by both heads. R12 is in range.
// Four playback taps can span three windows at the join of a short tail.
_tape_address:
    R1 = LSHIFT R12 BY -8;
    R0 = DM(_t_key0); COMP(R0,R1); IF NE JUMP _t_other_windows;
_t_hit0: R0 = DM(_t_ptr0);
_t_address_offset:
    R1 = LSHIFT R12 BY 2; R0 = R0 + R1; I0 = R0; RTS;
_t_other_windows:
    R0 = DM(_t_key1); COMP(R0,R1); IF EQ JUMP _t_hit1;
    R0 = DM(_t_key2); COMP(R0,R1); IF EQ JUMP _t_hit2;
    R0 = DM(_t_key1); DM(_t_key2) = R0; R0 = DM(_t_ptr1); DM(_t_ptr2) = R0;
    R0 = DM(_t_key0); DM(_t_key1) = R0; R0 = DM(_t_ptr0); DM(_t_ptr1) = R0;
    DM(_t_key0) = R1;
    R8 = DM(_t_slot); R4 = RLY_READ_SPAN; CALL _relay_pool;
    // The slot is pinned by this motor's current revision for the whole block.
    // Bias this window by the full frame number once, so hits only add frame * 4.
    R1 = LSHIFT R12 BY 2; R0 = R0 - R1; DM(_t_ptr0) = R0;
    R8 = DM(_t_track); CALL _rt_row; CALL _tape_row; JUMP _t_hit0;
_t_hit1: R0 = DM(_t_ptr1); JUMP _t_address_offset;
_t_hit2: R0 = DM(_t_ptr2); JUMP _t_address_offset;
_tape_pcm:
    CALL _tape_address;
    R0 = DM(0,I0);
_tape_unpack_pcm:
    R1 = LSHIFT R0 BY 16; R1 = ASHIFT R1 BY -16; R0 = ASHIFT R0 BY -16;
    R2 = -15; F0 = FLOAT R0 BY R2; F1 = FLOAT R1 BY R2; RTS;
_tape_alt_gain:
    // Preserve the pool span contract while scaling an independent alternate.
    I0 = R4; I1 = R8; R8 = DM(_rt_writer); CALL _tape_row;
    R4 = I0; R8 = I1; R0 = DM(T_ACTIVE,I5); R0 = PASS R0; IF EQ RTS;
    F2 = DM(T_EFF_GAIN,I5); I2 = _t_alt_l; I3 = _t_alt_r;
    LCNTR = R9, DO _t_alt_sample UNTIL LCE;
        F0 = DM(I0,M6); F1 = DM(I1,M6); F0 = F0 * F2; F1 = F1 * F2;
        DM(I2,M6) = R0;
_t_alt_sample: DM(I3,M6) = R1;
    R4 = _t_alt_l; R8 = _t_alt_r; RTS;
// The native frame stores two halfwords per DSP word. Convert one centered
// MOD lane to a bipolar float, rejecting values outside the stock range.
_tape_mod_delta:
    R1 = 65535; R0 = R0 AND R1; R1 = 32512; COMP(R0,R1);
    R1 = 16384; IF GT R0 = R1; R0 = R0 - R1;
    F0 = FLOAT R0; R1 = 0x38800000; F0 = F0 * F1; RTS;
// Add the bipolar lane to its linear base (F4), bounded by the control's maximum (F3).
_tape_mod_level:
    CALL _tape_mod_delta; F0 = F0 + F4;
    R1 = 0; F0 = MAX(F0,F1); F0 = MIN(F0,F3); RTS;
_tape_modulate:
    R0 = DM(T_RATE,I5); DM(T_EFF_RATE,I5) = R0;
    R0 = DM(T_SPACING,I5); DM(T_EFF_SPACING,I5) = R0;
    R0 = DM(T_FEEDBACK,I5); DM(T_EFF_FEEDBACK,I5) = R0;
    R0 = DM(T_MIX,I5); DM(T_EFF_MIX,I5) = R0;
    R0 = DM(T_GAIN,I5); DM(T_EFF_GAIN,I5) = R0;
    R0 = 0; DM(T_EFF_POSITION,I5) = R0;
    R4 = DM(T_MOD_TYPE,I5); R4 = PASS R4; IF EQ RTS;
    CALL _tape_machine_type; COMP(R0,R4); IF NE JUMP _tape_mod_foreign;
    R0 = DM(T_MOD_PRIMED,I5); R0 = PASS R0; IF NE JUMP _tape_mod_current;
    R0 = 1; DM(T_MOD_PRIMED,I5) = R0; RTS;
_tape_mod_foreign:
    R0 = 0; DM(T_MOD_PRIMED,I5) = R0; RTS;
#define RELAY_MOD_LOW(word) R0 = DM(word,I0)
#define RELAY_MOD_HIGH(word) R0 = DM(word,I0); R0 = LSHIFT R0 BY -16
#define RELAY_MOD_READ(registry, word, half) half(word)
_tape_mod_current:
    R1 = 96; R0 = R8 * R1 (SSI); R1 = _rtm_mod_frame; R0 = R0 + R1; I0 = R0;
    RELAY_MOD_RATE(RELAY_MOD_READ); CALL _tape_mod_delta;
    R1 = 0x48800000; F0 = F0 * F1; R0 = FIX F0; R1 = DM(T_RATE,I5); R0 = R0 + R1;
    R1 = -131072; R0 = MAX(R0,R1); R1 = 131072; R0 = MIN(R0,R1); DM(T_EFF_RATE,I5) = R0;
    RELAY_MOD_SPACING(RELAY_MOD_READ); CALL _tape_mod_delta;
    R1 = 0x47800000; F0 = F0 * F1; R0 = FIX F0; R1 = DM(T_SPACING,I5); R0 = R0 + R1;
    R1 = 0; R0 = MAX(R0,R1); R1 = 65536; R0 = MIN(R0,R1); DM(T_EFF_SPACING,I5) = R0;
    R3 = 0x3f800000;
    RELAY_MOD_FEEDBACK(RELAY_MOD_READ); F4 = DM(T_FEEDBACK,I5); CALL _tape_mod_level; DM(T_EFF_FEEDBACK,I5) = R0;
    RELAY_MOD_MIX(RELAY_MOD_READ);
    F4 = DM(T_MIX,I5); CALL _tape_mod_level; DM(T_EFF_MIX,I5) = R0;
    R3 = T_GAIN_MAX;
    RELAY_MOD_GAIN(RELAY_MOD_READ); F4 = DM(T_GAIN,I5); CALL _tape_mod_level; DM(T_EFF_GAIN,I5) = R0;
    RELAY_MOD_POSITION(RELAY_MOD_READ); CALL _tape_mod_delta; DM(T_EFF_POSITION,I5) = R0; RTS;
#undef RELAY_MOD_READ
#undef RELAY_MOD_HIGH
#undef RELAY_MOD_LOW
_tape_machine_type:
    R0 = LSHIFT R8 BY -1; R0 = LSHIFT R0 BY 2; R1 = _rtm_mod_frame;
    R0 = R0 + R1; I0 = R0; R0 = DM(37,I0);
    R1 = 1; R1 = R8 AND R1; IF NE R0 = LSHIFT R0 BY -16;
    R1 = 65535; R0 = R0 AND R1; RTS;
// No pool allocation or per-sample work before a THROW note. Move the
// virtual head by one block at the effective signed Q16 rate.
_tape_blank:
    R0 = DM(T_THROW,I5); R0 = PASS R0; IF EQ RTS;
    I0 = _relay_timing; R3 = DM(1,I0); R3 = PASS R3; IF LE RTS;
    CALL _tape_length_frames;
    R0 = DM(T_EFF_RATE,I5); R0 = LSHIFT R0 BY 5;
    R1 = DM(T_BLANK_FRAC,I5); R0 = R0 + R1; R1 = FEXT R0 BY 0:16; DM(T_BLANK_FRAC,I5) = R1;
    R0 = ASHIFT R0 BY -16; R2 = DM(T_BLANK_POS,I5); COMP(R2,R3); IF GE R2 = R2 XOR R2;
    R2 = R2 + R0;
_tape_blank_wrap:
    COMP(R2,R3); IF LT JUMP _tape_blank_low;
    R2 = R2 - R3; JUMP _tape_blank_wrap;
_tape_blank_low:
    R2 = PASS R2; IF GE JUMP _tape_blank_ready;
    R2 = R2 + R3; JUMP _tape_blank_low;
_tape_blank_ready:
    DM(T_BLANK_POS,I5) = R2; RTS;
_tape_track:
    DM(_t_track) = R8;
    // Loading, sharing or enabling a tape can finish between transport edges.
    R0 = DM(_rt_running); R0 = PASS R0; IF EQ JUMP _tape_stopped;
    R0 = DM(RT_PLAYING,I4); R0 = PASS R0; IF NE JUMP _tape_motor_ready;
    R0 = DM(RT_LENGTH,I4); R0 = PASS R0; IF NE CALL _rt_start_motor;
    JUMP _tape_motor_ready;
_tape_stopped:
    R0 = 0; DM(RT_PLAYING,I4) = R0;
    R0 = 1; DM(T_STOPPED,I5) = R0;
_tape_motor_ready:
    R0 = DM(T_REWIND,I5); R0 = PASS R0; IF NE CALL _tape_rewind;
    CALL _tape_modulate;
    R0 = DM(T_EFF_RATE,I5); DM(_t_rate) = R0;
    R0 = DM(RT_LENGTH,I4);
    R0 = PASS R0; IF NE JUMP _tape_motor_span;
    R1 = DM(_rt_running); R1 = PASS R1; IF NE CALL _tape_blank;
_tape_motor_span:
    R0 = DM(RT_PREVIEW_END,I4); R0 = PASS R0; IF NE JUMP _tape_slice_offset;
    CALL _tape_length;
    DM(_t_span) = R3;
    R1 = DM(RT_POS,I4); COMP(R1,R3); IF LT JUMP _tape_trim_pos;
    R0 = 0; DM(RT_POS,I4) = R0; DM(T_FRAC,I5) = R0;
_tape_trim_pos:
    R0 = DM(_t_rate); R1 = DM(T_EFF_SPACING,I5); CALL _tape_rate_offset;
    R1 = DM(T_SLIP,I5); R2 = R2 + R1; CALL _tape_fold;
    F0 = DM(T_EFF_POSITION,I5); F1 = FLOAT R3; F0 = F0 * F1; R0 = FIX F0;
    R2 = R2 + R0; CALL _tape_fold;
    R1 = DM(T_SLIP,I5); R0 = R0 OR R1; R1 = DM(T_EFF_SPACING,I5); R0 = R0 OR R1; JUMP _tape_offset_ready;
_tape_slice_offset:
    R0 = DM(RT_LENGTH,I4); DM(_t_span) = R0;
    R0 = 65536; DM(_t_rate) = R0; R2 = 0;
_tape_offset_ready:
    DM(_t_separation) = R0; DM(_t_offset) = R2; DM(T_READ_OFFSET,I5) = R2;
    F2 = DM(T_EFF_MIX,I5); R3 = 0x3f800000; F3 = F3 - F2;
    // MAIN is capture-only: monitoring it would feed the final mix back into itself.
    R0 = DM(RT_SOURCE,I4); R1 = RT_INPUT_MAIN; COMP(R0,R1);
    IF EQ R3 = R3 XOR R3;
    DM(_t_dry_mix) = R3;
    R3 = PASS R3; R0 = 0; IF GT R0 = R0 + 1;
    R1 = DM(T_MONITOR,I5); DM(T_MONITOR,I5) = R0;
    COMP(R0,R1); IF LE JUMP _tape_monitor_ready;
    R1 = DM(RT_PLAYING,I4); R1 = PASS R1; IF EQ DM(RT_LAUNCH,I4) = R0;
_tape_monitor_ready:
    R0 = DM(RT_PLAYING,I4); R1 = DM(T_MONITOR,I5); R0 = R0 OR R1;
    R1 = DM(T_RESET,I5); R0 = R0 OR R1; DM(T_TAIL_BLOCK,I5) = R0;
    R0 = PASS R0; IF EQ JUMP _rt_step_next;
    R0 = DM(RT_SOURCE,I4); CALL _rt_inputs; DM(_t_left) = R4; DM(_t_right) = R8;
    R0 = DM(RT_SLOT,I4); DM(_t_slot) = R0;
    R0 = -1; DM(_t_key0) = R0; DM(_t_key1) = R0; DM(_t_key2) = R0;
    R1 = DM(_rt_writer); R0 = DM(_t_track); COMP(R0,R1); R0 = 0; IF NE JUMP _tape_write_gate;
    R1 = DM(_rt_armed); R1 = PASS R1; IF NE JUMP _tape_write_gate;
    R0 = DM(_rt_mode); R1 = 3; COMP(R0,R1); IF EQ R0 = R0 XOR R0;
_tape_write_gate:
    R2 = 1; DM(_t_admit) = R2;
    R0 = PASS R0; IF EQ JUMP _tape_write_mode;
    R1 = DM(T_THROW,I5); R1 = PASS R1; IF NE JUMP _tape_throw_gate;
    // A latched RESET writes continuously, even on blank tape. LEN wraps
    // the motor. Only a separate one-shot record command uses gate 1.
    R1 = 2; COMP(R0,R1); IF EQ JUMP _tape_reset_punch;
    R1 = DM(_rt_reset_track); R3 = DM(_t_track); R3 = R3 + 1;
    COMP(R1,R3); IF NE JUMP _tape_write_mode;
_tape_reset_punch:
    R1 = DM(_t_rate); JUMP _tape_punch;
_tape_throw_gate:
    // Read the real track note before the independent output envelope.
    R1 = DM(_rtm_note_gate); R2 = DM(_t_track); R2 = -R2; R1 = LSHIFT R1 BY R2;
    R2 = 1; R1 = R1 AND R2; DM(_t_admit) = R1;
    R3 = DM(_t_rate); R3 = PASS R3; IF EQ R1 = R1 XOR R1;
    DM(_t_throw_input) = R1;
_tape_punch:
    // Once started, keep printing feedback even between THROW notes.
    R1 = PASS R1; IF EQ JUMP _tape_punch_tail;
    DM(_t_punch_started) = R2;
_tape_punch_tail:
    R1 = DM(_t_punch_started); R1 = PASS R1;
    R0 = 2; IF EQ R0 = R0 XOR R0;
_tape_write_mode:
    DM(_t_gate) = R0;
    // Use cubic reconstruction at reduced speeds with WRITE closed. Keep
    // the existing linear feedback path while a write is in progress.
    R2 = 0; R0 = PASS R0; IF NE JUMP _tape_read_quality;
    R1 = DM(_t_span); R3 = 4; COMP(R1,R3); IF LT JUMP _tape_read_quality;
    R1 = DM(_t_rate); R1 = ABS R1; R3 = 65536; COMP(R1,R3); IF LT R2 = R2 + 1;
_tape_read_quality:
    DM(_t_cubic) = R2;
    R1 = DM(_t_rate); R1 = ABS R1; R2 = 65536; COMP(R1,R2);
    IF GE JUMP _tape_discard_average;
    R1 = PASS R1; IF EQ JUMP _tape_discard_average;
    R0 = PASS R0; IF NE JUMP _tape_write_ready;
_tape_discard_average:
    R1 = 0; DM(T_WRITE_COUNT,I5) = R1;
_tape_write_ready:
    R0 = DM(_t_gate); R1 = DM(T_RESET,I5); R0 = R0 OR R1;
    IF NE JUMP _tape_full_block;
    R0 = DM(RT_PLAYING,I4); R0 = PASS R0; IF EQ JUMP _tape_dry_block;
    R0 = DM(_t_rate); R0 = PASS R0; IF EQ JUMP _tape_dry_block;
    R0 = DM(_t_span); R0 = PASS R0; IF LE JUMP _tape_dry_block;
_tape_full_block:
    // The pool lookup preserves these mixer scratch registers. Control
    // changes are applied before this block, so hold gain and mix in registers.
    R9 = 32767; R11 = -32768;
    F13 = DM(T_EFF_GAIN,I5); F14 = DM(T_EFF_MIX,I5);
    R0 = DM(RT_POS,I4); DM(_t_wave_start) = R0;
    R5 = 0;
_tape_sample:
    R0 = LSHIFT R5 BY 2; R1 = DM(_t_left); R1 = R1 + R0; I0 = R1;
    R1 = DM(_t_right); R1 = R1 + R0; I1 = R1; F1 = DM(0,I0); F2 = DM(0,I1);
    F1 = F1 * F13; F2 = F2 * F13; DM(_t_dry_l) = R1; DM(_t_dry_r) = R2;
    R0 = DM(RT_PLAYING,I4); R1 = DM(_t_rate); R0 = PASS R0;
    IF EQ JUMP _tape_park; R1 = PASS R1; IF EQ JUMP _tape_park;
    R3 = DM(_t_span); R3 = PASS R3; IF LE JUMP _tape_park;
    R12 = DM(RT_POS,I4); R1 = DM(_t_offset); R12 = R12 + R1;
    COMP(R12,R3); IF GE R12 = R12 - R3; R12 = PASS R12; IF LT R12 = R12 + R3;
    DM(_t_read) = R12;
    R2 = DM(T_FRAC,I5); R2 = PASS R2; IF EQ JUMP _tape_exact;
    R2 = DM(_t_cubic); R2 = PASS R2; IF NE JUMP _tape_cubic;
    CALL _tape_pcm;
    DM(_t_interp_l) = R0; DM(_t_interp_r) = R1;
    R12 = DM(_t_read); R12 = R12 + 1; R3 = DM(_t_span); COMP(R12,R3); IF GE R12 = R12 - R3;
    CALL _tape_pcm;
    R2 = DM(T_FRAC,I5); R3 = -16; F2 = FLOAT R2 BY R3;
    F3 = DM(_t_interp_l); F0 = F0 - F3; F0 = F0 * F2; F0 = F0 + F3;
    F3 = DM(_t_interp_r); F1 = F1 - F3; F1 = F1 * F2; F1 = F1 + F3;
    JUMP _tape_heard;
_tape_exact:
    CALL _tape_pcm; JUMP _tape_heard;
_tape_cubic:
    // Catmull-Rom through four consecutive cells (a, b, c, d), with phase
    // t between b and c. Resolve just one span when all four are contiguous.
    R1 = R12 + 1; R1 = R1 + 1; COMP(R1,R3); IF GE JUMP _tape_cubic_wrap;
    R12 = PASS R12; IF EQ JUMP _tape_cubic_wrap;
    R1 = 255; R1 = R12 AND R1; IF EQ JUMP _tape_cubic_wrap;
    R2 = 253; COMP(R1,R2); IF GT JUMP _tape_cubic_wrap;
    CALL _tape_address;
    R0 = DM(0,I0); CALL _tape_unpack_pcm; DM(_t_interp_l) = R0; DM(_t_interp_r) = R1;
    R0 = DM(1,I0); CALL _tape_unpack_pcm; DM(_t_next_l) = R0; DM(_t_next_r) = R1;
    R0 = DM(2,I0); CALL _tape_unpack_pcm; DM(_t_outer_l) = R0; DM(_t_outer_r) = R1;
    R0 = DM(-1,I0); CALL _tape_unpack_pcm; JUMP _tape_cubic_mix;
_tape_cubic_wrap:
    CALL _tape_pcm; DM(_t_interp_l) = R0; DM(_t_interp_r) = R1;
    R12 = R12 + 1; R3 = DM(_t_span); COMP(R12,R3); IF GE R12 = R12 - R3;
    CALL _tape_pcm;
    DM(_t_next_l) = R0; DM(_t_next_r) = R1;
    R12 = R12 + 1; R3 = DM(_t_span); COMP(R12,R3); IF GE R12 = R12 - R3;
    CALL _tape_pcm; DM(_t_outer_l) = R0; DM(_t_outer_r) = R1;
    R12 = DM(_t_read); R12 = R12 - 1; R3 = DM(_t_span);
    R12 = PASS R12; IF LT R12 = R12 + R3;
    CALL _tape_pcm;
_tape_cubic_mix:
    // u = 1 - t, h = t*u/2. The weights sum to one at every phase.
    R2 = DM(T_FRAC,I5); R3 = -16; F2 = FLOAT R2 BY R3;
    R3 = 0x3f800000; F3 = F3 - F2;
    R4 = 0x3f000000; F4 = F4 * F2; F4 = F4 * F3;
    F6 = F4 * F3; F7 = F4 * F2; // Magnitudes of the two outside weights.
    F8 = F6 + F6; F8 = F8 - F7; F8 = F8 + F3; // b weight
    F10 = F7 + F7; F10 = F10 - F6; F10 = F10 + F2; // c weight
    F0 = F0 * F6; F1 = F1 * F6;
    F2 = DM(_t_outer_l); F3 = DM(_t_outer_r);
    F2 = F2 * F7; F3 = F3 * F7; F0 = F0 + F2; F1 = F1 + F3;
    F2 = DM(_t_interp_l); F3 = DM(_t_interp_r);
    F2 = F2 * F8; F3 = F3 * F8; F0 = F2 - F0; F1 = F3 - F1;
    F2 = DM(_t_next_l); F3 = DM(_t_next_r);
    F2 = F2 * F10; F3 = F3 * F10; F0 = F0 + F2; F1 = F1 + F3;
    // Limit overshoot to the signed PCM range.
    R2 = 0xbf800000; F0 = MAX(F0,F2); F1 = MAX(F1,F2);
    R2 = 0x3f7ffe00; F0 = MIN(F0,F2); F1 = MIN(F1,F2);
_tape_heard:
    DM(_t_wet_l) = R0; DM(_t_wet_r) = R1;
    R2 = DM(T_FRAC,I5); R3 = DM(_t_rate); R2 = R2 + R3;
    R3 = 65535; R3 = R2 AND R3; DM(T_FRAC,I5) = R3; R2 = ASHIFT R2 BY -16; DM(_t_delta) = R2;
    R2 = DM(_t_gate); R2 = PASS R2; IF EQ JUMP _tape_advance;
    R2 = DM(_t_rate); R2 = ABS R2; R3 = 65536; COMP(R2,R3);
    IF LT JUMP _tape_slow_write;
    R2 = DM(_t_separation); R2 = PASS R2; IF NE JUMP _tape_print;
    F0 = DM(T_LAST_L,I5); F1 = DM(T_LAST_R,I5);
_tape_print:
    R2 = DM(T_TONE_ALPHA,I5); R2 = PASS R2; IF NE CALL _tape_tone_commit;
    F2 = DM(T_EFF_FEEDBACK,I5); F0 = F0 * F2; F1 = F1 * F2;
    R2 = DM(_t_admit); R2 = PASS R2; IF NE CALL _tape_add_input;
    R2 = 0xbf800000; F0 = MAX(F0,F2); F1 = MAX(F1,F2);
    R2 = 0x3f7ffe00; F0 = MIN(F0,F2); F1 = MIN(F1,F2);
    R2 = DM(_t_separation); R2 = PASS R2; IF NE JUMP _tape_pack;
    DM(_t_wet_l) = R0; DM(_t_wet_r) = R1;
_tape_pack:
    R2 = 0x47000000; F0 = F0 * F2; F1 = F1 * F2; R0 = FIX F0; R1 = FIX F1;
    R9 = MIN(R9,R0); R11 = MAX(R11,R0); R9 = MIN(R9,R1); R11 = MAX(R11,R1);
    R2 = 65535; R1 = R1 AND R2; R0 = LSHIFT R0 BY 16; R0 = R0 OR R1; DM(_t_word) = R0;
    R12 = DM(RT_POS,I4); CALL _tape_address; R0 = DM(_t_word); DM(0,I0) = R0;
    R2 = DM(_t_delta); R1 = ABS R2; R3 = 2; COMP(R1,R3); IF LT JUMP _tape_advance;
    R2 = PASS R2; IF GT R12 = R12 + 1; IF LT R12 = R12 - 1;
    R3 = DM(_t_span); COMP(R12,R3); IF GE R12 = R12 - R3; R12 = PASS R12; IF LT R12 = R12 + R3;
    CALL _tape_address; R0 = DM(_t_word); DM(0,I0) = R0;
_tape_advance:
    R0 = DM(RT_POS,I4); R2 = DM(_t_delta); R0 = R0 + R2;
    R3 = DM(_t_span);
_tape_wrap: COMP(R0,R3); IF LT JUMP _tape_wrap_low; R0 = R0 - R3; JUMP _tape_wrap;
_tape_wrap_low: R0 = PASS R0; IF GE JUMP _tape_position; R0 = R0 + R3; JUMP _tape_wrap_low;
_tape_position:
    R1 = DM(RT_PREVIEW_END,I4); R1 = PASS R1; IF EQ JUMP _tape_set_pos;
    R2 = DM(RT_POS,I4); R2 = R2 + 1; COMP(R2,R1); IF LT JUMP _tape_set_pos;
    R0 = 0; DM(RT_PREVIEW_END,I4) = R0; DM(RT_PLAYING,I4) = R0;
_tape_set_pos: DM(RT_POS,I4) = R0; JUMP _tape_output;
_tape_park: R0 = 0; DM(_t_wet_l) = R0; DM(_t_wet_r) = R0;
_tape_output:
    F0 = DM(_t_wet_l); F1 = DM(_t_wet_r); DM(T_LAST_L,I5) = R0; DM(T_LAST_R,I5) = R1;
    R2 = DM(T_RESET,I5); R2 = PASS R2; IF EQ JUMP _tape_mix;
    F3 = FLOAT R2; R2 = R2 - 1; DM(T_RESET,I5) = R2;
    R2 = 0x3d800000; F3 = F3 * F2;
    F2 = DM(12,I5); F2 = F2 - F0; F2 = F2 * F3; F0 = F0 + F2;
    F2 = DM(13,I5); F2 = F2 - F1; F2 = F2 * F3; F1 = F1 + F2;
_tape_mix:
    R2 = LSHIFT R5 BY 2; R3 = I5; R2 = R2 + R3; I0 = R2;
    F3 = DM(_t_dry_mix);
    F0 = F0 * F14; F1 = F1 * F14;
    F2 = DM(_t_dry_l); F2 = F2 * F3; F0 = F0 + F2; DM(T_LEFT,I0) = R0;
    F2 = DM(_t_dry_r); F2 = F2 * F3; F1 = F1 + F2; DM(T_RIGHT,I0) = R1;
    R0 = DM(_t_gate); R1 = 1; COMP(R0,R1); IF NE JUMP _tape_next_sample;
    R0 = DM(_rt_written); R0 = R0 + 1; DM(_rt_written) = R0;
    R1 = DM(_t_span); COMP(R0,R1); IF LT JUMP _tape_next_sample;
    R0 = 0; DM(_t_gate) = R0;
_tape_next_sample:
    R5 = R5 + 1; R0 = 32; COMP(R5,R0); IF LT JUMP _tape_sample;
    COMP(R9,R11); IF LE CALL _rt_wave_merge;
    R8 = DM(_t_track); R0 = DM(_rt_writer); COMP(R8,R0); IF NE JUMP _rt_step_next;
    R0 = DM(_rt_mode); R1 = 1; COMP(R0,R1); IF NE JUMP _rt_step_next;
    R0 = DM(_rt_armed); R0 = PASS R0; IF NE JUMP _rt_step_next;
    R0 = DM(_rt_written); R1 = DM(_t_span); COMP(R0,R1); IF LT JUMP _rt_step_next;
    CALL _tape_close; JUMP _rt_step_next;

_tape_dry_block:
    // A parked motor with no write or transition emits only the dry mix.
    // Keep the general mix's float operations and the rounded dry scratch.
    R0 = 0; DM(T_LAST_L,I5) = R0; DM(T_LAST_R,I5) = R0;
    F5 = DM(T_EFF_MIX,I5); F5 = F0 * F5;
    F4 = DM(T_EFF_GAIN,I5); F6 = DM(_t_dry_mix);
    R0 = DM(_t_left); I0 = R0; R0 = DM(_t_right); I1 = R0;
    R0 = I5; R1 = 128; R0 = R0 + R1; I2 = R0; R0 = R0 + R1; I3 = R0;
    LCNTR = 32, DO _tape_dry_sample UNTIL LCE;
        F1 = DM(I0,M6); F2 = DM(I1,M6);
        F1 = F1 * F4; F2 = F2 * F4;
        DM(_t_dry_l) = R1; DM(_t_dry_r) = R2;
        F1 = DM(_t_dry_l); F2 = DM(_t_dry_r);
        F1 = F1 * F6; F2 = F2 * F6;
        F1 = F5 + F1; F2 = F5 + F2;
        DM(I2,M6) = R1;
_tape_dry_sample: DM(I3,M6) = R2;
    R8 = DM(_t_track);
    JUMP _rt_step_next;

// Add fresh input to the write head. The dry monitor uses its own gain.
_tape_add_input:
    F2 = DM(_t_dry_l); F0 = F0 + F2; F2 = DM(_t_dry_r); F1 = F1 + F2; RTS;

// Filter only the wet signal on its way back to tape. F0/F1 are stereo
// feedback, F2 is alpha. The slow monitor can preview without advancing it.
_tape_tone_commit:
    CALL _tape_tone_sample;
    DM(T_TONE_L,I5) = F0; DM(T_TONE_R,I5) = F1;
    RTS;
_tape_tone_sample:
    F3 = DM(T_TONE_L,I5); F4 = DM(T_TONE_R,I5);
    F0 = F0 - F3; F1 = F1 - F4;
    F0 = F0 * F2; F1 = F1 * F2;
    F0 = F0 + F3; F1 = F1 + F4; RTS;

#include "slow-write.inc"

.SECTION/DM seg_dmda;
.GLOBAL _rtm_tapes;
.VAR _rtm_tapes[2048];
.VAR _t_alt_l[32];
.VAR _t_alt_r[32];
.VAR _t_arm_grid;
.VAR _t_wave_start;
.VAR _t_span;
.VAR _t_dry_mix;
.VAR _t_track;
.VAR _t_slot;
.VAR _t_share_length;
.VAR _t_key0;
.VAR _t_key1;
.VAR _t_key2;
.VAR _t_ptr0;
.VAR _t_ptr1;
.VAR _t_ptr2;
.VAR _t_rate;
.VAR _t_delta;
.VAR _t_offset;
.VAR _t_separation;
.VAR _t_left;
.VAR _t_right;
.VAR _t_gate;
.VAR _t_admit;
.VAR _t_throw_input;
.VAR _t_punch_started;
.VAR _t_dry_l;
.VAR _t_dry_r;
.VAR _t_wet_l;
.VAR _t_wet_r;
.VAR _t_interp_l;
.VAR _t_interp_r;
.VAR _t_next_l;
.VAR _t_next_r;
.VAR _t_outer_l;
.VAR _t_outer_r;
.VAR _t_cubic;
.VAR _t_word;
.VAR _t_read;
.VAR _t_resume_pos;
// Linear amplitude 10^(dB/20), rounded to float32, from -18 through +6 dB.
.VAR _t_gain_db[RT_GAIN_DB_STEPS] =
    0x3e00e9f9, 0x3e10a4d3, 0x3e224b06, 0x3e361887, 0x3e4c509b,
    0x3e653ebb, 0x3e809bcc, 0x3e904d1c, 0x3ea1e89b, 0x3eb5aa1a,
    0x3ecbd4b4, 0x3ee4b3b6, 0x3f004dce, 0x3f0ff59a, 0x3f21866c,
    0x3f353bef, 0x3f4b5918, 0x3f642905, 0x3f800000, 0x3f8f9e4d,
    0x3fa12478, 0x3fb4ce08, 0x3fcaddc8, 0x3fe39ea9, T_GAIN_MAX;
.SECTION/PM seg_pmco;
