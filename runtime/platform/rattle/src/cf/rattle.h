/* core/rattle, ColdFire: the settings of the RATTLE insert and their records (docs/plans/rattle-track-fx.md, step 2).
 *
 * Each pattern keeps the values of its tracks (store.c, step 4); the views (ui.c, step 3) edit those of the pattern a track plays.
 * rattle_settings is what the DSP is sent: the store sets a track there with rattle_set whenever the values of the pattern it plays
 * change, and the image tick (link.c) cooks them into the track's record and sends it into the DSP's `_rt_stage` through
 * core/dsp-link's window 5. The record layout is the header of src/dsp/rattle.s. */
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

/* ---- the controls (step 3: controls.c is the model, ui.c the views in the firmware's Track FX view) ---------------------------- */

/* The display code of the insert: the caption of its cell on the Track FX extension page and of H in the detail view. An open owner
 * decision (the plan's "Display code": `RAT` reads as the ProCo RAT pedal): this is the one place to change it. */
#define RATTLE_CODE "RAT"
/* The insert's name: the detail view's title, and the header while RAT turns ("RATTLE=40", as the stock "Overdrive=40"). */
#define RATTLE_NAME "RATTLE"

/* The cells of the detail view, A to H; H (RAT) is also the cell of the Track FX extension page. */
enum {
    RATTLE_CELL_DRIVE,
    RATTLE_CELL_TONE,
    RATTLE_CELL_SAG,
    RATTLE_CELL_CAB,
    RATTLE_CELL_OUT,
    RATTLE_CELL_ROUT,
    RATTLE_CELL_NONE,
    RATTLE_CELL_RAT,
    RATTLE_CONTROLS
};
enum { RATTLE_NONE, RATTLE_KNOB, RATTLE_CHOICE };

typedef struct RattleControl {
    char label[6];
    s8 low, high, initial;
    u8 kind; /* RATTLE_KNOB: a number, its caption shows it while turned; RATTLE_CHOICE: text values, one a step; RATTLE_NONE: no control */
} RattleControl;

const RattleControl *rattle_control(u32 cell);
/* The view's initial values (DRIVE 40, TONE 64, SAG 20, CAB BOX, OUT 0 dB, ROUT PRE, RAT 0), RATTLE_ON, and `pattern`. */
void rattle_defaults(RattleSettings *s, u32 pattern);
/* The value of a cell, and its new value: `value` limited to the cell's range (what was stored). */
int rattle_get(const RattleSettings *s, u32 cell);
int rattle_put(RattleSettings *s, u32 cell, int value);
/* `value` after a turn of `steps` (what the stock encoder filter made of the encoder's ticks, ui.c), within the cell's range; a choice
 * moves one step at most. */
int rattle_turn(u32 cell, int value, int steps);
/* The text of a value (OPEN, BOX, RADIO; PRE, POST; +3 for OUT; 40), NUL-terminated; the end. At most 6 characters. */
char *rattle_text(char *out, u32 cell, int value);

/* ---- each pattern's values (step 4: store.c) ----------------------------------------------------------------------------------- */

/* No pattern: the project is not up. */
#define RATTLE_NO_PATTERN 0xffffffffu
/* The version of the "RTTL" entry in a pattern's record (core/track-keyboard's record extension, finding 371): version, the track
 * mask (u16, big endian), 7 bytes for each track in it (DRIVE TONE SAG CAB OUT ROUT RAT), a CRC-16/CCITT (big endian) over the rest. */
#define RATTLE_ENTRY_VERSION 1u
/* The largest entry: 3 + 16 * 7 + 2 bytes. */
#define RATTLE_ENTRY_MAX 117u

/* The values of a pattern's track: the initial values where the pattern has none (flags 0), else RATTLE_ON; the owner pattern. */
void rattle_values(u32 pattern, u32 track, RattleSettings *out);
/* Keep a track's values with a pattern; 1 when they changed. A track at the initial values is not kept. */
int rattle_store_put(u32 pattern, u32 track, const RattleSettings *s);
/* A view's edit: kept with the pattern, sent to the DSP while the track plays that pattern, written to the working copy once the
 * values settle. 1 when they changed. */
int rattle_edit(u32 pattern, u32 track, const RattleSettings *s);
/* The pattern a track plays (the sequencer running) or will start (stopped), 0 to 127, or RATTLE_NO_PATTERN. */
u32 rattle_track_pattern(u32 track);
/* At the start of the link tick: every track whose pattern's values differ from those sent last is set (rattle_set). */
void rattle_follow(void);

/* The entry of a pattern (an RtPattern of store.c): its bytes, 0 when the pattern has no values or they do not fit. */
u32 rattle_entry_encode(const void *pattern, u8 *out, u32 capacity);
/* 1 when the bytes are a valid entry (values past a range are stored as its limit); the pattern has no values otherwise. */
int rattle_entry_decode(void *pattern, const u8 *in, u32 n);

/* The paths of the stock pattern and track operations: core/copy-watch (a copy, a fill) and core/track-keyboard's pattern storage
 * (the record's writer and loader, the pattern reset, the track clear). `address` is a pattern's native data (or a track's). */
void rattle_pattern_copied(u32 to, u32 from, u32 bytes);
void rattle_pattern_cleared(u32 address, u32 bytes);
void rattle_pattern_reset(u32 address);
void rattle_track_clear(u32 track, u32 address);
u32 rattle_pattern_entry(u32 address, u8 *out, u32 capacity);
void rattle_pattern_load(u32 address, const u8 *entry, u32 bytes);

typedef struct RattleStoreInfo {
    u32 saved;    /* entries written into a record */
    u32 loaded;   /* entries loaded from a record */
    u32 invalid;  /* entries that did not decode */
    u32 full;     /* entries that did not fit */
    u32 copies;   /* copies that carried values */
    u32 clears;   /* native track clears */
    u32 followed; /* tracks sent because their pattern's values differed */
    u32 work;     /* working-copy writes */
    u32 no_store; /* values that found no store (the heap refused) */
} RattleStoreInfo;
extern RattleStoreInfo rattle_store_info;

/* The seam between core/rattle and the fx service (services/fx.dks): the image table `rattle_fx`, an [[info]] entry of module.toml.
 * The service finds it by name when it starts. With this magic and version it offers the Track FX extension page (the second page
 * of the FX key, its send page) also without a send effect, leaves cell `cell` to RATTLE and writes the page's code into `page`.
 * The views act only on that page (ui.c). A change of the layout or of its meaning changes RATTLE_FX_VERSION: the image and the
 * service file are then installed together. */
#define RATTLE_FX_MAGIC 0x52544631u /* "RTF1" */
#define RATTLE_FX_VERSION 1u
typedef struct RattleFx {
    u32 magic;
    u32 version;
    u32 cell; /* the cell of the page RATTLE owns: RATTLE_CELL_RAT (H); the send effects take theirs from A */
    volatile u32
        page; /* written by the service: the page code of the Track FX extension page; 0 before it started */
} RattleFx;
extern RattleFx rattle_fx;

#endif
