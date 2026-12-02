/* core/rattle, ColdFire: the settings of the RATTLE insert and their records (docs/plans/rattle-track-fx.md, step 2).
 *
 * The UI (step 3) and the pattern storage (step 4) write a track's settings with rattle_set; the image tick (link.c) cooks them
 * into the track's record and sends it into the DSP's `_rt_stage` through core/dsp-link's window 5. The record layout is the
 * header of src/dsp/rattle.s. */
#ifndef RATTLE_H
#define RATTLE_H

typedef unsigned int u32;
typedef unsigned short u16;
typedef unsigned char u8;
typedef signed char s8;

#define RATTLE_TRACKS 16u
#define RATTLE_REC_WORDS 16u
#define RATTLE_VERSION 1u

/* RattleSettings.flags: without RATTLE_ON the track's record is cleared (version 0: zero mix; the kernel resets its state when the
 * track comes back). */
#define RATTLE_ON 1u

/* The seven values of the RATTLE view, 12 bytes (tests write them byte by byte: keep the order). */
typedef struct RattleSettings {
    u8 drive;   /* DRIVE 0..127: the gain into the breakup stages */
    u8 tone;    /* TONE 0..127, 64 neutral: dark to bright */
    u8 sag;     /* SAG 0..127: the gain droop under loud input */
    u8 cab;     /* CAB 0 OPEN, 1 BOX, 2 RADIO */
    s8 out;     /* OUT -18..+6 dB: the wet trim */
    u8 rout;    /* ROUT 0 PRE, 1 POST */
    u8 rat;     /* RAT 0..127: the blend, 0 bypasses */
    u8 flags;   /* RATTLE_ON */
    u8 pattern; /* the pattern the values belong to (the record's owner word) */
    u8 pad[3];
} RattleSettings;

/* Cook settings into a record of RATTLE_REC_WORDS words for `track` with the sequence number `seq` (1 .. 2^24 - 1). */
void rattle_cook(u32 *rec, const RattleSettings *s, u32 track, u32 seq);

/* The makeup gain of a DRIVE in dB (cook.c): the wet level of a sine at the nominal level back to the dry level. */
float rattle_makeup_db(u32 drive);

/* 2^x for |x| < 64. */
float rattle_exp2(float x);

/* link.c: the settings, the change counts and the counters of the link. */
extern RattleSettings rattle_settings[RATTLE_TRACKS];
extern volatile u32 rattle_gen[RATTLE_TRACKS];
int rattle_set(u32 track, const RattleSettings *s);
void rattle_tick(void);

typedef struct RattleStats {
    u32 cooked;    /* records cooked */
    u32 sent;      /* transfers started */
    u32 confirmed; /* transfers the DSP took (DONE) */
    u32 again;     /* transfers that failed or whose end was not seen: their records go again */
    u32 refused;   /* starts the link refused as invalid (-2) */
    u32 busy;      /* starts the link refused as busy (-1) */
} RattleStats;
extern RattleStats rattle_stats;

#endif
