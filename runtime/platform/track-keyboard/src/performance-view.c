#include "performance-view.h"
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
static void pattern_masks(const TkPerformance *p)
{
    editor.rhythm = p->pattern != TK_PATTERN_OFF;
    editor.attacks = editor.ties = 0;
    if (!editor.rhythm)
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

static void select_tab(uint8_t tab, const TkPerformance *p)
{
    static const char *const titles[] = {"Strum style (1/3)", "Arp pattern (2/3)", "Input (3/3)"};
    tk_trig_encoder_reset();
    editor.tab = tab;
    dk_fw_window_toast(dk_fw_window_ui_states(), "%s", titles[tab]);
    if (tab == TK_TAB_PATTERN)
        pattern_masks(p);
}

void tk_perform_close(void)
{
    editor.track = TK_TRACKS;
    editor.confirming = editor.exiting = false;
}

void tk_perform_open(uint8_t *view, uint8_t track, uint8_t page, uint8_t tab)
{
    tk_perform_close();
    TkPerformance p;
    if (track >= TK_TRACKS || tab > TK_TAB_INPUT || !tk_trig_performance(track, &p, false))
        return;
    editor.track = track;
    editor.page = page;
    editor.step = 0;
    select_tab(tab, &p);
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
        pattern_masks(p);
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
    } else if (knob == 2) {
        TkParams params;
        if (tk_trig_display(editor.track, &params))
            tk_trig_write(editor.track, TK_CTL_STRUM, tk_clamp(params.strum_ms + delta, 0, 500));
        return;
    } else if (knob == 3 && p->style == TK_STYLE_SLOP)
        p->jitter = (uint8_t)tk_clamp(p->jitter + delta, 0, 100);
    else if (knob == 4 && p->style == TK_STYLE_SLOP)
        p->velocity = (uint8_t)tk_clamp(p->velocity + delta, 0, 127);
    else if (knob == 5 && p->style == TK_STYLE_HARP)
        p->span = (uint8_t)tk_clamp(p->span + delta, 0, 3);
    else
        return;
    /* A new sweep needs time to sound. Respect an existing STRM amount. */
    TkParams params;
    if (store(p) && knob == 1 && p->style != TK_STYLE_UP &&
        tk_trig_display(editor.track, &params) && !params.strum_ms)
        tk_trig_write(editor.track, TK_CTL_STRUM, 45);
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
    if (editor.confirming || editor.exiting || (editor.tab == TK_TAB_PATTERN && knob == 1))
        return true;
    delta = tk_clamp(delta, -64, 64);
    bool continuous = editor.tab == TK_TAB_STYLE     ? knob >= 2 && knob <= 4
                      : editor.tab == TK_TAB_PATTERN ? knob == 6 || knob == 7
                                                     : knob == 6;
    if (continuous)
        tk_trig_encoder_reset();
    else
        delta = tk_trig_discrete_delta(delta, editor.track, ALL_PAGES + 2 + editor.tab, knob,
                                       editor.step);
    TkPerformance p;
    if (!delta || !read_editor(&p))
        return true;
    if (knob == 8)
        select_tab((uint8_t)tk_clamp(editor.tab + delta, TK_TAB_STYLE, TK_TAB_INPUT), &p);
    else if (editor.tab == TK_TAB_STYLE)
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
    } else if (key == KEY_LEFT || key == KEY_RIGHT || key == FIRST_ENCODER_KEY + 7) {
        TkPerformance p;
        if (read_editor(&p))
            select_tab((uint8_t)((editor.tab + (key == KEY_LEFT ? 2 : 1)) % 3), &p);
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

static void track_cell(uint8_t *b, uint8_t *font, unsigned i, const char *label, uint8_t track,
                       const char *zero)
{
    char text[4] = {'T', (char)('0' + track / 10), (char)('0' + track % 10), 0};
    cell(b, font, i, label, track ? text : zero, 0);
}

/* The same width as the main TRIG controls. The step cursor is an underline,
 * attacks are bars, ties run horizontally and beat markers remain visible. */
static void draw_strip(uint8_t *b)
{
    for (unsigned i = 0; i < 16; ++i) {
        int x = 25 + 6 * (int)i;
        if (editor.attacks & (1u << i))
            dk_fw_draw_fill_rect(b, x, 23, x + 3, 25, 1);
        else if (editor.ties & (1u << i))
            dk_fw_draw_fill_rect(b, x - 2, 24, x + 3, 24, 1);
        else if (!(i % 4))
            dk_fw_draw_fill_rect(b, x, 23, x, 23, 1);
        if (editor.step == i)
            dk_fw_draw_fill_rect(b, x, 21, x + 3, 21, 1);
    }
}

/* Four rows of a roll, or a rising sweep through the additional octaves.
 * Compress longer durations so small changes near zero remain legible. */
static void draw_attack(uint8_t *b, const TkPerformance *p, int ms)
{
    int spread = 34 * ms / (ms + 60);
    if (p->style == TK_STYLE_HARP) {
        int n = 4 * (1 + p->span);
        for (int i = 0; i < n; ++i) {
            int x = 50 + spread * i / (n - 1);
            int y = 2 + 18 * i / (n - 1);
            dk_fw_draw_fill_rect(b, x, y, x + 6, y, 1);
        }
        return;
    }
    for (int i = 0; i < 4; ++i) {
        static const uint8_t roll[] = {2, 0, 3, 1};
        int position = p->style == TK_STYLE_DOWN ? 3 - i : p->style == TK_STYLE_ROLL ? roll[i] : i;
        int offset = position * spread / 3;
        if (p->style == TK_STYLE_SLOP && (i == 1 || i == 2))
            offset += (i == 1 ? 1 : -1) * spread * p->jitter / 750;
        int y = 2 + 5 * i;
        if (p->style == TK_STYLE_ALT) {
            int x = 49 + offset / 2, second = 72 + (spread - offset) / 2;
            dk_fw_draw_fill_rect(b, x, y, x + 5, y + 2, 1);
            dk_fw_draw_fill_rect(b, second, y, second + 5, y + 2, 1);
        } else
            dk_fw_draw_fill_rect(b, 49 + offset, y, 92, y + 2, 1);
    }
}

void tk_perform_draw(uint8_t *b, uint8_t *font)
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
    if (!read_editor(&p) || !tk_trig_display(editor.track, &params))
        return;
    static const char *const pages[] = {"1/3", "2/3", "3/3"};
    cell(b, font, 7, "PAGE", pages[editor.tab], 0);
    if (editor.tab == TK_TAB_STYLE) {
        draw_attack(b, &p, params.strum_ms);
        cell(b, font, 0, "STYL", styles[p.style], 0);
        cell(b, font, 1, "TIME", NULL, params.strum_ms);
        if (p.style == TK_STYLE_SLOP) {
            cell(b, font, 2, "JITR", NULL, p.jitter);
            cell(b, font, 3, "VEL", NULL, p.velocity);
        } else if (p.style == TK_STYLE_HARP)
            cell(b, font, 4, "SPAN", NULL, p.span);
    } else if (editor.tab == TK_TAB_PATTERN) {
        pattern_masks(&p);
        if (!p.pattern) {
            cell(b, font, 1, "ORDR", tk_trig_orders[params.order], 0);
            dk_fw_text_draw_box(b, font, 59, 13, 1, 0, 0, "PUSH B FOR %s",
                                patterns[tk_pattern_choice(&p)]);
            return;
        }
        draw_strip(b);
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
    } else {
        char zone[5];
        if (p.zone)
            *tk_trig_pitch_name(zone, (uint8_t)((p.zone - 1) * 12)) = 0;
        cell(b, font, 0, "ZONE", p.zone ? zone : "OFF", 0);
        track_cell(b, font, 2, "FROM", p.source, "OFF");
        cell(b, font, 3, "ROLE", roles[p.role], 0);
        cell(b, font, 4, "OCT", NULL, p.transpose);
        cell(b, font, 5, "VEL", p.gain ? NULL : "INH", p.gain);
        cell(b, font, 6, "LGTO", p.legato ? "ON" : "OFF", 0);
    }
}
