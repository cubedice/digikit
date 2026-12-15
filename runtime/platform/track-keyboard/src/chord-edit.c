#include "chord-edit.h"

#ifdef __m68k__
#pragma GCC optimize("no-jump-tables")
#endif

static const uint8_t recognised_types[] = {TK_BUILD_MAJ, TK_BUILD_MIN, TK_BUILD_DIM, TK_BUILD_SUS};

static TkChordMemory recipe_notes(const TkRecipe *recipe)
{
    TkChordMemory notes = {.count =
                               recipe->count < TK_BUILD_NOTES ? recipe->count : TK_BUILD_NOTES};
    for (uint8_t i = 0; i < notes.count; ++i)
        notes.intervals[i] = recipe->notes[i].interval;
    return notes;
}

/* The root `steps` notes on, round the twelve notes or the notes of `scale`. */
static uint8_t root_step(uint8_t root, int steps, uint16_t scale)
{
    int note = root, direction = steps < 0 ? -1 : 1;
    for (int n = steps < 0 ? -steps : steps; n; --n)
        do
            note = (note + direction + 12) % 12;
        while (!(scale & (1u << note)));
    return (uint8_t)note;
}

/* The chord is no longer the notes that keys were building. */
static void settle(TkChordEdit *edit)
{
    edit->played = 0;
    edit->lone = false;
}

static bool diatonic(const TkChordEdit *edit)
{
    return edit->build && edit->shape.type == TK_BUILD_AUTO && edit->shape.key;
}

/* The type one key builds, as in the chord builder: a latched TRIG 13–16, else the
 * chord of the scale degree on a track with a KEY, else major. */
static uint8_t key_type(const TkChordEdit *edit)
{
    if (edit->type)
        return edit->type;
    return edit->key ? TK_BUILD_AUTO : TK_BUILD_MAJ;
}

static void build(TkChordEdit *edit)
{
    edit->build = true;
    uint8_t base = 60;
    if (diatonic(edit)) {
        /* AUTO takes its quality from the scale degree, so the root stays in the key. */
        uint16_t scale = tk_build_scale(edit->shape.key);
        for (unsigned n = 0; n < 12u && !(scale & (1u << edit->root)); ++n)
            edit->root = (uint8_t)((edit->root + 1u) % 12u);
        base = (uint8_t)(60u + edit->root);
    }
    TkRecipe notes = tk_build_chord(edit->shape, base, TK_BUILD_NOTES);
    edit->voicing = recipe_notes(&notes);
}

void tk_chord_edit_open(TkChordEdit *edit)
{
    edit->shape = (TkBuild){.type = TK_BUILD_MAJ};
}

void tk_chord_edit_key(TkChordEdit *edit, uint8_t key)
{
    edit->key = key <= TK_BUILD_LAST_KEY ? key : 0;
}

void tk_chord_edit_recognise(TkChordEdit *edit)
{
    static const int8_t inversions[] = {0, 1, -1, 2, -2, 3, -3};
    const TkChordMemory *voicing = &edit->voicing;
    edit->build = false;
    for (uint8_t t = 0; t < sizeof recognised_types; ++t)
        for (uint8_t extension = TK_BUILD_TRI; extension <= TK_BUILD_9; ++extension)
            for (uint8_t i = 0; i < sizeof inversions; ++i) {
                TkBuild shape = {.type = recognised_types[t],
                                 .extension = extension,
                                 .inversion = inversions[i]};
                TkRecipe notes = tk_build_chord(shape, 60, TK_BUILD_NOTES);
                if (notes.count != voicing->count)
                    continue;
                uint8_t same = 0;
                while (same < notes.count && notes.notes[same].interval == voicing->intervals[same])
                    ++same;
                if (same == notes.count) {
                    edit->shape = shape;
                    edit->build = true;
                    return;
                }
            }
}

void tk_chord_edit_take(TkChordEdit *edit, uint8_t root, const TkChordMemory *voicing)
{
    settle(edit);
    edit->root = (uint8_t)(root % 12u);
    edit->voicing = *voicing;
    tk_chord_edit_recognise(edit);
}

void tk_chord_edit_capture(TkChordEdit *edit, uint8_t pitch, const TkRecipe *voiced)
{
    TkChordMemory notes = recipe_notes(voiced);
    tk_chord_edit_take(edit, pitch, &notes);
}

void tk_chord_edit_default(TkChordEdit *edit)
{
    uint8_t key = edit->key;
    settle(edit);
    edit->shape = (TkBuild){.type = key ? TK_BUILD_AUTO : TK_BUILD_MAJ, .key = key};
    edit->root = (uint8_t)(key ? (key - 1u) % 12u : 0u);
    build(edit);
}

void tk_chord_edit_voicing(TkChordEdit *edit, const TkChordMemory *notes)
{
    settle(edit);
    edit->voicing = *notes;
    edit->build = false;
}

bool tk_chord_edit_turn(TkChordEdit *edit, enum TkChordEditControl control, int steps, bool fresh)
{
    switch (control) {
    case TK_CHORD_EDIT_ROOT:
        /* A new chord on a track with a KEY walks the scale, each root with its own quality. */
        if (edit->key && fresh) {
            edit->shape = (TkBuild){.type = TK_BUILD_AUTO, .key = edit->key};
            edit->build = true;
        }
        /* ROOT goes round the notes: a chord has no octave of its own. */
        if (diatonic(edit)) {
            uint16_t scale = tk_build_scale(edit->shape.key);
            if (scale & 0xfffu)
                edit->root = root_step(edit->root, steps, scale & 0xfffu);
            build(edit);
        } else {
            edit->root = root_step(edit->root, steps, 0xfffu);
        }
        settle(edit);
        return true;
    case TK_CHORD_EDIT_TYPE:
        edit->shape.type = (uint8_t)tk_clamp(
            edit->shape.type + steps, edit->key ? TK_BUILD_AUTO : TK_BUILD_DIM, TK_BUILD_SUS);
        edit->shape.key = edit->shape.type == TK_BUILD_AUTO ? edit->key : 0;
        break;
    case TK_CHORD_EDIT_EXT:
        if (!edit->build)
            return false;
        edit->shape.extension =
            (uint8_t)tk_clamp(edit->shape.extension + steps, TK_BUILD_TRI, TK_BUILD_9);
        break;
    case TK_CHORD_EDIT_VOIC:
        if (!edit->build)
            return false;
        edit->shape.inversion =
            (int8_t)tk_clamp(edit->shape.inversion + steps, -TK_BUILD_MAX_INV, TK_BUILD_MAX_INV);
        break;
    default:
        return false;
    }
    settle(edit);
    build(edit);
    return true;
}

/* Notes arrive in finger order. Keep their pitches and name the chord from the
 * lowest note that spells a builder chord, or from the lowest note: the notes are
 * then counted from that one. */
static void find_root(TkChordEdit *edit)
{
    TkChordMemory *voicing = &edit->voicing;
    uint8_t found = 0;
    for (uint8_t candidate = 0; candidate < voicing->count && !found; ++candidate) {
        uint16_t classes = 0;
        for (uint8_t i = 0; i < voicing->count; ++i)
            classes |=
                (uint16_t)(1u << ((voicing->intervals[i] - voicing->intervals[candidate] + 264) %
                                  12));
        for (uint8_t t = 0; t < sizeof recognised_types && !found; ++t)
            for (uint8_t extension = TK_BUILD_TRI; extension <= TK_BUILD_9 && !found; ++extension) {
                TkBuild shape = {.type = recognised_types[t], .extension = extension};
                TkRecipe notes = tk_build_chord(shape, 60, TK_BUILD_NOTES);
                if (voicing->count > 1 && tk_recipe_classes(&notes) == classes)
                    found = (uint8_t)(candidate + 1u);
            }
    }
    int shift = voicing->count ? voicing->intervals[found ? found - 1u : 0] : 0;
    edit->played = (uint8_t)(edit->played + shift);
    edit->root = (uint8_t)((edit->played - 1u) % 12u);
    for (uint8_t i = 0; i < voicing->count; ++i)
        voicing->intervals[i] = (int8_t)(voicing->intervals[i] - shift);
}

enum TkChordEditNote tk_chord_edit_note(TkChordEdit *edit, uint8_t pitch, bool first)
{
    TkChordMemory *notes = &edit->voicing;
    if (first || !edit->played) {
        /* One key builds a chord on that root, as in the chord builder. */
        edit->played = (uint8_t)(pitch + 1u);
        edit->lone = true;
        edit->root = (uint8_t)(pitch % 12u);
        edit->shape.type = key_type(edit);
        edit->shape.key = edit->key;
        build(edit);
        return TK_CHORD_EDIT_CHANGED;
    }
    int interval = (int)pitch - (edit->played - 1);
    if (edit->lone) {
        /* Panel and MIDI can hold the same root. Only a distinct pitch
         * replaces the generated chord with a set of literal notes. */
        if (!interval)
            return TK_CHORD_EDIT_SAME;
        /* A second key: the chord is the played notes themselves. */
        edit->root = (uint8_t)((edit->played - 1u) % 12u);
        *notes = (TkChordMemory){.count = 1};
        edit->lone = false;
    }
    uint8_t i = 0;
    while (i < notes->count && notes->intervals[i] < interval)
        ++i;
    if (i < notes->count && notes->intervals[i] == interval)
        return TK_CHORD_EDIT_SAME;
    if (notes->count == TK_BUILD_NOTES || interval < -127 || interval > 127)
        return TK_CHORD_EDIT_FULL;
    for (uint8_t j = notes->count; j > i; --j)
        notes->intervals[j] = notes->intervals[j - 1u];
    notes->intervals[i] = (int8_t)interval;
    ++notes->count;
    edit->build = false;
    find_root(edit);
    return TK_CHORD_EDIT_CHANGED;
}

bool tk_chord_edit_latch(TkChordEdit *edit, uint8_t type)
{
    edit->type = edit->type == type ? 0 : type;
    if (!edit->lone)
        return false;
    edit->root = (uint8_t)((edit->played - 1u) % 12u);
    edit->shape.type = key_type(edit);
    build(edit);
    return true;
}

void tk_chord_edit_listen(TkChordEdit *edit)
{
    settle(edit);
    edit->type = 0;
}

uint8_t tk_chord_edit_shown_type(const TkChordEdit *edit)
{
    TkRecipe chord = tk_memory_recipe(&edit->voicing);
    uint8_t type = edit->type ? edit->type : tk_recipe_type(&chord);
    return type == TK_BUILD_AUTO ? key_type(edit) : type;
}
