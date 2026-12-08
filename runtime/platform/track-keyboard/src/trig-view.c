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
    {"POLY", TK_CTL_POLY, 0, 1, true},          {"CHRD", TK_CTL_CHORD, 0, TK_CHORD_COUNT - 1, true},
    {"VOIC", TK_CTL_VOICING, 0, 3, true},       {"STRM", TK_CTL_STRUM, 0, 500, false},
    {0, TK_CONTROL_COUNT, 0, 0, false},         {0, TK_CONTROL_COUNT, 0, 0, false},
    {"VCES", TK_CTL_VOICES, 1, TK_NOTES, true}, {"POOL", TK_CONTROL_COUNT, 0, 0, false},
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

static struct {
    uint8_t track, page, step, root, memory;
    bool build, learning, dirty;
    TkBuild shape;
    TkChordMemory voicing;
} progression = {.track = TK_TRACKS};
static uint8_t progression_exit;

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

static void draw_value(uint8_t *bitmap, uint8_t *font, int x, int y, const TrigCell *cell,
                       int value)
{
    static const char *const order[] = {"PLAY", "UP", "DOWN", "UPDN", "RAND"};
    static const char *const reset[] = {"TRIG", "PATT", "CONT"};
    static const char *const voicing[] = {"CLOSE", "OPEN", "INV1", "INV2"};
    static const char *const chord[] = {
        "PLAY", "MAJ", "MAJ6", "SUS2", "MIN6", "MIN", "SUS4",  "ADD9",
        "DOM7", "DIM", "MIN7", "USER", "MAJ7", "AUG", "BUILD", "PROG",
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
        "Play held notes",  "Major",      "Major sixth",      "Suspended second",
        "Minor sixth",      "Minor",      "Suspended fourth", "Added ninth",
        "Dominant seventh", "Diminished", "Minor seventh",    "User chord",
        "Major seventh",    "Augmented",  "Build a chord",    "Pattern chords",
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

static void draw_keyboard(uint8_t *bitmap, uint32_t pitches)
{
    static const uint8_t white[] = {0, 2, 4, 5, 7, 9, 11};
    static const uint8_t black[] = {1, 3, 6, 8, 10};
    static const uint8_t gap[] = {0, 1, 3, 4, 5};
    uint16_t held = (uint16_t)pitches;
    uint16_t sounding = (uint16_t)(pitches >> 16);
    dk_fw_draw_fill_rect(bitmap, 25, 7, 67, 21, 1);
    for (unsigned i = 0; i < sizeof white; ++i) {
        int x = 25 + 6 * (int)i;
        uint16_t mask = (uint16_t)(1u << white[i]);
        dk_fw_draw_fill_rect(bitmap, x, 7, x, 21, 0);
        if (sounding & mask)
            dk_fw_draw_fill_rect(bitmap, x + 2, 8, x + 4, 12, 0);
        else if (held & mask)
            dk_fw_draw_fill_rect(bitmap, x + 3, 9, x + 3, 9, 0);
    }
    dk_fw_draw_fill_rect(bitmap, 67, 7, 67, 21, 0);
    for (unsigned i = 0; i < sizeof black; ++i) {
        int x = 29 + 6 * gap[i];
        uint16_t mask = (uint16_t)(1u << black[i]);
        dk_fw_draw_fill_rect(bitmap, x, 14, x + 3, 21, 0);
        if (sounding & mask)
            dk_fw_draw_fill_rect(bitmap, x + 1, 15, x + 2, 19, 1);
        else if (held & mask)
            dk_fw_draw_fill_rect(bitmap, x + 1, 15, x + 1, 15, 1);
    }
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
    chord_cached_type = build->type;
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

static void chord_name(char name[12], TkBuild build, uint8_t root, const TkRecipe *voiced)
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
    progression.learning = false;
}

void tk_prog_view_reset(void)
{
    tk_prog_view_close();
    progression.step = 0;
}

bool tk_prog_view_learning(uint8_t track)
{
    return progression.learning && track < TK_TRACKS && tk_prog_view_track() == track;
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

/* Use a full voicing before applying the finite MIDI pitch range. The ROOT
 * encoder then moves only as far as all notes of the draft can follow. */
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
    progression.root = (uint8_t)clamp(root, low, high);
}

static void progression_build(void)
{
    TkRecipe notes = tk_build_chord(progression.shape, 60, TK_BUILD_NOTES);
    progression.voicing = (TkChordMemory){.count = notes.count};
    for (uint8_t i = 0; i < notes.count; ++i)
        progression.voicing.intervals[i] = notes.notes[i].interval;
    progression_set_root(progression.root);
    progression.build = true;
}

static void progression_select(uint8_t step)
{
    progression.step = step;
    progression.learning = progression.dirty = false;
    progression.build = false;
    if (tk_trig_progression_read(step, false, &progression.root, &progression.voicing))
        return;
    progression.root = tk_chord_view_root_base(progression.track);
    progression_build();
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
    progression.shape = (TkBuild){.type = TK_BUILD_MAJ};
    progression_select(progression.step);
    if (capture) {
        progression.shape = shape;
        progression.voicing = (TkChordMemory){.count = voiced.count};
        for (uint8_t i = 0; i < voiced.count; ++i)
            progression.voicing.intervals[i] = voiced.notes[i].interval;
        progression.root = (uint8_t)root;
        progression.build = false;
        progression.dirty = true;
    }
    dk_fw_view_invalidate(view);
}

bool tk_prog_view_note(uint8_t track, uint8_t pitch)
{
    if (!tk_prog_view_learning(track) || pitch > 127)
        return false;
    TkChordMemory *notes = &progression.voicing;
    if (!notes->count)
        progression.root = pitch;
    int interval = (int)pitch - progression.root;
    uint8_t i = 0;
    while (i < notes->count && notes->intervals[i] < interval)
        ++i;
    if (i < notes->count && notes->intervals[i] == interval)
        return true;
    if (notes->count == TK_BUILD_NOTES) {
        dk_fw_window_toast(dk_fw_window_ui_states(), "%s", "CHORD FULL");
        return true;
    }
    for (uint8_t j = notes->count; j > i; --j)
        notes->intervals[j] = notes->intervals[j - 1u];
    notes->intervals[i] = (int8_t)interval;
    ++notes->count;
    progression.dirty = true;
    progression_redraw();
    return true;
}

bool tk_prog_view_pad(uint8_t index)
{
    uint8_t track = tk_prog_view_track();
    if (track >= TK_TRACKS || index > 16)
        return false;
    if (progression.learning && index < 16) {
        if (index < 12)
            tk_prog_view_note(track, (uint8_t)(tk_chord_view_root_base(track) + index));
    } else {
        uint8_t bank = progression.step / 16u;
        if (index == 16)
            progression_select((uint8_t)(16u * ((bank + 1u) % (TK_STEPS / 16u))));
        else
            progression_select((uint8_t)(16u * bank + index));
        progression_redraw();
    }
    return true;
}

int tk_prog_view_led(uint32_t logical)
{
    if (logical < LED_TRIG || logical >= LED_PAGE + TK_STEPS / 16u ||
        tk_prog_view_track() >= TK_TRACKS)
        return -1;
    uint8_t bank = progression.step / 16u;
    if (logical >= LED_PAGE)
        return logical - LED_PAGE == bank ? 0x0a : 0x02;
    uint8_t index = (uint8_t)(logical - LED_TRIG);
    if (progression.learning)
        return index < 12 ? 0x72 : 0x01;
    uint8_t step = (uint8_t)(16u * bank + index);
    if (step == progression.step)
        return 0x71;
    uint8_t root;
    TkChordMemory voicing;
    return tk_trig_progression_read(step, true, &root, &voicing) ? 0x41 : 0x01;
}

static void draw_progression(uint8_t *bitmap, uint8_t *font)
{
    int step = progression.step + 1;
    dk_fw_text_draw_box(bitmap, font, 25, 45, 0, 0, 0, "%s", "CHORDS");
    TkRecipe notes = {.count = progression.voicing.count};
    char name[12], pitches[24], *out = pitches;
    for (uint8_t i = 0; i < notes.count; ++i) {
        notes.notes[i].interval = progression.voicing.intervals[i];
        if (i)
            *out++ = ' ';
        out = tk_trig_pitch_name(out, (uint8_t)(progression.root + notes.notes[i].interval));
    }
    *out = 0;
    TkBuild shape = progression.build ? progression.shape : (TkBuild){.type = TK_BUILD_MAJ};
    chord_name(name, shape, progression.root, &notes);
    if (notes.count)
        dk_fw_text_draw_box(bitmap, font, 121, 45, 2, 0, 0, "S%d %s%s", step, name,
                            progression.dirty ? "*" : "");
    else
        dk_fw_text_draw_box(bitmap, font, 121, 45, 2, 0, 0, "S%d", step);
    dk_fw_text_draw_box(bitmap, font, 73, 34, 1, 0, 0, "%s",
                        out != pitches ? pitches : "PLAY NOTES");
    uint8_t bank = progression.step / 16u;
    for (uint8_t i = 0; i < 16; ++i) {
        int x = 25 + 6 * i;
        uint8_t position = (uint8_t)(bank * 16u + i), root;
        TkChordMemory voicing;
        bool set = tk_trig_progression_read(position, true, &root, &voicing);
        dk_fw_draw_fill_rect(bitmap, x, 24, x + 3, set ? 29 : 24, 1);
        if (position == progression.step)
            dk_fw_draw_fill_rect(bitmap, x, 22, x + 3, 22, 1);
    }
    static const char *const labels[] = {"ROOT", "TYPE", "EXT", "VOIC"};
    static const uint8_t x[] = {34, 57, 80, 105};
    for (uint8_t i = 0; i < 4; ++i)
        dk_fw_text_draw_box(bitmap, font, x[i], 15, 1, 0, 0, "%s", labels[i]);
    char root[5];
    *tk_trig_pitch_name(root, progression.root) = 0;
    dk_fw_text_draw_box(bitmap, font, x[0], 8, 1, 0, 0, "%s", root);
    dk_fw_text_draw_box(bitmap, font, x[1], 8, 1, 0, 0, "%s",
                        progression.build ? chord_types[progression.shape.type] : "USER");
    if (progression.build) {
        dk_fw_text_draw_box(bitmap, font, x[2], 8, 1, 0, 0, "%s",
                            chord_extensions[progression.shape.extension]);
        draw_build_inversion(bitmap, font, x[3], 8, progression.shape.inversion);
    }
    dk_fw_text_draw_box(bitmap, font, x[0], 0, 1, 0, 0, "%s",
                        progression.learning ? "INPUT" : "LEARN");
    dk_fw_text_draw_box(bitmap, font, x[1], 0, 1, 0, 0, "M%d", (int)progression.memory + 1);
    dk_fw_text_draw_box(bitmap, font, x[3], 0, 1, 0, 0, "%s", "FILL");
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
    const TrigCell *cells = page == ARP_PAGE ? arp : keys;
    uint8_t *font = (uint8_t *)(uintptr_t)tk_trig_label_font;
    dk_fw_draw_fill_rect(bitmap, 23, 0, 122, 52, 0);
    if (progression.track == track) {
        draw_progression(bitmap, font);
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
        draw_keyboard(bitmap, keys_pitches);
    }
    for (unsigned i = 0; i < 8; ++i) {
        const TrigCell *cell = &cells[i];
        if (!cell->label)
            continue;
        /* the stock cell: its origin at 24 + 26 a column, its caption and text centred on 33 + 26 a column */
        int x = 24 + 26 * (int)(i % 4u);
        int y = i < 4 ? 27 : 0;
        int value = 0;
        bool parameter = tk_get_control(&params, cell->control, &value);
        bool locked = parameter && (locks & (1u << cell->control));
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
    if (pitches == keys_pitches)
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
        progression_set_root(progression.root + delta);
        break;
    case 2:
        progression.shape.type =
            (uint8_t)clamp(progression.shape.type + delta, TK_BUILD_DIM, TK_BUILD_SUS);
        progression.shape.key = 0;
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
    default:
        return 1;
    }
    progression.learning = false;
    progression.dirty = true;
    dk_fw_view_invalidate(view);
    return 1;
}

static bool progression_key(uint8_t *view, uint32_t key, uint32_t flags)
{
    if (key != KEY_YES && key != KEY_NO && key != KEY_LEFT && key != KEY_RIGHT &&
        (key < FIRST_ENCODER_KEY || key >= FIRST_ENCODER_KEY + 8))
        return false;
    if (!(flags & 1u) || (flags & 8u))
        return true;
    if (key == KEY_NO) {
        if (flags & 2u) {
            if (tk_trig_progression_write(progression.step, 0, NULL))
                progression_select(progression.step);
        } else {
            progression_exit = (uint8_t)key;
        }
    } else if (key == KEY_YES) {
        if (progression.voicing.count &&
            tk_trig_progression_write(progression.step, progression.root, &progression.voicing)) {
            progression.learning = progression.dirty = false;
        } else {
            dk_fw_window_toast(dk_fw_window_ui_states(), "%s",
                               progression.voicing.count ? "CHORDS FULL" : "PLAY NOTES");
        }
    } else if (key == KEY_LEFT && progression.step) {
        progression_select((uint8_t)(progression.step - 1u));
    } else if (key == KEY_RIGHT && progression.step + 1u < TK_STEPS) {
        progression_select((uint8_t)(progression.step + 1u));
    } else if (key == FIRST_ENCODER_KEY) {
        if (!progression.voicing.count ||
            !tk_trig_progression_audition(progression.track, progression.root,
                                          &progression.voicing))
            dk_fw_window_toast(dk_fw_window_ui_states(), "%s", "AUDITION UNAVAILABLE");
    } else if (key == FIRST_ENCODER_KEY + 4) {
        progression.learning = !progression.learning;
        if (progression.learning) {
            progression.voicing = (TkChordMemory){0};
            progression.build = false;
            progression.dirty = true;
        }
    } else if (key == FIRST_ENCODER_KEY + 5) {
        progression_memory();
    } else if (key == FIRST_ENCODER_KEY + 7) {
        const char *notice = progression.dirty                             ? "YES TO SAVE"
                             : tk_trig_progression_fill(progression.track) ? "FILLED EMPTY STEPS"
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
            const TrigCell *cell = &(page == ARP_PAGE ? arp : keys)[i];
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
            } else if (page == KEYS_PAGE && i == 7 && tk_trig_open_pool) {
                tk_trig_open_pool(track);
            } else if (tk_trig_open_notes) {
                TkParams params;
                bool have_params = tk_trig_display(track, &params);
                if (click_modified || (have_params && params.chord == TK_CHORD_PROG)) {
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
        const TrigCell *cell = &(page == ARP_PAGE ? arp : keys)[i];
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
    const TrigCell *cell = &(page == ARP_PAGE ? arp : keys)[i];
    int step = step_context(view);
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
