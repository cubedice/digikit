#include "../src/track-native.h"
#include "../src/track-service.h"
#include "dk_fw_draw.h"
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
uint16_t tk_chord_view_scale(uint8_t track);
bool tk_chord_keyboard_fold(uint8_t track);
bool tk_prog_view_pad(uint8_t index);
bool tk_prog_view_note(uint8_t track, uint8_t pitch);
bool tk_prog_view_learning(uint8_t track);
int tk_prog_view_led(uint32_t logical);
uint8_t tk_prog_view_step(void);
void tk_prog_view_reset(void);

_Alignas(4) static uint8_t view[0x194], editor[0x270], bitmap[1];
_Alignas(4) static uint8_t manager[0x20], node[12];
static uint32_t stock_pages[] = {1, 2}, midi_pages[] = {23, 24}, other_pages[] = {7, 8};
static uint32_t pages[4], event[6], view_vtable[0xc8 / 4], widget_vtable[0x80 / 4], widget;
static struct {
    unsigned code;
    int32_t raw;
} widget_draw[8];
static char labels[2][8][12], chord_voicing[12];
static unsigned focus, focus_touches, locks_drawn;
static uint16_t voice_group;
static uint16_t held_pitches, sounding_pitches;
static bool keyboard_drawn, audio_retrig;
static char last_toast[32];
static uint8_t selected_track;
static uint8_t stock_octaves[TK_TRACKS] = {5, 3};
static bool stock_fold;
static unsigned allocations, stock_keys, stock_turns, drawn, invalidations, edited, notes;
static unsigned lock_writes, track_writes;
static bool active, held, record;
static TkParams config;
static TkBuild build = {.type = TK_BUILD_MAJ};
static int build_root = -1;
static TkPatternChord anchors[TK_STEPS], audition;
static unsigned fills;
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
    keyboard_drawn = false;
    locks_drawn = 0;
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

void dk_fw_draw_fill_rect(uint8_t *b, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t color)
{
    assert(b == bitmap && x0 >= 23 && y0 >= 0 && x1 <= 122 && y1 <= 52);
    if (color == -1 && tk_chord_view_track() != selected_track) {
        assert(x0 == 102 && y0 == 6 && x1 == 122 && y1 == 24);
        ++locks_drawn;
    }
    if (color == 1 && x0 == 25 && y0 == 7 && x1 == 67 && y1 == 21)
        keyboard_drawn = true;
}

void dk_fw_draw_invert_rect(uint8_t *b, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                            int32_t color)
{
    dk_fw_draw_fill_rect(b, x0, y0, x1, y1, color);
}

int32_t dk_fw_text_draw_box(uint8_t *b, uint8_t *f, int32_t x, int32_t y, int32_t align,
                            int32_t flags, const char *prefix, const char *fmt, ...)
{
    assert(b == bitmap && x >= 23 && y >= 0 && x < 122 && y <= 52);
    if (tk_chord_view_track() == selected_track) {
        if (x == 80 && y == 17) {
            va_list args;
            va_start(args, fmt);
            vsnprintf(chord_voicing, sizeof chord_voicing, fmt, args);
            va_end(args);
        }
        return 0;
    }
    if (tk_prog_view_step() < TK_STEPS)
        return 0;
    assert(align == 1 && flags == 0 && !prefix);
    (void)f;
    /* the stock cell centres; a text value on the stock text graphic's rows (19 to 23, 46 to 50) */
    assert(x == 33 || x == 59 || x == 85 || x == 111);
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
    assert(track == 0);
    *out = config;
    return true;
}

uint8_t tk_trig_memories(uint8_t track, uint8_t *selected)
{
    (void)track;
    *selected = 0;
    return 0;
}

bool tk_trig_build_display(uint8_t track, TkBuild *out, int *root, TkRecipe *voiced)
{
    assert(track == 0);
    if (config.chord != TK_CHORD_BUILD)
        return false;
    *out = build;
    *root = build_root;
    *voiced =
        build_root < 0 ? (TkRecipe){0} : tk_build_chord(build, (uint8_t)build_root, TK_BUILD_NOTES);
    return true;
}

bool tk_trig_build_write(uint8_t track, const TkBuild *value)
{
    assert(track == 0 && tk_valid_build(*value));
    build = *value;
    if (build.key)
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
    return true;
}

bool tk_trig_lock_write(uint8_t track, uint8_t step, enum TkControl control, int value, bool clear)
{
    assert(track == 0 && step == 17 && held && control == TK_CTL_CHORD);
    assert(clear ? value == 0 : value == TK_CHORD_SUS4);
    ++lock_writes;
    return true;
}

bool tk_trig_open_notes(uint8_t track, int step)
{
    assert(track == 0 && !record && step == (held ? 17 : -1));
    ++notes;
    return true;
}

bool tk_trig_progression_read(uint8_t step, bool exact, uint8_t *root, TkChordMemory *voicing)
{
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
    assert(step < TK_STEPS);
    anchors[step] = (TkPatternChord){.step = step, .root = root};
    if (voicing)
        anchors[step].voicing = *voicing;
    return true;
}

bool tk_trig_progression_memory(uint8_t track, uint8_t slot, TkChordMemory *out)
{
    assert(track == 0);
    if (slot)
        return false;
    *out = (TkChordMemory){.count = 4, .intervals = {0, 3, 7, 10}};
    return true;
}

bool tk_trig_progression_audition(uint8_t track, uint8_t root, const TkChordMemory *voicing)
{
    assert(track == 0);
    audition = (TkPatternChord){.root = root, .voicing = *voicing};
    return true;
}

bool tk_trig_progression_fill(uint8_t track)
{
    assert(track == 0);
    ++fills;
    return true;
}

static uint8_t key(unsigned number, unsigned flags)
{
    event[3] = number;
    event[4] = flags;
    return tk_trig_key(view, (uint8_t *)event);
}

static uint8_t turn(unsigned encoder, int count)
{
    event[3] = encoder;
    event[4] = (uint32_t)count;
    return tk_trig_turn_interface(view + 4, (uint8_t *)event);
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

static void build_controls_follow_the_trig_view(void)
{
    config.chord = TK_CHORD_BUILD;
    unsigned old_notes = notes, old_writes = track_writes;
    assert(key(42, 1) && key(42, 16));
    assert(tk_chord_view_track() == 0 && notes == old_notes);
    assert(turn(2, 2) && build.extension == TK_BUILD_TRI);
    assert(turn(2, 6) && build.extension == TK_BUILD_7);
    assert(turn(4, 4) && build.key == 1);
    assert(turn(1, 4) && build.type == TK_BUILD_AUTO);
    assert(tk_chord_view_scale(0) == 0xab5);
    assert(turn(3, -4) && build.inversion == -1);
    tk_trig_draw(view, bitmap);
    assert(!strcmp(chord_voicing, "-1"));
    assert(turn(3, 20) && build.inversion == TK_BUILD_AUTO_INV);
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
    unsigned refreshed = invalidations;
    build_root = 62;
    for (unsigned i = 0; i < 8; ++i)
        tk_trig_refresh_keys();
    assert(invalidations == refreshed + 1);
    assert(key(15, 1) && key(15, 16));
    assert(tk_chord_view_track() == TK_TRACKS && notes == old_notes + 1);
    assert(key(42, 1) && key(42, 16) && tk_chord_view_track() == 0);
    assert(key(12, 1) && key(12, 16) && tk_chord_view_track() == TK_TRACKS);
    tk_trig_draw(view, bitmap);
    assert(!strcmp(labels[1][2], "AUTO"));
    assert(turn(3, -4) && build.inversion == TK_BUILD_MAX_INV);
    tk_trig_draw(view, bitmap);
    assert(!strcmp(labels[1][2], "+3"));
    assert(turn(3, 4) && build.inversion == TK_BUILD_AUTO_INV);

    assert(key(42, 1) && key(42, 16) && tk_chord_view_track() == 0);
    held = true;
    write(editor, 0x258, 1u << 17);
    unsigned old_locks = lock_writes;
    assert(turn(2, 4) && lock_writes == old_locks + 1);
    assert(tk_chord_view_track() == TK_TRACKS);
    held = false;
}

static void progression_controls_use_the_pattern_grid(void)
{
    config.chord = TK_CHORD_PROG;
    assert(key(42, 1) && key(42, 16) && tk_prog_view_step() == 0);
    assert(key(46, 1) && key(46, 16));
    assert(!anchors[0].voicing.count);
    assert(key(10, 1) && key(10, 16) && anchors[0].voicing.intervals[3] == 10);
    assert(tk_prog_view_pad(1) && tk_prog_view_led(26) == 0x41 && tk_prog_view_led(27) == 0x71);
    assert(tk_prog_view_pad(16) && tk_prog_view_step() == 16 && tk_prog_view_led(43) == 0x0a);
    assert(tk_prog_view_pad(2) && tk_prog_view_step() == 18);

    assert(key(45, 1) && key(45, 16) && tk_prog_view_learning(0));
    assert(!tk_prog_view_note(1, 64));
    assert(tk_prog_view_note(0, 64) && tk_prog_view_note(0, 60));
    assert(tk_prog_view_note(0, 67) && tk_prog_view_note(0, 71) && tk_prog_view_note(0, 64));
    assert(key(41, 1) && key(41, 16));
    assert(audition.root == 64 && audition.voicing.count == 4);
    assert(!memcmp(audition.voicing.intervals, (int8_t[]){-4, 0, 3, 7}, 4));
    assert(key(48, 1) && key(48, 16) && !fills);
    assert(key(10, 1) && key(10, 16) && !tk_prog_view_learning(0));
    assert(anchors[18].root == 64 && anchors[18].voicing.count == 4);
    assert(key(48, 1) && key(48, 16) && fills == 1);
    tk_trig_draw(view, bitmap);

    assert(key(12, 3) && key(12, 16));
    assert(!anchors[18].voicing.count && tk_prog_view_step() == 18);
    assert(key(12, 1) && key(12, 16) && tk_prog_view_step() == TK_STEPS);
    assert(tk_prog_view_led(26) == -1 && !tk_prog_view_pad(0));
    assert(key(42, 1) && key(42, 16) && tk_prog_view_step() == 18);
    tk_prog_view_reset();
    assert(key(42, 1) && key(42, 16) && tk_prog_view_step() == 0);
    tk_prog_view_reset();
}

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
    tk_trig_draw(view, bitmap);
    assert(drawn == 1 && !allocations);
    assert(tk_trig_parameter(view, 0) == 100);

    active = true;
    key(1, 16);
    assert(read(view, 0x90) == 1 && allocations == 1);
    key(1, 16);
    assert(read(view, 0x90) == 2 && pages[0] == 1 && pages[1] == 2);
    tk_trig_draw(view, bitmap);
    assert(tk_trig_parameter(view, 0) == 0 && tk_trig_parameter(view, 8) == 108);
    assert(!strcmp(labels[0][0], "ARP") && !strcmp(labels[0][1], "ORDR"));
    assert(widget_draw[0].code == 0x104 && widget_draw[0].raw == 0);
    assert(widget_draw[2].code == 0xcc && widget_draw[5].code == 0xcc);
    assert(widget_draw[3].code == 0x107 && widget_draw[3].raw == config.rate << 8);
    view[0x190] = 1;
    tk_trig_draw(view, bitmap);
    /* held: a knob's caption shows its value; the switch, the RATE box and the text values keep their captions, as the
     * stock LFO.T, NOTE and PROB */
    assert(!strcmp(labels[0][0], "ARP") && !strcmp(labels[0][2], "50%"));
    assert(!strcmp(labels[0][3], "RATE") && widget_draw[3].code == 0x107);
    assert(!strcmp(labels[0][1], "ORDR") && !strcmp(labels[1][1], "PLAY"));
    view[0x190] = 0;
    config.rate = TK_RATE_7Q;
    tk_trig_draw(view, bitmap);
    assert(!widget_draw[3].code && !strcmp(labels[1][3], "7/Q"));
    config.rate = tk_defaults().rate;
    assert(turn(1, 2) && !track_writes && focus_touches == 1);
    assert(turn(1, 2) && track_writes == 1 && config.arp == 1);
    tk_trig_draw(view, bitmap);
    assert(!strcmp(labels[0][0], "ARP") && widget_draw[0].raw == 0x100);
    focus = 0;
    tk_trig_draw(view, bitmap);
    assert(!strcmp(labels[0][0], "ARP"));
    turn(9, 4);
    assert(stock_turns == 1);
    key(48, 1);
    turn(8, 4);
    key(48, 16);
    assert(!notes && config.chord == TK_CHORD_MAJ);
    assert(!strcmp(last_toast, "Major"));
    key(48, 1);
    key(48, 16);
    assert(notes == 1);

    held = true;
    write(editor, 0x258, 1u << 17);
    tk_trig_draw(view, bitmap);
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
    tk_trig_draw(view, bitmap);
    assert(keyboard_drawn && !labels[0][4][0] && !labels[0][5][0]);
    assert(widget_draw[0].code == 0x104 && widget_draw[3].code == 0xcc);
    voice_group = (1u << 0) | (1u << 8) | (1u << 9) | (1u << 15);
    assert(turn(7, 4) && track_writes == 2);
    assert(!strcmp(last_toast, "1V T01+T09+T10+T16"));
    key(42, 1);
    selected_track = 5;
    key(42, 16);
    assert(!read(view, 0x90) && read(view, 0x80) - read(view, 0x7c) == 8);
    assert(notes == 2);
    selected_track = 0;
    tk_trig_draw(view, bitmap);
    assert(allocations == 1 && read(view, 0x80) - read(view, 0x7c) == 16);
    assert(stock_keys == 3 && invalidations == 6 && focus_touches == 5);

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
    tk_trig_draw(view, bitmap);
    assert(allocations == 1 && read(view, 0x7c) == (uint32_t)(uintptr_t)other_pages);

    init_vector(midi_pages);
    key(1, 16);
    assert(allocations == 2 && read(view, 0x90) == 1);
    assert(pages[0] == 23 && pages[1] == 24 && pages[2] == 24 && pages[3] == 24);
    assert(tk_trig_parameter(view, 0) == 100);
    key(1, 16);
    assert(read(view, 0x90) == 2 && tk_trig_parameter(view, 0) == 0);
    tk_trig_draw(view, bitmap);
    key(1, 16);
    assert(read(view, 0x90) == 3 && tk_trig_parameter(view, 8) == 108);
    active = false;
    tk_trig_draw(view, bitmap);
    assert(!read(view, 0x90) && read(view, 0x80) - read(view, 0x7c) == 8);
    assert(pages[0] == 23 && pages[1] == 24 && tk_trig_parameter(view, 0) == 100);
    char title[24];
    tk_trig_notes_title(title, 15, 127, 1);
    assert(!strcmp(title, "T16 S128 NOTES C#-1"));
    tk_trig_notes_title(title, 1, -1, 127);
    assert(!strcmp(title, "T02 NOTES G9"));
    tk_trig_notes_title(title, 0, 0, -1);
    assert(!strcmp(title, "T01 S1 NOTES --"));
    note_driven_keyboard_redraw();
    build_controls_follow_the_trig_view();
    progression_controls_use_the_pattern_grid();
    return 0;
}
