// Read the native track pitch offsets and targets from this frame's idle link payload.
// The stock image and in-flight link packets have no POR9 marker. I3 is the
// stock ring at the early-frame hook, before this payload can be overwritten.
.SECTION/PM seg_pmco;
.GLOBAL _iv_portamento_frame;
.GLOBAL _iv_portamento;
_iv_portamento_frame:
    R0 = 0;
    DM(_iv_portamento_values) = R0;
    R0 = I3;
    R0 = PASS R0;
    IF EQ RTS;
    R1 = 0x804;
    R0 = R0 + R1;
    I0 = R0;
    R1 = DM(I0,M6);
    R2 = 0x504f5239;
    COMP(R1,R2);
    IF NE RTS;
    R4 = I0;
    R2 = 0x5d198671;
    LCNTR = 16, DO _iv_portamento_check UNTIL LCE;
    R1 = DM(I0,M6);
_iv_portamento_check:
    R2 = R2 XOR R1;
    R1 = DM(0,I0);
    COMP(R1,R2);
    IF NE RTS;
    DM(_iv_portamento_values) = R4;
    RTS;

// R4 = track. R0 = signed Q8 semitone delta, R1 = target pitch plus one (or zero),
// R2 = live gesture (255 is neutral live, 0 is native sequencer).
// Clobbers R0..R3 and I0.
_iv_portamento:
    R1 = 0;
    R2 = 0;
    R0 = DM(_iv_portamento_values);
    R0 = PASS R0;
    IF EQ RTS;
    R3 = R0;
    R1 = LSHIFT R4 BY -1;
    R1 = LSHIFT R1 BY 2;
    R0 = R0 + R1;
    I0 = R0;
    R0 = DM(0,I0);
    R1 = FEXT R4 BY 0:1;
    R1 = LSHIFT R1 BY 4;
    R1 = -R1;
    R0 = LSHIFT R0 BY R1;
    R0 = LSHIFT R0 BY 16;
    R0 = ASHIFT R0 BY -16;
    R1 = LSHIFT R4 BY -2;
    R1 = LSHIFT R1 BY 2;
    R1 = R1 + R3;
    I0 = R1;
    R1 = DM(8, I0);
    R2 = FEXT R4 BY 0:2;
    R2 = LSHIFT R2 BY 3;
    R2 = -R2;
    R1 = LSHIFT R1 BY R2;
    R1 = FEXT R1 BY 0:8;
    R3 = DM(12, I0);
    R2 = LSHIFT R3 BY R2;
    R2 = FEXT R2 BY 0:8;
    RTS;

.SECTION/DM seg_dmda;
.PKBSS _iv_portamento_values, 4;
