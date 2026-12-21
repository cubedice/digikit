#include "track-step-keys.h"
#include "track-memory.h"
#include "track-pattern-fw.h"
#include "trig-view.h"
#include <dk/platform/ui.h>

extern uint32_t pp_transport_running(void);
extern char *tk_trig_decimal(char *out, unsigned value);

enum {
    OCTAVE = 12,
    LAST_OCTAVE = 127 / OCTAVE,
    WHITE_KEYS = 7,
    KEY_WIDTH = 8,
    PIANO_X = 8,
    PIANO_TOP = 22,
    PIANO_BOTTOM = 39,
    NUDGE_TICKS = TK_TICKS_PER_QUARTER / 16u
};

enum Field { FIELD_PITCH, FIELD_VELOCITY, FIELD_TIMING };

static dk_ui *ui;
static void play_pitch(uint8_t pitch, uint8_t velocity);
static struct {
    dk_ui_view *view;
    TkNotesDraft draft;
    TkSeed original, edited;
    uint16_t pads_down;
    uint8_t root, root_velocity, octave, section, selection;
    uint8_t link_from, link_to;
    enum Field field;
    bool play, recorded, timeline, dirty, closing, details, grid;
} editor;

void tk_step_keys_init(dk_module_ctx *ctx)
{
    /* Core UI drops the old owner's view without calling its close callback. */
    memset(&editor, 0, sizeof editor);
    ui = NULL;
    dk_ui_open(ctx, &ui);
}

static unsigned pitch_count(void)
{
    if (editor.play)
        return editor.edited.count;
    return editor.section
               ? tk_voicing_count(editor.edited.revoice.changes[editor.section - 1u].voicing)
               : editor.draft.recipe.count;
}

static int pitch_at(unsigned index)
{
    if (editor.play)
        return editor.edited.notes[index].pitch;
    if (editor.section)
        return tk_voicing_pitch(editor.edited.revoice.changes[editor.section - 1u].voicing, index);
    return editor.root + editor.draft.recipe.notes[index].interval;
}

static unsigned velocity_at(unsigned index)
{
    if (editor.play)
        return editor.edited.notes[index].velocity;
    if (!editor.section && editor.draft.recipe.notes[index].velocity)
        return editor.draft.recipe.notes[index].velocity;
    return editor.root_velocity;
}

static void focus_voicing(void)
{
    unsigned count = pitch_count();
    int lowest = count ? pitch_at(0) : editor.root;
    for (unsigned i = 1; i < count; ++i) {
        int pitch = pitch_at(i);
        if (pitch < lowest)
            lowest = pitch;
    }
    editor.octave = (uint8_t)(lowest / OCTAVE);
}

static uint32_t pitch_marks(unsigned first, unsigned span)
{
    uint32_t marks = 0;
    unsigned count = pitch_count();
    for (unsigned i = 0; i < count; ++i) {
        unsigned offset = (unsigned)pitch_at(i) - first;
        if (offset < span)
            marks |= 1u << offset;
    }
    return marks;
}

static bool toggle_play(uint8_t pitch, uint8_t velocity)
{
    TkSeed *seed = &editor.edited;
    for (uint8_t i = 0; i < seed->count; ++i) {
        if (seed->notes[i].pitch != pitch)
            continue;
        /* Native NOTE stays the anchor. Preserve the next note's delay. */
        if (i == 0 && seed->count > 1 && seed->notes[1].delay_us) {
            dk_ui_toast(ui, "MOVE IN B MORE");
            return false;
        }
        --seed->count;
        for (; i < seed->count; ++i)
            seed->notes[i] = seed->notes[i + 1u];
        return true;
    }
    if (seed->count == TK_NOTES) {
        dk_ui_toast(ui, "NOTES FULL");
        return false;
    }
    unsigned insert = seed->count++;
    while (insert && seed->notes[insert - 1u].delay_us) {
        seed->notes[insert] = seed->notes[insert - 1u];
        --insert;
    }
    seed->notes[insert] = (TkSeedNote){.pitch = pitch, .velocity = velocity};
    return true;
}

static bool toggle_opening(uint8_t pitch, uint8_t velocity)
{
    TkRecipe *recipe = &editor.draft.recipe;
    int8_t interval = (int8_t)((int)pitch - editor.root);
    for (unsigned i = 0; i < recipe->count; ++i) {
        if (recipe->notes[i].interval != interval)
            continue;
        --recipe->count;
        for (unsigned j = i; j < recipe->count; ++j)
            recipe->notes[j] = recipe->notes[j + 1u];
        return true;
    }
    if (recipe->count == TK_NOTES)
        return false;
    recipe->notes[recipe->count++] = (TkRecipeNote){interval, velocity};
    return true;
}

static bool toggle_change(uint8_t pitch)
{
    TkVoicingChange *change = &editor.edited.revoice.changes[editor.section - 1u];
    unsigned count = tk_voicing_count(change->voicing), index = 0;
    uint8_t pitches[TK_BUILD_NOTES];
    for (unsigned i = 0; i < count; ++i)
        pitches[i] = tk_voicing_pitch(change->voicing, i);
    while (index < count && pitches[index] < pitch)
        ++index;
    if (index < count && pitches[index] == pitch) {
        --count;
        for (unsigned i = index; i < count; ++i)
            pitches[i] = pitches[i + 1u];
    } else {
        if (count == TK_BUILD_NOTES)
            return false;
        for (unsigned i = count; i > index; --i)
            pitches[i] = pitches[i - 1u];
        pitches[index] = pitch;
        ++count;
    }
    uint32_t voicing = count << 28;
    for (unsigned i = 0; i < count; ++i)
        voicing |= (uint32_t)pitches[i] << (7u * i);
    change->voicing = voicing;
    return true;
}

static void toggle_pitch(uint8_t pitch, uint8_t velocity)
{
    unsigned before = pitch_count();
    bool changed = editor.play      ? toggle_play(pitch, velocity)
                   : editor.section ? toggle_change(pitch)
                                    : toggle_opening(pitch, velocity);
    if (changed) {
        editor.dirty = true;
        unsigned count = pitch_count();
        if (count > before) {
            /* PLAY can insert before delayed notes and changes sort by pitch. */
            for (unsigned i = 0; i < count; ++i)
                if (pitch_at(i) == pitch) {
                    editor.selection = (uint8_t)i;
                    break;
                }
        } else if (editor.selection >= count)
            editor.selection = count ? (uint8_t)(count - 1u) : 0;
    } else if (!editor.play) {
        dk_ui_toast(ui, editor.section ? "4 PITCHES MAX" : "NOTES FULL");
    }
}

bool tk_step_keys_active(uint8_t track)
{
    return editor.view && !editor.closing && editor.draft.track == track;
}

bool tk_step_keys_note(uint8_t track, uint8_t pitch, uint8_t velocity)
{
    if (!tk_step_keys_active(track))
        return false;
    if (pitch <= 127 && velocity && velocity <= 127) {
        editor.octave = pitch / OCTAVE;
        play_pitch(pitch, velocity);
    }
    return true;
}

int tk_step_keys_led(uint32_t index)
{
    if (!editor.view || editor.closing || index >= 16u)
        return -1;
    unsigned first = editor.octave * OCTAVE;
    if (index >= OCTAVE || first + index > 127u)
        return 0;
    return pitch_marks(first, OCTAVE) & (1u << index) ? 0x41 : 0x01;
}

static void draw_octave(const dk_canvas *canvas, int x, unsigned first, uint16_t notes)
{
    static const uint8_t white[] = {0, 2, 4, 5, 7, 9, 11};
    static const uint8_t black[] = {1, 3, 6, 8, 10};
    static const uint8_t gap[] = {0, 1, 3, 4, 5};
    for (unsigned i = 0; i < WHITE_KEYS; ++i) {
        int left = x + KEY_WIDTH * (int)i;
        if (first + white[i] > 127u)
            break;
        canvas->fill_rect(canvas, left, PIANO_TOP, left + KEY_WIDTH - 2, PIANO_BOTTOM, 1);
        if (notes & (1u << white[i]))
            canvas->fill_rect(canvas, left + 2, PIANO_BOTTOM - 6, left + 4, PIANO_BOTTOM - 2, 0);
    }
    for (unsigned i = 0; i < sizeof black; ++i) {
        int left = x + KEY_WIDTH * (int)(gap[i] + 1u) - 3;
        if (first + black[i] > 127u)
            break;
        canvas->fill_rect(canvas, left, PIANO_TOP, left + 4, PIANO_TOP + 12, 0);
        if (notes & (1u << black[i]))
            canvas->fill_rect(canvas, left + 1, PIANO_TOP + 4, left + 3, PIANO_TOP + 9, 1);
    }
    char label[5];
    *tk_trig_pitch_name(label, (uint8_t)first) = 0;
    int text_x = x + (WHITE_KEYS * KEY_WIDTH - canvas->text_width(canvas, label)) / 2;
    canvas->text(canvas, text_x, PIANO_BOTTOM + 4, label);
    if (editor.octave * OCTAVE == first)
        canvas->fill_rect(canvas, x, PIANO_BOTTOM + 2, x + WHITE_KEYS * KEY_WIDTH - 2,
                          PIANO_BOTTOM + 2, 1);
}

static void audition(void)
{
    if (pp_transport_running()) {
        dk_ui_toast(ui, "STOP TO AUDITION");
        return;
    }
    TkRecipe preview = {.count = (uint8_t)pitch_count()};
    for (uint8_t i = 0; i < preview.count; ++i)
        preview.notes[i] =
            (TkRecipeNote){(int8_t)(pitch_at(i) - editor.root), (uint8_t)velocity_at(i)};
    TkSeedNote root = {.pitch = editor.root, .velocity = editor.root_velocity};
    if (!tk_notes_audition(&editor.draft, &preview, &root))
        dk_ui_toast(ui, "AUDITION UNAVAILABLE");
}

static void draw_links(const dk_canvas *canvas, int right, int y)
{
    if (!editor.link_from && !editor.link_to)
        return;
    char text[16], *out = text;
    if (editor.link_from) {
        memcpy(out, "FROM ", 5);
        out = tk_trig_decimal(out + 5, editor.link_from);
        if (editor.link_to)
            *out++ = ' ';
    }
    if (editor.link_to) {
        memcpy(out, "TO ", 3);
        out = tk_trig_decimal(out + 3, editor.link_to);
    }
    *out = 0;
    canvas->text(canvas, right - canvas->text_width(canvas, text), y, text);
}

static void draw_details(const dk_canvas *canvas)
{
    char line[22], *out;
    unsigned count = pitch_count(), i = editor.selection;
    if (!count) {
        canvas->text(canvas, 4, 16, "PLAY KEYS TO ADD NOTES");
        return;
    }
    memcpy(line, "NOTE ", 5);
    out = tk_trig_decimal(line + 5, i + 1);
    *out++ = '/';
    *tk_trig_decimal(out, count) = 0;
    canvas->text(canvas, 4, 12, line);

    const char *pitch = editor.field == FIELD_PITCH ? "> PITCH " : "  PITCH ";
    memcpy(line, pitch, 8);
    *tk_trig_pitch_name(line + 8, (uint8_t)pitch_at(i)) = 0;
    canvas->text(canvas, 4, 22, line);
    if (!editor.section) {
        const char *velocity = editor.field == FIELD_VELOCITY ? "> VEL " : "  VEL ";
        memcpy(line, velocity, 6);
        *tk_trig_decimal(line + 6, velocity_at(i)) = 0;
        canvas->text(canvas, 4, 31, line);
    }
    if (editor.play) {
        memcpy(line, "  DELAY ", 8);
        out = tk_trig_decimal(line + 8, editor.edited.notes[i].delay_us / 1000u);
        memcpy(out, " MS", 4);
        canvas->text(canvas, 4, 41, line);
    } else if (editor.section) {
        canvas->text(canvas, 4, 31, editor.field == FIELD_TIMING ? "> MOVE 1/64" : "  MOVE 1/64");
    }
    canvas->text(canvas, 75, 22, "U/D NOTE");
    canvas->text(canvas, 75, 31, "L/R EDIT");
    if (editor.section)
        canvas->text(canvas, 75, 41, "D DELETE");
}

/* The same row-major order as LEARN NOTES. The piano shows two octaves;
 * this view also shows repeats and notes outside those octaves. */
static void draw_note_grid(const dk_canvas *canvas)
{
    unsigned count = pitch_count();
    unsigned limit = editor.section ? TK_BUILD_NOTES : TK_NOTES;
    char summary[16];
    char *end = tk_trig_decimal(summary, count);
    *end++ = '/';
    end = tk_trig_decimal(end, limit);
    memcpy(end, " OCT ", 5);
    *tk_trig_decimal(end + 5, editor.octave) = 0;
    canvas->text(canvas, 4, 11, summary);
    /* Name a chord against its recorded root, including inversions. PLAY
     * notes can be separate events and need not imply a chord. */
    if (!editor.play && count && count <= TK_BUILD_NOTES) {
        TkChordMemory chord = {.count = (uint8_t)count};
        for (unsigned i = 0; i < count; ++i)
            chord.intervals[i] = (int8_t)(pitch_at(i) - editor.root);
        char name[5];
        tk_trig_compact_name(name, editor.root % OCTAVE, &chord);
        canvas->text(canvas, 69 - canvas->text_width(canvas, name) / 2, 11, name);
    }
    canvas->text(canvas, 124 - canvas->text_width(canvas, "C KEYS"), 11, "C KEYS");
    for (unsigned i = 0; i < TK_NOTES; ++i) {
        int x = 19 + 30 * (int)(i % 4u), y = 18 + 8 * (int)(i / 4u);
        if (i < count) {
            char note[5];
            *tk_trig_pitch_name(note, (uint8_t)pitch_at(i)) = 0;
            canvas->text(canvas, x - canvas->text_width(canvas, note) / 2, y, note);
            if (i == editor.selection)
                canvas->invert_rect(canvas, x - 11, y, x + 11, y + 6);
        } else if (i == count && count < limit) {
            canvas->fill_rect(canvas, x - 8, y + 6, x + 8, y + 6, 1);
        } else {
            canvas->fill_rect(canvas, x - 1, y + 3, x + 1, y + 3, 1);
        }
    }
}

static void draw(void *arg, const dk_canvas *canvas)
{
    (void)arg;
    int right = (int)canvas->width - 4;
    canvas->fill_rect(canvas, 0, 0, right + 3, (int)canvas->height - 1, 0);
    char scope[16] = "STEP ";
    char *end = tk_trig_decimal(scope + 5, editor.draft.step + 1u);
    *end++ = ' ';
    *end++ = 'T';
    if (editor.draft.track < 9)
        *end++ = '0';
    *tk_trig_decimal(end, editor.draft.track + 1u) = 0;
    canvas->text(canvas, 4, 1, scope);

    bool has_changes = editor.edited.change_count != 0;
    bool linked = editor.link_from || editor.link_to;
    const char *status = has_changes   ? "CHANGES"
                         : linked      ? "LINKED"
                         : editor.play ? "START"
                                       : "CHORD";
    char time[18];
    if (editor.section) {
        uint32_t ticks = editor.edited.revoice.changes[editor.section - 1u].ticks;
        unsigned hundredths = ticks / (TK_TICKS_PER_QUARTER / 100u);
        time[0] = '+';
        end = tk_trig_decimal(time + 1, hundredths / 100u);
        *end++ = '.';
        *end++ = (char)('0' + hundredths / 10u % 10u);
        *end++ = (char)('0' + hundredths % 10u);
        memcpy(end, " BEATS", 7);
        if (canvas->text_width(canvas, scope) + canvas->text_width(canvas, time) > right - 8)
            *end = 0;
        status = time;
    }
    canvas->text(canvas, right - canvas->text_width(canvas, status), 1, status);
    canvas->fill_rect(canvas, 4, 9, right - 1, 9, 1);

    if (editor.details) {
        draw_details(canvas);
        if (pitch_count())
            draw_links(canvas, right, 12);
    } else if (editor.grid) {
        draw_note_grid(canvas);
    } else {
        char names[22];
        unsigned count = pitch_count();
        end = names;
        for (unsigned i = 0; i < count && i < 4; ++i) {
            if (i)
                *end++ = ' ';
            end = tk_trig_pitch_name(end, (uint8_t)pitch_at(i));
        }
        if (count > 4)
            *end++ = '+';
        *end = 0;
        const char *navigation = "C GRID";
        if (canvas->text_width(canvas, names) + canvas->text_width(canvas, navigation) >
            right - 8) {
            end = tk_trig_decimal(names, count);
            memcpy(end, " NOTES", 7);
        }
        canvas->text(canvas, 4, 12, count ? names : "PLAY KEYS");
        canvas->text(canvas, right - canvas->text_width(canvas, navigation), 12, navigation);

        unsigned first = (editor.octave == LAST_OCTAVE ? LAST_OCTAVE - 1u : editor.octave) * OCTAVE;
        uint32_t marks = pitch_marks(first, 2 * OCTAVE);
        draw_octave(canvas, PIANO_X, first, (uint16_t)marks);
        draw_octave(canvas, PIANO_X + WHITE_KEYS * KEY_WIDTH, first + OCTAVE,
                    (uint16_t)(marks >> OCTAVE));
    }

    canvas->text(canvas, 4, 56, "YES SAVE  NO CANCEL");
    const char *tools = editor.details ? (editor.grid ? "B GRID" : "B KEYS") : "B MORE";
    canvas->text(canvas, right - canvas->text_width(canvas, tools), 56, tools);
    if (editor.details) {
        canvas->text(canvas, 4, 48, "A HEAR");
        canvas->text(canvas, right - canvas->text_width(canvas, "C FIELD"), 48, "C FIELD");
    } else {
        canvas->text(canvas, 4, 49, "A HEAR");
        draw_links(canvas, right, 49);
    }
}

static void closed(void *arg)
{
    (void)arg;
    tk_notes_stop_audition();
    editor.view = NULL;
    editor.closing = false;
}

void tk_step_keys_close(void)
{
    if (editor.view && !editor.closing) {
        editor.closing = true;
        dk_ui_view_close(editor.view);
    }
}

static bool note_step(const TkNotesDraft *draft)
{
    return tk_pattern_fw_note_step(tk_pattern_fw_selected(), draft->track, draft->step);
}

static uint8_t linked_step(const TkNotesDraft *draft, uint32_t address, uint8_t step, bool next)
{
    if (!step || step == draft->step + 1u ||
        !tk_pattern_fw_note_step(address, draft->track, step - 1u))
        return 0;
    const TkSeed *neighbor = tk_pattern_seed(draft->pattern, draft->track, step - 1u);
    if (!neighbor || (next ? neighbor->previous_step : neighbor->next_step) != draft->step + 1u)
        return 0;
    return step;
}

static bool opening_valid(const TkRecipe *opening, uint8_t root)
{
    if (root > 127u || !tk_valid_recipe(opening))
        return false;
    for (unsigned i = 0; i < opening->count; ++i)
        if ((unsigned)(root + opening->notes[i].interval) > 127u)
            return false;
    return true;
}

static void save(void)
{
    if (!editor.dirty) {
        tk_step_keys_close();
        return;
    }
    bool valid = editor.play ? editor.edited.count != 0 : editor.draft.recipe.count != 0;
    for (unsigned i = 0; i < editor.edited.change_count; ++i)
        valid &= tk_voicing_count(editor.edited.revoice.changes[i].voicing) != 0;
    if (!valid) {
        dk_ui_toast(ui, "ADD A NOTE TO EACH CHORD");
        return;
    }
    bool ok = false;
    if (note_step(&editor.draft)) {
        if (editor.play) {
            const TkSeed *expected = editor.recorded ? &editor.original : NULL;
            ok = tk_notes_play_commit(&editor.draft, expected, &editor.edited);
        } else if (opening_valid(&editor.draft.recipe, editor.root)) {
            ok = editor.timeline
                     ? tk_notes_timeline_commit(&editor.draft, &editor.original, &editor.edited)
                     : tk_notes_commit(&editor.draft);
        }
    }
    if (!ok)
        dk_ui_toast(ui, "STEP UNAVAILABLE");
    else
        tk_step_keys_close();
}

static void adjust_timing(int direction)
{
    unsigned index = editor.section - 1u;
    TkVoicingChange *change = &editor.edited.revoice.changes[index];
    uint32_t lower = index ? change[-1].ticks + 1u : 0;
    uint32_t upper = index + 1u < editor.edited.change_count ? change[1].ticks - 1u : UINT32_MAX;
    uint64_t gate = editor.edited.notes[0].gate_ticks;
    if (gate && gate <= upper)
        upper = (uint32_t)(gate - 1u);
    if (lower > upper)
        return;
    int64_t ticks = change->ticks + (int64_t)direction * NUDGE_TICKS;
    uint32_t next = ticks < lower ? lower : ticks > upper ? upper : (uint32_t)ticks;
    editor.dirty |= next != change->ticks;
    change->ticks = next;
}

static bool move_note(unsigned index, int pitch)
{
    if (index >= pitch_count() || pitch < 0 || pitch > 127 || pitch_at(index) == pitch)
        return false;
    for (unsigned i = 0; i < pitch_count(); ++i)
        if (i != index && pitch_at(i) == pitch)
            return false;
    if (editor.play) {
        editor.edited.notes[index].pitch = (uint8_t)pitch;
    } else if (editor.section) {
        unsigned old = (unsigned)pitch_at(index);
        toggle_change((uint8_t)old);
        toggle_change((uint8_t)pitch);
        for (index = 0; pitch_at(index) != pitch; ++index)
            continue;
        editor.selection = (uint8_t)index;
    } else {
        editor.draft.recipe.notes[index].interval = (int8_t)(pitch - editor.root);
    }
    editor.octave = (uint8_t)pitch / OCTAVE;
    editor.dirty = true;
    return true;
}

static void adjust_note(int direction)
{
    if (editor.field == FIELD_TIMING) {
        adjust_timing(direction);
        return;
    }
    unsigned index = editor.selection;
    if (index >= pitch_count())
        return;
    if (editor.field == FIELD_VELOCITY) {
        int value = (int)velocity_at(index) + direction;
        if (value <= 0 || value > 127)
            return;
        if (editor.play)
            editor.edited.notes[index].velocity = (uint8_t)value;
        else
            editor.draft.recipe.notes[index].velocity = (uint8_t)value;
        editor.dirty = true;
    } else {
        move_note(index, pitch_at(index) + direction);
    }
}

static void play_pitch(uint8_t pitch, uint8_t velocity)
{
    if (!editor.details || !pitch_count())
        toggle_pitch(pitch, velocity);
    else
        move_note(editor.selection, pitch);
}

static void delete_change(void)
{
    unsigned index = editor.section - 1u;
    TkSeed *seed = &editor.edited;
    --seed->change_count;
    for (; index < seed->change_count; ++index)
        seed->revoice.changes[index] = seed->revoice.changes[index + 1u];
    if (editor.section > seed->change_count)
        editor.section = seed->change_count;
    editor.selection = 0;
    editor.field = FIELD_PITCH;
    editor.dirty = true;
    focus_voicing();
}

static void detail_key(dk_key key)
{
    unsigned count = pitch_count();
    if (key == DK_KEY_UP && editor.selection)
        --editor.selection;
    else if (key == DK_KEY_DOWN && editor.selection + 1u < count)
        ++editor.selection;
    else if (key == DK_KEY_LEFT || key == DK_KEY_RIGHT)
        adjust_note(key == DK_KEY_LEFT ? -1 : 1);
    else if (key == DK_KEY_ENC4 && editor.section)
        delete_change();
    else if (key == DK_KEY_ENC3)
        editor.field = editor.field != FIELD_PITCH ? FIELD_PITCH
                       : editor.section            ? FIELD_TIMING
                                                   : FIELD_VELOCITY;
}

static int32_t input(void *arg, const dk_input_event *event)
{
    (void)arg;
    if (editor.closing)
        return 1;
    if (event->kind != DK_INPUT_KEY)
        return 0;
    dk_key key = event->control;
    bool down = (event->flags & DK_INPUT_FLAG_DOWN) != 0;
    if (key == DK_KEY_PLAY || key == DK_KEY_STOP)
        return 0;
    if (key >= DK_KEY_TRIG1 && key <= DK_KEY_TRIG12) {
        unsigned index = key - DK_KEY_TRIG1;
        uint16_t bit = (uint16_t)(1u << index);
        unsigned pitch = editor.octave * OCTAVE + index;
        if (down && !(editor.pads_down & bit) && pitch <= 127u)
            play_pitch((uint8_t)pitch, 100);
        if (down)
            editor.pads_down |= bit;
        else
            editor.pads_down &= (uint16_t)~bit;
    } else if (!down) {
        return 1;
    } else if (key == DK_KEY_YES) {
        save();
    } else if (key == DK_KEY_NO) {
        tk_step_keys_close();
    } else if (key == DK_KEY_ENC1) {
        audition();
    } else if (key == DK_KEY_ENC2) {
        editor.details = !editor.details;
    } else if (editor.details) {
        detail_key(key);
    } else if (key == DK_KEY_ENC3) {
        editor.grid = !editor.grid;
    } else if (key == DK_KEY_UP && editor.octave < LAST_OCTAVE) {
        ++editor.octave;
    } else if (key == DK_KEY_DOWN && editor.octave) {
        --editor.octave;
    } else if (key == DK_KEY_LEFT && editor.section) {
        --editor.section;
        editor.selection = 0;
        editor.field = FIELD_PITCH;
        focus_voicing();
    } else if (key == DK_KEY_RIGHT && editor.section < editor.edited.change_count) {
        ++editor.section;
        editor.selection = 0;
        editor.field = FIELD_PITCH;
        focus_voicing();
    }
    return 1;
}

bool tk_step_keys_open(const TkNotesDraft *notes, const TkSeedNote *root, const TkRecipe *opening,
                       const TkSeed *play, bool recorded, const TkParams *fixed)
{
    TkRecipe named;
    if (fixed) {
        if (!root || !tk_fixed_chord_recipe(fixed, root->pitch, &named))
            return false;
        opening = &named;
    }
    if (!ui || editor.view || !notes || !notes->open || !notes->step_scope || !root ||
        (play ? !tk_seed_valid(play) || play->change_count
              : !opening_valid(opening, root->pitch)) ||
        !note_step(notes))
        return false;
    editor.draft = *notes;
    editor.draft.recipe = *opening;
    editor.draft.learn = editor.draft.clear = false;
    editor.play = play != NULL;
    editor.recorded = recorded;
    editor.timeline = !play && tk_notes_timeline_read(notes, &editor.original);
    editor.link_from = editor.link_to = 0;
    const TkSeed *saved =
        !play && !fixed ? tk_pattern_seed(notes->pattern, notes->track, notes->step) : NULL;
    if (saved) {
        uint32_t address = tk_pattern_fw_selected();
        editor.link_from = linked_step(notes, address, saved->previous_step, false);
        editor.link_to = linked_step(notes, address, saved->next_step, true);
    }
    if (play)
        editor.original = *play;
    if (play || editor.timeline)
        editor.edited = editor.original;
    else
        editor.edited.change_count = 0;
    editor.root = root->pitch;
    editor.root_velocity = root->velocity;
    editor.pads_down = 0;
    editor.section = editor.selection = 0;
    editor.field = FIELD_PITCH;
    focus_voicing();
    editor.grid = true;
    editor.dirty = editor.closing = editor.details = false;
    const dk_ui_view_desc desc = {
        .size = sizeof desc, .id = "step-keys", .draw = draw, .input = input, .closed = closed};
    editor.view = dk_ui_view_open(ui, &desc);
    return editor.view != NULL;
}
