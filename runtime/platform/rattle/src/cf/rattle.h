/* core/rattle, ColdFire: the settings of the RATTLE insert (docs/plans/rattle-track-fx.md).
 *
 * Every Sound keeps its values (store.c, step 4c; card.c, step 4d); the views (ui.c, step 3) edit those of the track's Sound in the
 * live kit. rattle_settings is what each track's DSP has or gets with its next update: follow.c (step 4e) sets a track there from the
 * Sound the stock copies into its parameter mirror at a trig, or from the controls an edit changes, and sends it in the block frame; the SHARC
 * cooks it into the track's record (src/dsp/rattle.s, whose header has the layouts). cook.c is the ColdFire model of that cook. */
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
    u8 drive; /* DRIVE 0..127: the gain into the breakup stages */
    u8 tone;  /* TONE 0..127, 64 neutral: dark to bright */
    u8 sag;   /* SAG 0..127: the gain droop under loud input */
    u8 cab;   /* CAB 0 OPEN, 1 BOX, 2 RADIO */
    s8 out;   /* OUT -18..+6 dB: the wet trim */
    u8 rout;  /* ROUT 0 PRE, 1 POST */
    u8 rat;   /* RAT 0..127: the blend, 0 bypasses */
    u8 flags; /* RATTLE_ON */
    u8 pattern; /* the kit of the Sound the values belong to, its pattern's (the record's owner word) */
    u8 pad[3];
} RattleSettings;

/* The model of the SHARC's cook (src/dsp/rattle.s _rt_cook, which the rig compares with it): settings into a record of
 * RATTLE_REC_WORDS words for `track` with the sequence number `seq` (1 .. 2^24 - 1). Host tests only; not in the image. */
void rattle_cook(u32 *rec, const RattleSettings *s, u32 track, u32 seq);

/* The makeup gain of a DRIVE in dB (cook.c): the wet level of a sine at the nominal level back to the dry level. */
float rattle_makeup_db(u32 drive);

/* 2^x for |x| < 64. */
float rattle_exp2(float x);

/* follow.c (step 4e): what each track's DSP has or gets, and the counters. */
extern RattleSettings rattle_settings[RATTLE_TRACKS];
void rattle_tick(void);

typedef struct RattleStats {
    u32 copies;    /* trigs that copied another Sound (rattle_mirror_copy) */
    u32 due_steps; /* note trigs that stepped a glided track (rattle_due) */
    u32 steps;     /* updates queued as steps */
    u32 glides;    /* updates queued as glides (the UI pass and the edits) */
    u32 edits;     /* view edits that changed a Sound's values */
    u32 sent;      /* updates written into a frame, refreshes included */
    u32 refreshes; /* frames that carried a refresh (nothing was pending) */
} RattleStats;
extern RattleStats rattle_stats;
extern volatile u32 rattle_frame_last[3];

/* The frame update (finding 388; src/dsp/rattle.s): W = DRIVE << 25 | TONE << 18 | SAG << 11 | RAT << 4 | track in tail word 18, and
 * P = (CORS << 1 | step) << 7 | check in the pad halfword, CORS = (CAB * 25 + OUT + 18) * 2 + ROUT; the check is the top 7 bits of
 * (W ^ (P >> 7) << 23 ^ RATTLE_FRAME_SALT) * RATTLE_FRAME_HASH. Settings without RATTLE_ON go as the initial values with RAT 0. */
#define RATTLE_FRAME_SALT 0x2c1b3c6du
#define RATTLE_FRAME_HASH 0x9e3779b1u
u32 rattle_frame_check(u32 w, u32 body);
void rattle_frame_encode(u32 *w, u32 *p, u32 track, u32 step, const RattleSettings *s);
/* The clients: the stock mirror copy (follow.s), core/lock-watch's due events, core/dsp-link's frame (all in the block interrupt). */
void rattle_mirror_copy(u32 sound, u32 track);
void rattle_due(u32 track, u32 event, u32 site);
void rattle_write_frame(u32 queue, u32 pad, u32 word);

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

/* ---- the values with every Sound (step 4c: store.c) ---------------------------------------------------------------------------- */

/* The values of a Sound in the store, 8 bytes: DRIVE TONE SAG CAB OUT ROUT RAT and a set flag; all zero (none) at the initial values. */
#define RATTLE_VALUES 8u
void rattle_pack(u8 *v, const RattleSettings *s);
/* The settings of values `v` (0: none): the initial values without RATTLE_ON when none; `owner` is the record's owner byte. */
void rattle_unpack(RattleSettings *s, const u8 *v, u32 owner);

/* The store's slot of a Sound: kit k track t is 16 k + t (129 kits), pool Sound p is 16 * 129 + p; -1 for any other memory. */
int rattle_sound_slot(u32 sound);
/* The hash of a Sound's first 0x140 bytes that seals a temporary. */
u32 rattle_seal(u32 sound);
/* A Sound's values (a slot's, or a sealed temporary's) into `v`; 1 when it has some. */
int rattle_sound_get(u32 sound, u8 *v);
/* A Sound's settings: its values, or the initial values without RATTLE_ON; the owner is its kit. */
void rattle_sound_values(u32 sound, RattleSettings *out);
/* Keep settings with a Sound that has a slot; 1 when they changed. The initial values are kept as none. */
int rattle_sound_put(u32 sound, const RattleSettings *s);
/* The Sound of a track in the live kit, or 0. */
u32 rattle_track_sound(u32 track);
/* A view's edit: kept with the track's Sound in the live kit and sent to the DSP at once as a glide (follow.c). The track takes that
 * Sound whole when it plays it unedited, else only the controls the edit changed (after a pattern selection, before the track's next
 * trig, as stock OVER does). 1 when the values changed. */
int rattle_edit(u32 track, const RattleSettings *s);

/* The clients of the stock operations on whole Sounds: core/copy-watch (a copy, a fill of at least one Sound's length) and
 * core/sound-watch (the initializer, the loader around its stock body; `keep` is RATTLE's 16 bytes of the loader's frame). */
void rattle_copied(u32 to, u32 from, u32 bytes);
void rattle_cleared(u32 address, u32 bytes);
void rattle_sound_init(u32 sound);
void rattle_sound_load_begin(u32 destination, u32 record, u8 *keep);
void rattle_sound_load_end(u32 destination, u32 result, const u8 *keep);

/* ---- the values on the card (step 4d: card.c) ----------------------------------------------------------------------------------- */

/* The 14-byte payload of a Sound record's positions 4..28 step 4 from values `v` (set), and back: 1 when it is RATTLE's and valid. */
void rattle_payload_encode(u8 *payload, const u8 *v);
int rattle_payload_decode(u8 *v, const u8 *payload);
/* store.c's view edit changed slot `index`: the working copy takes it two seconds later (the image tick rattle_card_tick). */
void rattle_card_mark(int index);
void rattle_card_tick(void);
/* The clients of core/sound-watch's writer and of card.s's hooks (the kit serializer, the kit loader, the pool serializer, the project
 * loader, the preset slot's writer and reader). */
u32 rattle_sound_saved(u32 record, u32 sound, u32 result);
void rattle_kit_saved(u32 record, u32 kit);
void rattle_kit_loaded(u32 kit, u32 record, u32 result);
void rattle_pool_saved(u32 block, u32 pool, u32 result);
void rattle_project_loaded(u32 project, u32 image, u32 result);
u32 rattle_preset_out(u32 buffer, u32 *length);
u32 rattle_preset_in(u32 buffer, u32 *length);
void rattle_preset_read(u32 buffer, u32 result);
/* 1 when the kit loader's last load was into `kit` and succeeded (the reloads' temporary kit, step 4g). */
int rattle_card_kit_ok(u32 kit);
/* card.s: the stock reloads (FUN_400484dc) before they release their temporary kit: the page reload's RATTLE part (ui.c, step 4g). */
void rattle_page_reload(u32 kit, u32 track, u32 list, u32 temp, u32 result);
extern volatile u32 rattle_card_info[12];

typedef struct RattleStoreInfo {
    u32 copies;     /* long copies that touched a slot or a temporary */
    u32 clears;     /* long fills that did */
    u32 loads;      /* successful Sound loads */
    u32 inits;      /* Sound initializations */
    u32 temp_hits;  /* temporaries used */
    u32 temp_stale; /* temporaries whose seal broke */
    u32 evictions;  /* temporaries given up for a newer one */
    u32 puts;       /* view edits that changed a Sound's values */
    u32 passed;     /* long copies and fills away from every Sound */
    u32 followed;   /* tracks whose followed Sound's values changed (the UI pass of follow.c) */
} RattleStoreInfo;
extern RattleStoreInfo rattle_store_info;

/* ---- parameter locks (step 4f: lock.c) ------------------------------------------------------------------------------------------ */

/* RATTLE's locks are stock lock lanes of the track: (t, 0) RAT and DRIVE, (t, 69) TONE and SAG, (t, 70) CAB, OUT and ROUT. A lane's
 * value is a 15-bit mixed-radix code with "unlocked" in each field, whose low byte is never zero (a stock value is `x << 8`). On the
 * card the lanes are unused entries (ff ff) and their steps an `RTLK` entry after the track keyboard's record. */
#define RATTLE_LOCK_LANES 3u
typedef struct RattleLocks {
    u8 mask;               /* bit c: cell c (RATTLE_CELL_*) is locked */
    u8 v[RATTLE_CONTROLS]; /* the locked values by cell (OUT as a signed byte) */
} RattleLocks;

/* The stock lock index of lane 0..2 (0, 69, 70), and back (-1: none); the cells a lane carries. */
u32 rattle_lane_index(u32 lane);
int rattle_lane_of_index(u32 index);
u32 rattle_lane_cells(u32 lane);
/* A lane's code for the cells of `l` it carries: -1 when none of them is locked. */
int rattle_lock_code(u32 lane, const RattleLocks *l);
/* 1 when `code` is a valid code of the lane: its locked cells merged into `l`; 0 leaves `l` alone. */
int rattle_lock_decode(u32 lane, int code, RattleLocks *l);
/* The locked cells of `l` over settings `s` (a lock gives a track without values RATTLE_ON). */
void rattle_lock_apply(RattleSettings *s, const RattleLocks *l);
/* The locks of a stock due event's lock list (event + 0x54; 0: none): the entries of indices 0, 69 and 70. */
void rattle_event_locks(u32 event, RattleLocks *l);
/* The RATTLE locks of `step` of `track` in lanes `lanes` (a pattern + 0x17e50). */
void rattle_step_locks(u32 lanes, u32 track, u32 step, RattleLocks *l);

/* The two stock lane writers (lock.s): one lane (0x400dc94e) and all lanes (0x400dc804) into a record's lock area. RATTLE's lanes go
 * out as unused entries; the rest as stock writes them. */
u32 rattle_lanes_write_one(u32 dest, u32 src, u32 index, u32 track);
u32 rattle_lanes_write(u32 dest, u32 src);
/* core/track-keyboard: the RTLK entry of a pattern's RATTLE lanes (tag, length and payload), 0 bytes for none, built with interrupts
 * enabled in the buffer of writer 0 (the save hook) or 1 (the working-copy writer), which writes it with them masked. And the rebuild of
 * the lanes from a loaded record. */
u32 rattle_lock_entry(u32 pattern, u32 writer, const u8 **bytes);
void rattle_lock_load(u32 pattern, u32 record, u32 result);
/* The RTLK payload of `lanes` into `out` (at most `room` bytes): its length, 0 for none or no room; and its rebuild into `lanes` of a
 * pattern whose record is `record` (its unused entries); the lanes rebuilt. Exposed for the host tests. */
u32 rattle_lock_encode(u32 lanes, u8 *out, u32 room);
u32 rattle_lock_rebuild(u32 lanes, u32 record, const u8 *payload, u32 n);
/* The preset save of a held trig (lock.s, the return of 0x40047d00): the saved Sound gets back its 0, 69 and 70 and the trig's
 * locked values as its RATTLE values. */
void rattle_lock_snapshot(u32 result, u32 project, u32 track, u32 step);
/* store.c: a copy of one Sound (the snapshot's source) */
void rattle_lock_copy_seen(u32 to, u32 from, u32 bytes);

/* The edits of held trigs and live recording (ui.c): every step of `steps` (a 128-bit mask) of `track` takes `value` for `cell`, or
 * loses its lock of it (`clear`), through the stock lock routines. 1 written, 0 nothing to do, RATTLE_LOCKS_FULL when no lane is left
 * (nothing written), RATTLE_LOCKS_FAILED when a write failed (the written ones rolled back). */
#define RATTLE_LOCKS_FULL (-1)
#define RATTLE_LOCKS_FAILED (-2)
int rattle_lock_edit(u32 track, const u32 steps[4], u32 cell, int value, int clear);
/* The lanes of the pattern the stock lock routines edit (the current one), 0 when none. */
u32 rattle_lock_lanes(u32 track);

/* For tests: [0] RTLK entries written, [1] lanes in them, [2] entries loaded, [3] lanes rebuilt, [4] lanes dropped (stale, taken, no
 * room), [5] held or live edits written, [6] edits refused (80 lanes), [7] rollbacks, [8] due events with RATTLE locks, [9] snapshot
 * fixes, [10] single-lane conversions, [11] whole-area writes, [12] RTLK entries refused (CRC, version), [13] working-copy marks. */
extern volatile u32 rattle_lock_info[14];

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
