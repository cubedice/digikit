#include "track-service.h"
#include "track-memory.h"
#include "track-native.h"

#ifdef __m68k__
#pragma GCC optimize("no-jump-tables")
#endif

#include "dk_fw_draw.h"
#include "dk_fw_mem.h"
#include "dk_fw_text.h"
#include "dk_fw_view.h"
#include "dk_fw_window.h"

extern uint32_t tk_trig_stock_track(uint32_t);
extern uint32_t tk_trig_stock_alloc(uint32_t);
extern uint8_t tk_trig_stock_key(uint8_t *, uint8_t *);
extern uint8_t tk_trig_stock_turn(uint8_t *, uint8_t *);
extern void tk_trig_stock_draw(uint8_t *, uint8_t *);
extern uint32_t tk_trig_stock_parameter(uint8_t *, uint32_t);
extern uint8_t tk_trig_stock_held(uint32_t);
extern uint8_t tk_trig_stock_live_record(uint32_t);
extern void tk_trig_stock_mark_edited(uint32_t, uint32_t);
extern void tk_trig_focus_touch(uint8_t *, uint32_t);
extern uint8_t tk_trig_focus_active(uint8_t *, uint32_t);
extern uintptr_t tk_fw_project(void);
extern uint32_t tk_trig_pattern_editors(uint32_t project);
extern uint32_t tk_trig_track_editor(uint32_t editors, uint32_t track);
extern uint8_t tk_trig_keyboard_fold(uint32_t editor);
extern uint8_t tk_trig_keyboard_octave(uint32_t editor);
extern void tk_trig_keyboard_octave_step(uint32_t editor, int32_t delta);
extern const uint32_t tk_trig_label_font;
extern void tk_runtime_touch(uint8_t track);
extern bool tk_trig_lock_batch(uint8_t track, const uint32_t steps[4], enum TkControl control,
                               int value, bool clear) __attribute__((weak));
extern uint16_t tk_trig_pitch_display(uint8_t track, uint16_t *held) __attribute__((weak));
extern bool tk_trig_open_notes(uint8_t track, int step) __attribute__((weak));
extern bool tk_trig_open_pool(uint8_t track) __attribute__((weak));
extern uint16_t tk_trig_voice_group(uint8_t track) __attribute__((weak));
extern uint32_t dkrt_blocks(void);
extern int tk_trig_progression_now(void);
extern uint8_t tk_trig_progression_key(uint8_t track);
void tk_trig_draw(uint8_t *view, uint8_t *bitmap);

char *tk_trig_decimal(char *out, unsigned value)
{
    if (value >= 1000)
        *out++ = (char)('0' + value / 1000);
    if (value >= 100)
        *out++ = (char)('0' + value / 100 % 10);
    if (value >= 10)
        *out++ = (char)('0' + value / 10 % 10);
    *out++ = (char)('0' + value % 10);
    return out;
}

static char *pitch_class_name(char *out, unsigned pc)
{
    static const char name[] = "CCDDEFFGGAAB";
    *out++ = name[pc];
    if ((0x54au >> pc) & 1u)
        *out++ = '#';
    return out;
}

char *tk_trig_pitch_name(char *out, uint8_t pitch)
{
    out = pitch_class_name(out, pitch % 12u);
    unsigned octave = pitch / 12u;
    if (octave == 0)
        *out++ = '-';
    *out++ = (char)('0' + (octave ? octave - 1 : 1));
    return out;
}

static char *track_label(char *out, uint8_t track)
{
    ++track;
    *out++ = 'T';
    *out++ = (char)('0' + track / 10);
    *out++ = (char)('0' + track % 10);
    return out;
}

void tk_trig_notes_title(char *title, uint8_t track, int step, int pitch)
{
    char *out = track_label(title, track);
    if (step >= 0) {
        *out++ = ' ';
        *out++ = 'S';
        out = tk_trig_decimal(out, (unsigned)step + 1);
    }
    memcpy(out, " NOTES ", 7);
    out += 7;
    if (pitch >= 0) {
        out = tk_trig_pitch_name(out, (uint8_t)pitch);
    } else {
        *out++ = '-';
        *out++ = '-';
    }
    *out = 0;
}

static void voice_focus(uint8_t track, int value)
{
    uint16_t group = tk_trig_voice_group ? tk_trig_voice_group(track) : 0;
    if (!group) {
        dk_fw_window_toast(dk_fw_window_ui_states(), "%d voices", value);
        return;
    }
    char focus[sizeof "16V T01+T02+T03+T04"];
    char *out = tk_trig_decimal(focus, (unsigned)value);
    *out++ = 'V';
    *out++ = ' ';
    out = track_label(out, track);
    for (uint8_t helper = 0; helper < TK_TRACKS && focus + sizeof focus - out > 4; ++helper) {
        if (helper != track && (group & (1u << helper))) {
            *out++ = '+';
            out = track_label(out, helper);
        }
    }
    *out = 0;
    dk_fw_window_toast(dk_fw_window_ui_states(), "%s", focus);
}

/* DTII OS 1.17 ParameterPageView fields. The installed vtable is specific to
 * the TRIG view. SRC, AMP, FX and MOD use other vtables. */
enum {
    EDITOR = 0x6c,
    TRACK_MODEL = 0x74,
    PAGES_BEGIN = 0x7c,
    PAGES_END = 0x80,
    PAGES_CAPACITY = 0x84,
    PAGE_INDEX = 0x90,
    FOCUS_TRACKER = 0x94,
    CONTROL_STATE = 0xb4,
    CONTROL_STATE_SIZE = 20,
    VIEW_PARAMETER_ACCESSOR = 0xc4,
    PARAMETER_READ = 0x28,
    PARAMETER_WRITE = 0x7c,
    PARAMETER_DRAW_CONTROL = 0x60,
    PARAMETER_CFADE = 0xcc,
    PARAMETER_RTRG = 0x104,
    PARAMETER_RATE = 0x107,
    SHOW_VALUES = 0x190,
    HELD_STEP_MASK = 0x258,
    EVENT_NUMBER = 12,
    EVENT_VALUE = 16,
    EVENT_PUSHED = 20,
    KEY_YES = 10,
    KEY_UP = 11,
    KEY_NO = 12,
    KEY_LEFT = 13,
    KEY_DOWN = 14,
    KEY_RIGHT = 15,
    LED_TRIG = 26,
    LED_PAGE = 42,
    FIRST_ENCODER_KEY = 41,
    TRACK_LEVEL_INDEX = 8,
    AUDIO_TRIG_ID = 1,
    AUDIO_RETRIG_ID = 2,
    MIDI_TRIG_ID = 23,
    MIDI_RETRIG_ID = 24,
    STOCK_PAGES = 2,
    ARP_PAGE = 2,
    KEYS_PAGE = 3,
    ALL_PAGES = 4,
};

typedef struct {
    const char *label;
    enum TkControl control;
    int16_t low, high;
    bool discrete;
} TrigCell;

static const TrigCell arp[] = {
    {"ARP", TK_CTL_ARP, 0, 1, true},       {"ORDR", TK_CTL_ORDER, 0, 4, true},
    {"GATE", TK_CTL_GATE, 1, 100, false},  {"RATE", TK_CTL_RATE, 0, TK_RATE_5Q, true},
    {"OCTS", TK_CTL_OCTAVES, -3, 3, true}, {"SWNG", TK_CTL_SWING, 50, 75, false},
    {"RST", TK_CTL_RESET, 0, 2, true},     {"CHRD", TK_CTL_CHORD, 0, TK_CHORD_COUNT - 1, true},
};
static const TrigCell keys[] = {
    {"POLY", TK_CTL_POLY, 0, 1, true},
    {"CHRD", TK_CTL_CHORD, 0, TK_CHORD_COUNT - 1, true},
    {"VOIC", TK_CTL_VOICING, 0, TK_VOICE_LEAD, true},
    {"STRM", TK_CTL_STRUM, 0, 500, false},
    {"OCT", TK_CTL_FOLLOW_OCTAVE, 0, TK_FOLLOW_OCTAVES, true},
    {0, TK_CONTROL_COUNT, 0, 0, false},
    {"VCES", TK_CTL_VOICES, 1, TK_NOTES, true},
    {"POOL", TK_CONTROL_COUNT, 0, 0, false},
};

typedef struct {
    uint8_t track, page, encoder, step;
    int32_t residue;
    bool use;
} EncoderTrace;
static EncoderTrace trace;
static uint8_t click_track, click_page, click_key;
static int click_step;
static bool click_modified;
static uint8_t owned_clicks;
static uint8_t keys_track = TK_TRACKS;
static uint32_t keys_pitches;
static uint8_t chord_track = TK_TRACKS, chord_page, chord_exit_key, chord_poll;
static uint32_t chord_frame;
static uint8_t chord_cached_type = TK_BUILD_MAJ, chord_cached_key = UINT8_MAX;
static uint16_t chord_scale;
static uint8_t chord_slots, chord_selected_slot;
static bool chord_memory_bank;
static const char *const chord_types[] = {"AUTO", "DIM", "MIN", "MAJ", "SUS"};
static const char *const chord_extensions[] = {"TRI", "6", "7", "M7", "ADD9", "9"};

enum { PROG_GESTURE_BLOCKS = 450 }; /* 0.3 s: a later note starts another recorded chord. */
static struct {
    uint8_t track, page, step, root, memory, key, grid, fill;
    uint8_t held; /* Keys down while LEARN or REC takes notes. */
    uint8_t lone; /* One more than the single key that chose a chord of the KEY, or zero. */
    uint8_t type; /* The chord type latched with TRIG 13–16, or zero. */
    bool build, learning, dirty, saved, recording, gesture, list;
    uint32_t gesture_time;
    int16_t playhead;
    TkBuild shape;
    TkChordMemory voicing;
} progression = {.track = TK_TRACKS, .grid = 4, .playhead = -1};
static uint8_t progression_exit;
static uint16_t keys_chord_tag;
static bool keys_chord;

void tk_chord_view_close(void)
{
    if (chord_track < TK_TRACKS) {
        chord_track = TK_TRACKS;
        chord_memory_bank = false;
        trace.use = false;
    }
}

static uint32_t keyboard_editor(uint8_t track)
{
    uintptr_t project = tk_fw_project();
    if (!project || track >= TK_TRACKS)
        return 0;
    return tk_trig_track_editor(tk_trig_pattern_editors((uint32_t)project), track);
}

bool tk_chord_keyboard_fold(uint8_t track)
{
    uint32_t editor = keyboard_editor(track);
    return editor && tk_trig_keyboard_fold(editor);
}

static uint8_t keyboard_root_base(uint32_t editor)
{
    uint8_t octave = editor ? tk_trig_keyboard_octave(editor) : 5;
    /* BUILD keeps its fixed chromatic C–B pads in the stock keyboard octave. */
    return (uint8_t)(12u * (octave < 10u ? octave : 5u));
}

uint8_t tk_chord_view_root_base(uint8_t track)
{
    return keyboard_root_base(keyboard_editor(track));
}

static uint32_t word(const uint8_t *p, uint16_t offset)
{
    return *(const uint32_t *)(p + offset);
}

static void put(uint8_t *p, uint16_t offset, uint32_t value)
{
    *(uint32_t *)(p + offset) = value;
}

static uint8_t current_track(const uint8_t *view)
{
    uint32_t model = word(view, TRACK_MODEL);
    uint32_t track = model ? tk_trig_stock_track(model) : UINT32_MAX;
    return track < TK_TRACKS ? (uint8_t)track : TK_TRACKS;
}

/* The stock destructor still frees this vector. Use the firmware allocator,
 * preserve the first two IDs, and reuse their descriptors behind custom pages.
 * The custom parameter resolver hides A–H from stock editor operations. */
static bool update_pages(uint8_t *view, uint8_t track)
{
    uint32_t begin = word(view, PAGES_BEGIN), end = word(view, PAGES_END);
    uint32_t capacity = word(view, PAGES_CAPACITY);
    if (!begin || (begin & 3u) || capacity < end || end < begin ||
        (end - begin != STOCK_PAGES * 4u && end - begin != ALL_PAGES * 4u))
        return false;
    uint32_t *list = (uint32_t *)(uintptr_t)begin;
    bool audio = list[0] == AUDIO_TRIG_ID && list[1] == AUDIO_RETRIG_ID;
    bool midi = list[0] == MIDI_TRIG_ID && list[1] == MIDI_RETRIG_ID;
    if (!audio && !midi)
        return false;
    if (track < TK_TRACKS)
        tk_runtime_touch(track);
    bool active = track < TK_TRACKS && tk_trig_ready(track);
    if (active && capacity - begin < ALL_PAGES * 4u) {
        uint32_t fresh = tk_trig_stock_alloc(ALL_PAGES * 4u);
        if (!fresh)
            return false;
        uint32_t *expanded = (uint32_t *)(uintptr_t)fresh;
        expanded[0] = list[0];
        expanded[1] = list[1];
        put(view, PAGES_BEGIN, fresh);
        put(view, PAGES_CAPACITY, fresh + ALL_PAGES * 4u);
        begin = fresh;
        dk_fw_mem_free((uint8_t *)list);
        list = expanded;
    }
    if (active) {
        /* The first MIDI page has a specialized note visualization.
         * Use its second page for the generic stock frame. */
        uint32_t frame = midi ? list[1] : list[0];
        list[ARP_PAGE] = frame;
        list[KEYS_PAGE] = frame;
    } else if (word(view, PAGE_INDEX) >= STOCK_PAGES) {
        put(view, PAGE_INDEX, 0);
    }
    put(view, PAGES_END, begin + (active ? ALL_PAGES : STOCK_PAGES) * 4u);
    return active;
}

/* -1 is a track edit. TK_STEPS is a refused step context. The native held
 * bitset is read only while its owner says this is a held-grid gesture.
 * Refuse multiple held trigs until the service offers one atomic edit. */
static int step_context(const uint8_t *view)
{
    uint32_t editor = word(view, EDITOR);
    if (!editor)
        return TK_STEPS;
    if (!tk_trig_stock_held(editor))
        return tk_trig_stock_live_record(editor) ? TK_STEPS : -1;
    const uint8_t *seq = (const uint8_t *)(uintptr_t)editor;
    int step = TK_STEPS;
    for (unsigned i = 0; i < 4; ++i) {
        uint32_t mask = word(seq, HELD_STEP_MASK + 4 * i);
        if (!mask)
            continue;
        if (step < TK_STEPS || (mask & (mask - 1)))
            return TK_STEPS;
        unsigned bit = 0;
        while (!(mask & (1u << bit)))
            ++bit;
        step = (int)(32u * i + bit);
    }
    return step;
}

static bool group_context(const uint8_t *view, int step, uint32_t steps[4])
{
    uint32_t editor = word(view, EDITOR);
    if (step != TK_STEPS || !editor || !tk_trig_lock_batch || !tk_trig_stock_held(editor))
        return false;
    const uint8_t *seq = (const uint8_t *)(uintptr_t)editor;
    uint32_t any = 0;
    for (unsigned i = 0; i < 4; ++i) {
        steps[i] = word(seq, HELD_STEP_MASK + 4 * i);
        any |= steps[i];
    }
    return any != 0;
}

uint32_t tk_trig_parameter(uint8_t *view, uint32_t encoder)
{
    if (word(view, PAGE_INDEX) >= ARP_PAGE && encoder < TRACK_LEVEL_INDEX)
        return 0;
    return tk_trig_stock_parameter(view, encoder);
}

static bool read_controls(uint8_t track, int step, TkParams *out, uint16_t *mask)
{
    *mask = 0;
    if (step >= 0 && step < TK_STEPS)
        return tk_trig_lock_display(track, (uint8_t)step, out, mask);
    return tk_trig_display(track, out);
}

/* The cell an encoder has with these settings. OCT belongs to a track that follows the
 * pattern's chords. ROOT and TONE sound one note, so KEYS shows them CHRD and OCT alone:
 * POLY, VOIC, STRM, VCES and POOL shape a chord's voices. */
static const TrigCell *page_cell(uint32_t page, unsigned i, const TkParams *params)
{
    static const TrigCell none = {0, TK_CONTROL_COUNT, 0, 0, false};
    const TrigCell *cell = &(page == ARP_PAGE ? arp : keys)[i];
    if (page != KEYS_PAGE || !params)
        return cell;
    bool follows = tk_chord_follows(params->chord);
    if (cell->control == TK_CTL_FOLLOW_OCTAVE)
        return follows ? cell : &none;
    return follows && params->chord != TK_CHORD_PROG && cell->control != TK_CTL_CHORD ? &none
                                                                                      : cell;
}

/* The same for a key or encoder event, which has to read the settings first. */
static const TrigCell *event_cell(uint8_t track, uint32_t page, unsigned i, int step)
{
    TkParams params;
    uint16_t locks;
    return page_cell(page, i, read_controls(track, step, &params, &locks) ? &params : NULL);
}

static void draw_value(uint8_t *bitmap, uint8_t *font, int x, int y, const TrigCell *cell,
                       int value)
{
    static const char *const order[] = {"PLAY", "UP", "DOWN", "UPDN", "RAND"};
    static const char *const reset[] = {"TRIG", "PATT", "CONT"};
    static const char *const voicing[] = {"CLOSE", "OPEN", "INV1", "INV2", "LEAD"};
    static const char *const chord[] = {
        "PLAY", "MAJ",  "MAJ6", "SUS2", "MIN6", "MIN",   "SUS4", "ADD9", "DOM7",
        "DIM",  "MIN7", "USER", "MAJ7", "AUG",  "BUILD", "PROG", "ROOT", "TONE",
    };
    const char *text = 0;
    switch (cell->control) {
    case TK_CTL_ARP:
    case TK_CTL_POLY:
        text = value ? "ON" : "OFF";
        break;
    case TK_CTL_ORDER:
        text = order[value];
        break;
    case TK_CTL_RESET:
        text = reset[value];
        break;
    case TK_CTL_CHORD:
        text = chord[value];
        break;
    case TK_CTL_VOICING:
        text = voicing[value];
        break;
    case TK_CTL_STRUM:
        if (!value)
            text = "OFF";
        else
            dk_fw_text_draw_box(bitmap, font, x, y, 1, 0, 0, "%dMS", value);
        break;
    case TK_CTL_GATE:
    case TK_CTL_SWING:
        dk_fw_text_draw_box(bitmap, font, x, y, 1, 0, 0, "%d%%", value);
        break;
    case TK_CTL_RATE: {
        uint8_t num, den;
        if (tk_rate_division((uint8_t)value, &num, &den))
            dk_fw_text_draw_box(bitmap, font, x, y, 1, 0, 0, num == 1 ? "%d/Q" : "1/%d", (int)den);
        break;
    }
    case TK_CTL_OCTAVES:
        dk_fw_text_draw_box(bitmap, font, x, y, 1, 0, 0, "%+d", value);
        break;
    case TK_CTL_VOICES:
        dk_fw_text_draw_box(bitmap, font, x, y, 1, 0, 0, "%d", value);
        break;
    case TK_CTL_FOLLOW_OCTAVE:
        /* NOTE: the octave of each trig or key. Else the octave as the note names count it. */
        if (!value)
            text = "NOTE";
        else
            dk_fw_text_draw_box(bitmap, font, x, y, 1, 0, 0, "%d", value - 1);
        break;
    default:
        text = ">";
        break;
    }
    if (text)
        dk_fw_text_draw_box(bitmap, font, x, y, 1, 0, 0, "%s", text);
}

static const char *focus_description(enum TkControl control, int value)
{
    static const char *const order[] = {
        "As played", "Ascending", "Descending", "Up then down", "Random",
    };
    static const char *const reset[] = {
        "Restart on trig",
        "Restart on pattern",
        "Continue across trigs",
    };
    static const char *const chord[] = {
        "Play held notes",     "Major",
        "Major sixth",         "Suspended second",
        "Minor sixth",         "Minor",
        "Suspended fourth",    "Added ninth",
        "Dominant seventh",    "Diminished",
        "Minor seventh",       "User chord",
        "Major seventh",       "Augmented",
        "Build a chord",       "Pattern chords",
        "Pattern chord roots", "Pattern chord tones",
    };
    switch (control) {
    case TK_CTL_ORDER:
        return order[value];
    case TK_CTL_RESET:
        return reset[value];
    case TK_CTL_CHORD:
        return chord[value];
    default:
        return 0;
    }
}

static uint8_t *parameter_set(uint8_t *view, uint32_t parameter)
{
    const uint8_t *vt = (const uint8_t *)(uintptr_t)word(view, 0);
    uint8_t *(*access)(uint8_t *, uint32_t, int32_t) =
        (void *)(uintptr_t)word(vt, VIEW_PARAMETER_ACCESSOR);
    return access(view, parameter, -1);
}

static bool write_track_retrig(uint8_t *view, uint8_t track, bool enabled)
{
    uint8_t *set = parameter_set(view, PARAMETER_RTRG);
    if (!set)
        return false;
    const uint8_t *vt = (const uint8_t *)(uintptr_t)word(set, 0);
    int32_t (*read)(uint8_t *, uint32_t) = (void *)(uintptr_t)word(vt, PARAMETER_READ);
    void (*write)(uint8_t *, uint32_t, int32_t, uint32_t, uint32_t) =
        (void *)(uintptr_t)word(vt, PARAMETER_WRITE);
    int32_t value = enabled ? 0x100 : 0;
    /* Use the native track setter and its change notification. Its last
     * argument enables additional live writes to a step, not the default. */
    if (read(set, PARAMETER_RTRG) != value)
        write(set, PARAMETER_RTRG, value, track, 0);
    tk_trig_focus_touch(view + FOCUS_TRACKER, 0);
    dk_fw_view_invalidate(view);
    return true;
}

static bool draw_widget(uint8_t *view, uint8_t *bitmap, unsigned encoder, int x, int y,
                        const TrigCell *cell, int value)
{
    unsigned parameter;
    switch (cell->control) {
    case TK_CTL_ARP:
    case TK_CTL_POLY:
        parameter = PARAMETER_RTRG;
        break;
    case TK_CTL_RATE:
        /* 1/1 through 1/80 use the same ordinal as stock RTRG. The two
         * quarter-note divisions are unique to ARP. */
        if (value >= TK_RATE_7Q)
            return false;
        parameter = PARAMETER_RATE;
        break;
    case TK_CTL_GATE:
    case TK_CTL_SWING:
    case TK_CTL_STRUM:
        parameter = PARAMETER_CFADE;
        value = ((value - cell->low) * 127) / (cell->high - cell->low);
        break;
    default:
        return false;
    }

    /* Generic native parameter drawing on TRIG and SRC both use this view
     * accessor and an animation slot for the encoder. Pass our value directly
     * to the paint virtual so the firmware never edits its template parameter. */
    uint8_t *a = parameter_set(view, parameter);
    if (!a)
        return false;
    const uint8_t *av = (const uint8_t *)(uintptr_t)word(a, 0);
    void (*draw)(uint8_t *, uint32_t, int32_t, uint32_t, uint8_t *, uint8_t *, int32_t, int32_t) =
        (void *)(uintptr_t)word(av, PARAMETER_DRAW_CONTROL);
    /* Stock switch, RATE, and encoder graphics share this x origin, the cell's. */
    draw(a, parameter, value << 8, 0, view + CONTROL_STATE + CONTROL_STATE_SIZE * encoder, bitmap,
         x, y + 7);
    return true;
}

static uint32_t keyboard_pitches(uint8_t track)
{
    uint16_t held = 0;
    uint16_t sounding = tk_trig_pitch_display ? tk_trig_pitch_display(track, &held) : 0;
    return ((uint32_t)sounding << 16) | held;
}

/* One octave of keys from `left`, its lowest row at `bottom`: a sounding note has a block
 * and a held one a dot. The narrow one is half as wide. */
static void draw_octave(uint8_t *bitmap, int left, int bottom, bool narrow, uint16_t sounding,
                        uint16_t held)
{
    static const uint8_t white[] = {0, 2, 4, 5, 7, 9, 11};
    static const uint8_t black[] = {1, 3, 6, 8, 10};
    static const uint8_t gap[] = {0, 1, 3, 4, 5};
    int key = narrow ? 3 : 6, right = left + 7 * key, top = bottom + 14;
    dk_fw_draw_fill_rect(bitmap, left, bottom, right, top, 1);
    for (unsigned i = 0; i < sizeof white; ++i) {
        int x = left + key * (int)i;
        uint16_t mask = (uint16_t)(1u << white[i]);
        dk_fw_draw_fill_rect(bitmap, x, bottom, x, top, 0);
        if (sounding & mask)
            dk_fw_draw_fill_rect(bitmap, x + (narrow ? 1 : 2), bottom + 1, x + (narrow ? 2 : 4),
                                 bottom + 5, 0);
        else if (held & mask)
            dk_fw_draw_fill_rect(bitmap, x + key / 2, bottom + 2, x + key / 2, bottom + 2, 0);
    }
    dk_fw_draw_fill_rect(bitmap, right, bottom, right, top, 0);
    for (unsigned i = 0; i < sizeof black; ++i) {
        int x = left + key * gap[i] + (narrow ? 2 : 4);
        uint16_t mask = (uint16_t)(1u << black[i]);
        dk_fw_draw_fill_rect(bitmap, x, bottom + 7, x + (narrow ? 1 : 3), top, 0);
        if (sounding & mask)
            dk_fw_draw_fill_rect(bitmap, x + !narrow, bottom + 8, x + (narrow ? 0 : 2), bottom + 12,
                                 1);
        else if (held & mask)
            dk_fw_draw_fill_rect(bitmap, x + !narrow, bottom + 8, x + !narrow, bottom + 8, 1);
    }
}

/* The keys of the KEYS page, with the held and sounding notes. A track that follows the
 * pattern's chords has the narrow one, in cell F beside its OCT. */
static void draw_keyboard(uint8_t *bitmap, uint32_t pitches, bool narrow)
{
    draw_octave(bitmap, narrow ? 48 : 25, 7, narrow, (uint16_t)(pitches >> 16), (uint16_t)pitches);
}

/* The manager's drawable suffix omits covered views. Do not retain a
 * pointer to a TRIG view that the stock firmware can destroy. */
static uint8_t *visible_trig(uint8_t track, uint32_t page)
{
    uint8_t *brain = dk_fw_view_brain_instance();
    uint8_t *manager = brain ? dk_fw_view_brain_view_manager(brain) : NULL;
    if (!manager)
        return NULL;
    uint8_t *sentinel = manager + 0x14;
    uint8_t *node = (uint8_t *)(uintptr_t)word(manager, 0x1c);
    for (unsigned n = 0; n < 32 && node && node != sentinel;
         ++n, node = (uint8_t *)(uintptr_t)word(node, 0)) {
        uint8_t *view = (uint8_t *)(uintptr_t)word(node, 8);
        if (!view || view[0x30])
            continue;
        const uint8_t *vtable = (const uint8_t *)(uintptr_t)word(view, 0);
        if (vtable && word(vtable, 16) == (uint32_t)(uintptr_t)tk_trig_draw &&
            word(view, PAGE_INDEX) == page && current_track(view) == track)
            return view;
    }
    return NULL;
}

uint8_t tk_chord_view_track(void)
{
    return chord_track < TK_TRACKS && visible_trig(chord_track, chord_page) ? chord_track
                                                                            : TK_TRACKS;
}

uint16_t tk_chord_view_scale(uint8_t track)
{
    return track == chord_track ? (chord_selected_slot ? 0xfffu : chord_scale) : 0;
}

uint8_t tk_chord_view_type(uint8_t track)
{
    return track == chord_track ? chord_cached_type : TK_BUILD_AUTO;
}

bool tk_chord_view_memories(uint8_t track)
{
    return track == chord_track && chord_memory_bank;
}

int tk_chord_memory_led(uint8_t slot)
{
    if (chord_selected_slot == slot + 1u)
        return 0x71;
    return (chord_slots & (1u << slot)) ? 0x41 : 0x01;
}

static bool read_build(uint8_t track, TkBuild *build, int *root, TkRecipe *voiced)
{
    if (!tk_trig_build_display(track, build, root, voiced))
        return false;
    if (!build->key && build->type == TK_BUILD_AUTO)
        build->type = TK_BUILD_MAJ;
    /* The type keys show the quality the KEY gave the chord last played. */
    chord_cached_type = build->type == TK_BUILD_AUTO ? tk_recipe_type(voiced) : build->type;
    chord_slots = tk_trig_memories(track, &chord_selected_slot);
    if (chord_cached_key != build->key) {
        chord_cached_key = build->key;
        chord_scale = tk_build_scale(build->key);
    }
    return true;
}

static uint32_t chord_display_key(TkBuild build, int root, const TkRecipe *voiced)
{
    uint32_t key = ((uint32_t)build.type << 17) | ((uint32_t)build.extension << 14) |
                   ((uint32_t)build.key << 9) | ((uint32_t)(build.inversion + 3) << 6);
    key = key * 257u + (uint32_t)(root + 1);
    for (uint8_t i = 0; i < voiced->count; ++i)
        key = key * 257u + (uint32_t)(voiced->notes[i].interval + 128);
    return key * 257u + ((uint32_t)chord_slots << 4) + chord_selected_slot +
           (chord_memory_bank ? 256u : 0);
}

/* Names the chord and returns the end of the name. */
static char *chord_name(char name[12], TkBuild build, uint8_t root, const TkRecipe *voiced)
{
    char *out = pitch_class_name(name, root % 12u);
    if (voiced->count > 1) {
        /* A narrow backend may drop chord tones. Use the complete spelling
         * for a two-note chord and the admitted pitches for a fuller one. */
        TkRecipe full = voiced->count <= 2
                            ? tk_build_chord(build, (uint8_t)(48 + root % 12u), TK_BUILD_NOTES)
                            : *voiced;
        uint16_t intervals = 0;
        for (uint8_t i = 0; i < full.count; ++i)
            intervals |= (uint16_t)(1u << ((full.notes[i].interval + 12 * 128) % 12));
        const bool dim = (intervals & 0x48u) == 0x48u;
        const bool ninth = (intervals & 0x6u) != 0;
        const bool seventh = (intervals & (1u << 10)) != 0;
        const bool major_seventh = (intervals & (1u << 11)) != 0;
        const char *quality = "";
        if (dim)
            quality = seventh ? "m" : "dim";
        else if (intervals & (1u << 3))
            quality = "m";
        else if (intervals & (1u << 5))
            quality = "sus";
        else if (intervals & (1u << 8))
            quality = "aug";
        const char *extension = "";
        if (major_seventh)
            extension = ninth ? "maj9" : "maj7";
        else if (seventh)
            extension = ninth ? (dim ? "9b5" : "9") : (dim ? "7b5" : "7");
        else if (ninth)
            extension = "add9";
        else if (intervals & 0x300u)
            extension = "6";
        while (*quality)
            *out++ = *quality++;
        while (*extension)
            *out++ = *extension++;
    }
    *out = 0;
    return out;
}

static void draw_build_inversion(uint8_t *bitmap, uint8_t *font, int x, int y, int inversion)
{
    if (inversion == TK_BUILD_AUTO_INV)
        dk_fw_text_draw_box(bitmap, font, x, y, 1, 0, 0, "AUTO");
    else
        dk_fw_text_draw_box(bitmap, font, x, y, 1, 0, 0, inversion ? "%+d" : "%d", inversion);
}

static void draw_chord(uint8_t *bitmap, uint8_t *font, uint8_t track)
{
    TkBuild build;
    int root;
    TkRecipe voiced;
    if (!read_build(track, &build, &root, &voiced))
        return;
    static const char *const labels[] = {"TYPE", "EXT", "VOIC", "KEY"};
    // The key name can include an accidental and needs more room.
    static const uint8_t control_x[] = {34, 57, 80, 106};
    char track_name[4];
    *track_label(track_name, track) = 0;
    dk_fw_text_draw_box(bitmap, font, 25, 45, 0, 0, 0, chord_memory_bank ? "MEMORY %s" : "CHORD %s",
                        track_name);
    if (chord_selected_slot)
        dk_fw_text_draw_box(bitmap, font, 121, 45, 2, 0, 0, "M%d", (int)chord_selected_slot);
    if (root >= 0) {
        char name[12], pitches[24], *out = pitches;
        if (!chord_selected_slot) {
            chord_name(name, build, (uint8_t)root, &voiced);
            dk_fw_text_draw_box(bitmap, font, 121, 45, 2, 0, 0, "%s", name);
        }
        for (uint8_t i = 0; i < voiced.count && i < TK_BUILD_NOTES; ++i) {
            if (i)
                *out++ = ' ';
            out = tk_trig_pitch_name(out, (uint8_t)(root + voiced.notes[i].interval));
        }
        *out = 0;
        dk_fw_text_draw_box(bitmap, font, 73, 34, 1, 0, 0, "%s", pitches);
    } else {
        char octave[5];
        *tk_trig_pitch_name(octave, tk_chord_view_root_base(track)) = 0;
        dk_fw_text_draw_box(bitmap, font, 73, 34, 1, 0, 0, "ROOT %s OR MIDI", octave);
    }
    for (unsigned i = 0; i < 4; ++i)
        dk_fw_text_draw_box(bitmap, font, control_x[i], 24, 1, 0, 0, "%s", labels[i]);
    dk_fw_text_draw_box(bitmap, font, control_x[0], 17, 1, 0, 0, "%s", chord_types[build.type]);
    dk_fw_text_draw_box(bitmap, font, control_x[1], 17, 1, 0, 0, "%s",
                        chord_extensions[build.extension]);
    draw_build_inversion(bitmap, font, control_x[2], 17, build.inversion);
    char key[8] = "OFF";
    if (build.key) {
        unsigned pc = (build.key - 1) % 12u;
        char *out = pitch_class_name(key, pc);
        memcpy(out, build.key >= TK_BUILD_MINOR_C ? " MIN" : " MAJ", 5);
    }
    dk_fw_text_draw_box(bitmap, font, control_x[3], 17, 1, 0, 0, "%s", key);
    // The native label font is wider than a pad cell when the number and
    // name share a line. Keep the number above the highlighted name.
    for (unsigned i = 0; i < 4; ++i) {
        int x = 36 + 24 * (int)i;
        dk_fw_text_draw_box(bitmap, font, x, 9, 1, 0, 0, "%d", (int)i + 13);
        bool selected;
        if (chord_memory_bank) {
            dk_fw_text_draw_box(bitmap, font, x, 1, 1, 0, 0, "M%d", (int)i + 1);
            if (chord_slots & (1u << i))
                dk_fw_draw_fill_rect(bitmap, x - 3, 0, x + 3, 0, 1);
            selected = chord_selected_slot == i + 1u;
        } else {
            dk_fw_text_draw_box(bitmap, font, x, 1, 1, 0, 0, "%s", chord_types[TK_BUILD_DIM + i]);
            selected = !chord_selected_slot && build.type == TK_BUILD_DIM + i;
        }
        if (selected)
            dk_fw_draw_fill_rect(bitmap, x - 11, 0, x + 11, 7, -1);
    }
    chord_frame = chord_display_key(build, root, &voiced);
}

uint8_t tk_prog_view_track(void)
{
    return progression.track < TK_TRACKS && visible_trig(progression.track, progression.page)
               ? progression.track
               : TK_TRACKS;
}

uint8_t tk_prog_view_step(void)
{
    return tk_prog_view_track() < TK_TRACKS ? progression.step : TK_STEPS;
}

void tk_prog_view_close(void)
{
    progression.track = TK_TRACKS;
    progression.learning = progression.recording = progression.gesture = false;
}

void tk_prog_view_reset(void)
{
    tk_prog_view_close();
    progression.step = 0;
}

/* LEARN and REC both take the pads and the routed keyboard as note input. */
static bool progression_input(void)
{
    return progression.learning || progression.recording;
}

bool tk_prog_view_learning(uint8_t track)
{
    return progression_input() && track < TK_TRACKS && tk_prog_view_track() == track;
}

/* REC notes also sound on the editor's track, as single tones. */
bool tk_prog_view_recording(uint8_t track)
{
    return progression.recording && track < TK_TRACKS && tk_prog_view_track() == track;
}

static void progression_redraw(void)
{
    uint8_t *view = visible_trig(progression.track, progression.page);
    if (view)
        dk_fw_view_invalidate(view);
}

static int clamp(int value, int low, int high)
{
    return value < low ? low : value > high ? high : value;
}

/* A pattern chord is a root note and a voicing: each track gives the octave it
 * sounds in. The stored octave only has to hold every note of the voicing in the
 * MIDI range, so a root out of range moves by octaves and keeps its note. */
static void progression_set_root(int root)
{
    int low = 0, high = 127;
    if (progression.voicing.count) {
        int first = progression.voicing.intervals[0];
        int last = progression.voicing.intervals[progression.voicing.count - 1u];
        if (first < 0)
            low = -first;
        if (last > 0)
            high -= last;
    }
    while (root > high && root - 12 >= low)
        root -= 12;
    while (root < low && root + 12 <= high)
        root += 12;
    progression.root = (uint8_t)clamp(root, low, high);
}

/* The root `steps` notes on, round the twelve notes or the notes of `scale`, in its octave. */
static int progression_root_step(int root, int32_t steps, uint16_t scale)
{
    int note = root % 12, direction = steps < 0 ? -1 : 1;
    for (int32_t n = steps < 0 ? -steps : steps; n; --n)
        do
            note = (note + direction + 12) % 12;
        while (!(scale & (1u << note)));
    return root - root % 12 + note;
}

static bool progression_diatonic(void)
{
    return progression.build && progression.shape.type == TK_BUILD_AUTO && progression.shape.key;
}

static uint16_t progression_scale(void)
{
    return tk_build_scale(progression.key <= TK_BUILD_LAST_KEY ? progression.key : 0);
}

/* The type one key builds, as in the chord builder: a latched TRIG 13–16, else the
 * chord of the scale degree on a track with a KEY, else major. */
static uint8_t progression_type(void)
{
    if (progression.type)
        return progression.type;
    return progression.key && progression.key <= TK_BUILD_LAST_KEY ? TK_BUILD_AUTO : TK_BUILD_MAJ;
}

static void progression_build(void)
{
    progression.build = true;
    uint8_t base = 60;
    if (progression_diatonic()) {
        /* AUTO takes its quality from the scale degree, so the root stays in the key. */
        uint16_t scale = tk_build_scale(progression.shape.key);
        while (progression.root < 127 && !(scale & (1u << (progression.root % 12u))))
            ++progression.root;
        base = (uint8_t)(60u + progression.root % 12u);
    }
    TkRecipe notes = tk_build_chord(progression.shape, base, TK_BUILD_NOTES);
    progression.voicing = (TkChordMemory){.count = notes.count};
    for (uint8_t i = 0; i < notes.count; ++i)
        progression.voicing.intervals[i] = notes.notes[i].interval;
    progression_set_root(progression.root);
}

static uint16_t recipe_classes(const TkRecipe *notes)
{
    uint16_t classes = 0;
    for (uint8_t i = 0; i < notes->count; ++i)
        classes |= (uint16_t)(1u << ((notes->notes[i].interval + 132) % 12));
    return classes;
}

static const uint8_t recognised_types[] = {TK_BUILD_MAJ, TK_BUILD_MIN, TK_BUILD_DIM, TK_BUILD_SUS};

/* Only the notes of a chord are stored. Find the builder shape that gives exactly
 * these notes, so that TYPE, EXT and VOIC go on from the saved chord. */
static void progression_recognise(void)
{
    static const int8_t inversions[] = {0, 1, -1, 2, -2, 3, -3};
    const TkChordMemory *voicing = &progression.voicing;
    progression.build = false;
    for (uint8_t t = 0; t < sizeof recognised_types; ++t)
        for (uint8_t extension = TK_BUILD_TRI; extension <= TK_BUILD_9; ++extension)
            for (uint8_t i = 0; i < sizeof inversions; ++i) {
                TkBuild shape = {.type = recognised_types[t],
                                 .extension = extension,
                                 .inversion = inversions[i]};
                TkRecipe notes = tk_build_chord(shape, 60, TK_BUILD_NOTES);
                if (notes.count != voicing->count)
                    continue;
                uint8_t same = 0;
                while (same < notes.count && notes.notes[same].interval == voicing->intervals[same])
                    ++same;
                if (same == notes.count) {
                    progression.shape = shape;
                    progression.build = true;
                    return;
                }
            }
}

/* Notes arrive in finger order. Keep their pitches and name the chord from the
 * lowest note that spells a builder chord, or from the lowest note. */
static void progression_find_root(void)
{
    TkChordMemory *voicing = &progression.voicing;
    uint8_t found = 0;
    for (uint8_t candidate = 0; candidate < voicing->count && !found; ++candidate) {
        uint16_t classes = 0;
        for (uint8_t i = 0; i < voicing->count; ++i)
            classes |=
                (uint16_t)(1u << ((voicing->intervals[i] - voicing->intervals[candidate] + 264) %
                                  12));
        for (uint8_t t = 0; t < sizeof recognised_types && !found; ++t)
            for (uint8_t extension = TK_BUILD_TRI; extension <= TK_BUILD_9 && !found; ++extension) {
                TkBuild shape = {.type = recognised_types[t], .extension = extension};
                TkRecipe notes = tk_build_chord(shape, 60, TK_BUILD_NOTES);
                if (voicing->count > 1 && recipe_classes(&notes) == classes)
                    found = (uint8_t)(candidate + 1u);
            }
    }
    int shift = voicing->count ? voicing->intervals[found ? found - 1u : 0] : 0;
    if (!shift)
        return;
    progression.root = (uint8_t)(progression.root + shift);
    for (uint8_t i = 0; i < voicing->count; ++i)
        voicing->intervals[i] = (int8_t)(voicing->intervals[i] - shift);
}

static bool progression_commit(void)
{
    if (!progression.voicing.count ||
        !tk_trig_progression_write(progression.step, progression.root, &progression.voicing))
        return false;
    progression.dirty = false;
    progression.saved = true;
    /* A saved chord has a fixed quality: ROOT now transposes it. */
    progression_recognise();
    return true;
}

static void progression_select(uint8_t step)
{
    progression.step = step;
    progression.learning = progression.dirty = progression.gesture = false;
    progression.key = tk_trig_progression_key(progression.track);
    progression.saved =
        tk_trig_progression_read(step, true, &progression.root, &progression.voicing);
    if (progression.saved ||
        tk_trig_progression_read(step, false, &progression.root, &progression.voicing)) {
        progression_recognise();
        return;
    }
    /* Before the first change: the tonic chord of the track's KEY, or a major triad. */
    uint8_t key = progression.key <= TK_BUILD_LAST_KEY ? progression.key : 0;
    progression.shape = (TkBuild){.type = key ? TK_BUILD_AUTO : TK_BUILD_MAJ, .key = key};
    progression.root =
        (uint8_t)(tk_chord_view_root_base(progression.track) + (key ? (key - 1u) % 12u : 0u));
    progression_build();
}

/* Leaving a step keeps its edited chord. NO closes the editor without saving. */
static bool progression_move(uint8_t step)
{
    if (progression.dirty && progression.voicing.count && !progression_commit()) {
        dk_fw_window_toast(dk_fw_window_ui_states(), "%s", "CHORDS FULL");
        return false;
    }
    progression_select(step);
    return true;
}

static void open_progression(uint8_t *view, uint8_t track, uint32_t page, bool from_builder)
{
    TkBuild shape = {.type = TK_BUILD_MAJ};
    TkRecipe voiced = {0};
    int root = -1;
    bool capture = from_builder && tk_trig_build_display(track, &shape, &root, &voiced) &&
                   root >= 0 && voiced.count;
    tk_chord_view_close();
    trace.use = false;
    progression.track = track;
    progression.page = (uint8_t)page;
    progression.recording = false;
    progression.playhead = -1;
    progression.shape = (TkBuild){.type = TK_BUILD_MAJ};
    progression_select(progression.step);
    if (capture) {
        progression.voicing = (TkChordMemory){.count = voiced.count};
        for (uint8_t i = 0; i < voiced.count; ++i)
            progression.voicing.intervals[i] = voiced.notes[i].interval;
        progression.root = (uint8_t)root;
        progression_recognise();
        progression.dirty = true;
    }
    dk_fw_view_invalidate(view);
}

/* The playing step and the pattern length (in the high byte), or -1 while stopped. */
static int progression_now(void)
{
    int now = tk_trig_progression_now();
    progression.playhead = (int16_t)(now < 0 ? -1 : now & 0xff);
    return now;
}

/* A recorded chord lands on the nearest grid line, so a chord played a little
 * early still changes on the beat. Past the end it belongs to the first step. */
static uint8_t progression_record_step(void)
{
    int now = progression_now();
    if (now < 0)
        return progression.step;
    unsigned length = (unsigned)now >> 8, step = (unsigned)now & 0xffu, grid = progression.grid;
    if (!length || length > TK_STEPS)
        length = TK_STEPS;
    unsigned target = (step + grid / 2u) / grid * grid;
    return (uint8_t)(target < length ? target : 0);
}

bool tk_prog_view_note(uint8_t track, uint8_t pitch)
{
    if (!tk_prog_view_learning(track))
        return false;
    if (pitch & 0x80u) { /* A key was released. */
        if (progression.held)
            --progression.held;
        return true;
    }
    /* A key played after all were released starts another chord. */
    bool fresh = !progression.held;
    if (progression.held < 255)
        ++progression.held;
    TkChordMemory *notes = &progression.voicing;
    if (progression.recording) {
        uint8_t target = progression_record_step();
        uint32_t now = dkrt_blocks();
        if (fresh || !progression.gesture || target != progression.step ||
            now - progression.gesture_time >= PROG_GESTURE_BLOCKS) {
            progression.step = target;
            fresh = true;
        }
        progression.gesture = true;
        progression.gesture_time = now;
    }
    if (fresh) {
        *notes = (TkChordMemory){0};
        progression.lone = 0;
    }
    uint8_t key = progression.key <= TK_BUILD_LAST_KEY ? progression.key : 0;
    if (!notes->count) {
        /* One key builds a chord on that root, as in the chord builder. */
        progression.lone = (uint8_t)(pitch + 1u);
        progression.root = pitch;
        progression.shape.type = progression_type();
        progression.shape.key = key;
        progression_build();
        progression.dirty = true;
        if (progression.recording && !progression_commit())
            dk_fw_window_toast(dk_fw_window_ui_states(), "%s", "CHORDS FULL");
        progression_redraw();
        return true;
    }
    if (progression.lone) {
        /* A second key: the chord is the played notes themselves. */
        progression.root = (uint8_t)(progression.lone - 1u);
        *notes = (TkChordMemory){.count = 1};
        progression.lone = 0;
    }
    if (!notes->count)
        progression.root = pitch;
    int interval = (int)pitch - progression.root;
    uint8_t i = 0;
    while (i < notes->count && notes->intervals[i] < interval)
        ++i;
    if (i < notes->count && notes->intervals[i] == interval)
        return true;
    if (notes->count == TK_BUILD_NOTES || interval < -127 || interval > 127) {
        dk_fw_window_toast(dk_fw_window_ui_states(), "%s", "CHORD FULL");
        return true;
    }
    for (uint8_t j = notes->count; j > i; --j)
        notes->intervals[j] = notes->intervals[j - 1u];
    notes->intervals[i] = (int8_t)interval;
    ++notes->count;
    progression.build = false;
    progression_find_root();
    progression.dirty = true;
    if (progression.recording && !progression_commit())
        dk_fw_window_toast(dk_fw_window_ui_states(), "%s", "CHORDS FULL");
    progression_redraw();
    return true;
}

/* LEARN: the pads and the routed keyboard give notes. The chord in hand stays
 * until the first note replaces it. */
static void progression_learn(void)
{
    progression.learning = !progression.learning;
    progression.recording = false;
    progression.held = progression.lone = progression.type = 0;
}

/* The pages of the edited pattern, sixteen steps each, as the sequencer counts them. */
static unsigned progression_pages(void)
{
    int length = tk_trig_progression_edit(TK_PROG_LENGTH, 0, 0);
    return length > 0 && length <= TK_STEPS ? ((unsigned)length + 15u) / 16u : TK_STEPS / 16u;
}

/* TRIG 1–16, 16 for PAGE and 17 for KEYBOARD, which opens the note keys as E
 * does. */
bool tk_prog_view_pad(uint8_t index)
{
    uint8_t track = tk_prog_view_track();
    if (track >= TK_TRACKS)
        return false;
    if (index == 17) {
        progression_learn();
        progression_redraw();
        return true;
    }
    if (index > 16)
        return false;
    if (progression_input() && index < 16) {
        if (index < 12) {
            tk_prog_view_note(track, (uint8_t)(tk_chord_view_root_base(track) + index));
        } else {
            /* A type key latches as in the chord builder: it also changes the
             * chord a single key gave, and the same key again clears it. */
            uint8_t type = (uint8_t)(TK_BUILD_DIM + index - 12u);
            progression.type = progression.type == type ? 0 : type;
            if (progression.lone) {
                progression.root = (uint8_t)(progression.lone - 1u);
                progression.shape.type = progression_type();
                progression_build();
                progression.dirty = true;
                if (progression.recording && !progression_commit())
                    dk_fw_window_toast(dk_fw_window_ui_states(), "%s", "CHORDS FULL");
            }
            progression_redraw();
        }
    } else {
        uint8_t bank = progression.step / 16u;
        if (index == 16) /* PAGE goes round the pages of the pattern, as in GRID RECORDING. */
            progression_move((uint8_t)(16u * ((bank + 1u) % progression_pages())));
        else
            progression_move((uint8_t)(16u * bank + index));
        progression_redraw();
    }
    return true;
}

/* The type TRIG 13–16 show as in use: the latched one, else the quality of the
 * chord in hand, else the type one key builds. */
static uint8_t progression_shown_type(void)
{
    TkRecipe chord = {.count = progression.voicing.count};
    for (uint8_t i = 0; i < chord.count; ++i)
        chord.notes[i].interval = progression.voicing.intervals[i];
    uint8_t type = progression.type ? progression.type : tk_recipe_type(&chord);
    return type == TK_BUILD_AUTO ? progression_type() : type;
}

int tk_prog_view_led(uint32_t logical)
{
    if (logical < LED_TRIG || logical >= LED_PAGE + TK_STEPS / 16u ||
        tk_prog_view_track() >= TK_TRACKS)
        return -1;
    uint8_t bank = progression.step / 16u;
    /* Read with each frame of lights, so that the step light moves with the sequencer's own. */
    int now = tk_trig_progression_now();
    int playhead = now < 0 ? -1 : now & 0xff;
    if (logical >= LED_PAGE) {
        /* The values of the sequencer in GRID RECORDING (finding 420): the page
         * shown, the other pages of the pattern, and the page that plays dark
         * on the second half of each beat. */
        unsigned page = logical - LED_PAGE;
        if (playhead >= 0 && (unsigned)playhead / 16u == page && (playhead & 2))
            return 0x02;
        return page == bank ? 0x21 : page < progression_pages() ? 0x0a : 0x02;
    }
    uint8_t index = (uint8_t)(logical - LED_TRIG);
    if (progression_input()) {
        /* The same lights as the chord builder (tk_picker_led): the notes of the
         * KEY on TRIG 1–12, the four types on TRIG 13–16 with the one in use bright. */
        if (index >= 12)
            return progression_shown_type() == TK_BUILD_DIM + index - 12u ? 0x71 : 0x72;
        unsigned note = (tk_chord_view_root_base(progression.track) + index) % 12u;
        return progression_scale() & (1u << note) ? 0x41 : 0x01;
    }
    uint8_t step = (uint8_t)(16u * bank + index);
    /* The sequencer's red step light (0x11) passes over the other lights while it runs. */
    if (step == playhead)
        return 0x11;
    if (step == progression.step)
        return 0x71;
    uint8_t root;
    TkChordMemory voicing;
    return tk_trig_progression_read(step, true, &root, &voicing) ? 0x41 : 0x01;
}

/* The name of the chord the progression gives at this step, and a tag that changes with it. */
static uint16_t progression_chord_name(char name[12], uint8_t step)
{
    uint8_t root;
    TkChordMemory voicing;
    name[0] = 0;
    if (step >= TK_STEPS || !tk_trig_progression_read(step, false, &root, &voicing))
        return 0;
    TkRecipe notes = {.count = voicing.count};
    for (uint8_t i = 0; i < voicing.count; ++i)
        notes.notes[i].interval = voicing.intervals[i];
    chord_name(name, (TkBuild){.type = TK_BUILD_MAJ}, root, &notes);
    return (uint16_t)(0x8000u | (recipe_classes(&notes) << 4 & 0x7ff0u) | root % 12u);
}

static uint16_t keys_chord_name(char name[12])
{
    int now = tk_trig_progression_now();
    return progression_chord_name(name, (uint8_t)(now < 0 ? progression.step : now & 0xff));
}

/* What the keys give while LEARN or REC takes notes, drawn where the keys are
 * on the panel: two rows of eight, TRIG 1–8 above TRIG 9–16, twelve pixels a
 * key. A key that is lit has a bar with its name above it; any other key is a
 * dot. On TRIG 1–12 the name is the chord of the scale degree with a KEY, or
 * the note without one, and the root of the chord in hand is inverted. On
 * TRIG 13–16 it is the type in use, inverted while it is latched, as the chord
 * builder shows its type. */
static void draw_progression_keys(uint8_t *bitmap, uint8_t *font)
{
    uint8_t key = progression.key <= TK_BUILD_LAST_KEY ? progression.key : 0;
    uint8_t type = progression_shown_type();
    unsigned base = tk_chord_view_root_base(progression.track);
    uint16_t scale = tk_build_scale(key);
    for (unsigned i = 0; i < 16; ++i) {
        int x = 31 + 12 * (int)(i % 8u), y = i < 8 ? 36 : 25;
        unsigned note = (base + i) % 12u;
        if (i < 12 ? !(scale & (1u << note)) : type != TK_BUILD_DIM + i - 12u) {
            dk_fw_draw_fill_rect(bitmap, x - 1, y + 1, x + 1, y + 1, 1);
            continue;
        }
        dk_fw_draw_fill_rect(bitmap, x - 4, y, x + 4, y + 1, 1);
        char name[5], *out = name;
        bool chosen = progression.type;
        if (i >= 12) {
            out = (char *)memcpy(name, chord_types[type], 3) + 3;
            x += 2; /* Clear of a wide name on TRIG 12. */
        } else {
            char *plain = out = pitch_class_name(name, note);
            if (key) {
                TkRecipe notes = tk_build_chord((TkBuild){.type = TK_BUILD_AUTO, .key = key},
                                                (uint8_t)(60u + note), TK_BUILD_NOTES);
                uint16_t classes = recipe_classes(&notes);
                if ((classes & 0x48u) == 0x48u)
                    *out++ = 'o';
                else if (classes & 0x8u)
                    *out++ = 'm';
                else if (classes & 0x100u)
                    *out++ = '+';
            }
            /* A minor or diminished degree can have a major one on the next key: keep a gap. */
            x -= out != plain;
            chosen =
                progression.build && progression.voicing.count && progression.root % 12u == note;
        }
        *out = 0;
        /* Centred on the key, but kept inside the page at its edges. */
        int half = 5 * (int)(out - name) / 2 + 1;
        x = clamp(x, 23 + half, 121 - half);
        dk_fw_text_draw_box(bitmap, font, x, y + 3, 1, 0, 0, "%s", name);
        if (chosen)
            dk_fw_draw_fill_rect(bitmap, x - half, y + 3, x + half, y + 9, -1);
    }
}

static void draw_progression_list(uint8_t *bitmap, uint8_t *font)
{
    unsigned shown = 0;
    int cursor_x = -1, cursor_y = 0, playing_x = -1, playing_y = 0;
    for (unsigned step = 0; step < TK_STEPS && shown < 18; ++step) {
        uint8_t root;
        TkChordMemory voicing;
        if (!tk_trig_progression_read((uint8_t)step, true, &root, &voicing))
            continue;
        char name[12];
        progression_chord_name(name, (uint8_t)step);
        int x = 26 + 32 * (int)(shown / 6u), y = 36 - 7 * (int)(shown % 6u);
        dk_fw_text_draw_box(bitmap, font, x + 2, y, 0, 0, 0, "%d %s", (int)step + 1, name);
        if (step <= progression.step)
            cursor_x = x, cursor_y = y;
        if (progression.playhead >= 0 && step <= (unsigned)progression.playhead)
            playing_x = x, playing_y = y;
        ++shown;
    }
    if (!shown)
        dk_fw_text_draw_box(bitmap, font, 73, 22, 1, 0, 0, "%s", "NO CHORDS");
    if (cursor_x >= 0)
        dk_fw_draw_fill_rect(bitmap, cursor_x, cursor_y, cursor_x + 31, cursor_y + 6, -1);
    if (playing_x >= 0)
        dk_fw_draw_fill_rect(bitmap, playing_x, playing_y + 2, playing_x, playing_y + 4, -1);
}

/* CHORDS as a stock page: two rows of four cells, each caption under its cell. The top
 * row, encoders A to D, is the chord in hand: its notes on an octave of keys, then its name
 * and its step. The bottom row, E to H, has the stock switch and text cells. The list, and
 * the map of the keys while LEARN or REC takes notes, take the top row: the notes are then
 * named on a line with the step and the chord. */
static void draw_progression(uint8_t *view, uint8_t *bitmap, uint8_t *font)
{
    int step = progression.step + 1;
    bool map = progression_input() && !progression.list;
    TkRecipe notes = {.count = progression.voicing.count};
    uint16_t classes = 0;
    char name[12] = {0}, pitches[24], *out = pitches;
    for (uint8_t i = 0; i < notes.count; ++i) {
        notes.notes[i].interval = progression.voicing.intervals[i];
        /* Note names without an octave: the track that plays the chord gives it. */
        unsigned note = (unsigned)(progression.root + notes.notes[i].interval + 132) % 12u;
        classes |= (uint16_t)(1u << note);
        if (i)
            *out++ = ' ';
        out = pitch_class_name(out, note);
    }
    *out = 0;
    TkBuild shape = progression.build ? progression.shape : (TkBuild){.type = TK_BUILD_MAJ};
    unsigned chord = (unsigned)(chord_name(name, shape, progression.root, &notes) - name);
    const char *edited = progression.dirty ? "*" : "";
    if (map || progression.list) {
        /* One line of at most 18 characters, five pixels each, with a gap: the notes, then
         * the step and the chord. Beside a long chord the step goes first, then the notes. */
        unsigned named = (unsigned)(out - pitches), place = 2u + (step > 9) + (step > 99);
        chord += progression.dirty;
        bool both = named + chord <= 18u;
        if (both || !notes.count)
            dk_fw_text_draw_box(bitmap, font, 25, 46, 0, 0, 0, "%s", pitches);
        if (!notes.count)
            dk_fw_text_draw_box(bitmap, font, 121, 46, 2, 0, 0, "S%d", step);
        else if (both && named + place + chord > 18u)
            dk_fw_text_draw_box(bitmap, font, 121, 46, 2, 0, 0, "%s%s", name, edited);
        else
            dk_fw_text_draw_box(bitmap, font, 121, 46, 2, 0, 0, "S%d %s%s", step, name, edited);
        if (progression.list) {
            draw_progression_list(bitmap, font);
            return;
        }
        /* The steps are on the TRIG keys' lights, so the screen does not repeat them. */
        draw_progression_keys(bitmap, font);
    } else {
        /* The stock graphic rows of the top cells, 13 to 29, hold the keys and two lines. */
        draw_octave(bitmap, 25, 35, false, classes, 0);
        if (!notes.count)
            dk_fw_text_draw_box(bitmap, font, 97, 43, 1, 0, 0, "%s", "NO CHORD");
        else if (chord > 8) /* A long name keeps inside the page. */
            dk_fw_text_draw_box(bitmap, font, 121, 43, 2, 0, 0, "%s%s", name, edited);
        else
            dk_fw_text_draw_box(bitmap, font, 97, 43, 1, 0, 0, "%s%s", name, edited);
        dk_fw_text_draw_box(bitmap, font, 97, 35, 1, 0, 0, "STEP %d", step);
        /* A caption shows its value while its encoder turns or the page's key is held, as
         * a stock knob's does. EXT and VOIC have none on a chord that no TYPE gives. */
        static const char *const captions[] = {"ROOT", "TYPE", "EXT", "VOIC"};
        char root[5];
        *pitch_class_name(root, progression.root % 12u) = 0;
        const char *const values[] = {
            root,
            progression.build ? chord_types[progression.shape.type] : "USER",
            progression.build ? chord_extensions[progression.shape.extension] : "",
        };
        bool held = view[SHOW_VALUES] != 0;
        for (unsigned i = 0; i < 4; ++i) {
            int x = 33 + 26 * (int)i;
            bool value = (held || tk_trig_focus_active(view + FOCUS_TRACKER, i)) &&
                         (i < 2 || progression.build);
            if (!value)
                dk_fw_text_draw_box(bitmap, font, x, 27, 1, 0, 0, "%s", captions[i]);
            else if (i == 3)
                draw_build_inversion(bitmap, font, x, 27, progression.shape.inversion);
            else
                dk_fw_text_draw_box(bitmap, font, x, 27, 1, 0, 0, "%s", values[i]);
        }
    }
    static const char *const cells[] = {"LEARN", "MEM", "REC", "FILL"};
    static const TrigCell toggle = {.control = TK_CTL_POLY};
    for (unsigned i = 0; i < 4; ++i) {
        /* The stock cell, as on KEYS: its origin, its caption and its text graphic's rows. */
        int x = 24 + 26 * (int)i;
        dk_fw_text_draw_box(bitmap, font, x + 9, 0, 1, 0, 0, "%s", cells[i]);
        if (i == 1) {
            dk_fw_text_draw_box(bitmap, font, x + 9, 13, 1, 0, 0, "M%d",
                                (int)progression.memory + 1);
        } else if (i == 3) {
            /* What FILL writes a trig at: each change, or also every bar or beat. */
            dk_fw_text_draw_box(bitmap, font, x + 9, 13, 1, 0, 0, "%s",
                                progression.fill == 16  ? "BAR"
                                : progression.fill == 4 ? "BEAT"
                                                        : "CHNG");
        } else {
            bool on = i ? progression.recording : progression.learning;
            if (!draw_widget(view, bitmap, 4 + i, x, 0, &toggle, on))
                dk_fw_text_draw_box(bitmap, font, x + 9, 13, 1, 0, 0, "%s", on ? "ON" : "OFF");
        }
    }
}

void tk_trig_draw(uint8_t *view, uint8_t *bitmap)
{
    uint8_t track = current_track(view);
    bool active = update_pages(view, track);
    uint32_t page = word(view, PAGE_INDEX);
    tk_trig_stock_draw(view, bitmap);
    keys_track = TK_TRACKS;
    if (chord_track < TK_TRACKS && (!active || chord_track != track || chord_page != page))
        tk_chord_view_close();
    if (progression.track < TK_TRACKS &&
        (!active || progression.track != track || progression.page != page))
        tk_prog_view_close();
    if (!active || (page != ARP_PAGE && page != KEYS_PAGE))
        return;
    uint8_t *font = (uint8_t *)(uintptr_t)tk_trig_label_font;
    dk_fw_draw_fill_rect(bitmap, 23, 0, 122, 52, 0);
    if (progression.track == track) {
        draw_progression(view, bitmap, font);
        return;
    }
    if (chord_track == track) {
        draw_chord(bitmap, font, track);
        return;
    }
    bool held = view[SHOW_VALUES] != 0;
    int step = step_context(view);
    TkParams params;
    uint16_t locks;
    if (!read_controls(track, step, &params, &locks) || !tk_valid(&params))
        return;
    int inversion = 0;
    bool show_build_inversion = false;
    if (page == KEYS_PAGE) {
        if (step == -1 && params.chord == TK_CHORD_BUILD) {
            TkBuild build;
            TkRecipe voiced;
            int root;
            if (read_build(track, &build, &root, &voiced)) {
                show_build_inversion = true;
                inversion = build.inversion;
            }
        }
        keys_track = track;
        keys_pitches = keyboard_pitches(track);
        draw_keyboard(bitmap, keys_pitches, tk_chord_follows(params.chord));
        /* A following track shows the chord the progression gives now, as the caption of the free cell F. */
        keys_chord = step == -1 && tk_chord_follows(params.chord);
        if (keys_chord) {
            char name[12];
            keys_chord_tag = keys_chord_name(name);
            dk_fw_text_draw_box(bitmap, font, 59, 0, 1, 0, 0, "%s", name);
        }
    }
    for (unsigned i = 0; i < 8; ++i) {
        const TrigCell *cell = page_cell(page, i, &params);
        if (!cell->label)
            continue;
        /* the stock cell: its origin at 24 + 26 a column, its caption and text centred on 33 + 26 a column */
        int x = 24 + 26 * (int)(i % 4u);
        int y = i < 4 ? 27 : 0;
        int value = 0;
        bool parameter = tk_get_control(&params, cell->control, &value);
        bool locked = parameter && cell->control < TK_CTL_VOICES && (locks & (1u << cell->control));
        /* Only a knob's caption shows its value (held, locked or turned), as the stock pages: a switch, the RATE box and a
         * text value already show it, and keep their caption, as the stock LFO.T, NOTE and PROB. */
        bool knob = cell->control == TK_CTL_GATE || cell->control == TK_CTL_SWING ||
                    cell->control == TK_CTL_STRUM;
        bool values =
            parameter && knob && (held || locked || tk_trig_focus_active(view + FOCUS_TRACKER, i));
        if (cell->control == TK_CTL_VOICES && value > tk_trig_voice_capacity(track))
            value = tk_trig_voice_capacity(track);
        if (values)
            draw_value(bitmap, font, x + 9, y, cell, value);
        else
            dk_fw_text_draw_box(bitmap, font, x + 9, y, 1, 0, 0, "%s", cell->label);
        /* a text value on the stock text graphic's rows: 19 to 23 at the top, 46 to 50 at the bottom */
        if (show_build_inversion && cell->control == TK_CTL_VOICING)
            draw_build_inversion(bitmap, font, x + 9, y + 13, inversion);
        else if ((parameter && !draw_widget(view, bitmap, i, x, y, cell, value)) ||
                 (!parameter && tk_trig_open_pool))
            draw_value(bitmap, font, x + 9, y + 13, cell, value);
        if (locked)
            dk_fw_draw_fill_rect(bitmap, x, y + 6, i % 4u == 3 ? 122 : x + 22, y + 24, -1);
    }
}

void tk_trig_refresh_keys(void)
{
    if (progression.track < TK_TRACKS) {
        if ((++chord_poll & 7u) != 0)
            return;
        int16_t before = progression.playhead;
        progression_now();
        if (before != progression.playhead)
            progression_redraw();
        return;
    }
    if (chord_track < TK_TRACKS) {
        /* OLED updates need only a fraction of the audio task's tick rate. */
        if ((++chord_poll & 7u) != 0)
            return;
        uint8_t *view = visible_trig(chord_track, chord_page);
        TkBuild build;
        TkRecipe voiced;
        int root;
        if (!view || !read_build(chord_track, &build, &root, &voiced))
            tk_chord_view_close();
        if (view &&
            (chord_track >= TK_TRACKS || chord_frame != chord_display_key(build, root, &voiced)))
            dk_fw_view_invalidate(view);
        return;
    }
    if (keys_track >= TK_TRACKS)
        return;
    uint32_t pitches = keyboard_pitches(keys_track);
    bool renamed = false;
    if (keys_chord && (++chord_poll & 7u) == 0) {
        char name[12];
        renamed = keys_chord_name(name) != keys_chord_tag;
    }
    if (pitches == keys_pitches && !renamed)
        return;
    keys_pitches = pitches;
    uint8_t *view = visible_trig(keys_track, KEYS_PAGE);
    if (view)
        dk_fw_view_invalidate(view);
    else
        keys_track = TK_TRACKS;
}

static bool chord_view_matches(uint8_t *view, uint8_t track, uint32_t page, bool active)
{
    if (chord_track >= TK_TRACKS)
        return false;
    uint32_t editor = word(view, EDITOR);
    if (active && chord_track == track && chord_page == page &&
        (!editor || !tk_trig_stock_held(editor)))
        return true;
    tk_chord_view_close();
    dk_fw_view_invalidate(view);
    return false;
}

static int32_t discrete_delta(int32_t delta, uint8_t track, uint8_t page, uint8_t encoder,
                              uint8_t step)
{
    if (!trace.use || trace.track != track || trace.page != page || trace.encoder != encoder ||
        trace.step != step || (delta > 0 && trace.residue < 0) || (delta < 0 && trace.residue > 0))
        trace = (EncoderTrace){track, page, encoder, step, 0, true};
    delta += trace.residue;
    trace.residue = delta % 4;
    return delta / 4;
}

static bool progression_matches(uint8_t *view, uint8_t track, uint32_t page, bool active)
{
    if (progression.track >= TK_TRACKS)
        return false;
    if (active && progression.track == track && progression.page == page)
        return true;
    tk_prog_view_close();
    dk_fw_view_invalidate(view);
    return false;
}

static void progression_memory(void)
{
    TkChordMemory notes;
    if (!tk_trig_progression_memory(progression.track, progression.memory, &notes)) {
        dk_fw_window_toast(dk_fw_window_ui_states(), "%s", "EMPTY MEMORY");
        return;
    }
    progression.voicing = notes;
    progression_set_root(progression.root);
    progression.build = progression.learning = false;
    progression.dirty = true;
}

static uint8_t progression_turn(uint8_t *view, uint8_t *event, uint8_t knob)
{
    int32_t delta = clamp((int32_t)word(event, EVENT_VALUE), -64, 64);
    delta = discrete_delta(delta, progression.track, ALL_PAGES + 1, knob, progression.step);
    if (!delta)
        return 1;
    switch (knob) {
    case 1:
        /* A new chord on a track with a KEY walks the scale, each root with its own quality. */
        if (progression.key && !progression.saved && !progression.dirty) {
            progression.shape = (TkBuild){.type = TK_BUILD_AUTO, .key = progression.key};
            progression.build = true;
        }
        /* ROOT goes round the notes: a chord has no octave of its own. */
        if (progression_diatonic()) {
            uint16_t scale = tk_build_scale(progression.shape.key);
            if (scale & 0xfffu)
                progression.root =
                    (uint8_t)progression_root_step(progression.root, delta, scale & 0xfffu);
            progression_build();
        } else {
            progression_set_root(progression_root_step(progression.root, delta, 0xfffu));
        }
        break;
    case 2:
        progression.shape.type =
            (uint8_t)clamp(progression.shape.type + delta,
                           progression.key ? TK_BUILD_AUTO : TK_BUILD_DIM, TK_BUILD_SUS);
        progression.shape.key = progression.shape.type == TK_BUILD_AUTO ? progression.key : 0;
        progression_build();
        break;
    case 3:
        if (!progression.build)
            return 1;
        progression.shape.extension =
            (uint8_t)clamp(progression.shape.extension + delta, TK_BUILD_TRI, TK_BUILD_9);
        progression_build();
        break;
    case 4:
        if (!progression.build)
            return 1;
        progression.shape.inversion =
            (int8_t)clamp(progression.shape.inversion + delta, -TK_BUILD_MAX_INV, TK_BUILD_MAX_INV);
        progression_build();
        break;
    case 6:
        progression.memory = (uint8_t)clamp(progression.memory + delta, 0, TK_CHORD_MEMORIES - 1);
        progression_memory();
        dk_fw_view_invalidate(view);
        return 1;
    case 8: {
        /* FILL writes a trig at each change, or also on every bar or beat. */
        static const uint8_t every[] = {0, 16, 4};
        static const char *const names[] = {"FILL AT CHANGES", "FILL EVERY BAR", "FILL EVERY BEAT"};
        unsigned choice = progression.fill == 16 ? 1u : progression.fill == 4 ? 2u : 0u;
        choice = (unsigned)clamp((int)choice + (delta < 0 ? -1 : 1), 0, 2);
        progression.fill = every[choice];
        dk_fw_window_toast(dk_fw_window_ui_states(), "%s", names[choice]);
        return 1;
    }
    case 7: {
        /* The record grid in steps: a played chord moves to the nearest multiple. */
        int grid = progression.grid;
        for (int32_t n = delta < 0 ? -delta : delta; n; --n)
            grid = delta < 0 ? (grid > 1 ? grid / 2 : 1) : (grid < 16 ? grid * 2 : 16);
        progression.grid = (uint8_t)grid;
        dk_fw_window_toast(dk_fw_window_ui_states(), "REC GRID %d", grid);
        return 1;
    }
    default:
        return 1;
    }
    progression.learning = false;
    progression.dirty = true;
    tk_trig_focus_touch(view + FOCUS_TRACKER, knob - 1u);
    dk_fw_view_invalidate(view);
    return 1;
}

/* The step of the change before or after the cursor, or the cursor's own. */
static uint8_t progression_neighbour(int direction)
{
    for (int step = progression.step + direction; step >= 0 && step < TK_STEPS; step += direction) {
        uint8_t root;
        TkChordMemory voicing;
        if (tk_trig_progression_read((uint8_t)step, true, &root, &voicing))
            return (uint8_t)step;
    }
    return progression.step;
}

/* An edit of every chord. The edited step is saved first, so nothing shown is left out. */
static void progression_edit_all(uint8_t edit, int amount, const char *done)
{
    if (progression.dirty && progression.voicing.count)
        progression_commit();
    int result = tk_trig_progression_edit(edit, progression.step, amount);
    uint8_t step = edit == TK_PROG_NUDGE && result >= 0 ? (uint8_t)result : progression.step;
    if (edit != TK_PROG_COPY && (result > 0 || (edit == TK_PROG_NUDGE && !result)))
        progression_select(step);
    dk_fw_window_toast(dk_fw_window_ui_states(), "%s",
                       result > 0 || (edit == TK_PROG_NUDGE && !result) ? done
                       : result == 0                                    ? "NO CHORDS"
                                                                        : "NO ROOM");
}

static bool progression_key(uint8_t *view, uint32_t key, uint32_t flags)
{
    if (key != KEY_YES && key != KEY_NO && key != KEY_LEFT && key != KEY_RIGHT && key != KEY_UP &&
        key != KEY_DOWN && (key < FIRST_ENCODER_KEY || key >= FIRST_ENCODER_KEY + 8))
        return false;
    if (!(flags & 1u) || (flags & 8u))
        return true;
    if (key == KEY_UP || key == KEY_DOWN) {
        int direction = key == KEY_UP ? 1 : -1;
        if (flags & 2u)
            progression_edit_all(TK_PROG_ROTATE, direction * progression.grid, "CHORDS MOVED");
        else
            progression_edit_all(TK_PROG_TRANSPOSE, direction, "CHORDS TRANSPOSED");
        dk_fw_view_invalidate(view);
        return true;
    }
    if ((key == KEY_LEFT || key == KEY_RIGHT) && (flags & 2u)) {
        progression_edit_all(TK_PROG_NUDGE, key == KEY_LEFT ? -1 : 1, "CHORD MOVED");
        dk_fw_view_invalidate(view);
        return true;
    }
    if ((key == KEY_LEFT || key == KEY_RIGHT) && progression.list) {
        progression_move(progression_neighbour(key == KEY_LEFT ? -1 : 1));
        dk_fw_view_invalidate(view);
        return true;
    }
    if (key == KEY_NO) {
        if (flags & 2u) {
            if (tk_trig_progression_write(progression.step, 0, NULL))
                progression_select(progression.step);
        } else {
            progression_exit = (uint8_t)key;
        }
    } else if (key == KEY_YES) {
        if (progression_commit()) {
            progression.learning = false;
        } else {
            dk_fw_window_toast(dk_fw_window_ui_states(), "%s",
                               progression.voicing.count ? "CHORDS FULL" : "PLAY NOTES");
        }
    } else if (key == KEY_LEFT && progression.step) {
        progression_move((uint8_t)(progression.step - 1u));
    } else if (key == KEY_RIGHT && progression.step + 1u < TK_STEPS) {
        progression_move((uint8_t)(progression.step + 1u));
    } else if (key == FIRST_ENCODER_KEY) {
        if (!progression.voicing.count ||
            !tk_trig_progression_audition(progression.track, progression.root,
                                          &progression.voicing))
            dk_fw_window_toast(dk_fw_window_ui_states(), "%s", "AUDITION UNAVAILABLE");
    } else if (key == FIRST_ENCODER_KEY + 4) {
        progression_learn();
    } else if (key == FIRST_ENCODER_KEY + 5) {
        progression_memory();
    } else if (key == FIRST_ENCODER_KEY + 1) {
        progression.list = !progression.list;
    } else if (key == FIRST_ENCODER_KEY + 2) {
        progression_edit_all(TK_PROG_COPY, 0, "CHORDS COPIED");
    } else if (key == FIRST_ENCODER_KEY + 3) {
        progression_edit_all(TK_PROG_PASTE, 0, "CHORDS PASTED");
    } else if (key == FIRST_ENCODER_KEY + 6) {
        /* REC: a chord played while the pattern runs is saved where it was played. */
        if (progression.dirty && progression.voicing.count)
            progression_commit();
        progression.recording = !progression.recording;
        progression.learning = progression.gesture = false;
        progression.held = progression.lone = progression.type = 0;
    } else if (key == FIRST_ENCODER_KEY + 7) {
        const char *notice =
            progression.dirty && progression.voicing.count && !progression_commit() ? "CHORDS FULL"
            : tk_trig_progression_fill(progression.track, progression.fill) ? "FILLED EMPTY STEPS"
                                                                            : "FILL UNAVAILABLE";
        dk_fw_window_toast(dk_fw_window_ui_states(), "%s", notice);
    }
    dk_fw_view_invalidate(view);
    return true;
}

static uint8_t chord_turn(uint8_t *view, uint8_t track, uint8_t *event, uint8_t knob)
{
    if (knob > 4)
        return 1;
    TkBuild build;
    TkRecipe voiced;
    int root;
    if (!read_build(track, &build, &root, &voiced))
        return 1;
    int current, low, high;
    switch (knob) {
    case 1:
        if (build.key)
            return 1;
        current = build.type;
        low = TK_BUILD_DIM;
        high = TK_BUILD_SUS;
        break;
    case 2:
        current = build.extension;
        low = TK_BUILD_TRI;
        high = TK_BUILD_9;
        break;
    case 3:
        current = build.inversion;
        low = -TK_BUILD_MAX_INV;
        high = TK_BUILD_AUTO_INV;
        break;
    default:
        current = build.key;
        low = 0;
        high = TK_BUILD_LAST_KEY;
        break;
    }
    int32_t delta = (int32_t)word(event, EVENT_VALUE);
    if (delta > 64)
        delta = 64;
    if (delta < -64)
        delta = -64;
    if (!delta)
        return 1;
    int value = current + discrete_delta(delta, track, ALL_PAGES, knob, 0);
    if (value < low)
        value = low;
    if (value > high)
        value = high;
    if (value == current)
        return 1;
    switch (knob) {
    case 1:
        build.type = (uint8_t)value;
        break;
    case 2:
        build.extension = (uint8_t)value;
        break;
    case 3:
        build.inversion = (int8_t)value;
        break;
    default:
        build.key = (uint8_t)value;
        break;
    }
    if (tk_trig_build_write(track, &build)) {
        read_build(track, &build, &root, &voiced);
        dk_fw_view_invalidate(view);
    }
    return 1;
}

static bool action_for(uint32_t page, uint8_t key)
{
    return (page == ARP_PAGE && key == FIRST_ENCODER_KEY + 7 && tk_trig_open_notes) ||
           (page == KEYS_PAGE && ((key == FIRST_ENCODER_KEY + 1 && tk_trig_open_notes) ||
                                  (key == FIRST_ENCODER_KEY + 7 && tk_trig_open_pool)));
}

uint8_t tk_trig_key(uint8_t *view, uint8_t *event)
{
    uint8_t track = current_track(view);
    bool active = update_pages(view, track);
    uint32_t page = word(view, PAGE_INDEX), key = word(event, EVENT_NUMBER);
    uint32_t flags = word(event, EVENT_VALUE);
    bool prog_open = progression_matches(view, track, page, active);
    if (progression_exit == key && progression_exit && !(flags & 1u)) {
        progression_exit = 0;
        tk_prog_view_close();
        dk_fw_view_invalidate(view);
        return 1;
    }
    if (prog_open && progression_key(view, key, flags))
        return 1;
    bool chord_open = chord_view_matches(view, track, page, active);
    if (chord_exit_key == key && chord_exit_key && !(flags & 1u)) {
        chord_exit_key = 0;
        if (chord_open) {
            tk_chord_view_close();
            dk_fw_view_invalidate(view);
            if (key == KEY_RIGHT && tk_trig_open_notes)
                tk_trig_open_notes(track, -1);
        }
        return 1;
    }
    if (chord_open && (key == KEY_NO || key == KEY_RIGHT) && (flags & 1u) && !(flags & 2u)) {
        chord_exit_key = (uint8_t)key;
        return 1;
    }
    if (chord_open && key == KEY_LEFT && !(flags & 2u)) {
        if ((flags & 1u) && !(flags & 8u)) {
            chord_memory_bank = !chord_memory_bank;
            dk_fw_view_invalidate(view);
        }
        return 1;
    }
    if (chord_open && (key == KEY_UP || key == KEY_DOWN) && !(flags & 2u)) {
        if ((flags & 1u) && !(flags & 8u)) {
            uint32_t editor = keyboard_editor(track);
            uint8_t before = keyboard_root_base(editor);
            if (editor)
                tk_trig_keyboard_octave_step(editor, key == KEY_UP ? 1 : -1);
            uint8_t after = keyboard_root_base(editor);
            if (after != before) {
                char name[5];
                *tk_trig_pitch_name(name, after) = 0;
                dk_fw_window_toast(dk_fw_window_ui_states(), "Root octave %s", name);
                dk_fw_view_invalidate(view);
            }
        }
        return 1;
    }
    if (key < FIRST_ENCODER_KEY || key >= FIRST_ENCODER_KEY + 8)
        return tk_trig_stock_key(view, event);
    uint8_t i = (uint8_t)(key - FIRST_ENCODER_KEY);
    uint8_t bit = (uint8_t)(1u << i);
    if (chord_open) {
        if ((page == KEYS_PAGE ? i == 1 : i == 7) && (flags & 3u) == 3u && !(flags & 8u)) {
            open_progression(view, track, page, true);
            return 1;
        }
        if (flags & 1u)
            owned_clicks |= bit;
        else
            owned_clicks &= (uint8_t)~bit;
        return 1;
    }
    if (!(flags & 1u) && (owned_clicks & bit)) {
        owned_clicks &= (uint8_t)~bit;
        if (active && page == click_page && track == click_track && key == click_key &&
            step_context(view) == click_step) {
            const TrigCell *cell = event_cell(track, page, i, click_step);
            if (click_step >= 0) {
                if (click_modified && cell->control == TK_CTL_CHORD && tk_trig_open_notes) {
                    /* The stock grid would toggle the trig on release if the
                     * hold were still treated as an unedited tap. */
                    tk_trig_stock_mark_edited(word(view, EDITOR), 1);
                    tk_trig_open_notes(track, click_step);
                } else if (!click_modified && cell->control < TK_CTL_VOICES) {
                    uint32_t steps[4];
                    tk_trig_stock_mark_edited(word(view, EDITOR), 1);
                    if (group_context(view, click_step, steps))
                        tk_trig_lock_batch(track, steps, cell->control, 0, true);
                    else if (click_step < TK_STEPS)
                        tk_trig_lock_write(track, (uint8_t)click_step, cell->control, 0, true);
                    dk_fw_view_invalidate(view);
                }
            } else if (!cell->label) {
                /* A cell that the track's mode hides does nothing. */
            } else if (page == KEYS_PAGE && i == 7 && tk_trig_open_pool) {
                tk_trig_open_pool(track);
            } else if (tk_trig_open_notes) {
                TkParams params;
                bool have_params = tk_trig_display(track, &params);
                if (click_modified || (have_params && tk_chord_follows(params.chord))) {
                    open_progression(view, track, page, click_modified);
                } else if (have_params && params.chord == TK_CHORD_BUILD) {
                    chord_track = track;
                    chord_page = (uint8_t)page;
                    trace.use = false;
                    TkBuild build;
                    TkRecipe voiced;
                    int root;
                    if (!read_build(track, &build, &root, &voiced))
                        tk_chord_view_close();
                    dk_fw_view_invalidate(view);
                } else {
                    tk_trig_open_notes(track, -1);
                }
            }
        }
        click_key = 0;
        return 1;
    }
    if (!active || (page != ARP_PAGE && page != KEYS_PAGE))
        return tk_trig_stock_key(view, event);
    if (flags & 1u) {
        owned_clicks |= bit;
        if (flags & 8u) /* Key repeats do not create or clear another lock. */
            return 1;
        int step = step_context(view);
        const TrigCell *cell = event_cell(track, page, i, step);
        bool modified = (flags & 2u) != 0;
        uint32_t steps[4];
        bool held_action =
            step >= 0 && (modified ? step < TK_STEPS && cell->control == TK_CTL_CHORD
                                   : cell->control < TK_CTL_VOICES &&
                                         (step < TK_STEPS || group_context(view, step, steps)));
        click_key = 0;
        bool track_action =
            !modified ? action_for(page, (uint8_t)key) : cell->control == TK_CTL_CHORD;
        if (held_action || (step == -1 && track_action)) {
            click_track = track;
            click_page = (uint8_t)page;
            click_step = step;
            click_modified = modified;
            click_key = (uint8_t)key;
        }
    }
    return 1;
}

uint8_t tk_trig_turn(uint8_t *view, uint8_t *event)
{
    uint8_t track = current_track(view);
    bool active = update_pages(view, track);
    uint32_t page = word(view, PAGE_INDEX), knob = word(event, EVENT_NUMBER);
    if (progression_matches(view, track, page, active) && knob >= 1 && knob <= 8)
        return progression_turn(view, event, (uint8_t)knob);
    if (chord_view_matches(view, track, page, active) && knob >= 1 && knob <= 8)
        return chord_turn(view, track, event, (uint8_t)knob);
    if (knob == 0 || knob > 8 || !active || (page != ARP_PAGE && page != KEYS_PAGE)) {
        bool retrig =
            active && page == 1 && knob == 1 && tk_trig_stock_parameter(view, 0) == PARAMETER_RTRG;
        int step = retrig ? step_context(view) : TK_STEPS;
        int32_t delta = (int32_t)word(event, EVENT_VALUE);
        bool changed = retrig && step == -1 && delta && tk_native_kind(track) == TK_NATIVE_CANOPY &&
                       write_track_retrig(view, track, delta > 0);
        uint8_t handled = changed ? 1 : tk_trig_stock_turn(view, event);
        if (retrig) {
            TkParams params;
            uint16_t locks;
            if (read_controls(track, step, &params, &locks) && params.arp)
                dk_fw_window_toast(dk_fw_window_ui_states(), "%s", "ARP overrides RTRG");
        }
        return handled;
    }
    click_key = 0;
    uint8_t i = (uint8_t)(knob - 1u);
    int step = step_context(view);
    const TrigCell *cell = event_cell(track, page, i, step);
    uint32_t steps[4];
    bool group = group_context(view, step, steps);
    if ((step == TK_STEPS && !group) || cell->control >= TK_CONTROL_COUNT ||
        (step >= 0 && cell->control == TK_CTL_VOICES))
        return 1;
    TkParams params;
    uint16_t locks;
    int current;
    if (!read_controls(track, step, &params, &locks) ||
        !tk_get_control(&params, cell->control, &current))
        return 1;
    if (step == -1 && cell->control == TK_CTL_VOICING && params.chord == TK_CHORD_BUILD)
        return chord_turn(view, track, event, 3);
    int high = cell->control == TK_CTL_VOICES ? tk_trig_voice_capacity(track) : cell->high;
    if (high < cell->low)
        return 1;
    if (current > high)
        current = high;
    int32_t delta = (int32_t)word(event, EVENT_VALUE);
    if (!delta)
        return 1;
    tk_trig_focus_touch(view + FOCUS_TRACKER, i);
    dk_fw_view_invalidate(view);
    if (delta > 64)
        delta = 64;
    if (delta < -64)
        delta = -64;
    if (cell->discrete) {
        delta = discrete_delta(delta, track, (uint8_t)page, i, (uint8_t)step);
    } else {
        trace.use = false;
        if (event[EVENT_PUSHED])
            delta *= 4;
    }
    if (!delta)
        return 1;
    int value = current + delta;
    if (value < cell->low)
        value = cell->low;
    if (value > high)
        value = high;
    bool written;
    if (step < 0)
        written = value == current || tk_trig_write(track, cell->control, value);
    else {
        tk_trig_stock_mark_edited(word(view, EDITOR), 1);
        if (group)
            written = tk_trig_lock_batch(track, steps, cell->control, value, false);
        else
            written = tk_trig_lock_write(track, (uint8_t)step, cell->control, value, false);
    }
    if (written && cell->control == TK_CTL_VOICES) {
        voice_focus(track, value);
    } else if (written && value != current) {
        const char *description = focus_description(cell->control, value);
        if (description)
            dk_fw_window_toast(dk_fw_window_ui_states(), "%s", description);
    }
    return 1;
}
