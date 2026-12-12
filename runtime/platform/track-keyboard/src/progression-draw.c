#include "progression-draw.h"
#include "progression-view.h"
#include "tonnetz.h"
#include "track-memory.h"
#include "track-service.h"
#include "trig-view.h"

#include "dk_fw_draw.h"
#include "dk_fw_text.h"

int tk_prog_led(const TkProgPage *page, uint32_t logical)
{
    uint8_t bank = page->step / 16u;
    /* Read with each frame of lights, so that the step light moves with the sequencer's own. */
    int now = tk_trig_progression_now();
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
    if (page->review)
        return 0x01;
    if (tk_prog_input(page)) {
        if (page->input == PROG_NET && index >= 12) {
            /* Steady, full-bright pads. HOME stays green and a recent move
             * gets its own flash, mirrored on the OLED. */
            if (page->move == index - 11u)
                return 0x41;
            if (index == 15)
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
        return tk_build_scale(page->chord.key) & (1u << note) ? 0x41 : 0x01;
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
        bool chosen = chord->type;
        if (i >= 12) {
            out = (char *)memcpy(name, tk_trig_chord_types[type], 3) + 3;
            x += 2; /* Clear of a wide name on TRIG 12. */
        } else {
            char *plain = out = tk_trig_pitch_class_name(name, note);
            if (key) {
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
            chosen = chord->build && chord->voicing.count && chord->root == note;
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
 * and C#M7. The full name is shown after a move. */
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

/* A three-digit step and the longest compact name need 45 pixels. Two
 * columns of four on each of two pages accommodate all 16 changes. */
static void draw_review(const TkProgPage *page, uint8_t *bitmap, uint8_t *font)
{
    dk_fw_text_draw_box(bitmap, font, 25, 46, 0, 0, 0, "KEEP %d  %d/%d", page->review,
                        page->review_page + 1, page->review > 8 ? 2 : 1);
    dk_fw_text_draw_box(bitmap, font, 121, 46, 2, 0, 0, "%s", page->playhead >= 0 ? "STOP" : "YES");
    unsigned start = page->review_page * 8u;
    for (unsigned i = 0; i < 8 && start + i < page->review; ++i) {
        TkPatternChord chord = {.step = (uint8_t)(start + i)};
        if (!tk_trig_net(TK_NET_ROW, &chord))
            break;
        char name[12];
        net_name(name, &chord);
        dk_fw_text_draw_box(bitmap, font, i < 4 ? 25 : 75, 34 - 10 * (int)(i % 4), 0, 0, 0, "%d %s",
                            chord.step + 1, name);
    }
}

static void draw_net(const TkProgPage *page, uint8_t *bitmap, uint8_t *font, char name[12],
                     const char *pitches)
{
    static const char *const labels[] = {"13 P", "14 L", "15 R", "16 H"};
    static const char *const moves[] = {"P", "L", "R", "H", "K"};
    if (page->move) {
        dk_fw_text_draw_box(bitmap, font, 25, 46, 0, 0, 0, "%s %s", moves[page->move - 1], name);
        dk_fw_text_draw_box(bitmap, font, 121, 46, 2, 0, 0, "%s", pitches);
    } else {
        TkPatternChord live;
        int offset = page->net.source && !page->recording && !page->dirty && page->playhead >= 0
                         ? tk_trig_net(TK_NET_CURRENT, &live)
                         : 99;
        int step = page->step;
        if (offset != 99) {
            tk_prog_chord_name(name, &live);
            step = page->playhead;
        }
        dk_fw_text_draw_box(bitmap, font, 25, 46, 0, 0, 0, "S%d %s%s", step + 1, name,
                            page->dirty ? "*" : "");
        if (offset != 99)
            dk_fw_text_draw_box(bitmap, font, 121, 46, 2, 0, 0, "%+d", offset);
    }
    for (unsigned i = 0; i < 4; ++i) {
        TkPatternChord next = tk_prog_target(page, i);
        int x = 33 + 26 * (int)i;
        net_name(name, &next);
        /* Four five-character names use the whole 100 px from 23 through 122. */
        dk_fw_text_draw_box(bitmap, font, 35 + 25 * (int)i, 36, 1, 0, 0, "%s", name);
        dk_fw_text_draw_box(bitmap, font, x, 27, 1, 0, 0, "%s", labels[i]);
        if (page->move == i + 1u)
            dk_fw_draw_fill_rect(bitmap, x - 10, 26, x + 10, 33, -1);
    }
}

static void draw_net_settings(const TkProgPage *page, uint8_t *bitmap, uint8_t *font)
{
    static const char *const captions[] = {"PATH", "SRC", "GRID", "KEEP"};
    static const char *const path[] = {"5TH", "MAJ3", "MIN3"};
    for (unsigned i = 0; i < 4; ++i)
        dk_fw_text_draw_box(bitmap, font, 33 + 26 * (int)i, 0, 1, 0, 0, "%s", captions[i]);
    dk_fw_text_draw_box(bitmap, font, 33, 13, 1, 0, 0, "%s", path[page->net.path]);
    dk_fw_text_draw_box(bitmap, font, 59, 13, 1, 0, 0, page->net.source ? "T%02d" : "OFF",
                        page->net.source);
    dk_fw_text_draw_box(bitmap, font, 85, 13, 1, 0, 0, "%d", page->net.grid);
    if (page->recording)
        dk_fw_draw_fill_rect(bitmap, 75, 14, 77, 16, 1);
    dk_fw_text_draw_box(bitmap, font, 111, 13, 1, 0, 0, "TAKE");
}

/* CHORDS as a stock page: two rows of four cells, each caption under its cell. The top
 * row, encoders A to D, is the chord in hand: its notes on an octave of keys, then its name
 * and its step. The bottom row, E to H, has the stock switch and text cells. The list, and
 * the map of the keys while LEARN or REC takes notes, take the top row: the notes are then
 * named on a line with the step and the chord. */
void tk_prog_draw(const TkProgPage *page, uint8_t *view, uint8_t *bitmap, uint8_t *font)
{
    if (page->review) {
        draw_review(page, bitmap, font);
        return;
    }
    const TkChordEdit *edit = &page->chord;
    int step = page->step + 1;
    bool map = tk_prog_input(page) && !page->list;
    TkRecipe notes = tk_memory_recipe(&edit->voicing);
    uint16_t classes = 0;
    char name[12] = {0}, pitches[24], *out = pitches;
    for (uint8_t i = 0; i < notes.count; ++i) {
        /* Note names without an octave: the track that plays the chord gives it. */
        unsigned note = (unsigned)(edit->root + notes.notes[i].interval + 132) % 12u;
        classes |= (uint16_t)(1u << note);
        if (i)
            *out++ = ' ';
        out = tk_trig_pitch_class_name(out, note);
    }
    *out = 0;
    TkBuild shape = edit->build ? edit->shape : (TkBuild){.type = TK_BUILD_MAJ};
    unsigned chord = (unsigned)(tk_trig_chord_name(name, shape, edit->root, &notes) - name);
    const char *edited = page->dirty ? "*" : "";
    if (page->input == PROG_NET && map) {
        draw_net_settings(page, bitmap, font);
        /* A CHRD turn on KEYS can still be lit when NET opens. Only an edit
         * made in NET should cover its neighbours with the parameter view. */
        bool values = view ? view[SHOW_VALUES] ||
                                 (page->net_focus &&
                                  tk_trig_focus_active(view + FOCUS_TRACKER, page->net_focus - 1u))
                           : page->net_focus && page->focus == page->net_focus;
        if (!values) {
            /* When a long move label shares the header, spell the notes
             * together so even four sharps fit in the remaining pixels. */
            if (page->move && chord + (unsigned)(out - pitches) > 16u) {
                out = pitches;
                for (const char *s = pitches; *s; ++s)
                    if (*s != ' ')
                        *out++ = *s;
                *out = 0;
            }
            draw_net(page, bitmap, font, name, pitches);
            return;
        }
        map = false;
    }
    if (map || page->list) {
        /* One line of at most 18 characters, five pixels each, with a gap: the notes, then
         * the step and the chord. Beside a long chord the step goes first, then the notes. */
        unsigned named = (unsigned)(out - pitches), place = 2u + (step > 9) + (step > 99);
        chord += page->dirty;
        bool both = named + chord <= 18u;
        if (both || !notes.count)
            dk_fw_text_draw_box(bitmap, font, 25, 46, 0, 0, 0, "%s", pitches);
        if (!notes.count)
            dk_fw_text_draw_box(bitmap, font, 121, 46, 2, 0, 0, "S%d", step);
        else if (both && named + place + chord > 18u)
            dk_fw_text_draw_box(bitmap, font, 121, 46, 2, 0, 0, "%s%s", name, edited);
        else
            dk_fw_text_draw_box(bitmap, font, 121, 46, 2, 0, 0, "S%d %s%s", step, name, edited);
        if (page->list) {
            draw_list(page, bitmap, font);
            return;
        }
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
            bool focus =
                view ? held || tk_trig_focus_active(view + FOCUS_TRACKER, i) : page->focus == i + 1;
            bool value = focus && (i < 2 || edit->build);
            if (!value)
                dk_fw_text_draw_box(bitmap, font, x, 27, 1, 0, 0, "%s", captions[i]);
            else if (i == 3)
                tk_trig_draw_inversion(bitmap, font, x, 27, edit->shape.inversion);
            else
                dk_fw_text_draw_box(bitmap, font, x, 27, 1, 0, 0, "%s", values[i]);
        }
    }
    if (page->input == PROG_NET)
        return;
    static const char *const cells[] = {"PADS", "MEM", "REC", "FILL"};
    if (page->net.source)
        dk_fw_text_draw_box(bitmap, font, 59, 20, 1, 0, 0, "NET");
    for (unsigned i = 0; i < 4; ++i) {
        /* The stock cell, as on KEYS: its origin, its caption and its text graphic's rows. */
        int x = 24 + 26 * (int)i;
        dk_fw_text_draw_box(bitmap, font, x + 9, 0, 1, 0, 0, "%s", cells[i]);
        if (!i) {
            bool active = page->learning || page->recording;
            dk_fw_text_draw_box(bitmap, font, x + 9, 13, 1, 0, 0, "%s",
                                !active && page->input == PROG_NET_READY ? "NET" : "LEARN");
            if (active)
                dk_fw_draw_fill_rect(bitmap, 23, 0, 43, 6, -1);
        } else if (i == 1) {
            dk_fw_text_draw_box(bitmap, font, x + 9, 13, 1, 0, 0, "M%d", (int)page->memory + 1);
        } else if (i == 3) {
            /* What FILL writes a trig at: each change, or also every bar or beat. */
            dk_fw_text_draw_box(bitmap, font, x + 9, 13, 1, 0, 0, "%s",
                                page->fill == 16  ? "BAR"
                                : page->fill == 4 ? "BEAT"
                                                  : "CHNG");
        } else {
            bool on = page->recording;
            if (!view || !tk_trig_draw_switch(view, bitmap, 4 + i, x, 0, on))
                dk_fw_text_draw_box(bitmap, font, x + 9, 13, 1, 0, 0, "%s", on ? "ON" : "OFF");
        }
    }
}
