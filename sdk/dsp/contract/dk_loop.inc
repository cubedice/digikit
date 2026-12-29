// The loop effect (Overloop): its controls, its status, its tap and the wet mailbox. Pure numeric definitions, shared by the
// control home (core/loop-control, through <dk/loop.h>), the pages (core/loop-display, core/phrase-ui), the loop effect's
// engine and the phrase effect's engine (PRISM). DTII OS 1.17 only.
//
// Controls. The home holds them outside the kit; the fx service hands them to the engine as the parameter words of the
// effect's row (it asks the home for the values instead of the kit). LP_* is the index of a raw value and of its parameter
// word; a raw value is 0 .. 127.
//   XFAD   the crossfader: 0 LIVE .. 127 LOOP (the word is a float 0 .. 1)
//   ARM    a counter: each change arms the engine, or disarms it when it is armed (the word is the count as a float)
//   DROP   a counter: each change drops the loop
//   SEEN   the low seven bits of the last loop count the home has read from the status. The engine holds the crossfader
//          at LOOP from an armed change until SEEN is its count: the home has then set XFAD to 127 itself.
#define LP_XFAD 0
#define LP_ARM 1
#define LP_DROP 2
#define LP_SEEN 3
#define LP_COUNT 4
#define LP_MAX 127
// Status: the engine publishes 16 OVL1 words in _loop_ui_status after every block. Words 7, 14 and 15 are reserved zero.
#define LS_MAGIC_VALUE 0x4f564c31
#define LS_WORDS 16
#define LS_MAGIC 0
#define LS_HEARTBEAT 1
// The OVL3 reply carries the engine's words 1..6 and 8..13 at the same indices. Seed the check with its magic, then
// rotate it left by LS_WIRE_ROT and XOR each payload word in index order. The receiver restores the OVL1 layout.
// A copy of the cells on the device can hold rows 17 to 20 of one block's reply and rows 29 to 31 of another's (finding
// 399), and the status changes every block, so while the transport played a carrier written anew in each block was
// refused in most copies. core/dsp-link latches the carrier in the first block of each group of LS_WIRE_HOLD (by its
// beat, _dl_beat; the groups of PRISM's reply, dk_phrase.inc, and RELAY's) and sends the same carrier in all of them.
#define LS_WIRE_MAGIC 0x4f564c33
#define LS_WIRE_WORDS 14
#define LS_WIRE_CHECK 7
#define LS_WIRE_HOLD 4
#define LS_WIRE_ROT 5
// LS_STATE: the bits below, and the count of loops taken from bit 8 up. An engine that starts (a load, a reset of its state, a
// lease that moved) goes on counting from the count the mailbox shows, so a loop taken after a restart has a count no reader
// has seen before.
#define LS_STATE 2
#define LS_LOOP 1
#define LS_ARMED 2
#define LS_CUT 4
#define LS_TRACK 8
#define LS_NEXT_CUT 16
#define LS_HELD 32
// LS_STOPPED: a loop is held and the transport has stopped or paused: the loop side fades out and is silent until the
// transport runs again (the input plays as at LIVE; the crossfader and the loop are kept).
#define LS_STOPPED 64
// PEAK uses two bytes per interval (negative then positive magnitude) when this flag is set.
#define LS_WAVE_PRECISE 128
#define LS_COUNT_SHIFT 8
// The loop's frames (0: none), the frames an armed change would keep now (0: not known), the loop's phase in frames, the
// crossfader as applied (float).
#define LS_LOOP_FRAMES 3
#define LS_NEXT_FRAMES 4
#define LS_PHASE 5
#define LS_GAIN 6
// LS_STEPS: the steps of the pattern the loop came from, the steps of the pattern that plays (from bit 8) and its step
// (from bit 16); the last two are 0 while no pattern is followed.
// The high byte carries AUX status (dk_aux.inc).
#define LS_STEPS 9
#define LS_CAPACITY 10
// Display overview of the rolling record (zero from older engines). T is the number of recorded frames, modulo 2^32.
// Every 512 frames the low half of PEAK gets a completed interval. Its upper half is the unfinished interval at
// capture; EDGE is T at capture. LS_WAVE_PRECISE: round the largest negative and positive magnitudes on either
// channel outward to bytes (0..255). Engines without the flag sent L negative/positive then R negative/positive,
// one nibble each from the low end.
#define LS_WAVE_T 8
#define LS_WAVE_PEAK 11
#define LS_WAVE_EDGE 12
#define LS_WAVE_SILENT 13
#define LS_WAVE_COLUMNS 120
// The tap: the loop times the crossfader as applied, one block, at the level of the mix before the master stage: divided by the
// master stage's gain after its sum at the end of the block (its +10 dB and the volume ramp; at most 1024 times). The engine
// writes it after every block; a reader in the next block uses it while the engine runs (LW_TAKEN moved since its last block)
// and LT_FLAGS has LT_AUDIBLE. 68 words, in core/loop-storage.
#define LT_MAGIC_VALUE 0x4c544150
#define LT_VERSION_VALUE 1
#define LT_WORDS 68
#define LT_MAGIC 0
#define LT_VERSION 1
#define LT_BLOCK 2
#define LT_FLAGS 3
#define LT_LEFT 4
#define LT_RIGHT 36
// LT_FLAGS: LT_AUDIBLE while a loop is mixed, and the count of loops taken from bit LT_COUNT_SHIFT up (a reader sees a new loop
// in the block after the one it was taken in).
#define LT_AUDIBLE 1
#define LT_COUNT_SHIFT 8
// The live send of PRISM, before the repeater. PRISM writes _loop_send before the master callback. Overloop reads a
// current block and publishes the corresponding captured send as _loop_send_tap. The send tap uses the LT layout and
// carries the same LT_BLOCK as the master tap. It is already at send level, scaled by the applied crossfader.
#define LI_MAGIC_VALUE 0x4c534e44
#define LI_WORDS 68
#define LI_MAGIC 0
#define LI_BLOCK 2
#define LI_LEFT 4
#define LI_RIGHT 36
#define LI_BANK_BYTES 0x00800000
// The wet mailbox: a send effect's output that the loop effect adds behind its crossfader, at the master stage's gain after
// its sum, in the same block (the send effects run before the master stage, the loop effect after it). One writer a word:
// the send effect writes the head, LW_SEQ and the samples, the loop effect LW_TAKEN. LW_SEQ counts the blocks the send effect
// wrote (it moves after the samples are there); LW_TAKEN counts the blocks the loop effect finished. A reader takes a block
// when the other's count moved since its own last block. 68 words, in core/loop-storage.
#define LW_MAGIC_VALUE 0x4c574554
#define LW_VERSION_VALUE 1
#define LW_WORDS 68
#define LW_MAGIC 0
#define LW_VERSION 1
#define LW_SEQ 2
#define LW_TAKEN 3
#define LW_LEFT 4
#define LW_RIGHT 36
