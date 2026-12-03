#include "track-timeline.h"
#include "track-memory.h"
#include "dk_ui_core.h"

extern uint32_t pp_transport_running(void);
extern char *tk_trig_decimal(char *out, unsigned value);
extern char *tk_trig_pitch_name(char *out, uint8_t pitch);

enum { NUDGE_TICKS = TK_TICKS_PER_QUARTER / 16u };

static TkNotesDraft *notes;
static dk_ui_menu *timeline_menu, *change_menu, *parent_menu;
static TkSeed original, pending;
static uint8_t selected_change;
static int32_t nudge, pitch_count, pitches[TK_BUILD_NOTES];

static char *beat_text(char *out, uint32_t ticks)
{
    unsigned hundredths = ticks / (TK_TICKS_PER_QUARTER / 100u);
    *out++ = '+';
    out = tk_trig_decimal(out, hundredths / 100u);
    *out++ = '.';
    *out++ = '0' + hundredths / 10u % 10u;
    *out++ = '0' + hundredths % 10u;
    return out;
}

static char *append_pitch(char *out, int pitch)
{
    *out++ = ' ';
    if (pitch >= 0 && pitch <= 127)
        return tk_trig_pitch_name(out, (uint8_t)pitch);
    *out++ = '-';
    return out;
}

static void audition(const TkRecipe *recipe)
{
    if (pp_transport_running()) {
        dk_ui_toast(dk_ui_core_handle(), "STOP TO AUDITION");
    } else if (!tk_notes_audition(notes, recipe, &pending.notes[0])) {
        dk_ui_toast(dk_ui_core_handle(), "AUDITION UNAVAILABLE");
    }
}

static void audition_opening(void *unused, int32_t value)
{
    (void)unused;
    (void)value;
    audition(&notes->recipe);
}

static void audition_change(void *unused, int32_t value)
{
    (void)unused;
    (void)value;
    TkRecipe recipe = {.count = (uint8_t)pitch_count};
    for (uint8_t i = 0; i < recipe.count; ++i)
        recipe.notes[i].interval = (int8_t)(pitches[i] - pending.notes[0].pitch);
    audition(&recipe);
}

static uint32_t edited_ticks(void)
{
    uint64_t gate = pending.notes[0].gate_ticks;
    uint32_t last = gate && gate <= UINT32_MAX ? (uint32_t)gate - 1u : UINT32_MAX;
    int64_t ticks = pending.revoice.changes[selected_change].ticks + (int64_t)nudge * NUDGE_TICKS;
    return ticks < 0 ? 0 : (uint64_t)ticks > last ? last : (uint32_t)ticks;
}

static int32_t change_back(void *unused)
{
    (void)unused;
    tk_notes_stop_audition();
    return 0;
}

static void finish_change(unsigned index)
{
    tk_notes_stop_audition();
    dk_ui_menu_close(change_menu);
    dk_ui_menu_refresh(timeline_menu);
    dk_ui_menu_select(timeline_menu, (int32_t)index + 1);
}

static void remove_change(void *unused, int32_t value)
{
    (void)unused;
    (void)value;
    --pending.change_count;
    for (uint8_t i = selected_change; i < pending.change_count; ++i)
        pending.revoice.changes[i] = pending.revoice.changes[i + 1];
    finish_change(selected_change);
}

static uint32_t pack_pitches(void)
{
    /* Keep the recorded pitches sorted and reject duplicate notes. */
    uint32_t word = (uint32_t)pitch_count << 28;
    int32_t last = -1;
    for (int32_t i = 0; i < pitch_count; ++i) {
        int32_t next = 128;
        for (int32_t j = 0; j < pitch_count; ++j)
            if (pitches[j] > last && pitches[j] < next)
                next = pitches[j];
        if (next == 128)
            return 0;
        word |= (uint32_t)next << (7u * i);
        last = next;
    }
    return word;
}

static void accept_change(void *unused, int32_t value)
{
    (void)unused;
    (void)value;
    uint32_t voicing = pack_pitches();
    if (!voicing) {
        dk_ui_toast(dk_ui_core_handle(), "PITCHES MUST BE DIFFERENT");
        return;
    }
    TkVoicingChange *changes = pending.revoice.changes;
    uint32_t ticks = nudge ? edited_ticks() : changes[selected_change].ticks;
    for (uint8_t i = 0; i < pending.change_count; ++i)
        if (i != selected_change && changes[i].ticks == ticks) {
            dk_ui_toast(dk_ui_core_handle(), "CHANGE ALREADY AT THIS TIME");
            return;
        }
    uint8_t index = selected_change;
    while (index && changes[index - 1].ticks > ticks) {
        changes[index] = changes[index - 1];
        --index;
    }
    while (index + 1 < pending.change_count && changes[index + 1].ticks < ticks) {
        changes[index] = changes[index + 1];
        ++index;
    }
    changes[index] = (TkVoicingChange){.ticks = ticks, .voicing = voicing};
    finish_change(index);
}

static void refresh_change(void *unused, int32_t value)
{
    (void)unused;
    (void)value;
    dk_ui_menu_refresh(change_menu);
}

static void change_fill(dk_ui_menu *m, void *unused)
{
    (void)unused;
    char time[DK_UI_ROW];
    uint32_t base = pending.revoice.changes[selected_change].ticks;
    char *end = beat_text(time, nudge ? edited_ticks() : base);
    memcpy(end, " BEATS", 7);
    dk_ui_menu_add_text(m, time);
    dk_ui_menu_add_value(m, "MOVE 1/64", &nudge, -99, 99, refresh_change, NULL);
    dk_ui_menu_add_value(m, "PITCHES", &pitch_count, 1, TK_BUILD_NOTES, refresh_change, NULL);
    for (int32_t i = 0; i < pitch_count; ++i) {
        char label[DK_UI_ROW] = "PITCH ";
        char *write = tk_trig_decimal(label + 6, (unsigned)i + 1u);
        *append_pitch(write, pitches[i]) = 0;
        dk_ui_menu_add_value(m, label, &pitches[i], 0, 127, refresh_change, NULL);
    }
    dk_ui_menu_add_action(m, "AUDITION", audition_change, NULL, 0);
    dk_ui_menu_add_action(m, "ACCEPT CHANGE", accept_change, NULL, 0);
    dk_ui_menu_add_action(m, "DELETE CHANGE", remove_change, NULL, 0);
}

static void open_change(void *unused, int32_t index)
{
    (void)unused;
    static const dk_ui_menu_desc desc = {.name = "track-keyboard/voicing-change",
                                         .title = "VOICING",
                                         .fill = change_fill,
                                         .back = change_back};
    if (index < 0 || index >= pending.change_count)
        return;
    if (!change_menu)
        change_menu = dk_ui_menu_new(dk_ui_core_handle(), &desc);
    if (!change_menu)
        return;
    tk_notes_stop_audition();
    selected_change = (uint8_t)index;
    uint32_t voicing = pending.revoice.changes[index].voicing;
    nudge = 0;
    pitch_count = (int32_t)tk_voicing_count(voicing);
    for (unsigned i = 0; i < TK_BUILD_NOTES; ++i) {
        if (i < (unsigned)pitch_count)
            pitches[i] = tk_voicing_pitch(voicing, i);
        else
            pitches[i] = pitches[i - 1] == 127 ? 127 : pitches[i - 1] + 1;
    }
    dk_ui_menu_select(change_menu, 0);
    dk_ui_menu_open(change_menu);
}

static void apply_timeline(void *unused, int32_t value)
{
    (void)unused;
    (void)value;
    if (!tk_notes_timeline_commit(notes, &original, &pending)) {
        dk_ui_toast(dk_ui_core_handle(), "STEP OR CHANGES UNAVAILABLE");
        return;
    }
    dk_ui_menu *parent = parent_menu;
    tk_timeline_close();
    dk_ui_menu_close(parent);
}

static void timeline_fill(dk_ui_menu *m, void *unused)
{
    (void)unused;
    char opening[DK_UI_LIST_TEXT] = "START";
    char *end = opening + 5;
    for (unsigned i = 0; i < notes->recipe.count && i < TK_BUILD_NOTES; ++i)
        end = append_pitch(end, pending.notes[0].pitch + notes->recipe.notes[i].interval);
    *end = 0;
    dk_ui_menu_add_action(m, opening, audition_opening, NULL, 0);
    for (uint8_t i = 0; i < pending.change_count; ++i) {
        const TkVoicingChange *change = &pending.revoice.changes[i];
        char label[DK_UI_LIST_TEXT];
        end = beat_text(label, change->ticks);
        for (unsigned j = 0; j < tk_voicing_count(change->voicing); ++j)
            end = append_pitch(end, tk_voicing_pitch(change->voicing, j));
        *end = 0;
        dk_ui_menu_add_action(m, label, open_change, NULL, i);
    }
    dk_ui_menu_add_action(m, "APPLY CHANGES", apply_timeline, NULL, 0);
}

static int32_t timeline_back(void *unused)
{
    (void)unused;
    tk_notes_stop_audition();
    return 0;
}

void tk_timeline_open(TkNotesDraft *draft, dk_ui_menu *parent)
{
    static const dk_ui_menu_desc desc = {.name = "track-keyboard/chord-changes",
                                         .title = "CHORD CHANGES",
                                         .flags = DK_UI_LIST,
                                         .fill = timeline_fill,
                                         .back = timeline_back};
    if (!tk_notes_timeline_read(draft, &original)) {
        dk_ui_toast(dk_ui_core_handle(), "NO RECORDED CHANGES");
        return;
    }
    if (!timeline_menu)
        timeline_menu = dk_ui_menu_new(dk_ui_core_handle(), &desc);
    if (!timeline_menu)
        return;
    notes = draft;
    parent_menu = parent;
    pending = original;
    dk_ui_menu_select(timeline_menu, 0);
    dk_ui_menu_open(timeline_menu);
}

void tk_timeline_close(void)
{
    tk_notes_stop_audition();
    if (change_menu && dk_ui_menu_is_open(change_menu))
        dk_ui_menu_close(change_menu);
    if (timeline_menu && dk_ui_menu_is_open(timeline_menu))
        dk_ui_menu_close(timeline_menu);
}
