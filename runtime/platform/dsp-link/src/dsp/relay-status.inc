// RELAY's replies share the fourteen cells with Overloop's carrier
// (loop-status.inc) and PRISM's packets (dk_phrase.inc), by the block's beat in
// groups of four (LS_WIRE_HOLD). A copy of the cells on the device can hold rows
// 17..20 of one block's reply and rows 29..31 of another's (finding 399), so a
// reply stays the same in the four blocks of its group, and a copy that mixes
// two of them is whole. Of each sixteen beats:
// - 0..3: Overloop's carrier; a file transfer's reply while Overloop has none.
// - 4..7: PRISM's packet while PRISM is on; else a transfer's reply, or
//   Overloop's carrier.
// - 8..11: a transfer's reply; else PRISM's packet or Overloop's carrier.
// - 12..15: RELAY's control snapshot (its status and the command it
//   acknowledges), latched in beat 12 from the engine's mailbox. The latch
//   clears the mailbox's header, which starts the engine's next waveform window
//   (relay-track's engine.s). During a transfer only every fourth turn of
//   sixteen beats (beat bits 4 and 5 clear) latches one; the other turns, and a
//   group without a snapshot, send the transfer's reply or leave the cells.
// The transfer's reply is the pinned response, the same until the ColdFire's
// next request. With Overloop's carrier it gets 11 of 16 blocks, 7 with PRISM.
// Uses R0, R3, R5, I2 and I3 (M6 is 1, L2 and L3 are 0).
#define DL_RELAY_CONTROL 0x524c5932
#define DL_RELAY_REQUEST 0x524c5831
#define DL_RELAY_TRANSFER 0x524c5832
#define DL_RELAY_WORDS 14

.SECTION/PM seg_pmco;
_dl_relay_status:
    R0 = _relay_status;
    R0 = PASS R0;
    IF EQ JUMP _dl_relay_status_return;
    R0 = DM(_dl_beat);
    R3 = 15;
    R5 = R0 AND R3;
    R3 = 12;
    COMP(R5,R3);
    IF GE JUMP _dl_relay_control;
    R3 = 4;
    COMP(R5,R3);
    IF GE JUMP _dl_relay_middle;
    // beats 0..3: Overloop's while it holds a carrier
    I3 = _dl_loop_latch;
    R0 = DM(0,I3);
    R3 = LS_WIRE_MAGIC;
    COMP(R0,R3);
    IF EQ JUMP _dl_relay_status_return;
    JUMP _dl_relay_transfer;
_dl_relay_middle:
    // beats 4..7: PRISM's while it is on
    R3 = 8;
    COMP(R5,R3);
    IF GE JUMP _dl_relay_transfer;
    R0 = _phrase_control_info;
    R0 = PASS R0;
    IF EQ JUMP _dl_relay_transfer;
    I3 = R0;
    R0 = DM(4,I3);
    R0 = PASS R0;
    IF NE JUMP _dl_relay_status_return;
_dl_relay_transfer:
    I3 = _relay_request;
    R0 = DM(0,I3);
    R3 = DL_RELAY_REQUEST;
    COMP(R0,R3);
    IF NE JUMP _dl_relay_status_return;
    I3 = _relay_response;
    R0 = DM(0,I3);
    R3 = DL_RELAY_TRANSFER;
    COMP(R0,R3);
    IF NE JUMP _dl_relay_status_return;
    JUMP _dl_relay_copy;
_dl_relay_control:
    R3 = 12;
    COMP(R5,R3);
    IF NE JUMP _dl_relay_held;
    // beat 12: a new snapshot, or none for the group
    I2 = _dl_relay_latch;
    R0 = 0;
    DM(0,I2) = R0;
    I3 = _relay_request;
    R0 = DM(0,I3);
    R3 = DL_RELAY_REQUEST;
    COMP(R0,R3);
    IF NE JUMP _dl_relay_take;
    R0 = DM(_dl_beat);
    R3 = 0x30;
    R0 = R0 AND R3;
    IF NE JUMP _dl_relay_transfer;
_dl_relay_take:
    I3 = _relay_status;
    R0 = DM(0,I3);
    R3 = DL_RELAY_CONTROL;
    COMP(R0,R3);
    IF NE JUMP _dl_relay_transfer;
    R5 = DL_RELAY_WORDS;
_dl_relay_take_word:
    R0 = DM(I3,M6);
    DM(I2,M6) = R0;
    R5 = R5 - 1;
    IF GT JUMP _dl_relay_take_word;
    I3 = _relay_status;
    R0 = 0;
    DM(0,I3) = R0;
_dl_relay_held:
    I3 = _dl_relay_latch;
    R0 = DM(0,I3);
    R3 = DL_RELAY_CONTROL;
    COMP(R0,R3);
    IF NE JUMP _dl_relay_transfer;
_dl_relay_copy:
    R0 = I4;
    I2 = R0;
    R0 = DM(0,I3); DM(381,I2) = R0;
    R0 = DM(1,I3); DM(382,I2) = R0;
    R0 = DM(2,I3); DM(402,I2) = R0;
    R0 = DM(3,I3); DM(403,I2) = R0;
    R0 = DM(4,I3); DM(423,I2) = R0;
    R0 = DM(5,I3); DM(424,I2) = R0;
    R0 = DM(6,I3); DM(444,I2) = R0;
    R0 = DM(7,I3); DM(445,I2) = R0;
    R0 = DM(8,I3); DM(633,I2) = R0;
    R0 = DM(9,I3); DM(634,I2) = R0;
    R0 = DM(10,I3); DM(654,I2) = R0;
    R0 = DM(11,I3); DM(655,I2) = R0;
    R0 = DM(12,I3); DM(675,I2) = R0;
    R0 = DM(13,I3); DM(676,I2) = R0;
    JUMP _dl_relay_status_return;

.SECTION/DM seg_dmda;
// The control snapshot of beats 12..15 (RLY2 layout); word 0 is
// DL_RELAY_CONTROL while it holds one.
.VAR _dl_relay_latch[DL_RELAY_WORDS];
