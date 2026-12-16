/* The KEYBOARD view handler (keyboard-panel/src/cf/panel.c) with the firmware and the track keyboard modeled: CANOPY has no panel
 * path of its own, so its tracks are the track keyboard's to play, and recording goes through the stock note action. */
#include <assert.h>
#include <stdio.h>
/* The note action's caller is the stock performance handler (a TRIG press outside keyboard mode) while `performance` is set. */
static int performance;
#define IP_PANEL_PERFORMANCE_CALLER() (performance)
#include "../../../runtime/platform/keyboard-panel/src/cf/panel.c"
static uint8_t view[0x200], other[0x200], object[4];
static uint32_t machine = 9, selected, instrument_track = 0, original_on, original_off, detaches;
static uint8_t active = 1, live, held, step_record, keyboard_held, routed = 1, native_record = 1;
static uint32_t tk_downs, tk_ups, tk_cancels, tk_focus = 99, tk_notes, tk_canceled;
static uint32_t native_downs, capture_presses, capture_step, capture_track, capture_pitch,
    capture_tone;
static uint32_t commits, commit_track, commit_step, commit_note;
static uint32_t guarded_track = 16, guarded_pitch, recorded_pitch;
static uint8_t build_keys, fold_keys, model_step, model_audition, model_split;
static uint32_t split_pitch, split_tone;
static uint32_t stock_keys, stock_resolves, step_cursor;
static uint32_t editor_vtable[16], editor[4];
static uint32_t seq_object[0x100];
#define SEQ ((uint32_t)(uintptr_t)seq_object)
uint8_t ip_panel_live_record(uint32_t seq)
{
    assert(seq == SEQ);
    return live;
}
uint8_t ip_panel_trig_held(uint32_t seq)
{
    assert(seq == SEQ);
    return held;
}
uint8_t ip_panel_step_record(uint32_t seq)
{
    assert(seq == SEQ);
    return step_record;
}
uint32_t ip_panel_key_down(uint32_t key)
{
    assert(key == 0x10 || key == 0x12 || key == 0x17);
    return key == 0x12 && keyboard_held;
}
/* The project's trig mode (2: retrig), read through the view's controller (+0x94) when it has one. */
static uint32_t trig_mode;
uint32_t ip_panel_project_settings(uint32_t controller)
{
    return controller;
}
uint32_t ip_panel_trig_mode(uint32_t settings)
{
    assert(settings);
    return trig_mode;
}
const uint8_t ip_panel_trig_return[1] = {0};
uint32_t dkrt_instrument_type(void)
{
    return 9;
}
/* The track's object, and its machine type: the instrument type (9) on CANOPY's track. */
static uint32_t object_track;
uint8_t *ip_panel_track_object(uint32_t manager, uint32_t track)
{
    (void)manager;
    object_track = track;
    return track < 16 ? object : 0;
}
uint32_t ip_panel_track_type(uint8_t *p)
{
    assert(p == object);
    return object_track == instrument_track ? machine : 0;
}
uint32_t ip_panel_selected_track(uint32_t manager)
{
    (void)manager;
    return selected;
}
uint8_t ip_panel_active(uint32_t manager)
{
    (void)manager;
    return active;
}
void ip_panel_stock_toggle(uint32_t manager)
{
    (void)manager;
    active ^= 1;
}
void ip_panel_original_on(uint8_t *v, uint32_t key, uint32_t track, uint32_t pitch,
                          uint32_t velocity, uint32_t a, uint32_t b, uint32_t c)
{
    assert(v == view && key < 16 && track < 16 && velocity == 88 && a == 5 && b == 6 && c == 7);
    /* the stock audition is guarded exactly while a live-recorded press runs it */
    if (guarded_track != 16)
        assert(guarded_track == track && guarded_pitch == pitch);
    recorded_pitch = pitch;
    ++original_on;
}
void ip_panel_original_off(uint8_t *v, uint32_t key)
{
    assert(v == view && key < 16);
    ++original_off;
}
static uint8_t pattern[0x1dc00];
static uint32_t entries;
/* The stock note-list writer behind the hook: it updates the fake pattern (finding 349). */
void ip_note_list_original(uint8_t *editor, uint32_t track, uint32_t step, uint32_t *records)
{
    (void)editor;
    uint8_t *e = pattern + 0x6a50 + 6 * entries;
    e[0] = (uint8_t)track;
    e[1] = (uint8_t)step;
    e[2] = ((const uint8_t *)(uintptr_t)records[0])[0];
    uint8_t *h = pattern + 0x12a50 + 2 * (128 * track + step);
    h[0] = (uint8_t)(entries >> 8);
    h[1] = (uint8_t)entries;
    ++entries;
}
uint32_t ip_panel_stock_pitch(uint32_t handler, PanelPitches *pitches, uint32_t key)
{
    assert(handler == 23 && pitches && pitches->end == pitches->begin);
    ++stock_resolves;
    if (key == 1) /* An unlit key on this native keyboard layout. */
        return 0;
    *pitches->end++ = 61 + key;
    return 1;
}
uint32_t ip_panel_stock_key(uint8_t *v, uint8_t *e)
{
    assert(v == view);
    if (model_split)
        ip_panel_on(v, word(e, 0xc) - 0x19u, selected, 48, 88, 5, 6, 7);
    if (model_step) {
        ++stock_keys;
        uint32_t key = word(e, 0xc) - 0x19u;
        uint32_t flags = word(e, 0x10);
        if (keyboard_held && (flags & 1u)) {
            uint32_t storage[4] = {0};
            PanelPitches pitches = {storage, storage, storage + 4};
            if (!ip_panel_step_pitch(23, &pitches, key))
                return 17;
            assert(pitches.end == pitches.begin + 1);
            if (model_audition)
                ip_panel_on(v, key, selected, storage[0], 88, 5, 6, 7);
            static uint8_t record[4] = {0, 100, 0, 0};
            record[0] = (uint8_t)storage[0];
            uint32_t records[2] = {(uint32_t)(uintptr_t)record, (uint32_t)(uintptr_t)(record + 4)};
            ip_note_list_write((uint8_t *)editor, selected, step_cursor, records);
        } else if (keyboard_held && (flags & 0x10u)) {
            ++step_cursor;
        } else if (!keyboard_held && (flags & 1u)) {
            step_cursor = key;
        }
    }
    return 17;
}
void ip_panel_stock_detach(uint8_t *v, uint8_t *m)
{
    (void)m;
    assert(v == view || v == other);
    ++detaches;
}
/* The track keyboard, modeled: it plays the tracks it routes. */
int tk_panel_on(uint32_t key, uint32_t track, uint32_t pitch, uint32_t velocity, uint32_t tone)
{
    assert(key < 16 && track < 16 && pitch < 128 && velocity == 88);
    assert(!tone || fold_keys);
    split_pitch = pitch;
    split_tone = tone;
    if (!routed)
        return 0;
    tk_notes |= 1u << key;
    ++tk_downs;
    return 1;
}
uint32_t tk_panel_build_key(uint32_t key, uint32_t track)
{
    if (!build_keys)
        return 0;
    assert(track == 1);
    assert(key < 12);
    return 60 + key + 2;
}
uint32_t tk_panel_fold_key(uint32_t key, uint32_t track)
{
    if (model_split)
        return key < 8 ? 77 + 2 : (0x100u | (67 + 2));
    return fold_keys && track == 1 && key == 15 ? 74 + 2 : 0;
}
int tk_panel_off(uint32_t key)
{
    uint32_t bit = 1u << key;
    int owned = !!((tk_notes | tk_canceled) & bit);
    if (tk_notes & bit)
        ++tk_ups;
    tk_notes &= ~bit;
    tk_canceled &= ~bit;
    return owned;
}
int tk_panel_native_record_on(uint32_t key, uint32_t track, uint32_t pitch, uint32_t velocity,
                              uint32_t tone)
{
    assert(guarded_track == 16 && (live || (step_record && keyboard_held && (build_keys || tone))));
    assert(key < 16 && track < 16 && pitch < 128 && velocity == 88);
    assert(!tone || fold_keys);
    if (!native_record)
        return 0;
    tk_notes |= 1u << key;
    ++native_downs;
    return 1;
}
void tk_panel_record_audition(uint32_t track, uint32_t pitch)
{
    assert((guarded_track == 16) != (track == 16));
    guarded_track = track;
    guarded_pitch = pitch;
}
static uint32_t retrigs, tk_trig_downs;
int tk_panel_retrig(uint32_t key, uint32_t track)
{
    (void)key;
    if (track != IP_NONE)
        ++retrigs;
    return 0;
}
/* A TRIG press, which the panel offers for every track: the track keyboard plays it on the tracks whose keys it plays (`trig_played`:
 * CANOPY's track, a stock track with KEYS POLY or ARP on) and declines the others. */
static uint32_t trig_played = 1;
int tk_panel_trig_on(uint32_t key, uint32_t track, uint32_t pitch, uint32_t velocity)
{
    assert(key < 16 && track < 16 && pitch < 128 && velocity == 88);
    if (!routed || !(trig_played & (1u << track)))
        return 0;
    tk_notes |= 1u << key;
    ++tk_trig_downs;
    return 1;
}
void tk_panel_cancel(void)
{
    tk_canceled |= tk_notes;
    tk_notes = 0;
    ++tk_cancels;
}
void tk_panel_focus(uint32_t track)
{
    tk_focus = track;
}
void tk_capture_panel_press(uint32_t key, uint32_t track, uint32_t pitch, uint32_t velocity,
                            uint32_t step, uint32_t tone)
{
    (void)key;
    (void)velocity;
    ++capture_presses;
    capture_track = track;
    capture_pitch = pitch;
    capture_step = step;
    capture_tone = tone;
}
void tk_capture_panel_release(uint32_t key)
{
    (void)key;
}
void tk_capture_note_list_commit(uint32_t notes, uint32_t track, uint32_t step, uint32_t note,
                                 uint32_t velocity)
{
    assert(notes == (uint32_t)(uintptr_t)(pattern + 0x6a50) && velocity == 100);
    ++commits;
    commit_track = track;
    commit_step = step;
    commit_note = note;
}
/* A stock note editor: its vtable entry +0x28 gives the pattern's note entries. */
static uint32_t editor_notes(uint8_t *editor)
{
    (void)editor;
    return (uint32_t)(uintptr_t)(pattern + 0x6a50);
}
static void press(uint32_t key, uint32_t track, uint32_t pitch)
{
    ip_panel_on(view, key, track, pitch, 88, 5, 6, 7);
}
int main(void)
{
    *(uint32_t *)(view + 0x98) = SEQ;
    for (unsigned i = 0; i < 16 * 128; ++i)
        pattern[0x12a50 + 2 * i] = pattern[0x12a51 + 2 * i] = 0xff;

    /* Playing: the track keyboard takes every track it routes, CANOPY's too; the stock action runs for none of them. */
    press(3, 0, 65);
    assert(tk_downs == 1 && !original_on);
    ip_panel_off(view, 3);
    assert(tk_ups == 1 && !original_off);
    press(3, 1, 65);
    assert(tk_downs == 2 && !original_on);
    ip_panel_off(view, 3);
    /* A track it does not route stays stock: the stock action sounds and releases it. */
    routed = 0;
    press(3, 0, 65);
    assert(tk_downs == 2 && original_on == 1);
    ip_panel_off(view, 3);
    assert(original_off == 1);
    routed = 1;

    /* Live recording on CANOPY's track: the track keyboard sounds the note while the stock note action records it, with the
     * stock audition guarded for that track and pitch; the release keeps the original track after the selection changes. */
    live = 1;
    press(8, 0, 60);
    assert(native_downs == 1 && original_on == 2 && guarded_track == 16 && ip_panel_recorded == 1);
    assert(capture_presses == 1 && !capture_step);
    live = 0;
    selected = 1;
    ip_panel_off(view, 8);
    assert(original_off == 2 && !tk_notes && guarded_track == 16);
    selected = 0;
    /* A track the track keyboard does not record natively is stock live recording. */
    live = 1;
    native_record = 0;
    press(8, 2, 60);
    assert(native_downs == 1 && original_on == 3 && tk_cancels == 1);
    ip_panel_off(view, 8);
    native_record = 1;
    live = 0;

    /* Step entry on CANOPY's track: the stock note action records, the track keyboard auditions, and both releases pair. */
    step_record = 1;
    unsigned downs = tk_downs, cancels = tk_cancels;
    press(9, 0, 62);
    assert(original_on == 4 && tk_downs == downs + 1 && tk_cancels == cancels && capture_step);
    assert(ip_panel_recorded == 2 && (tk_notes & (1u << 9)));
    ip_panel_off(view, 9);
    assert(!tk_notes && original_off == 4);
    /* The same on another track: stock records and auditions, the track keyboard's notes are cancelled. */
    press(9, 1, 62);
    assert(original_on == 5 && tk_downs == downs + 1 && tk_cancels == cancels + 1);
    ip_panel_off(view, 9);
    step_record = 0;
    /* A held trig on CANOPY's track takes the note the same way. */
    held = 1;
    press(4, 0, 64);
    assert(original_on == 6 && tk_downs == downs + 2 && capture_step);
    ip_panel_off(view, 4);
    held = 0;

    /* Step entry with KEYBOARD held: the stock key handler writes the note without the note action. The track keyboard's
     * capture takes the press and, after the stock writer, the committed note. */
    {
        uint32_t ev[8] = {0};
        ev[3] = 0x19 + 5;
        ev[4] = 1;
        step_record = keyboard_held = 1;
        selected = 0;
        unsigned presses = capture_presses;
        assert(ip_panel_key_event(view, (uint8_t *)ev) == 17);
        assert(capture_presses == presses + 1 && capture_track == 0 && capture_pitch == 128 &&
               capture_step);
        editor[0] = (uint32_t)(uintptr_t)editor_vtable;
        editor_vtable[0x28 / 4] = (uint32_t)(uintptr_t)editor_notes;
        static uint8_t record[4] = {67, 100, 0, 0};
        uint32_t records[2] = {(uint32_t)(uintptr_t)record, (uint32_t)(uintptr_t)(record + 4)};
        ip_note_list_write((uint8_t *)editor, 0, 20, records);
        assert(commits == 1 && commit_track == 0 && commit_step == 20 && commit_note == 67);
        assert(step_note(pattern, 0, 20) == 67);
        /* A write with no editor is the stock writer alone. */
        ip_note_list_write(0, 0, 21, records);
        assert(commits == 1 && step_note(pattern, 0, 21) == 67);
        /* The release event of a shared step audition releases it even without a note-off callback. */
        keyboard_held = 0;
        press(6, 0, 60);
        assert(tk_notes & (1u << 6));
        ev[3] = 0x19 + 6;
        ev[4] = 0x10;
        ip_panel_key_event(view, (uint8_t *)ev);
        assert(!(tk_notes & (1u << 6)));
        step_record = 0;
    }

    /* Step entry with KEYBOARD held while keyboard mode is off: the note action runs, the stock action records the note and the
     * track keyboard sounds it on CANOPY's track; the note-off pairs both. On another track the stock action alone sounds it. */
    step_record = keyboard_held = 1;
    active = 0;
    downs = tk_downs;
    unsigned ons = original_on, offs = original_off;
    press(10, 0, 69);
    assert(original_on == ons + 1 && tk_downs == downs + 1 && (tk_notes & (1u << 10)));
    ip_panel_off(view, 10);
    assert(!(tk_notes & (1u << 10)) && original_off == offs + 1);
    press(10, 2, 69);
    assert(original_on == ons + 2 && tk_downs == downs + 1);
    ip_panel_off(view, 10);
    /* Without KEYBOARD held the press is no keyboard note: stock alone. */
    keyboard_held = 0;
    press(10, 0, 69);
    assert(original_on == ons + 3 && tk_downs == downs + 1);
    ip_panel_off(view, 10);
    active = 1;
    step_record = 0;

    /* A TRIG press outside keyboard mode: the stock performance handler auditions the key's track. On CANOPY's track the track
     * keyboard plays it and its release ends it, and the stock action runs for neither; a track whose keys it does not play stays
     * stock. */
    active = 0;
    performance = 1;
    downs = tk_downs;
    ons = original_on;
    offs = original_off;
    press(0, 0, 60);
    assert(tk_trig_downs == 1 && tk_downs == downs && original_on == ons && (tk_notes & 1u));
    assert(ip_panel_press[0] == 0 && ip_panel_press[1] == 0 && ip_panel_press[2] == 60 &&
           ip_panel_press[3] == 88);
    ip_panel_off(view, 0);
    assert(!(tk_notes & 1u) && original_off == offs);
    press(1, 1, 60);
    assert(tk_trig_downs == 1 && original_on == ons + 1);
    ip_panel_off(view, 1);
    assert(original_off == offs + 1);
    /* Without the track keyboard's route it stays stock. */
    routed = 0;
    press(0, 0, 60);
    assert(tk_trig_downs == 1 && original_on == ons + 2);
    ip_panel_off(view, 0);
    routed = 1;
    /* A press that records stays stock: live recording records the trig. */
    live = 1;
    press(2, 0, 60);
    assert(tk_trig_downs == 1 && original_on == ons + 3);
    ip_panel_off(view, 2);
    live = 0;
    /* In retrig mode the track keyboard retriggers the track, as before. */
    *(uint32_t *)(view + 0x94) = 1;
    trig_mode = 2;
    press(3, 0, 60);
    assert(retrigs == 1 && tk_trig_downs == 1 && original_on == ons + 4);
    ip_panel_off(view, 3);
    *(uint32_t *)(view + 0x94) = 0;
    trig_mode = 0;
    /* Another caller of the note action outside keyboard mode is not a TRIG press: stock. */
    performance = 0;
    press(4, 0, 60);
    assert(tk_trig_downs == 1 && original_on == ons + 5 && original_off == offs + 4);
    ip_panel_off(view, 4);
    assert(original_off == offs + 5);
    /* A stock track whose keys the track keyboard plays (KEYS POLY or ARP on): its TRIG press sounds its chord or arp through the
     * track keyboard, not the stock one-note audition, and its release ends it. */
    performance = 1;
    trig_played |= 1u << 1;
    press(5, 1, 60);
    assert(tk_trig_downs == 2 && original_on == ons + 5 && (tk_notes & (1u << 5)));
    assert(ip_panel_press[0] == 5 && ip_panel_press[1] == 1);
    ip_panel_off(view, 5);
    assert(!(tk_notes & (1u << 5)) && original_off == offs + 5);
    trig_played = 1;
    performance = 0;
    active = 1;

    /* While a step entry holds KEYBOARD on CANOPY's track, the track keyboard keeps its focus there. */
    step_record = 1;
    press(7, 0, 60);
    active = 0;
    ip_panel_update(view);
    assert(tk_focus == 0);
    step_record = 0;
    ip_panel_update(view);
    assert(tk_focus == IP_NONE);
    active = 1;
    ip_panel_off(view, 7);

    /* Leaving keyboard mode and detaching the view cancel the track keyboard's panel notes. */
    cancels = tk_cancels;
    ip_panel_toggle(0);
    assert(!active && tk_cancels == cancels + 1);
    ip_panel_toggle(0);
    assert(active && tk_cancels == cancels + 1);
    ip_panel_detach(other, 0);
    ip_panel_detach(view, 0);
    assert(detaches == 2 && tk_cancels == cancels + 3);

    /* BUILD on an ordinary sample track uses physical notes only with KEYBOARD held. */
    selected = 1;
    active = 0;
    step_record = keyboard_held = model_step = build_keys = 1;
    step_cursor = 24;
    ip_panel_update(view);
    assert(tk_focus == 1);
    uint32_t event[8] = {0};
    unsigned before_commits = commits;
    event[3] = 0x19 + 1; /* C#4 works even when disabled on the stock layout. */
    event[4] = 1;
    assert(ip_panel_key_event(view, (uint8_t *)event) == 17);
    assert(commits == before_commits + 1 && commit_track == 1 && commit_step == 24);
    assert(commit_note == 61 && step_note(pattern, 1, 24) == 61 && step_cursor == 24);
    event[4] = 0x10;
    assert(ip_panel_key_event(view, (uint8_t *)event) == 17 && step_cursor == 25);
    assert(stock_keys == 2 && stock_resolves == 0);

    model_audition = 1;
    event[3] = 0x19 + 2; /* D4 despite a native D#4 layout. */
    event[4] = 1;
    unsigned native_before = native_downs;
    assert(ip_panel_key_event(view, (uint8_t *)event) == 17);
    assert(recorded_pitch == 62 && native_downs == native_before + 1 && (tk_notes & 4u));
    assert(commit_note == 62 && step_note(pattern, 1, 25) == 62);
    event[4] = 0x10;
    assert(ip_panel_key_event(view, (uint8_t *)event) == 17 && step_cursor == 26 && !tk_notes);

    model_audition = build_keys = 0;
    event[3] = 0x19 + 2;
    event[4] = 1;
    assert(ip_panel_key_event(view, (uint8_t *)event) == 17);
    assert(stock_resolves == 1 && step_note(pattern, 1, 26) == 63);
    event[4] = 0x10;
    assert(ip_panel_key_event(view, (uint8_t *)event) == 17 && step_cursor == 27);

    /* Fold resolves all 16 pads as notes, including a pad used as a BUILD
     * modifier in the unfolded keyboard. Native audition and capture agree. */
    fold_keys = model_audition = 1;
    event[3] = 0x19 + 15;
    event[4] = 1;
    assert(ip_panel_key_event(view, (uint8_t *)event) == 17);
    assert(stock_resolves == 1 && step_note(pattern, 1, 27) == 74 && recorded_pitch == 74);
    assert(capture_tone && (tk_notes & (1u << 15)));
    fold_keys = 0;
    event[4] = 0x10;
    assert(ip_panel_key_event(view, (uint8_t *)event) == 17 && step_cursor == 28 && !tk_notes);

    keyboard_held = 0;
    ip_panel_update(view);
    assert(tk_focus == IP_NONE);
    event[3] = 0x19 + 13;
    event[4] = 1;
    assert(ip_panel_key_event(view, (uint8_t *)event) == 17 && step_cursor == 13);
    assert(commits == before_commits + 4);
    /* Normal keyboard performance uses the mapped pitch on both rows,
     * even when the physical key would otherwise be a silent modifier. */
    step_record = model_step = 0;
    active = routed = model_split = build_keys = fold_keys = 1;
    event[3] = 0x19 + 12;
    assert(ip_panel_key_event(view, (uint8_t *)event) == 17);
    assert((tk_notes & (1u << 12)) && split_pitch == 67 && !split_tone);
    event[3] = 0x19 + 1;
    assert(ip_panel_key_event(view, (uint8_t *)event) == 17);
    assert((tk_notes & 2u) && split_pitch == 77 && split_tone);
    ip_panel_off(view, 1);
    ip_panel_off(view, 12);
    assert(!tk_notes);
    puts("ok");
    return 0;
}
