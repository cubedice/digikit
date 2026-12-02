// core/rattle: the kernel's data in L1 (src/dsp/rattle.s reads and writes it; finding 383). The object is placed in the region
// dsp.l1 of the port (L1 block 2 below its cache, free in the stock image: finding 100), which the boot stream loads with zeros
// (one FILL block): the same start as L2 data, a fraction of the cycles. Only zero-initialised words here: the kernel's stage,
// scalars and tables stay in L2 with its code. Every array is a whole number of SIMD pairs (8 bytes) and the object is
// 8-aligned, so every pair stays aligned. The object builder wants a code section: this one is empty (dsp.l1 takes no code).
.SECTION/PM seg_pmco;
.SECTION/DM seg_dmda;
.GLOBAL _rt_rec;
.GLOBAL _rt_state;
.GLOBAL _rt_xb;
.GLOBAL _rt_yb;
.GLOBAL _rt_vb;
.GLOBAL _rt_wb;
.GLOBAL _rt_w2;
.GLOBAL _rt_sv_rs;
.VAR _rt_rec[256];              // the published records, 16 words a track
.VAR _rt_state[512];            // the state, 32 words a track
.VAR _rt_xb[72];                // the x1 pair, 32 input pairs, three zero pairs
.VAR _rt_yb[72];                // two dummy pairs, the DC blocker's input pair, 32 stage pairs, one spare pair
.VAR _rt_vb[68];                // a dummy pair, 32 tilt pairs, one spare pair
.VAR _rt_wb[64];
.VAR _rt_w2[64];
.VAR _rt_sv_rs[32];             // R0-R7 with S0-S7, then R8-R15 with S8-S15
