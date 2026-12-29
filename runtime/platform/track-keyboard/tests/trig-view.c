#include "../src/progression-view.h"
#include "../src/progression-draw.h"
#include "../src/pattern-page.h"
#include "../src/split-view.h"
#include "../src/tonnetz.h"
#include "../src/track-native.h"
#include "../src/track-pool.h"
#include "../src/track-service.h"
#include "../src/trig-view.h"
#include "dk_fw_draw.h"
#include "dk_fw_input.h"
#include "dk_fw_mem.h"
#include "dk_fw_text.h"
#include "dk_fw_view.h"
#include "dk_fw_window.h"

#include <assert.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

void tk_trig_draw(uint8_t *, uint8_t *);
void tk_trig_refresh_keys(void);
uint8_t tk_trig_key(uint8_t *, uint8_t *);
uint8_t tk_trig_turn(uint8_t *, uint8_t *);
uint8_t tk_trig_turn_interface(uint8_t *, uint8_t *);
uint32_t tk_trig_parameter(uint8_t *, uint32_t);
void tk_trig_notes_title(char *, uint8_t, int, int);
uint8_t tk_chord_view_track(void);
void tk_chord_memory_changed(void);
uint16_t tk_chord_view_scale(uint8_t track);
bool tk_chord_keyboard_fold(uint8_t track);

_Alignas(4) static uint8_t view[0x194], editor[0x270], bitmap[1];
_Alignas(4) static uint8_t manager[0x20], node[12];
static uint32_t stock_pages[] = {1, 2}, midi_pages[] = {23, 24}, other_pages[] = {7, 8};
static uint32_t pages[4], event[6], view_vtable[0xc8 / 4], widget_vtable[0x80 / 4], widget;
static struct {
    unsigned code;
    int32_t raw;
} widget_draw[8];
static char labels[2][8][18], chord_voicing[12];
static char memory_names[TK_CHORD_MEMORIES][12], preview_name[24];
static char chord_type[12], chord_extension[12], builder_name[12], builder_key[8];
/* CHORDS: the chord's name and step beside the keys, the captions of the eight cells, the
 * text graphics of the bottom row, and the line of note names over the list or the map. */
static char chords_name[16], chords_step[12], chords_caption[8][8], chords_value[4][8],
    chords_notes[24], chords_place[24], chords_mode[8], chords_pads[16][5];
static char chords_status[8], chords_tap[4], chords_hint[12], chords_title[12], chords_length[12];
static uint16_t chords_changes, chords_cursor, chords_playing;
static uint16_t modifier_ink[4][5], key_edges[2];
static char neighbours[4][12], pad_labels[4][4];
static char vertices[3][3][4]; /* Tonnetz pitch names, bottom row first. */
static uint16_t map_notes, map_selected, map_bit;
static int map_x, map_y;
static uint16_t chords_keys; /* The notes marked on the octave of keys. */
static bool chords_octave;
static char chords_knob[4][8];
static unsigned chord_values_drawn;
static bool camera_only;
static unsigned camera_labels;
static uint8_t camera_pixels[64][128];
static unsigned focus, focus_touches, locks_drawn;
static uint16_t voice_group;
static TkPoolGrid pool_draft;
static bool pool_open, pool_editable, pool_busy;
static unsigned pool_applied, pool_cancelled;
static struct {
    uint16_t numbers, inverted, unavailable, owner;
    char mode[12], voices[16], prompt[24];
} pool_pixels;
static uint16_t held_pitches, sounding_pitches;
static bool keyboard_drawn, narrow_keyboard_drawn, audio_retrig;
static char last_toast[32];
static char attack_legend[TK_BUILD_NOTES][3];
static uint8_t selected_track;
static bool panel_open, pattern_down, track_down, split_requested;
static bool builder_requested;
static uint8_t requested_track = TK_TRACKS, requested_page;
static char split_title[24], split_page[16];
static char split_hint[2][24];
static char split_keys[16][6], split_suffix[16][6];
static uint16_t split_held, split_linked, split_octaves;
static uint16_t split_left, split_right;
static TkNotesDraft learning;
static bool learn_saved;
static struct {
    char header[24], count[8], prompt[24], footer[24], notes[TK_NOTES][8];
    unsigned latest, next, ticks;
} learn_screen;
bool tk_pattern_page_pending;

bool tk_scenes_tick(void)
{
    return false;
}

bool tk_pattern_page_shortcut(void)
{
    split_requested = track_down;
    builder_requested = false;
    requested_track = TK_TRACKS;
    tk_pattern_page_pending = pattern_down != track_down;
    return tk_pattern_page_pending;
}

void tk_pattern_page_chords(uint8_t track, uint8_t page, bool from_builder)
{
    assert(!panel_open);
    split_requested = false;
    builder_requested = from_builder;
    requested_track = track;
    requested_page = page;
    tk_pattern_page_pending = true;
}

void tk_pattern_page_open(void)
{
    if (split_requested && track_down)
        return;
    bool capture = tk_pattern_page_pending && builder_requested;
    uint8_t origin = tk_pattern_page_pending ? requested_track : TK_TRACKS;
    requested_track = TK_TRACKS;
    builder_requested = false;
    tk_pattern_page_pending = false;
    if (origin < TK_TRACKS && !tk_trig_visible(origin, requested_page))
        return;
    if (panel_open) {
        if (tk_split_visible())
            tk_split_view_close();
        else
            tk_prog_view_dismiss();
        return;
    }
    panel_open = true;
    if (split_requested)
        tk_split_view_open(view);
    else
        tk_prog_view_open(view, selected_track, TK_PATTERN_PAGE, capture);
}

void tk_pattern_page_close(void)
{
    panel_open = false;
}

uint8_t *tk_pattern_page_visible(void)
{
    return panel_open ? view : NULL;
}

uint8_t tk_pattern_page_track(void)
{
    return selected_track;
}

bool tk_pattern_page_selecting(void)
{
    return pattern_down || track_down;
}
static uint8_t stock_octaves[TK_TRACKS] = {5, 3};
static bool stock_fold;
static unsigned allocations, stock_keys, stock_turns, drawn, invalidations, edited, notes;
static unsigned lock_writes, track_writes, pools;
static int strum_lock = -1, arp_lock = -1;
static bool active, held, record;
static TkParams config;
static TkBuild build = {.type = TK_BUILD_MAJ};
static TkBuild held_selector;
static uint8_t filled_slots, selected_memory;
static const TkChordMemory saved_slots[TK_CHORD_MEMORIES] = {
    {.count = 4, .intervals = {0, 3, 7, 10}},
    {.count = 4, .intervals = {-5, 0, 4, 14}},
    {.count = 4, .intervals = {0, 4, 10, 14}},
    {.count = 4, .intervals = {0, 3, 7, 14}},
};
static int build_root = -1;
static TkPatternChord anchors[TK_STEPS], audition;
static bool func_down, refuse_write;
static unsigned changes;
static uint8_t audition_pitch;
static uint8_t track_key;
static int playing_now = -1;
static uint32_t blocks;
const uint32_t tk_trig_label_font = 0;

static uint32_t read(const uint8_t *p, unsigned offset)
{
    uint32_t result;
    memcpy(&result, p + offset, sizeof result);
    return result;
}

static void write(uint8_t *p, unsigned offset, uint32_t value)
{
    memcpy(p + offset, &value, sizeof value);
}

uintptr_t tk_fw_project(void)
{
    return 1;
}

uint32_t tk_trig_pattern_editors(uint32_t project)
{
    assert(project == 1);
    return 2;
}

uint32_t tk_trig_track_editor(uint32_t editors, uint32_t track)
{
    assert(editors == 2 && track < TK_TRACKS);
    return track + 1;
}

uint8_t tk_trig_keyboard_octave(uint32_t editor)
{
    assert(editor > 0 && editor <= TK_TRACKS);
    return stock_octaves[editor - 1];
}

uint8_t tk_trig_keyboard_fold(uint32_t editor)
{
    assert(editor > 0 && editor <= TK_TRACKS);
    return stock_fold;
}

void tk_trig_keyboard_octave_step(uint32_t editor, int32_t delta)
{
    assert(editor > 0 && editor <= TK_TRACKS && (delta == 1 || delta == -1));
    int octave = stock_octaves[editor - 1] + delta;
    if (octave >= 0 && octave < 10)
        stock_octaves[editor - 1] = (uint8_t)octave;
}

uint32_t tk_trig_stock_track(uint32_t model)
{
    assert(model == 1);
    return selected_track;
}

uint32_t tk_trig_stock_alloc(uint32_t size)
{
    assert(size == sizeof pages);
    ++allocations;
    return (uint32_t)(uintptr_t)pages;
}

uint8_t tk_trig_stock_held(uint32_t seq)
{
    assert(seq == (uint32_t)(uintptr_t)editor);
    return held;
}

uint8_t tk_trig_stock_live_record(uint32_t seq)
{
    assert(seq == (uint32_t)(uintptr_t)editor);
    return record;
}

void tk_trig_stock_mark_edited(uint32_t seq, uint32_t mark)
{
    assert(seq == (uint32_t)(uintptr_t)editor && mark == 1);
    ++edited;
}

uint8_t tk_trig_stock_key(uint8_t *p, uint8_t *ev)
{
    assert(p == view);
    uint32_t number = read(ev, 12);
    ++stock_keys;
    if (number == 1) {
        unsigned pages_count = (read(p, 0x80) - read(p, 0x7c)) / 4u;
        write(p, 0x90, (read(p, 0x90) + 1u) % pages_count);
    }
    return 0;
}

uint8_t tk_trig_stock_turn(uint8_t *p, uint8_t *ev)
{
    assert(p == view && ev == (uint8_t *)event);
    ++stock_turns;
    return 0;
}

uint32_t tk_trig_stock_parameter(uint8_t *p, uint32_t encoder)
{
    assert(p == view);
    return !encoder && audio_retrig ? 0x104 : 100 + encoder;
}

void tk_trig_focus_touch(uint8_t *tracker, uint32_t encoder)
{
    assert(tracker == view + 0x94 && encoder < 8);
    focus |= 1u << encoder;
    ++focus_touches;
}

uint8_t tk_trig_focus_active(uint8_t *tracker, uint32_t encoder)
{
    assert(tracker == view + 0x94 && encoder < 8);
    return (focus & (1u << encoder)) != 0;
}

static bool canopy;
static int32_t track_retrig;
static unsigned retrig_writes;

int tk_native_kind(uint8_t track)
{
    assert(track == selected_track);
    return canopy ? TK_NATIVE_CANOPY : TK_NATIVE_AUDIO;
}

static int32_t widget_read(uint8_t *parameter, uint32_t code)
{
    assert(parameter == (uint8_t *)&widget && code == 0x104);
    return track_retrig;
}

static void widget_write(uint8_t *parameter, uint32_t code, int32_t raw, uint32_t track,
                         uint32_t record_step)
{
    assert(parameter == (uint8_t *)&widget && code == 0x104 && track == selected_track);
    assert(!record_step && (raw == 0 || raw == 0x100));
    track_retrig = raw;
    ++retrig_writes;
}

static uint8_t *widget_access(uint8_t *p, uint32_t code, int32_t track)
{
    assert(p == view && (code == 0xcc || code == 0x104 || code == 0x107) && track == -1);
    return (uint8_t *)&widget;
}

static void widget_paint(uint8_t *parameter, uint32_t code, int32_t raw, uint32_t flags,
                         uint8_t *state, uint8_t *b, int32_t x, int32_t y)
{
    assert(parameter == (uint8_t *)&widget && b == bitmap && !flags);
    unsigned encoder = (unsigned)(state - (view + 0xb4)) / 20u;
    assert(encoder < 8 && state == view + 0xb4 + 20 * encoder);
    /* the stock widget origin of the cell, as on the stock TRIG and SRC pages */
    assert(x == 24 + 26 * (int)(encoder % 4) && y == (encoder < 4 ? 34 : 7));
    widget_draw[encoder].code = code;
    widget_draw[encoder].raw = raw;
}

void tk_trig_stock_draw(uint8_t *p, uint8_t *b)
{
    assert(p == view && b == bitmap);
    ++drawn;
    memset(widget_draw, 0, sizeof widget_draw);
    memset(labels, 0, sizeof labels);
    keyboard_drawn = narrow_keyboard_drawn = false;
    builder_name[0] = 0;
    locks_drawn = 0;
    chords_name[0] = chords_step[0] = chords_notes[0] = chords_place[0] = 0;
    chords_mode[0] = chords_status[0] = chords_hint[0] = chords_title[0] = 0;
    chords_tap[0] = chords_length[0] = 0;
    chords_changes = chords_cursor = chords_playing = 0;
    memset(chords_pads, 0, sizeof chords_pads);
    memset(modifier_ink, 0, sizeof modifier_ink);
    key_edges[0] = key_edges[1] = 0;
    memset(chords_caption, 0, sizeof chords_caption);
    memset(chords_knob, 0, sizeof chords_knob);
    memset(chords_value, 0, sizeof chords_value);
    memset(neighbours, 0, sizeof neighbours);
    memset(pad_labels, 0, sizeof pad_labels);
    memset(vertices, 0, sizeof vertices);
    map_notes = map_selected = map_bit = 0;
    memset(&learn_screen, 0, sizeof learn_screen);
    chords_keys = 0;
    chords_octave = false;
    chord_values_drawn = 0;
}

uint8_t *dk_fw_window_ui_states(void)
{
    return bitmap;
}

void dk_fw_window_toast(uint8_t *ui, const char *fmt, ...)
{
    assert(ui == bitmap);
    va_list args;
    va_start(args, fmt);
    vsnprintf(last_toast, sizeof last_toast, fmt, args);
    va_end(args);
}

void dk_fw_mem_free(uint8_t *p)
{
    assert(p == (uint8_t *)stock_pages || p == (uint8_t *)midi_pages);
}

void dk_fw_view_invalidate(uint8_t *p)
{
    assert(p == view);
    ++invalidations;
}

uint8_t *dk_fw_view_brain_instance(void)
{
    return bitmap;
}

uint8_t *dk_fw_view_brain_view_manager(uint8_t *brain)
{
    assert(brain == bitmap);
    return manager;
}

static unsigned learn_cell(int x, int y)
{
    assert(x >= 35 && x <= 110 && (x - 35) % 25 == 0);
    assert(y >= 9 && y <= 36 && (36 - y) % 9 == 0);
    return 4 * ((36 - y) / 9) + (x - 35) / 25;
}

void dk_fw_draw_fill_rect(uint8_t *b, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t color)
{
    assert(b == bitmap && x0 >= (panel_open ? 0 : 23) && y0 >= 0 &&
           x1 <= (panel_open ? 127 : 122) && y1 <= 52);
    if (pool_open) {
        if (!color) {
            memset(&pool_pixels, 0, sizeof pool_pixels);
            return;
        }
        int x = (x0 + x1) / 2;
        assert(x >= 29 && x <= 113 && (x - 29) % 12 == 0);
        uint16_t bit = (uint16_t)(1u << ((x - 29) / 12 + (y0 < 27 ? 8 : 0)));
        if (color == -1) {
            assert(x1 - x0 == 10 && y1 - y0 == 8);
            pool_pixels.inverted |= bit;
        } else if (x1 - x0 == 6)
            pool_pixels.owner |= bit;
        else
            pool_pixels.unavailable |= bit;
        return;
    }
    if (tk_split_visible()) {
        assert(x0 <= x1 && y0 <= y1);
        unsigned pad = (unsigned)(x0 + x1) / 32 + (y0 < 26 ? 8 : 0);
        assert(pad < 16);
        if (color == -1) {
            assert(x0 % 16 == 2 && x1 % 16 == 14 && y1 - y0 == 11);
            split_held |= (uint16_t)(1u << pad);
        } else if (x0 == x1 && y1 - y0 == 11) {
            assert(x0 % 16 == 1 || x0 % 16 == 15);
            if (x0 % 16 == 1)
                split_left |= (uint16_t)(1u << pad);
            else
                split_right |= (uint16_t)(1u << pad);
        } else if ((y0 == 0 || y0 == 27) && x1 - x0 == 8)
            split_linked |= (uint16_t)(1u << pad);
        else if ((y0 == 15 || y0 == 42) && x1 - x0 == 2)
            split_octaves |= (uint16_t)(1u << pad);
        return;
    }
    if (color == -1 && map_bit && x0 + x1 == 2 * map_x && y0 == map_y - 1 && y1 == map_y + 5)
        map_selected |= map_bit;
    if (panel_open && color == 1 && !strcmp(chords_mode, "KEYS")) {
        if (x0 == x1 && y1 - y0 == 8 && (y0 == 20 || y0 == 34)) {
            assert(x0 % 16 == 1 || x0 % 16 == 15);
            key_edges[x0 % 16 == 15] |= 1u << (x0 / 16 + (y0 == 20 ? 8 : 0));
        }
        if (x0 >= 67 && y0 == y1 && y0 >= 22 && y0 <= 26) {
            assert(x0 / 16 == x1 / 16 && x0 % 16 >= 3 && x1 % 16 <= 13);
            for (int x = x0; x <= x1; ++x)
                modifier_ink[x / 16 - 4][26 - y0] |= 1u << (13 - x % 16);
        }
    }
    if (learning.open && color) {
        if (color == -1)
            learn_screen.latest |= 1u << learn_cell((x0 + x1) / 2, y0 + 1);
        else if (x1 - x0 > 1)
            learn_screen.next |= 1u << learn_cell((x0 + x1) / 2, y0);
        else
            learn_screen.ticks |= 1u << learn_cell(x1, y0 - 2);
        return;
    }
    if (camera_only) {
        assert(x0 <= x1 && y0 <= y1 && y0 >= 14 && y1 <= 43);
        for (int y = y0; y <= y1; ++y)
            memset(&camera_pixels[y][x0], color != 0, x1 - x0 + 1);
        return;
    }
    if (color == -1 && tk_chord_view_track() != selected_track && tk_prog_view_step() == TK_STEPS) {
        int bottom = strum_lock >= 0 ? 33 : 6;
        assert(x0 == 102 && y0 == bottom && x1 == 122 && y1 == bottom + 18);
        ++locks_drawn;
    }
    if (color == 1 && x0 == 24 && y0 == 7 && x1 == 94 && y1 == 21)
        keyboard_drawn = true;
    if (color == 1 && x0 == 51 && y0 == 7 && x1 == 93 && y1 == 21)
        narrow_keyboard_drawn = true;
    static const uint8_t white[] = {0, 2, 4, 5, 7, 9, 11}, black[] = {1, 3, 0, 6, 8, 10};
    if (tk_prog_view_step() == TK_STEPS) {
        /* KEYS: the two sizes of octave on the lower row. Ignore single held-key dots. */
        if (keyboard_drawn || narrow_keyboard_drawn) {
            int width = narrow_keyboard_drawn ? 6 : 10;
            int x = x0 - (narrow_keyboard_drawn ? 51 : 24);
            if (color == 0 && y0 == 8 && y1 == 12 && x >= 0 && x < width * 7)
                chords_keys |= (uint16_t)(1u << white[x / width]);
            if (color == 1 && y0 == 15 && y1 == 19 && x >= 0 && x < width * 6)
                chords_keys |= (uint16_t)(1u << black[x / width]);
        }
        return;
    }
    /* Read pitch blocks relative to the octave in step selection, input or audition. */
    static int left, bottom;
    if (color == 1 && x1 - x0 == 42 && y1 - y0 == 14) {
        assert((x0 == 82 && y0 == 1) || (x0 == 52 && y0 == 27));
        left = x0;
        bottom = y0;
        chords_octave = true;
    }
    if (!chords_octave)
        return;
    int x = x0 - left, y = y0 - bottom;
    if (!color && y == 1 && y1 - y0 == 4 && x1 - x0 == 2 && x % 6 == 2 && x < 42)
        chords_keys |= (uint16_t)(1u << white[x / 6]);
    if (color == 1 && y == 8 && y1 - y0 == 4 && x1 - x0 == 1 && x % 6 == 5 && x < 36)
        chords_keys |= (uint16_t)(1u << black[x / 6]);
    /* Step selection leaves a gap between groups of four. */
    if (left == 82 && color == 1 && x1 - x0 == 4 && x0 >= 24 && y0 >= 18 && y1 <= 24 &&
        !chords_mode[0]) {
        int index = (x0 - 24) / 6;
        assert(index < 16 && x0 == 24 + 6 * index + index / 4);
        if (y0 == 20 && y1 == 22)
            chords_changes |= 1u << index;
        if (y0 == 18 && y1 == 18)
            chords_cursor |= 1u << index;
        if (y0 == 24 && y1 == 24)
            chords_playing |= 1u << index;
    }
}

void dk_fw_draw_invert_rect(uint8_t *b, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                            int32_t color)
{
    dk_fw_draw_fill_rect(b, x0, y0, x1, y1, color);
}

int32_t dk_fw_text_draw_box(uint8_t *b, uint8_t *f, int32_t x, int32_t y, int32_t align,
                            int32_t flags, const char *prefix, const char *fmt, ...)
{
    if (pool_open) {
        va_list args;
        va_start(args, fmt);
        if (x == 24 && y == 45)
            vsnprintf(pool_pixels.mode, sizeof pool_pixels.mode, fmt, args);
        else if (x == 120 && y == 45)
            vsnprintf(pool_pixels.voices, sizeof pool_pixels.voices, fmt, args);
        else if (x == 73 && y == 3)
            vsnprintf(pool_pixels.prompt, sizeof pool_pixels.prompt, fmt, args);
        else {
            assert(align == 1 && (y == 32 || y == 21));
            assert(x >= 29 && x <= 113 && (x - 29) % 12 == 0);
            int pad = (x - 29) / 12 + (y == 21 ? 8 : 0);
            assert(!strcmp(fmt, "%d") && va_arg(args, int) == pad + 1);
            pool_pixels.numbers |= (uint16_t)(1u << pad);
        }
        va_end(args);
        return 0;
    }
    if (tk_split_visible()) {
        assert(b == bitmap && x >= 0 && x <= 127 && y >= 0 && y <= 57);
        va_list args;
        va_start(args, fmt);
        if (x == 80 && (y == 0 || y == 13))
            vsnprintf(split_hint[y == 0], sizeof split_hint[0], fmt, args);
        else if (y == 57 && (x == 57 || x == 44))
            vsnprintf(split_title, sizeof split_title, fmt, args);
        else if (y == 57 && x == 126)
            vsnprintf(split_page, sizeof split_page, fmt, args);
        else if (x % 16 == 8) {
            unsigned i = (unsigned)x / 16 + (y < 27 ? 8 : 0);
            bool suffix = y == 3 || y == 30;
            assert(align == 1 && (suffix || y == 6 || y == 33 || y == 9 || y == 36));
            int length = vsnprintf(suffix ? split_suffix[i] : split_keys[i], sizeof split_keys[0],
                                   fmt, args);
            assert(length > 0 && length <= 2);
        } else if (y == 19 || y == 46) {
            assert(align == 1 && x % 32 == 16);
            unsigned i = (unsigned)x / 32 + (y == 19 ? 4 : 0);
            vsnprintf(labels[1][i], sizeof labels[0][0], fmt, args);
        } else {
            assert(align == 1 && x % 32 == 16 && (y == 0 || y == 13 || y == 27 || y == 40));
            unsigned i = (unsigned)x / 32 + (y < 27 ? 4 : 0);
            vsnprintf(labels[y == 13 || y == 40][i], sizeof labels[0][0], fmt, args);
        }
        va_end(args);
        return 0;
    }
    bool pattern_step = panel_open && x == 85 && y == 57 && align == 1;
    assert(b == bitmap && x >= (panel_open ? 0 : 23) && y >= 0 && x <= (panel_open ? 127 : 121) &&
           y <= (panel_open ? 57 : 52));
    if (learning.open) {
        va_list args;
        va_start(args, fmt);
        if (y == 46 && x == 24)
            vsnprintf(learn_screen.header, sizeof learn_screen.header, fmt, args);
        else if (y == 46 && x == 121)
            vsnprintf(learn_screen.count, sizeof learn_screen.count, fmt, args);
        else if (y == 23)
            vsnprintf(learn_screen.prompt, sizeof learn_screen.prompt, fmt, args);
        else if (y == 0)
            vsnprintf(learn_screen.footer, sizeof learn_screen.footer, fmt, args);
        else {
            assert(align == 1);
            unsigned i = learn_cell(x, y);
            vsnprintf(learn_screen.notes[i], sizeof learn_screen.notes[i], fmt, args);
        }
        va_end(args);
        return 0;
    }
    if (camera_only) {
        assert(align == 1 && x >= 28 && x <= 117 && y >= 15 && y <= 38);
        ++camera_labels;
        return 0;
    }
    if (tk_chord_view_track() == selected_track) {
        char *text = NULL;
        size_t size = 0;
        if (x == 111 && y == 40)
            text = chord_voicing, size = sizeof chord_voicing;
        else if ((x == 33 || x == 35) && y == 40)
            text = builder_key, size = sizeof builder_key;
        else if (x == 59 && y == 40)
            text = chord_type, size = sizeof chord_type;
        else if (x == 85 && y == 40)
            text = chord_extension, size = sizeof chord_extension;
        else if ((x == 73 || x == 121) && y == 19)
            text = preview_name, size = sizeof preview_name;
        else if (x == 24 && y == 19)
            text = builder_name, size = sizeof builder_name;
        else if (y == 1 && x >= 36 && !((x - 36) % 24))
            text = memory_names[(x - 36) / 24], size = sizeof memory_names[0];
        if (text) {
            va_list args;
            va_start(args, fmt);
            vsnprintf(text, size, fmt, args);
            va_end(args);
        }
        return 0;
    }
    if (tk_prog_view_step() < TK_STEPS) {
        /* Read the notes actually printed and inverted by the map renderer. */
        map_bit = 0;
        if (align == 1 && y >= 4 && y <= 40 && !strcmp(fmt, "%s")) {
            va_list args;
            va_start(args, fmt);
            const char *label = va_arg(args, const char *);
            for (unsigned i = 0; i < 12; ++i) {
                char note[4];
                *tk_trig_pitch_class_name(note, i) = 0;
                if (!strcmp(note, label)) {
                    map_bit = 1u << i;
                    map_notes |= map_bit;
                    map_x = x;
                    map_y = y;
                    break;
                }
            }
            va_end(args);
        }
        /* Step selection uses four encoder cells. In note entry, the
         * same four controls share the heading with the mode badge. */
        bool cell = x == 33 || x == 59 || x == 85 || x == 111;
        unsigned column = (unsigned)(x - 33) / 26u;
        char *text = NULL;
        size_t size = 0;
        if (panel_open && x == 40 && y == 57)
            text = chords_title, size = sizeof chords_title;
        else if ((x == 60 && y == 5) || (x == 54 && y == 9))
            text = chords_status, size = sizeof chords_status;
        else if ((x == 99 && y == 8) || (x == 74 && y == 9))
            text = chords_tap, size = sizeof chords_tap;
        else if ((x == 99 && y == 1 && !chords_tap[0]) || (x == 39 && y == 10) ||
                 (x == 60 && y == 7))
            text = chords_length, size = sizeof chords_length;
        else if ((x == 99 || x == 63) && y == 1)
            text = chords_hint, size = sizeof chords_hint;
        else if (panel_open && x == 112 && y == 47)
            text = chords_mode, size = sizeof chords_mode;
        else if (panel_open && x % 16 == 8 && (y == 36 || y == 22)) {
            text = chords_pads[(y == 22 ? 8 : 0) + x / 16];
            size = sizeof chords_pads[0];
        } else if (((x == 23 || x == 69) && y == 46) || (x == 73 && y == 18))
            text = chords_name, size = sizeof chords_name;
        else if (x == 126 && y == 46)
            text = chords_notes, size = sizeof chords_notes;
        else if (cell && y == 36) {
            text = chords_knob[column], size = sizeof chords_knob[0];
            ++chord_values_drawn;
        } else if (y == 47 && align == 1 && chords_notes[0])
            text = chords_place, size = sizeof chords_place;
        else if (y == 47 && (x == 11 || x == 35 || x == 59 || x == 83))
            text = chords_caption[(x - 11) / 24], size = sizeof chords_caption[0];
        else if (cell && (y == 27 || y == 0))
            text = chords_caption[column + (y ? 0u : 4u)], size = sizeof chords_caption[0];
        else if (cell && y == 7)
            text = chords_value[column], size = sizeof chords_value[0];
        else if (pattern_step)
            text = chords_step, size = sizeof chords_step;
        else if (y == 47 && x == 1 && !align)
            text = chords_notes, size = sizeof chords_notes;
        else if (panel_open && (x == 81 || x == 126) &&
                 ((y >= 5 && y <= 35 && (35 - y) % 10 == 0) ||
                  (y >= 10 && y <= 37 && (37 - y) % 9 == 0))) {
            unsigned row = y % 10 == 5 ? (35 - y) / 10 : (37 - y) / 9;
            text = x == 81 ? pad_labels[row] : neighbours[row];
            size = x == 81 ? sizeof pad_labels[0] : sizeof neighbours[0];
        } else if (((x == 6 || x == 34 || x == 62) && (y == 36 || y == 4)) ||
                   ((x == 20 || x == 48) && y == 20)) {
            unsigned row = (y - 4) / 16;
            unsigned pos = row == 1 ? (x - 20) / 28 : (x - 6) / 28;
            text = vertices[row][pos], size = sizeof vertices[0][0];
        } else if (x == 25 && y == 46)
            text = chords_notes, size = sizeof chords_notes;
        else if (x == 121 && y == 46)
            text = chords_place, size = sizeof chords_place;
        if (text) {
            va_list args;
            va_start(args, fmt);
            vsnprintf(text, size, fmt, args);
            va_end(args);
            if (x == 126 && align == 2) {
                int end = y == 46 ? 23 + 5 * (int)strlen(chords_name) : 87;
                assert(x - 5 * (int)strlen(text) > end);
            }
            if (text == chords_place && y == 47 && align == 1) {
                int half = 5 * (int)strlen(text) / 2;
                assert(x + half <= 95);
                assert(x - half >= 1 + 5 * (int)strlen(chords_notes));
            }
        }
        return 0;
    }
    if (x == 72 && (y == 32 || y == 18))
        return 0;
    assert(align == 1 && flags == 0 && !prefix);
    if (x == 72 && y == 0)
        x = 59; /* Store the F–G piano caption alongside the E–G one. */
    if (x == 30) {
        assert(y >= 1 && y <= 19 && (y - 1) % 6 == 0);
        va_list args;
        va_start(args, fmt);
        vsnprintf(attack_legend[(y - 1) / 6], sizeof attack_legend[0], fmt, args);
        va_end(args);
        return 0;
    }
    (void)f;
    /* the stock cell centres; a text value on the stock text graphic's rows (19 to 23, 46 to 50) */
    assert(x == 33 || x == 59 || x == 85 || x == 111 || (x == 98 && (y == 0 || y == 13)));
    unsigned encoder = (unsigned)(x - 33) / 26u + (y < 27 ? 4u : 0u);
    unsigned line = y == 13 || y == 40;
    assert(line || y == 0 || y == 27);
    va_list args;
    va_start(args, fmt);
    vsnprintf(labels[line][encoder], sizeof labels[line][encoder], fmt, args);
    va_end(args);
    return 0;
}

bool tk_trig_ready(uint8_t track)
{
    return active && track == 0;
}

uint8_t tk_trig_voice_capacity(uint8_t track)
{
    assert(track == 0);
    return 1;
}

uint16_t tk_trig_voice_group(uint8_t track)
{
    assert(track == 0);
    return voice_group;
}

uint16_t tk_trig_pitch_display(uint8_t track, uint16_t *pressed)
{
    assert(track == 0);
    *pressed = held_pitches;
    return sounding_pitches;
}

void tk_runtime_touch(uint8_t track)
{
    assert(track < TK_TRACKS);
}

bool tk_trig_display(uint8_t track, TkParams *out)
{
    assert(track == 0 || (tk_split_visible() && track == selected_track));
    *out = track ? tk_defaults() : config;
    return true;
}

bool tk_trig_pool(uint8_t track, enum TkPoolAction action, TkPoolGrid *grid)
{
    assert(track == 0);
    if (action == TK_POOL_OPEN) {
        ++pools;
        pool_open = pool_editable;
    } else if (action == TK_POOL_CANCEL) {
        ++pool_cancelled;
        pool_open = false;
    } else if (action == TK_POOL_APPLY && !pool_busy) {
        ++pool_applied;
        pool_open = false;
    }
    *grid = pool_draft;
    return pool_open;
}

uint8_t tk_trig_memories(uint8_t track, uint8_t *selected)
{
    (void)track;
    *selected = selected_memory;
    return filled_slots;
}

bool tk_trig_build_edit(uint8_t track, TkBuild *out)
{
    assert(track == 0);
    if (config.chord != TK_CHORD_BUILD)
        return false;
    *out = build;
    return true;
}

bool tk_trig_build_display(uint8_t track, TkBuild *out, int *root, TkRecipe *voiced)
{
    if (!tk_trig_build_edit(track, out))
        return false;
    if (held_selector.type)
        out->type = held_selector.type;
    if (held_selector.extension)
        out->extension = held_selector.extension;
    *root = build_root;
    if (build_root < 0)
        *voiced = (TkRecipe){0};
    else if (selected_memory)
        *voiced =
            tk_memory_chord(&saved_slots[selected_memory - 1], (uint8_t)build_root, TK_BUILD_NOTES);
    else
        *voiced = tk_build_chord(*out, (uint8_t)build_root, TK_BUILD_NOTES);
    return true;
}

bool tk_trig_build_write(uint8_t track, const TkBuild *value)
{
    assert(track == 0 && tk_valid_build(*value));
    bool changed = build.key != value->key;
    build = *value;
    if (changed && build.key && !selected_memory)
        build.type = TK_BUILD_AUTO;
    return true;
}

bool tk_trig_write(uint8_t track, enum TkControl control, int value)
{
    assert(track == 0 && !held && !record);
    ++track_writes;
    return tk_set_control(&config, control, value);
}

bool tk_trig_lock_display(uint8_t track, uint8_t step, TkParams *out, uint16_t *mask)
{
    assert(track == 0 && step == 17 && held);
    *out = config;
    out->chord = TK_CHORD_MIN;
    *mask = 1u << TK_CTL_CHORD;
    if (arp_lock >= 0) {
        out->arp = (uint8_t)arp_lock;
        *mask |= 1u << TK_CTL_ARP;
    }
    if (strum_lock >= 0) {
        out->strum_ms = (uint16_t)strum_lock;
        *mask |= 1u << TK_CTL_STRUM;
    }
    return true;
}

bool tk_trig_lock_write(uint8_t track, uint8_t step, enum TkControl control, int value, bool clear)
{
    assert(track == 0 && step == 17 && held);
    if (control == TK_CTL_ARP) {
        arp_lock = clear ? -1 : value;
        ++lock_writes;
        return true;
    }
    if (control == TK_CTL_STRUM) {
        strum_lock = clear ? -1 : value;
        return true;
    }
    assert(control == TK_CTL_CHORD);
    assert(clear ? value == 0 : value == TK_CHORD_DIM);
    ++lock_writes;
    return true;
}

bool tk_trig_open_notes(uint8_t track, int step)
{
    assert(track == 0 && !record && step == (held ? 17 : -1));
    ++notes;
    return true;
}

int tk_trig_learn_read(uint8_t track, TkNotesDraft *out)
{
    if (!learning.open || !learning.learn || learning.track != track)
        return -1;
    if (out)
        *out = learning;
    return learning.recipe.count;
}

void tk_trig_learn_finish(uint8_t track, bool save)
{
    assert(tk_trig_learn_read(track, NULL) >= 0);
    learn_saved = save;
    learning.open = false;
}

static unsigned next_anchor(void)
{
    unsigned next = (playing_now & 0xff) + 1;
    while (next < (unsigned)playing_now >> 8 && !anchors[next].voicing.count)
        ++next;
    return next;
}

bool tk_trig_progression_read(uint8_t step, bool exact, uint8_t *root, TkChordMemory *voicing)
{
    if (step == TK_PROG_CURRENT || step == TK_PROG_NEXT) {
        assert(!exact);
        if (playing_now < 0)
            return false;
        if (step == TK_PROG_NEXT) {
            unsigned next = next_anchor();
            step = next < (unsigned)playing_now >> 8 ? (uint8_t)next : 0;
        } else
            step = (uint8_t)playing_now;
    }
    assert(step < TK_STEPS);
    while (!anchors[step].voicing.count) {
        if (exact || !step)
            return false;
        --step;
    }
    *root = anchors[step].root;
    *voicing = anchors[step].voicing;
    return true;
}

bool tk_trig_progression_write(uint8_t step, uint8_t root, const TkChordMemory *voicing)
{
    /* a chord's root is a note, with no octave */
    assert(step < TK_STEPS && (!voicing || root < 12));
    if (refuse_write)
        return false;
    ++changes;
    anchors[step] = (TkPatternChord){.step = step, .root = root};
    if (voicing)
        anchors[step].voicing = *voicing;
    return true;
}

bool tk_trig_progression_memory(uint8_t track, uint8_t slot, TkChordMemory *out)
{
    assert(track == 0);
    if (slot >= TK_CHORD_MEMORIES || (slot && !(filled_slots & (1u << slot))))
        return false;
    *out = saved_slots[slot];
    return true;
}

static int preview_step = -1;
static int preview_time;

void tk_notes_stop_audition(void)
{
    preview_step = -1;
    audition = (TkPatternChord){0};
}

bool tk_trig_progression_audition(uint8_t track, uint8_t pitch, const TkPatternChord *chord)
{
    if (track & TK_AUDITION_SEQUENCE) {
        preview_step = 0;
        track &= ~(TK_AUDITION_SEQUENCE | TK_AUDITION_LOOP);
    }
    assert(track == selected_track);
    audition_pitch = pitch;
    audition = chord ? *chord : (TkPatternChord){0};
    return true;
}

uint8_t tk_trig_progression_key(uint8_t track)
{
    assert(track == selected_track);
    return track_key;
}

int tk_trig_progression_now(void)
{
    return playing_now;
}

static void press_transport(uint32_t code)
{
    assert(tk_prog_transport_key(code, 1));
    assert(tk_prog_transport_key(code, 16));
}

static void enter_record(unsigned code, unsigned taps)
{
    assert(tk_prog_transport_key(KEY_RECORD, 1));
    while (taps--)
        press_transport(code);
    assert(tk_prog_transport_key(KEY_RECORD, 16));
}

static void capture_at(int step)
{
    if (!tk_prog_view_recording(selected_track))
        enter_record(KEY_PLAY, 1);
    assert(playing_now == -1);
    preview_step = step;
}

uint32_t dk_fw_input_key_down(uint32_t code)
{
    assert(code == 17);
    return func_down;
}

uint32_t dkrt_blocks(void)
{
    return blocks;
}

static uint8_t last_edit;
static int last_amount, pattern_length = TK_STEPS;

/* The service edits the stored pattern; the page only asks. Nudge moves the stored change. */
int tk_trig_progression_edit(uint8_t edit, uint8_t step, int amount)
{
    if (edit == TK_PROG_LENGTH)
        return pattern_length;
    if (edit == TK_PROG_PREVIEW_STEP)
        return preview_step;
    if (edit == TK_PROG_PREVIEW_TIME)
        return preview_time;
    if (edit == TK_PROG_PLAY_SPAN) {
        assert(playing_now >= 0);
        step = (uint8_t)playing_now;
        while (step && !anchors[step].voicing.count)
            --step;
        return (125 << 16) | (next_anchor() << 8) | step;
    }
    last_edit = edit;
    last_amount = amount;
    if (edit != TK_PROG_NUDGE)
        return 2;
    if (!anchors[step].voicing.count || anchors[step + amount].voicing.count)
        return -1;
    anchors[step + amount] = anchors[step];
    anchors[step + amount].step = (uint8_t)(step + amount);
    anchors[step] = (TkPatternChord){0};
    return step + amount;
}

static uint8_t key(unsigned number, unsigned flags)
{
    event[3] = number;
    event[4] = flags;
    if (panel_open && tk_prog_view_is_open())
        return tk_prog_view_key(view, selected_track, TK_PATTERN_PAGE, true, number, flags);
    uint8_t used = tk_trig_key(view, (uint8_t *)event);
    if (tk_pattern_page_pending)
        tk_pattern_page_open();
    return used;
}

static uint8_t turn(unsigned encoder, int count)
{
    event[3] = encoder;
    event[4] = (uint32_t)count;
    if (panel_open && tk_prog_view_is_open())
        return tk_prog_view_turn(view, selected_track, TK_PATTERN_PAGE, true, encoder, count);
    return tk_trig_turn_interface(view + 4, (uint8_t *)event);
}

static void draw_page(void)
{
    if (panel_open && tk_prog_view_is_open()) {
        tk_trig_stock_draw(view, bitmap);
        tk_prog_view_draw(view, bitmap, NULL);
    } else
        tk_trig_draw(view, bitmap);
}

static void init_vector(uint32_t *original)
{
    write(view, 0x7c, (uint32_t)(uintptr_t)original);
    write(view, 0x80, (uint32_t)(uintptr_t)(original + 2));
    write(view, 0x84, (uint32_t)(uintptr_t)(original + 2));
    write(view, 0x90, 0);
}

static void note_driven_keyboard_redraw(void)
{
    active = true;
    write(view, 0x90, 3);
    view_vtable[4] = (uint32_t)(uintptr_t)tk_trig_draw;
    write(node, 0, (uint32_t)(uintptr_t)(manager + 0x14));
    write(node, 8, (uint32_t)(uintptr_t)view);
    write(manager, 0x1c, (uint32_t)(uintptr_t)node);
    tk_trig_draw(view, bitmap);
    unsigned before = invalidations;
    tk_trig_refresh_keys();
    assert(invalidations == before);

    held_pitches = 1;
    tk_trig_refresh_keys();
    tk_trig_refresh_keys();
    assert(invalidations == before + 1);

    sounding_pitches = 1;
    tk_trig_refresh_keys();
    assert(invalidations == before + 2);
    held_pitches = sounding_pitches = 0;
    tk_trig_refresh_keys();
    assert(invalidations == before + 3);

    /* An opaque modal removes the underlying view from the drawable suffix. */
    write(manager, 0x1c, (uint32_t)(uintptr_t)(manager + 0x14));
    held_pitches = 1;
    tk_trig_refresh_keys();
    assert(invalidations == before + 3);
    write(manager, 0x1c, (uint32_t)(uintptr_t)node);
    tk_trig_draw(view, bitmap);
    held_pitches = 0;
    tk_trig_refresh_keys();
    assert(invalidations == before + 4);
}

static void voice_pool_shows_the_live_draft(void)
{
    TkParams saved = config;
    config.chord = TK_CHORD_PLAY;
    pool_editable = true;
    pool_draft = (TkPoolGrid){.eligible = 0x7ffe, .borrowed = 2, .voices = 2, .limit = 4};
    assert(key(42, 1) && key(42, 16) && pool_open);
    tk_trig_draw(view, bitmap);
    assert(pool_pixels.numbers == UINT16_MAX && pool_pixels.inverted == 3);
    assert(pool_pixels.owner == 1 && pool_pixels.unavailable == 0x8000);
    assert(!strcmp(pool_pixels.mode, "AUTO") && !strcmp(pool_pixels.voices, "2/4 VOICES"));
    assert(!strcmp(pool_pixels.prompt, "YES AUTO  NO BACK"));
    unsigned before = invalidations, writes = track_writes;
    blocks += 40;
    tk_trig_refresh_keys();
    assert(invalidations == before && turn(8, 4) && track_writes == writes);
    pool_draft.selected = 0x4100;
    blocks += 40;
    tk_trig_refresh_keys();
    assert(invalidations == before + 1);
    tk_trig_draw(view, bitmap);
    assert(pool_pixels.inverted == 0x4101 && !strcmp(pool_pixels.voices, "3 VOICES"));
    assert(!strcmp(pool_pixels.mode, "SELECT") && !strcmp(pool_pixels.prompt, "YES PIN   NO BACK"));
    assert(key(KEY_NO, 1) && key(KEY_NO, 16) && !pool_open && pool_cancelled == 1);
    assert(key(42, 1) && key(42, 16) && pool_open);
    pool_busy = true;
    assert(key(KEY_YES, 1) && key(KEY_YES, 16) && pool_open && !pool_applied);
    pool_busy = false;
    assert(key(KEY_YES, 1));
    blocks += 40;
    tk_trig_refresh_keys();
    assert(key(KEY_YES, 16) && !pool_open && pool_applied == 1);
    /* Covering the native KEYS page immediately returns ownership to stock. */
    assert(key(42, 1) && key(42, 16) && pool_open);
    write(manager, 0x1c, (uint32_t)(uintptr_t)(manager + 0x14));
    blocks += 40;
    tk_trig_refresh_keys();
    assert(!pool_open && pool_cancelled == 2 && pool_applied == 1);
    write(manager, 0x1c, (uint32_t)(uintptr_t)node);
    pool_editable = false;
    config = saved;
}

static void learn_previews_each_note_until_confirmed(void)
{
    write(view, PAGE_INDEX, ARP_PAGE);
    learning = (TkNotesDraft){.open = true, .learn = true, .first_pitch = 60};
    assert(key(KEY_YES, 16) && learning.open); /* Release from choosing LEARN. */
    tk_trig_draw(view, bitmap);
    assert(!strcmp(learn_screen.header, "LEARN NOTES T01") && !strcmp(learn_screen.count, "0/16"));
    assert(!strcmp(learn_screen.prompt, "PLAY KEYS OR MIDI"));
    assert(!strcmp(learn_screen.footer, "NO CANCEL"));
    /* The idle preview may not starve a pending PTN+KB shortcut. */
    tk_pattern_page_pending = true;
    tk_trig_refresh_keys();
    assert(panel_open && !tk_pattern_page_pending);
    tk_prog_view_dismiss();
    assert(!panel_open && learning.open);

    unsigned writes = track_writes, keys = stock_keys;
    for (unsigned i = 1; i <= 8; ++i)
        assert(turn(i, 8));
    assert(track_writes == writes);
    assert(!key(18, 1) && !key(18, 16)); /* KEYBOARD and TRIG 1 still reach stock. */
    assert(!key(25, 1) && !key(25, 16) && stock_keys == keys + 4);

    static const int8_t intervals[] = {0, 0, -59, 67, -12, -1, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    static const char *const names[] = {"C5",  "C5", "C#0", "G10", "C4", "B4",  "C#5", "D5",
                                        "D#5", "E5", "F5",  "F#5", "G5", "G#5", "A5",  "A#5"};
    for (unsigned i = 0; i < TK_NOTES; ++i) {
        unsigned before = invalidations;
        learning.recipe.notes[i] = (TkRecipeNote){intervals[i], 100};
        ++learning.recipe.count;
        tk_trig_refresh_keys();
        tk_trig_refresh_keys();
        assert(invalidations == before + 1); /* Even a repeated pitch adds a cell. */
        tk_trig_draw(view, bitmap);
        for (unsigned j = 0; j < TK_NOTES; ++j)
            assert(!strcmp(learn_screen.notes[j], j <= i ? names[j] : ""));
        assert(learn_screen.latest == (1u << i));
        /* One underline, then a tick on each remaining empty cell. */
        assert(learn_screen.next == ((2u << i) & 0xffffu));
        assert(learn_screen.ticks == ((0xfffcu << i) & 0xffffu));
    }
    assert(!strcmp(learn_screen.count, "16/16") && !learn_screen.prompt[0]);
    assert(!strcmp(learn_screen.footer, "YES SAVE  NO CANCEL"));
    assert(key(KEY_YES, 1) && learning.open);
    assert(key(KEY_YES, 16) && !learning.open && learn_saved);

    write(view, PAGE_INDEX, KEYS_PAGE);
    learning.open = learning.step_scope = true;
    learning.step = 127;
    tk_trig_draw(view, bitmap);
    assert(!strcmp(learn_screen.header, "NOTES T01 S128"));
    assert(key(KEY_NO, 1) && learning.open);
    assert(key(KEY_NO, 16) && !learning.open && !learn_saved);
    tk_trig_draw(view, bitmap);
    assert(keyboard_drawn);
}

static void chord_menu_keeps_stored_values(void)
{
    const uint8_t menu[] = {
        TK_CHORD_PLAY, TK_CHORD_MAJ,       TK_CHORD_MIN,       TK_CHORD_DIM,       TK_CHORD_AUG,
        TK_CHORD_SUS2, TK_CHORD_SUS4,      TK_CHORD_MAJ6,      TK_CHORD_MIN6,      TK_CHORD_DOM7,
        TK_CHORD_MAJ7, TK_CHORD_MIN7,      TK_CHORD_ADD9,      TK_CHORD_BUILD,     TK_CHORD_USER,
        TK_CHORD_PROG, TK_CHORD_PROG_ROOT, TK_CHORD_PROG_TONE, TK_CHORD_PROG_SCALE};
    const TkParams before = config;
    unsigned original = read(view, PAGE_INDEX), opened = notes;
    for (unsigned page = ARP_PAGE; page <= KEYS_PAGE; ++page) {
        write(view, PAGE_INDEX, page);
        config.chord = TK_CHORD_PLAY;
        for (unsigned i = 1; i < sizeof menu; ++i)
            assert(turn(8, 4) && config.chord == menu[i]);
        assert(key(48, 1));
        ((uint8_t *)event)[EVENT_PUSHED] = 1;
        assert(turn(8, 4) && config.chord == TK_CHORD_PROG_SCALE);
        assert(turn(8, -4) && config.chord == TK_CHORD_USER);
        assert(turn(8, -4) && config.chord == TK_CHORD_BUILD);
        assert(turn(8, -4) && config.chord == TK_CHORD_MAJ);
        assert(turn(8, -4) && config.chord == TK_CHORD_PLAY);
        assert(turn(8, 8) && config.chord == TK_CHORD_BUILD);
        ((uint8_t *)event)[EVENT_PUSHED] = 0;
        assert(key(48, 16) && notes == opened && tk_chord_view_track() == TK_TRACKS);
        tk_trig_draw(view, bitmap);
        assert(!strcmp(labels[0][7], "CHRD") && !strcmp(labels[1][7], "BUILD"));
    }
    config = before;
    write(view, PAGE_INDEX, original);
}

static void build_controls_follow_the_trig_view(void)
{
    config.chord = TK_CHORD_BUILD;
    unsigned old_notes = notes, old_writes = track_writes;
    assert(key(48, 1) && key(48, 16));
    assert(tk_chord_view_track() == 0 && notes == old_notes);
    audition = (TkPatternChord){0};
    assert(key(41, 1) && key(41, 16) && audition.voicing.count == 3);
    audition = (TkPatternChord){0};
    assert(turn(3, 2) && build.extension == TK_BUILD_TRI);
    assert(turn(3, 6) && build.extension == TK_BUILD_7);
    for (unsigned i = 0; i < 4; ++i) {
        const uint8_t ext[] = {TK_BUILD_6, TK_BUILD_7, TK_BUILD_M7, TK_BUILD_9};
        assert(key(45 + i, 1) && key(45 + i, 16) && build.extension == ext[i]);
        assert(key(45 + i, 1) && key(45 + i, 16) && build.extension == TK_BUILD_TRI);
    }
    assert(key(46, 1) && key(46, 16) && build.extension == TK_BUILD_7);
    assert(key(41, 1) && turn(1, 4) && key(41, 16) && build.key == 1);
    assert(!audition.voicing.count);
    assert(turn(2, 4) && build.type == TK_BUILD_DIM);
    assert(turn(2, -4) && build.type == TK_BUILD_AUTO);
    assert(tk_chord_view_scale(0) == 0xab5);
    assert(turn(4, -4) && build.inversion == -1);
    tk_trig_draw(view, bitmap);
    assert(!strcmp(chord_voicing, "-1"));
    assert(!strcmp(builder_key, "C MAJ"));
    uint8_t original_key = build.key;
    build.key = TK_BUILD_MINOR_C + 1;
    tk_trig_draw(view, bitmap);
    assert(!strcmp(builder_key, "C#MIN"));
    build.key = original_key;
    assert(turn(4, 20) && build.inversion == TK_BUILD_AUTO_INV);
    assert(!tk_chord_keyboard_fold(0));
    stock_fold = true;
    assert(tk_chord_keyboard_fold(0) && !tk_chord_keyboard_fold(TK_TRACKS));
    stock_fold = false;
    stock_octaves[0] = 6; /* An ordinary KEYBOARD octave change. */
    assert(tk_chord_view_root_base(0) == 72 && tk_chord_view_root_base(1) == 36);
    assert(key(11, 1) && key(11, 16) && tk_chord_view_root_base(0) == 84);
    assert(key(14, 1) && key(14, 16) && tk_chord_view_root_base(0) == 72);
    stock_octaves[0] = 9;
    assert(key(11, 1) && key(11, 16) && tk_chord_view_root_base(0) == 108);
    stock_octaves[0] = 0;
    assert(key(14, 1) && key(14, 16) && tk_chord_view_root_base(0) == 0);
    stock_octaves[0] = 5;
    assert(track_writes == old_writes);

    tk_trig_draw(view, bitmap);
    assert(!strcmp(chord_voicing, "AUTO"));
    blocks = UINT32_MAX - 19u;
    tk_trig_refresh_keys();
    unsigned refreshed = invalidations;
    build_root = 62;
    blocks += 39;
    for (unsigned i = 0; i < 8; ++i)
        tk_trig_refresh_keys();
    assert(invalidations == refreshed);
    ++blocks;
    tk_trig_refresh_keys();
    assert(invalidations == refreshed + 1);
    assert(key(15, 1) && key(15, 16));
    assert(tk_chord_view_track() == TK_TRACKS && notes == old_notes + 1);
    assert(key(48, 1) && key(48, 16) && tk_chord_view_track() == 0);
    assert(key(12, 1) && key(12, 16) && tk_chord_view_track() == TK_TRACKS);
    tk_trig_draw(view, bitmap);
    assert(!strcmp(labels[1][2], "AUTO"));
    assert(turn(3, -4) && build.inversion == TK_BUILD_MAX_INV);
    tk_trig_draw(view, bitmap);
    assert(!strcmp(labels[1][2], "+3"));
    assert(turn(3, 4) && build.inversion == TK_BUILD_AUTO_INV);

    assert(key(48, 1) && key(48, 16) && tk_chord_view_track() == 0);
    held = true;
    write(editor, 0x258, 1u << 17);
    unsigned old_locks = lock_writes;
    assert(turn(8, 4) && lock_writes == old_locks + 1);
    assert(tk_chord_view_track() == TK_TRACKS);
    held = false;
}

static void memory_captions_and_edits(void)
{
    TkBuild previous = build;
    int previous_root = build_root;
    build = (TkBuild){0};
    build_root = -1;
    filled_slots = 15;
    selected_memory = 1;
    assert(key(48, 1) && key(48, 16) && tk_chord_view_track() == 0);
    assert(key(13, 1) && key(13, 16));
    tk_trig_draw(view, bitmap);
    assert(!strcmp(preview_name, "MEMORY  C"));
    assert(!strcmp(chord_type, "ORIG") && !strcmp(chord_extension, "ORIG"));
    assert(!strcmp(memory_names[0], "Cm7") && !strcmp(memory_names[1], "C+9"));
    assert(!strcmp(memory_names[2], "C9") && !strcmp(memory_names[3], "Cm+9"));
    unsigned before_store = invalidations;
    tk_chord_memory_changed(); /* Overwriting a filled slot leaves its bit set. */
    assert(invalidations == before_store + 1);
    build.key = TK_BUILD_MINOR_C + 2;
    tk_trig_draw(view, bitmap);
    assert(!strcmp(preview_name, "MEMORY  D") && !strcmp(memory_names[0], "Dm7"));
    assert(turn(2, 4) && build.type == TK_BUILD_DIM);
    assert(turn(2, -4) && build.type == TK_BUILD_AUTO);
    build_root = 61;
    build.key = 0;
    tk_trig_draw(view, bitmap);
    assert(!strcmp(memory_names[0], "C#m7") && !strcmp(memory_names[1], "C#+9"));
    assert(!strcmp(memory_names[2], "C#9") && !strcmp(memory_names[3], "USER"));
    filled_slots = 7;
    tk_trig_draw(view, bitmap);
    assert(!strcmp(memory_names[3], "--"));
    assert(turn(4, 4) && build.inversion == 1 && build.type == TK_BUILD_AUTO);
    assert(turn(4, 64) && build.inversion == TK_BUILD_MAX_INV);
    held_selector = (TkBuild){.type = TK_BUILD_MAJ, .extension = TK_BUILD_9};
    tk_trig_draw(view, bitmap);
    assert(!strcmp(chord_type, "MAJ") && !strcmp(chord_extension, "9"));
    assert(turn(4, -4) && build.inversion == 2);
    assert(build.type == TK_BUILD_AUTO && build.extension == TK_BUILD_TRI);
    assert(key(48, 1) && key(48, 16) && build.extension == TK_BUILD_9);
    assert(build.type == TK_BUILD_AUTO);
    assert(key(48, 1) && key(48, 16) && build.extension == TK_BUILD_TRI);
    assert(key(12, 1) && key(12, 16) && tk_chord_view_track() == TK_TRACKS);
    before_store = invalidations;
    tk_chord_memory_changed();
    assert(invalidations == before_store);
    held_selector = (TkBuild){0};
    filled_slots = selected_memory = 0;
    build = previous;
    build_root = previous_root;
}

static void save_displayed_chord(void)
{
    press_transport(KEY_RECORD);
    assert(tk_prog_view_led(LED_RECORD) == 0x11);
    assert(key(KEY_YES, 1) && key(KEY_YES, 16));
    assert(tk_prog_view_led(LED_RECORD) == 0x11);
    press_transport(KEY_RECORD);
}

static void progression_controls_use_the_pattern_grid(void)
{
    config.chord = TK_CHORD_PROG;
    assert(key(48, 1) && key(48, 16) && tk_prog_view_step() == 0);
    assert(turn(3, 8));
    assert(!anchors[0].voicing.count);
    assert(key(KEY_YES, 1) && key(KEY_YES, 16) && !anchors[0].voicing.count);
    save_displayed_chord();
    assert(anchors[0].voicing.intervals[3] == 10);
    assert(tk_prog_view_pad(1) && tk_prog_view_led(26) == 0x41 && tk_prog_view_led(27) == 0x71);
    /* PAGE and its lights as in GRID RECORDING: the page shown, the pattern's other pages, the rest */
    assert(tk_prog_view_pad(16) && tk_prog_view_step() == 16 && tk_prog_view_led(43) == 0x21);
    assert(tk_prog_view_led(42) == 0x0a && tk_prog_view_led(49) == 0x0a);
    pattern_length = 40;
    assert(tk_prog_view_led(44) == 0x0a && tk_prog_view_led(45) == 0x02);
    assert(tk_prog_view_pad(16) && tk_prog_view_step() == 32);
    assert(tk_prog_view_pad(16) && tk_prog_view_step() == 0);
    assert(tk_prog_view_pad(16) && tk_prog_view_step() == 16);
    /* the page that plays goes dark on the second half of each beat, shown or not */
    playing_now = 40 << 8 | 17;
    assert(tk_prog_view_led(43) == 0x21 && tk_prog_view_led(42) == 0x0a);
    playing_now = 40 << 8 | 18;
    assert(tk_prog_view_led(43) == 0x02 && tk_prog_view_led(42) == 0x0a);
    playing_now = 40 << 8 | 35;
    assert(tk_prog_view_led(44) == 0x02 && tk_prog_view_led(43) == 0x21);
    playing_now = -1;
    pattern_length = TK_STEPS;
    assert(tk_prog_view_pad(2) && tk_prog_view_step() == 18);

    assert(key(45, 1) && key(45, 16) && tk_prog_view_learning(0));
    assert(!tk_prog_view_note(1, 64));
    assert(tk_prog_view_note(0, 64) && tk_prog_view_note(0, 60));
    assert(tk_prog_view_note(0, 67) && tk_prog_view_note(0, 71) && tk_prog_view_note(0, 64));
    assert(key(41, 1) && key(41, 16));
    /* played E C G B: the chord keeps its pitches and is named from its root C; A plays it
     * in the octave of the track's keys */
    assert(audition.root == 0 && audition.voicing.count == 4);
    assert(audition_pitch == tk_chord_view_root_base(0));
    assert(!memcmp(audition.voicing.intervals, (int8_t[]){0, 4, 7, 11}, 4));
    /* The former FILL button must leave the draft in hand. */
    assert(key(48, 1) && key(48, 16) && !anchors[18].voicing.count);
    assert(key(10, 1) && key(10, 16) && !tk_prog_view_learning(0));
    assert(!anchors[18].voicing.count && tk_prog_view_step() == 18);
    save_displayed_chord();
    assert(anchors[18].root == 0 && anchors[18].voicing.count == 4);
    draw_page();

    assert(key(KEY_NO, 3) && key(KEY_NO, 16));
    assert(anchors[18].voicing.count && !strcmp(tk_prog_view_notice(), "RECORD FIRST"));
    press_transport(KEY_RECORD);
    assert(key(12, 3) && key(12, 16));
    assert(!anchors[18].voicing.count && tk_prog_view_step() == 18);
    press_transport(KEY_RECORD);
    assert(key(12, 1) && key(12, 16) && tk_prog_view_step() == TK_STEPS);
    assert(tk_prog_view_led(26) == -1 && !tk_prog_view_pad(0));
    assert(key(48, 1) && key(48, 16) && tk_prog_view_step() == 18);
    tk_prog_view_reset();
    assert(key(48, 1) && key(48, 16) && tk_prog_view_step() == 0);
    tk_prog_view_reset();
}

static void clear_anchors(void)
{
    memset(anchors, 0, sizeof anchors);
    tk_prog_view_reset();
    focus = 0;
}

static void keyboard_and_builder_show_the_playing_chord(void)
{
    const TkParams before = config;
    const unsigned writes = track_writes, edits = changes;
    const uint16_t dm = (1u << 2) | (1u << 5) | (1u << 9);
    const uint16_t d7 = (1u << 9) | (1u << 2) | (1u << 6) | 1u;
    anchors[0] = (TkPatternChord){.root = 2, .voicing = {3, {0, 3, 7}}};
    anchors[4] = (TkPatternChord){.step = 4, .root = 2, .voicing = {4, {-5, 0, 4, 10}}};

    /* The selected chord is named at rest. PLAY lights it without needing a sounding trig. */
    config.chord = TK_CHORD_PROG;
    draw_page();
    assert(narrow_keyboard_drawn && !strcmp(labels[0][5], "Dm") && !chords_keys);
    unsigned redraws = invalidations;
    playing_now = 16 << 8 | 1;
    blocks += 40;
    tk_trig_refresh_keys();
    assert(invalidations == redraws + 1);
    draw_page();
    assert(chords_keys == dm && !strcmp(labels[0][5], "Dm"));
    ++playing_now;
    blocks += 40;
    tk_trig_refresh_keys();
    assert(invalidations == redraws + 1);

    /* The wide keyboard follows too. A live key temporarily takes the display. */
    config.chord = TK_CHORD_BUILD;
    playing_now = 16 << 8 | 4;
    draw_page();
    assert(keyboard_drawn && chords_keys == d7);
    held_pitches = sounding_pitches = 1;
    tk_trig_refresh_keys();
    draw_page();
    assert(chords_keys == 1);
    held_pitches = sounding_pitches = 0;
    tk_trig_refresh_keys();
    draw_page();
    assert(chords_keys == d7);

    /* The builder names the inversion without inventing an octave or changing its controls. */
    assert(key(48, 1) && key(48, 16) && tk_chord_view_track() == 0);
    draw_page();
    assert(!strcmp(builder_name, "D7") && !strcmp(preview_name, "A D F# C"));
    assert(!strcmp(chord_type, "MAJ") && !strcmp(chord_extension, "TRI"));
    anchors[8] = (TkPatternChord){.step = 8, .root = 1, .voicing = {4, {0, 5, 7, 14}}};
    playing_now = 16 << 8 | 8;
    draw_page();
    assert(!strcmp(builder_name, "C#susadd9") && !strcmp(preview_name, "C#F#G#D#"));
    redraws = invalidations;
    playing_now = 16 << 8;
    blocks += 40;
    tk_trig_refresh_keys();
    assert(invalidations == redraws + 1);
    draw_page();
    assert(!strcmp(builder_name, "Dm") && !strcmp(preview_name, "D F A"));
    build_root = 60;
    held_pitches = 1;
    draw_page();
    assert(!strcmp(builder_name, "C") && !strcmp(preview_name, "C E G"));
    held_pitches = 0;
    draw_page();
    assert(!strcmp(builder_name, "Dm"));
    playing_now = -1;
    blocks += 40;
    tk_trig_refresh_keys();
    assert(invalidations == redraws + 2);
    draw_page();
    assert(!strcmp(builder_name, "C") && !strcmp(preview_name, "C E G"));
    assert(key(12, 1) && key(12, 16) && tk_chord_view_track() == TK_TRACKS);
    assert(track_writes == writes && changes == edits);
    build_root = -1;
    config = before;
    clear_anchors();
}

static void pattern_page_keeps_the_draft_between_sounds(void)
{
    clear_anchors();
    unsigned before = changes;
    selected_track = 0;
    pattern_down = true;
    assert(tk_prog_view_pad(17) && !panel_open);
    tk_trig_refresh_keys();
    assert(panel_open && tk_prog_view_led(26) == -1);
    assert(!tk_prog_view_pad(4));
    pattern_down = false;
    assert(tk_prog_view_pad(4));
    assert(tk_prog_view_turn(view, 0, TK_PATTERN_PAGE, true, 1, 8));
    assert(tk_prog_view_key(view, 0, TK_PATTERN_PAGE, true, 41, 1));
    TkPatternChord held_chord = audition;
    assert(held_chord.voicing.count);
    /* Passing TRK through to a TRIG page below must not close the editor. */
    assert(!tk_prog_view_key(view, 0, 3, true, 16, 1));
    selected_track = 1;
    tk_prog_view_poll();
    assert(tk_prog_view_track() == 1 && tk_prog_view_step() == 4 && !audition.voicing.count);
    assert(tk_prog_view_key(view, 1, TK_PATTERN_PAGE, true, 41, 1));
    assert(audition.root == held_chord.root && audition.voicing.count == held_chord.voicing.count);
    assert(audition_pitch == 36 && before == changes);
    assert(tk_prog_view_key(view, 1, TK_PATTERN_PAGE, true, 10, 1));
    assert(changes == before && !anchors[4].voicing.count);
    save_displayed_chord();
    assert(anchors[4].root == held_chord.root && changes == before + 1);
    assert(tk_prog_view_pad(17) && tk_prog_view_learning(1));
    assert(tk_prog_view_pad(2) && audition.root == 2 && audition_pitch == 36);
    assert(audition.voicing.count == 3 && changes == before + 1);
    tk_prog_view_reset();
    assert(!panel_open && !audition.voicing.count && !tk_prog_view_is_open());
    selected_track = 0;
}

static void progression_browsing_discards_unsaved_edits(void)
{
    clear_anchors();
    anchors[4] = (TkPatternChord){.step = 4, .root = 2, .voicing = {4, {0, 3, 7, 10}}};
    assert(key(48, 1) && key(48, 16) && tk_prog_view_pad(4) && tk_prog_view_step() == 4);
    /* Dm7 reopens as MIN with a seventh: EXT goes on to the major seventh */
    assert(turn(3, 4));
    assert(anchors[4].voicing.intervals[3] == 10);
    unsigned before = changes;
    /* Browsing away from a draft leaves the old chord intact. */
    assert(tk_prog_view_pad(5) && tk_prog_view_step() == 5);
    assert(changes == before && anchors[4].voicing.intervals[3] == 10);
    assert(tk_prog_view_pad(4) && turn(3, 4));
    save_displayed_chord();
    assert(tk_prog_view_pad(5) && changes == before + 1);
    assert(anchors[4].root == 2 &&
           !memcmp(anchors[4].voicing.intervals, (int8_t[]){0, 3, 7, 11}, 4));
    /* Neither the arrows nor PAGE may populate an empty step while browsing. */
    assert(turn(1, 4) && key(KEY_RIGHT, 1) && key(KEY_RIGHT, 16));
    assert(tk_prog_view_step() == 6 && !anchors[5].voicing.count);
    assert(turn(1, 4) && tk_prog_view_pad(16) && tk_prog_view_step() == 16);
    assert(!anchors[6].voicing.count && changes == before + 1);
    assert(key(KEY_LEFT, 1) && key(KEY_LEFT, 16) && tk_prog_view_step() == 15);
    /* a voicing no builder shape gives stays a user chord: EXT leaves it alone */
    anchors[8] = (TkPatternChord){.step = 8, .root = 0, .voicing = {3, {0, 5, 10}}};
    assert(tk_prog_view_pad(8) && turn(3, 4));
    save_displayed_chord();
    assert(tk_prog_view_pad(9));
    assert(!memcmp(anchors[8].voicing.intervals, (int8_t[]){0, 5, 10}, 3));
    /* NO closes without saving */
    assert(turn(1, 4) && key(12, 1) && key(12, 16) && !anchors[9].voicing.count);
    clear_anchors();
}

static void progression_roots_walk_the_track_key(void)
{
    clear_anchors();
    track_key = 1; /* C major */
    assert(key(48, 1) && key(48, 16) && tk_prog_view_step() == 0);
    /* the first chord starts on the tonic; ROOT walks the scale with each degree's quality */
    assert(turn(1, 4));
    save_displayed_chord();
    assert(tk_prog_view_pad(4));
    assert(anchors[0].root == 2 && !memcmp(anchors[0].voicing.intervals, (int8_t[]){0, 3, 7}, 3));
    /* a new step starts from the chord in effect and goes on in the key */
    assert(turn(1, 8));
    save_displayed_chord();
    assert(tk_prog_view_pad(8));
    assert(anchors[4].root == 5 && !memcmp(anchors[4].voicing.intervals, (int8_t[]){0, 4, 7}, 3));
    /* a saved chord is transposed by ROOT, not requalified */
    assert(tk_prog_view_pad(4) && turn(1, 4));
    save_displayed_chord();
    assert(tk_prog_view_pad(8));
    assert(anchors[4].root == 6 && !memcmp(anchors[4].voicing.intervals, (int8_t[]){0, 4, 7}, 3));
    /* a chord has no octave: the editor shows its notes on one octave of keys, and ROOT
     * goes round them */
    assert(tk_prog_view_pad(4));
    focus = 0;
    draw_page();
    assert(!strcmp(chords_name, "F#") && chords_octave);
    assert(chords_keys == (1u << 6 | 1u << 10 | 1u << 1));
    assert(turn(1, 24));
    save_displayed_chord();
    assert(tk_prog_view_pad(8) && anchors[4].root == 0);
    assert(tk_prog_view_pad(4) && turn(1, -4));
    save_displayed_chord();
    assert(tk_prog_view_pad(8) && anchors[4].root == 11);
    /* in the key too: up from B is C, down from C is B */
    assert(tk_prog_view_pad(12) && turn(1, 4));
    save_displayed_chord();
    assert(tk_prog_view_pad(8));
    assert(anchors[12].root == 0 && !memcmp(anchors[12].voicing.intervals, (int8_t[]){0, 4, 7}, 3));
    assert(tk_prog_view_pad(13) && turn(1, -4));
    save_displayed_chord();
    assert(tk_prog_view_pad(8));
    assert(anchors[13].root == 11 &&
           !memcmp(anchors[13].voicing.intervals, (int8_t[]){0, 3, 6}, 3));
    track_key = 0;
    clear_anchors();
}

static void progression_grid_recording_stamps_and_clears(void)
{
    for (unsigned full = 0; full < 2; ++full) {
        clear_anchors();
        unsigned before = changes;
        anchors[2] = (TkPatternChord){.step = 2, .root = 2, .voicing = {3, {0, 3, 7}}};
        anchors[16] = (TkPatternChord){.step = 16, .root = 5, .voicing = {3, {0, 4, 7}}};
        anchors[18] = (TkPatternChord){.step = 18, .root = 5, .voicing = {3, {0, 4, 7}}};
        if (full)
            tk_pattern_page_open();
        else
            assert(key(48, 1) && key(48, 16));
        /* An unarmed tap selects a saved chord, even on a second tap. */
        assert(tk_prog_view_pad(2) && tk_prog_view_pad(2) && tk_prog_view_step() == 2);
        assert(changes == before && anchors[2].voicing.count);
        assert(tk_prog_view_led(28) == 0x41);
        press_transport(KEY_RECORD);
        draw_page();
        assert(!chords_status[0] && !chords_tap[0] && !chords_hint[0]);
        assert(tk_prog_view_led(28) == 0x11);
        assert(!tk_prog_view_learning(0) && !tk_prog_view_recording(0));
        assert(tk_prog_view_led(LED_RECORD) == 0x11);
        /* Dm on step 3 is the stamp, even over a later, inherited F. */
        assert(tk_prog_view_pad(3) && changes == before + 1);
        assert(anchors[3].root == 2 && anchors[3].voicing.intervals[1] == 3);
        assert(tk_prog_view_led(29) == 0x11);
        assert(tk_prog_view_pad(3) && changes == before + 1);
        assert(tk_prog_view_pad(TK_PROG_PAD_UP | 3) && changes == before + 2 &&
               !anchors[3].voicing.count);
        assert(tk_prog_view_led(29) == 0x01);
        assert(tk_prog_view_pad(16) && tk_prog_view_step() == 16);
        assert(tk_prog_view_pad(3) && anchors[19].root == 2 && anchors[19].voicing.count);
        assert(tk_prog_view_pad(2) && tk_prog_view_pad(TK_PROG_PAD_UP | 2));
        assert(!anchors[18].voicing.count && changes == before + 4);
        assert(tk_prog_view_pad(2) && anchors[18].root == 2 && changes == before + 5);
        assert(turn(1, 4));
        refuse_write = true;
        assert(tk_prog_view_pad(4) && !anchors[20].voicing.count && tk_prog_view_step() == 18);
        refuse_write = false;
        assert(tk_prog_view_pad(4) && anchors[20].voicing.count && anchors[20].root != 2);
        assert(anchors[18].root == 2 && changes == before + 6);
        assert(turn(1, 4) && tk_prog_view_pad(16));
        assert(changes == before + 6);
        assert(tk_prog_view_pad(5) && changes == before + 7);
        assert(tk_prog_view_pad(5));
        blocks += 500;
        tk_prog_view_poll();
        assert(tk_prog_view_pad(TK_PROG_PAD_UP | 5) && changes == before + 7);
        /* A pending tap cannot delete a step after the RECORD light goes out. */
        assert(tk_prog_view_pad(5));
        press_transport(KEY_RECORD);
        assert(tk_prog_view_pad(TK_PROG_PAD_UP | 5) && changes == before + 7);
        assert(tk_prog_view_led(31) == 0x41);
        assert(tk_prog_view_pad(2) && anchors[18].voicing.count && changes == before + 7);
        clear_anchors();
    }
}

static void progression_grid_moves_do_not_write_the_stamp(void)
{
    clear_anchors();
    anchors[16] = (TkPatternChord){.step = 16, .root = 5, .voicing = {3, {0, 4, 7}}};
    tk_pattern_page_open();
    unsigned before = changes;
    press_transport(KEY_RECORD);
    assert(turn(1, 4) && tk_prog_view_pad(16) && tk_prog_view_step() == 16);
    press_transport(KEY_RECORD);
    assert(key(KEY_RIGHT, 1) && key(KEY_RIGHT, 16) && tk_prog_view_step() == 17);
    assert(anchors[16].root == 5 && changes == before);
    /* Borrow the pads from KEYS. Holding the F selects it without
     * forgetting which layout to restore when the grid closes. */
    assert(tk_prog_view_pad(17) && tk_prog_view_learning(0));
    press_transport(KEY_RECORD);
    assert(tk_prog_view_pad(0));
    blocks += 500;
    tk_prog_view_poll();
    assert(tk_prog_view_pad(TK_PROG_PAD_UP | 0) && tk_prog_view_step() == 16);
    press_transport(KEY_RECORD);
    assert(tk_prog_view_learning(0) && changes == before);
    clear_anchors();
}

static void progression_step_and_jump_record_one_complete_gesture(void)
{
    clear_anchors();
    pattern_length = 16;
    assert(!tk_prog_transport_key(KEY_PLAY, 1));
    tk_pattern_page_open();
    unsigned before = changes;
    enter_record(KEY_STOP, 1);
    assert(tk_prog_view_learning(0) && !tk_prog_view_recording(0));
    draw_page();
    assert(!strcmp(tk_prog_view_notice(), "Step Rec: Standard"));
    blocks += 2999;
    tk_prog_view_poll();
    assert(tk_prog_view_notice());
    ++blocks;
    tk_prog_view_poll();
    assert(!tk_prog_view_notice());
    assert(!strcmp(chords_title, "STEP REC") && !strcmp(chords_length, "4"));
    assert(tk_prog_view_led(LED_KEYBOARD) == 0x01 && tk_prog_view_pad(7));
    assert(tk_prog_view_step() == 7 && changes == before);
    blocks = 1200;
    assert(tk_prog_view_led(LED_RECORD) == 0x11 && tk_prog_view_led(33) == 0x1a);
    blocks += 800;
    assert(tk_prog_view_led(LED_RECORD) == 0x01 && tk_prog_view_led(33) == 0x01);
    assert(tk_prog_view_pad(0) && tk_prog_view_step() == 0);
    assert(tk_prog_view_note(0, 60) && tk_prog_view_note(0, 64) && tk_prog_view_note(0, 67));
    assert(tk_prog_view_note(0, 60 | 128) && tk_prog_view_note(0, 67 | 128));
    assert(changes == before && !tk_prog_view_step());
    assert(tk_prog_view_note(0, 64 | 128) && tk_prog_view_step() == 1);
    assert(changes == before + 1 && anchors[0].voicing.count == 3);
    assert(tk_prog_view_led(26) == 0x11);
    press_transport(KEY_PLAY);
    assert(preview_step == 0 && playing_now == -1);
    assert(tk_prog_view_led(26) == 0x71);
    press_transport(KEY_STOP);
    assert(tk_prog_view_learning(0) && preview_step == -1);
    /* The original RECORD was released before this second gesture. */
    enter_record(KEY_STOP, 1);
    draw_page();
    assert(!strcmp(tk_prog_view_notice(), "Step Rec: Jump") && !strcmp(chords_title, "JUMP REC"));
    assert(turn(6, 4));
    draw_page();
    assert(!strcmp(chords_length, "5"));
    assert(tk_prog_view_pad(17) && tk_prog_view_led(LED_KEYBOARD) == 0x71);
    assert(tk_prog_view_pad(2) && tk_prog_view_pad(TK_PROG_PAD_UP | 2));
    assert(tk_prog_view_pad(TK_PROG_PAD_UP | 17) && tk_prog_view_led(LED_KEYBOARD) == 0x01);
    assert(anchors[1].root == 2 && tk_prog_view_step() == 6);
    refuse_write = true;
    assert(tk_prog_view_note(0, 65) && tk_prog_view_note(0, 65 | 128));
    assert(tk_prog_view_step() == 6 && !anchors[6].voicing.count);
    refuse_write = false;
    assert(turn(5, 4) && tk_prog_view_pad(17));
    /* Jump straight to the first neighbour without playing a root first. */
    assert(tk_prog_view_pad(12) && tk_prog_view_step() == 11 && anchors[6].voicing.count);
    assert(tk_prog_view_pad(12) && !tk_prog_view_step() && anchors[11].voicing.count);
    assert(tk_prog_view_pad(TK_PROG_PAD_UP | 17));
    assert(tk_prog_view_pad(11) && anchors[11].voicing.count && tk_prog_view_led(37) == 0x11);
    assert(key(KEY_NO, 1) && key(KEY_NO, 16) && !anchors[11].voicing.count);
    assert(tk_prog_view_step() == 12 && tk_prog_view_led(37) == 0x01);
    press_transport(KEY_RECORD);
    assert(!tk_prog_view_notice());
    enter_record(KEY_STOP, 1);
    assert(!strcmp(tk_prog_view_notice(), "Step Rec: Jump"));
    press_transport(KEY_RECORD);
    enter_record(KEY_STOP, 2);
    assert(!strcmp(tk_prog_view_notice(), "Step Rec: Standard"));
    assert(tk_prog_view_pad_key(5, true) && anchors[12].voicing.count && tk_prog_view_step() == 13);
    assert(turn(6, -4));
    press_transport(KEY_RECORD);
    assert(!tk_prog_view_learning(0) && !tk_prog_view_recording(0));
    assert(playing_now == -1);
    clear_anchors();
    pattern_length = TK_STEPS;
}

static void progression_records_played_chords_at_the_local_step(void)
{
    clear_anchors();
    assert(key(48, 1) && key(48, 16));
    unsigned before = changes, stock = stock_keys;
    /* An empty local loop can run, take a punch-in and keep its own time. */
    press_transport(KEY_PLAY);
    assert(preview_step == 0 && playing_now == -1 && tk_prog_view_led(LED_PLAY) == 0x21);
    draw_page();
    assert(!strcmp(chords_name, "REST"));
    assert(turn(5, 4) && tk_prog_view_pad(17) && tk_prog_view_pad(17));
    assert(preview_step == 0 && turn(5, -4) && preview_step == 0);
    preview_step = 17;
    tk_prog_view_poll();
    assert(tk_prog_view_display_step() == 17);
    assert(tk_prog_view_pad(2) && tk_prog_view_step() == 18 && changes == before);
    capture_at(4);
    assert(tk_prog_view_recording(0) && tk_prog_view_learning(0));
    assert(tk_prog_view_led(LED_RECORD) == 0x11);
    assert(!tk_prog_view_recording(1) && !tk_prog_view_note(1, 64) && changes == before);
    assert(tk_prog_view_note(0, 64) && tk_prog_view_note(0, 60) && tk_prog_view_note(0, 67));
    assert(tk_prog_view_step() == 4 && anchors[4].root == 0 && !anchors[3].voicing.count);
    assert(anchors[4].voicing.count == 3 &&
           !memcmp(anchors[4].voicing.intervals, (int8_t[]){0, 4, 7}, 3));
    before = changes;
    capture_at(5);
    assert(tk_prog_view_note(0, 64 | 0x80) && tk_prog_view_note(0, 60 | 0x80));
    assert(tk_prog_view_note(0, 67 | 0x80) && changes == before && !anchors[5].voicing.count);
    assert(preview_step == 5 && audition.voicing.count == 3);
    blocks += 600;
    capture_at(0);
    assert(tk_prog_view_pad(9) && tk_prog_view_pad(0) && tk_prog_view_pad(4));
    assert(anchors[0].root == 9 && !memcmp(anchors[0].voicing.intervals, (int8_t[]){-9, -5, 0}, 3));
    blocks += 600;
    assert(tk_prog_view_note(0, 65) && anchors[0].root == 5 && anchors[0].voicing.count == 3);
    blocks += 600;
    capture_at(3);
    assert(tk_prog_view_note(0, 62) && tk_prog_view_step() == 3 && anchors[3].root == 2);
    before = changes;
    press_transport(KEY_PLAY);
    tk_prog_view_poll();
    assert(!tk_prog_view_recording(0) && !tk_prog_view_learning(0) && preview_step == 3);
    assert(tk_prog_view_pad(2) && tk_prog_view_step() == 2 && changes == before);
    press_transport(KEY_STOP);
    assert(stock_keys == stock && playing_now == -1 && preview_step == -1);
    /* The moving white playhead passes over the yellow chord changes. */
    playing_now = 16 << 8 | 7;
    assert(tk_prog_view_led(26 + 7) == 0x71 && tk_prog_view_led(26 + 6) == 0x01);
    assert(tk_prog_view_led(26 + 2) == 0x01 && tk_prog_view_led(26 + 3) == 0x41);
    playing_now = 16 << 8 | 2;
    assert(tk_prog_view_led(26 + 2) == 0x71 && tk_prog_view_led(26 + 7) == 0x01);
    playing_now = 16 << 8 | 3;
    assert(tk_prog_view_led(26 + 3) == 0x71 && tk_prog_view_led(26 + 2) == 0x01);
    playing_now = -1;
    assert(tk_prog_view_led(26 + 3) == 0x41 && tk_prog_view_led(26 + 2) == 0x71);
    playing_now = 16 << 8 | 7;
    blocks += 40;
    unsigned before_playhead = invalidations;
    tk_trig_refresh_keys();
    assert(invalidations == before_playhead + 1);
    blocks += 40;
    tk_trig_refresh_keys();
    assert(invalidations == before_playhead + 1);
    assert(key(12, 1) && key(12, 16));
    /* the KEYS page of a following track names the chord that sounds */
    draw_page();
    assert(!strcmp(labels[0][5], "C"));
    playing_now = -1;
    clear_anchors();
}

static void progression_keys_audition_step_and_draft(void)
{
    clear_anchors();
    tk_notes_stop_audition();
    unsigned before = changes;
    anchors[10] = (TkPatternChord){.step = 10, .root = 8, .voicing = {3, {0, 3, 7}}};
    assert(key(48, 1) && key(48, 16) && !audition.voicing.count);
    /* Stopped on KEYS, the step pad plays what it selects, including a
     * preceding change held into this step, or the default before it. */
    assert(tk_prog_view_pad(10) && audition.root == 8 && audition.voicing.count == 3);
    assert(audition.voicing.intervals[1] == 3 && audition_pitch == tk_chord_view_root_base(0));
    assert(tk_prog_view_pad(0) && audition.root == 0 && audition.voicing.count == 3);
    assert(tk_prog_view_pad(11) && audition.root == 8 && audition.voicing.intervals[1] == 3);
    assert(tk_prog_view_pad(16) && !audition.voicing.count);
    assert(key(13, 1) && key(13, 16) && !audition.voicing.count);
    assert(tk_prog_view_pad(17) && tk_prog_view_learning(0) && !audition.voicing.count);

    /* One pad builds a chord, a quality pad changes it and held pitches
     * replace it. Only the last release stops the draft. */
    assert(tk_prog_view_pad(0) && audition.root == 0 && audition.voicing.count == 3);
    assert(tk_prog_view_pad(13) && audition.voicing.intervals[1] == 3);
    assert(tk_prog_view_note(0, 65) && audition.voicing.count == 2);
    assert(tk_prog_view_note(0, 60 | 0x80) && audition.voicing.count == 2);
    assert(tk_prog_view_note(0, 65 | 0x80) && !audition.voicing.count);
    assert(tk_prog_view_pad(2) && audition.root == 2);
    assert(key(41, 3) && key(41, 16) && preview_step == 0);
    assert(tk_prog_view_note(0, 62 | 0x80) && preview_step == 0);
    assert(key(41, 1) && key(41, 16) && preview_step == -1);
    assert(tk_prog_view_pad(2) && audition.voicing.count);
    assert(turn(5, 4) && !audition.voicing.count);
    assert(turn(5, -4) && tk_prog_view_learning(0));
    assert(tk_prog_view_note(0, 62 | 0x80) && !audition.voicing.count);
    assert(changes == before);

    /* Single chords use the live preview channel while transport runs.
     * REC's own per-note monitor must not get a duplicate audition. */
    playing_now = 32 << 8;
    assert(tk_prog_view_note(0, 62) && audition.root == 2 && audition.voicing.count == 3);
    assert(tk_prog_view_note(0, 62 | 0x80) && !audition.voicing.count);
    playing_now = -1;
    assert(tk_prog_view_pad(2) && audition.voicing.count);
    capture_at(0);
    assert(tk_prog_view_recording(0) && !audition.voicing.count && changes == before);
    assert(tk_prog_view_note(0, 60) && audition.voicing.count == 3);
    assert(changes == before + 1 && anchors[0].voicing.count == 3);
    /* D was held before REC. Its release cannot end the new C, even
     * after the playhead moves while the native target stays on C. */
    capture_at(0);
    assert(tk_prog_view_note(0, 62 | 0x80) && changes == before + 1);
    assert(tk_prog_view_note(0, 65) && changes == before + 2);
    assert(anchors[0].root == 0 && anchors[0].voicing.count == 2);
    assert(anchors[0].voicing.intervals[1] == 5);
    press_transport(KEY_STOP);
    assert(!tk_prog_view_recording(0) && tk_prog_view_learning(0));
    /* Both the panel and MIDI hold the new D. Late releases from the
     * recording cannot silence it, and each new owner gets a release. */
    assert(tk_prog_view_pad(2) && tk_prog_view_note(0, 62));
    assert(tk_prog_view_note(0, 60 | 0x80) && tk_prog_view_note(0, 65 | 0x80));
    assert(tk_prog_view_note(0, 62 | 0x80) && audition.voicing.count == 3);
    assert(tk_prog_view_note(0, 62 | 0x80) && !audition.voicing.count);
    assert(tk_prog_view_pad(2) && audition.voicing.count && changes == before + 2);
    assert(key(12, 1) && key(12, 16) && !audition.voicing.count);
    clear_anchors();
}

static void progression_keys_choose_chords_of_the_key(void)
{
    clear_anchors();
    track_key = 1; /* C major. */
    assert(key(48, 1) && key(48, 16) && tk_prog_view_pad(0));
    assert(key(45, 1) && key(45, 16) && tk_prog_view_learning(0));
    /* one key gives the chord of its degree: D in C major is D minor */
    assert(tk_prog_view_note(0, 62) && tk_prog_view_note(0, 62 | 0x80));
    /* the keys light as in the chord builder: the notes of C major, and the four types */
    assert(tk_prog_view_led(26 + 2) == 0x41 && tk_prog_view_led(26 + 1) == 0x01);
    assert(tk_prog_view_led(26 + 12) == 0x72 && tk_prog_view_led(26 + 14) == 0x72);
    /* the type key of the chord's quality is bright: D minor lights MIN */
    assert(tk_prog_view_led(26 + 13) == 0x71);
    draw_page();
    /* TRIG 14 latches MIN, as in the chord builder: C is then C minor in C major */
    assert(tk_prog_view_pad(13) && tk_prog_view_led(26 + 13) == 0x71);
    assert(tk_prog_view_note(0, 60) && tk_prog_view_note(0, 60 | 0x80));
    assert(tk_prog_view_led(26 + 13) == 0x71 && tk_prog_view_led(26 + 14) == 0x72);
    /* KEYBOARD closes and opens the note keys as E does */
    assert(tk_prog_view_pad(17) && !tk_prog_view_learning(0));
    assert(tk_prog_view_pad(17) && tk_prog_view_learning(0));
    /* A panel pad and its MIDI twin keep the full chord through both releases. */
    assert(tk_prog_view_pad(2) && tk_prog_view_note(0, 62));
    assert(tk_prog_view_note(0, 62 | 0x80) && audition.voicing.count == 3);
    assert(tk_prog_view_note(0, 62 | 0x80) && !audition.voicing.count);
    assert(key(10, 1) && key(10, 16));
    assert(!anchors[0].voicing.count);
    save_displayed_chord();
    assert(anchors[0].root == 2 && anchors[0].voicing.count == 3);
    assert(anchors[0].voicing.intervals[1] == 3 && anchors[0].voicing.intervals[2] == 7);
    /* the next key replaces it; a key outside the scale takes the next degree up */
    assert(key(45, 1) && key(45, 16));
    assert(tk_prog_view_note(0, 66) && tk_prog_view_note(0, 66 | 0x80));
    assert(key(10, 1) && key(10, 16));
    assert(anchors[0].root == 2);
    save_displayed_chord();
    assert(anchors[0].root == 7 && anchors[0].voicing.intervals[1] == 4);
    /* keys held together are the chord itself */
    assert(key(45, 1) && key(45, 16));
    assert(tk_prog_view_note(0, 60) && tk_prog_view_note(0, 65) && tk_prog_view_note(0, 67));
    assert(tk_prog_view_note(0, 60 | 0x80) && tk_prog_view_note(0, 65 | 0x80));
    assert(tk_prog_view_note(0, 67 | 0x80) && key(10, 1) && key(10, 16));
    assert(anchors[0].root == 7);
    save_displayed_chord();
    assert(anchors[0].root == 0 && anchors[0].voicing.count == 3);
    assert(anchors[0].voicing.intervals[1] == 5 && anchors[0].voicing.intervals[2] == 7);
    /* while recording, one key per change writes a diatonic progression */
    capture_at(8);
    assert(tk_prog_view_recording(0));
    assert(tk_prog_view_note(0, 65) && anchors[8].root == 5 && anchors[8].voicing.count == 3);
    assert(anchors[8].voicing.intervals[1] == 4 && tk_prog_view_note(0, 65 | 0x80));
    press_transport(KEY_STOP);
    assert(key(12, 1) && key(12, 16));
    track_key = 0;
    clear_anchors();
}

static void progression_list_and_whole_edits(void)
{
    clear_anchors();
    anchors[0] = (TkPatternChord){.step = 0, .root = 0, .voicing = {3, {0, 4, 7}}};
    anchors[8] = (TkPatternChord){.step = 8, .root = 5, .voicing = {3, {0, 4, 7}}};
    anchors[24] = (TkPatternChord){.step = 24, .root = 7, .voicing = {3, {0, 4, 7}}};
    assert(key(48, 1) && key(48, 16) && tk_prog_view_step() == 0);
    /* B shows every change; LEFT and RIGHT then step from change to change */
    assert(key(42, 1) && key(42, 16));
    draw_page();
    assert(key(15, 1) && key(15, 16) && tk_prog_view_step() == 8);
    assert(key(15, 1) && key(15, 16) && tk_prog_view_step() == 24);
    assert(key(15, 1) && key(15, 16) && tk_prog_view_step() == 24);
    assert(key(13, 1) && key(13, 16) && tk_prog_view_step() == 8);
    assert(key(42, 1) && key(42, 16));
    /* Copy is read-only. No editing shortcut may write a pending draft outside REC. */
    unsigned before = changes;
    assert(turn(3, 4));
    assert(key(43, 1) && key(43, 16) && last_edit == TK_PROG_COPY);
    const uint8_t edits[][2] = {{KEY_RIGHT, 3}, {KEY_UP, 1}, {KEY_DOWN, 3}, {44, 1}};
    for (unsigned i = 0; i < sizeof edits / sizeof edits[0]; ++i) {
        assert(key(edits[i][0], edits[i][1]) && key(edits[i][0], 16));
        assert(!strcmp(tk_prog_view_notice(), "RECORD FIRST") && last_edit == TK_PROG_COPY);
        assert(changes == before && tk_prog_view_step() == 8 && anchors[8].voicing.count == 3);
    }
    assert(tk_prog_view_pad(0) && tk_prog_view_pad(8));
    press_transport(KEY_RECORD);
    assert(key(42, 1) && key(42, 16));
    draw_page();
    assert(!strcmp(chords_notes, "CHANGES"));
    assert(key(42, 1) && key(42, 16));
    /* FUNC + RIGHT moves the chord under the cursor, and the cursor with it */
    assert(key(15, 3) && key(15, 16) && tk_prog_view_step() == 9);
    assert(anchors[9].root == 5 && !anchors[8].voicing.count &&
           !strcmp(tk_prog_view_notice(), "CHORD MOVED"));
    /* an empty step has nothing to move */
    press_transport(KEY_RECORD);
    assert(tk_prog_view_pad(12));
    press_transport(KEY_RECORD);
    assert(key(13, 3) && key(13, 16) && !strcmp(tk_prog_view_notice(), "NO ROOM"));
    /* UP and DOWN transpose every chord. With FUNC they move all chords one step. */
    assert(key(11, 1) && key(11, 16) && last_edit == TK_PROG_TRANSPOSE && last_amount == 1);
    assert(key(14, 3) && key(14, 16) && last_edit == TK_PROG_ROTATE && last_amount == -1);
    /* C copies the progression and D pastes it from the cursor */
    assert(key(43, 1) && key(43, 16) && last_edit == TK_PROG_COPY);
    assert(key(44, 1) && key(44, 16) && last_edit == TK_PROG_PASTE);
    assert(!strcmp(tk_prog_view_notice(), "CHORDS PASTED"));
    press_transport(KEY_RECORD);
    assert(key(12, 1) && key(12, 16));
    clear_anchors();
}

/* F and G have no action. H is reserved for MAP. */
static void check_unused_chords_controls(bool map_pads)
{
    unsigned before = changes, step = tk_prog_view_step();
    bool learning_before = tk_prog_view_learning(0);
    for (unsigned knob = 6; knob <= 8; ++knob) {
        assert(!widget_draw[knob - 1].code && !chords_caption[knob - 1][0]);
        assert(turn(knob, 4) && turn(knob, -4));
        if (knob != 8 || !map_pads) {
            assert(!chords_value[knob - 5][0]);
            assert(key(40 + knob, 1) && key(40 + knob, 16));
        }
    }
    assert(!tk_prog_view_recording(0) && tk_prog_view_learning(0) == learning_before);
    assert(tk_prog_view_step() == step && changes == before);
}

static void progression_page_has_the_stock_cells(void)
{
    clear_anchors();
    anchors[0] = (TkPatternChord){.step = 0, .root = 2, .voicing = {3, {0, 3, 7}}};
    assert(key(48, 1) && key(48, 16) && tk_prog_view_step() == 0);
    draw_page();
    /* The piano shares the bottom row with MODE. Encoder values stay above their labels. */
    assert(chords_octave && chords_keys == (1u << 2 | 1u << 5 | 1u << 9));
    assert(!strcmp(chords_name, "Dm") && !strcmp(chords_step, "STEP 1"));
    assert(!strcmp(chords_caption[0], "ROOT") && !strcmp(chords_caption[1], "TYPE"));
    assert(!strcmp(chords_caption[2], "EXT") && !strcmp(chords_caption[3], "INV"));
    assert(!strcmp(chords_caption[4], "MODE") && !chords_status[0]);
    assert(!widget_draw[4].code && !strcmp(chords_value[0], "KEYS"));
    check_unused_chords_controls(false);
    /* Keep both value and label visible during and after an edit. */
    assert(turn(3, 4));
    draw_page();
    assert(!strcmp(chords_knob[2], "6") && !strcmp(chords_caption[2], "EXT"));
    assert(!strcmp(chords_name, "Dm6*"));
    focus = 0;
    blocks += 800;
    tk_prog_view_poll();
    draw_page();
    assert(!strcmp(chords_caption[2], "EXT") && !strcmp(chords_knob[2], "6"));
    /* Arming via the transport shows the keys without saving the draft. */
    unsigned before = changes;
    capture_at(0);
    assert(tk_prog_view_recording(0) && changes == before);
    draw_page();
    assert(!widget_draw[6].code && !chords_caption[6][0] && !strcmp(chords_title, "REC"));
    assert(chords_octave && !chords_caption[0][0]);
    assert(!strcmp(chords_step, "STEP 1") && !strcmp(chords_notes, "Dm6*"));
    assert(!strcmp(chords_place, "D F A B"));
    press_transport(KEY_STOP);
    assert(!tk_prog_view_recording(0) && !tk_prog_view_learning(0) && changes == before);
    draw_page();
    assert(!strcmp(chords_name, "Dm6*") && !chords_status[0]);
    assert(key(12, 1) && key(12, 16));
    /* Keep the same step and chord positions, even for a long chord name. */
    clear_anchors();
    anchors[0] = (TkPatternChord){.step = 0, .root = 1, .voicing = {4, {0, 5, 7, 11}}};
    assert(key(48, 1) && key(48, 16) && key(45, 1) && key(45, 16));
    draw_page();
    assert(!strcmp(chords_step, "STEP 1") && !strcmp(chords_notes, "C#susmaj7"));
    assert(key(12, 1) && key(12, 16));
    clear_anchors();
}

static void open_net(void)
{
    assert(key(48, 1) && key(48, 16) && turn(5, 4));
    draw_page();
    assert(!strcmp(chords_caption[4], "MODE") && !strcmp(chords_value[0], "MAP"));
    assert(!widget_draw[4].code && !tk_prog_view_learning(0));
    assert(key(45, 1) && key(45, 16) && tk_prog_view_learning(0));
}

static void progression_audition_keeps_the_editor_in_place(void)
{
    clear_anchors();
    unsigned before = changes;
    assert(key(48, 1) && key(48, 16) && key(45, 1) && key(45, 16));
    assert(key(41, 3) && key(41, 16) && !strcmp(tk_prog_view_notice(), "NO CHORDS"));
    anchors[4] = (TkPatternChord){.step = 4, .root = 7, .voicing = {3, {0, 4, 7}}};
    assert(key(41, 3) && key(41, 16) && preview_step == 0);
    draw_page();
    assert(!strcmp(chords_notes, "S01/128") && !strcmp(chords_place, "A STOP"));
    assert(tk_prog_view_led(26) == 0x71 && tk_prog_view_led(30) == 0x41);
    preview_step = 127;
    tk_prog_view_animate();
    draw_page();
    assert(!strcmp(chords_notes, "S128/128") && tk_prog_view_step() == 0);
    assert(key(12, 1) && key(12, 16) && preview_step == -1 && tk_prog_view_learning(0));
    assert(key(12, 1) && key(12, 16));

    open_net();
    assert(tk_prog_view_pad(14) && audition.root == 9);
    assert(key(41, 3) && key(41, 16) && preview_step == 0 && audition.root == 9);
    assert(key(41, 1) && key(41, 16) && preview_step == -1);
    assert(key(41, 1) && key(41, 16) && audition.root == 9 && preview_step == -1);
    assert(key(41, 3) && key(41, 16) && preview_step == 0);
    preview_step = -1;
    tk_prog_view_poll();
    draw_page();
    assert(!strcmp(chords_notes, "Am*") && changes == before && tk_prog_view_learning(0));
    playing_now = 16 << 8;
    assert(key(41, 3) && key(41, 16) && !strcmp(tk_prog_view_notice(), "STOP FIRST"));
    playing_now = -1;
    assert(key(41, 3) && key(41, 16) && preview_step == 0);
    assert(tk_prog_view_pad(15) && preview_step == -1 && audition.root == 0);
    assert(key(41, 3) && key(41, 16) && preview_step == 0);
    clear_anchors();
    assert(preview_step == -1 && changes == before);
}

/* Before and after the pan the root lies near x=61, on the y=29 edge.
 * Count only the part of its marker outside the triangle, so neither
 * the solid face nor the changing length of its edges can pass this test. */
static int root_marker_pixels(TkNetCamera camera, unsigned frame, int dir)
{
    camera.frame = frame;
    memset(camera_pixels, 0, sizeof camera_pixels);
    tk_prog_camera_draw(&camera, bitmap, NULL, 0);
    int lit = 0;
    for (int d = 1; d <= 3; ++d)
        for (int x = 58; x <= 67; ++x)
            lit += camera_pixels[29 - dir * d][x];
    return lit;
}

static void net_camera_tracks_the_audition(void)
{
    clear_anchors();
    camera_only = true;
    TkNetCamera jump = tk_net_camera((TkNetTriangle){0, 1}, (TkNetTriangle){6, -1});
    int leaving = root_marker_pixels(jump, 3, jump.from.dir);
    int arriving = root_marker_pixels(jump, 13, jump.to.dir);
    assert(leaving > 0 && leaving < root_marker_pixels(jump, 1, jump.from.dir));
    assert(arriving > 0 && arriving < root_marker_pixels(jump, 15, jump.to.dir));
    /* Every inversion of the camera direction must stay inside its pane.
     * Include sharp note labels and both orientations of all three folds. */
    for (int a = -1; a <= 1; a += 2)
        for (int b = -1; b <= 1; b += 2)
            for (int i = 0; i < 12; ++i) {
                TkNetCamera camera = tk_net_camera((TkNetTriangle){1, a}, (TkNetTriangle){i, b});
                for (unsigned f = 0; f < 16; ++f) {
                    if (!camera.motion && f)
                        break;
                    camera.frame = f;
                    camera_labels = 0;
                    tk_prog_camera_draw(&camera, bitmap, NULL, 0);
                    if (camera.motion == TK_NET_ZOOM && f == 8)
                        assert(!camera_labels);
                    if (!f)
                        assert(camera_labels >= 3);
                }
            }
    camera_only = false;
    anchors[0] = (TkPatternChord){.root = 0, .voicing = {3, {0, 4, 7}}};
    anchors[4] = (TkPatternChord){.root = 6, .voicing = {3, {0, 3, 7}}};
    anchors[8] = (TkPatternChord){.root = 2, .voicing = {3, {0, 5, 7}}};
    anchors[12] = (TkPatternChord){.root = 9, .voicing = {3, {0, 3, 7}}};
    open_net();
    preview_time = (125 << 16) | 125;
    assert(key(41, 3) && key(41, 16));
    preview_step = 2;
    preview_time = (125 << 16) | 45;
    tk_prog_view_animate();
    draw_page();
    assert(!strcmp(chords_name, "C") && !strcmp(chords_notes, "S03"));
    preview_step = 4;
    tk_prog_view_poll();
    draw_page();
    assert(!strcmp(chords_name, "F#m") && !strcmp(chords_notes, "S05"));
    preview_step = 8;
    tk_prog_view_animate();
    draw_page();
    assert(!strcmp(chords_name, "Dsus") && !strcmp(chords_notes, "S09"));
    assert(map_notes == 0xfff && map_selected == tk_pattern_chord_classes(&anchors[8]));
    preview_step = 14;
    tk_prog_view_animate();
    draw_page();
    assert(!strcmp(chords_name, "Am") && tk_prog_view_step() == 0);
    assert(key(12, 1) && key(12, 16));
    preview_time = 0;
    clear_anchors();
}

static void pattern_keyboard_playback_owns_the_value_row(void)
{
    clear_anchors();
    anchors[0] = (TkPatternChord){.root = 0, .voicing = {3, {0, 4, 7}}};
    anchors[8] = (TkPatternChord){.step = 8, .root = 1, .voicing = {4, {0, 5, 7, 14}}};
    tk_pattern_page_open();
    assert(panel_open && !tk_prog_view_learning(0));
    playing_now = (32 << 8) | 8;
    tk_prog_view_poll();
    tk_trig_stock_draw(view, bitmap);
    tk_prog_view_draw(view, bitmap, NULL);
    /* A-D follow the sounding chord. STOP restores the editor's own values. */
    assert(chords_octave && chord_values_drawn == 4);
    assert(!strcmp(chords_knob[0], "C#") && !strcmp(chords_knob[1], "SUS") &&
           !strcmp(chords_knob[2], "ADD9") && !strcmp(chords_knob[3], "0"));
    assert(chords_keys == tk_pattern_chord_classes(&anchors[8]));
    assert(!strcmp(chords_step, "STEP 9") && !strcmp(chords_name, "C#susadd9"));
    assert(!strcmp(chords_notes, "C# F# G# D#"));
    assert(!strcmp(chords_caption[0], "ROOT") && !strcmp(chords_caption[3], "INV"));
    assert(!strcmp(chords_value[0], "KEYS") && !chords_value[3][0]);
    assert(!strcmp(chords_title, "CHORDS") && !chords_status[0]);
    playing_now = -1;
    tk_prog_view_poll();
    tk_trig_stock_draw(view, bitmap);
    tk_prog_view_draw(view, bitmap, NULL);
    assert(chords_octave && chord_values_drawn == 4);
    assert(!strcmp(chords_knob[0], "C") && !strcmp(chords_knob[1], "MAJ") &&
           !strcmp(chords_knob[2], "TRI") && !strcmp(chords_knob[3], "0"));
    assert(chords_changes == 0x101 && chords_cursor == 1 && !chords_playing);
    assert(!strcmp(chords_step, "STEP 1") && !tk_prog_view_step());
    clear_anchors();
}

static void pattern_recording_reacts_between_display_polls(void)
{
    clear_anchors();
    tk_pattern_page_open();
    assert(tk_prog_view_turn(view, 0, TK_PATTERN_PAGE, true, 5, 4));
    assert(!tk_prog_view_learning(0));
    unsigned before = changes;
    /* REC + PLAY can be followed by a pad before the next screen refresh.
     * MAP was selected, but its pads were off. Record a complete chord. */
    capture_at(7);
    assert(tk_prog_view_pad(2) && tk_prog_view_step() == 7 && tk_prog_view_learning(0));
    assert(anchors[7].root == 2 && anchors[7].voicing.count == 3 && changes == before + 1);
    assert(tk_prog_view_recording(0) && tk_prog_view_note(0, 62 | 0x80));
    assert(changes == before + 1);
    tk_trig_stock_draw(view, bitmap);
    tk_prog_view_draw(view, bitmap, NULL);
    assert(!strcmp(chords_title, "REC") && !strcmp(chords_mode, "MAP"));
    /* Leaving LIVE RECORDING during playback hands the pads back to step selection. */
    press_transport(KEY_PLAY);
    assert(tk_prog_view_pad(7) && !tk_prog_view_learning(0) && preview_step == 7);
    assert(changes == before + 1);
    press_transport(KEY_STOP);
    tk_trig_stock_draw(view, bitmap);
    tk_prog_view_draw(view, bitmap, NULL);
    assert(!strcmp(chords_title, "CHORDS") && !strcmp(chords_value[0], "MAP"));
    clear_anchors();
}

static void transport_follows_without_moving_the_editor(void)
{
    clear_anchors();
    unsigned before = changes;
    anchors[0] = (TkPatternChord){.root = 0, .voicing = {3, {0, 4, 7}}};
    anchors[4] = (TkPatternChord){.step = 4, .root = 6, .voicing = {3, {0, 3, 7}}};
    anchors[8] = (TkPatternChord){.step = 8, .root = 2, .voicing = {3, {0, 5, 7}}};
    open_net();
    assert(turn(3, 4)); /* Unsaved C6 draft at step 1. */
    blocks += 800;
    playing_now = (16 << 8) | 2;
    tk_prog_view_poll();
    draw_page();
    assert(!strcmp(chords_name, "C") && !strcmp(chords_place, "PLAY"));
    assert(!tk_prog_view_step());
    assert(tk_prog_view_led(26) == 0x41 && tk_prog_view_led(30) == 0x72);
    unsigned drawn_before = invalidations;
    tk_prog_view_poll();
    assert(invalidations == drawn_before);
    blocks += 80;
    tk_prog_view_poll();
    assert(invalidations == drawn_before + 1); /* Zoom advances within a step. */
    playing_now = (16 << 8) | 6;
    tk_prog_view_poll();
    draw_page();
    assert(!strcmp(chords_name, "F#m") && !strcmp(chords_notes, "S07"));
    assert(tk_prog_view_led(32) == 0x41 && tk_prog_view_led(35) == 0x72);
    playing_now = (32 << 8) | 18;
    tk_prog_view_poll();
    draw_page();
    assert(!strcmp(chords_name, "Dsus") && !strcmp(chords_place, "PLAY"));
    assert(map_notes == 0xfff && map_selected == tk_pattern_chord_classes(&anchors[8]));
    assert(!strcmp(chords_notes, "S19") && tk_prog_view_display_step() == 0);
    playing_now = 16 << 8;
    tk_prog_view_poll();
    draw_page();
    assert(!strcmp(chords_name, "C") && !strcmp(chords_notes, "S01"));
    playing_now = -1;
    tk_prog_view_poll();
    draw_page();
    assert(!strcmp(chords_notes, "C6*") && changes == before && preview_step == -1);
    assert(key(12, 1) && key(12, 16));
    /* With E turned but not pressed, the pads still select steps.
     * While playing, the map must stay in place for either kind of edit. */
    assert(key(48, 1) && key(48, 16) && turn(5, 4));
    playing_now = (16 << 8) | 4;
    tk_prog_view_poll();
    draw_page();
    assert(!strcmp(chords_place, "PLAY") && !strcmp(chords_name, "F#m"));
    assert(tk_prog_view_pad(8) && tk_prog_view_step() == 8);
    draw_page();
    assert(map_notes == 0xfff && map_selected == tk_pattern_chord_classes(&anchors[8]));
    assert(!strcmp(chords_step, "STEP 9") && !strcmp(chords_value[0], "MAP"));
    assert(turn(1, 4));
    draw_page();
    assert(map_notes == 0xfff && !strcmp(chords_caption[0], "D#"));
    assert(!chords_octave && !strcmp(chords_value[0], "MAP"));
    playing_now = -1;
    assert(key(12, 1) && key(12, 16));
    /* KEYS uses the piano and the same pitch classes as the pad lights. */
    assert(key(48, 1) && key(48, 16));
    playing_now = (16 << 8) | 4;
    tk_prog_view_poll();
    draw_page();
    assert(!strcmp(chords_name, "F#m") && chords_keys == ((1u << 6) | (1u << 9) | 2u));
    assert(tk_prog_view_pad(3) && tk_prog_view_step() == 3);
    draw_page();
    assert(!strcmp(chords_step, "STEP 4"));
    blocks += 800;
    tk_prog_view_poll();
    draw_page();
    assert(!strcmp(chords_step, "STEP 5") && tk_prog_view_step() == 3);
    playing_now = -1;
    tk_prog_view_poll();
    draw_page();
    assert(!strcmp(chords_step, "STEP 4") && changes == before);
    assert(tk_prog_view_pad(17));
    playing_now = (16 << 8) | 4;
    tk_prog_view_poll();
    draw_page();
    assert(!strcmp(chords_notes, "F#m") && !strcmp(chords_place, "F# A C#"));
    assert(tk_prog_view_led(39) == 0x71 && tk_prog_view_led(40) == 0x72);
    playing_now = -1;
    tk_prog_view_poll();
    assert(tk_prog_view_led(39) == 0x72 && tk_prog_view_led(40) == 0x71);
    clear_anchors();
}

static void net_moves_preview_and_record_whole_chords(void)
{
    clear_anchors();
    track_key = 1;
    open_net();
    focus = 1u << 7; /* CHRD was just turned on KEYS. */
    draw_page();
    focus = 0;
    assert(!strcmp(neighbours[0], "Cm") && !strcmp(neighbours[1], "Em"));
    assert(!strcmp(neighbours[2], "Am") && !strcmp(neighbours[3], "HOME"));
    assert(!strcmp(vertices[2][0], "A") && !strcmp(vertices[2][1], "E") &&
           !strcmp(vertices[2][2], "B"));
    assert(!strcmp(vertices[1][0], "C") && !strcmp(vertices[1][1], "G"));
    assert(!strcmp(vertices[0][1], "D#"));
    assert(!strcmp(pad_labels[0], "13") && !strcmp(pad_labels[3], "16"));
    assert(!strcmp(chords_mode, "MAP") && !chords_value[3][0]);
    check_unused_chords_controls(true);
    /* Cm is out of key. Keep it available, and light it when played. */
    assert(tk_prog_view_led(38) == 0x61 && tk_prog_view_led(39) == 0x71);
    assert(tk_prog_view_led(40) == 0x71 && tk_prog_view_led(41) == 0x21);
    unsigned before = changes;
    assert(tk_prog_view_pad(12) && tk_prog_view_led(38) == 0x41);
    assert(audition.root == 0 && audition.voicing.intervals[1] == 3);
    blocks += 400;
    tk_prog_view_poll();
    draw_page();
    assert(!strcmp(vertices[0][0], "G#") && !strcmp(vertices[0][1], "D#") &&
           !strcmp(vertices[0][2], "A#"));
    assert(!strcmp(vertices[1][0], "C") && !strcmp(vertices[1][1], "G"));
    assert(!strcmp(vertices[2][1], "E"));
    assert(tk_prog_view_pad(12) && audition.voicing.intervals[1] == 4);
    assert(tk_prog_view_pad(14) && audition.root == 9);
    draw_page();
    assert(!strcmp(chords_step, "STEP 1") && !strcmp(chords_notes, "Am*"));
    assert(!strcmp(chords_place, "A C E"));
    assert(tk_prog_view_pad(13) && audition.root == 5);
    assert(tk_prog_view_pad(14) && audition.root == 2);
    assert(tk_prog_view_pad(15) && audition.root == 0 && changes == before);
    draw_page();
    assert(!strcmp(chords_mode, "MAP") && !strcmp(neighbours[2], "Am"));
    /* TRIG 12 in C major gives B diminished. Turning ROOT back to C
     * restores its face, and TYPE can remove it again without leaving MAP. */
    assert(tk_prog_view_pad(11) && audition.root == 11);
    draw_page();
    assert(map_notes == 0xfff && map_selected == ((1u << 11) | (1u << 2) | (1u << 5)));
    assert(!strcmp(chords_mode, "MAP") && !strcmp(pad_labels[0], "13"));
    assert(turn(1, 4));
    draw_page();
    assert(!strcmp(vertices[1][0], "C") && !strcmp(vertices[1][1], "G"));
    assert(turn(2, 4));
    draw_page();
    assert(map_notes == 0xfff && map_selected == (1u | (1u << 3) | (1u << 6)));
    assert(!strcmp(chords_mode, "MAP") && !strcmp(pad_labels[3], "16"));
    assert(key(12, 1) && key(12, 16) && !anchors[0].voicing.count);

    /* A root key gives the diatonic type. R, L and HOME are separate
     * changes even inside the normal note-grouping window. */
    open_net();
    capture_at(0);
    /* MAP auditions whole chords, so the single-note monitor remains off. */
    assert(tk_prog_view_learning(0) && tk_prog_view_recording(0));
    draw_page();
    assert(!strcmp(chords_title, "REC") && !chords_value[3][0]);
    assert(key(41, 3) && key(41, 16) && !strcmp(tk_prog_view_notice(), "STOP REC FIRST"));
    assert(key(48, 1) && key(48, 16) && !strcmp(tk_prog_view_notice(), "STOP REC FIRST"));
    assert(changes == before);
    assert(tk_prog_view_note(0, 62) && anchors[0].root == 2 &&
           anchors[0].voicing.intervals[1] == 3);
    capture_at(4);
    assert(tk_prog_view_pad(14) && anchors[4].root == 5 && anchors[4].voicing.intervals[1] == 4);
    assert(tk_prog_view_note(0, 62 | 0x80) && changes == before + 2);
    capture_at(8);
    assert(tk_prog_view_pad(13) && anchors[8].root == 9);
    assert(tk_prog_view_pad(15) && anchors[8].root == 2 && changes == before + 4);
    press_transport(KEY_STOP);
    assert(tk_prog_view_learning(0) && changes == before + 4);
    assert(key(45, 1) && key(45, 16) && !tk_prog_view_learning(0));
    assert(!audition.voicing.count);
    assert(tk_prog_view_pad(4) && tk_prog_view_step() == 4);
    assert(turn(5, -4) && key(45, 1) && key(45, 16));
    draw_page();
    assert(!strcmp(chords_mode, "KEYS"));
    playing_now = -1;
    track_key = 0;
    clear_anchors();
    /* Five-character sharp add9 names in each outside column. */
    anchors[0] = (TkPatternChord){.root = 1, .voicing = {4, {0, 4, 7, 14}}};
    open_net();
    draw_page();
    assert(!strcmp(neighbours[0], "C#m+9") && !strcmp(neighbours[3], "HOME"));
    assert(tk_prog_view_pad(12) && key(10, 1) && key(10, 16));
    assert(anchors[0].voicing.intervals[1] == 4);
    save_displayed_chord();
    assert(anchors[0].voicing.count == 4 && anchors[0].voicing.intervals[3] == 14);
    assert(key(45, 1) && key(45, 16));
    draw_page();
    assert(!strcmp(neighbours[3], "HOME"));
    clear_anchors();
}

static void net_folds_follow_the_last_pad(void)
{
    clear_anchors();
    blocks = UINT32_MAX - 50;
    open_net();
    unsigned before = changes;
    assert(tk_prog_view_pad(12) && audition.root == 0 && audition.voicing.intervals[1] == 3);
    unsigned redraws = invalidations;
    blocks += 10;
    tk_prog_view_poll();
    assert(invalidations == redraws);

    /* C -> Cm across a clock wrap. One redraw catches up with missed frames.
     * The two shared notes stay in place as E folds onto D#. */
    blocks += 110;
    tk_trig_refresh_keys();
    tk_trig_refresh_keys();
    assert(invalidations == redraws + 1);
    draw_page();
    assert(!strcmp(vertices[1][0], "C") && !strcmp(vertices[1][1], "G"));
    assert(!strcmp(vertices[2][1], "E") && !strcmp(vertices[0][1], "D#"));
    assert(!vertices[2][0][0] && !vertices[0][0][0]);
    assert(!strcmp(chords_step, "STEP 1") && !strcmp(chords_notes, "Cm*") &&
           !strcmp(neighbours[2], "D#"));

    /* Press R before P finishes. The sound and the targets change now,
     * and the redraws continue past the original fold's end. */
    assert(tk_prog_view_pad(14) && audition.root == 3 && audition.voicing.intervals[1] == 4);
    draw_page();
    assert(!strcmp(chords_step, "STEP 1") && !strcmp(chords_notes, "D#*") &&
           !strcmp(neighbours[2], "Cm"));
    redraws = invalidations;
    /* Every frame is reachable between the slower sequencer polls. */
    for (unsigned i = 1; i <= 8; ++i) {
        blocks += 40;
        tk_trig_refresh_keys();
        tk_trig_refresh_keys();
        assert(invalidations == redraws + i);
    }
    draw_page();
    assert(!strcmp(vertices[1][0], "D#") && !strcmp(vertices[1][1], "A#"));
    assert(!strcmp(vertices[2][1], "G") && !strcmp(vertices[2][0], "C"));
    /* The pad flash expires independently. No polling redraws at rest. */
    blocks += 380;
    tk_prog_view_poll();
    assert(invalidations == redraws + 8 && tk_prog_view_led(40) == 0x41);
    blocks += 51;
    tk_prog_view_poll();
    assert(invalidations == redraws + 9 && tk_prog_view_led(40) != 0x41);
    blocks += 1000;
    tk_prog_view_poll();
    assert(invalidations == redraws + 9 && changes == before);
    clear_anchors();
}

static void pattern_keys_and_map_share_one_draft(void)
{
    clear_anchors();
    unsigned before = changes;
    track_key = 1; /* C major */
    tk_pattern_page_open();
    assert(panel_open && tk_prog_view_pad(12) && tk_prog_view_pad(17));
    assert(tk_prog_view_turn(view, 0, TK_PATTERN_PAGE, true, 3, 8));
    assert(tk_prog_view_learning(0) && tk_prog_view_pad(2));
    assert(tk_prog_view_note(0, 62 | 0x80));
    tk_trig_stock_draw(view, bitmap);
    tk_prog_view_draw(view, bitmap, NULL);
    assert(!strcmp(chords_step, "STEP 13") && !strcmp(chords_mode, "KEYS"));
    assert(!strcmp(chords_notes, "Dm7*") && !strcmp(chords_place, "D F A C"));
    assert(!strcmp(chords_pads[2], "D") && !strcmp(chords_pads[0], "C"));
    assert(key_edges[0] == UINT16_MAX && key_edges[1] == UINT16_MAX);
    assert(modifier_ink[0][0] == 0x649 && modifier_ink[1][1] == 0x7ad); /* DIM, MIN */
    assert(modifier_ink[2][4] == 0x552 && modifier_ink[3][4] == 0x777); /* MAJ, SUS */
    assert(tk_prog_view_turn(view, 0, TK_PATTERN_PAGE, true, 5, 4));
    tk_trig_stock_draw(view, bitmap);
    tk_prog_view_draw(view, bitmap, NULL);
    assert(!strcmp(chords_step, "STEP 13") && !strcmp(chords_mode, "MAP"));
    assert(!strcmp(chords_notes, "Dm7*") && !strcmp(chords_place, "D F A C"));
    assert(!strcmp(neighbours[2], "FM7") && !strcmp(neighbours[3], "HOME"));
    /* FUNC changes the moves, retaining the same map and pad positions. */
    func_down = true;
    tk_prog_view_poll();
    tk_trig_stock_draw(view, bitmap);
    tk_prog_view_draw(view, bitmap, NULL);
    assert(!strcmp(pad_labels[3], "16") && !strcmp(neighbours[3], "Cm7"));
    assert(map_selected == ((1u << 2) | (1u << 5) | (1u << 9)));
    assert(!strcmp(chords_place, "D F A C"));
    func_down = false;
    tk_prog_view_poll();
    assert(tk_prog_view_pad(14) && audition.root == 5);
    assert(tk_prog_view_turn(view, 0, TK_PATTERN_PAGE, true, 5, -4));
    tk_trig_stock_draw(view, bitmap);
    tk_prog_view_draw(view, bitmap, NULL);
    assert(!strcmp(chords_step, "STEP 13") && !strcmp(chords_mode, "KEYS"));
    assert(!strcmp(chords_notes, "Fmaj7*") && !strcmp(chords_place, "F A C E"));
    assert(changes == before && !anchors[12].voicing.count);
    assert(tk_prog_view_key(view, 0, TK_PATTERN_PAGE, true, 10, 1));
    assert(changes == before);
    save_displayed_chord();
    assert(changes == before + 1 && anchors[12].root == 5 && anchors[12].voicing.count == 4);
    assert(panel_open && !tk_prog_view_learning(0));
    /* Discarding a MAP move restores the saved voicing and the step cursor. */
    assert(tk_prog_view_turn(view, 0, TK_PATTERN_PAGE, true, 5, 4));
    assert(tk_prog_view_pad(17) && tk_prog_view_pad(12));
    assert(tk_prog_view_turn(view, 0, TK_PATTERN_PAGE, true, 2, 16)); /* SUS */
    tk_trig_stock_draw(view, bitmap);
    tk_prog_view_draw(view, bitmap, NULL);
    assert(!strcmp(chords_mode, "MAP") && !strcmp(pad_labels[0], "13"));
    assert(map_notes == 0xfff && map_selected);
    assert(tk_prog_view_key(view, 0, TK_PATTERN_PAGE, true, 12, 1));
    assert(tk_prog_view_key(view, 0, TK_PATTERN_PAGE, true, 12, 16));
    assert(panel_open && !tk_prog_view_learning(0) && tk_prog_view_step() == 12);
    assert(tk_prog_view_pad(17) && tk_prog_view_learning(0));
    tk_trig_stock_draw(view, bitmap);
    tk_prog_view_draw(view, bitmap, NULL);
    assert(!strcmp(chords_mode, "MAP") && !strcmp(chords_notes, "Fmaj7"));
    assert(tk_prog_view_pad(12) && tk_prog_view_key(view, 0, TK_PATTERN_PAGE, true, 10, 1));
    assert(changes == before + 1);
    save_displayed_chord();
    assert(panel_open && !tk_prog_view_learning(0));
    assert(changes == before + 2 && anchors[12].voicing.intervals[1] == 3);
    track_key = 0;
    clear_anchors();
}

static void net_step_and_legend_match_from_both_shortcuts(void)
{
    pattern_keys_and_map_share_one_draft();
    for (unsigned pattern = 0; pattern < 2; ++pattern) {
        clear_anchors();
        pattern_length = TK_STEPS;
        anchors[127] = (TkPatternChord){.step = 127, .root = 1, .voicing = {4, {0, 4, 7, 14}}};
        if (pattern) {
            tk_pattern_page_open();
            assert(panel_open);
        } else {
            assert(key(48, 1) && key(48, 16));
        }
        for (unsigned i = 0; i < 7; ++i)
            assert(tk_prog_view_pad(16));
        assert(tk_prog_view_pad(15) && tk_prog_view_step() == 127);
        if (pattern) {
            assert(tk_prog_view_turn(view, 0, TK_PATTERN_PAGE, true, 5, 4));
            assert(tk_prog_view_key(view, 0, TK_PATTERN_PAGE, true, 45, 1));
            tk_trig_stock_draw(view, bitmap);
            tk_prog_view_draw(view, bitmap, NULL);
        } else {
            assert(turn(5, 4) && key(45, 1) && key(45, 16));
            draw_page();
        }
        assert(!strcmp(chords_step, "STEP 128"));
        assert(!strcmp(chords_notes, "C#add9"));
        assert(!strcmp(chords_place, "C# F G# D#"));
        assert(!strcmp(pad_labels[0], "13") && !strcmp(neighbours[0], "C#m+9"));
    }
    clear_anchors();
}

static void net_manual_moves_restore_the_original_shape(void)
{
    static const TkChordMemory originals[] = {
        {4, {-5, -2, 0, 4}}, /* inverted dominant seventh */
        {4, {0, 3, 7, 9}},   {4, {0, 4, 10, 14}}, {4, {0, 3, 7, 11}},  {3, {0, 3, 6}},
        {3, {0, 5, 7}},      {2, {0, 7}},         {4, {-5, 0, 1, 13}},
    };
    unsigned before = changes;
    for (unsigned i = 0; i < sizeof originals / sizeof originals[0]; ++i) {
        clear_anchors();
        anchors[0] = (TkPatternChord){.root = 0, .voicing = originals[i]};
        open_net();
        draw_page();
        /* Do not imply a perfect fifth in the shell ninth, or a third in a suspension. */
        bool mapped = i < 2 || i == 3;
        assert((vertices[1][0][0] != 0) == mapped);
        if (!mapped)
            assert(map_notes == 0xfff && map_selected == tk_pattern_chord_classes(&anchors[0]));
        assert(chords_place[0] != 0); /* The pitches also stay visible on the map. */
        for (uint8_t pad = 12; pad < 15; ++pad) {
            assert(tk_prog_view_led(26 + pad) != 0x01);
            assert(tk_prog_view_pad(pad) && audition.voicing.count);
            assert(tk_valid_memory(&audition.voicing));
            unsigned redraws = invalidations;
            blocks += 400;
            tk_prog_view_poll();
            /* A fold needs a triangular face on both sides. */
            assert(invalidations == redraws + mapped);
            draw_page();
            if (tk_net_triangle(audition.root, &audition.voicing).dir)
                assert(vertices[1][0][0]);
            else
                assert(map_notes == 0xfff && map_selected == tk_pattern_chord_classes(&audition));
            if (!i)
                assert(!memcmp(audition.voicing.intervals, (int8_t[]){-5, -2, 0, 3}, 4));
            assert(tk_prog_view_pad(pad) && audition.root == 0);
            assert(!memcmp(&audition.voicing, &originals[i], sizeof originals[i]));
        }
        assert(tk_prog_view_pad(13) && tk_prog_view_pad(15) && audition.root == 0);
        assert(!memcmp(&audition.voicing, &originals[i], sizeof originals[i]));
        assert(!memcmp(&anchors[0].voicing, &originals[i], sizeof originals[i]));
    }
    assert(changes == before);
    clear_anchors();
}

static void net_edit_and_advance(void)
{
    clear_anchors();
    anchors[0] = (TkPatternChord){.root = 1, .voicing = {4, {0, 4, 7, 10}}};
    open_net();
    draw_page();
    assert(!strcmp(neighbours[0], "C#m7") && !strcmp(neighbours[3], "HOME"));
    assert(!strcmp(neighbours[1], "Fm7") && !strcmp(neighbours[2], "A#m7"));
    assert(tk_prog_view_pad(14) && audition.root == 10 && audition.voicing.intervals[1] == 3);
    assert(tk_prog_view_pad(15) && audition.root == 1 && audition.voicing.intervals[1] == 4);
    assert(turn(4, 4));
    draw_page();
    assert(!strcmp(chords_caption[3], "+1"));
    clear_anchors();

    /* E can change active pad layouts without leaving a latched quality behind. */
    track_key = 1;
    open_net();
    assert(turn(5, -4) && tk_prog_view_pad(13));
    assert(turn(5, 4) && tk_prog_view_pad(0) && audition.root == 0);
    assert(audition.voicing.intervals[1] == 4);
    track_key = 0;
    clear_anchors();

    /* C, Am, F, Fm on consecutive steps. H must save an untouched starting chord too. */
    pattern_length = 4;
    open_net();
    unsigned before = changes;
    assert(key(48, 1) && key(48, 16) && !strcmp(tk_prog_view_notice(), "RECORD FIRST"));
    assert(changes == before && tk_prog_view_step() == 0 && !anchors[0].voicing.count);
    for (unsigned i = 0; i < 4; ++i) {
        assert(tk_prog_view_step() == i);
        if (i)
            assert(tk_prog_view_pad((uint8_t)(15 - i)));
        press_transport(KEY_RECORD);
        assert(key(48, 1) && key(48, 16));
        const TkPatternChord *saved = anchors + i;
        assert(saved->root == (i == 0 ? 0 : i == 1 ? 9 : 5));
        assert(saved->voicing.count == 3 && saved->voicing.intervals[1] == (i % 2 ? 3 : 4));
        if (i != 3)
            press_transport(KEY_RECORD);
    }
    assert(changes == before + 4 && tk_prog_view_step() == 3 &&
           !strcmp(tk_prog_view_notice(), "END OF PATTERN"));
    assert(!anchors[4].voicing.count && !anchors[15].voicing.count);
    clear_anchors();
    pattern_length = TK_STEPS;
    open_net();
    assert(turn(4, 4));
    draw_page();
    assert(!chords_octave && !strcmp(neighbours[1], "Em") && !strcmp(pad_labels[2], "15"));
    assert(!strcmp(chords_caption[0], "ROOT") && !strcmp(chords_caption[3], "+1"));
    blocks += 751;
    tk_prog_view_poll();
    draw_page();
    assert(!chords_caption[3][0] && !strcmp(chords_place, "E G C"));
    press_transport(KEY_RECORD);
    draw_page();
    assert(!chords_status[0] && !chords_tap[0] && !chords_hint[0]);
    refuse_write = true;
    assert(key(48, 1) && key(48, 16) && !strcmp(tk_prog_view_notice(), "CHORDS FULL"));
    assert(!tk_prog_view_step() && !anchors[0].voicing.count);
    refuse_write = false;
    assert(key(48, 1) && key(48, 16) && tk_prog_view_step() == 1);
    clear_anchors();
}

static void net_func_preserves_voicing(void)
{
    clear_anchors();
    assert(!tk_prog_view_pad_key(12, true));
    TkChordMemory shape = {4, {-5, 0, 4, 14}};
    anchors[0] = (TkPatternChord){.root = 0, .voicing = shape};
    open_net();
    assert(!tk_prog_view_pad_key(11, true) && !tk_prog_view_pad_key(16, true));
    func_down = true;
    tk_prog_view_poll();
    draw_page();
    assert(!strcmp(chords_mode, "FUNC") && !strcmp(neighbours[0], "G+9"));
    assert(!strcmp(chords_place, "G C E D"));
    assert(!strcmp(vertices[1][0], "C") && !strcmp(vertices[1][1], "G"));
    assert(!strcmp(pad_labels[0], "13") && !strcmp(pad_labels[3], "16"));
    assert(!strcmp(neighbours[3], "A#+9") && tk_prog_view_led(41) != 0x21);
    const uint8_t expected[] = {7, 0, 2, 0};
    for (uint8_t i = 0; i < 4; ++i) {
        assert(tk_prog_view_pad_key((uint8_t)(12 + i), true));
        assert(audition.root == expected[i] && !memcmp(&audition.voicing, &shape, sizeof shape));
        unsigned redraws = invalidations;
        blocks += 100;
        tk_prog_view_poll();
        assert(invalidations == redraws);
    }
    func_down = false;
    tk_prog_view_poll();
    assert(tk_prog_view_led(41) == 0x21);
    assert(tk_prog_view_pad(14) && audition.root == 9);
    assert(tk_prog_view_pad(15) && audition.root == 0);
    clear_anchors();
}

static void redraw_at_limits(void)
{
    unsigned before = invalidations, writes = lock_writes;
    write(view, 0x90, 2);
    assert(config.arp == 1);
    assert(turn(1, 4) && invalidations == before);
    /* Holding a step can still create a lock at the same displayed value. */
    held = true;
    write(editor, 0x258, 1u << 17);
    assert(turn(1, 4) && arp_lock == 1 && invalidations == before + 1);
    assert(turn(1, 4) && lock_writes == writes + 1 && invalidations == before + 1);
    arp_lock = -1;
    held = false;
    /* Continuous controls show their value on the very first count. */
    focus = 0;
    config.gate = 100;
    assert(turn(3, 1) && invalidations == before + 2);
    draw_page();
    assert(!strcmp(labels[0][2], "100%"));
    config.gate = tk_defaults().gate;
    focus = 0;
}

/* KEYS on a track that follows the pattern's chords. The caller's counters are kept. */
static void following_tracks_have_their_octave(void)
{
    const TkParams before = config;
    const unsigned writes = track_writes, touches = focus_touches, invalid = invalidations;
    /* PROG keeps the controls of a chord and has OCT in cell E, the narrow keyboard beside it */
    config.chord = TK_CHORD_PROG;
    draw_page();
    assert(!strcmp(labels[0][4], "OCT") && !strcmp(labels[1][4], "NOTE"));
    assert(narrow_keyboard_drawn && !keyboard_drawn);
    assert(!strcmp(labels[0][0], "POLY") && !strcmp(labels[0][2], "VOIC"));
    assert(!strcmp(labels[0][1], "MAX") && !strcmp(labels[0][3], "STRM") && !labels[0][6][0]);
    assert(!strcmp(labels[0][7], "CHRD"));
    /* E sets the octave: NOTE takes each trig's or key's, a number is the octave itself */
    assert(turn(5, 4) && config.follow_octave == 1 && track_writes == writes + 1);
    assert(turn(5, 16) && config.follow_octave == 5);
    draw_page();
    assert(!strcmp(labels[1][4], "5"));
    assert(turn(5, 64) && config.follow_octave == TK_FOLLOW_OCTAVES);
    /* ROOT and TONE sound one note: keep CHRD and OCT */
    for (uint8_t mode = TK_CHORD_PROG_ROOT; mode <= TK_CHORD_PROG_TONE; ++mode) {
        config.chord = mode;
        draw_page();
        assert(!strcmp(labels[0][7], "CHRD") && !strcmp(labels[0][4], "OCT"));
        assert(!strcmp(labels[1][4], "8") && narrow_keyboard_drawn);
        assert(!labels[0][0][0] && !labels[0][2][0] && !labels[0][3][0]);
        assert(!labels[0][1][0] && !labels[0][6][0]);
        /* and their encoders change nothing */
        const TkParams shown = config;
        const unsigned written = track_writes;
        assert(turn(1, 4) && turn(3, 4) && turn(4, 4) && turn(2, 4));
        assert(track_writes == written && !memcmp(&shown, &config, sizeof config));
        assert(turn(5, -4) && config.follow_octave == TK_FOLLOW_OCTAVES - 1);
        assert(turn(5, 4));
        /* nor does the press of B, where MAX was */
        assert(key(42, 1) && key(42, 16) && !pools && tk_prog_view_track() == TK_TRACKS);
    }
    assert(turn(8, 4) && config.chord == TK_CHORD_PROG_SCALE);
    stock_fold = false;
    draw_page();
    assert(!strcmp(labels[1][7], "SCALE") && !labels[0][4][0]);
    assert(!strcmp(labels[0][2], "FUNC+KB") && !strcmp(labels[1][2], "FOLD OFF"));
    assert(turn(5, -4) && config.follow_octave == TK_FOLLOW_OCTAVES);
    stock_fold = true;
    draw_page();
    assert(!strcmp(labels[1][2], "FOLD ON"));
    stock_fold = false;
    config.chord = TK_CHORD_PROG;
    assert(key(42, 1) && key(42, 16) && pools == 1 && tk_prog_view_track() == TK_TRACKS);
    pools = 0;
    /* any other track has no OCT, and E does nothing there */
    config.chord = TK_CHORD_MAJ;
    draw_page();
    assert(keyboard_drawn && !labels[0][4][0]);
    assert(turn(5, -4) && config.follow_octave == TK_FOLLOW_OCTAVES);
    config = before;
    track_writes = writes;
    focus_touches = touches;
    invalidations = invalid;
}

#include "performance-view.h"
#include "split-view.h"

int main(void)
{
    write(view, 0, (uint32_t)(uintptr_t)view_vtable);
    view_vtable[0xc4 / 4] = (uint32_t)(uintptr_t)widget_access;
    widget = (uint32_t)(uintptr_t)widget_vtable;
    widget_vtable[0x28 / 4] = (uint32_t)(uintptr_t)widget_read;
    widget_vtable[0x7c / 4] = (uint32_t)(uintptr_t)widget_write;
    widget_vtable[0x60 / 4] = (uint32_t)(uintptr_t)widget_paint;
    write(view, 0x6c, (uint32_t)(uintptr_t)editor);
    write(view, 0x74, 1);
    init_vector(stock_pages);
    config = tk_defaults();
    draw_page();
    assert(drawn == 1 && !allocations);
    assert(tk_trig_parameter(view, 0) == 100);

    active = true;
    key(1, 16);
    assert(read(view, 0x90) == 1 && allocations == 1);
    key(1, 16);
    assert(read(view, 0x90) == 2 && pages[0] == 1 && pages[1] == 2);
    draw_page();
    assert(tk_trig_parameter(view, 0) == 0 && tk_trig_parameter(view, 8) == 108);
    assert(!strcmp(labels[0][0], "ARP") && !strcmp(labels[0][1], "ORDR"));
    assert(widget_draw[0].code == 0x104 && widget_draw[0].raw == 0);
    assert(widget_draw[2].code == 0xcc && widget_draw[5].code == 0xcc);
    assert(widget_draw[3].code == 0x107 && widget_draw[3].raw == config.rate << 8);
    view[0x190] = 1;
    draw_page();
    /* held: a knob's caption shows its value; the switch, the RATE box and the text values keep their captions, as the
     * stock LFO.T, NOTE and PROB */
    assert(!strcmp(labels[0][0], "ARP") && !strcmp(labels[0][2], "50%"));
    assert(!strcmp(labels[0][3], "RATE") && widget_draw[3].code == 0x107);
    assert(!strcmp(labels[0][1], "ORDR") && !strcmp(labels[1][1], "ASPL"));
    config.order = TK_ORDER_PATTERN;
    draw_page();
    assert(!strcmp(labels[0][1], "ORDR") && !strcmp(labels[1][1], "PATT"));
    config.order = TK_ORDER_PLAY;
    view[0x190] = 0;
    config.rate = TK_RATE_7Q;
    draw_page();
    assert(!widget_draw[3].code && !strcmp(labels[1][3], "7/Q"));
    config.rate = tk_defaults().rate;
    unsigned before = invalidations;
    for (unsigned i = 1; i < 4; ++i) {
        assert(turn(1, 1) && !track_writes && focus_touches == i);
        assert(invalidations == before);
    }
    assert(turn(1, 1) && track_writes == 1 && config.arp == 1 && invalidations == before + 1);
    draw_page();
    assert(!strcmp(labels[0][0], "ARP") && widget_draw[0].raw == 0x100);
    focus = 0;
    draw_page();
    assert(!strcmp(labels[0][0], "ARP"));
    turn(9, 4);
    assert(stock_turns == 1);
    key(48, 1);
    turn(8, 4);
    key(48, 16);
    assert(!notes && config.chord == TK_CHORD_MAJ);
    assert(!strcmp(last_toast, "Fixed  Major"));
    key(48, 1);
    key(48, 16);
    assert(notes == 1);

    held = true;
    write(editor, 0x258, 1u << 17);
    draw_page();
    assert(locks_drawn == 1 && !strcmp(labels[0][7], "CHRD") && !strcmp(labels[1][7], "MIN"));
    turn(8, 4);
    key(48, 1);
    key(48, 16);
    assert(lock_writes == 2 && edited == 2 && notes == 1 && track_writes == 2);
    key(48, 3);
    key(48, 16);
    assert(notes == 2 && lock_writes == 2);
    write(editor, 0x258, (1u << 15) | (1u << 17));
    assert(turn(8, 4) && key(48, 1) && key(48, 16));
    assert(lock_writes == 2 && track_writes == 2);
    held = false;
    record = true;
    assert(turn(8, 4) && track_writes == 2);
    record = false;

    key(1, 16);
    assert(read(view, 0x90) == 3);
    draw_page();
    assert(keyboard_drawn && !labels[0][4][0] && !labels[0][5][0]);
    following_tracks_have_their_octave();
    draw_page();
    assert(widget_draw[0].code == 0x104 && widget_draw[3].code == 0xcc);
    voice_group = (1u << 0) | (1u << 8) | (1u << 9) | (1u << 15);
    before = invalidations;
    assert(turn(2, 4) && track_writes == 2 && invalidations == before);
    assert(!strcmp(last_toast, "1V T01+T09+T10+T16"));
    key(48, 1);
    selected_track = 5;
    key(48, 16);
    assert(!read(view, 0x90) && read(view, 0x80) - read(view, 0x7c) == 8);
    assert(notes == 2);
    selected_track = 0;
    draw_page();
    assert(allocations == 1 && read(view, 0x80) - read(view, 0x7c) == 16);
    assert(stock_keys == 3 && invalidations == 4 && focus_touches == 7);
    redraw_at_limits();

    write(view, 0x90, 1);
    audio_retrig = true;
    assert(!turn(1, 4));
    assert(stock_turns == 2 && !strcmp(last_toast, "ARP overrides RTRG"));
    canopy = true;
    assert(turn(1, 4) && track_retrig == 0x100 && retrig_writes == 1 && stock_turns == 2);
    assert(turn(1, 4) && retrig_writes == 1 && stock_turns == 2);
    held = true;
    assert(!turn(1, -4) && track_retrig == 0x100 && stock_turns == 3);
    held = false;
    record = true;
    assert(!turn(1, -4) && track_retrig == 0x100 && stock_turns == 4);
    record = false;
    assert(turn(1, -4) && track_retrig == 0 && retrig_writes == 2 && stock_turns == 4);
    canopy = false;
    audio_retrig = false;

    init_vector(other_pages);
    draw_page();
    assert(allocations == 1 && read(view, 0x7c) == (uint32_t)(uintptr_t)other_pages);

    init_vector(midi_pages);
    key(1, 16);
    assert(allocations == 2 && read(view, 0x90) == 1);
    assert(pages[0] == 23 && pages[1] == 24 && pages[2] == 24 && pages[3] == 24);
    assert(tk_trig_parameter(view, 0) == 100);
    key(1, 16);
    assert(read(view, 0x90) == 2 && tk_trig_parameter(view, 0) == 0);
    draw_page();
    key(1, 16);
    assert(read(view, 0x90) == 3 && tk_trig_parameter(view, 8) == 108);
    active = false;
    draw_page();
    assert(!read(view, 0x90) && read(view, 0x80) - read(view, 0x7c) == 8);
    assert(pages[0] == 23 && pages[1] == 24 && tk_trig_parameter(view, 0) == 100);
    char title[24];
    tk_trig_notes_title(title, 15, 127, 1);
    assert(!strcmp(title, "T16 S128 NOTES C#0"));
    tk_trig_notes_title(title, 1, -1, 127);
    assert(!strcmp(title, "T02 NOTES G10"));
    tk_trig_notes_title(title, 0, 0, -1);
    assert(!strcmp(title, "T01 S1 NOTES --"));
    TkParams fixed = tk_defaults();
    char pitches[24];
    assert(!tk_trig_fixed_notes(&fixed, 0, 62, title, pitches));
    fixed.chord = TK_CHORD_MAJ;
    assert(tk_trig_fixed_notes(&fixed, 0, 62, title, pitches));
    assert(!strcmp(title, "MAJ  ROOT D5") && !strcmp(pitches, "D5 F#5 A5"));
    fixed.voicing = TK_VOICE_INV1;
    assert(tk_trig_fixed_notes(&fixed, 0, 62, title, pitches) && !strcmp(pitches, "F#5 A5 D6"));
    fixed.voicing = TK_VOICE_OPEN;
    assert(tk_trig_fixed_notes(&fixed, 0, 125, title, pitches) && !strcmp(pitches, "F10"));
    uint8_t saved_octave = stock_octaves[0];
    stock_octaves[0] = 4;
    fixed.chord = TK_CHORD_MIN7;
    assert(tk_trig_fixed_notes(&fixed, 0, -1, title, pitches));
    assert(!strcmp(title, "MIN7  REF C4") && !strcmp(pitches, "C4 G4 A#4 D#5"));
    stock_octaves[0] = saved_octave;
    fixed.chord = TK_CHORD_USER;
    assert(!tk_trig_fixed_notes(&fixed, 0, 62, title, pitches));
    note_driven_keyboard_redraw();
    voice_pool_shows_the_live_draft();
    learn_previews_each_note_until_confirmed();
    keyboard_and_builder_show_the_playing_chord();
    chord_menu_keeps_stored_values();
    build_controls_follow_the_trig_view();
    memory_captions_and_edits();
    progression_controls_use_the_pattern_grid();
    progression_browsing_discards_unsaved_edits();
    progression_roots_walk_the_track_key();
    progression_grid_recording_stamps_and_clears();
    progression_grid_moves_do_not_write_the_stamp();
    progression_step_and_jump_record_one_complete_gesture();
    progression_records_played_chords_at_the_local_step();
    progression_keys_audition_step_and_draft();
    progression_keys_choose_chords_of_the_key();
    progression_list_and_whole_edits();
    progression_page_has_the_stock_cells();
    progression_audition_keeps_the_editor_in_place();
    net_camera_tracks_the_audition();
    pattern_keyboard_playback_owns_the_value_row();
    pattern_recording_reacts_between_display_polls();
    transport_follows_without_moving_the_editor();
    net_moves_preview_and_record_whole_chords();
    net_folds_follow_the_last_pad();
    net_step_and_legend_match_from_both_shortcuts();
    net_manual_moves_restore_the_original_shape();
    net_edit_and_advance();
    net_func_preserves_voicing();
    pattern_page_keeps_the_draft_between_sounds();
    test_performance_view();
    test_split_view();
    return 0;
}
