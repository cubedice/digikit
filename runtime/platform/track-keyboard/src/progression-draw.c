#include "progression-draw.h"
#include "pattern-page.h"
#include "progression-view.h"
#include "tonnetz.h"
#include "track-memory.h"
#include "track-service.h"
#include "trig-view.h"

#include "dk_fw_draw.h"
#include "dk_fw_text.h"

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
            return tk_chord_edit_shown_type(&page->chord) == TK_BUILD_DIM + index - 12u ? 0x71
                                                                                        : 0x72;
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

/* What the keys give while LEARN or REC takes notes, drawn where the keys are
 * on the panel: two rows of eight, TRIG 1–8 above TRIG 9–16, twelve pixels a
 * key. A key that is lit has a bar with its name above it; any other key is a
 * dot. On TRIG 1–12 the name is the chord of the scale degree with a KEY, or
 * the note without one, and the root of the chord in hand is inverted. On
 * TRIG 13–16 it is the type in use, inverted while it is latched, as the chord
 * builder shows its type. */
static void draw_keys(const TkProgPage *page, uint8_t *bitmap, uint8_t *font)
{
    const TkChordEdit *chord = &page->chord;
    uint8_t key = chord->key;
    uint8_t type = tk_chord_edit_shown_type(chord);
    unsigned base = tk_chord_view_root_base(page->track);
    uint16_t scale = tk_build_scale(key) | page->live.keys;
    for (unsigned i = 0; i < 16; ++i) {
        int x = 31 + 12 * (int)(i % 8u), y = i < 8 ? 36 : 25;
        unsigned note = (base + i) % 12u;
        if (i < 12 ? !(scale & (1u << note)) : type != TK_BUILD_DIM + i - 12u) {
            dk_fw_draw_fill_rect(bitmap, x - 1, y + 1, x + 1, y + 1, 1);
            continue;
        }
        dk_fw_draw_fill_rect(bitmap, x - 4, y, x + 4, y + 1, 1);
        char name[5], *out = name;
        bool chosen = chord->type;
        if (i >= 12) {
            out = (char *)memcpy(name, tk_trig_chord_types[type], 3) + 3;
            x += 2; /* Clear of a wide name on TRIG 12. */
        } else {
            char *plain = out = tk_trig_pitch_class_name(name, note);
            if (key && !page->live.keys) {
                TkRecipe notes = tk_build_chord((TkBuild){.type = TK_BUILD_AUTO, .key = key},
                                                (uint8_t)(60u + note), TK_BUILD_NOTES);
                uint16_t classes = tk_recipe_classes(&notes);
                if ((classes & 0x48u) == 0x48u)
                    *out++ = 'o';
                else if (classes & 0x8u)
                    *out++ = 'm';
                else if (classes & 0x100u)
                    *out++ = '+';
            }
            /* A minor or diminished degree can have a major one on the next key: keep a gap. */
            x -= out != plain;
            chosen = page->live.keys ? (page->live.keys & (1u << note)) != 0
                                     : chord->build && chord->voicing.count && chord->root == note;
        }
        *out = 0;
        /* Centred on the key, but kept inside the page at its edges. */
        int half = 5 * (int)(out - name) / 2 + 1;
        x = tk_clamp(x, 23 + half, 121 - half);
        dk_fw_text_draw_box(bitmap, font, x, y + 3, 1, 0, 0, "%s", name);
        if (chosen)
            dk_fw_draw_fill_rect(bitmap, x - half, y + 3, x + half, y + 9, -1);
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
    /* A caption shows its value while its encoder turns or the page's key is held, as
     * a stock knob's does. EXT and VOIC have none on a chord that no TYPE gives. */
    static const char *const captions[] = {"ROOT", "TYPE", "EXT", "VOIC"};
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
        bool focus = view && page->input != PROG_NET ? tk_trig_focus_active(view + FOCUS_TRACKER, i)
                                                     : page->focus == i + 1;
        bool value = (held || focus) && (i < 2 || edit->build);
        if (!value)
            dk_fw_text_draw_box(bitmap, font, x, y, 1, 0, 0, "%s", captions[i]);
        else if (i == 3)
            tk_trig_draw_inversion(bitmap, font, x, y, edit->shape.inversion);
        else
            dk_fw_text_draw_box(bitmap, font, x, y, 1, 0, 0, "%s", values[i]);
    }
}

static void draw_net_controls(const TkProgPage *page, uint8_t *bitmap, uint8_t *font, int row);

/* On the map, A–D temporarily use the heading. The four destinations
 * stay visible on both layouts while the controls show values. */
static void draw_net(const TkProgPage *page, uint8_t *view, uint8_t *bitmap, uint8_t *font,
                     char name[12], unsigned chord, char *pitches, unsigned named, bool diagram)
{
    int step = page->step + 1;
    unsigned used = 4u + (step > 99) + chord + page->dirty;
    bool controls = diagram && (page->focus || (view && view[SHOW_VALUES]));
    int heading = diagram ? 47 : 46;
    if (diagram) {
        /* PTN has a free column above PAGE. On TRIG the stock track
         * badge owns that column, so the step starts beside it. */
        bool pattern = page->page == TK_PATTERN_PAGE;
        if (pattern || !controls)
            dk_fw_text_draw_box(bitmap, font, pattern ? 10 : 23, heading, pattern, 0, 0, "S%02d",
                                step);
        if (!controls) {
            /* Centre over the triangle unless a long name would hit the step. */
            int x = 52;
            int first = 23 + (step > 99 ? 20 : 15) + 3;
            int half = (int)(chord + page->dirty) * 5 / 2;
            if (!pattern && x - half < first)
                x = first + half;
            dk_fw_text_draw_box(bitmap, font, x, heading, 1, 0, 0, "%s%s", name,
                                page->dirty ? "*" : "");
        }
    } else {
        dk_fw_text_draw_box(bitmap, font, 25, heading, 0, 0, 0, "S%02d %s%s", step, name,
                            page->dirty ? "*" : "");
    }
    /* Tighten the note spacing before dropping pitches for a long chord. */
    if (used + named > 18u) {
        char *out = pitches;
        for (const char *s = pitches; *s; ++s)
            if (*s != ' ')
                *out++ = *s;
        *out = 0;
        named = (unsigned)(out - pitches);
    }
    if (!diagram && used + named <= 18u)
        dk_fw_text_draw_box(bitmap, font, 121, heading, 2, 0, 0, "%s", pitches);
    if (!diagram || controls)
        draw_chord_controls(page, view, bitmap, font, diagram ? heading : 37);

    for (unsigned i = 0; i < 4; ++i) {
        TkPatternChord next = tk_prog_target(page, i);
        net_name(name, &next);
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
    dk_fw_text_draw_box(bitmap, font, 33, row, 1, 0, 0, "%s", page->alternate ? "FUNC" : "NET");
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

/* CHORDS as a stock page: two rows of four cells, each caption under its cell. The top
 * row, encoders A to D, is the chord in hand: its notes on an octave of keys, then its name
 * and its step. The bottom row, E to H, has the stock switch and text cells. The list, and
 * the map of the keys while LEARN or REC takes notes, take the top row: the notes are then
 * named on a line with the step and the chord. */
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
    bool live = page->live.keys != 0;
    int step = 1 + (live ? page->playhead : page->step);
    bool map = tk_prog_input(page);
    bool net = map && page->input == PROG_NET;
    bool live_net = live && page->input != PROG_LEARN;
    bool diagram = live_net || (net && tk_prog_has_triangle(page));
    uint8_t root = live ? page->live.chord.root : edit->root;
    TkRecipe notes = tk_memory_recipe(live ? &page->live.chord.voicing : &edit->voicing);
    uint16_t classes = 0;
    char name[12] = {0}, pitches[24], *out = pitches;
    /* The triangle labels its own pitches, including during a fold. */
    for (uint8_t i = 0; !diagram && i < notes.count; ++i) {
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
    } else if (net) {
        if (diagram)
            tk_prog_triangle(page, bitmap, font);
        draw_net(page, view, bitmap, font, name, chord, pitches, (unsigned)(out - pitches),
                 diagram);
        return;
    } else if (map) {
        /* One line of at most 18 characters, five pixels each, with a gap: the notes, then
         * the step and the chord. Beside a long chord the step goes first, then the notes. */
        unsigned named = (unsigned)(out - pitches), place = 2u + (step > 9) + (step > 99);
        chord += !live && page->dirty;
        bool both = named + chord <= 18u;
        if (both || !notes.count)
            dk_fw_text_draw_box(bitmap, font, 25, 46, 0, 0, 0, "%s", pitches);
        if (!notes.count)
            dk_fw_text_draw_box(bitmap, font, 121, 46, 2, 0, 0, "S%d", step);
        else if (both && named + place + chord > 18u)
            dk_fw_text_draw_box(bitmap, font, 121, 46, 2, 0, 0, "%s%s", name, edited);
        else
            dk_fw_text_draw_box(bitmap, font, 121, 46, 2, 0, 0, "S%d %s%s", step, name, edited);
        /* The steps are on the TRIG keys' lights, so the screen does not repeat them. */
        draw_keys(page, bitmap, font);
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
    int row = live_net ? 7 : 13;
    for (unsigned i = 0; i < 4; ++i) {
        /* The stock cell, as on KEYS: its origin, its caption and its text graphic's rows. */
        int x = 24 + 26 * (int)i;
        dk_fw_text_draw_box(bitmap, font, x + 9, 0, 1, 0, 0, "%s", cells[i]);
        if (!i) {
            bool active = page->learning || page->recording;
            dk_fw_text_draw_box(bitmap, font, x + 9, row, 1, 0, 0, "%s",
                                !active && page->input == PROG_NET_READY ? "NET" : "LEARN");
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
