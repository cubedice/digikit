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
enum { SPLIT_ROWS, SPLIT_MIDI, SPLIT_LINKS, SPLIT_PAGES };
static struct {
    bool open, exiting, labels;
    uint8_t page, destination;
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
    split.page = SPLIT_ROWS;
    split.exiting = false;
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
    if (split.page == SPLIT_ROWS) {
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

static void change_page(uint8_t *view, bool back)
{
    cancel();
    split.page = (uint8_t)((split.page + (back ? SPLIT_PAGES - 1 : 1)) % SPLIT_PAGES);
    split.labels = split.page == SPLIT_ROWS && dk_fw_input_key_down(SPLIT_FUNC);
    if (split.page == SPLIT_LINKS) {
        uint8_t track = tk_pattern_page_track();
        split.destination = track < TK_TRACKS ? track : 0;
    }
    dk_fw_view_invalidate(view);
}

bool tk_split_view_pad(uint8_t index)
{
    /* PAGE arrives with the TRIG events, before the stock sequencer. */
    if (index == 16 && tk_split_visible() && !tk_pattern_page_selecting()) {
        if (!split.exiting)
            change_page(tk_pattern_page_visible(), false);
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
        return page == split.page ? 0x21 : page < SPLIT_PAGES ? 0x0a : 0x02;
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
        change_page(view, key == KEY_LEFT);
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
    } else if (split.page == SPLIT_MIDI && key == FIRST_ENCODER_KEY && !learning)
        split.learn = LEARN_NEXT;
    else if (split.page == SPLIT_ROWS &&
             (key == FIRST_ENCODER_KEY || key == FIRST_ENCODER_KEY + 4) &&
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

static bool builder_zone(void)
{
    TkParams params;
    return tk_trig_display(split.destination, &params) && params.chord == TK_CHORD_BUILD;
}

/* Links belong to the destination track, independently of either Split row. */
static void link_turn(uint32_t knob, int delta)
{
    uint8_t track = split.destination;
    if (knob == 1) {
        split.destination = (uint8_t)tk_clamp(track + delta, 0, TK_TRACKS - 1);
        return;
    }
    TkPerformance p;
    if (!tk_trig_performance(track, &p, false) || (!p.source && knob >= 3 && knob <= 6))
        return;
    if (p.lead == track + 1)
        p.lead = 0;
    switch (knob) {
    case 2: {
        /* Omit self and skip descendants so a turn can never create a loop. */
        int index = p.source - (p.source > track);
        index = tk_clamp(index + delta, 0, TK_TRACKS - 1);
        for (; index >= 0 && index < TK_TRACKS; index += delta > 0 ? 1 : -1) {
            p.source = (uint8_t)(index + (index > track));
            if (tk_trig_performance(track, &p, true))
                return;
        }
        return;
    }
    case 3:
        p.role = (uint8_t)tk_clamp(p.role + delta, TK_FOLLOW_ROOT, TK_FOLLOW_THIRD);
        break;
    case 4:
        p.transpose = (int8_t)tk_clamp(p.transpose + delta, -3, 3);
        break;
    case 5:
        p.gain = (uint8_t)tk_clamp(p.gain + delta, 0, 127);
        break;
    case 6:
        p.legato = delta > 0;
        break;
    case 8:
        if (!builder_zone())
            return;
        p.zone = (uint8_t)tk_clamp(p.zone + delta, 0, 10);
        break;
    default:
        return;
    }
    tk_trig_performance(track, &p, true);
}

bool tk_split_view_turn(uint8_t *view, uint32_t knob, int32_t delta)
{
    if (knob < 1 || knob > 8)
        return false;
    if (split.exiting || !delta || (split.page == SPLIT_MIDI && knob > 5))
        return true;
    if (split.assign || split.learn) {
        cancel();
        dk_fw_view_invalidate(view);
    }
    delta = tk_clamp(delta, -64, 64);
    if (split.page == SPLIT_LINKS  ? knob == 5
        : split.page == SPLIT_MIDI ? knob == 1
                                   : knob == 4 || knob == 8)
        tk_trig_encoder_reset();
    else
        delta = tk_trig_discrete_delta(delta, 0, TK_PATTERN_PAGE, (uint8_t)knob, split.page);
    if (!delta)
        return true;
    if (split.page == SPLIT_LINKS) {
        link_turn(knob, delta);
        dk_fw_view_invalidate(view);
        return true;
    }
    TkSplitConfig c;
    if (!tk_split_settings(&c, false))
        return true;
    TkSplitConfig before = c;
    if (split.page == SPLIT_MIDI) {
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
    if (split.page == SPLIT_ROWS) {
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

static void track_cell(uint8_t *b, uint8_t *font, unsigned i, const char *label, uint8_t track)
{
    char name[4] = {'T', (char)('0' + track / 10), (char)('0' + track % 10), 0};
    cell(b, font, i, label, track ? name : "OFF", 0);
}

static void draw_links(uint8_t *b, uint8_t *font)
{
    static const char *const roles[] = {"ROOT", "LOW", "HIGH", "FULL", "UPPR", "5TH", "2ND", "3RD"};
    TkPerformance p;
    track_cell(b, font, 0, "DEST", split.destination + 1);
    if (!tk_trig_performance(split.destination, &p, false))
        return;
    track_cell(b, font, 1, "FROM", p.source);
    if (p.source) {
        cell(b, font, 2, "ROLE", roles[p.role], 0);
        cell(b, font, 3, "OCT", NULL, p.transpose);
        cell(b, font, 4, "VEL", p.gain ? NULL : "INH", p.gain);
        cell(b, font, 5, "LGTO", p.legato ? "ON" : "OFF", 0);
    }
    if (builder_zone()) {
        char zone[5];
        if (p.zone)
            *tk_trig_pitch_name(zone, (uint8_t)((p.zone - 1) * 12)) = 0;
        cell(b, font, 7, "ZONE", p.zone ? zone : "OFF", 0);
    }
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
    static const char *const pages[] = {"MIDI >", "<ROWS LINKS>", "< MIDI"};
    dk_fw_text_draw_box(b, font, 126, 57, 2, 0, 0, "%s", pages[split.page]);
    if (split.page == SPLIT_LINKS) {
        dk_fw_text_draw_box(b, font, 57, 57, 1, 0, 0, "LINKS  SPL %s", c.enabled ? "ON" : "OFF");
        draw_links(b, font);
    } else if (split.page == SPLIT_MIDI) {
        dk_fw_text_draw_box(b, font, 44, 57, 1, 0, 0, "SPLIT %s", c.enabled ? "ON" : "OFF");
        char note[5];
        *tk_trig_pitch_name(note, c.point) = 0;
        cell(b, font, 0, "MIDI", split.learn ? "KEY?" : c.point ? note : "OFF", 0);
        cell(b, font, 1, "HARM", c.link ? "ON" : "OFF", 0);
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
