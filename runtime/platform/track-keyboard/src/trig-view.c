#include "track-service.h"
#include "track-memory.h"
#include "track-native.h"
#include "progression-view.h"
#include "pattern-page.h"
#include "split-view.h"
#include "performance-view.h"
#include "trig-view.h"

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
extern uintptr_t tk_fw_project(void);
extern uint32_t dkrt_blocks(void);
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

char *tk_trig_pitch_class_name(char *out, unsigned pc)
{
    static const char name[] = "CCDDEFFGGAAB";
    *out++ = name[pc];
    if ((0x54au >> pc) & 1u)
        *out++ = '#';
    return out;
}

char *tk_trig_pitch_name(char *out, uint8_t pitch)
{
    out = tk_trig_pitch_class_name(out, pitch % 12u);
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

typedef struct {
    const char *label;
    enum TkControl control;
    int16_t low, high;
    bool discrete;
} TrigCell;

static const TrigCell arp[] = {
    {"ARP", TK_CTL_ARP, 0, 1, true},       {"ORDR", TK_CTL_ORDER, 0, TK_ORDER_PATTERN, true},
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
static uint8_t learn_track = TK_TRACKS, learn_page, learn_count, learn_key;
static uint8_t chord_track = TK_TRACKS, chord_page, chord_exit_key;
static uint32_t chord_frame;
static uint8_t chord_cached_type = TK_BUILD_MAJ, chord_cached_key = UINT8_MAX;
static uint16_t chord_scale;
static uint8_t chord_slots, chord_selected_slot;
static bool chord_memory_bank;
const char *const tk_trig_orders[] = {"PLAY", "UP", "DOWN", "UPDN", "RAND", "PATT"};
const char *const tk_trig_chord_types[] = {"AUTO", "DIM", "MIN", "MAJ", "SUS"};
const char *const tk_trig_chord_extensions[] = {"TRI", "6", "7", "M7", "ADD9", "9"};
static const uint8_t quick_ext[] = {TK_BUILD_6, TK_BUILD_7, TK_BUILD_M7, TK_BUILD_9};

static uint16_t keys_chord_tag, keys_playing;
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

/* OCT applies to a generated chord, root or chord tone. SCALE uses the
 * regular keyboard octave and keeps each note at the pitch played. */
static const TrigCell *page_cell(uint32_t page, unsigned i, const TkParams *params)
{
    static const TrigCell none = {0, TK_CONTROL_COUNT, 0, 0, false};
    const TrigCell *cell = &(page == ARP_PAGE ? arp : keys)[i];
    if (page != KEYS_PAGE || !params)
        return cell;
    bool follows = tk_chord_follows(params->chord);
    if (cell->control == TK_CTL_FOLLOW_OCTAVE)
        return follows && params->chord != TK_CHORD_PROG_SCALE ? cell : &none;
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
    static const char *const reset[] = {"TRIG", "PATT", "CONT"};
    static const char *const voicing[] = {"CLOSE", "OPEN", "INV1", "INV2", "LEAD"};
    static const char *const chord[] = {
        "PLAY", "MAJ",  "MAJ6", "SUS2", "MIN6",  "MIN",  "SUS4", "ADD9", "DOM7",  "DIM",
        "MIN7", "USER", "MAJ7", "AUG",  "BUILD", "PROG", "ROOT", "TONE", "SCALE",
    };
    const char *text = 0;
    switch (cell->control) {
    case TK_CTL_ARP:
    case TK_CTL_POLY:
        text = value ? "ON" : "OFF";
        break;
    case TK_CTL_ORDER:
        text = tk_trig_orders[value];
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
        "As played", "Ascending", "Descending", "Up then down", "Random", "Pattern",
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
        "Fold to chord scale",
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

bool tk_trig_draw_switch(uint8_t *view, uint8_t *bitmap, unsigned encoder, int x, int y, bool on)
{
    static const TrigCell toggle = {.control = TK_CTL_POLY};
    return draw_widget(view, bitmap, encoder, x, y, &toggle, on);
}

static uint32_t keyboard_pitches(uint8_t track)
{
    uint16_t held = 0;
    uint16_t sounding = tk_trig_pitch_display ? tk_trig_pitch_display(track, &held) : 0;
    return ((uint32_t)sounding << 16) | held;
}

/* Keep the whole pattern chord visible across short gates and rests between
 * trigs. Playing the keyboard takes precedence, including its held-key dots. */
static uint32_t keys_display_pitches(void)
{
    uint32_t pitches = keyboard_pitches(keys_track);
    return keys_playing && !(uint16_t)pitches ? (uint32_t)keys_playing << 16 : pitches;
}

/* One octave of keys from `left`, its lowest row at `bottom`: a sounding note has a block
 * and a held one a dot. The narrow one is half as wide. */
void tk_trig_draw_octave(uint8_t *bitmap, int left, int bottom, bool narrow, uint16_t sounding,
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
    tk_trig_draw_octave(bitmap, narrow ? 48 : 25, 7, narrow, (uint16_t)(pitches >> 16),
                        (uint16_t)pitches);
}

/* The manager's drawable suffix omits covered views. Do not retain a
 * pointer to a TRIG view that the stock firmware can destroy. */
uint8_t *tk_trig_visible(uint8_t track, uint32_t page)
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
    return chord_track < TK_TRACKS && tk_trig_visible(chord_track, chord_page) ? chord_track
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

void tk_chord_memory_changed(void)
{
    /* Overwriting a populated slot changes its name without changing the
     * occupied mask or the current voicing used for redraw detection. */
    if (chord_track < TK_TRACKS && chord_memory_bank) {
        uint8_t *view = tk_trig_visible(chord_track, chord_page);
        if (view)
            dk_fw_view_invalidate(view);
    }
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
    chord_slots = tk_trig_memories(track, &chord_selected_slot);
    if (!chord_selected_slot && !build->key && build->type == TK_BUILD_AUTO)
        build->type = TK_BUILD_MAJ;
    /* The type keys show the quality the KEY gave the chord last played. */
    chord_cached_type = build->type == TK_BUILD_AUTO ? tk_recipe_type(voiced) : build->type;
    if (chord_cached_key != build->key) {
        chord_cached_key = build->key;
        chord_scale = tk_build_scale(build->key);
    }
    return true;
}

/* The pattern stores pitch classes, without an octave. Only replace the displayed
 * notes, never the builder settings, memory preview or notes under the fingers. */
static bool read_chord(uint8_t track, TkBuild *build, int *root, TkRecipe *voiced, bool *playing)
{
    if (!read_build(track, build, root, voiced))
        return false;
    uint8_t pc;
    TkChordMemory memory;
    *playing = !chord_memory_bank &&
               tk_trig_progression_read(TK_PROG_CURRENT, false, &pc, &memory) &&
               !(uint16_t)keyboard_pitches(track);
    if (*playing) {
        *root = pc;
        *voiced = tk_memory_recipe(&memory);
    }
    return true;
}

static uint32_t chord_display_key(TkBuild build, int root, const TkRecipe *voiced, bool playing)
{
    uint32_t key = ((uint32_t)build.type << 17) | ((uint32_t)build.extension << 14) |
                   ((uint32_t)build.key << 9) | ((uint32_t)(build.inversion + 3) << 6);
    key = key * 257u + (uint32_t)(root + 1);
    for (uint8_t i = 0; i < voiced->count; ++i)
        key = key * 257u + (uint32_t)(voiced->notes[i].interval + 128);
    return key * 257u + ((uint32_t)chord_slots << 4) + chord_selected_slot +
           (chord_memory_bank ? 256u : 0) + (playing ? 512u : 0);
}

/* Names the chord and returns the end of the name. */
char *tk_trig_chord_name(char name[12], TkBuild build, uint8_t root, const TkRecipe *voiced)
{
    char *out = tk_trig_pitch_class_name(name, root % 12u);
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

void tk_trig_draw_inversion(uint8_t *bitmap, uint8_t *font, int x, int y, int inversion)
{
    if (inversion == TK_BUILD_AUTO_INV)
        dk_fw_text_draw_box(bitmap, font, x, y, 1, 0, 0, "AUTO");
    else
        dk_fw_text_draw_box(bitmap, font, x, y, 1, 0, 0, inversion ? "%+d" : "%d", inversion);
}

/* Compact names for saved shapes, independent of inversion. As on the
 * Tonnetz pads, '+9' is an added ninth. A plain ninth includes a seventh. */
static void memory_caption(char out[5], uint8_t track, unsigned slot, unsigned root)
{
    TkChordMemory m;
    if (!(chord_slots & (1u << slot)) || !tk_trig_progression_memory(track, slot, &m)) {
        memcpy(out, "--", 3);
        return;
    }
    enum {
        R = 1,
        N = 1 << 2,
        MAJ3 = 1 << 4,
        MIN3 = 1 << 3,
        P5 = 1 << 7,
        SIX = 1 << 9,
        SEV = 1 << 10,
        MAJ7 = 1 << 11,
        MAJ = R | MAJ3 | P5,
        MIN = R | MIN3 | P5,
        DIM = R | MIN3 | (1 << 6),
        SUS = R | (1 << 5) | P5
    };
    static const struct {
        uint16_t classes;
        char suffix[4];
    } names[] = {{MAJ, ""},
                 {MIN, "m"},
                 {DIM, "o"},
                 {SUS, "s4"},
                 {R | N | P5, "s2"},
                 {MAJ | SIX, "6"},
                 {MIN | SIX, "m6"},
                 {DIM | SIX, "o7"},
                 {MAJ | SEV, "7"},
                 {MIN | SEV, "m7"},
                 {SUS | SEV, "s7"},
                 {MAJ | MAJ7, "M7"},
                 {MIN | MAJ7, "mM7"},
                 {MAJ | N, "+9"},
                 {MIN | N, "m+9"},
                 {R | MAJ3 | SEV | N, "9"},
                 {R | MIN3 | SEV | N, "m9"},
                 {R | MAJ3 | MAJ7 | N, "M9"},
                 {R | MIN3 | MAJ7 | N, "mM9"}};
    TkRecipe r = tk_memory_recipe(&m);
    uint16_t pc = tk_recipe_classes(&r);
    for (unsigned i = 0; i < sizeof names / sizeof *names; ++i) {
        if (pc != names[i].classes)
            continue;
        char *end = tk_trig_pitch_class_name(out, root);
        const char *suffix = names[i].suffix;
        while (*suffix && end < out + 4)
            *end++ = *suffix++;
        if (!*suffix) {
            *end = 0;
            return;
        }
        break;
    }
    memcpy(out, "USER", 5);
}

static void draw_chord(uint8_t *bitmap, uint8_t *font, uint8_t track)
{
    TkBuild build;
    int root;
    TkRecipe voiced;
    bool playing;
    if (!read_chord(track, &build, &root, &voiced, &playing))
        return;
    unsigned preview = root >= 0 ? (unsigned)root % 12u : build.key ? (build.key - 1u) % 12u : 0u;
    static const char *const labels[] = {"TYPE", "EXT", "VOIC", "KEY"};
    // The key name can include an accidental and needs more room.
    static const uint8_t control_x[] = {34, 57, 80, 106};
    char track_name[4];
    *track_label(track_name, track) = 0;
    dk_fw_text_draw_box(bitmap, font, 25, 45, 0, 0, 0, chord_memory_bank ? "MEMORY %s" : "CHORD %s",
                        track_name);
    if (chord_selected_slot && root < 0)
        dk_fw_text_draw_box(bitmap, font, 121, 45, 2, 0, 0, "M%d", (int)chord_selected_slot);
    if (root >= 0) {
        char name[12], pitches[24], *out = pitches;
        if (voiced.count) {
            tk_trig_chord_name(name, playing ? (TkBuild){.type = TK_BUILD_MAJ} : build,
                               (uint8_t)root, &voiced);
            dk_fw_text_draw_box(bitmap, font, 121, 45, 2, 0, 0, "%s", name);
        }
        for (uint8_t i = 0; i < voiced.count && i < TK_BUILD_NOTES; ++i) {
            if (i)
                *out++ = ' ';
            int pitch = root + voiced.notes[i].interval;
            out = playing ? tk_trig_pitch_class_name(out, (pitch + 132) % 12)
                          : tk_trig_pitch_name(out, (uint8_t)pitch);
        }
        *out = 0;
        dk_fw_text_draw_box(bitmap, font, 73, 34, 1, 0, 0, "%s", pitches);
    } else if (chord_memory_bank) {
        char note[3];
        *tk_trig_pitch_class_name(note, preview) = 0;
        dk_fw_text_draw_box(bitmap, font, 73, 34, 1, 0, 0, "PREVIEW %s", note);
    } else {
        char octave[5];
        *tk_trig_pitch_name(octave, tk_chord_view_root_base(track)) = 0;
        dk_fw_text_draw_box(bitmap, font, 73, 34, 1, 0, 0, "ROOT %s OR MIDI", octave);
    }
    for (unsigned i = 0; i < 4; ++i)
        dk_fw_text_draw_box(bitmap, font, control_x[i], 24, 1, 0, 0, "%s", labels[i]);
    /* A recalled slot keeps its original quality and extension until edited. */
    const char *type = chord_selected_slot && build.type == TK_BUILD_AUTO
                           ? "ORIG"
                           : tk_trig_chord_types[build.type];
    const char *extension = chord_selected_slot && build.extension == TK_BUILD_TRI
                                ? "ORIG"
                                : tk_trig_chord_extensions[build.extension];
    dk_fw_text_draw_box(bitmap, font, control_x[0], 17, 1, 0, 0, "%s", type);
    dk_fw_text_draw_box(bitmap, font, control_x[1], 17, 1, 0, 0, "%s", extension);
    tk_trig_draw_inversion(bitmap, font, control_x[2], 17, build.inversion);
    char key[8] = "OFF";
    if (build.key) {
        unsigned pc = (build.key - 1) % 12u;
        char *out = tk_trig_pitch_class_name(key, pc);
        memcpy(out, build.key >= TK_BUILD_MINOR_C ? " MIN" : " MAJ", 5);
    }
    dk_fw_text_draw_box(bitmap, font, control_x[3], 17, 1, 0, 0, "%s", key);
    /* The upper line shows E–H clicks. The lower one labels TRIG 13–16. */
    for (unsigned i = 0; i < 4; ++i) {
        int x = 36 + 24 * (int)i;
        bool selected;
        if (chord_memory_bank) {
            char caption[5];
            memory_caption(caption, track, i, preview);
            dk_fw_text_draw_box(bitmap, font, x, 9, 1, 0, 0, "M%d", (int)i + 1);
            dk_fw_text_draw_box(bitmap, font, x, 1, 1, 0, 0, "%s", caption);
            selected = chord_selected_slot == i + 1u;
        } else {
            const char button[] = {(char)('E' + i), 0};
            dk_fw_text_draw_box(bitmap, font, x, 9, 1, 0, 0, "%s %s", button,
                                tk_trig_chord_extensions[quick_ext[i]]);
            if (build.extension == quick_ext[i])
                dk_fw_draw_fill_rect(bitmap, x - 11, 8, x + 11, 15, -1);
            dk_fw_text_draw_box(bitmap, font, x, 1, 1, 0, 0, "%s",
                                tk_trig_chord_types[TK_BUILD_DIM + i]);
            selected = build.type == TK_BUILD_DIM + i;
        }
        if (selected)
            dk_fw_draw_fill_rect(bitmap, x - 11, 0, x + 11, 7, -1);
    }
    chord_frame = chord_display_key(build, root, &voiced, playing);
}

/* Keep the stock track, level and page frame. The four rows follow admission
 * order, including repeated pitches. Each cell fits the longest name (C#-1). */
static void draw_learn(uint8_t *bitmap, uint8_t *font, const TkNotesDraft *draft)
{
    unsigned count = draft->recipe.count;
    char scope[10];
    char *end = track_label(scope, draft->track);
    if (draft->step_scope) {
        *end++ = ' ';
        *end++ = 'S';
        end = tk_trig_decimal(end, (unsigned)draft->step + 1u);
    }
    *end = 0;
    dk_fw_text_draw_box(bitmap, font, 24, 46, 0, 0, 0, "LEARN %s", scope);
    dk_fw_text_draw_box(bitmap, font, 121, 46, 2, 0, 0, "%d/16", (int)count);
    if (!count)
        dk_fw_text_draw_box(bitmap, font, 73, 23, 1, 0, 0, "PLAY KEYS OR MIDI");
    else
        for (unsigned i = 0; i < TK_NOTES; ++i) {
            int x = 35 + 25 * (int)(i % 4u), y = 36 - 9 * (int)(i / 4u);
            if (i < count) {
                char name[5];
                *tk_trig_pitch_name(name, draft->first_pitch + draft->recipe.notes[i].interval) = 0;
                dk_fw_text_draw_box(bitmap, font, x, y, 1, 0, 0, "%s", name);
                if (i + 1u == count)
                    dk_fw_draw_fill_rect(bitmap, x - 11, y - 1, x + 11, y + 5, -1);
            } else if (i == count)
                dk_fw_draw_fill_rect(bitmap, x - 5, y, x + 5, y, 1);
            else
                dk_fw_draw_fill_rect(bitmap, x - 1, y + 2, x, y + 2, 1);
        }
    dk_fw_text_draw_box(bitmap, font, 73, 0, 1, 0, 0, count ? "YES SAVE  NO CANCEL" : "NO CANCEL");
}

void tk_trig_draw(uint8_t *view, uint8_t *bitmap)
{
    uint8_t track = current_track(view);
    bool active = update_pages(view, track);
    uint32_t page = word(view, PAGE_INDEX);
    tk_trig_stock_draw(view, bitmap);
    keys_track = TK_TRACKS;
    learn_track = TK_TRACKS;
    if (chord_track < TK_TRACKS && (!active || chord_track != track || chord_page != page))
        tk_chord_view_close();
    bool chords = tk_prog_view_shown(track, page, active);
    bool performance = tk_perform_shown(track, page, active && !chords);
    if (!active || (page != ARP_PAGE && page != KEYS_PAGE))
        return;
    uint8_t *font = (uint8_t *)(uintptr_t)tk_trig_label_font;
    dk_fw_draw_fill_rect(bitmap, 23, 0, 122, 52, 0);
    TkNotesDraft learning;
    if (tk_trig_learn_read(track, &learning) >= 0) {
        learn_track = track;
        learn_page = (uint8_t)page;
        learn_count = learning.recipe.count;
        draw_learn(bitmap, font, &learning);
        return;
    }
    if (performance) {
        tk_perform_draw(bitmap, font);
        return;
    }
    if (chords) {
        tk_prog_view_draw(view, bitmap, font);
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
        bool follows = tk_chord_follows(params.chord);
        keys_track = track;
        keys_playing = 0;
        keys_chord = step == -1 && (follows || params.chord == TK_CHORD_BUILD);
        if (keys_chord) {
            char name[12];
            keys_chord_tag = tk_prog_view_chord_name(name, &keys_playing);
            if (follows)
                dk_fw_text_draw_box(bitmap, font, 59, 0, 1, 0, 0, "%s", name);
        }
        keys_pitches = keys_display_pitches();
        draw_keyboard(bitmap, keys_pitches, follows);
        if (params.chord == TK_CHORD_PROG_SCALE && step == -1) {
            dk_fw_text_draw_box(bitmap, font, 98, 13, 1, 0, 0, "FOLD %s",
                                tk_chord_keyboard_fold(track) ? "ON" : "OFF");
            dk_fw_text_draw_box(bitmap, font, 98, 0, 1, 0, 0, "FUNC+KB");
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
            tk_trig_draw_inversion(bitmap, font, x + 9, y + 13, inversion);
        else if ((parameter && !draw_widget(view, bitmap, i, x, y, cell, value)) ||
                 (!parameter && tk_trig_open_pool))
            draw_value(bitmap, font, x + 9, y + 13, cell, value);
        if (locked)
            dk_fw_draw_fill_rect(bitmap, x, y + 6, i % 4u == 3 ? 122 : x + 22, y + 24, -1);
    }
}

/* The UI loop speeds up with input and slows down at rest. Sample chord
 * state by elapsed time (40 blocks at 1500 Hz), never by counting passes. */
static bool chord_refresh_due(void)
{
    static uint32_t last;
    uint32_t now = dkrt_blocks();
    if (now - last < 40u)
        return false;
    last = now;
    return true;
}

void tk_trig_refresh_keys(void)
{
    if (tk_pattern_page_pending)
        tk_pattern_page_open();
    if (tk_split_visible()) {
        tk_split_view_poll();
        return;
    }
    if (tk_prog_view_is_open()) {
        if (chord_refresh_due())
            tk_prog_view_poll();
        else
            tk_prog_view_animate();
        return;
    }
    if (learn_track < TK_TRACKS) {
        /* LEARN only appends. Redraw once per batch of notes, never on release. */
        int count = tk_trig_learn_read(learn_track, NULL);
        if (count == learn_count)
            return;
        uint8_t *view = tk_trig_visible(learn_track, learn_page);
        if (view)
            dk_fw_view_invalidate(view);
        if (count >= 0 && view)
            learn_count = (uint8_t)count;
        else
            learn_track = TK_TRACKS;
        return;
    }
    if (chord_track < TK_TRACKS) {
        if (!chord_refresh_due())
            return;
        uint8_t *view = tk_trig_visible(chord_track, chord_page);
        TkBuild build;
        TkRecipe voiced;
        int root;
        bool playing;
        if (!view || !read_chord(chord_track, &build, &root, &voiced, &playing)) {
            tk_chord_view_close();
            if (view)
                dk_fw_view_invalidate(view);
        } else if (chord_frame != chord_display_key(build, root, &voiced, playing))
            dk_fw_view_invalidate(view);
        return;
    }
    if (keys_track >= TK_TRACKS)
        return;
    bool renamed = false;
    if (keys_chord && chord_refresh_due()) {
        char name[12];
        renamed = tk_prog_view_chord_name(name, &keys_playing) != keys_chord_tag;
    }
    uint32_t pitches = keys_display_pitches();
    if (pitches == keys_pitches && !renamed)
        return;
    keys_pitches = pitches;
    uint8_t *view = tk_trig_visible(keys_track, KEYS_PAGE);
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

void tk_trig_encoder_reset(void)
{
    trace.use = false;
}

int32_t tk_trig_discrete_delta(int32_t delta, uint8_t track, uint8_t page, uint8_t encoder,
                               uint8_t step)
{
    if (!trace.use || trace.track != track || trace.page != page || trace.encoder != encoder ||
        trace.step != step || (delta > 0 && trace.residue < 0) || (delta < 0 && trace.residue > 0))
        trace = (EncoderTrace){track, page, encoder, step, 0, true};
    delta += trace.residue;
    trace.residue = delta % 4;
    return delta / 4;
}

static uint8_t chord_turn(uint8_t *view, uint8_t track, uint8_t *event, uint8_t knob)
{
    if (knob > 4)
        return 1;
    /* A held MIDI selector or a displayed default must not become part of an edit. */
    TkBuild build;
    TkRecipe voiced;
    int root;
    if (!tk_trig_build_edit(track, &build))
        return 1;
    chord_slots = tk_trig_memories(track, &chord_selected_slot);
    int current, low, high;
    switch (knob) {
    case 1:
        if (build.key && !chord_selected_slot)
            return 1;
        current = !chord_selected_slot && !build.type ? TK_BUILD_MAJ : build.type;
        low = chord_selected_slot ? TK_BUILD_AUTO : TK_BUILD_DIM;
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
        high = chord_selected_slot ? TK_BUILD_MAX_INV : TK_BUILD_AUTO_INV;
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
    int value = current + tk_trig_discrete_delta(delta, track, ALL_PAGES, knob, 0);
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
    if ((page == KEYS_PAGE && key == FIRST_ENCODER_KEY + 3) ||
        (page == ARP_PAGE && key == FIRST_ENCODER_KEY + 1))
        return true;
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
    if (active && (page == ARP_PAGE || page == KEYS_PAGE) && tk_trig_learn_read(track, NULL) >= 0) {
        bool encoder = key >= FIRST_ENCODER_KEY && key < FIRST_ENCODER_KEY + 8;
        if (key == KEY_YES || key == KEY_NO || encoder) {
            /* The YES release which selected LEARN must never confirm it. */
            if (flags & 1u) {
                if (!(flags & 8u))
                    learn_key = flags & 2u ? 0 : (uint8_t)key;
            } else if (learn_key == key) {
                learn_key = 0;
                if (!encoder)
                    tk_trig_learn_finish(track, key == KEY_YES);
                else if (key == FIRST_ENCODER_KEY + (page == ARP_PAGE ? 7 : 1) &&
                         tk_trig_open_notes)
                    tk_trig_open_notes(track, -1);
                dk_fw_view_invalidate(view);
            }
            return 1;
        }
    }
    if (tk_prog_view_key(view, track, page, active, key, flags))
        return 1;
    if (tk_perform_shown(track, page, active) && tk_perform_key(view, key, flags))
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
        if (i >= 4 && (flags & 11u) == 1u) {
            TkBuild build;
            int root;
            TkRecipe voiced;
            if (tk_trig_build_edit(track, &build)) {
                uint8_t ext = quick_ext[i - 4u];
                build.extension = build.extension == ext ? TK_BUILD_TRI : ext;
                if (tk_trig_build_write(track, &build)) {
                    read_build(track, &build, &root, &voiced);
                    dk_fw_view_invalidate(view);
                }
            }
        }
        if ((page == KEYS_PAGE ? i == 1 : i == 7) && (flags & 3u) == 3u && !(flags & 8u)) {
            tk_prog_view_open(view, track, page, true);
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
            } else if ((page == KEYS_PAGE && i == 3) || (page == ARP_PAGE && i == 1)) {
                tk_perform_open(view, track, page, page == ARP_PAGE);
            } else if (page == KEYS_PAGE && i == 7 && tk_trig_open_pool) {
                tk_trig_open_pool(track);
            } else if (tk_trig_open_notes) {
                TkParams params;
                bool have_params = tk_trig_display(track, &params);
                if (click_modified || (have_params && tk_chord_follows(params.chord))) {
                    tk_prog_view_open(view, track, page, click_modified);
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
    if (active && (page == ARP_PAGE || page == KEYS_PAGE) && knob >= 1 && knob <= 8 &&
        tk_trig_learn_read(track, NULL) >= 0)
        return 1;
    if (tk_prog_view_turn(view, track, page, active, knob, (int32_t)word(event, EVENT_VALUE)))
        return 1;
    if (tk_perform_shown(track, page, active) && knob >= 1 && knob <= 8 &&
        tk_perform_turn(view, (uint8_t)knob, (int32_t)word(event, EVENT_VALUE)))
        return 1;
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
        delta = tk_trig_discrete_delta(delta, track, (uint8_t)page, i, (uint8_t)step);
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
