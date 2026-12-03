/* core/rattle, ColdFire: the settings of the RATTLE insert and their records (docs/plans/rattle-track-fx.md, step 2).
 *
 * Every Sound keeps its values (store.c, step 4c); the views (ui.c, step 3) edit those of the track's Sound in the live kit.
 * rattle_settings is what the DSP is sent: the store sets a track there with rattle_set whenever the values of that Sound change,
 * and the image tick (link.c) cooks them into the track's record and sends it into the DSP's `_rt_stage` through core/dsp-link's
 * window 5. The record layout is the header of src/dsp/rattle.s. */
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
/* A view's edit: kept with the track's Sound in the live kit and sent to the DSP at once. 1 when the values changed. */
int rattle_edit(u32 track, const RattleSettings *s);
/* At the start of the link tick: every track whose Sound's values differ from those sent last is set (rattle_set). */
void rattle_follow(void);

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
    u32 followed;   /* tracks sent because their Sound's values changed */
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
