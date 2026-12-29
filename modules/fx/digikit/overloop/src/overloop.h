// Overloop's engine: the constants that can be tuned and the layout of its state. Shared by the SHARC sources and read
// by the rig tests. Decimal values only.

// Frames of the crossfade at the loop's seam (its end into the frames before its start): 10 ms. A loop shorter than
// four times this uses a quarter of its length.
#define OL_SEAM 480
// Frames of the declick when the loop starts again at a START (the engine's weight of it is 1/256 a frame).
#define OL_JUMP_FRAMES 256
// Frames of the loop side's fade when the transport stops (out) and when it runs again (in), with an eased weight. The
// engine moves the weight by 1/256 a frame, so this is 256.
#define OL_TFADE_FRAMES 256
// The smallest buffers the engine works with, in frames.
#define OL_MIN_FRAMES 4096
// The master stage of DT2 1.17 multiplies its sum by this (+10 dB, 3.1623: the literal 'R4 = 0x404a6320' of the master
// function, offset 0x1ad) before its clip and the volume ramp. A send effect's output that the engine adds (the wet mailbox)
// gets this and the ramp; the tap is divided by both.
#define OL_MASTER_BOOST 0x404a6320
// The position receiver keeps its last usable record for half a second. Keep recording a known run across the same
// grace period. Only the boundary count says whether a gap lost a musical step. A single new boundary takes effect in
// the block that delivers it.
#define OL_POSITION_GRACE 750
// The tap is divided by at most 1024 (a master gain below 1/1024 counts as 1/1024).
#define OL_INV_FLOOR 0x3a800000
// A sample of the output with the send effect's output added stays within +-7.9 (the framework's bound is 8).
#define OL_WET_BOUND 0x40fccccd
#define OL_WET_FLOOR 0xc0fccccd

// The state, in words. It is zero when the adapter resets it.
#define OL_INIT 0
// frames processed so far (wraps)
#define OL_T 1
// frames of each buffer, and their byte addresses (the left plane; the right plane follows it)
#define OL_N 2
#define OL_BUF0 3
#define OL_BUF1 4
// Earliest valid signed loop phase (negative when there are pre-seam samples).
#define OL_COPY_FLOOR 5
// The rolling record's next frame, and the frames it holds before that one (at most N).
#define OL_W 6
#define OL_VALID 7
// The loop: phases before OL_BACKED read the second buffer. The rest are still in the record.
#define OL_LOOP 8
#define OL_BACKED 9
#define OL_BASE 10
#define OL_L 11
#define OL_PHASE 12
// phases below OL_SILENT were never recorded and are silence; OL_PRE: the frames before the loop's start were recorded
#define OL_SILENT 13
#define OL_PRE 14
// the seam's frames and their reciprocal (float)
#define OL_X 15
#define OL_XINV 16
// steps of the pattern the loop came from, cut or not, loops taken
#define OL_STEPS 17
#define OL_CUT 18
#define OL_COUNT 19
// the crossfader as applied (float); held at LOOP until the home has seen the loop; the loop is being dropped
#define OL_GAIN 20
#define OL_HELD 21
#define OL_DROP 22
// the declick after a restart: frames left, and the phase the old head reads
#define OL_JUMP 23
#define OL_OLD 24
// the controls: armed, and the counters last read (OL_CTL: 1 once they were read)
#define OL_ARMED 25
#define OL_CTL 26
#define OL_ARM_SEQ 27
#define OL_DROP_SEQ 28
// the position record of the last block was valid: its send count and its boundary count
#define OL_HAVE 29
#define OL_TX 30
#define OL_BSEQ 31
// a run of boundaries is followed: its generation (OL_GEN_OK: one was seen), pattern, length in steps, last step
#define OL_RUN 32
#define OL_GEN_OK 33
#define OL_GEN 34
#define OL_PAT 35
#define OL_LEN 36
#define OL_STEP 37
// OL_T at the run's first boundary, and the boundaries of the run
#define OL_RUN_T 38
#define OL_RUN_N 39
// OL_CYC: OL_CYC_T is a boundary of step 0 and every step since came in order. OL_CYC_LEN: frames of the last whole
// cycle of this pattern (0: none yet). OL_NEXT: the frames an armed change would keep now (0: not known).
#define OL_CYC 40
#define OL_CYC_T 41
#define OL_CYC_LEN 42
#define OL_NEXT 43
// this block: the input and output blocks, the block count, the parameter words, the crossfader's target (float)
#define OL_IN 44
#define OL_OUT 45
#define OL_BLOCK 46
#define OL_PARAMS 47
#define OL_TARGET 48
#define OL_TAP_SET 49
// The wet mailbox: LW_SEQ at the last block, 1 once it was read, 1 when this block adds it; the tap's factor (float).
#define OL_WET_SEEN 50
#define OL_WET_INIT 51
#define OL_WET_OK 52
#define OL_INV 53
// blocks in a row in which the position record did not move (it came again)
#define OL_SAME 54
// The transport (finding 365). OL_TRUN: 1 while the loop side plays, from a capture or the first boundary after the
// transport ran again until a record says it stopped or paused. OL_TF: frames of the loop side's fade, 0 (silent) to
// OL_TFADE_FRAMES (full); it moves a frame at a time towards OL_TRUN. OL_HALT: the loop's phase when the transport stopped,
// where a CONTINUE goes on. OL_PAUSED: the transport is paused (a CONTINUE follows), not stopped (a START follows).
#define OL_TRUN 55
#define OL_TF 56
#define OL_HALT 57
#define OL_PAUSED 58
// The last boundary, for a CONTINUE: the loop's phase there, its step, OL_T there and its generation; OL_BOK 0 none, 1 it
// began a generation (its step may be a part of one), 2 it began a whole step. OL_BLEN: the frames of the last whole step
// (two boundaries in order in one generation), 0 not known.
#define OL_BPH 59
#define OL_BSTEP 60
#define OL_BT 61
#define OL_BGEN 62
#define OL_BOK 63
#define OL_BLEN 64
// After a CONTINUE that repeated the step that was playing: at the boundary of step OL_SYNC - 1 the loop is set to phase
// OL_SYNC_PH, where that step begins in it (the stock sequencer goes on from the point it had scheduled, a little after the
// one that was heard when it paused). 0: nothing pending.
#define OL_SYNC 65
#define OL_SYNC_PH 66
#define OL_WAVE_MIN_L 67
#define OL_WAVE_MAX_L 68
#define OL_WAVE_MIN_R 69
#define OL_WAVE_MAX_R 70
#define OL_WAVE_LAST 71
#define OL_WAVE_EDGE 72
#define OL_WAVE_PART 73
// PRISM's selected send follows the master loop's rolling and preserved frame indices.
#define OL_SEND0 74
#define OL_SEND1 75
#define OL_SEND_VALID 76
#define OL_SEND_SILENT 77
#define OL_SEND_PRE 78
#define OL_SEND_NOW 79
#define OL_SEND_SET 80
// The send pass borrows the mix state and restores it before the master pass.
#define OL_MAIN_BUF0 81
#define OL_MAIN_BUF1 82
#define OL_MAIN_SILENT 83
#define OL_MAIN_PRE 84
#define OL_MAIN_JUMP 85
#define OL_MAIN_OLD 86
#define OL_MAIN_TF 87
// Ticket granted by the resident adapter and its reply to the performance page.
#define OL_AUX_TICKET 88
#define OL_AUX_STATUS 89
#define OL_STATE_WORDS 90
#define OL_STATE_BYTES 360
