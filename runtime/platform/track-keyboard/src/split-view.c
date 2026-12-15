#include "split-view.h"
#include "pattern-page.h"
#include "performance-view.h"
#include "track-capture.h"
#include "track-memory.h"
#include "track-service.h"
#include "trig-view.h"

#include "dk_fw_draw.h"
#include "dk_fw_input.h"
#include "dk_fw_text.h"
#include "dk_fw_view.h"
#include "dk_fw_window.h"

#ifdef __m68k__
#pragma GCC optimize("no-jump-tables")
#endif

extern uint32_t dkrt_blocks(void);

enum { SPLIT_FUNC = 17, LEARN_NEXT = 255, FOCUS_BLOCKS = 1200 };
static struct {
    bool open, midi, exiting, labels;
    uint8_t assign, selected; /* Row + 1 while picking, and its highlighted destination. */
    uint8_t focus;
    uint32_t turned;
    volatile uint8_t learn; /* 0, LEARN_NEXT or the first received MIDI note. */
} split;

static void cancel(void)
{
    split.assign = split.learn = split.focus = 0;
    tk_trig_encoder_reset();
}

void tk_split_view_open(uint8_t *view)
{
    tk_perform_close();
    tk_chord_view_close();
    cancel();
    /* TRK + KEYBOARD enters a playable Split. Use the pattern's stored rows
     * (or the selected track's defaults), and only write on an OFF → ON edge. */
    TkSplitConfig c;
    if (!tk_split_settings(&c, false))
        goto unavailable;
    if (!c.enabled) {
        c.enabled = 1;
        if (!tk_split_settings(&c, true))
            goto unavailable;
    }
    split.open = true;
    split.midi = split.exiting = false;
    split.labels = dk_fw_input_key_down(SPLIT_FUNC);
    dk_fw_view_invalidate(view);
    return;

unavailable:
    tk_pattern_page_close();
    tk_split_notice("SPLIT UNAVAILABLE");
}

void tk_split_view_close(void)
{
    if (split.open) {
        split.open = false;
        cancel();
        tk_pattern_page_close();
    }
}

bool tk_split_visible(void)
{
    return split.open && tk_pattern_page_visible();
}

void tk_split_notice(const char *message)
{
    dk_fw_window_toast(dk_fw_window_ui_states(), "%s", message);
}

static bool save(TkSplitConfig *c)
{
    if (tk_split_settings(c, true))
        return true;
    tk_split_notice("SPLIT UNAVAILABLE");
    return false;
}

/* Plain KEYBOARD hands Split back to the selected track. Only consume the
 * gesture when stock would toggle an already active keyboard off. */
bool tk_split_keyboard(void)
{
    bool editor = tk_split_visible();
    TkSplitConfig c;
    if (!tk_split_settings(&c, false) || (!editor && !c.enabled))
        return false;
    bool native = tk_pattern_page_keyboard();
    if (!editor &&
        (!native || tk_chord_view_track() < TK_TRACKS || tk_pattern_page_track() >= TK_TRACKS))
        return false;
    uint32_t mode = tk_capture_midi_mode();
    if (mode == TK_CAPTURE_STEP || mode == TK_CAPTURE_HELD)
        return false;
    if (c.enabled) {
        c.enabled = 0;
        if (!save(&c))
            return true;
    }
    /* Held notes still own their releases, including recorded lengths. */
    tk_split_view_close();
    return native;
}

bool tk_split_learning(void)
{
    return split.learn == LEARN_NEXT && tk_split_visible() && !tk_pattern_page_selecting();
}

bool tk_split_learn(uint8_t pitch)
{
    if (!pitch || pitch > 127 || !tk_split_learning())
        return false;
    split.learn = pitch;
    return true;
}

void tk_split_view_poll(void)
{
    if (!split.midi) {
        /* Read FUNC without consuming it. The stock page keys, including
         * TRIG, dismiss the overlay and must keep doing so. */
        bool labels = dk_fw_input_key_down(SPLIT_FUNC);
        bool expired = split.focus && dkrt_blocks() - split.turned >= FOCUS_BLOCKS;
        if (expired)
            split.focus = 0;
        if (tk_split_preview_changed() || expired || labels != split.labels) {
            split.labels = labels;
            dk_fw_view_invalidate(tk_pattern_page_visible());
        }
        return;
    }
    uint8_t pitch = split.learn;
    if (!pitch || pitch == LEARN_NEXT)
        return;
    split.learn = 0;
    TkSplitConfig c;
    if (tk_split_settings(&c, false) && c.point != pitch) {
        c.point = pitch;
        save(&c);
    }
    dk_fw_view_invalidate(tk_pattern_page_visible());
}

/* A destination already in use exchanges places. Each row retains its own settings. */
static void assign(TkSplitConfig *c, unsigned row, uint8_t track)
{
    if (c->row[1 - row].track == track)
        c->row[1 - row].track = c->row[row].track;
    c->row[row].track = track;
}

static void change_page(uint8_t *view)
{
    cancel();
    split.midi = !split.midi;
    split.labels = !split.midi && dk_fw_input_key_down(SPLIT_FUNC);
    dk_fw_view_invalidate(view);
}

bool tk_split_view_pad(uint8_t index)
{
    /* PAGE arrives with the TRIG events, before the stock sequencer. */
    if (index == 16 && tk_split_visible() && !tk_pattern_page_selecting()) {
        if (!split.exiting)
            change_page(tk_pattern_page_visible());
        return true;
    }
    if (!split.assign || index >= TK_TRACKS || !tk_split_visible() || tk_pattern_page_selecting())
        return false;
    TkSplitConfig c;
    if (tk_split_settings(&c, false)) {
        assign(&c, split.assign - 1u, index);
        save(&c);
    }
    cancel();
    dk_fw_view_invalidate(tk_pattern_page_visible());
    return true;
}

int tk_split_view_led(uint32_t logical)
{
    if (logical == LED_KEYBOARD) {
        TkSplitConfig c;
        return tk_split_visible() && tk_split_settings(&c, false) && c.enabled ? 0x71 : -1;
    }
    if (logical >= LED_PAGE && logical < LED_PAGE + TK_STEPS / 16u && tk_split_visible() &&
        !tk_pattern_page_selecting()) {
        unsigned page = logical - LED_PAGE;
        return page == (unsigned)split.midi ? 0x21 : page < 2 ? 0x0a : 0x02;
    }
    unsigned index = logical - LED_TRIG;
    if (!split.assign || index >= TK_TRACKS || !tk_split_visible() || tk_pattern_page_selecting())
        return -1;
    return index == split.selected ? 0x71 : 0x02;
}

bool tk_split_view_key(uint8_t *view, uint32_t key, uint32_t flags)
{
    if (key != KEY_NO && key != KEY_YES && key != KEY_LEFT && key != KEY_RIGHT &&
        (key < FIRST_ENCODER_KEY || key >= FIRST_ENCODER_KEY + 8))
        return false;
    /* Keep both NO edges here, never send a stray release to the view underneath. */
    if (key == KEY_NO && split.exiting && !(flags & 1u)) {
        tk_split_view_close();
        return true;
    }
    if (!(flags & 1u) || (flags & (2u | 8u)) || split.exiting)
        return true;
    if (key == KEY_LEFT || key == KEY_RIGHT) {
        change_page(view);
        return true;
    }
    uint8_t picking = split.assign;
    bool learning = split.learn != 0;
    cancel();
    TkSplitConfig c;
    if (key == KEY_NO)
        split.exiting = !picking && !learning;
    else if (key == KEY_YES && tk_split_settings(&c, false)) {
        c.enabled ^= 1u;
        save(&c);
    } else if (split.midi && key == FIRST_ENCODER_KEY && !learning)
        split.learn = LEARN_NEXT;
    else if (!split.midi && (key == FIRST_ENCODER_KEY || key == FIRST_ENCODER_KEY + 4) &&
             tk_split_settings(&c, false)) {
        unsigned row = key == FIRST_ENCODER_KEY ? 0 : 1;
        if (picking != row + 1) {
            split.assign = (uint8_t)(row + 1);
            split.selected = c.row[row].track;
        }
    }
    dk_fw_view_invalidate(view);
    return true;
}

bool tk_split_view_turn(uint8_t *view, uint32_t knob, int32_t delta)
{
    if (knob < 1 || knob > 8)
        return false;
    if (split.exiting || !delta || (split.midi && knob > 5))
        return true;
    if (split.assign || split.learn) {
        cancel();
        dk_fw_view_invalidate(view);
    }
    delta = tk_clamp(delta, -64, 64);
    if (split.midi ? knob == 1 : knob == 4 || knob == 8)
        tk_trig_encoder_reset();
    else
        delta = tk_trig_discrete_delta(delta, 0, TK_PATTERN_PAGE, (uint8_t)knob, split.midi);
    TkSplitConfig c;
    if (!delta || !tk_split_settings(&c, false))
        return true;
    TkSplitConfig before = c;
    if (split.midi) {
        if (knob == 1)
            c.point = (uint8_t)tk_clamp(c.point + delta, 0, 127);
        else if (knob == 2)
            c.link = delta > 0;
        else if (knob == 3 || knob == 4)
            c.transpose[knob - 3] = (int8_t)tk_clamp(c.transpose[knob - 3] + delta, -3, 3);
        else
            c.record = (uint8_t)tk_clamp(c.record + delta, 0, 2);
    } else {
        unsigned row = (knob - 1u) / 4u;
        TkSplitRow *r = &c.row[row];
        if (knob == 1 || knob == 5)
            assign(&c, row, (uint8_t)tk_clamp(r->track + delta, 0, TK_TRACKS - 1));
        else if (knob == 2 || knob == 6)
            r->mode = (uint8_t)tk_clamp(r->mode + delta, 0, TK_ROW_COUNT - 1);
        else if (knob == 3 || knob == 7)
            r->octave = (int8_t)tk_clamp(r->octave + delta, -3, 3);
        else
            r->velocity = (uint8_t)tk_clamp(r->velocity + delta, 0, 127);
    }
    if (!split.midi) {
        split.focus = (uint8_t)knob;
        split.turned = dkrt_blocks();
    }
    if (!tk_bytes_equal(&c, &before, sizeof c))
        save(&c);
    dk_fw_view_invalidate(view);
    return true;
}

static void cell(uint8_t *b, uint8_t *font, unsigned i, const char *label, const char *value, int n)
{
    int x = 16 + 32 * (int)(i % 4u), y = i < 4 ? 27 : 0;
    dk_fw_text_draw_box(b, font, x, y, 1, 0, 0, "%s", label);
    if (value)
        dk_fw_text_draw_box(b, font, x, y + 13, 1, 0, 0, "%s", value);
    else
        dk_fw_text_draw_box(b, font, x, y + 13, 1, 0, 0, "%d", n);
}

/* Keep the full name for the title. The pad grid wraps longer names. */
static void key_name(char name[5], const TkSplitKey *key)
{
    if (key->pitch == TK_SPLIT_EMPTY) {
        memcpy(name, "-", 2);
        return;
    }
    uint8_t root = key->pitch % 12u;
    if (key->voice.count < 2) {
        *tk_trig_pitch_class_name(name, root) = 0;
        return;
    }
    tk_trig_compact_name(name, root, &key->voice);
    /* For a custom voicing, preserve the playable root on each key. */
    if (name[0] == 'U') {
        char *end = tk_trig_pitch_class_name(name, root);
        memcpy(end, "*", 2);
    }
}

static void draw_row(uint8_t *b, uint8_t *font, const TkSplitPreview *preview,
                     const TkSplitRow *row, unsigned side)
{
    static const char *const modes[] = {"CHRM", "KEY",  "TONES", "BUILD",
                                        "PROG", "ROOT", "MEM",   "DRUM"};
    int y = side ? 19 : 46;
    if (split.labels) {
        dk_fw_text_draw_box(b, font, 16, y, 1, 0, 0, "%s", side ? "LOWER" : "UPPER");
        dk_fw_text_draw_box(b, font, 48, y, 1, 0, 0, "MODE");
        dk_fw_text_draw_box(b, font, 80, y, 1, 0, 0, "OCT");
        dk_fw_text_draw_box(b, font, 112, y, 1, 0, 0, "VEL");
    } else {
        if (split.assign == side + 1)
            dk_fw_text_draw_box(b, font, 16, y, 1, 0, 0, "TRIG?");
        else
            dk_fw_text_draw_box(b, font, 16, y, 1, 0, 0, "T%02d", row->track + 1);
        dk_fw_text_draw_box(b, font, 48, y, 1, 0, 0, "%s", modes[row->mode]);
        dk_fw_text_draw_box(b, font, 80, y, 1, 0, 0, row->octave > 0 ? "+%d" : "%d", row->octave);
        dk_fw_text_draw_box(b, font, 112, y, 1, 0, 0, row->velocity ? "%d" : "INH", row->velocity);
    }
    y -= 17;
    uint8_t base = preview->key[side * 8u].pitch;
    for (unsigned j = 0; j < 8; ++j) {
        unsigned i = side * 8u + j;
        int x = 8 + (int)j * 16;
        const TkSplitKey *key = &preview->key[i];
        char name[5] = {0};
        key_name(name, key);
        dk_fw_draw_fill_rect(b, x - 6, y, x + 6, y, 1);
        dk_fw_draw_fill_rect(b, x - 6, y + 13, x + 6, y + 13, 1);
        dk_fw_draw_fill_rect(b, x - 7, y + 1, x - 7, y + 12, 1);
        dk_fw_draw_fill_rect(b, x + 7, y + 1, x + 7, y + 12, 1);
        if (name[2]) {
            /* Two stock glyphs per line inside the outline. Keep a sharp
             * with its root and wrap e.g. Dm7 as D / m7, CmM7 as Cm / M7. */
            unsigned wrap = name[1] == '#' || name[3] ? 2 : 1;
            dk_fw_text_draw_box(b, font, x, y + 1, 1, 0, 0, "%s", name + wrap);
            name[wrap] = 0;
            dk_fw_text_draw_box(b, font, x, y + 7, 1, 0, 0, "%s", name);
        } else
            dk_fw_text_draw_box(b, font, x, y + 4, 1, 0, 0, "%s", name);
        if (preview->held & (1u << i))
            dk_fw_draw_fill_rect(b, x - 6, y + 1, x + 6, y + 12, -1);
        if (preview->linked & (1u << i))
            dk_fw_draw_fill_rect(b, x - 4, y - 2, x + 4, y - 2, 1);
        if (key->pitch < 128 && key->pitch > base && (key->pitch - base) % 12 == 0 &&
            (row->mode == TK_ROW_CHRD || row->mode == TK_ROW_KEY || row->mode == TK_ROW_BUILD ||
             row->mode == TK_ROW_MEM))
            dk_fw_draw_fill_rect(b, x - 1, y + 13, x + 1, y + 14, 1);
    }
}

void tk_split_view_draw(uint8_t *b, uint8_t *font)
{
    static const char *const recording[] = {"BOTH", "UP", "LOW"};
    TkSplitConfig c;
    if (!tk_split_settings(&c, false)) {
        dk_fw_text_draw_box(b, font, 64, 27, 1, 0, 0, "SPLIT UNAVAILABLE");
        return;
    }
    dk_fw_text_draw_box(b, font, 126, 57, 2, 0, 0, "%s", split.midi ? "< ROWS" : "MIDI >");
    if (split.midi) {
        dk_fw_text_draw_box(b, font, 57, 57, 1, 0, 0, "SPLIT %s", c.enabled ? "ON" : "OFF");
        char note[5];
        *tk_trig_pitch_name(note, c.point) = 0;
        cell(b, font, 0, "MIDI", split.learn ? "KEY?" : c.point ? note : "OFF", 0);
        cell(b, font, 1, "LINK", c.link ? "ON" : "OFF", 0);
        cell(b, font, 2, "UP", NULL, c.transpose[0]);
        cell(b, font, 3, "LO", NULL, c.transpose[1]);
        cell(b, font, 4, "REC", recording[c.record], 0);
        dk_fw_text_draw_box(b, font, 80, 13, 1, 0, 0, "SET SPLIT KEY");
        dk_fw_text_draw_box(b, font, 80, 0, 1, 0, 0, "%s",
                            split.learn ? "PLAY A MIDI KEY" : "PUSH A THEN PLAY");
    } else {
        TkSplitPreview preview;
        tk_split_preview(&c, &preview);
        char chord[5];
        const char *title = c.enabled ? "SPLIT" : "SPLIT OFF";
        if (split.focus) {
            static const char *const names[] = {"TRACK", "MODE", "OCTAVE", "VELOCITY"};
            dk_fw_text_draw_box(b, font, 57, 57, 1, 0, 0, "%s %s",
                                split.focus > 4 ? "LOWER" : "UPPER", names[(split.focus - 1) % 4]);
        } else if (c.enabled && preview.chord.voice.count) {
            key_name(chord, &preview.chord);
            dk_fw_text_draw_box(b, font, 57, 57, 1, 0, 0, "SPLIT  %s", chord);
        } else
            dk_fw_text_draw_box(b, font, 57, 57, 1, 0, 0, "%s", title);
        for (unsigned side = 0; side < 2; ++side)
            draw_row(b, font, &preview, &c.row[side], side);
    }
}
