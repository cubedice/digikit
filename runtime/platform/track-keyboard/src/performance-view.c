#include "performance-view.h"
#include "performance-engine.h"
#include "track-service.h"
#include "trig-view.h"

#include "dk_fw_draw.h"
#include "dk_fw_text.h"
#include "dk_fw_view.h"
#include "dk_fw_window.h"

#ifdef __m68k__
#pragma GCC optimize("no-jump-tables")
#endif

/* Never retain the stock view pointer. A covered TRIG view must give back the pads. */
static struct {
    uint8_t track, page, tab, step;
    bool exiting, confirming, rhythm;
    uint16_t attacks, ties;
    uint8_t count, pitch[TK_NOTES];
    TkPerformance pending;
} editor = {.track = TK_TRACKS};

/* The encoder runs outward from REST. Keep the persisted action numbers
 * independent of knob order so older USER phrases play unchanged. */
static const struct {
    uint8_t id;
    char label[5];
} notes[] = {
    {TK_HIT_ADD4, "ADD4"},      {TK_HIT_ADD3, "ADD3"},       {TK_HIT_ADD2, "ADD2"},
    {TK_HIT_ALL, "ALL"},        {TK_HIT_TOP, "TOP"},         {TK_HIT_TIE, "TIE"},
    {TK_HIT_REST, "REST"},      {TK_HIT_ROOT, "1ST"},        {TK_HIT_SECOND, "2ND"},
    {TK_HIT_THIRD, "3RD"},      {TK_HIT_FOURTH, "4TH"},      {TK_HIT_FIFTH, "5TH"},
    {TK_HIT_SIXTH, "6TH"},      {TK_HIT_SEVENTH, "7TH"},     {TK_HIT_EIGHTH, "8TH"},
    {TK_HIT_NINTH, "9TH"},      {TK_HIT_TENTH, "10TH"},      {TK_HIT_ELEVENTH, "11TH"},
    {TK_HIT_TWELFTH, "12TH"},   {TK_HIT_THIRTEENTH, "13TH"}, {TK_HIT_FOURTEENTH, "14TH"},
    {TK_HIT_FIFTEENTH, "15TH"}, {TK_HIT_SIXTEENTH, "16TH"},
};
enum { NOTE_COUNT = sizeof notes / sizeof notes[0] };
_Static_assert(NOTE_COUNT == TK_HIT_SIXTEENTH + 1, "each pattern action has a label");

static int note_index(uint8_t action)
{
    for (int i = 0; i < NOTE_COUNT; ++i)
        if (notes[i].id == action)
            return i;
    return 0;
}

/* A tie can cross 16 -> 1, but cannot rely on the very note it replaces. */
static bool can_tie(const TkPerformance *p, unsigned step)
{
    for (unsigned back = 1; back < 16; ++back) {
        uint8_t action = tk_performance_hit(p, (step + 16 - back) & 15u).action;
        if (action != TK_HIT_TIE)
            return action != TK_HIT_REST;
    }
    return false;
}

static TkHit visible_hit(const TkPerformance *p, unsigned step)
{
    TkHit hit = tk_performance_hit(p, step);
    /* Older USER rows may contain ties after a rest. Opening one is read-only. */
    if (hit.action == TK_HIT_TIE && !can_tie(p, step))
        return (TkHit){0};
    return hit;
}

/* The strip and the sixteen TRIG lights show the same rotated sequence. Cache
 * the masks here rather than reading the service sixteen times per LED frame. */
static void pattern_masks(const TkPerformance *p, bool active)
{
    editor.rhythm = active;
    editor.attacks = editor.ties = 0;
    if (!p->pattern)
        return;
    uint16_t ties = 0;
    for (unsigned i = 0; i < 16; ++i) {
        TkHit hit = tk_performance_hit(p, i);
        if (hit.action == TK_HIT_TIE)
            ties |= (uint16_t)(1u << i);
        else if (hit.action != TK_HIT_REST)
            editor.attacks |= (uint16_t)(1u << i);
    }
    /* Propagate from each attack through its tied steps in parallel. */
    for (uint16_t front = editor.attacks; front && ties;) {
        front = (uint16_t)((front << 1) | (front >> 15)) & ties;
        editor.ties |= front;
        ties &= (uint16_t)~front;
    }
}

void tk_perform_close(void)
{
    editor.track = TK_TRACKS;
    editor.confirming = editor.exiting = false;
}

bool tk_perform_active(void)
{
    return editor.track < TK_TRACKS;
}

void tk_perform_open(uint8_t *view, uint8_t track, uint8_t page, uint8_t tab)
{
    static const char *const titles[] = {"Strum", "Rhythm", "Live input"};
    tk_perform_close();
    TkPerformance p;
    if (track >= TK_TRACKS || tab > TK_TAB_INPUT || !tk_trig_performance(track, &p, false))
        return;
    editor.track = track;
    editor.page = page;
    editor.step = editor.count = 0;
    editor.tab = tab;
    tk_trig_encoder_reset();
    dk_fw_window_toast(dk_fw_window_ui_states(), "%s", titles[tab]);
    if (tab == TK_TAB_PATTERN)
        pattern_masks(&p, p.pattern != TK_PATTERN_OFF);
    dk_fw_view_invalidate(view);
}

bool tk_perform_shown(uint8_t track, uint8_t page, bool active)
{
    if (editor.track >= TK_TRACKS)
        return false;
    if (active && editor.track == track && editor.page == page)
        return true;
    tk_perform_close();
    return false;
}

static uint8_t *step_view(void)
{
    return editor.track < TK_TRACKS && editor.tab == TK_TAB_PATTERN && editor.rhythm
               ? tk_trig_visible(editor.track, editor.page)
               : NULL;
}

/* The engine resolves the held or sequenced voicing before OCTS and ORDR.
 * Do not infer note numbers from lit keys: they lose register and repeats. */
static uint8_t read_pitches(TkPitch pitches[TK_NOTES])
{
    return tk_trig_pitches(editor.track, pitches);
}

/* Called on the same bounded cadence as the Builder. There is no need to
 * invalidate on every ARP gate when the underlying chord has not changed. */
void tk_perform_refresh(void)
{
    if (!tk_perform_active() || editor.tab == TK_TAB_INPUT || editor.confirming ||
        (editor.tab == TK_TAB_PATTERN && !editor.rhythm))
        return;
    TkPitch pitches[TK_NOTES];
    unsigned n = read_pitches(pitches);
    if (n == editor.count) {
        unsigned i = 0;
        while (i < n && pitches[i].pitch == editor.pitch[i])
            ++i;
        if (i == n)
            return;
    }
    uint8_t *view = tk_trig_visible(editor.track, editor.page);
    if (view)
        dk_fw_view_invalidate(view);
    else
        tk_perform_close();
}

static uint8_t display_pitches(TkPitch pitches[TK_NOTES], uint8_t chord)
{
    editor.count = read_pitches(pitches);
    for (unsigned i = 0; i < editor.count; ++i)
        editor.pitch[i] = pitches[i].pitch;
    if (editor.count || chord != TK_CHORD_BUILD)
        return editor.count;

    /* Between gestures, use the last known BUILD root and voicing. */
    TkBuild build;
    TkRecipe voiced;
    int root;
    if (!tk_trig_build_display(editor.track, &build, &root, &voiced) || root < 0)
        return 0;
    for (unsigned i = 0; i < voiced.count; ++i)
        pitches[i] =
            (TkPitch){.pitch = (uint8_t)(root + voiced.notes[i].interval), .velocity = 100};
    return voiced.count;
}

static bool resolve_note(TkHit hit, TkPitch pitch[TK_NOTES], uint8_t count, char name[3])
{
    if (hit.action == TK_HIT_ALL || !tk_performance_pitches(pitch, count, hit, 0))
        return false;
    *tk_trig_pitch_class_name(name, pitch[0].pitch % 12u) = 0;
    return true;
}

/* Only an intentional edit earns a toast. Chord changes during playback
 * update the pitch in the corner without taking over the title bar. */
static void note_focus(const TkPerformance *p)
{
    TkHit hit = visible_hit(p, editor.step);
    TkPitch pitch[TK_NOTES];
    char name[3];
    if (resolve_note(hit, pitch, read_pitches(pitch), name))
        dk_fw_window_toast(dk_fw_window_ui_states(), "Rhythm %s > %s",
                           notes[note_index(hit.action)].label, name);
}

bool tk_perform_pad(uint8_t index)
{
    if (index >= 16)
        return false;
    uint8_t *view = step_view();
    if (!view)
        return false;
    if (!editor.confirming) {
        editor.step = index;
        tk_trig_encoder_reset();
        dk_fw_view_invalidate(view);
    }
    return true;
}

int tk_perform_led(uint32_t logical)
{
    unsigned i = logical - LED_TRIG;
    if (i >= 16 || !step_view())
        return -1;
    if (i == editor.step)
        return 0x71;
    return editor.ties & (1u << i) ? 0x21 : editor.attacks & (1u << i) ? 0x41 : 0x01;
}

static bool read_editor(TkPerformance *p)
{
    if (!tk_trig_performance(editor.track, p, false))
        return false;
    /* Older patterns can still carry a LEAD route. Don't write a self route after a paste. */
    if (p->lead == editor.track + 1)
        p->lead = 0;
    return true;
}

static bool store(TkPerformance *p)
{
    if (!tk_trig_performance(editor.track, p, true)) {
        dk_fw_window_toast(dk_fw_window_ui_states(), "%s", "NOT AVAILABLE");
        return false;
    }
    if (editor.tab == TK_TAB_PATTERN)
        pattern_masks(p, p->pattern != TK_PATTERN_OFF);
    return true;
}

static void select_rhythm(TkPerformance *p, uint8_t next)
{
    if (p->pattern == next)
        return;
    p->parked_pattern = next ? 0 : p->pattern;
    p->pattern = next;
    store(p);
}

static void change_hit(TkPerformance *p, unsigned knob, int delta)
{
    TkHit original = visible_hit(p, editor.step);
    TkHit hit = original;
    if (knob == 5) {
        int direction = delta > 0 ? 1 : -1;
        int index = note_index(hit.action);
        while (delta && index + direction >= 0 && index + direction < NOTE_COUNT) {
            index += direction;
            if (notes[index].id != TK_HIT_TIE || can_tie(p, editor.step))
                delta -= direction;
        }
        hit.action = notes[index].id;
        if (hit.action == TK_HIT_REST)
            hit = (TkHit){0};
        else if (hit.action == TK_HIT_TIE)
            hit.velocity = 0;
    } else if (hit.action == TK_HIT_REST || (hit.action == TK_HIT_TIE && knob == 6))
        return;
    else if (knob == 6)
        hit.velocity = (uint8_t)tk_clamp(hit.velocity + delta, 0, 127);
    else {
        int chance = tk_clamp((hit.chance ? hit.chance : 100) + delta, 1, 100);
        hit.chance = (uint8_t)chance;
    }
    if (original.action == hit.action && original.velocity == hit.velocity &&
        (original.chance ? original.chance : 100) == (hit.chance ? hit.chance : 100))
        return;
    if (hit.chance == 100)
        hit.chance = 0;

    /* Detach the factory phrase on its first edit, preserving its rotation.
     * Don't throw away a previously edited phrase merely by browsing. */
    bool confirm = false;
    if (p->pattern != TK_PATTERN_USER) {
        uint8_t rotation = p->rotation;
        p->rotation = 0;
        for (unsigned i = 0; i < 16; ++i) {
            if (tk_hit_used(p->hit[i]))
                confirm = true;
            p->hit[i] = tk_performance_hit(p, i);
        }
        p->rotation = rotation;
        p->pattern = TK_PATTERN_USER;
        p->parked_pattern = 0;
    }
    unsigned index = (editor.step + 16u - p->rotation) & 15u;
    p->hit[index] = hit;
    /* Deleting an attack or breaking a tie ends just its chain, including
     * ties across the loop boundary. Leave the next attack untouched. */
    if (hit.action == TK_HIT_REST) {
        for (unsigned i = (index + 1u) & 15u; p->hit[i].action == TK_HIT_TIE; i = (i + 1u) & 15u)
            p->hit[i] = (TkHit){0};
    }
    if (confirm) {
        editor.pending = *p;
        editor.confirming = true;
    } else
        store(p);
}

static void style_turn(TkPerformance *p, uint8_t knob, int delta)
{
    if (knob == 1) {
        uint8_t style = (uint8_t)tk_clamp(p->style + delta, TK_STYLE_UP, TK_STYLE_ROLL);
        if (p->style == style)
            return;
        p->style = style;
        if (p->style == TK_STYLE_HARP && !p->span)
            p->span = 1;
        if (p->style == TK_STYLE_SLOP && !p->jitter && !p->velocity) {
            p->jitter = 65;
            p->velocity = 11;
        }
    } else if (knob == 2 && p->style == TK_STYLE_SLOP)
        p->jitter = (uint8_t)tk_clamp(p->jitter + delta, 0, 100);
    else if (knob == 3 && p->style == TK_STYLE_SLOP)
        p->velocity = (uint8_t)tk_clamp(p->velocity + delta, 0, 127);
    else if (knob == 2 && p->style == TK_STYLE_HARP)
        p->span = (uint8_t)tk_clamp(p->span + delta, 0, 3);
    else
        return;
    store(p);
}

static void input_turn(TkPerformance *p, uint8_t knob, int delta)
{
    switch (knob) {
    case 1:
        p->zone = (uint8_t)tk_clamp(p->zone + delta, 0, 10);
        break;
    case 3: {
        int index = p->source - (p->source > editor.track);
        index = tk_clamp(index + delta, 0, TK_TRACKS - 1);
        /* Skip a descendant that would feed back into its own source,
         * so it cannot trap a slow turn of the encoder. */
        for (; index >= 0 && index < TK_TRACKS; index += delta > 0 ? 1 : -1) {
            p->source = (uint8_t)(index + (index > editor.track));
            if (tk_trig_performance(editor.track, p, true))
                return;
        }
        return;
    }
    case 4:
        p->role = (uint8_t)tk_clamp(p->role + delta, TK_FOLLOW_ROOT, TK_FOLLOW_THIRD);
        break;
    case 5:
        p->transpose = (int8_t)tk_clamp(p->transpose + delta, -3, 3);
        break;
    case 6:
        p->gain = (uint8_t)tk_clamp(p->gain + delta, 0, 127);
        break;
    case 7:
        p->legato = delta > 0;
        break;
    default:
        return;
    }
    store(p);
}

bool tk_perform_turn(uint8_t *view, uint8_t knob, int32_t delta)
{
    if (editor.track >= TK_TRACKS || knob < 1 || knob > 8)
        return false;
    if (editor.confirming || editor.exiting || knob == 8 ||
        (editor.tab == TK_TAB_PATTERN && knob == 1))
        return true;
    /* D is the same control as KEYS D. Keep its accelerated turn, held
     * step locks, multi-step edits and live record guard in one place. */
    if (editor.tab == TK_TAB_STYLE && knob == 4)
        return false;
    TkPerformance p;
    if (!delta || !read_editor(&p))
        return true;
    delta = tk_clamp(delta, -64, 64);
    bool slop = p.style == TK_STYLE_SLOP && (knob == 2 || knob == 3);
    bool continuous = editor.tab == TK_TAB_STYLE     ? slop
                      : editor.tab == TK_TAB_PATTERN ? knob == 6 || knob == 7
                                                     : knob == 6;
    if (continuous) {
        tk_trig_encoder_reset();
        if (editor.tab == TK_TAB_STYLE)
            tk_trig_focus_touch(view + FOCUS_TRACKER, knob - 1u);
    } else
        delta = tk_trig_discrete_delta(delta, editor.track, ALL_PAGES + 2 + editor.tab, knob,
                                       editor.step);
    if (!delta)
        return true;
    if (editor.tab == TK_TAB_STYLE)
        style_turn(&p, knob, delta);
    else if (editor.tab == TK_TAB_INPUT)
        input_turn(&p, knob, delta);
    else if (knob == 2)
        select_rhythm(&p, (uint8_t)tk_clamp(p.pattern + delta, TK_PATTERN_OFF, TK_PATTERN_USER));
    else if (!p.pattern)
        return true;
    else if (knob == 3) {
        p.rotation = (uint8_t)tk_clamp(p.rotation + delta, 0, 15);
        store(&p);
    } else if (knob == 4)
        editor.step = (uint8_t)tk_clamp(editor.step + delta, 0, 15);
    else
        change_hit(&p, knob, delta);
    if (editor.tab == TK_TAB_PATTERN && !editor.confirming && (knob == 4 || knob == 5))
        note_focus(&p);
    dk_fw_view_invalidate(view);
    return true;
}

bool tk_perform_key(uint8_t *view, uint32_t key, uint32_t flags)
{
    if (editor.track >= TK_TRACKS)
        return false;
    if (key != KEY_NO && key != KEY_YES && key != KEY_LEFT && key != KEY_RIGHT &&
        (key < FIRST_ENCODER_KEY || key >= FIRST_ENCODER_KEY + 8))
        return false;
    if (editor.tab == TK_TAB_STYLE && key == FIRST_ENCODER_KEY + 3 &&
        (!(flags & 1u) || tk_trig_step_context(view) >= 0))
        return false;
    if (key == KEY_NO && editor.exiting && !(flags & 1u)) {
        tk_perform_close();
        dk_fw_view_invalidate(view);
        return true;
    }
    if (!(flags & 1u) || (flags & 8u) || (flags & 2u) || editor.exiting)
        return true;
    if (editor.confirming) {
        if (key == KEY_YES)
            store(&editor.pending);
        if (key == KEY_YES || key == KEY_NO)
            editor.confirming = false;
    } else if (key == KEY_NO)
        editor.exiting = true;
    else if (key == FIRST_ENCODER_KEY + 1 && editor.tab == TK_TAB_PATTERN) {
        TkPerformance p;
        if (read_editor(&p)) {
            tk_trig_encoder_reset();
            select_rhythm(&p, p.pattern ? TK_PATTERN_OFF : tk_pattern_choice(&p));
        }
    }
    dk_fw_view_invalidate(view);
    return true;
}

static void cell(uint8_t *b, uint8_t *font, unsigned i, const char *label, const char *value, int n)
{
    int x = 33 + 26 * (int)(i % 4u), y = i < 4 ? 27 : 0;
    dk_fw_text_draw_box(b, font, x, y, 1, 0, 0, "%s", label);
    if (value)
        dk_fw_text_draw_box(b, font, x, y + 13, 1, 0, 0, "%s", value);
    else
        dk_fw_text_draw_box(b, font, x, y + 13, 1, 0, 0, "%d", n);
}

static void dial(uint8_t *view, uint8_t *b, uint8_t *font, unsigned i, const char *label, int value,
                 int high, bool locked)
{
    if (!tk_trig_draw_dial(view, b, i, value, high)) {
        cell(b, font, i, label, NULL, value);
        return;
    }
    int x = 33 + 26 * (int)i;
    if (locked || view[SHOW_VALUES] || tk_trig_focus_active(view + FOCUS_TRACKER, i)) {
        if (i == 3 && !value)
            dk_fw_text_draw_box(b, font, x, 27, 1, 0, 0, "OFF");
        else
            dk_fw_text_draw_box(b, font, x, 27, 1, 0, 0, "%d", value);
    } else
        dk_fw_text_draw_box(b, font, x, 27, 1, 0, 0, "%s", label);
    if (locked)
        dk_fw_draw_fill_rect(b, x - 9, 33, 122, 51, -1);
}

/* Each group of four gets an extra pixel of space. The cursor underlines
 * a step, height represents note rank, dots are rests and ties join bars. */
static void draw_strip(uint8_t *b, const TkPerformance *p)
{
    for (unsigned i = 0; i < 16; ++i) {
        int x = 24 + 6 * (int)i + (int)(i >> 2);
        if (editor.attacks & (1u << i)) {
            int height = tk_clamp(tk_performance_hit(p, i).action, 1, 4);
            dk_fw_draw_fill_rect(b, x, 22, x + 3, 21 + height, 1);
        } else if (editor.ties & (1u << i)) {
            int left = i ? x - (i % 4 ? 2 : 3) : 23;
            dk_fw_draw_fill_rect(b, left, 22, x + 3, 22, 1);
        } else
            dk_fw_draw_fill_rect(b, x + 1, 22, x + 1, 22, 1);
        if (editor.rhythm && editor.step == i)
            dk_fw_draw_fill_rect(b, x - 1, 20, x + 4, 20, 1);
    }
}

/* A row per pitch, lowest at the bottom. The same seeded roll and octave
 * expansion as the player; an unlabelled gesture if there is no root yet. */
static void draw_attack(uint8_t *b, uint8_t *font, const TkPerformance *p, const TkParams *params)
{
    TkPitch pitch[TK_NOTES];
    uint8_t count = display_pitches(pitch, params->chord);
    bool preview = !count;
    if (preview) {
        count = 4;
        for (unsigned i = 0; i < count; ++i)
            pitch[i] = (TkPitch){.pitch = (uint8_t)(48 + i * 3), .velocity = 100};
    }
    int n = tk_prepare_sweep(p, pitch, count, TK_NOTES);
    int ms = params->strum_ms;
    int spread = 60 * ms / (ms + 120);
    int gap = n > 1 ? n - 1 : 1;
    for (int i = 0; i < n; ++i) {
        int row = i;
        if (p->style == TK_STYLE_ROLL) {
            row = 0;
            for (int j = 0; j < n; ++j)
                row += pitch[j].pitch < pitch[i].pitch;
        }
        int y = n > 4 ? 2 + row * 19 / gap : 2 + 6 * row;
        if (n <= 4 && !preview) {
            char note[3];
            *tk_trig_pitch_class_name(note, pitch[i].pitch % 12u) = 0;
            dk_fw_text_draw_box(b, font, 30, y - 1, 1, 0, 0, "%s", note);
        }
        int position = p->style == TK_STYLE_DOWN ? n - 1 - i : i;
        int offset = position * spread / gap;
        if (p->style == TK_STYLE_SLOP && i && i < n - 1)
            offset += (i % 2 ? 1 : -1) * spread * p->jitter / (gap * 240);
        int top = y + (n > 4 ? 0 : 2);
        if (p->style == TK_STYLE_ALT && n > 1) {
            dk_fw_draw_fill_rect(b, 40 + offset / 2, y, 77, top, 1);
            dk_fw_draw_fill_rect(b, 83 + (spread - offset) / 2, y, 120, top, 1);
        } else
            dk_fw_draw_fill_rect(b, (n > 4 ? 25 : 40) + offset, y, 120, top, 1);
    }
}

void tk_perform_draw(uint8_t *view, uint8_t *b, uint8_t *font)
{
    static const char *const styles[] = {"UP", "DOWN", "ALT", "SLOP", "HARP", "ROLL"};
    static const char *const patterns[] = {NULL,   "BRKN", "PCKT", "PULS", "PICK",
                                           "CASC", "WLTZ", "SKIP", "BLM",  "USER"};
    static const char *const roles[] = {"ROOT", "LOW", "HIGH", "FULL", "UPPR", "5TH", "2ND", "3RD"};
    if (editor.confirming) {
        dk_fw_text_draw_box(b, font, 72, 32, 1, 0, 0, "%s", "REPLACE USER?");
        dk_fw_text_draw_box(b, font, 72, 18, 1, 0, 0, "%s", "YES / NO");
        return;
    }
    TkPerformance p;
    TkParams params;
    int step = editor.tab == TK_TAB_STYLE ? tk_trig_step_context(view) : -1;
    uint16_t locks = 0;
    if (!read_editor(&p) ||
        !(step >= 0 && step < TK_STEPS
              ? tk_trig_lock_display(editor.track, (uint8_t)step, &params, &locks)
              : tk_trig_display(editor.track, &params)))
        return;
    if (editor.tab == TK_TAB_STYLE) {
        draw_attack(b, font, &p, &params);
        cell(b, font, 0, "STYL", styles[p.style], 0);
        dial(view, b, font, 3, "TIME", params.strum_ms, 500, locks & (1u << TK_CTL_STRUM));
        if (p.style == TK_STYLE_SLOP) {
            dial(view, b, font, 1, "JITR", p.jitter, 100, false);
            dial(view, b, font, 2, "VEL", p.velocity, 127, false);
        } else if (p.style == TK_STYLE_HARP)
            cell(b, font, 1, "SPAN", NULL, p.span);
    } else if (editor.tab == TK_TAB_PATTERN) {
        bool active = p.pattern != TK_PATTERN_OFF;
        p.pattern = tk_pattern_choice(&p);
        pattern_masks(&p, active);
        draw_strip(b, &p);
        if (!active) {
            cell(b, font, 1, "ORDR", tk_trig_orders[params.order], 0);
            dk_fw_text_draw_box(b, font, 59, 13, 1, 0, 0, "PUSH B FOR %s", patterns[p.pattern]);
            return;
        }
        TkHit hit = visible_hit(&p, editor.step);
        cell(b, font, 1, "PATT", patterns[p.pattern], 0);
        cell(b, font, 2, "ROT", NULL, p.rotation);
        cell(b, font, 3, "STEP", NULL, editor.step + 1);
        cell(b, font, 4, "NOTE", notes[note_index(hit.action)].label, 0);
        if (hit.action != TK_HIT_REST) {
            if (hit.action != TK_HIT_TIE)
                cell(b, font, 5, "VEL", hit.velocity ? NULL : "INH", hit.velocity);
            cell(b, font, 6, "PROB", NULL, hit.chance ? hit.chance : 100);
        }
        /* Show the result of the ordinal (including TOP and short-chord
         * fallback) in the spare corner. No caption or H parameter. */
        TkPitch pitch[TK_NOTES];
        uint8_t count = display_pitches(pitch, params.chord);
        char result[3];
        if (resolve_note(hit, pitch, count, result))
            dk_fw_text_draw_box(b, font, 111, 13, 1, 0, 0, "> %s", result);
    } else {
        char zone[5];
        if (p.zone)
            *tk_trig_pitch_name(zone, (uint8_t)((p.zone - 1) * 12)) = 0;
        cell(b, font, 0, "ZONE", p.zone ? zone : "OFF", 0);
        char source[4] = {'T', (char)('0' + p.source / 10), (char)('0' + p.source % 10), 0};
        cell(b, font, 2, "FROM", p.source ? source : "OFF", 0);
        cell(b, font, 3, "ROLE", roles[p.role], 0);
        cell(b, font, 4, "OCT", NULL, p.transpose);
        cell(b, font, 5, "VEL", p.gain ? NULL : "INH", p.gain);
        if (tk_trig_draw_switch(view, b, 6, 76, 0, p.legato))
            dk_fw_text_draw_box(b, font, 85, 0, 1, 0, 0, "LGTO");
        else
            cell(b, font, 6, "LGTO", p.legato ? "ON" : "OFF", 0);
    }
}
