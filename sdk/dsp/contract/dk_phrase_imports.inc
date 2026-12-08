// Experimental exclusive phrase-FX capability (DTII 1.17 first); the layout's version is PH_VERSION.
// Include this in the engine's SHARC entry source. C uses dk/phrase.h;
// dk_phrase.inc alone contains the shared numeric layout without imports.
#include "dk_phrase.inc"
// The loop effect's tap and the wet mailbox (LT_*, LW_*): the phrase effect hears the loop through the one and gives its
// output to the loop effect through the other while that runs.
#include "dk_loop.inc"

// Read-only 64-word coherent control mailbox from core/phrase-control.
// Importing this makes one FX (no voices) the exclusive phrase effect.
// Loading fails if the control provider is absent or another owner
// is loaded. Consume only valid, enabled frames for this owner generation.
// The input is the effect framework's (the route the record declares); emit only the wet signal.
.EXTERN _phrase_control_info;

// 32-word engine status mailbox from core/phrase-control. Publish the ABI
// magic/version, owner generation and matching HEARTBEAT/SEQ_END. The engine
// owns every status word.
.EXTERN _phrase_status;

// Read-only two-bank lease descriptor from core/loop-storage, separate from
// the loop lease. The phrase engine's bank is the first; the second is the loop
// effect's (dk_loop.inc). Validate magic/version, the bank's extent and frame
// capacity before access; do not assume a fixed address or bank size.
// Initialize frames before reading them.
.EXTERN _phrase_storage_info;

// The loop effect's tap (68 words, LT_*) and the wet mailbox (68 words, LW_*), both of core/loop-storage. The engine reads
// the tap and LW_TAKEN; it writes the mailbox's head, LW_SEQ and its samples. With no loop effect in the image LW_TAKEN never
// moves: the engine then hears the tracks only and gives its whole output to the FX return.
.EXTERN _loop_tap;
.EXTERN _loop_wet;
// PRISM writes the live send (LI_*); Overloop publishes the captured send (LT_*).
.EXTERN _loop_send;
.EXTERN _loop_send_tap;
