// core/rattle: the RATTLE track insert of docs/plans/rattle-track-fx.md, DT2 1.17 (finding 380 for the sites, 381 and 383 for
// the kernel). _rt_pre replaces PC 0x1c6bab (after the chain driver's pre-filter overdrive scan), _rt_post PC 0x1c6ee8 (after the
// post-filter one, before AMP). Each runs once a block with I5 = the table of the 32 voice block pointers; track t is voice blocks
// 2t and 2t + 1, 32 samples each. Every address here is a byte address: a DM(n, Ia) offset and an M step count words.
//
// Records, 16 words a track. The control link writes _rt_stage; at the start of a block (the PRE call) after core/dsp-link
// took a chunk (_rt_ready), a staged record whose head and tail sequence words agree, differ from the published one and name
// its own track is copied to _rt_rec: a torn, repeated or misdirected record waits for the next chunk.
//   0 version << 24 | sequence (the head); version 1, any other is an absent record (zero mix)
//   1 flags: bit 0 the route (0 PRE, 1 POST), bits 1-2 the cabinet (0 OPEN, 1 BOX, 2 RADIO)
//   2 mix 0..1, 3 drive gain, 4 bias, 5 sag depth, 6 (low gain - high gain) * out, 7 high gain * out (floats)
//   8 owner: pattern << 8 | track (the DSP checks the track; the sender checks the pattern)
//   9 pre-emphasis k (float; the cooking lowers it as DRIVE rises, finding 383); 15 the tail, equal to word 0
// State, _rt_state, 32 words a track:
//   0 mix now, 1 sag envelope, 2 drive gain now, 3 route now, 4 cabinet now, 5 next cabinet, 6 crossfade 0..1,
//   7 live (0: the next engaged block clears the filters); 8-23 the filters as pairs, block 2t then block 2t + 1:
//   8 pre-emphasis x1, 10 DC blocker out, 12 tilt lp, 14 z1, 16 z2 (cabinet now), 18 DC blocker in, 20 z1, 22 z2 (next cabinet).
//   The DC blocker and the tilt run at sqrt(0.5) scale (the stages' scale); out folds sqrt(2) back into the tilt gains.
//   24 quiet: 1 once the filters have decayed (below 1e-7) on a silent block, 0 again when the track is processed or cleared.
//
// Per block and track: the target mix is the record's, or 0 while the record's route is not the route now (the route
// switches, and the filters clear, at mix 0). The mix moves at most RT_STEP a block, linearly across the block; a track
// at mix 0 with target 0 costs a few tests and no sample loop. A cabinet change runs both cabinets and crossfades them
// over 8 blocks. The drive gain is the record's divided by (1 + sag depth * envelope), smoothed per block; the envelope is
// the previous block's input peak with a 0.97-a-block release.
// Per sample: e = x + k (x - x1); u = clip(g e + b, 1); y = u (1.5 - 0.5 u^2); the same on y + b; d = y - dcx +
// 0.995 dcy; tilt lp += a (d - lp), v = th d + (tl - th) lp; cabinet biquad (transposed direct form II); out = x + m (w - x).
//
// Cost (finding 383). The two blocks of a track run as the two lanes of SIMD (PEx block 2t, PEy block 2t + 1): the input is
// copied into pairs (pass 0), passes 1 to 3 run on the pairs, and pass 5 writes the mix back into the blocks. Passes 1 to 3 are
// software pipelined so that no instruction reads the float result of the one before it (the SHARC+ forward stall). The scan
// of the 16 tracks uses only R1-R4, I0, I1 and I3; the first track with work saves everything else (_rt_save), once a call.
// A silent block (every input word +0 or -0) of a quiet track is left as it is, and its test reads the input in place: no
// copy, no gain, no filters (the silent path). A mix settled at full copies the wet pairs. While core/dsp-link's stats are
// on, each call adds itself and its path counts to the stats window (_rt_stats1).
// Idle (finding 383): the publish runs only when the link took a chunk since the last PRE call (_rt_ready), and the scan only
// when the last scan saw a track with a target, a mix or live filters, or a publish ran (_rt_busy): with every track dry and
// settled a call costs its entry, a few tests and its exit.
// In SIMD, a single PM move transfers lane x only in the rig (a dual DM/PM move transfers both): the single moves here are DM.
.SECTION/PM seg_pmco;
.GLOBAL _rt_pre;
.GLOBAL _rt_post;
.EXTERN _rt_pre_next;
.EXTERN _rt_post_next;
.EXTERN _dl_stctl;               // core/dsp-link's stats control words (on, clear generation, period)
.EXTERN _dk_stats;               // core/dsp-link's stats window (PROFILE_DSP): 4 header words, 16 rows of 6
.EXTERN _dl_xid;                 // core/dsp-link's transfer in progress and the chunks it took (_rt_ready)
.EXTERN _dl_cum;
// The stats rows RATTLE adds to while stats are on (finding 383): row 12 the PRE calls, 13 the POST calls, 14 the tracks that
// took the silent path, 15 those that took the full path. The effect rows count up from 8 in the fx registry order, so these
// are taken only with 5 effects or more. RT_STATS_BYTES is the byte offset of the first in the window: 16 + 24 x 12.
#ifndef RT_STATS_BYTES
#define RT_STATS_BYTES 304
#endif
#ifdef RATTLE_L1
// MEASUREMENT ONLY (finding 383; a bench build, not for a release): the records, the state, the work buffers and the SIMD
// register save in L1 block 2 below its cache, which the stock image and the device image's modules leave free (finding 100:
// 0x300000-0x31c000), to measure what L2 costs the kernel on the device. The stage stays in L2 (core/dsp-link's window 5 takes a
// buffer the module exports), and so do the scalars. Nothing loads L1: the first call zeroes the range once (_rt_l1_zero). The
// layout is the one of the .VARs below.
#define RT_L1 0x310000
#define RT_L1_WORDS 1140
#define _rt_rec (RT_L1)
#define _rt_state (RT_L1 + 0x400)
#define _rt_xb (RT_L1 + 0xc00)
#define _rt_yb (RT_L1 + 0xd20)
#define _rt_vb (RT_L1 + 0xe40)
#define _rt_wb (RT_L1 + 0xf50)
#define _rt_w2 (RT_L1 + 0x1050)
#define _rt_sv_rs (RT_L1 + 0x1150)
#endif

_rt_pre:
    DM(_rt_sv_r0) = R0;
    R0 = 0;                     // the route of this site
    CALL _rt_run;
    R0 = DM(_rt_sv_r0);
    R7 = PASS R5;               // the displaced instruction of 0x1c6bab: R7 = PASS R5, I2 = MODIFY(I5, M5)
    I2 = I5;
    MODIFY(I2, M5);
    JUMP _rt_pre_next;

_rt_post:
    DM(_rt_sv_r0) = R0;
    R0 = 1;
    CALL _rt_run;
    R0 = DM(_rt_sv_r0);
    I3 = I5;                    // the displaced instruction of 0x1c6ee8: I3 = MODIFY(I5, M5)
    MODIFY(I3, M5);
    JUMP _rt_post_next;

// R0 = the route of the site. Every register, the status and the mode are as on entry when it returns (R0 by the caller).
_rt_run:
    DM(_rt_sv_r1) = R1;
    DM(_rt_sv_r2) = R2;
    DM(_rt_sv_r3) = R3;
    DM(_rt_sv_r4) = R4;
    DM(_rt_sv_i0) = I0;
    DM(_rt_sv_i1) = I1;
    DM(_rt_sv_i3) = I3;
    DM(_rt_sv_l0) = L0;
    DM(_rt_sv_l1) = L1;
    DM(_rt_sv_l3) = L3;
    DM(_rt_sv_astatx) = ASTATX;
    DM(_rt_sv_astaty) = ASTATY;
    L0 = 0;
    L1 = 0;
    L3 = 0;
#ifdef RATTLE_L1
    R1 = DM(_rt_l1_ready);
    R1 = PASS R1;
    IF EQ CALL _rt_l1_zero;     // the first call, before the first publish
#endif
    DM(_rt_site) = R0;
    R1 = DM(_dl_stctl);         // stats on (0 or 1): core/dsp-link's control word 0, written through window 3
    DM(_rt_k_stats) = R1;
    R1 = PASS R1;
    IF NE CALL _rt_stats0;
    R1 = 0;
    DM(_rt_heavy) = R1;
    R1 = DM(_rt_calls);
    R2 = 1;
    R1 = R1 + R2;
    DM(_rt_calls) = R1;
    R0 = PASS R0;
    IF EQ CALL _rt_ready;       // PRE: publish what the link brought (once a block, before either site reads a record)
    R1 = DM(_rt_busy);
    R1 = PASS R1;
    IF EQ JUMP _rt_done;        // the idle early-out: the last scan left every track dry and settled, and nothing came since
    R1 = 0;
    DM(_rt_busy) = R1;          // the scan sets it again for each track with work ahead (_rt_decide)
    I0 = I5;                    // the block pointers, two a track
    I1 = _rt_state;
    I3 = _rt_rec;
_rt_scan:
    R1 = DM(0, I3);             // the head
    R2 = DM(0, I1);             // the mix now
    R1 = R1 OR R2;
    R2 = DM(3, I1);             // the route now
    R1 = R1 OR R2;
    R2 = DM(7, I1);             // live
    R1 = R1 OR R2;
    IF NE CALL _rt_decide;      // else absent, dry, routed PRE and clear: nothing to do at either site
    MODIFY(I0, 8);
    MODIFY(I1, 128);
    MODIFY(I3, 64);
    R1 = I3;
    R2 = _rt_rec + 1024;
    COMP(R1, R2);
    IF LT JUMP _rt_scan;
_rt_done:
    R1 = DM(_rt_heavy);
    R1 = PASS R1;
    IF NE CALL _rt_restore;
    R1 = DM(_rt_k_stats);
    R1 = PASS R1;
    IF NE CALL _rt_stats1;
    L0 = DM(_rt_sv_l0);
    L1 = DM(_rt_sv_l1);
    L3 = DM(_rt_sv_l3);
    I0 = DM(_rt_sv_i0);
    I1 = DM(_rt_sv_i1);
    I3 = DM(_rt_sv_i3);
    ASTATX = DM(_rt_sv_astatx);
    ASTATY = DM(_rt_sv_astaty);
    R1 = DM(_rt_sv_r1);
    R2 = DM(_rt_sv_r2);
    R3 = DM(_rt_sv_r3);
    R4 = DM(_rt_sv_r4);
    RTS;

#ifdef RATTLE_L1
// Nothing loads L1 block 2: zero RATTLE's range of it once. Uses R1, R2 and I0, which _rt_run saved.
_rt_l1_zero:
    I0 = RT_L1;
    R1 = 0;
    R2 = RT_L1_WORDS;
_rt_l1_z:
    DM(0, I0) = R1;
    MODIFY(I0, 4);
    R2 = R2 - 1;
    IF NE JUMP _rt_l1_z;
    R1 = 1;
    DM(_rt_l1_ready) = R1;
    RTS;
#endif

// Stats on (finding 383): the start of the call, and the path counts from 0.
_rt_stats0:
    R1 = EMUCLK;
    DM(_rt_k_c0) = R1;
    R1 = 0;
    DM(_rt_n_quiet) = R1;
    DM(_rt_n_full) = R1;
    RTS;

// Stats on: the call goes to its row (RT_STATS_BYTES: PRE, the row after it POST) as a span of the services does (dk_span.inc:
// calls, the cycles as 64 bits, the largest call, the sum of the block that core/dsp-link folds into the largest block), and
// the tracks of the call to the next two rows: the silent path's, then the full path's (calls, and the sum of the block).
// Uses R1-R4 and I0, which the caller restores.
_rt_stats1:
    R1 = EMUCLK;
    R2 = DM(_rt_k_c0);
    R1 = R1 - R2;               // the cycles of this call
    R2 = DM(_rt_site);
    R3 = 24;                    // 6 words a row
    R2 = R2 * R3 (SSI);
    R3 = _dk_stats + RT_STATS_BYTES;
    R2 = R2 + R3;
    I0 = R2;
    R3 = DM(0, I0);
    R3 = R3 + 1;
    DM(0, I0) = R3;             // calls
    R3 = DM(1, I0);
    R3 = R3 + R1;
    DM(1, I0) = R3;             // cycles, low word
    R3 = DM(2, I0);
    R3 = R3 + CI;               // the carry of the add above (loads and stores leave it)
    DM(2, I0) = R3;             // cycles, high word
    R3 = DM(3, I0);
    R3 = MAX(R3, R1);
    DM(3, I0) = R3;             // the largest call
    R3 = DM(5, I0);
    R3 = R3 + R1;
    DM(5, I0) = R3;             // the sum of the block
    R3 = _dk_stats + RT_STATS_BYTES + 48;
    I0 = R3;
    R1 = DM(_rt_n_quiet);
    R3 = DM(0, I0);
    R3 = R3 + R1;
    DM(0, I0) = R3;             // the silent path: tracks
    R3 = DM(5, I0);
    R3 = R3 + R1;
    DM(5, I0) = R3;
    R1 = DM(_rt_n_full);
    R3 = DM(6, I0);
    R3 = R3 + R1;
    DM(6, I0) = R3;             // the full path: tracks
    R3 = DM(11, I0);
    R3 = R3 + R1;
    DM(11, I0) = R3;
    RTS;

// PRE: the publish runs only when core/dsp-link took a chunk since the last PRE call. Each chunk it takes changes _dl_xid (the
// first chunk of a transfer) or _dl_cum (each further one), and its hook takes at most one chunk a block, so a write into the
// stage between two PRE calls always changes this signature (cum << 5 | xid; xid has 5 bits). The bench's clear generation
// comes through the link too (window 3). A publish makes the scan run once (_rt_busy).
_rt_ready:
    R1 = DM(_dl_cum);
    R1 = LSHIFT R1 BY 5;
    R2 = DM(_dl_xid);
    R1 = R1 OR R2;
    R2 = DM(_rt_sig);
    COMP(R1, R2);
    IF EQ RTS;                  // nothing came
    DM(_rt_sig) = R1;
    R1 = 1;
    DM(_rt_busy) = R1;
    JUMP _rt_publish;           // its RTS returns to _rt_run

// Publish the staged records (the header): words 0..9 of each that is whole, new and its own track's.
_rt_publish:
#ifdef RATTLE_BENCH
    R1 = DM(_dl_stctl + 4);     // core/dsp-link's stats clear generation (window 3, word 1)
    R2 = 1;
    R1 = R1 AND R2;             // its parity: odd engages every track, even leaves every one absent
    R2 = DM(_rt_bench_par);
    COMP(R1, R2);
    IF NE CALL _rt_bench;
#endif
    I0 = _rt_stage;
    I3 = _rt_rec;
    R4 = 0;                     // the track
_rt_pub_t:
    R1 = DM(0, I0);             // the staged head
    R2 = DM(0, I3);             // the published one
    COMP(R1, R2);
    IF EQ JUMP _rt_pub_next;    // nothing new
    R2 = DM(15, I0);            // the tail
    COMP(R1, R2);
    IF NE JUMP _rt_pub_next;    // torn: the sender is still writing it
    R2 = DM(8, I0);
    R3 = 255;
    R2 = R2 AND R3;
    COMP(R2, R4);
    IF NE JUMP _rt_pub_next;    // another track's record
    R2 = DM(1, I0);
    DM(1, I3) = R2;
    R2 = DM(2, I0);
    DM(2, I3) = R2;
    R2 = DM(3, I0);
    DM(3, I3) = R2;
    R2 = DM(4, I0);
    DM(4, I3) = R2;
    R2 = DM(5, I0);
    DM(5, I3) = R2;
    R2 = DM(6, I0);
    DM(6, I3) = R2;
    R2 = DM(7, I0);
    DM(7, I3) = R2;
    R2 = DM(8, I0);
    DM(8, I3) = R2;
    R2 = DM(9, I0);
    DM(9, I3) = R2;
    DM(0, I3) = R1;
_rt_pub_next:
    MODIFY(I0, 64);
    MODIFY(I3, 64);
    R3 = 1;
    R4 = R4 + R3;
    R3 = 16;
    COMP(R4, R3);
    IF LT JUMP _rt_pub_t;
    RTS;

#ifdef RATTLE_BENCH
// The bench build (finding 383; not the production object): the parity R1 of the stats clear generation changed. Stage a record
// for each of the 16 tracks, which the publish below takes in this same call: odd, the bench record (version 1, a new sequence);
// even, an all-zero record, absent as at boot. The ramps, the clears and the route switch then run as for any record.
_rt_bench:
    DM(_rt_bench_par) = R1;
    I3 = _rt_bench_zero;
    R2 = 0;                     // the head of an absent record
    R1 = PASS R1;
    IF EQ JUMP _rt_bench_h;
    I3 = _rt_bench_rec;
    R2 = DM(_rt_bench_seq);
    R3 = 1;
    R2 = R2 + R3;
    DM(_rt_bench_seq) = R2;
    R3 = 0x1000000;             // version 1
    R2 = R2 OR R3;
_rt_bench_h:
    I0 = _rt_stage;
    R4 = 0;                     // the track
_rt_bench_t:
    DM(0, I0) = R2;
    R3 = DM(0, I3);
    DM(1, I0) = R3;
    R3 = DM(1, I3);
    DM(2, I0) = R3;
    R3 = DM(2, I3);
    DM(3, I0) = R3;
    R3 = DM(3, I3);
    DM(4, I0) = R3;
    R3 = DM(4, I3);
    DM(5, I0) = R3;
    R3 = DM(5, I3);
    DM(6, I0) = R3;
    R3 = DM(6, I3);
    DM(7, I0) = R3;
    DM(8, I0) = R4;             // the owner: pattern 0, this track
    R3 = DM(7, I3);
    DM(9, I0) = R3;
    DM(15, I0) = R2;
    MODIFY(I0, 64);
    R3 = 1;
    R4 = R4 + R3;
    R3 = 16;
    COMP(R4, R3);
    IF LT JUMP _rt_bench_t;
    RTS;
#endif

// A track with a record, a mix, the POST route or live filters (I1 = its state, I3 = its record, I0 = its block pointers):
// the target mix, the route switch, the site; the work when it is this site's and not dry and settled. Uses R1-R4.
_rt_decide:
    R1 = DM(0, I3);
    R1 = LSHIFT R1 BY -24;
    R3 = 1;
    R2 = DM(2, I3);             // the record's mix: the target
    COMP(R1, R3);
    IF NE R2 = R3 - R3;         // another version: an absent record, zero mix
    R1 = DM(0, I1);             // work ahead for the idle early-out (_rt_run): a target, a mix now or live filters. Without
    R4 = DM(7, I1);             // them this call leaves the track settled (a route switch at mix 0 happens below), and
    R1 = R1 OR R2;              // every later call leaves it as it is until a new record comes
    R1 = R1 OR R4;
    R4 = DM(_rt_busy);
    R1 = R1 OR R4;
    DM(_rt_busy) = R1;
    R1 = DM(1, I3);
    R1 = R1 AND R3;             // the record's route
    R3 = DM(3, I1);             // the route now
    COMP(R1, R3);
    IF EQ JUMP _rt_routed;
    R2 = R3 - R3;               // fade to dry before the route changes
    R4 = DM(0, I1);
    R4 = PASS R4;
    IF NE JUMP _rt_routed;
    DM(3, I1) = R1;             // switch at mix 0; the filters clear when the track engages
    R3 = PASS R1;
    DM(7, I1) = R2;
_rt_routed:
    R1 = DM(_rt_site);
    COMP(R3, R1);
    IF NE RTS;                  // the other site runs this track
    R1 = DM(0, I1);
    R1 = R1 OR R2;
    IF NE JUMP _rt_work;
    DM(7, I1) = R1;             // dry and settled: nothing to do
    RTS;
_rt_work:
    DM(_rt_k_tgt) = R2;
    DM(_rt_k_i0) = I0;
    DM(_rt_k_i1) = I1;
    DM(_rt_k_i3) = I3;
    R1 = DM(_rt_heavy);
    R1 = PASS R1;
    IF EQ CALL _rt_save;
    CALL _rt_one;
    I0 = DM(_rt_k_i0);
    I1 = DM(_rt_k_i1);
    I3 = DM(_rt_k_i3);
    RTS;

// Save what the work uses beyond the scan's registers (R0 and R5-R15 with S0-S15 as SIMD pairs, the DAG registers, the
// mode and the stickies), and set the work's mode: RND32, no TRUNC, ALUSAT or broadcast. Once a call.
_rt_save:
    DM(_rt_sv_i2) = I2;
    DM(_rt_sv_i4) = I4;
    DM(_rt_sv_i8) = I8;
    DM(_rt_sv_i9) = I9;
    DM(_rt_sv_i12) = I12;
    DM(_rt_sv_m4) = M4;
    DM(_rt_sv_m8) = M8;
    DM(_rt_sv_m10) = M10;
    DM(_rt_sv_l2) = L2;
    DM(_rt_sv_l4) = L4;
    DM(_rt_sv_l8) = L8;
    DM(_rt_sv_l9) = L9;
    DM(_rt_sv_l12) = L12;
    DM(_rt_sv_mode1) = MODE1;
    DM(_rt_sv_stkyx) = STKYX;
    DM(_rt_sv_stkyy) = STKYY;
    DM(_rt_sv_lcntr) = LCNTR;   // the DO loops leave their count in it
    L2 = 0;
    L4 = 0;
    L8 = 0;
    L9 = 0;
    L12 = 0;
    M4 = 2;                     // a pair: the step of a SIMD access
    M8 = 2;
    M10 = 1;
    I2 = _rt_sv_rs;
    I8 = _rt_sv_rs + 64;
    BIT CLR MODE1 0xC0A000;     // BDCST1, BDCST9, TRUNC, ALUSAT
    BIT SET MODE1 0x210000;     // PEYEN (the saves below), RND32
    NOP;
    R0 = PASS R0, DM(I2, M4) = R0, PM(I8, M8) = R8;
    R1 = PASS R1, DM(I2, M4) = R1, PM(I8, M8) = R9;
    R2 = PASS R2, DM(I2, M4) = R2, PM(I8, M8) = R10;
    R3 = PASS R3, DM(I2, M4) = R3, PM(I8, M8) = R11;
    R4 = PASS R4, DM(I2, M4) = R4, PM(I8, M8) = R12;
    R5 = PASS R5, DM(I2, M4) = R5, PM(I8, M8) = R13;
    R6 = PASS R6, DM(I2, M4) = R6, PM(I8, M8) = R14;
    R7 = PASS R7, DM(I2, M4) = R7, PM(I8, M8) = R15;
    BIT CLR MODE1 0x200000;
    NOP;
    R1 = 1;
    DM(_rt_heavy) = R1;
    RTS;

_rt_restore:
    I2 = _rt_sv_rs;
    I8 = _rt_sv_rs + 64;
    BIT SET MODE1 0x200000;
    NOP;
    R1 = PASS R1, R0 = DM(I2, M4), R8 = PM(I8, M8);
    R0 = PASS R0, R1 = DM(I2, M4), R9 = PM(I8, M8);
    R0 = PASS R0, R2 = DM(I2, M4), R10 = PM(I8, M8);
    R0 = PASS R0, R3 = DM(I2, M4), R11 = PM(I8, M8);
    R0 = PASS R0, R4 = DM(I2, M4), R12 = PM(I8, M8);
    R0 = PASS R0, R5 = DM(I2, M4), R13 = PM(I8, M8);
    R0 = PASS R0, R6 = DM(I2, M4), R14 = PM(I8, M8);
    R0 = PASS R0, R7 = DM(I2, M4), R15 = PM(I8, M8);
    MODE1 = DM(_rt_sv_mode1);
    NOP;
    STKYX = DM(_rt_sv_stkyx);
    STKYY = DM(_rt_sv_stkyy);
    LCNTR = DM(_rt_sv_lcntr);
    I2 = DM(_rt_sv_i2);
    I4 = DM(_rt_sv_i4);
    I8 = DM(_rt_sv_i8);
    I9 = DM(_rt_sv_i9);
    I12 = DM(_rt_sv_i12);
    M4 = DM(_rt_sv_m4);
    M8 = DM(_rt_sv_m8);
    M10 = DM(_rt_sv_m10);
    L2 = DM(_rt_sv_l2);
    L4 = DM(_rt_sv_l4);
    L8 = DM(_rt_sv_l8);
    L9 = DM(_rt_sv_l9);
    L12 = DM(_rt_sv_l12);
    RTS;

// The work of one track: I0 = its block pointers, I1 = its state, I3 = its record, _rt_k_tgt = the target mix.
_rt_one:
    R1 = DM(0, I0);
    DM(_rt_k_blk0) = R1;        // voice block 2t
    R1 = DM(1, I0);
    DM(_rt_k_blk1) = R1;        // voice block 2t + 1
    R4 = DM(1, I3);             // the flags
    R1 = DM(7, I1);
    R1 = PASS R1;
    IF EQ CALL _rt_clear;       // the first engaged block after a dry spell or a route switch
    F8 = DM(_rt_k_tgt);
    F7 = DM(0, I1);             // the mix now
    // the mix of this block: from F7 to F7 clamped toward F8 by RT_STEP
    F1 = 0.0666667;             // RT_STEP: 15 blocks (10 ms) from dry to full
    F2 = F7 + F1;
    F3 = F7 - F1;
    F9 = MIN(F8, F2);
    F9 = MAX(F9, F3);           // the mix at the end of the block
    DM(0, I1) = F9;
    // The silent path (finding 383): a quiet track (state word 24: its filters have decayed) with no crossfade and no new
    // cabinet whose two input blocks are all zero is left as it is. Only the mix ramp above and the envelope's release run:
    // no copy of the input, no gain, no filters. The input is read in place.
    R1 = DM(24, I1);
    R1 = PASS R1;
    IF EQ JUMP _rt_cabinet;
    F3 = DM(6, I1);
    F3 = PASS F3;
    IF NE JUMP _rt_cabinet;     // a crossfade runs
    R2 = LSHIFT R4 BY -1;
    R1 = 3;
    R2 = R2 AND R1;
    R1 = 2;
    R2 = MIN(R2, R1);           // the record's cabinet
    R1 = DM(4, I1);
    COMP(R2, R1);
    IF NE JUMP _rt_cabinet;     // another cabinet: its crossfade starts below
    CALL _rt_zero;
    IF NE JUMP _rt_cabinet;     // the input sounds
    F1 = DM(1, I1);
    F2 = 0.97;
    F1 = F1 * F2;
    DM(1, I1) = F1;             // the envelope's release
    R1 = DM(_rt_n_quiet);
    R1 = R1 + 1;
    DM(_rt_n_quiet) = R1;
    RTS;
_rt_cabinet:
    F2 = F9 - F7;
    F1 = 0.03125;
    F2 = F2 * F1;
    DM(_rt_k_m0) = F7;
    DM(_rt_k_ms) = F2;
    // the cabinet: start a crossfade when the record names another one and none runs
    R2 = LSHIFT R4 BY -1;
    R1 = 3;
    R2 = R2 AND R1;             // the record's cabinet
    R1 = 2;
    R2 = MIN(R2, R1);
    F3 = DM(6, I1);             // the crossfade
    F3 = PASS F3;
    IF NE JUMP _rt_fading;
    R1 = DM(4, I1);
    COMP(R2, R1);
    IF EQ JUMP _rt_fading;
    DM(5, I1) = R2;
    R1 = 0;
    DM(20, I1) = R1;            // the next cabinet's filters start clear
    DM(21, I1) = R1;
    DM(22, I1) = R1;
    DM(23, I1) = R1;
_rt_fading:
    F1 = 0.125;
    F4 = F3 + F1;
    F1 = 1.0;
    F4 = MIN(F4, F1);           // the crossfade at the end of the block (0 when none runs)
    R1 = DM(4, I1);
    COMP(R2, R1);
    IF NE JUMP _rt_xf;
    F3 = PASS F3;
    IF NE JUMP _rt_xf;
    F4 = 0.0;
_rt_xf:
    DM(_rt_k_x0) = F3;
    F2 = F4 - F3;
    F1 = 0.03125;
    F2 = F2 * F1;
    DM(_rt_k_xs) = F2;
    DM(_rt_k_x1) = F4;
    R1 = 0;
    DM(_rt_k_pk) = R1;
    // the input as pairs; a silent block once the filters have decayed makes the track quiet
    CALL _rt_in;
    R9 = PASS R9;
    IF NE JUMP _rt_sound;
    CALL _rt_quiet;
    R1 = PASS R1;
    IF NE JUMP _rt_sound;
    R1 = 1;
    DM(24, I1) = R1;            // quiet until the input sounds or the filters move
    R1 = DM(_rt_n_quiet);
    R1 = R1 + 1;
    DM(_rt_n_quiet) = R1;
    JUMP _rt_tail;
_rt_sound:
    R1 = 0;
    DM(24, I1) = R1;            // the filters move: not quiet
    R1 = DM(_rt_n_full);
    R1 = R1 + 1;
    DM(_rt_n_full) = R1;
    // the drive gain: record gain / (1 + sag depth * envelope), half way toward it a block (a silent block leaves it as it is)
    F1 = DM(5, I3);
    F2 = DM(1, I1);
    F1 = F1 * F2;
    F2 = 1.0;
    F1 = F1 + F2;               // d >= 1
    F0 = RECIPS F1;
    F2 = 2.0;
    F5 = F1 * F0;
    F5 = F2 - F5;
    F0 = F0 * F5;
    F5 = F1 * F0;
    F5 = F2 - F5;
    F0 = F0 * F5;               // 1 / d
    F1 = DM(3, I3);
    F0 = F0 * F1;
    F1 = DM(2, I1);
    F0 = F0 - F1;
    F2 = 0.5;
    F0 = F0 * F2;
    F0 = F0 + F1;
    DM(2, I1) = F0;
    DM(_rt_k_g) = F0;
    CALL _rt_shape;
    CALL _rt_tilt;
    R1 = DM(4, I1);
    I4 = _rt_wb;
    R2 = 56;                    // state word 14
    CALL _rt_cab;
    F3 = DM(_rt_k_x1);
    F3 = PASS F3;
    IF EQ JUMP _rt_out;
    R1 = DM(5, I1);
    I4 = _rt_w2;
    R2 = 80;                    // state word 20
    CALL _rt_cab;
    CALL _rt_blend;
_rt_out:
    CALL _rt_mix;
_rt_tail:
    // the envelope for the next block: the peak (the square root of _rt_k_pk), and the end of a crossfade
    F9 = DM(_rt_k_pk);
    F1 = DM(1, I1);
    F2 = 0.97;
    F1 = F1 * F2;
    F9 = PASS F9;
    IF EQ JUMP _rt_env;
    F3 = RSQRTS F9;             // 1 / sqrt(p), two Newton steps from the seed
    F4 = 0.5;
    F5 = 1.5;
    F6 = F3 * F3;
    F6 = F6 * F9;
    F6 = F6 * F4;
    F6 = F5 - F6;
    F3 = F3 * F6;
    F6 = F3 * F3;
    F6 = F6 * F9;
    F6 = F6 * F4;
    F6 = F5 - F6;
    F3 = F3 * F6;
    F3 = F3 * F9;               // sqrt(p)
    F1 = MAX(F1, F3);
_rt_env:
    DM(1, I1) = F1;
    F4 = DM(_rt_k_x1);
    DM(6, I1) = F4;
    F1 = 1.0;
    COMP(F4, F1);
    IF LT RTS;
    R1 = DM(5, I1);
    DM(4, I1) = R1;             // the next cabinet is the cabinet now
    R1 = DM(20, I1);
    DM(14, I1) = R1;
    R1 = DM(21, I1);
    DM(15, I1) = R1;
    R1 = DM(22, I1);
    DM(16, I1) = R1;
    R1 = DM(23, I1);
    DM(17, I1) = R1;
    R1 = 0;
    DM(6, I1) = R1;
    RTS;

// Clear the track's filters (I1 = its state) and take the record's cabinet (R4 = its flags) without a crossfade.
_rt_clear:
    R1 = 0;
    DM(8, I1) = R1;
    DM(9, I1) = R1;
    DM(10, I1) = R1;
    DM(11, I1) = R1;
    DM(12, I1) = R1;
    DM(13, I1) = R1;
    DM(14, I1) = R1;
    DM(15, I1) = R1;
    DM(16, I1) = R1;
    DM(17, I1) = R1;
    DM(18, I1) = R1;
    DM(19, I1) = R1;
    DM(20, I1) = R1;
    DM(21, I1) = R1;
    DM(22, I1) = R1;
    DM(23, I1) = R1;
    DM(24, I1) = R1;            // not quiet: the next silent block checks the filters
    DM(6, I1) = R1;
    R2 = LSHIFT R4 BY -1;
    R3 = 3;
    R2 = R2 AND R3;
    R3 = 2;
    R2 = MIN(R2, R3);
    DM(4, I1) = R2;
    DM(5, I1) = R2;
    R1 = DM(3, I3);
    DM(2, I1) = R1;             // the drive gain starts at the record's
    R1 = 1;
    DM(7, I1) = R1;
    RTS;

// Pass 0: the two blocks into pairs at _rt_xb + 8 (sample n of block 2t, of block 2t + 1), the x1 pair ahead of them;
// R9 = the OR of every input word (0: a silent block).
_rt_in:
    R1 = DM(8, I1);
    DM(_rt_xb) = R1;
    R1 = DM(9, I1);
    DM(_rt_xb + 4) = R1;
    R1 = DM(_rt_k_blk0);
    I4 = R1;
    R1 = DM(_rt_k_blk1);
    I12 = R1;
    I0 = _rt_xb + 8;
    I8 = _rt_xb + 12;
    R8 = R8 XOR R8, F0 = DM(I4, M6), F1 = PM(I12, M10);
    LCNTR = 15, DO _rt_in_l UNTIL LCE;
        R8 = R8 OR R0, DM(I0, M4) = F0, PM(I8, M8) = F1;
        R8 = R8 OR R1, F0 = DM(I4, M6), F1 = PM(I12, M10);
        R8 = R8 OR R0, DM(I0, M4) = F0, PM(I8, M8) = F1;
_rt_in_l:
        R8 = R8 OR R1, F0 = DM(I4, M6), F1 = PM(I12, M10);
    R8 = R8 OR R0, DM(I0, M4) = F0, PM(I8, M8) = F1;
    R8 = R8 OR R1, F0 = DM(I4, M6), F1 = PM(I12, M10);
    R8 = R8 OR R0, DM(I0, M4) = F0, PM(I8, M8) = F1;
    R8 = R8 OR R1;
    R10 = 0x7fffffff;
    R9 = R8 AND R10;            // without the sign bits: -0 is silent too
    RTS;

// The silent test of the silent path: the OR of the 64 input words of the track, read in place, without their sign bits, so
// R11 = 0 (and EQ) when both blocks hold only +0 and -0. SIMD: a load takes two words of a block, block 2t through DM and
// block 2t + 1 through PM. Keeps R4, R5-R9 (the caller's flags and mix); unrolled, as a short hardware loop costs its exit.
#define RT_OR8 \
    R11 = R11 OR R0, R2 = DM(I4, M4), R3 = PM(I12, M8); \
    R11 = R11 OR R1, R0 = DM(I4, M4), R1 = PM(I12, M8); \
    R11 = R11 OR R2; \
    R11 = R11 OR R3
_rt_zero:
    R1 = DM(_rt_k_blk0);
    I4 = R1;
    R1 = DM(_rt_k_blk1);
    I12 = R1;
    BIT SET MODE1 0x200000;
    NOP;
    R11 = R11 XOR R11, R0 = DM(I4, M4), R1 = PM(I12, M8);
    RT_OR8;
    RT_OR8;
    RT_OR8;
    RT_OR8;
    RT_OR8;
    RT_OR8;
    RT_OR8;
    RT_OR8;
    BIT CLR MODE1 0x200000;
    NOP;
    R12 = S11;
    R11 = R11 OR R12;
    R12 = 0x7fffffff;
    R11 = R11 AND R12;
    RTS;

// R1 = 0 when no crossfade runs and the filters of both blocks are below 1e-7 (x1, DC out, lp, z1, z2: state words 8-17).
_rt_quiet:
    R1 = 1;
    F2 = DM(_rt_k_x1);
    F2 = PASS F2;
    IF NE RTS;
    F4 = 0.0;
    F3 = DM(8, I1);
    F2 = ABS F3, F3 = DM(9, I1);
    F4 = MAX(F4, F2);
    F2 = ABS F3, F3 = DM(10, I1);
    F4 = MAX(F4, F2);
    F2 = ABS F3, F3 = DM(11, I1);
    F4 = MAX(F4, F2);
    F2 = ABS F3, F3 = DM(12, I1);
    F4 = MAX(F4, F2);
    F2 = ABS F3, F3 = DM(13, I1);
    F4 = MAX(F4, F2);
    F2 = ABS F3, F3 = DM(14, I1);
    F4 = MAX(F4, F2);
    F2 = ABS F3, F3 = DM(15, I1);
    F4 = MAX(F4, F2);
    F2 = ABS F3, F3 = DM(16, I1);
    F4 = MAX(F4, F2);
    F2 = ABS F3, F3 = DM(17, I1);
    F4 = MAX(F4, F2);
    F2 = ABS F3;
    F4 = MAX(F4, F2);
    F2 = 1.0e-7;
    COMP(F4, F2);
    IF GE RTS;
    R1 = 0;
    RTS;

// Pass 1, SIMD: pre-emphasis and the two stages at sqrt(0.5) scale (u' = clip(G1 x + G2 x1 + B, sqrt(0.5)),
// y' = u' (1.5 - u'^2)), _rt_xb -> _rt_yb + 24, and the input's peak squared to _rt_k_pk. Software pipelined over three
// pairs so that no instruction reads the float result of the one before (the SHARC+ forward stall): pass i takes the
// products of pair i, the first stage of pair i - 1 and the second of pair i - 2, and writes pair i - 3. The first three
// passes write dummy pairs ahead of the output; the last two read the zero pairs after the input.
_rt_shape:
    F0 = DM(_rt_k_g);
    F1 = 0.70710677;            // sqrt(0.5)
    F0 = F0 * F1;               // sqrt(0.5) g
    F1 = DM(9, I3);             // k, the record's pre-emphasis: e = (1 + k) x - k x1
    F5 = F0 * F1;               // k sqrt(0.5) g
    F4 = F0 + F5;               // G1 = (1 + k) sqrt(0.5) g
    F5 = -F5;                   // G2 = -k sqrt(0.5) g
    F1 = DM(4, I3);
    F2 = 0.70710677;
    F12 = F1 * F2;              // B
    S4 = R4;
    S5 = R5;
    S12 = R12;
    I0 = _rt_xb + 8;            // x, the copy for x^2
    I2 = _rt_xb + 8;            // x
    I4 = _rt_xb;                // x1 (a single PM move in SIMD would load only lane x: DM)
    I9 = _rt_yb;                // y' out
    BIT SET MODE1 0x200000;
    NOP;
    F8 = 1.5;
    F3 = 0.70710677;            // the clip
    F9 = 0.0;                   // the peak
    F14 = 0.0;
    LCNTR = 35, DO _rt_sh UNTIL LCE;
        F11 = F2 * F6, F9 = MAX(F9, F14), F0 = DM(I4, M4);     // y1 = q r (i - 2); the peak (i - 1); x1 (i)
        F10 = F10 + F13, F7 = DM(I0, M4), PM(I9, M8) = F15;     // a + b (i - 1); x (i); y' (i - 3) out
        F13 = F0 * F5, F11 = F11 + F12;                         // b = G2 x1 (i); y1 + B (i - 2)
        F10 = F10 + F12, F0 = DM(I2, M4);                       // + B (i - 1); x (i)
        F1 = CLIP F11 BY F3;                                    // q2 (i - 2)
        F2 = CLIP F10 BY F3;                                    // q (i - 1)
        F14 = F1 * F1;                                          // s2 (i - 2)
        F15 = F2 * F2;                                          // s (i - 1)
        F14 = F0 * F7, F7 = F8 - F14;                           // x^2 (i); r2 = 1.5 - s2 (i - 2)
        F10 = F0 * F4, F6 = F8 - F15;                           // a = G1 x (i); r = 1.5 - s (i - 1)
_rt_sh:
        F15 = F1 * F7;                                          // y' = q2 r2 (i - 2)
    BIT CLR MODE1 0x200000;
    NOP;
    R10 = S9;
    F9 = MAX(F9, F10);
    DM(_rt_k_pk) = F9;
    R1 = DM(_rt_xb + 256);      // x (31): the x1 pair for the next block
    DM(8, I1) = R1;
    R1 = DM(_rt_xb + 260);
    DM(9, I1) = R1;
    RTS;

// Pass 2, SIMD: the DC blocker and the 700 Hz tilt, _rt_yb + 24 (the DC blocker's input pair ahead) -> _rt_vb + 8.
// d = y' - dcx + 0.995 d1; lp = (1 - a) lp + a d; v = th' d + tld' lp. Pipelined so that no instruction reads the float
// result of the one before: pass n takes d and lp of pair n, e and 0.995 d of pair n + 1, v of pair n - 1.
_rt_tilt:
    F2 = DM(6, I3);             // (tl - th) out
    F1 = 1.41421356;            // the stages' scale back
    F2 = F2 * F1;               // tld'
    F6 = DM(7, I3);             // th out
    F6 = F6 * F1;               // th'
    S2 = R2;
    S6 = R6;
    I0 = _rt_yb + 24;           // y'
    I8 = _rt_yb + 16;           // the DC blocker's last input: y' one pair back
    I4 = _rt_vb;                // v out, a dummy pair ahead
    BIT SET MODE1 0x200000;
    NOP;
    F12 = DM(18, I1);           // the DC blocker's last input
    DM(_rt_yb + 16) = F12;
    F0 = DM(10, I1);            // d (n - 1)
    F7 = DM(12, I1);            // lp (n - 1)
    F1 = 0.9124429;             // 1 - a
    F4 = 0.995;
    F5 = 0.0875571;             // a = 1 - exp(-2 pi 700 / 48000)
    F11 = 0.0;                  // the dummy v
    R3 = PASS R3, F8 = DM(I0, M4), F12 = PM(I8, M8);
    F13 = F0 * F4;              // 0.995 d (n - 1)
    F9 = F8 - F12;              // e (0)
    LCNTR = 32, DO _rt_tl UNTIL LCE;
        F15 = F2 * F7, F0 = F9 + F13;                           // tld' lp (n - 1); d = e + 0.995 d1
        F10 = F1 * F7, F8 = DM(I0, M4), F12 = PM(I8, M8);       // (1 - a) lp (n - 1); y', dcx (n + 1)
        F14 = F0 * F5, F3 = F11 + F15;                          // a d; v (n - 1)
        F13 = F0 * F4, F9 = F8 - F12;                           // 0.995 d; e (n + 1)
        F11 = F0 * F6, F7 = F10 + F14;                          // th' d; lp
_rt_tl:
        DM(I4, M4) = F3;                                        // v (n - 1) out
    F15 = F2 * F7;
    F3 = F11 + F15;
    DM(I4, M4) = F3;            // v (31)
    DM(10, I1) = F0;
    DM(12, I1) = F7;
    F2 = DM(_rt_yb + 272);      // y' (31): the DC blocker's last input for the next block
    DM(18, I1) = F2;
    BIT CLR MODE1 0x200000;
    NOP;
    RTS;

// Pass 3, SIMD: the cabinet R1 on _rt_vb + 8 into I4 (pairs), its z1 and z2 pairs at byte R2 of the state (I1).
// y = b0 v + z1; z1 = (b1 v + z2) - a1 y; z2 = b2 v - a2 y. Pipelined so that no instruction reads the float result of
// the one before: b0 v and b1 v of pair n + 1 in pass n.
_rt_cab:
    R3 = 40;                    // 5 coefficient pairs of 8 bytes
    R1 = R1 * R3 (SSI);
    R3 = _rt_cabs;
    R1 = R1 + R3;
    I2 = R1;
    R3 = I1;
    R3 = R2 + R3;               // the z pair (R3: F2 takes a2 below)
    I8 = _rt_vb + 16;           // v (1)
    BIT SET MODE1 0x200000;
    NOP;
    F4 = DM(0, I2);             // b0
    F5 = DM(2, I2);             // b1
    F6 = DM(4, I2);             // b2
    F1 = DM(6, I2);             // a1
    F2 = DM(8, I2);             // a2
    I2 = R3;
    F12 = DM(0, I2);            // z1
    F13 = DM(2, I2);            // z2
    F0 = DM(_rt_vb + 8);        // v (0)
    F8 = F0 * F4;
    F9 = F0 * F5;
    LCNTR = 32, DO _rt_cb UNTIL LCE;
        F11 = F0 * F6, F7 = F8 + F12;                           // b2 v; y
        F10 = F9 + F13;                                         // b1 v + z2
        F14 = F1 * F7, DM(I4, M4) = F7, F0 = PM(I8, M8);        // a1 y; y out; the next v
        F15 = F2 * F7;                                          // a2 y
        F8 = F0 * F4, F12 = F10 - F14;                          // b0 v (n + 1); z1
_rt_cb:
        F9 = F0 * F5, F13 = F11 - F15;                          // b1 v (n + 1); z2
    DM(0, I2) = F12;
    DM(2, I2) = F13;
    BIT CLR MODE1 0x200000;
    NOP;
    RTS;

// A cabinet crossfade, SIMD: w = w_now + x (w_next - w_now), x from _rt_k_x0 by _rt_k_xs a sample, in _rt_wb.
_rt_blend:
    F6 = DM(_rt_k_x0);
    F7 = DM(_rt_k_xs);
    S6 = R6;
    S7 = R7;
    I0 = _rt_wb;
    I8 = _rt_w2;
    I4 = _rt_wb;
    BIT SET MODE1 0x200000;
    NOP;
    LCNTR = 32, DO _rt_bl UNTIL LCE;
        R3 = PASS R3, F0 = DM(I0, M4), F1 = PM(I8, M8);
        F1 = F1 - F0;
        F1 = F1 * F6;
        F6 = F6 + F7;
        F0 = F0 + F1;
_rt_bl:
        DM(I4, M4) = F0;
    BIT CLR MODE1 0x200000;
    NOP;
    RTS;

// Pass 5: out = x + m (w - x) from the pairs (_rt_xb + 8, _rt_wb) into the two voice blocks, m from _rt_k_m0 by _rt_k_ms
// a sample; a settled full mix copies the pairs.
_rt_mix:
    R1 = DM(_rt_k_blk0);
    I4 = R1;
    R1 = DM(_rt_k_blk1);
    I12 = R1;
    F6 = DM(_rt_k_m0);
    F7 = DM(_rt_k_ms);
    R1 = PASS R7;
    IF NE JUMP _rt_ramp;
    F2 = 1.0;
    COMP(F6, F2);
    IF NE JUMP _rt_ramp;
    I0 = _rt_wb;
    I8 = _rt_wb + 4;
    R3 = PASS R3, F0 = DM(I0, M4), F1 = PM(I8, M8);
    LCNTR = 15, DO _rt_cp UNTIL LCE;
        R3 = PASS R3, DM(I4, M6) = F0, PM(I12, M10) = F1;
        R3 = PASS R3, F0 = DM(I0, M4), F1 = PM(I8, M8);
        R3 = PASS R3, DM(I4, M6) = F0, PM(I12, M10) = F1;
_rt_cp:
        R3 = PASS R3, F0 = DM(I0, M4), F1 = PM(I8, M8);
    R3 = PASS R3, DM(I4, M6) = F0, PM(I12, M10) = F1;
    R3 = PASS R3, F0 = DM(I0, M4), F1 = PM(I8, M8);
    R3 = PASS R3, DM(I4, M6) = F0, PM(I12, M10) = F1;
    RTS;
_rt_ramp:
    I2 = _rt_xb + 8;
    I8 = _rt_wb;
    R3 = PASS R3, F8 = DM(I2, M6), F12 = PM(I8, M10);    // x and w of block 2t
    LCNTR = 32, DO _rt_mx UNTIL LCE;
        F0 = F8 - F12, F9 = DM(I2, M6), F13 = PM(I8, M10);  // x - w (2t); x and w of 2t + 1
        F12 = F0 * F6, F1 = F9 - F13;                     // m (x - w); x - w (2t + 1)
        F13 = F1 * F6, F2 = F8 - F12;                     // m (x - w); out (2t)
        F3 = F9 - F13, F8 = DM(I2, M6), F12 = PM(I8, M10);  // out (2t + 1); the next x and w of 2t
_rt_mx:
        F6 = F6 + F7, DM(I4, M6) = F2, PM(I12, M10) = F3;   // m; out
    RTS;

.SECTION/DM seg_dmda;
// The cabinets at 48 kHz, b0 b1 b2 a1 a2 each, every coefficient twice (a SIMD pair): OPEN a 7.5 kHz lowpass (Q 0.707), BOX a
// 2.2 kHz lowpass (Q 2, +6 dB at 2.2 kHz), RADIO a 1.8 kHz bandpass (Q 1, 0 dB at the peak).
.PKHEX _rt_cabs, 314a0f3e314a0f3e314a8f3e314a8f3e314a0f3e314a0f3e781f33bf781f33bf52d3843e52d3843ee97d9d3ce97d9d3ce97d1d3de97d1d3de97d9d3ce97d9d3c522fe5bf522fe5bf620e5e3f620e5e3fe90fd63de90fd63d0000000000000000e90fd6bde90fd6bd83e8debf83e8debf067c4a3f067c4a3f;
.GLOBAL _rt_stage;
.VAR _rt_stage[256];
#ifndef RATTLE_L1
.VAR _rt_rec[256];
.VAR _rt_state[512];
.VAR _rt_xb[72];                // the x1 pair, 32 input pairs, three zero pairs
.VAR _rt_yb[72];                // two dummy pairs, the DC blocker's input pair, 32 stage pairs, one spare pair
.VAR _rt_vb[68];                // a dummy pair, 32 tilt pairs, one spare pair
.VAR _rt_wb[64];
.VAR _rt_w2[64];
.VAR _rt_sv_rs[32];             // R0-R7 with S0-S7, then R8-R15 with S8-S15
#else
.VAR _rt_l1_ready;              // (measurement) nonzero once the L1 range is zeroed
#endif
.VAR _rt_calls;
.VAR _rt_site;
.VAR _rt_heavy;
.VAR _rt_k_tgt;
.VAR _rt_k_i0;
.VAR _rt_k_i1;
.VAR _rt_k_i3;
.VAR _rt_k_blk0;
.VAR _rt_k_blk1;
.VAR _rt_k_g;
.VAR _rt_k_pk;
.VAR _rt_k_m0;
.VAR _rt_k_ms;
.VAR _rt_k_x0;
.VAR _rt_k_xs;
.VAR _rt_k_x1;
.VAR _rt_k_stats;               // stats on in this call
.VAR _rt_k_c0;                  // the cycle counter at the start of this call
.VAR _rt_n_quiet;               // the tracks of this call that took the silent path
.VAR _rt_n_full;                // and the full path
.VAR _rt_sig = -1;              // the link's signature at the last publish (_rt_ready); -1: none yet, the first PRE publishes
.VAR _rt_busy;                  // nonzero: the next call scans (a track had work ahead at the last scan, or a publish ran)
.PKDATA _rt_sv_r0, 8;
.PKDATA _rt_sv_r1, 8;
.PKDATA _rt_sv_r2, 8;
.PKDATA _rt_sv_r3, 8;
.PKDATA _rt_sv_r4, 8;
.PKDATA _rt_sv_i0, 8;
.PKDATA _rt_sv_i1, 8;
.PKDATA _rt_sv_i2, 8;
.PKDATA _rt_sv_i3, 8;
.PKDATA _rt_sv_i4, 8;
.PKDATA _rt_sv_i8, 8;
.PKDATA _rt_sv_i9, 8;
.PKDATA _rt_sv_i12, 8;
.PKDATA _rt_sv_m4, 8;
.PKDATA _rt_sv_m8, 8;
.PKDATA _rt_sv_m10, 8;
.PKDATA _rt_sv_l0, 8;
.PKDATA _rt_sv_l1, 8;
.PKDATA _rt_sv_l2, 8;
.PKDATA _rt_sv_l3, 8;
.PKDATA _rt_sv_l4, 8;
.PKDATA _rt_sv_l8, 8;
.PKDATA _rt_sv_l9, 8;
.PKDATA _rt_sv_l12, 8;
.PKDATA _rt_sv_mode1, 8;
.PKDATA _rt_sv_astatx, 8;
.PKDATA _rt_sv_astaty, 8;
.PKDATA _rt_sv_stkyx, 8;
.PKDATA _rt_sv_stkyy, 8;
.PKDATA _rt_sv_lcntr, 8;
#ifdef RATTLE_BENCH
// The bench record: words 1-7 and 9 of what src/cf/cook.c makes of DRIVE 64, TONE 64, SAG 20, CAB BOX, OUT 0, RAT 127 and ROUT PRE
// (RATTLE_BENCH_POST: ROUT POST), from tests/cf_harness.c's cook mode: flags, mix, drive, bias, sag, the two tone gains, k.
#ifdef RATTLE_BENCH_POST
.PKHEX _rt_bench_rec, 030000000000803f014e1a418fc2f53d8542a13f000000003d1e433e4c97ce3e;
#else
.PKHEX _rt_bench_rec, 020000000000803f014e1a418fc2f53d8542a13f000000003d1e433e4c97ce3e;
#endif
.VAR _rt_bench_zero[8];
.VAR _rt_bench_par;
.VAR _rt_bench_seq;
#endif
