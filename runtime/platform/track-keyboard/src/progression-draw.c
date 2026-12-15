#include "progression-draw.h"
#include "pattern-page.h"
#include "progression-view.h"
#include "tonnetz.h"
#include "track-memory.h"
#include "track-service.h"
#include "trig-view.h"

#include "dk_fw_draw.h"
#include "dk_fw_text.h"

/* Keep the four quality pads and their lights on the displayed chord. */
static uint8_t shown_type(const TkProgPage *page)
{
    if (!page->live.keys)
        return tk_chord_edit_shown_type(&page->chord);
    TkRecipe notes = tk_memory_recipe(&page->live.chord.voicing);
    return tk_recipe_type(&notes);
}

int tk_prog_led(const TkProgPage *page, uint32_t logical)
{
    uint8_t bank = (page->preview.length ? page->preview.step : page->step) / 16u;
    /* Read with each frame of lights, so that the step light moves with the sequencer's own. */
    int now = page->preview.length ? page->preview.step : page->playhead;
    if (!page->preview.length && (logical >= LED_PAGE || !tk_prog_input(page)))
        now = tk_trig_progression_now();
    int playhead = now < 0 ? -1 : now & 0xff;
    if (logical >= LED_PAGE) {
        /* The values of the sequencer in GRID RECORDING (finding 420): the page
         * shown, the other pages of the pattern, and the page that plays dark
         * on the second half of each beat. */
        unsigned shown = logical - LED_PAGE;
        if (playhead >= 0 && (unsigned)playhead / 16u == shown && (playhead & 2))
            return 0x02;
        return shown == bank ? 0x21 : shown < tk_prog_view_pages() ? 0x0a : 0x02;
    }
    uint8_t index = (uint8_t)(logical - LED_TRIG);
    if (page->preview.length) {
        uint8_t step = 16u * bank + index;
        if (step == playhead)
            return 0x11;
        for (unsigned i = 0; i < page->preview.count; ++i)
            if (step == page->preview.marks[i])
                return 0x41;
        return 0x01;
    }
    if (tk_prog_input(page)) {
        if (page->input == PROG_NET && index >= 12) {
            /* Steady, full-bright pads. HOME stays green and a recent move
             * gets its own flash, mirrored on the OLED. */
            if (page->move == index - 11u)
                return 0x41;
            if (index == 15 && !page->alternate)
                return 0x21;
            TkPatternChord next = tk_prog_target(page, index - 12u);
            uint16_t scale = tk_build_scale(page->chord.key);
            for (uint8_t i = 0; i < next.voicing.count; ++i) {
                unsigned pc = (unsigned)(next.root + next.voicing.intervals[i] + 132) % 12u;
                if (!(scale & (1u << pc)))
                    return 0x61;
            }
            return 0x71;
        }
        /* The same lights as the chord builder (tk_picker_led): the notes of the
         * KEY on TRIG 1–12, the four types on TRIG 13–16 with the one in use bright. */
        if (index >= 12)
            return shown_type(page) == TK_BUILD_DIM + index - 12u ? 0x71 : 0x72;
        unsigned note = (tk_chord_view_root_base(page->track) + index) % 12u;
        bool scale = tk_build_scale(page->chord.key) & (1u << note);
        if (page->live.keys) {
            if (note == page->live.chord.root)
                return 0x41;
            return page->live.keys & (1u << note) ? 0x72 : scale ? 0x42 : 0x01;
        }
        return scale ? 0x41 : 0x01;
    }
    uint8_t step = (uint8_t)(16u * bank + index);
    /* The sequencer's red step light (0x11) passes over the other lights while it runs. */
    if (step == playhead)
        return 0x11;
    if (step == page->step)
        return 0x71;
    uint8_t root;
    TkChordMemory voicing;
    return tk_trig_progression_read(step, true, &root, &voicing) ? 0x41 : 0x01;
}

uint16_t tk_prog_chord_name(char name[12], const TkPatternChord *chord)
{
    TkRecipe notes = tk_memory_recipe(&chord->voicing);
    tk_trig_chord_name(name, (TkBuild){.type = TK_BUILD_MAJ}, chord->root, &notes);
    return (uint16_t)((tk_recipe_classes(&notes) << 4) | chord->root);
}

/* At 14 pixels the stock three-letter labels would touch the key edges.
 * These four 11-pixel masks leave a clear column on each side. Emit one
 * span per run of ink, with the top scanline first. */
static void modifier_label(uint8_t *bitmap, unsigned index, int x, int y)
{
    static const uint16_t rows[4][5] = {
        {0x649, 0x54f, 0x54f, 0x549, 0x649}, /* DIM */
        {0x4a9, 0x7ad, 0x7ab, 0x4a9, 0x4a9}, /* MIN */
        {0x527, 0x751, 0x771, 0x555, 0x552}, /* MAJ */
        {0x757, 0x454, 0x757, 0x151, 0x777}, /* SUS */
    };
    for (int row = 0; row < 5; ++row) {
        unsigned bits = rows[index][row];
        for (int right = x + 5; bits; --right, bits >>= 1) {
            if (!(bits & 1u))
                continue;
            int end = right;
            while (bits & 2u) {
                bits >>= 1;
                --right;
            }
            dk_fw_draw_fill_rect(bitmap, right, y + 2 - row, end, y + 2 - row, 1);
        }
    }
}

/* The physical pad layout. The stock TRIG page keeps its left rail and
 * lower parameter row, while PTN + KEYBOARD can use all eight columns. */
static void draw_keys(const TkProgPage *page, uint8_t *bitmap, uint8_t *font, uint8_t root,
                      uint16_t notes)
{
    static const char *const short_types[] = {"o", "m", "M", "S4"};
    bool full = page->page == TK_PATTERN_PAGE;
    unsigned base = tk_chord_view_root_base(page->track);
    uint8_t type = shown_type(page);
    for (unsigned i = 0; i < 16; ++i) {
        bool modifier = i >= 12;
        unsigned note = (base + i) % 12u;
        int x = (full ? 8 : 31) + (full ? 16 : 12) * (int)(i % 8u);
        int y = full ? (i < 8 ? 32 : 12) : (i < 8 ? 39 : 28);
        char pitch[4];
        const char *label;
        bool selected, underline;
        if (modifier) {
            label = short_types[i - 12];
            selected = !page->live.keys && page->chord.type == TK_BUILD_DIM + i - 12;
            underline = type == TK_BUILD_DIM + i - 12;
        } else {
            *tk_trig_pitch_class_name(pitch, note) = 0;
            label = pitch;
            selected = notes && note == root;
            underline = notes & (1u << note);
        }
        if (full && modifier)
            modifier_label(bitmap, i - 12u, x, y);
        else
            dk_fw_text_draw_box(bitmap, font, x, y - 2, 1, 0, 0, "%s", label);
        if (full) {
            dk_fw_draw_fill_rect(bitmap, x - 6, y + 7, x + 6, y + 7, 1);
            dk_fw_draw_fill_rect(bitmap, x - 6, y - 7, x + 6, y - 7, 1);
            dk_fw_draw_fill_rect(bitmap, x - 7, y - 6, x - 7, y + 6, 1);
            dk_fw_draw_fill_rect(bitmap, x + 7, y - 6, x + 7, y + 6, 1);
            if (selected)
                dk_fw_draw_fill_rect(bitmap, x - 6, y - 6, x + 6, y + 6, -1);
        } else if (selected)
            dk_fw_draw_fill_rect(bitmap, x - 5, y - 3, x + 5, y + 3, -1);
        if (underline) {
            int half = full && modifier ? 5 : 3;
            int line = y - (full ? 9 : 5);
            dk_fw_draw_fill_rect(bitmap, x - half, line, x + half, line, 1);
        }
    }
}

static void draw_list(const TkProgPage *page, uint8_t *bitmap, uint8_t *font)
{
    unsigned shown = 0;
    int cursor_x = -1, cursor_y = 0, playing_x = -1, playing_y = 0;
    for (unsigned step = 0; step < TK_STEPS && shown < 18; ++step) {
        TkPatternChord chord;
        if (!tk_trig_progression_read((uint8_t)step, true, &chord.root, &chord.voicing))
            continue;
        char name[12];
        tk_prog_chord_name(name, &chord);
        int x = 26 + 32 * (int)(shown / 6u), y = 36 - 7 * (int)(shown % 6u);
        dk_fw_text_draw_box(bitmap, font, x + 2, y, 0, 0, 0, "%d %s", (int)step + 1, name);
        if (step <= page->step)
            cursor_x = x, cursor_y = y;
        if (page->playhead >= 0 && step <= (unsigned)page->playhead)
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

/* A pad has room for five characters. Keep the quality visible on C#m+9
 * and C#M7. The header spells out the full name. */
static void net_name(char name[12], const TkPatternChord *chord)
{
    tk_prog_chord_name(name, chord);
    char *tail = name + (name[1] == '#' ? 2 : 1);
    if (*tail == 'm' && !(tail[1] == 'a' && tail[2] == 'j'))
        ++tail;
    if (*tail == 'm' && tail[1] == 'a' && tail[2] == 'j') {
        tail[0] = 'M';
        tail[1] = tail[3];
        tail[2] = 0;
    } else if (*tail == 'a' && tail[1] == 'd') {
        memcpy(tail, "+9", 3);
    } else if (name[1] && name[2] && name[3] && name[4] && name[5]) {
        memcpy(name, "USER", 5);
    }
}

static void draw_chord_controls(const TkProgPage *page, uint8_t *view, uint8_t *bitmap,
                                uint8_t *font, int y)
{
    const TkChordEdit *edit = &page->chord;
    /* A-D follow the builder. D changes the inversion, not a voice count. */
    static const char *const captions[] = {"ROOT", "TYPE", "EXT", "INV"};
    char root[5];
    *tk_trig_pitch_class_name(root, edit->root) = 0;
    const char *const values[] = {
        root,
        edit->build ? tk_trig_chord_types[edit->shape.type] : "USER",
        edit->build ? tk_trig_chord_extensions[edit->shape.extension] : "",
    };
    bool held = view && view[SHOW_VALUES] != 0;
    for (unsigned i = 0; i < 4; ++i) {
        int x = 33 + 26 * (int)i;
        bool focus = view && !tk_prog_input(page) ? tk_trig_focus_active(view + FOCUS_TRACKER, i)
                                                  : page->focus == i + 1;
        bool normal = !view && y == 27;
        bool value = (held || focus || normal) && (i < 2 || edit->build);
        if (normal)
            dk_fw_text_draw_box(bitmap, font, x, y, 1, 0, 0, "%s", captions[i]);
        if (normal && !value)
            continue;
        int row = normal ? 40 : y;
        if (!value)
            dk_fw_text_draw_box(bitmap, font, x, y, 1, 0, 0, "%s", captions[i]);
        else if (i == 3)
            tk_trig_draw_inversion(bitmap, font, x, row, edit->shape.inversion);
        else
            dk_fw_text_draw_box(bitmap, font, x, row, 1, 0, 0, "%s", values[i]);
    }
}

static void draw_net_controls(const TkProgPage *page, uint8_t *bitmap, uint8_t *font, int row);

/* KEYS and MAP edit one draft. Its spelling, step, and '*' stay put on E.
 * PTN has the whole width and its own STEP field. TRIG needs the space
 * for the track badge and level, and shows the input mode in cell E. */
static void draw_heading(const TkProgPage *page, uint8_t *view, uint8_t *bitmap, uint8_t *font,
                         int step, const char *name, unsigned width, char *pitches, unsigned named)
{
    if (page->focus || (view && view[SHOW_VALUES])) {
        draw_chord_controls(page, view, bitmap, font, 47);
        return;
    }
    bool full = page->page == TK_PATTERN_PAGE;
    bool dirty = page->dirty && !page->live.keys;
    int start = full ? 1 : step > 99 ? 46 : 41;
    int end = full ? 95 : 121;
    int used = start + 5 * (int)(width + dirty) + 2;
    if (used + 5 * (int)named > end) {
        char *out = pitches;
        for (const char *s = pitches; *s; ++s)
            if (*s != ' ')
                *out++ = *s;
        *out = 0;
        named = (unsigned)(out - pitches);
    }
    if (full) {
        dk_fw_text_draw_box(bitmap, font, 112, 47, 1, 0, 0, "%s",
                            page->input == PROG_NET ? "MAP" : "KEYS");
        dk_fw_draw_fill_rect(bitmap, 99, 46, 125, 52, -1);
    } else {
        dk_fw_text_draw_box(bitmap, font, 23, 47, 0, 0, 0, "S%02d", step);
    }
    dk_fw_text_draw_box(bitmap, font, start, 47, 0, 0, 0, "%s%s", name, dirty ? "*" : "");
    if (used + 5 * (int)named <= end) {
        int half = 5 * (int)named / 2;
        int centre = full ? tk_clamp(61, used + half, end - half) : end - half;
        dk_fw_text_draw_box(bitmap, font, centre, 47, 1, 0, 0, "%s", pitches);
    }
}

static void draw_net(const TkProgPage *page, uint8_t *view, uint8_t *bitmap, uint8_t *font,
                     bool diagram)
{
    char name[12];
    bool full = page->page == TK_PATTERN_PAGE;
    if (full)
        dk_fw_draw_fill_rect(bitmap, 70, 2, 70, 42, 1);
    if (!full && !diagram && !page->focus && !(view && view[SHOW_VALUES]))
        draw_chord_controls(page, view, bitmap, font, 37);
    for (unsigned i = 0; i < 4; ++i) {
        TkPatternChord next = tk_prog_target(page, i);
        net_name(name, &next);
        if (full) {
            int y = 35 - 10 * (int)i;
            dk_fw_text_draw_box(bitmap, font, 81, y, 1, 0, 0, "%d", 13 + (int)i);
            dk_fw_text_draw_box(bitmap, font, 126, y, 2, 0, 0, "%s",
                                i == 3 && !page->alternate ? "HOME" : name);
            if (page->move == i + 1u)
                dk_fw_draw_fill_rect(bitmap, 75, y - 1, 87, y + 5, -1);
            continue;
        }
        if (diagram) {
            int y = 39 - (int)i * 8;
            /* Keep the pad column fixed. A five-character chord uses
             * the extra space to its left to fit through pixel 122. */
            bool wide = name[1] && name[2] && name[3] && name[4];
            dk_fw_text_draw_box(bitmap, font, 92, y, 1, 0, 0, "%d", 13 + (int)i);
            dk_fw_text_draw_box(bitmap, font, wide ? 99 : 103, y, 0, 0, 0, "%s", name);
            if (page->move == i + 1u)
                dk_fw_draw_fill_rect(bitmap, 87, y - 1, 97, y + 5, -1);
            continue;
        }
        /* Four five-character names use the whole 100 px from 23 through 122. */
        int x = 35 + 25 * (int)i;
        dk_fw_text_draw_box(bitmap, font, x, 28, 1, 0, 0, "%s", name);
        dk_fw_text_draw_box(bitmap, font, x, 20, 1, 0, 0, "%d", 13 + (int)i);
        if (page->move == i + 1u)
            dk_fw_draw_fill_rect(bitmap, x - 6, 19, x + 6, 26, -1);
    }
    if (full)
        return;
    if (!page->alternate) {
        /* House beside 16. FUNC puts a fourth destination here instead. */
        int x = diagram ? 82 : 117, y = diagram ? 15 : 20;
        dk_fw_draw_fill_rect(bitmap, x, y, x + 4, y + 3, 1);
        dk_fw_draw_fill_rect(bitmap, x + 1, y + 4, x + 3, y + 4, 1);
        dk_fw_draw_fill_rect(bitmap, x + 2, y + 5, x + 2, y + 5, 1);
        dk_fw_draw_fill_rect(bitmap, x + 2, y, x + 2, y + 1, 0);
    }
    draw_net_controls(page, bitmap, font, diagram ? 7 : 10);
}

static void draw_net_controls(const TkProgPage *page, uint8_t *bitmap, uint8_t *font, int row)
{
    dk_fw_text_draw_box(bitmap, font, 33, row, 1, 0, 0, "%s", page->alternate ? "FUNC" : "MAP");
    dk_fw_text_draw_box(bitmap, font, 59, row, 1, 0, 0, "M%d", (int)page->memory + 1);
    dk_fw_text_draw_box(bitmap, font, 85, row, 1, 0, 0, "%d ST", page->net.grid);
    dk_fw_text_draw_box(bitmap, font, 33, 0, 1, 0, 0, "MODE");
    dk_fw_text_draw_box(bitmap, font, 59, 0, 1, 0, 0, "MEM");
    dk_fw_text_draw_box(bitmap, font, 85, 0, 1, 0, 0, "SNAP");
    if (page->recording) {
        dk_fw_text_draw_box(bitmap, font, 111, 5, 1, 0, 0, "REC");
        dk_fw_draw_fill_rect(bitmap, 100, 3, 122, 13, -1);
    } else {
        /* A button distinguishes the press-only NEXT from the three knobs. */
        dk_fw_text_draw_box(bitmap, font, 111, 5, 1, 0, 0, "NEXT");
        dk_fw_draw_fill_rect(bitmap, 100, 3, 122, 3, 1);
        dk_fw_draw_fill_rect(bitmap, 100, 13, 122, 13, 1);
        dk_fw_draw_fill_rect(bitmap, 100, 4, 100, 12, 1);
        dk_fw_draw_fill_rect(bitmap, 122, 4, 122, 12, 1);
    }
}

/* Audition borrows the canvas, leaving the draft and its cursor untouched. */
static void draw_preview(const TkProgPage *page, uint8_t *bitmap, uint8_t *font)
{
    int step = page->preview.step, length = page->preview.length;
    bool net = page->input != PROG_LEARN && page->preview.camera.from.dir;
    if (!net) {
        dk_fw_text_draw_box(bitmap, font, 25, 46, 0, 0, 0, "S%02d/%02d", step + 1, length);
        dk_fw_text_draw_box(bitmap, font, 121, 46, 2, 0, 0, "A STOP");
    }
    /* A proportional ruler. The ticks are chord changes, not grid lines. */
    dk_fw_draw_fill_rect(bitmap, 25, 7, 120, 7, 1);
    int change = -1;
    for (unsigned i = 0; i < page->preview.count; ++i) {
        int mark = page->preview.marks[i];
        if (mark <= step)
            change = mark;
        int x = 25 + 96 * mark / length;
        dk_fw_draw_fill_rect(bitmap, x, 3, x, 6, 1);
    }
    int x = 25 + 96 * step / length;
    dk_fw_draw_fill_rect(bitmap, 25, 8, x, 9, 1);
    for (int i = 0; i < 3; ++i)
        dk_fw_draw_fill_rect(bitmap, x - i, 10 + i, x + i, 10 + i, 1);

    bool edited = page->dirty && page->chord.voicing.count && change == page->step;
    TkPatternChord chord = {.root = page->chord.root, .voicing = page->chord.voicing};
    if (change < 0 || (!edited && !tk_trig_progression_read((uint8_t)change, true, &chord.root,
                                                            &chord.voicing))) {
        dk_fw_text_draw_box(bitmap, font, 73, 27, 1, 0, 0, "REST");
        return;
    }
    char name[12];
    tk_prog_chord_name(name, &chord);
    if (net) {
        /* Keep the chord title still while the map moves beneath it. */
        dk_fw_text_draw_box(bitmap, font, 25, 46, 0, 0, 0, "S%02d", step + 1);
        dk_fw_text_draw_box(bitmap, font, 69, 46, 1, 0, 0, "%s%s", name, edited ? "*" : "");
        unsigned width = 0;
        while (name[width])
            ++width;
        if (width + edited <= 8)
            dk_fw_text_draw_box(bitmap, font, 121, 46, 2, 0, 0, "A STOP");
        else {
            dk_fw_text_draw_box(bitmap, font, 112, 46, 2, 0, 0, "A");
            dk_fw_draw_fill_rect(bitmap, 116, 46, 120, 50, 1);
        }
        tk_prog_camera_draw(&page->preview.camera, bitmap, font);
        return;
    }
    tk_trig_draw_octave(bitmap, 52, 27, false, tk_pattern_chord_classes(&chord), 0);
    dk_fw_text_draw_box(bitmap, font, 73, 18, 1, 0, 0, "%s%s", name, edited ? "*" : "");
}

void tk_prog_draw(const TkProgPage *page, uint8_t *view, uint8_t *bitmap, uint8_t *font)
{
    bool full = page->page == TK_PATTERN_PAGE;
    bool live = page->live.keys != 0;
    int step = 1 + (live ? page->playhead : page->step);
    bool input = tk_prog_input(page);
    if (full) {
        dk_fw_text_draw_box(bitmap, font, 40, 57, 1, 0, 0, "%s",
                            page->recording ? "REC" : "CHORDS");
        int position = page->preview.length ? page->preview.step + 1 : step;
        dk_fw_text_draw_box(bitmap, font, 85, 57, 1, 0, 0, "STEP %d", position);
        if (!input || page->list || page->preview.length) {
            dk_fw_text_draw_box(bitmap, font, 10, 31, 1, 0, 0, "PAGE");
            dk_fw_text_draw_box(bitmap, font, 10, 21, 1, 0, 0, "%d/%d",
                                1 + tk_prog_view_display_step() / 16, tk_prog_view_pages());
        }
    }
    if (page->preview.length) {
        draw_preview(page, bitmap, font);
        return;
    }
    if (page->list) {
        dk_fw_text_draw_box(bitmap, font, 25, 46, 0, 0, 0, "FUNC+A PLAY");
        dk_fw_text_draw_box(bitmap, font, 121, 46, 2, 0, 0, "S%02d", page->step + 1);
        draw_list(page, bitmap, font);
        return;
    }
    const TkChordEdit *edit = &page->chord;
    bool net = page->input == PROG_NET;
    bool live_net = live && page->input != PROG_LEARN;
    bool diagram = live_net || (net && tk_prog_has_triangle(page));
    uint8_t root = live ? page->live.chord.root : edit->root;
    TkRecipe notes = tk_memory_recipe(live ? &page->live.chord.voicing : &edit->voicing);
    uint16_t classes = 0;
    char name[12] = {0}, pitches[24], *out = pitches;
    /* Spell the entire chord even when the triangle shows just the triad. */
    for (uint8_t i = 0; i < notes.count; ++i) {
        /* Note names without an octave: the track that plays the chord gives it. */
        unsigned note = (unsigned)(root + notes.notes[i].interval + 132) % 12u;
        classes |= (uint16_t)(1u << note);
        if (i)
            *out++ = ' ';
        out = tk_trig_pitch_class_name(out, note);
    }
    *out = 0;
    TkBuild shape = !live && edit->build ? edit->shape : (TkBuild){.type = TK_BUILD_MAJ};
    unsigned chord = (unsigned)(tk_trig_chord_name(name, shape, root, &notes) - name);
    const char *edited = !live && page->dirty ? "*" : "";
    if (live_net) {
        dk_fw_text_draw_box(bitmap, font, 25, 46, 0, 0, 0, "S%02d", step);
        dk_fw_text_draw_box(bitmap, font, 69, 46, 1, 0, 0, "%s", name);
        dk_fw_text_draw_box(bitmap, font, 121, 46, 2, 0, 0, "PLAY");
        if (page->live.camera.from.dir)
            tk_prog_camera_draw(&page->live.camera, bitmap, font);
        else
            tk_trig_draw_octave(bitmap, 52, 27, false, page->live.keys, 0);
        if (net) {
            draw_net_controls(page, bitmap, font, 7);
            return;
        }
    } else if (input) {
        draw_heading(page, view, bitmap, font, step, name, chord, pitches,
                     (unsigned)(out - pitches));
        if (net) {
            if (diagram)
                tk_prog_triangle(page, bitmap, font);
            else if (full) {
                /* A suspension, a shell or a transposition has no triangle.
                 * Keep the destinations in place and show the actual notes. */
                tk_trig_draw_octave(bitmap, 13, 18, false, classes, 0);
                dk_fw_text_draw_box(bitmap, font, 34, 7, 1, 0, 0, "%s",
                                    page->alternate ? "TRANSPOSE" : "CHORD");
            }
            draw_net(page, view, bitmap, font, diagram);
            return;
        }
        draw_keys(page, bitmap, font, root, classes);
        if (full)
            return;
    } else if (full && !live) {
        /* The same A-D row as the builder. Reserve the line between the
         * parameter rows for the chord and the notes it will play. */
        draw_chord_controls(page, view, bitmap, font, 27);
        dk_fw_text_draw_box(bitmap, font, 24, 19, 0, 0, 0, "%s%s", name, edited);
        if (chord + page->dirty + (unsigned)(out - pitches) <= 18)
            dk_fw_text_draw_box(bitmap, font, 121, 19, 2, 0, 0, "%s", pitches);
    } else {
        /* The stock graphic rows of the top cells, 13 to 29, hold the keys and two lines. */
        tk_trig_draw_octave(bitmap, 25, 35, false, classes, 0);
        if (!notes.count)
            dk_fw_text_draw_box(bitmap, font, 97, 43, 1, 0, 0, "%s", "NO CHORD");
        else if (chord > 8) /* A long name keeps inside the page. */
            dk_fw_text_draw_box(bitmap, font, 121, 43, 2, 0, 0, "%s%s", name, edited);
        else
            dk_fw_text_draw_box(bitmap, font, 97, 43, 1, 0, 0, "%s%s", name, edited);
        dk_fw_text_draw_box(bitmap, font, 97, 35, 1, 0, 0, "STEP %d", step);
        draw_chord_controls(page, view, bitmap, font, 27);
    }
    static const char *const cells[] = {"MODE", "MEM", "REC", "FILL"};
    int row = live_net ? 7 : full && !live ? 9 : 13;
    for (unsigned i = 0; i < 4; ++i) {
        /* The stock cell, as on KEYS: its origin, its caption and its text graphic's rows. */
        int x = 24 + 26 * (int)i;
        dk_fw_text_draw_box(bitmap, font, x + 9, 0, 1, 0, 0, "%s", cells[i]);
        if (!i) {
            bool active = page->learning || page->recording;
            dk_fw_text_draw_box(bitmap, font, x + 9, row, 1, 0, 0, "%s",
                                !active && page->input == PROG_NET_READY ? "MAP" : "KEYS");
            if (active)
                dk_fw_draw_fill_rect(bitmap, 23, 0, 43, 6, -1);
        } else if (i == 1) {
            dk_fw_text_draw_box(bitmap, font, x + 9, row, 1, 0, 0, "M%d", (int)page->memory + 1);
        } else if (i == 3) {
            /* What FILL writes a trig at: each change, or also every bar or beat. */
            dk_fw_text_draw_box(bitmap, font, x + 9, row, 1, 0, 0, "%s",
                                page->fill == 16  ? "BAR"
                                : page->fill == 4 ? "BEAT"
                                                  : "CHNG");
        } else {
            bool on = page->recording;
            if (live_net || !view || !tk_trig_draw_switch(view, bitmap, 4 + i, x, 0, on))
                dk_fw_text_draw_box(bitmap, font, x + 9, row, 1, 0, 0, "%s", on ? "ON" : "OFF");
        }
    }
}
