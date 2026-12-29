// AUX v1. The ColdFire publishes one aligned word via the checked PRISM frame.
// Empty until explicit confirmation. The low 7 bits of each byte are SEND/RTN.
// Bit 7 cuts new input, bit 15 panics. The ticket changes only on confirmation.
#define AX_TAG 0x50000000
#define AX_TICKET 0x00ff0000
#define AX_CUT 128
#define AX_PANIC 32768
#define AX_OFF 0
#define AX_SPLIT 1
#define AX_STEREO 2
#define AX_MODE_SHIFT 24
// Reply in the high byte of LS_STEPS. State, send clip, return clip and transport.
#define AX_ROUTE 3
#define AX_SAFE 4
#define AX_NO_SEND 8
#define AX_EXT_LOCK 16
#define AX_SEND_PEAK 32
#define AX_RETURN_PEAK 64
#define AX_MOVING 128
// The resident adapter owns the reservation, gain ramps and the converter.
// Overloop writes the two planes, then the block stamp, then AX_STAGED.
#define AX_MODE 0
#define AX_FAULT 1
#define AX_EPOCH 2
#define AX_OWNER 3
#define AX_MASTER 4
#define AX_SEND_ROW 5
#define AX_READY 6
#define AX_STAGED 7
#define AX_BLOCK 8
#define AX_COMMITTED 9
#define AX_LEVEL 10
#define AX_TARGET 11
#define AX_STEP 12
#define AX_LEFT 16
#define AX_RIGHT 48
#define AX_WORDS 80
// Monitor the boundary between the checked callback and the converter.
#define AX_PEAK_HOLD 13
#define AX_SEQUENCE 14
#define AX_RAMP 15
