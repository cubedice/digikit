#include "progression-draw.h"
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

/* The stock STEP light takes two short dark beats every 800 ms.
 * The cursor and RECORD use the same 1500 Hz clock. */
bool tk_prog_step_blink(void)
{
    extern uint32_t dkrt_blocks(void);
    uint32_t phase = dkrt_blocks() % 1200u;
    return phase < 750u || (phase >= 900u && phase < 1050u);
}

int tk_prog_led(const TkProgPage *page, uint32_t logical)
{
    uint8_t bank = tk_prog_view_display_step() / 16u;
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
    if (tk_prog_preview(page)) {
        uint8_t step = 16u * bank + index;
        if (step == playhead)
            return 0x71;
        for (unsigned i = 0; i < page->preview.count; ++i)
            if (step == page->preview.marks[i])
                return 0x11;
        return 0x01;
    }
    if (tk_prog_input(page)) {
        if (tk_prog_map_input(page) && index >= 12) {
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
    /* Show the result on the pad just tapped. The OLED underline is the
     * edit cursor in GRID. Only the moving playhead overrides a saved red trig. */
    if (step == playhead)
        return 0x71;
    uint8_t root;
    TkChordMemory voicing;
    bool saved = tk_trig_progression_read(step, true, &root, &voicing);
    if (page->step_record && step == page->step)
        return saved ? 0x21 : tk_prog_step_blink() ? 0x1a : 0x01;
    if (saved)
        return 0x11;
    return !page->grid_recording && playhead < 0 && step == page->step ? 0x71 : 0x01;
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

/* The bank of 16 steps. Changes are blocks, the edit cursor is below and
 * playback runs above. Leave an extra column between groups of four. */
static void draw_steps(const TkProgPage *page, uint8_t *bitmap, int x, int y, int pitch)
{
    int playing = page->preview.length ? page->preview.step : page->playhead;
    int bank = page->live.keys || page->recording || tk_prog_preview(page) ? playing : page->step;
    int first = bank & ~15;
    for (int i = 0; i < 16; ++i) {
        int step = first + i;
        int left = x + pitch * i + i / 4, right = left + pitch - 2;
        uint8_t root;
        TkChordMemory voicing;
        if (tk_trig_progression_read((uint8_t)step, true, &root, &voicing))
            dk_fw_draw_fill_rect(bitmap, left, y + 2, right, y + 4, 1);
        else
            dk_fw_draw_fill_rect(bitmap, (left + right) / 2, y + 3, (left + right) / 2, y + 3, 1);
        if (step == page->step)
            dk_fw_draw_fill_rect(bitmap, left, y, right, y, 1);
        if (step == playing)
            dk_fw_draw_fill_rect(bitmap, left, y + 6, right, y + 6, 1);
    }
}

/* The physical pad layout. Leave the piano and current bank visible
 * below both rows of pads, including when entering a new voicing. */
static void draw_keys(const TkProgPage *page, uint8_t *bitmap, uint8_t *font, uint8_t root,
                      uint16_t notes)
{
    unsigned base = tk_chord_view_root_base(page->track);
    uint8_t type = shown_type(page);
    for (unsigned i = 0; i < 16; ++i) {
        int x = 8 + 16 * (int)(i % 8u);
        int y = i < 8 ? 38 : 24;
        bool selected, underline;
        if (i >= 12) {
            modifier_label(bitmap, i - 12u, x, y);
            selected = !page->live.keys && page->chord.type == TK_BUILD_DIM + i - 12;
            underline = type == TK_BUILD_DIM + i - 12;
        } else {
            unsigned note = (base + i) % 12u;
            char pitch[4];
            *tk_trig_pitch_class_name(pitch, note) = 0;
            dk_fw_text_draw_box(bitmap, font, x, y - 2, 1, 0, 0, "%s", pitch);
            selected = notes && note == root;
            underline = notes & (1u << note);
        }
        dk_fw_draw_fill_rect(bitmap, x - 6, y + 5, x + 6, y + 5, 1);
        dk_fw_draw_fill_rect(bitmap, x - 6, y - 5, x + 6, y - 5, 1);
        dk_fw_draw_fill_rect(bitmap, x - 7, y - 4, x - 7, y + 4, 1);
        dk_fw_draw_fill_rect(bitmap, x + 7, y - 4, x + 7, y + 4, 1);
        if (selected)
            dk_fw_draw_fill_rect(bitmap, x - 6, y - 4, x + 6, y + 4, -1);
        if (underline) {
            int half = i >= 12 ? 5 : 3;
            dk_fw_draw_fill_rect(bitmap, x - half, y - 7, x + half, y - 7, 1);
        }
    }
    draw_steps(page, bitmap, 6, page->step_record ? 0 : 4, 4);
}

static void draw_list(const TkProgPage *page, uint8_t *bitmap, uint8_t *font)
{
    unsigned shown = 0;
    int playing = page->preview.length ? page->preview.step : page->playhead;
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
        if (playing >= 0 && step <= (unsigned)playing)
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

/* The editor has a value row above the captions. In a pad heading only
 * the focused value replaces its caption, leaving the pads in place. */
static void draw_chord_controls(const TkChordEdit *edit, uint8_t *bitmap, uint8_t *font,
                                uint8_t focus, bool heading)
{
    static const char *const captions[] = {"ROOT", "TYPE", "EXT", "INV"};
    char root[5];
    *tk_trig_pitch_class_name(root, edit->root) = 0;
    const char *const values[] = {
        root,
        edit->build ? tk_trig_chord_types[edit->shape.type] : "USER",
        edit->build ? tk_trig_chord_extensions[edit->shape.extension] : "",
    };
    for (unsigned i = 0; i < 4; ++i) {
        int x = heading ? 11 + 24 * (int)i : 33 + 26 * (int)i;
        int y = heading ? 47 : 36;
        bool enabled = edit->voicing.count && (i < 2 || edit->build);
        if (!heading)
            dk_fw_text_draw_box(bitmap, font, x, 27, 1, 0, 0, "%s", captions[i]);
        else if (focus != i + 1 || !enabled) {
            dk_fw_text_draw_box(bitmap, font, x, 47, 1, 0, 0, "%s", captions[i]);
            continue;
        }
        if (!enabled)
            dk_fw_text_draw_box(bitmap, font, x, y, 1, 0, 0, "-");
        else if (i == 3)
            tk_trig_draw_inversion(bitmap, font, x, y, edit->shape.inversion);
        else
            dk_fw_text_draw_box(bitmap, font, x, y, 1, 0, 0, "%s", values[i]);
        if (!heading && focus == i + 1)
            dk_fw_draw_fill_rect(bitmap, x - 11, y - 1, x + 11, y + 5, -1);
    }
}

/* KEYS and MAP share one heading. Keep the mode badge clear even with
 * accidentals on every note and a pending edit beside the chord name. */
static void draw_heading(const TkProgPage *page, uint8_t *bitmap, uint8_t *font, const char *name,
                         unsigned width, char *pitches, unsigned named)
{
    const char *mode = page->input == PROG_LEARN ? "KEYS" : page->alternate ? "FUNC" : "MAP";
    dk_fw_text_draw_box(bitmap, font, 112, 47, 1, 0, 0, "%s", mode);
    dk_fw_draw_fill_rect(bitmap, 99, 46, 125, 52, -1);
    if (page->focus) {
        draw_chord_controls(&page->chord, bitmap, font, page->focus, true);
        return;
    }
    bool dirty = page->dirty && !page->live.keys;
    int used = 3 + 5 * (int)(width + dirty);
    if (used + 5 * (int)named > 95)
        named = tk_trig_join_pitches(pitches);
    dk_fw_text_draw_box(bitmap, font, 1, 47, 0, 0, 0, "%s%s", name, dirty ? "*" : "");
    if (used + 5 * (int)named <= 95) {
        int half = 5 * (int)named / 2;
        int centre = tk_clamp(61, used + half, 95 - half);
        dk_fw_text_draw_box(bitmap, font, centre, 47, 1, 0, 0, "%s", pitches);
    }
}

static void draw_net(const TkProgPage *page, uint8_t *bitmap, uint8_t *font)
{
    dk_fw_draw_fill_rect(bitmap, 70, 2, 70, 42, 1);
    for (unsigned i = 0; i < 4; ++i) {
        char name[12];
        TkPatternChord next = tk_prog_target(page, i);
        net_name(name, &next);
        int y = page->step_record ? 37 - 9 * (int)i : 35 - 10 * (int)i;
        dk_fw_text_draw_box(bitmap, font, 81, y, 1, 0, 0, "%d", 13 + (int)i);
        dk_fw_text_draw_box(bitmap, font, 126, y, 2, 0, 0, "%s",
                            i == 3 && !page->alternate ? "HOME" : name);
        if (page->move == i + 1u)
            dk_fw_draw_fill_rect(bitmap, 75, y - 1, 87, y + 5, -1);
    }
}

static void draw_mode(const TkProgPage *page, uint8_t *bitmap, uint8_t *font)
{
    bool map = page->input != PROG_LEARN;
    if (tk_prog_input(page) && !tk_prog_preview(page)) {
        if (page->step_record)
            dk_fw_text_draw_box(bitmap, font, map ? 99 : 39, map ? 1 : 10, 1, 0, 0, "F LEN %d",
                                page->jump_length);
        return;
    }
    dk_fw_text_draw_box(bitmap, font, 33, 7, 1, 0, 0, "%s", map ? "MAP" : "KEYS");
    dk_fw_text_draw_box(bitmap, font, 33, 0, 1, 0, 0, "MODE");
    if (page->step_record) {
        dk_fw_text_draw_box(bitmap, font, 60, 7, 1, 0, 0, "%d", page->jump_length);
        dk_fw_text_draw_box(bitmap, font, 60, 0, 1, 0, 0, "LEN");
    } else if (page->grid_recording) {
        if (map) {
            dk_fw_text_draw_box(bitmap, font, 60, 5, 1, 0, 0, "GRID");
            dk_fw_draw_fill_rect(bitmap, 49, 3, 71, 11, -1);
            dk_fw_text_draw_box(bitmap, font, 99, 8, 1, 0, 0, "TAP");
            dk_fw_text_draw_box(bitmap, font, 99, 1, 1, 0, 0, "SET/CLEAR");
        } else {
            dk_fw_text_draw_box(bitmap, font, 54, 9, 1, 0, 0, "GRID");
            dk_fw_draw_fill_rect(bitmap, 44, 8, 64, 14, -1);
            dk_fw_text_draw_box(bitmap, font, 74, 9, 1, 0, 0, "TAP");
            dk_fw_text_draw_box(bitmap, font, 63, 1, 1, 0, 0, "SET/CLR");
        }
    }
}

/* Audition includes the draft. Local PLAY follows only saved changes. */
static void draw_preview(const TkProgPage *page, uint8_t *bitmap, uint8_t *font)
{
    int step = page->preview.step, length = page->preview.length;
    bool net = page->input != PROG_LEARN && page->preview.started;
    const char *status = page->playing ? "PLAY" : "A STOP";
    if (!net) {
        dk_fw_text_draw_box(bitmap, font, 25, 46, 0, 0, 0, "S%02d/%02d", step + 1, length);
        dk_fw_text_draw_box(bitmap, font, 121, 46, 2, 0, 0, "%s", status);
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

    bool edited =
        !page->playing && page->dirty && page->chord.voicing.count && change == page->step;
    TkPatternChord chord = {.root = page->chord.root, .voicing = page->chord.voicing};
    if (change < 0 || (!edited && !tk_trig_progression_read((uint8_t)change, true, &chord.root,
                                                            &chord.voicing))) {
        tk_trig_draw_octave(bitmap, 52, 27, false, 0, 0);
        dk_fw_text_draw_box(bitmap, font, 73, 18, 1, 0, 0, "REST");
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
        if (page->playing || width + edited <= 8)
            dk_fw_text_draw_box(bitmap, font, 121, 46, 2, 0, 0, "%s", status);
        else {
            dk_fw_text_draw_box(bitmap, font, 112, 46, 2, 0, 0, "A");
            dk_fw_draw_fill_rect(bitmap, 116, 46, 120, 50, 1);
        }
        tk_prog_camera_draw(&page->preview.camera, bitmap, font, tk_pattern_chord_classes(&chord));
        return;
    }
    tk_trig_draw_octave(bitmap, 52, 27, false, tk_pattern_chord_classes(&chord), 0);
    dk_fw_text_draw_box(bitmap, font, 73, 18, 1, 0, 0, "%s%s", name, edited ? "*" : "");
}

void tk_prog_draw(const TkProgPage *page, uint8_t *bitmap, uint8_t *font)
{
    bool preview = tk_prog_preview(page);
    bool loop_keys = preview && page->playing && page->input == PROG_LEARN;
    bool live = page->live.keys || loop_keys;
    int position = page->preview.length ? page->preview.step : live ? page->playhead : page->step;
    int step = 1 + position;
    bool input = !preview && tk_prog_input(page);
    const char *title = page->recording                  ? "REC"
                        : page->step_record == PROG_STEP ? "STEP REC"
                        : page->step_record == PROG_JUMP ? "JUMP REC"
                        : page->playing                  ? "PLAY"
                                                         : "CHORDS";
    dk_fw_text_draw_box(bitmap, font, 40, 57, 1, 0, 0, "%s", title);
    dk_fw_text_draw_box(bitmap, font, 85, 57, 1, 0, 0, "STEP %d", step);
    if (!input || page->list) {
        dk_fw_text_draw_box(bitmap, font, 10, 31, 1, 0, 0, "PAGE");
        dk_fw_text_draw_box(bitmap, font, 10, 21, 1, 0, 0, "%d/%d",
                            1 + tk_prog_view_display_step() / 16, tk_prog_view_pages());
    }
    if (preview && !loop_keys) {
        draw_preview(page, bitmap, font);
        return;
    }
    if (page->list && !preview) {
        const char *hint = "FUNC+A PLAY";
        if (page->recording)
            hint = "CHANGES";
        else if (page->grid_recording)
            hint = "GRID SET/CLEAR";
        if (page->step_record)
            dk_fw_text_draw_box(bitmap, font, 25, 46, 0, 0, 0, "%s F LEN %d",
                                page->step_record == PROG_JUMP ? "JUMP" : "STEP",
                                page->jump_length);
        else
            dk_fw_text_draw_box(bitmap, font, 25, 46, 0, 0, 0, "%s", hint);
        dk_fw_text_draw_box(bitmap, font, 121, 46, 2, 0, 0, "S%02d", page->step + 1);
        draw_list(page, bitmap, font);
        return;
    }
    const TkChordEdit *edit = &page->chord;
    bool net = tk_prog_map_input(page);
    bool live_net = live && page->input != PROG_LEARN;
    bool map_step = !input && page->input != PROG_LEARN;
    /* Local PLAY uses the same octave and step strip as the stopped editor.
     * A rest at the head of the loop must never display the draft. */
    TkPatternChord playing = {0};
    if (loop_keys)
        tk_trig_progression_read(page->preview.step, false, &playing.root, &playing.voicing);
    const TkPatternChord *current = loop_keys ? &playing : &page->live.chord;
    uint8_t root = live ? current->root : edit->root;
    TkRecipe notes = tk_memory_recipe(live ? &current->voicing : &edit->voicing);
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
    /* Neither the pads nor an encoder gesture moves the KEYS piano. */
    if (page->input == PROG_LEARN)
        tk_trig_draw_octave(bitmap, 82, 1, false, classes, 0);
    if (live_net) {
        dk_fw_text_draw_box(bitmap, font, 25, 46, 0, 0, 0, "S%02d", step);
        dk_fw_text_draw_box(bitmap, font, 69, 46, 1, 0, 0, "%s", name);
        dk_fw_text_draw_box(bitmap, font, 121, 46, 2, 0, 0, "PLAY");
        tk_prog_camera_draw(&page->live.camera, bitmap, font, page->live.keys);
    } else if (input || map_step) {
        draw_heading(page, bitmap, font, name, chord, pitches, (unsigned)(out - pitches));
        if (net) {
            tk_prog_map(page, bitmap, font, classes);
            draw_net(page, bitmap, font);
        } else if (map_step) {
            /* E selects MAP before it takes the pads. A step or knob gesture
             * shows the draft in the same pane as the moving playback map. */
            TkNetCamera camera = {.from = tk_net_triangle(root, &edit->voicing)};
            tk_prog_camera_draw(&camera, bitmap, font, classes);
        } else {
            draw_keys(page, bitmap, font, root, classes);
        }
    } else {
        bool dirty = !live && page->dirty;
        const char *label = notes.count ? name : loop_keys ? "REST" : "NO CHORD";
        dk_fw_text_draw_box(bitmap, font, 23, 46, 0, 0, 0, "%s%s", label, dirty ? "*" : "");
        if (chord + dirty + (unsigned)(out - pitches) > 20)
            tk_trig_join_pitches(pitches);
        dk_fw_text_draw_box(bitmap, font, 126, 46, 2, 0, 0, "%s", pitches);

        /* Recognise the sounding voicing without changing the editable draft. */
        TkChordEdit sounding = {0};
        if (live && notes.count)
            tk_chord_edit_take(&sounding, root, &current->voicing);
        draw_chord_controls(live ? &sounding : edit, bitmap, font, live ? 0 : page->focus, false);
        draw_steps(page, bitmap, 24, 18, 6);
    }
    draw_mode(page, bitmap, font);
}
