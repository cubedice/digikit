#include "track-step-keys.h"
#include "track-memory.h"
#include "track-pattern-fw.h"
#include <dk/platform/ui.h>

extern char *tk_trig_decimal(char *out, unsigned value);
extern char *tk_trig_pitch_name(char *out, uint8_t pitch);

enum {
    OCTAVE = 12,
    LAST_OCTAVE = 127 / OCTAVE,
    WHITE_KEYS = 7,
    KEY_WIDTH = 8,
    PIANO_X = 8,
    PIANO_TOP = 22,
    PIANO_BOTTOM = 42
};

static dk_ui *ui;
static struct {
    dk_ui_view *view;
    TkNotesDraft draft;
    TkSeed original, edited;
    void (*details)(void *);
    void *details_arg;
    uint16_t pads_down;
    uint8_t root, octave, section;
    bool timeline, dirty, closing, show_details;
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
    return editor.section
               ? tk_voicing_count(editor.edited.revoice.changes[editor.section - 1u].voicing)
               : editor.draft.recipe.count;
}

static int pitch_at(unsigned index)
{
    if (editor.section)
        return tk_voicing_pitch(editor.edited.revoice.changes[editor.section - 1u].voicing, index);
    return editor.root + editor.draft.recipe.notes[index].interval;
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
    bool changed = editor.section ? toggle_change(pitch) : toggle_opening(pitch, velocity);
    if (changed)
        editor.dirty = true;
    else
        dk_ui_toast(ui, editor.section ? "4 PITCHES MAX" : "NOTES FULL");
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
        toggle_pitch(pitch, velocity);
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
        canvas->fill_rect(left, PIANO_TOP, left + KEY_WIDTH - 2, PIANO_BOTTOM, 1);
        if (notes & (1u << white[i]))
            canvas->fill_rect(left + 2, PIANO_BOTTOM - 6, left + 4, PIANO_BOTTOM - 2, 0);
    }
    for (unsigned i = 0; i < sizeof black; ++i) {
        int left = x + KEY_WIDTH * (int)(gap[i] + 1u) - 3;
        if (first + black[i] > 127u)
            break;
        canvas->fill_rect(left, PIANO_TOP, left + 4, PIANO_TOP + 12, 0);
        if (notes & (1u << black[i]))
            canvas->fill_rect(left + 1, PIANO_TOP + 4, left + 3, PIANO_TOP + 9, 1);
    }
    char label[5];
    *tk_trig_pitch_name(label, (uint8_t)first) = 0;
    int text_x = x + (WHITE_KEYS * KEY_WIDTH - canvas->text_width(label)) / 2;
    canvas->text(text_x, PIANO_BOTTOM + 4, label);
    if (editor.octave * OCTAVE == first)
        canvas->fill_rect(x, PIANO_BOTTOM + 2, x + WHITE_KEYS * KEY_WIDTH - 2, PIANO_BOTTOM + 2, 1);
}

static void draw(void *arg, const dk_canvas *canvas)
{
    (void)arg;
    int right = (int)canvas->width - 4;
    canvas->fill_rect(0, 0, right + 3, (int)canvas->height - 1, 0);
    char scope[16], *end = scope;
    *end++ = 'T';
    end = tk_trig_decimal(end, editor.draft.track + 1u);
    *end++ = ' ';
    *end++ = 'S';
    *tk_trig_decimal(end, editor.draft.step + 1u) = 0;
    canvas->text(4, 1, scope);

    char time[18] = "START";
    if (editor.section) {
        uint32_t ticks = editor.edited.revoice.changes[editor.section - 1u].ticks;
        unsigned hundredths = ticks / (TK_TICKS_PER_QUARTER / 100u);
        time[0] = '+';
        end = tk_trig_decimal(time + 1, hundredths / 100u);
        *end++ = '.';
        *end++ = (char)('0' + hundredths / 10u % 10u);
        *end++ = (char)('0' + hundredths % 10u);
        memcpy(end, " BEATS", 7);
    }
    canvas->text(right - canvas->text_width(time), 1, time);
    canvas->fill_rect(4, 9, right - 1, 9, 1);

    char count[12];
    end = tk_trig_decimal(count, pitch_count());
    memcpy(end, " NOTES", 7);
    canvas->text(4, 12, count);
    const char *navigation = editor.timeline ? "U/D OCT L/R" : "U/D OCT";
    canvas->text(right - canvas->text_width(navigation), 12, navigation);

    unsigned first = (editor.octave == LAST_OCTAVE ? LAST_OCTAVE - 1u : editor.octave) * OCTAVE;
    uint32_t marks = pitch_marks(first, 2 * OCTAVE);
    draw_octave(canvas, PIANO_X, first, (uint16_t)marks);
    draw_octave(canvas, PIANO_X + WHITE_KEYS * KEY_WIDTH, first + OCTAVE,
                (uint16_t)(marks >> OCTAVE));

    canvas->text(4, 56, editor.dirty ? "YES SAVE  NO CANCEL" : "NO BACK");
    if (editor.details && !editor.dirty)
        canvas->text(right - canvas->text_width("B MORE"), 56, "B MORE");
}

static void closed(void *arg)
{
    (void)arg;
    bool show_details = editor.show_details && editor.details;
    editor.view = NULL;
    editor.closing = editor.show_details = false;
    if (show_details)
        editor.details(editor.details_arg);
}

void tk_step_keys_close(void)
{
    editor.show_details = false;
    if (editor.view && !editor.closing) {
        editor.closing = true;
        dk_ui_view_close(editor.view);
    }
}

static bool note_step(const TkNotesDraft *draft)
{
    return tk_pattern_fw_note_step(tk_pattern_fw_selected(), draft->track, draft->step);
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
    bool valid = editor.draft.recipe.count != 0;
    for (unsigned i = 0; i < editor.edited.change_count; ++i)
        valid &= tk_voicing_count(editor.edited.revoice.changes[i].voicing) != 0;
    if (!valid) {
        dk_ui_toast(ui, "ADD A NOTE TO EACH CHORD");
        return;
    }
    bool ok =
        note_step(&editor.draft) && opening_valid(&editor.draft.recipe, editor.root) &&
        (editor.timeline ? tk_notes_timeline_commit(&editor.draft, &editor.original, &editor.edited)
                         : tk_notes_commit(&editor.draft));
    if (!ok)
        dk_ui_toast(ui, "STEP UNAVAILABLE");
    else
        tk_step_keys_close();
}

static int32_t key(void *arg, dk_key key, uint32_t flags)
{
    (void)arg;
    if (editor.closing)
        return 1;
    bool down = (flags & DK_UI_KEY_DOWN) != 0;
    if (key >= DK_KEY_TRIG1 && key <= DK_KEY_TRIG12) {
        unsigned index = key - DK_KEY_TRIG1;
        uint16_t bit = (uint16_t)(1u << index);
        unsigned pitch = editor.octave * OCTAVE + index;
        if (down && !(editor.pads_down & bit) && pitch <= 127u)
            toggle_pitch((uint8_t)pitch, 100);
        if (down)
            editor.pads_down |= bit;
        else
            editor.pads_down &= (uint16_t)~bit;
    } else if (!down) {
        return 1;
    } else if (key == DK_KEY_UP && editor.octave < LAST_OCTAVE) {
        ++editor.octave;
    } else if (key == DK_KEY_DOWN && editor.octave) {
        --editor.octave;
    } else if (key == DK_KEY_LEFT && editor.section) {
        --editor.section;
        focus_voicing();
    } else if (key == DK_KEY_RIGHT && editor.section < editor.edited.change_count) {
        ++editor.section;
        focus_voicing();
    } else if (key == DK_KEY_YES) {
        save();
    } else if (key == DK_KEY_NO) {
        tk_step_keys_close();
    } else if (key == DK_KEY_ENC2 && editor.details) {
        if (editor.dirty) {
            dk_ui_toast(ui, "SAVE OR CANCEL FIRST");
        } else {
            editor.show_details = editor.closing = true;
            dk_ui_view_close(editor.view);
        }
    }
    return 1;
}

bool tk_step_keys_open(const TkNotesDraft *notes, const TkSeedNote *root, const TkRecipe *opening,
                       void (*details)(void *), void *arg)
{
    if (!ui || editor.view || !notes || !notes->open || !notes->step_scope || !root ||
        !opening_valid(opening, root->pitch) || !note_step(notes))
        return false;
    editor.draft = *notes;
    editor.draft.recipe = *opening;
    editor.draft.learn = editor.draft.clear = false;
    editor.timeline = tk_notes_timeline_read(notes, &editor.original);
    if (editor.timeline)
        editor.edited = editor.original;
    else
        editor.edited.change_count = 0;
    editor.root = root->pitch;
    editor.pads_down = 0;
    editor.section = 0;
    focus_voicing();
    editor.dirty = editor.closing = editor.show_details = false;
    editor.details = details;
    editor.details_arg = arg;
    const dk_ui_view_desc desc = {.draw = draw, .key = key, .closed = closed};
    editor.view = dk_ui_view_open(ui, &desc);
    return editor.view != NULL;
}
