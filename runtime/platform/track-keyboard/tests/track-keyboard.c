#include "../src/track-capture.h"
#include "../src/track-record.h"
#include "../src/track-keyboard.h"
#include "../src/track-config.h"
#include "../src/track-sequence.h"
#include "../src/track-service.h"

#include <assert.h>
#include <string.h>
#include "tonnetz.h"

static uint32_t capture_mode;
extern void tk_test_capture_blocks(uint32_t now);
extern unsigned tk_test_capture_allocations;
extern bool tk_test_capture_reject_allocation;

uint32_t tk_capture_midi_mode(void)
{
    return capture_mode;
}

static unsigned pattern_length = TK_STEPS;

unsigned tk_progression_length(uint32_t pattern)
{
    (void)pattern;
    return pattern_length;
}

typedef struct {
    TkNoteEvent events[256];
    unsigned count;
} Events;

static bool sink(void *context, const TkNoteEvent *e)
{
    Events *captured = context;
    assert(captured->count < sizeof captured->events / sizeof captured->events[0]);
    captured->events[captured->count++] = *e;
    return true;
}

static void expect(const Events *e, unsigned i, bool on, unsigned pitch, unsigned lane)
{
    assert(i < e->count);
    assert(e->events[i].on == on);
    assert(e->events[i].pitch == pitch);
    assert(e->events[i].lane == lane);
}

static void direct_notes(void)
{
    Events e = {0};
    TkState s;
    tk_init(&s, sink, &e);
    tk_set_backend(&s, 3, false);
    TkParams p = tk_defaults();
    TkRecipe no_recipe = {0};
    p.poly = true;
    assert(tk_configure(&s, &p, &no_recipe));
    assert(tk_press(&s, TK_USB, 0, 60, 60, 105));
    assert(tk_press(&s, TK_DIN, 0, 60, 60, 97));
    assert(tk_press(&s, TK_PANEL, 0, 2, 64, 100));
    assert(tk_press(&s, TK_PANEL, 0, 3, 67, 91));
    assert(e.count == 3);
    expect(&e, 0, true, 60, TK_DIRECT);
    assert(e.events[0].velocity == 105);
    tk_release(&s, TK_PANEL, 0, 2);
    expect(&e, 3, false, 64, TK_DIRECT);
    tk_release(&s, TK_DIN, 0, 60);
    assert(e.count == 4);
    tk_pedal(&s, TK_USB, 0, true);
    tk_release(&s, TK_USB, 0, 60);
    assert(e.count == 4);
    tk_pedal(&s, TK_USB, 0, false);
    expect(&e, 4, false, 60, TK_DIRECT);
    assert(e.events[4].token == e.events[0].token);
    tk_panic(&s);
    expect(&e, 5, false, 67, TK_DIRECT);
    assert(e.count == 6);
}

static void live_retrigs_keep_owned_pitches(void)
{
    Events e = {0};
    TkState s;
    tk_init(&s, sink, &e);
    tk_set_backend(&s, 4, true);
    TkParams params = tk_defaults();
    const TkRecipe recipe = {0};
    params.poly = true;
    params.voices = 4;
    params.chord = TK_CHORD_MAJ;
    assert(tk_configure(&s, &params, &recipe));
    assert(tk_press(&s, TK_PANEL, 0, 2, 60, 105));
    assert(!tk_retrig_live(&s, 61));
    assert(e.count == 3);
    assert(tk_retrig_live(&s, 60));
    assert(e.count == 9 && s.key_count == 1);
    unsigned repeated = 0;
    for (unsigned i = 0; i < 3; ++i) {
        const TkNoteEvent *off = &e.events[i + 3], *on = &e.events[i + 6];
        expect(&e, i + 3, false, on->pitch, TK_DIRECT);
        expect(&e, i + 6, true, off->pitch, TK_DIRECT);
        unsigned j = 0;
        while (j < 3 && e.events[j].token != off->token)
            ++j;
        assert(j < 3 && !(repeated & (1u << j)));
        repeated |= 1u << j;
        assert(on->velocity == e.events[j].velocity && on->token != off->token);
    }
    tk_release(&s, TK_PANEL, 0, 2);
    assert(!tk_retrig_live(&s, 60));

    e.count = 0;
    params.chord = TK_CHORD_PLAY;
    assert(tk_configure(&s, &params, &recipe));
    assert(tk_press(&s, TK_USB, 0, 60, 60, 97));
    assert(tk_press(&s, TK_DIN, 0, 67, 67, 91));
    assert(tk_retrig_live(&s, 67));
    expect(&e, 2, false, 67, TK_DIRECT);
    expect(&e, 3, true, 67, TK_DIRECT);
    assert(e.count == 4 && s.key_count == 2);
    params.arp = true;
    assert(tk_configure(&s, &params, &recipe));
    unsigned before = e.count;
    assert(!tk_retrig_live(&s, 67) && e.count == before);
}

static void steal_and_strum(void)
{
    Events e = {0};
    TkState s;
    tk_init(&s, sink, &e);
    tk_set_backend(&s, 3, false);
    TkParams p = tk_defaults();
    TkRecipe no_recipe = {0};
    p.poly = true;
    assert(tk_configure(&s, &p, &no_recipe));
    for (uint8_t i = 0; i < 4; ++i)
        assert(tk_press(&s, TK_USB, 0, i, 60 + i, 100));
    expect(&e, 3, false, 60, TK_DIRECT);
    expect(&e, 4, true, 63, TK_DIRECT);
    tk_release(&s, TK_USB, 0, 0);
    assert(e.count == 5);
    tk_panic(&s);
    e.count = 0;
    p.chord = TK_CHORD_MIN;
    p.strum_ms = 60;
    assert(tk_configure(&s, &p, &no_recipe));
    assert(tk_press(&s, TK_PANEL, 0, 0, 60, 100));
    expect(&e, 0, true, 60, TK_DIRECT);
    tk_tick(&s, 29999, 0);
    assert(e.count == 1);
    tk_tick(&s, 1, 0);
    expect(&e, 1, true, 63, TK_DIRECT);
    tk_release(&s, TK_PANEL, 0, 0);
    tk_tick(&s, 60000, 0);
    assert(e.count == 4 && !e.events[2].on && !e.events[3].on);
}

static void full_pitch_pool_from_two_ports(void)
{
    Events e = {0};
    TkState s;
    tk_init(&s, sink, &e);
    tk_set_backend(&s, TK_NOTES, false);
    TkParams p = tk_defaults();
    const TkRecipe recipe = {0};
    p.poly = true;
    p.voices = TK_NOTES;
    assert(tk_configure(&s, &p, &recipe));
    for (uint8_t i = 0; i < TK_NOTES; ++i) {
        assert(tk_press(&s, TK_USB, 0, i, 48 + i, 100));
        assert(tk_press(&s, TK_DIN, 0, i, 48 + i, 90));
    }
    assert(e.count == TK_NOTES && s.key_count == TK_INPUT_KEYS);
    assert(!tk_press(&s, TK_PANEL, 0, 0, 70, 100));
    for (uint8_t i = 0; i < TK_NOTES; ++i)
        tk_release(&s, TK_USB, 0, i);
    assert(e.count == TK_NOTES);
    for (uint8_t i = 0; i < TK_NOTES; ++i)
        tk_release(&s, TK_DIN, 0, i);
    assert(e.count == 2 * TK_NOTES);
}

static void arp_timing(void)
{
    Events e = {0};
    TkState s;
    tk_init(&s, sink, &e);
    TkParams p = tk_defaults();
    TkRecipe no_recipe = {0};
    p.arp = true;
    p.octaves = 1;
    p.gate = 100;
    assert(tk_configure(&s, &p, &no_recipe));
    assert(tk_press(&s, TK_PANEL, 0, 1, 64, 94));
    assert(tk_press(&s, TK_PANEL, 0, 2, 60, 84));
    assert(tk_press(&s, TK_PANEL, 0, 3, 67, 104));
    tk_tick(&s, 0, 0);
    assert(!e.count);
    tk_tick(&s, 0, 14400);
    tk_tick(&s, 124999, 0);
    assert(e.count == 1);
    for (unsigned i = 0; i < 6; ++i)
        tk_tick(&s, i == 0 ? 1 : 125000, 0);
    const uint8_t want[] = {64, 60, 67, 76, 72, 79, 64};
    for (unsigned i = 0; i < sizeof want; ++i) {
        expect(&e, 2 * i, true, want[i], TK_ARP);
        if (i > 0) {
            expect(&e, 2 * i - 1, false, want[i - 1], TK_ARP);
            assert(e.events[2 * i - 1].token == e.events[2 * i - 2].token);
        }
    }
    tk_tick(&s, 15 * 125000, 0);
    assert(e.count == 15);
    tk_clear_source(&s, TK_PANEL, 0);
    assert(e.count == 16);
    tk_tick(&s, 1200000, 0);
    assert(e.count == 16);
}

static void late_arp_preserves_grid(void)
{
    Events e = {0};
    TkState s;
    tk_init(&s, sink, &e);
    TkParams p = tk_defaults();
    const TkRecipe recipe = {0};
    const TkSeed seed = {.count = 1, .notes = {{60, 100, 0, 0}}};
    const uint64_t ticks_per_ms = TK_TICKS_PER_QUARTER / 500u; /* 120 BPM. */
    p.arp = true;
    p.chord = TK_CHORD_MAJ;
    p.gate = 1;
    assert(tk_configure(&s, &p, &recipe));
    assert(tk_seed(&s, &seed));
    tk_tick(&s, 0, 14400);
    expect(&e, 0, true, 60, TK_ARP);
    tk_tick(&s, 127000, 0); /* Late by 2 ms, longer than the 1.25 ms gate. */
    expect(&e, 2, true, 64, TK_ARP);
    assert(s.arp_off == s.clock + TK_TICKS_PER_QUARTER / 400u);
    assert(s.next == 250u * ticks_per_ms);
    tk_tick(&s, 123000, 0);
    expect(&e, 4, true, 67, TK_ARP);
    assert(s.next == 375u * ticks_per_ms);

    tk_init(&s, sink, &e);
    e.count = 0;
    p.swing = 60;
    assert(tk_configure(&s, &p, &recipe));
    assert(tk_seed(&s, &seed));
    tk_tick(&s, 0, 14400);
    /* Miss the 150 ms and 250 ms slots. The next note lands at 400 ms;
     * the following short interval is still 100 ms. */
    tk_tick(&s, 402000, 0);
    assert(e.count == 3);
    expect(&e, 2, true, 60, TK_ARP);
    assert(s.next == 500u * ticks_per_ms);
    tk_tick(&s, 98000, 0);
    expect(&e, 4, true, 64, TK_ARP);
    assert(s.next == 650u * ticks_per_ms);
    tk_tick(&s, 252000, 0); /* Skip one short interval and resume the long swing. */
    expect(&e, 6, true, 60, TK_ARP);
    assert(s.next == 900u * ticks_per_ms);
}

static void sequence_and_learned_shape(void)
{
    Events e = {0};
    TkState s;
    tk_init(&s, sink, &e);
    tk_set_backend(&s, 4, false);
    TkParams p = tk_defaults();
    TkRecipe shape = {.count = 3, .notes = {{0, 100}, {-4, 98}, {3, 96}}};
    p.poly = true;
    p.chord = TK_CHORD_USER;
    assert(tk_configure(&s, &p, &shape));
    TkSeed seed = {.count = 1, .length_ticks = TK_TICKS_PER_QUARTER, .notes = {{62, 80, 0, 0}}};
    assert(tk_seed(&s, &seed));
    expect(&e, 0, true, 62, TK_DIRECT);
    expect(&e, 1, true, 58, TK_DIRECT);
    expect(&e, 2, true, 65, TK_DIRECT);
    tk_tick(&s, 499999, 14400);
    assert(e.count == 3);
    tk_tick(&s, 1, 0);
    assert(e.count == 6);
    assert(tk_seed(&s, &seed));
    assert(tk_seed(&s, &seed));
    assert(e.count == 15);
    tk_stop_transport(&s);
    assert(e.count == 18);
}

static void pattern_controls(void)
{
    TkTrackConfig track = {.params = tk_defaults()};
    assert(tk_set_control(&track.params, TK_CTL_OCTAVES, -3));
    assert(!tk_set_control(&track.params, TK_CTL_OCTAVES, -4));
    assert(tk_set_control(&track.params, TK_CTL_STRUM, 500));
    assert(!tk_set_control(&track.params, TK_CTL_STRUM, 501));
    assert(tk_assign_helpers(&track, 0, 0x600, 0x601, 0x600, 0));
    assert(!tk_assign_helpers(&track, 0, 0x601, 0x601, 0x601, 0));
    assert(!tk_assign_helpers(&track, 0, 0x200, 0x601, 0x600, 0x200));
    assert(track.helpers == 0x600);
    track.user.count = TK_NOTES;
    track.user.notes[0] = (TkRecipeNote){-127, 127};
    track.user.notes[TK_NOTES - 1] = (TkRecipeNote){127, 90};
    uint8_t bytes[TK_CONFIG_BYTES];
    assert(tk_config_encode(&track, bytes, sizeof bytes));
    TkTrackConfig restored = {0};
    assert(tk_config_decode(&restored, bytes, sizeof bytes));
    assert(restored.params.octaves == -3 && restored.params.strum_ms == 500);
    assert(restored.helpers == 0x600);
    assert(restored.user.notes[0].interval == -127 && restored.user.notes[0].velocity == 127);
    assert(restored.user.notes[TK_NOTES - 1].interval == 127);
    bytes[4] = 255;
    assert(!tk_config_decode(&restored, bytes, sizeof bytes));
    assert(restored.params.strum_ms == 500);
    assert(!tk_config_decode(&restored, bytes, sizeof bytes - 1));
    TkStepLocks locks = {0};
    assert(tk_set_lock(&locks, TK_CTL_CHORD, TK_CHORD_USER));
    assert(!tk_set_lock(&locks, TK_CTL_VOICES, 3));
    locks.mask |= TK_RECIPE_OVERRIDE;
    locks.user = (TkRecipe){.count = 1, .notes = {{7, 95}}};
    TkParams effective;
    TkRecipe recipe;
    assert(tk_resolve_step(&track, &locks, &effective, &recipe));
    assert(effective.chord == TK_CHORD_USER && recipe.count == 1 && recipe.notes[0].interval == 7);
    tk_clear_lock(&locks, TK_CTL_CHORD);
    assert(tk_resolve_step(&track, &locks, &effective, &recipe));
    assert(effective.chord == TK_CHORD_PLAY && track.user.count == TK_NOTES);
}

static bool track_sink(void *context, uint8_t track, const TkNoteEvent *e)
{
    assert(track == 0);
    return sink(context, e);
}

static void service_ownership(void)
{
    TkPattern pattern;
    Events e = {0};
    tk_pattern_init(&pattern);
    tk_service_edit_pattern(&pattern);
    assert(!tk_trig_ready(0));
    TkTrackBackend backend = {.output = track_sink, .context = &e, .voices = 4};
    assert(tk_service_set_backend(0, &backend));
    assert(tk_trig_ready(0));
    assert(tk_trig_write(0, TK_CTL_ARP, 1));
    assert(tk_trig_lock_write(0, 5, TK_CTL_GATE, 100, false));
    TkParams p;
    uint16_t locks;
    assert(tk_trig_lock_display(0, 5, &p, &locks));
    assert(p.gate == 100 && locks == (1u << TK_CTL_GATE));
    assert(tk_trig_display(0, &p) && p.gate == 50);
    TkSeed seed = {.count = 3, .notes = {{60, 100, 0, 0}, {64, 90, 0, 0}, {67, 95, 0, 0}}};
    tk_service_play_pattern(&pattern);
    assert(tk_service_seed(0, 5, &seed));
    tk_service_tick(0, 14400);
    expect(&e, 0, true, 60, TK_ARP);
    uint32_t token;
    assert(tk_trig_arp_pitch(0, &token) == 60 && token == e.events[0].token);
    assert(tk_service_press(0, TK_PANEL, 0, 1, 71, 100));
    tk_service_tick(0, 0);
    expect(&e, 1, false, 60, TK_ARP);
    expect(&e, 2, true, 71, TK_ARP);
    assert(tk_trig_arp_pitch(0, &token) == 71 && token == e.events[2].token);
    tk_service_tick(125000, 0);
    tk_service_release(0, TK_PANEL, 0, 1);
    unsigned resume = e.count;
    tk_service_tick(125000, 0);
    expect(&e, resume, true, 67, TK_ARP); /* The overridden E still advanced the arp. */
    assert(tk_trig_arp_pitch(0, &token) == 67 && token == e.events[resume].token);
    assert(e.events[0].token & 0x80000000u);
    assert(!(e.events[2].token & 0x80000000u));

    TkNotesDraft draft;
    assert(tk_notes_open(0, 5, true, &draft));
    tk_notes_learn(&draft);
    assert(tk_notes_append(&draft, 64, 90));
    assert(tk_notes_append(&draft, 60, 84));
    assert(tk_notes_commit(&draft));
    assert(tk_trig_lock_display(0, 5, &p, &locks));
    assert(p.chord == TK_CHORD_USER && (locks & TK_RECIPE_OVERRIDE));
    assert(tk_notes_open(0, 5, true, &draft) && draft.recipe.notes[1].interval == -4);
    tk_service_edit_pattern(&pattern);
    assert(!tk_notes_commit(&draft));

    tk_service_stop();
    assert(tk_trig_arp_pitch(0, &token) == -1);
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(0, NULL));
}

static void chord_display(void)
{
    /* The KEYS page's keyboard shows every note of a chord the backend plays as copies of one voice (finding 375), not only the note
     * that carries the copies. */
    static TkPattern pattern;
    Events e = {0};
    tk_pattern_init(&pattern);
    tk_service_edit_pattern(&pattern);
    tk_service_play_pattern(&pattern);
    TkTrackBackend backend = {.output = track_sink, .context = &e, .voices = 4};
    assert(tk_service_set_backend(0, &backend));
    tk_service_set_copies(0, TK_COPIES);
    assert(tk_trig_write(0, TK_CTL_POLY, 1));
    assert(tk_trig_write(0, TK_CTL_CHORD, TK_CHORD_MAJ));
    assert(tk_service_press(0, TK_PANEL, 0, 1, 62, 100)); /* D major: D, F sharp, A */
    assert(e.count == 1 && e.events[0].copies == 2);
    uint16_t held;
    assert(tk_trig_pitch_display(0, &held) == ((1u << 2) | (1u << 6) | (1u << 9)));
    assert(held == 1u << 2);
    tk_service_release(0, TK_PANEL, 0, 1);
    assert(tk_trig_pitch_display(0, &held) == 0 && held == 0);
    /* Without copies every note has a voice of its own: the same three classes. */
    tk_service_set_copies(0, 0);
    e.count = 0;
    assert(tk_service_press(0, TK_PANEL, 0, 1, 62, 100));
    assert(e.count == 3 && e.events[0].copies == 0);
    assert(tk_trig_pitch_display(0, &held) == ((1u << 2) | (1u << 6) | (1u << 9)));
    tk_service_release(0, TK_PANEL, 0, 1);
    tk_service_stop();
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(0, NULL));
}

static bool per_track_sink(void *context, uint8_t track, const TkNoteEvent *e)
{
    return sink((Events *)context + track, e);
}

static void manual_retrig_owns_arp_output(void)
{
    static TkPattern pattern;
    Events tracks[2] = {0};
    const TkTrackBackend backend = {.output = per_track_sink, .context = tracks, .voices = 4};
    const TkSeed seed = {.count = 3, .notes = {{60, 100, 0, 0}, {64, 90, 0, 0}, {67, 95, 0, 0}}};
    tk_pattern_init(&pattern);
    tk_service_edit_pattern(&pattern);
    tk_service_play_pattern(&pattern);
    for (uint8_t track = 0; track < 2; ++track) {
        assert(tk_service_set_backend(track, &backend));
        assert(tk_trig_write(track, TK_CTL_ARP, 1));
        assert(tk_service_seed(track, 0, &seed));
    }
    tk_service_tick(0, 14400);
    expect(&tracks[0], 0, true, 60, TK_ARP);
    expect(&tracks[1], 0, true, 60, TK_ARP);
    tk_service_manual_retrig(0, true);
    expect(&tracks[0], 1, false, 60, TK_ARP);
    assert(tracks[0].events[1].token == tracks[0].events[0].token);
    uint32_t token;
    assert(tk_trig_arp_pitch(0, &token) == -1);
    tk_service_tick(125000, 0);
    assert(tracks[0].count == 2);
    expect(&tracks[1], 2, true, 64, TK_ARP);
    tk_service_manual_retrig(0, false);
    assert(tracks[0].count == 2);
    tk_service_tick(125000, 0);
    expect(&tracks[0], 2, true, 67, TK_ARP);
    expect(&tracks[1], 4, true, 67, TK_ARP);

    tk_service_manual_retrig(0, true);
    assert(tk_trig_write(0, TK_CTL_ARP, 0));
    assert(tk_trig_write(0, TK_CTL_POLY, 1));
    assert(tk_service_press(0, TK_USB, 0, 70, 70, 100));
    expect(&tracks[0], 4, true, 70, TK_DIRECT);
    tk_service_release(0, TK_USB, 0, 70);
    expect(&tracks[0], 5, false, 70, TK_DIRECT);
    tk_service_manual_retrig(0, false);
    tk_service_stop();
    tk_service_edit_pattern(NULL);
    for (uint8_t track = 0; track < 2; ++track)
        assert(tk_service_set_backend(track, NULL));
}

static void active_traversal_edits(void)
{
    static TkPattern pattern;
    for (unsigned sequenced = 0; sequenced < 2; ++sequenced) {
        Events e = {0};
        TkTrackBackend backend = {.output = track_sink, .context = &e, .voices = 4};
        tk_pattern_init(&pattern);
        tk_service_edit_pattern(&pattern);
        assert(tk_service_set_backend(0, &backend));
        assert(tk_trig_write(0, TK_CTL_ARP, 1));
        assert(tk_trig_write(0, TK_CTL_OCTAVES, -1));
        if (sequenced) {
            const TkSeed seed = {.count = 2, .notes = {{60, 100, 0, 0}, {64, 100, 0, 0}}};
            tk_service_play_pattern(&pattern);
            assert(tk_service_seed(0, 5, &seed));
        } else {
            assert(tk_service_press(0, TK_USB, 0, 60, 60, 100));
            assert(tk_service_press(0, TK_USB, 0, 64, 64, 100));
        }
        tk_service_tick(0, 14400);
        expect(&e, 0, true, 60, TK_ARP);
        tk_service_tick(125000, 0);
        expect(&e, 2, true, 64, TK_ARP);
        tk_service_tick(125000, 0);
        expect(&e, 4, true, 48, TK_ARP);
        assert(tk_trig_write(0, TK_CTL_OCTAVES, 0));
        assert(tk_trig_write(0, TK_CTL_ORDER, TK_ORDER_DOWN));
        assert(tk_trig_write(0, TK_CTL_RATE, 3)); /* 1/4 instead of 1/16 */
        tk_service_tick(62499, 0);
        assert(e.count == 5);
        tk_service_tick(1, 0);
        expect(&e, 5, false, 48, TK_ARP);
        assert(e.events[4].token == e.events[5].token);
        tk_service_tick(62500, 0);
        expect(&e, 6, true, 60, TK_ARP);
        tk_service_tick(249999, 0);
        assert(e.count == 7);
        tk_service_tick(1, 0);
        expect(&e, 7, false, 60, TK_ARP);
        tk_service_stop();
        tk_service_edit_pattern(NULL);
        assert(tk_service_set_backend(0, NULL));
    }
}

static void traversal_edits_keep_active_locks(void)
{
    static TkPattern pattern;
    Events e = {0};
    TkTrackBackend backend = {.output = track_sink, .context = &e, .voices = 4};
    const TkSeed seed = {.count = 2, .notes = {{60, 100, 0, 0}, {64, 100, 0, 0}}};
    tk_pattern_init(&pattern);
    tk_service_edit_pattern(&pattern);
    assert(tk_service_set_backend(0, &backend));
    assert(tk_trig_write(0, TK_CTL_ARP, 1));
    assert(tk_trig_lock_write(0, 5, TK_CTL_RATE, tk_defaults().rate, false));
    assert(tk_trig_lock_write(0, 5, TK_CTL_ORDER, TK_ORDER_PLAY, false));
    assert(tk_trig_lock_write(0, 5, TK_CTL_OCTAVES, -1, false));
    tk_service_play_pattern(&pattern);
    assert(tk_service_seed(0, 5, &seed));
    expect(&e, 0, true, 60, TK_ARP);
    assert(tk_trig_write(0, TK_CTL_RATE, 3));
    assert(tk_trig_write(0, TK_CTL_ORDER, TK_ORDER_UP));
    assert(tk_trig_write(0, TK_CTL_OCTAVES, 0));
    tk_service_tick(125000, 14400);
    expect(&e, 2, true, 64, TK_ARP);
    tk_service_tick(125000, 0);
    expect(&e, 4, true, 48, TK_ARP);
    assert(tk_service_seed(0, 6, &seed));
    expect(&e, 6, true, 60, TK_ARP);
    tk_service_tick(249999, 0);
    assert(e.count == 7);
    tk_service_tick(1, 0);
    expect(&e, 7, false, 60, TK_ARP);

    /* PLAY locked on step 5 must bypass a selected rhythm, even while the
     * preset changes. A PATT lock on step 6 can recall it over DOWN. */
    TkPerformance phrase = {.pattern = TK_PATTERN_PULSE};
    assert(tk_trig_performance(0, &phrase, true));
    TkParams shown;
    uint16_t locks;
    assert(tk_trig_lock_display(0, 5, &shown, &locks) && shown.order == TK_ORDER_PLAY);
    assert(tk_trig_lock_display(0, 6, &shown, &locks) && shown.order == TK_ORDER_PATTERN);
    e.count = 0;
    assert(tk_service_seed(0, 5, &seed));
    expect(&e, 0, true, 60, TK_ARP);
    assert(e.count == 1);
    phrase.pattern = TK_PATTERN_POCKET;
    assert(tk_trig_performance(0, &phrase, true));
    tk_service_pattern_mod(0, 1);
    tk_service_tick(125000, 14400);
    expect(&e, 2, true, 64, TK_ARP);
    tk_service_pattern_mod(0, 0);
    assert(tk_trig_write(0, TK_CTL_ORDER, TK_ORDER_DOWN));
    assert(tk_trig_lock_write(0, 6, TK_CTL_ORDER, TK_ORDER_PATTERN, false));
    assert(tk_trig_lock_display(0, 6, &shown, &locks) && shown.order == TK_ORDER_PATTERN);
    assert(tk_service_seed(0, 6, &seed));
    expect(&e, 4, true, 60, TK_ARP);
    expect(&e, 5, true, 64, TK_ARP);
    assert(tk_trig_write(0, TK_CTL_ORDER, TK_ORDER_UP));
    assert(tk_trig_lock_write(0, 6, TK_CTL_ORDER, 0, true));
    assert(tk_trig_lock_display(0, 6, &shown, &locks) && shown.order == TK_ORDER_UP);
    tk_service_stop();
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(0, NULL));
}

static void selector_retains_common_pitches(void)
{
    static TkPattern pattern;
    Events e = {0};
    tk_pattern_init(&pattern);
    tk_service_edit_pattern(&pattern);
    TkTrackBackend backend = {.output = track_sink, .context = &e, .voices = 4};
    assert(tk_service_set_backend(0, &backend));
    assert(tk_trig_write(0, TK_CTL_POLY, 1));
    assert(tk_trig_write(0, TK_CTL_CHORD, TK_CHORD_MAJ));
    assert(tk_service_write_selector(0, 3, -1));
    int8_t octave, channel;
    assert(tk_service_selector(0, true, &octave, &channel) && octave == 3 && channel == -1);
    assert(tk_service_press(0, TK_USB, 0, 60, 60, 96));
    expect(&e, 0, true, 60, TK_DIRECT);
    expect(&e, 1, true, 64, TK_DIRECT);
    expect(&e, 2, true, 67, TK_DIRECT);
    tk_service_select_chord(0, TK_CHORD_MIN);
    expect(&e, 3, false, 64, TK_DIRECT);
    expect(&e, 4, true, 63, TK_DIRECT);
    assert(e.count == 5 && pattern.tracks[0].params.chord == TK_CHORD_MIN);
    tk_service_release(0, TK_USB, 0, 60);
    assert(e.count == 8);
    assert(tk_trig_write(0, TK_CTL_CHORD, TK_CHORD_PLAY));
    assert(tk_service_selector(0, true, &octave, &channel) && octave == -1 && channel == -1);
    assert(tk_service_selector(0, false, &octave, &channel) && octave == 3 && channel == -1);
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(0, NULL));
}

static void pattern_switch_keeps_held_keys(void)
{
    static TkPattern first, second, bypass;
    tk_pattern_init(&first);
    tk_pattern_init(&second);
    tk_pattern_init(&bypass);
    first.tracks[0].params.poly = 1;
    second.tracks[0].params.poly = 1;
    Events e = {0};
    const TkTrackBackend backend = {.output = track_sink, .context = &e, .voices = 4};
    tk_service_edit_pattern(&first);
    assert(tk_service_set_backend(0, &backend));
    tk_service_play_pattern(&first);
    assert(tk_service_press(0, TK_USB, 0, 60, 60, 100));
    expect(&e, 0, true, 60, TK_DIRECT);
    tk_service_play_pattern(&second);
    assert(e.count == 1);
    tk_service_play_pattern(&bypass);
    expect(&e, 1, false, 60, TK_DIRECT);
    tk_service_play_pattern(&second);
    expect(&e, 2, true, 60, TK_DIRECT);
    tk_service_release(0, TK_USB, 0, 60);
    expect(&e, 3, false, 60, TK_DIRECT);
    tk_service_stop();
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(0, NULL));
}

static void pattern_roundtrip(void)
{
    static TkPattern original, decoded;
    tk_pattern_init(&original);
    original.tracks[2].params.arp = 1;
    original.tracks[2].params.rate = TK_RATE_5Q;
    original.tracks[2].selector_channel = 15;
    original.tracks[2].canopy_mix = 76;
    original.tracks[2].override = true;
    original.seeds[8] = (TkPatternSeed){.index = 300,
                                        .seed = {.count = 3,
                                                 .notes = {{60, 102, 0, UINT64_C(32098765000)},
                                                           {67, 64, 231, 0},
                                                           {64, 111, 26043, UINT64_C(123456789)}}}};
    original.steps[0].index = 300;
    assert(tk_set_lock(&original.steps[0].locks, TK_CTL_CHORD, TK_CHORD_USER));
    original.steps[0].locks.mask |= TK_RECIPE_OVERRIDE;
    original.steps[0].locks.user = (TkRecipe){.count = 2, .notes = {{0, 71}, {-8, 111}}};
    original.steps[59].index = TK_TRACKS * TK_STEPS;
    assert(tk_set_lock(&original.steps[59].locks, TK_CTL_OCTAVES, -2));
    uint8_t data[16 + TK_TRACKS * TK_CONFIG_BYTES + 2 * 64];
    size_t size = tk_pattern_encoded_size(&original);
    assert(size <= sizeof data && tk_pattern_encode(&original, data, size));
    uint8_t scratch[sizeof data + 1];
    memset(scratch, 0xa5, sizeof scratch);
    assert(tk_pattern_encode_into(&original, scratch, sizeof scratch) == size);
    assert(!memcmp(scratch, data, size) && scratch[size] == 0xa5);
    memset(scratch, 0xa5, sizeof scratch);
    assert(!tk_pattern_encode_into(&original, scratch, size - 1));
    assert(memcmp(scratch, "TKPT", 4) && scratch[size - 1] == 0xa5);
    assert(tk_pattern_decode(&decoded, data, size));
    assert(decoded.tracks[2].params.arp == 1 && decoded.tracks[2].params.rate == TK_RATE_5Q);
    assert(decoded.tracks[2].selector_channel == 15 && decoded.tracks[2].override);
    assert(decoded.tracks[2].canopy_mix == 76 && decoded.tracks[0].selector_octave == -1);
    assert(decoded.seeds[0].seed.notes[2].pitch == 64 &&
           decoded.seeds[0].seed.notes[2].delay_us == 26043 &&
           decoded.seeds[0].seed.notes[0].gate_ticks == UINT64_C(32098765000));
    assert(decoded.steps[1].index == original.steps[59].index);
    assert(decoded.steps[1].locks.values[TK_CTL_OCTAVES] == -2);
    assert(decoded.steps[0].locks.user.notes[1].interval == -8);

    /* A valid checksum with a later invalid seed must preserve the entire destination. */
    memcpy(scratch, data, size);
    size_t seed = TK_PATTERN_HEADER + TK_CONFIG_V2_BYTES + 2 * 64;
    scratch[seed + 4] = 0; /* First note's velocity. */
    uint32_t hash = 2166136261u;
    for (size_t i = 12; i < size; ++i)
        hash = (hash ^ scratch[i]) * 16777619u;
    for (unsigned i = 0; i < 4; ++i)
        scratch[8 + i] = (uint8_t)(hash >> (24 - 8 * i));
    assert(!tk_pattern_decode(&decoded, scratch, size));
    assert(tk_pattern_encode(&decoded, scratch, size) && !memcmp(scratch, data, size));

    data[size - 14] ^= 1;
    assert(!tk_pattern_decode(&decoded, data, size));
    assert(decoded.steps[1].locks.values[TK_CTL_OCTAVES] == -2);
    original.steps[59].index = 300;
    assert(!tk_pattern_encode(&original, data, size));
    assert(!tk_pattern_decode(&decoded, data, size));

    tk_pattern_init(&original);
    assert(tk_pattern_encode_into(&original, scratch, TK_PATTERN_HEADER) == TK_PATTERN_HEADER);
    assert(tk_pattern_decode(&decoded, scratch, TK_PATTERN_HEADER));
    assert(tk_pattern_encoded_size(&decoded) == TK_PATTERN_HEADER);
}

static void chord_memory_persists_with_track(void)
{
    static TkPattern source, decoded;
    uint8_t data[TK_PATTERN_HEADER + 2 * TK_CONFIG_BYTES];
    tk_pattern_init(&source);
    source.tracks[0].params.chord = TK_CHORD_BUILD;
    source.tracks[0].build.type = TK_BUILD_MIN;

    /* A pattern with BUILD settings but no memories is still readable as v3. */
    size_t original_size = tk_pattern_encoded_size(&source);
    assert(tk_pattern_encode(&source, data, original_size));
    assert(data[4] == 3);
    assert(tk_pattern_decode(&decoded, data, original_size));
    assert(decoded.tracks[0].build.type == TK_BUILD_MIN);
    assert(!tk_config_has_memories(&decoded.tracks[0]));

    /* A late track using only memories must survive even after an earlier BUILD track. */
    TkTrackConfig *memory_track = &source.tracks[TK_TRACKS - 1];
    memory_track->memory[0] = (TkChordMemory){.count = 3, .intervals = {0, 3, 7}};
    memory_track->memory[3] = (TkChordMemory){.count = 4, .intervals = {-12, 0, 7, 16}};
    memory_track->selected_memory = 4;
    size_t size = tk_pattern_encoded_size(&source);
    assert(size <= sizeof data && tk_pattern_encode(&source, data, size));
    assert(tk_pattern_decode(&decoded, data, size));
    const TkTrackConfig *restored = &decoded.tracks[TK_TRACKS - 1];
    assert(restored->selected_memory == 4 && restored->memory[0].intervals[1] == 3);
    assert(restored->memory[3].count == 4 && restored->memory[3].intervals[0] == -12 &&
           restored->memory[3].intervals[3] == 16);
    assert(!restored->memory[1].count && decoded.tracks[0].build.type == TK_BUILD_MIN);
    assert(tk_pattern_has_track(&decoded, TK_TRACKS - 1));
    assert(tk_pattern_copy_track(&decoded, 1, &decoded, TK_TRACKS - 1));
    assert(decoded.tracks[1].selected_memory == 4 &&
           decoded.tracks[1].memory[3].intervals[0] == -12);
    assert(tk_pattern_copy_track(&decoded, 1, NULL, 0));
    assert(!tk_pattern_has_track(&decoded, 1));

    memory_track->selected_memory = 2;
    assert(!tk_pattern_encode(&source, data, size));

    *memory_track = tk_track_defaults();
    assert(tk_pattern_encoded_size(&source) == original_size);
    assert(tk_pattern_encode(&source, data, original_size));
    assert(tk_pattern_decode(&decoded, data, original_size));
    assert(!tk_pattern_has_track(&decoded, TK_TRACKS - 1));
}

static void copy_track_attachment(void)
{
    static TkPattern source, target;
    tk_pattern_init(&source);
    tk_pattern_init(&target);
    source.tracks[4].params.arp = 1;
    source.tracks[4].selector_octave = 3;
    source.steps[1].index = 4 * TK_STEPS + 128;
    assert(tk_set_lock(&source.steps[1].locks, TK_CTL_CHORD, TK_CHORD_MIN));
    const TkSeed recipe = {.count = 2, .notes = {{60, 99, 0, 1000}, {63, 91, 100, 2000}}};
    assert(tk_pattern_set_seed(&source, 4, 0, &recipe));
    target.tracks[0].params.poly = 1;
    target.steps[7].index = 2 * TK_STEPS + 1;
    assert(tk_set_lock(&target.steps[7].locks, TK_CTL_GATE, 62));
    assert(tk_pattern_has_track(&source, 4));
    assert(tk_pattern_copy_track(&target, 2, &source, 4));
    assert(target.tracks[0].params.poly == 1 && target.tracks[2].params.arp == 1);
    assert(target.tracks[2].selector_octave == 3);
    assert(target.steps[0].index == 2 * TK_STEPS + 128);
    assert(target.steps[0].locks.values[TK_CTL_CHORD] == TK_CHORD_MIN);
    assert(target.steps[7].index == 0);
    assert(tk_pattern_seed(&target, 2, 0)->notes[0].velocity == 99);
    assert(tk_pattern_copy_track(&target, 1, &target, 2));
    assert(tk_pattern_has_track(&target, 1) && tk_pattern_has_track(&target, 2));
    assert(tk_pattern_seed(&target, 1, 0)->notes[1].delay_us == 100);
    assert(tk_pattern_copy_track(&target, 2, NULL, 0));
    assert(!tk_pattern_has_track(&target, 2) && tk_pattern_has_track(&target, 1));

    /* An unavailable lock slot refuses the transfer before altering tracks. */
    for (unsigned i = 0; i < TK_LOCKED_STEPS; ++i)
        target.steps[i].index = (uint16_t)(i + 1);
    assert(!tk_pattern_can_copy_track(&target, 2, &source, 4));
    assert(!tk_pattern_copy_track(&target, 2, &source, 4));
    assert(!tk_pattern_has_track(&target, 2) && target.tracks[0].params.poly == 1);

    tk_pattern_init(&target);
    for (uint8_t step = 0; step < TK_RECORDED_STEPS; ++step)
        assert(tk_pattern_set_seed(&target, 0, step, &recipe));
    assert(!tk_pattern_can_copy_track(&target, 2, &source, 4));
    assert(!tk_pattern_copy_track(&target, 2, &source, 4));
    assert(!tk_pattern_has_track(&target, 2));
    assert(tk_pattern_set_seed(&target, 0, TK_RECORDED_STEPS - 1, NULL));
    assert(tk_pattern_can_copy_track(&target, 2, &source, 4));
    assert(tk_pattern_copy_track(&target, 2, &source, 4));
    assert(tk_pattern_seed(&target, 2, 0));
}

/* Give an edited pattern record its checksum again. */
static void pattern_rehash(uint8_t *bytes, size_t size)
{
    uint32_t hash = 2166136261u;
    for (size_t i = 12; i < size; ++i)
        hash = (hash ^ bytes[i]) * 16777619u;
    for (unsigned i = 0; i < 4; ++i)
        bytes[8 + i] = (uint8_t)(hash >> (24 - 8 * i));
}

static void pattern_record_versions(void)
{
    /* V1 has a 12-byte header and all 16 TKEY rows, without the selector trailer. */
    uint8_t bytes[12 + TK_TRACKS * TK_CONFIG_V1_BYTES] = "TKPT\1";
    for (unsigned i = 0; i < TK_TRACKS; ++i) {
        uint8_t *row = bytes + 12 + i * TK_CONFIG_V1_BYTES;
        memcpy(row, "TKEY\1", 5);
        row[15] = 50 + i; /* gate */
        row[17] = 9;      /* rate */
        row[19] = 3;      /* played octave */
        row[21] = 50;     /* swing */
        row[31] = 4;      /* voices */
    }
    pattern_rehash(bytes, sizeof bytes);
    static TkPattern live, before, other;
    assert(tk_pattern_decode(&live, bytes, sizeof bytes));
    for (unsigned i = 0; i < TK_TRACKS; ++i) {
        assert(live.tracks[i].params.gate == 50 + i);
        assert(live.tracks[i].selector_octave == -1 && live.tracks[i].selector_channel == -1);
    }

    /* Change only the version of otherwise valid sparse and performance records. */
    memcpy(&before, &live, sizeof live);
    tk_pattern_init(&other);
    const uint8_t unsupported[] = {0, 9};
    for (unsigned i = 0; i < sizeof unsupported; ++i) {
        other.tracks[0].performance.lead = i ? 2 : 0;
        size_t size = tk_pattern_encode_into(&other, bytes, sizeof bytes);
        assert(size);
        bytes[4] = unsupported[i];
        assert(!tk_pattern_decode(&live, bytes, size));
        assert(!memcmp(&before, &live, sizeof live));
    }
}

static void pattern_progression_roundtrip(void)
{
    static TkPattern source, destination;
    static uint8_t record[TK_NATIVE_RECORD_BYTES];
    uint8_t bytes[TK_NATIVE_TAIL_PAYLOAD];
    const TkChordMemory minor_seventh = {.count = 4, .intervals = {0, 3, 7, 10}};
    const TkChordMemory inversion = {.count = 3, .intervals = {-5, 0, 4}};
    tk_pattern_init(&source);
    tk_pattern_init(&destination);
    source.tracks[4].params.chord = TK_CHORD_PROG;
    assert(tk_pattern_set_chord(&source, 24, 7, &inversion));
    assert(tk_pattern_set_chord(&source, 8, 2, &minor_seventh));
    assert(!tk_pattern_chord_at(&source, 7));
    assert(!tk_pattern_chord_exact(&source, 23));
    assert(tk_pattern_chord_exact(&source, 8)->root == 2);
    assert(tk_pattern_chord_at(&source, 23)->voicing.intervals[1] == 3);
    assert(tk_pattern_chord_at(&source, 127)->voicing.intervals[0] == -5);

    assert(tk_pattern_copy_track(&destination, 2, &source, 4));
    assert(destination.tracks[2].params.chord == TK_CHORD_PROG && !destination.chord_count);
    size_t size = tk_pattern_encoded_size(&destination);
    assert(size < sizeof bytes && tk_pattern_encode(&destination, bytes, size));
    tk_pattern_init(&destination);
    assert(tk_pattern_decode(&destination, bytes, size));
    assert(destination.tracks[2].params.chord == TK_CHORD_PROG && !destination.chord_count);

    /* Even a full progression and a following track fit alongside populated native locks. */
    for (uint8_t step = 48; step < 48 + TK_PATTERN_CHORDS - 2; ++step)
        assert(tk_pattern_set_chord(&source, step, 0, &minor_seventh));
    assert(!tk_pattern_set_chord(&source, 127, 0, &minor_seventh));
    /* A root is one of the twelve notes: a pitch is refused, and the chord there stays. */
    assert(!tk_pattern_set_chord(&source, 24, 12, &inversion));
    assert(tk_pattern_chord_exact(&source, 24)->root == 7);
    size = tk_pattern_encoded_size(&source);
    assert(size <= sizeof bytes && tk_pattern_encode(&source, bytes, size));
    memset(record, 0, sizeof record);
    assert(tk_record_write(record, bytes, size));
    memset(bytes, 0, sizeof bytes);
    assert(tk_record_read(record, bytes, sizeof bytes) == size);
    assert(tk_pattern_decode(&destination, bytes, size));
    assert(destination.chord_count == TK_PATTERN_CHORDS);
    assert(destination.tracks[4].params.chord == TK_CHORD_PROG);
    assert(tk_pattern_chord_exact(&destination, 24)->voicing.intervals[0] == -5);
    assert(tk_pattern_chord_at(&destination, 61)->root == 0);

    /* The root's byte is a pitch of its note, here in the octave of middle C. A record
     * that holds another octave gives the same note, and one that holds no pitch fails. */
    uint8_t *second = bytes + size - (TK_PATTERN_CHORDS - 1) * TK_PATTERN_CHORD_BYTES;
    assert(second[0] == 24 && second[1] == 67);
    second[1] = 31;
    pattern_rehash(bytes, size);
    assert(tk_pattern_decode(&destination, bytes, size));
    assert(tk_pattern_chord_exact(&destination, 24)->root == 7);
    second[1] = 128;
    pattern_rehash(bytes, size);
    assert(!tk_pattern_decode(&destination, bytes, size));
    second[1] = 67;

    /* A record with a good checksum but repeated changes fails before replacing live data. */
    bytes[size - TK_PATTERN_CHORD_BYTES] = 60;
    pattern_rehash(bytes, size);
    assert(!tk_pattern_decode(&destination, bytes, size));
    assert(tk_pattern_chord_exact(&destination, 61)->root == 0);
    assert(tk_pattern_set_chord(&destination, 24, 0, NULL));
    assert(!tk_pattern_chord_exact(&destination, 24));
    assert(tk_pattern_chord_at(&destination, 24)->root == 2);
    assert(tk_pattern_set_chord(&destination, 127, 5, &minor_seventh));
    assert(tk_pattern_chord_at(&destination, 127)->root == 5);
}

/* Builds from before the root lost its octave read a chord only if all its notes are MIDI
 * pitches from the stored root, so a wide voicing moves that byte to an octave where they are. */
static void pattern_chord_root_octave(void)
{
    static TkPattern pattern;
    uint8_t bytes[TK_NATIVE_TAIL_PAYLOAD];
    const TkChordMemory high = {.count = 2, .intervals = {0, 60}};
    const TkChordMemory low = {.count = 2, .intervals = {-70, 0}};
    tk_pattern_init(&pattern);
    assert(tk_pattern_set_chord(&pattern, 0, 11, &high));
    assert(tk_pattern_set_chord(&pattern, 8, 0, &low));
    size_t size = tk_pattern_encoded_size(&pattern);
    assert(size <= sizeof bytes && tk_pattern_encode(&pattern, bytes, size));
    const uint8_t *chords = bytes + size - 2 * TK_PATTERN_CHORD_BYTES;
    assert(chords[0] == 0 && chords[1] == 59);
    assert(chords[TK_PATTERN_CHORD_BYTES] == 8 && chords[TK_PATTERN_CHORD_BYTES + 1] == 72);
    tk_pattern_init(&pattern);
    assert(tk_pattern_decode(&pattern, bytes, size));
    assert(pattern.chords[0].root == 11 && pattern.chords[1].root == 0);
    assert(pattern.chords[0].voicing.intervals[1] == 60);
    assert(pattern.chords[1].voicing.intervals[0] == -70);
}

static void copy_step_attachment(void)
{
    static TkPattern pattern;
    tk_pattern_init(&pattern);
    TkStepAttachment source = {
        .seed = {.count = 2, .notes = {{60, 99, 0, 1000}, {65, 83, 27, 3000}}}};
    assert(tk_set_lock(&source.locks, TK_CTL_CHORD, TK_CHORD_MIN));
    assert(tk_pattern_set_attachment(&pattern, 1, 127, &source));
    TkStepAttachment copy;
    assert(tk_pattern_step_attachment(&pattern, 1, 127, &copy));
    assert(tk_pattern_set_attachment(&pattern, 4, 0, &copy));
    assert(tk_pattern_set_attachment(&pattern, 1, 127, NULL));
    assert(!tk_pattern_step_attachment(&pattern, 1, 127, &copy));
    assert(tk_pattern_step_attachment(&pattern, 4, 0, &copy));
    assert(copy.locks.values[TK_CTL_CHORD] == TK_CHORD_MIN);
    assert(copy.seed.notes[1].pitch == 65 && copy.seed.notes[1].gate_ticks == 3000);

    /* The lock and seed move together, so a full seed array keeps the old lock. */
    TkStepAttachment previous = {0};
    assert(tk_set_lock(&previous.locks, TK_CTL_GATE, 70));
    assert(tk_pattern_set_attachment(&pattern, 5, 6, &previous));
    for (unsigned i = 0; i < TK_RECORDED_STEPS; ++i)
        pattern.seeds[i].index = (uint16_t)(i + 1);
    assert(!tk_pattern_set_attachment(&pattern, 5, 6, &source));
    assert(tk_pattern_step_attachment(&pattern, 5, 6, &copy));
    assert(!copy.seed.count && copy.locks.values[TK_CTL_GATE] == 70);

    /* A later target can free the slot an earlier destination needs. */
    const int32_t moving[] = {50, 0};
    const TkStepAttachment empty = {0};
    const TkStepAttachment values[] = {source, empty};
    bool changed;
    assert(tk_pattern_attach_batch(&pattern, 0, moving, 2, values, false, &changed) ==
           TK_ATTACH_OK);
    assert(changed && !tk_pattern_seed(&pattern, 0, 50));
    assert(tk_pattern_attach_batch(&pattern, 0, moving, 2, values, true, &changed) == TK_ATTACH_OK);
    assert(!tk_pattern_seed(&pattern, 0, 0));
    assert(tk_pattern_seed(&pattern, 0, 50)->notes[1].gate_ticks == 3000);

    const int32_t overlapping[] = {50, 50};
    assert(tk_pattern_attach_batch(&pattern, 0, overlapping, 2, values, true, &changed) ==
           TK_ATTACH_INVALID);
    assert(tk_pattern_seed(&pattern, 0, 50)->notes[1].gate_ticks == 3000);
}

static void native_record_roundtrip(void)
{
    static uint8_t record[TK_NATIVE_RECORD_BYTES];
    enum { SIZE = TK_NATIVE_TAIL_PAYLOAD + 329 };
    uint8_t bytes[SIZE], decoded[SIZE];
    for (unsigned i = 0; i < SIZE; ++i)
        bytes[i] = (uint8_t)(i * 11u);
    uint8_t *native_locks = record + TK_NATIVE_LOCKS_OFFSET;
    for (unsigned slot = 0; slot < TK_NATIVE_LOCKS; ++slot)
        memset(native_locks + slot * TK_NATIVE_LOCK_STRIDE, 0x11, TK_NATIVE_LOCK_STRIDE);
    const unsigned free_slots[] = {10, 74};
    native_locks[free_slots[0] * TK_NATIVE_LOCK_STRIDE] = 0xff;
    assert(!tk_record_write(record, bytes, SIZE));
    assert(tk_record_read(record, decoded, sizeof decoded) == 0);
    for (unsigned f = 0; f < 2; ++f)
        memset(native_locks + free_slots[f] * TK_NATIVE_LOCK_STRIDE, 0xff, 2);
    assert(tk_record_write(record, bytes, SIZE));
    assert(tk_record_read(record, decoded, sizeof decoded) == SIZE);
    assert(memcmp(bytes, decoded, SIZE) == 0);
    assert(tk_record_matches(record, decoded, SIZE));
    assert(!tk_record_matches(record, decoded, SIZE - 1));
    assert(tk_record_read(record, decoded, sizeof decoded - 1) == 0);
    for (unsigned slot = 0; slot < TK_NATIVE_LOCKS; ++slot)
        if (slot != free_slots[0] && slot != free_slots[1])
            for (unsigned offset = 0; offset < TK_NATIVE_LOCK_STRIDE; ++offset)
                assert(native_locks[slot * TK_NATIVE_LOCK_STRIDE + offset] == 0x11);

    /* After the snapshot a stock edit and a change to a used lock's bytes are unrelated to TKPT. */
    record[0] ^= 1;
    native_locks[2] ^= 1;
    assert(tk_record_matches(record, decoded, SIZE));

    /* A change in either the tail or a later unused lock invalidates the snapshot. */
    uint8_t *tail = record + TK_NATIVE_TAIL_OFFSET + 6;
    uint8_t *last = native_locks + free_slots[1] * TK_NATIVE_LOCK_STRIDE + 2;
    tail[TK_NATIVE_TAIL_PAYLOAD - 1] ^= 1;
    assert(!tk_record_matches(record, decoded, SIZE));
    tail[TK_NATIVE_TAIL_PAYLOAD - 1] ^= 1;
    last[72] ^= 1;
    assert(!tk_record_matches(record, decoded, SIZE));
    last[72] ^= 1;
    assert(tk_record_matches(record, decoded, SIZE));

    /* The same bytes are no longer a complete stream when stock takes a lock back. */
    last[-1] = 0;
    assert(!tk_record_matches(record, decoded, SIZE));
    last[-1] = 0xff;
    assert(tk_record_write(record, NULL, 0));
    assert(tk_record_read(record, decoded, sizeof decoded) == 0);
    assert(!tk_record_matches(record, decoded, SIZE));
    record[TK_NATIVE_TAIL_OFFSET] = 0x55;
    assert(!tk_record_write(record, bytes, SIZE));
    assert(record[TK_NATIVE_TAIL_OFFSET] == 0x55);
}

/* The entries after the TKPT record (track-record.h, finding 384): RATTLE's "RTTL" beside the keyboard's record in a dense
 * pattern (every native lock in use: the tail's payload alone), what a reader that knows only the TKPT record sees, and the end. */
static void native_record_entries(void)
{
    static uint8_t record[TK_NATIVE_RECORD_BYTES];
    uint8_t tkpt[200], entry[6 + 117], other[6 + 20], decoded[256];
    for (unsigned i = 0; i < sizeof tkpt; ++i)
        tkpt[i] = (uint8_t)(i * 7u + 1u);
    memcpy(entry, "RTTL", 4);
    entry[4] = 0;
    entry[5] = 117;
    for (unsigned i = 0; i < 117; ++i)
        entry[6 + i] = (uint8_t)(0x80u + i);
    uint8_t *locks = record + TK_NATIVE_LOCKS_OFFSET;
    for (unsigned slot = 0; slot < TK_NATIVE_LOCKS; ++slot)
        memset(locks + slot * TK_NATIVE_LOCK_STRIDE, 0x22, TK_NATIVE_LOCK_STRIDE);
    /* dense: 302 bytes. A record of 179 bytes and the largest entry fit; one of 200 does not, and alone it does */
    assert(TK_NATIVE_TAIL_PAYLOAD == 302);
    assert(tk_record_write_parts(record, tkpt, 179, entry, sizeof entry));
    assert(tk_record_read(record, decoded, sizeof decoded) == 179 && !memcmp(decoded, tkpt, 179));
    assert(tk_record_entry(record, "RTTL", decoded, sizeof decoded) == 117 &&
           !memcmp(decoded, entry + 6, 117));
    assert(tk_record_entry(record, "RTTL", decoded, 116) == 0);
    assert(tk_record_entry(record, "XXXX", decoded, sizeof decoded) == 0);
    assert(tk_record_matches(record, tkpt, 179));
    entry[TK_ENTRY_HEADER] ^= 1;
    assert(tk_record_write_parts(record, tkpt, 179, entry, sizeof entry));
    assert(tk_record_matches(record, tkpt, 179));
    assert(!tk_record_write_parts(record, tkpt, 200, entry, sizeof entry));
    assert(tk_record_write_parts(record, tkpt, 200, NULL, 0));
    assert(tk_record_read(record, decoded, sizeof decoded) == 200);
    assert(tk_record_entry(record, "RTTL", decoded, sizeof decoded) == 0);
    /* the native locks are untouched */
    for (unsigned i = 0; i < TK_NATIVE_LOCKS * TK_NATIVE_LOCK_STRIDE; ++i)
        assert(locks[i] == 0x22);
    /* no keyboard record: length 0, which a TKPT-only reader takes as none; the entry is there */
    assert(tk_record_write_parts(record, NULL, 0, entry, sizeof entry));
    assert(record[TK_NATIVE_TAIL_OFFSET + 4] == 0 && record[TK_NATIVE_TAIL_OFFSET + 5] == 0);
    assert(tk_record_read(record, decoded, sizeof decoded) == 0);
    assert(!tk_record_matches(record, tkpt, 0));
    assert(tk_record_entry(record, "RTTL", decoded, sizeof decoded) == 117);
    /* another owner's entry first: skipped */
    memcpy(other, "OTHR", 4);
    other[4] = 0;
    other[5] = 20;
    memset(other + 6, 0x33, 20);
    {
        uint8_t both[sizeof other + sizeof entry];
        memcpy(both, other, sizeof other);
        memcpy(both + sizeof other, entry, sizeof entry);
        assert(tk_record_write_parts(record, tkpt, 16, both, sizeof both));
        assert(tk_record_entry(record, "RTTL", decoded, sizeof decoded) == 117 &&
               !memcmp(decoded, entry + 6, 117));
        assert(tk_record_entry(record, "OTHR", decoded, sizeof decoded) == 20);
    }
    /* through the free locks: a long keyboard record moves the entry into a lock's payload; every write ends the entries, so the
     * older bytes there are not read as an entry */
    memset(locks + 3 * TK_NATIVE_LOCK_STRIDE, 0xff, 2);
    memset(locks + 40 * TK_NATIVE_LOCK_STRIDE, 0xff, 2);
    {
        static uint8_t big[600];
        for (unsigned i = 0; i < sizeof big; ++i)
            big[i] = (uint8_t)(i * 13u);
        assert(tk_record_write_parts(record, big, 400, entry, sizeof entry));
        assert(tk_record_entry(record, "RTTL", decoded, sizeof decoded) == 117 &&
               !memcmp(decoded, entry + 6, 117));
        assert(tk_record_write_parts(record, big, 400, NULL, 0));
        assert(tk_record_entry(record, "RTTL", decoded, sizeof decoded) == 0);
        assert(tk_record_read(record, decoded, sizeof decoded) == 0); /* 400 > the 256 given */
        assert(tk_record_write_parts(record, big, 400, entry, sizeof entry));
        assert(tk_record_write_parts(record, big, 400, other, sizeof other));
        assert(tk_record_entry(record, "RTTL", decoded, sizeof decoded) == 0);
        assert(tk_record_entry(record, "OTHR", decoded, sizeof decoded) == 20);
    }
    /* the keyboard's old writer with nothing to keep clears the tail: no entry */
    assert(tk_record_write(record, NULL, 0));
    assert(tk_record_entry(record, "RTTL", decoded, sizeof decoded) == 0);
}

extern void track_native_checks(void);
extern void track_pool_checks(void);

static void chord_copies(void)
{
    /* A backend that copies a voice: a chord without strum is its first note, the others its copies (finding 375). */
    Events e = {0};
    TkState s;
    tk_init(&s, sink, &e);
    tk_set_backend(&s, 1, false); /* one voice: no helper */
    tk_set_copies(&s, TK_COPIES);
    TkParams p = tk_defaults();
    TkRecipe no_recipe = {0};
    p.poly = true;
    p.chord = TK_CHORD_MAJ;
    assert(tk_configure(&s, &p, &no_recipe));
    assert(tk_press(&s, TK_PANEL, 0, 1, 60, 100));
    assert(e.count == 1);
    expect(&e, 0, true, 60, TK_DIRECT);
    assert(e.events[0].copies == 2 && e.events[0].intervals[0] == 4 &&
           e.events[0].intervals[1] == 7);
    /* another shape on the held key: the voice starts again with it */
    p.chord = TK_CHORD_MAJ6;
    assert(tk_configure(&s, &p, &no_recipe));
    expect(&e, 1, false, 60, TK_DIRECT);
    expect(&e, 2, true, 60, TK_DIRECT);
    assert(e.events[2].copies == 3 && e.events[2].intervals[2] == 9);
    /* VOIC still limits the notes */
    p.voices = 2;
    assert(tk_configure(&s, &p, &no_recipe));
    expect(&e, 3, false, 60, TK_DIRECT);
    expect(&e, 4, true, 60, TK_DIRECT);
    assert(e.events[4].copies == 1 && e.events[4].intervals[0] == 4);
    tk_release(&s, TK_PANEL, 0, 1);
    expect(&e, 5, false, 60, TK_DIRECT);
    assert(e.count == 6);
    /* an inversion: the intervals are from its first note */
    p.voices = 4;
    p.chord = TK_CHORD_MAJ;
    p.voicing = TK_VOICE_INV1;
    assert(tk_configure(&s, &p, &no_recipe));
    e.count = 0;
    assert(tk_press(&s, TK_PANEL, 0, 1, 60, 100));
    assert(e.count == 1 && e.events[0].pitch == 64 && e.events[0].copies == 2);
    assert(e.events[0].intervals[0] == 3 && e.events[0].intervals[1] == 8);
    tk_panic(&s);
    /* strum keeps a voice per note */
    p.voicing = TK_VOICE_CLOSE;
    p.strum_ms = 20;
    assert(tk_configure(&s, &p, &no_recipe));
    e.count = 0;
    assert(tk_press(&s, TK_PANEL, 0, 1, 60, 100));
    assert(e.count == 1 && e.events[0].copies == 0);
    tk_panic(&s);
    /* a backend without copies: a voice per note */
    p.strum_ms = 0;
    tk_set_copies(&s, 0);
    tk_set_backend(&s, 3, false);
    assert(tk_configure(&s, &p, &no_recipe));
    e.count = 0;
    assert(tk_press(&s, TK_PANEL, 0, 1, 60, 100));
    assert(e.count == 3 && e.events[0].copies == 0 && e.events[1].pitch == 64 &&
           e.events[2].pitch == 67);
    tk_panic(&s);
}

/* The host test runs the capture queue and its poller on one thread. */
uint32_t dkrt_irq_mask(void)
{
    return 0;
}

void dkrt_irq_restore(uint32_t saved)
{
    (void)saved;
}

static void expect_build(TkRecipe recipe, const int8_t *intervals, uint8_t count)
{
    assert(recipe.count == count);
    for (uint8_t i = 0; i < count; ++i)
        assert(recipe.notes[i].interval == intervals[i]);
}

static void chord_building(void)
{
    TkBuild build = {.type = TK_BUILD_AUTO, .key = 1, .extension = TK_BUILD_7};
    expect_build(tk_build_chord(build, 62, 4), (const int8_t[]){0, 3, 7, 10}, 4); /* Dm7 */
    expect_build(tk_build_chord(build, 67, 4), (const int8_t[]){0, 4, 7, 10}, 4); /* G7 */
    expect_build(tk_build_chord(build, 60, 4), (const int8_t[]){0, 4, 7, 11}, 4); /* Cmaj7 */
    expect_build(tk_build_chord(build, 61, 4), (const int8_t[]){0}, 1);
    build.type = TK_BUILD_MAJ;
    expect_build(tk_build_chord(build, 62, 4), (const int8_t[]){0, 4, 7, 10}, 4); /* D7 */
    build.type = TK_BUILD_AUTO;
    build.key = TK_BUILD_MINOR_C;
    expect_build(tk_build_chord(build, 60, 4), (const int8_t[]){0, 3, 7, 10}, 4); /* Cm7 */
    expect_build(tk_build_chord(build, 62, 2), (const int8_t[]){0, 6}, 2); /* D half diminished */
    assert(tk_build_scale(1) & (1u << 4));
    assert(!(tk_build_scale(TK_BUILD_MINOR_C) & (1u << 4)));

    build = (TkBuild){.type = TK_BUILD_MIN, .extension = TK_BUILD_9};
    expect_build(tk_build_chord(build, 62, 4), (const int8_t[]){0, 3, 10, 14}, 4);
    build.inversion = -1;
    expect_build(tk_build_chord(build, 62, 4), (const int8_t[]){0, 2, 3, 10}, 4);
    build.inversion = 1;
    expect_build(tk_build_chord(build, 62, 4), (const int8_t[]){3, 10, 12, 14}, 4);
    expect_build(tk_build_chord(build, 127, 4), (const int8_t[]){0}, 1);
}

static void folded_keyboard_pitches(void)
{
    uint16_t d_major = tk_build_scale(3);
    const uint8_t d_major_pads[16] = {
        74, 76, 78, 79, 81, 83, 85, 86, 62, 64, 66, 67, 69, 71, 73, 74,
    };
    for (uint8_t key = 0; key < 16u; ++key)
        assert(tk_fold_pitch(d_major, 62, key) == d_major_pads[key]);

    uint16_t dm7 = (1u << 2) | (1u << 5) | (1u << 9) | 1u;
    const uint8_t dm7_pads[16] = {
        74, 77, 81, 84, 86, 89, 93, 96, 62, 65, 69, 72, 74, 77, 81, 84,
    };
    for (uint8_t key = 0; key < 16u; ++key)
        assert(tk_fold_pitch(dm7, 62, key) == dm7_pads[key]);
    assert(tk_fold_pitch(dm7, 61, 8) == 62);

    assert(tk_fold_pitch(0xfffu, 61, 0) == 69);
    assert(tk_fold_pitch(0xfffu, 61, 15) == 68);
    assert(tk_fold_pitch(1u << 7, 127, 8) == 127);
    assert(tk_fold_pitch(1u << 7, 127, 9) == -1);
    assert(tk_fold_pitch(1u << 7, 127, 0) == -1);
    assert(tk_fold_pitch(0xfffu, 128, 8) == -1);
    assert(tk_fold_pitch(0xfffu, 60, 16) == -1);
    assert(tk_fold_pitch(0, 60, 8) == -1);
}

static void chord_build_keeps_held_voicings(void)
{
    Events e = {0};
    TkState s;
    tk_init(&s, sink, &e);
    tk_set_backend(&s, 2, false);
    TkParams params = tk_defaults();
    const TkRecipe empty = {0};
    params.poly = true;
    params.chord = TK_CHORD_BUILD;
    assert(tk_configure(&s, &params, &empty));

    tk_set_build(&s, (TkBuild){.type = TK_BUILD_MIN});
    assert(tk_press(&s, TK_USB, 0, 60, 60, 100));
    assert(e.count == 2);
    expect(&e, 0, true, 60, TK_DIRECT);
    expect(&e, 1, true, 63, TK_DIRECT);

    TkBuild next = {.type = TK_BUILD_MAJ, .extension = TK_BUILD_9, .inversion = 1};
    tk_set_build(&s, next);
    assert(tk_configure(&s, &params, &empty));
    assert(e.count == 2);
    expect_build(tk_held_build(&s, 60), (const int8_t[]){0, 3}, 2);
    assert(tk_press(&s, TK_DIN, 0, 62, 62, 100));
    assert(e.count == 6);
    expect(&e, 4, true, 66, TK_DIRECT);
    expect(&e, 5, true, 74, TK_DIRECT);
    tk_release(&s, TK_DIN, 0, 62);
    expect(&e, 8, true, 60, TK_DIRECT);
    expect(&e, 9, true, 63, TK_DIRECT);

    tk_panic(&s);
    params.arp = true;
    params.poly = false;
    tk_set_backend(&s, 1, false);
    assert(tk_configure(&s, &params, &empty));
    e.count = 0;
    assert(tk_press(&s, TK_USB, 0, 62, 62, 100));
    tk_tick(&s, 0, 120u * 120u);
    assert(e.count == 1);
    expect(&e, 0, true, 66, TK_ARP);
    assert(s.candidate_count == 4 && s.candidates[3].pitch == 76);
    expect_build(tk_held_build(&s, 62), (const int8_t[]){4, 10, 12, 14}, 4);
    tk_panic(&s);
}

static void folded_tones_play_individually_and_restore_held_chords(void)
{
    Events e = {0};
    TkState s;
    tk_init(&s, sink, &e);
    tk_set_backend(&s, 4, false);
    tk_set_copies(&s, TK_COPIES);
    TkParams params = tk_defaults();
    params.poly = true;
    params.voices = 4;
    params.chord = TK_CHORD_BUILD;
    params.strum_ms = 24;
    const TkRecipe empty = {0};
    assert(tk_configure(&s, &params, &empty));
    tk_set_build(&s, (TkBuild){.type = TK_BUILD_MIN, .extension = TK_BUILD_7});
    assert(tk_press(&s, TK_USB, 0, 62, 62, 100));
    tk_tick(&s, 24000, 14400);
    assert(e.count == 4);
    TkVoicingReference reference = s.build_reference;

    /* The first tone takes focus from the still-held chord. Subsequent
     * tones have their own key owners and start immediately despite STRM. */
    assert(tk_press_tone(&s, TK_PANEL, 0, 0, 60, 90, 7, -1));
    assert(e.count == 9);
    expect(&e, 8, true, 60, TK_DIRECT);
    assert(e.events[8].glide_ticket == 7 && !e.events[8].independent_chord);
    assert(tk_press_tone(&s, TK_PANEL, 0, 1, 67, 93, 8, -1));
    expect(&e, 9, true, 67, TK_DIRECT);
    assert(e.count == 10 && !e.events[9].copies && !e.events[9].independent_chord);
    assert(!tk_held_build(&s, 67).count);
    assert(!memcmp(&s.build_reference, &reference, sizeof reference));

    /* Two pads on the same pitch keep it held until both are released. */
    assert(tk_press_tone(&s, TK_PANEL, 0, 2, 67, 97, 0, -1));
    tk_release(&s, TK_PANEL, 0, 1);
    assert(e.count == 10);

    assert(tk_press(&s, TK_DIN, 0, 65, 65, 100));
    assert(s.direct_count == 4 && s.direct[0].pitch == 65);
    tk_release(&s, TK_DIN, 0, 65);
    assert(s.direct_count == 2 && s.direct[0].pitch == 60 && s.direct[1].pitch == 67);
    expect(&e, e.count - 1u, true, 67, TK_DIRECT);
    tk_release(&s, TK_PANEL, 0, 2);
    expect(&e, e.count - 1u, false, 67, TK_DIRECT);
    tk_release(&s, TK_PANEL, 0, 0);
    assert(s.direct_count == 4 && s.direct[0].pitch == 62);
    expect(&e, e.count - 1u, true, 62, TK_DIRECT);
    tk_release(&s, TK_USB, 0, 62);
    assert(!s.key_count && !s.direct_count);
}

static void folded_tones_bypass_packed_chords_and_feed_the_arp(void)
{
    Events e = {0};
    TkState s;
    tk_init(&s, sink, &e);
    tk_set_backend(&s, 4, false);
    tk_set_copies(&s, TK_COPIES);
    TkParams params = tk_defaults();
    params.poly = true;
    params.voices = 4;
    params.chord = TK_CHORD_MIN;
    const TkRecipe empty = {0};
    assert(tk_configure(&s, &params, &empty));
    assert(tk_press_tone(&s, TK_PANEL, 0, 0, 67, 100, 0, -1));
    assert(tk_press_tone(&s, TK_PANEL, 0, 1, 60, 100, 0, -1));
    assert(e.count == 2);
    expect(&e, 0, true, 67, TK_DIRECT);
    expect(&e, 1, true, 60, TK_DIRECT);
    assert(!e.events[0].copies && !e.events[1].copies);

    params.poly = false;
    params.arp = true;
    params.order = TK_ORDER_UP;
    params.gate = 100;
    assert(tk_configure(&s, &params, &empty));
    assert(e.count == 4);
    tk_tick(&s, 0, 14400);
    tk_tick(&s, 125000, 0);
    assert(e.count == 7);
    expect(&e, 4, true, 60, TK_ARP);
    expect(&e, 5, false, 60, TK_ARP);
    expect(&e, 6, true, 67, TK_ARP);
    tk_release(&s, TK_PANEL, 0, 0);
    expect(&e, 7, false, 67, TK_ARP);
    tk_release(&s, TK_PANEL, 0, 1);
    assert(!s.key_count && !s.candidate_count);
}

static void revoice_changes_only_different_pitches(void)
{
    Events e = {0};
    TkState s;
    tk_init(&s, sink, &e);
    tk_set_backend(&s, 4, false);
    tk_set_copies(&s, 3);
    TkParams params = tk_defaults();
    const TkRecipe empty = {0};
    params.poly = true;
    params.chord = TK_CHORD_BUILD;
    assert(tk_configure(&s, &params, &empty));

    TkBuild build = {.type = TK_BUILD_MAJ, .extension = TK_BUILD_M7};
    tk_set_build(&s, build);
    assert(tk_press(&s, TK_USB, 0, 60, 60, 100));
    const uint8_t want[] = {60, 64, 67, 71};
    assert(e.count == sizeof want);
    for (unsigned i = 0; i < sizeof want; ++i) {
        expect(&e, i, true, want[i], TK_DIRECT);
        assert(!e.events[i].copies && e.events[i].independent_chord);
    }

    build.type = TK_BUILD_MIN;
    tk_set_build(&s, build);
    tk_revoice_build(&s);
    assert(e.count == 6);
    expect(&e, 4, false, 64, TK_DIRECT);
    expect(&e, 5, true, 63, TK_DIRECT);
    assert(e.events[4].token == e.events[1].token);

    build.inversion = 1;
    tk_set_build(&s, build);
    tk_revoice_build(&s);
    assert(e.count == 8);
    expect(&e, 6, false, 60, TK_DIRECT);
    expect(&e, 7, true, 72, TK_DIRECT);
    assert(e.events[6].token == e.events[0].token);
    tk_revoice_build(&s);
    assert(e.count == 8);
    tk_release(&s, TK_USB, 0, 60);
    assert(e.count == 12);
    assert(!s.key_count && !s.direct_count);
}

static void revoice_preserves_the_arp_gate_and_clock(void)
{
    Events e = {0};
    TkState s;
    tk_init(&s, sink, &e);
    TkParams params = tk_defaults();
    const TkRecipe empty = {0};
    params.arp = true;
    params.chord = TK_CHORD_BUILD;
    assert(tk_configure(&s, &params, &empty));

    tk_set_build(&s, (TkBuild){.type = TK_BUILD_MAJ});
    assert(tk_press(&s, TK_USB, 0, 60, 60, 100));
    tk_tick(&s, 0, 14400);
    tk_tick(&s, 125000, 0);
    expect(&e, 2, true, 64, TK_ARP);
    uint64_t deadline = s.arp_off, next = s.next;
    tk_set_build(&s, (TkBuild){.type = TK_BUILD_MIN});
    tk_revoice_build(&s);
    assert(e.count == 3 && s.arp_off == deadline && s.next == next);
    assert(s.candidates[1].pitch == 63);
    tk_tick(&s, 62499, 0);
    assert(e.count == 3);
    tk_tick(&s, 1, 0);
    expect(&e, 3, false, 64, TK_ARP);
    tk_tick(&s, 62500, 0);
    expect(&e, 4, true, 67, TK_ARP);
}

static void recorded_build_survives_track_edits(void)
{
    static TkPattern pattern, restored;
    static uint8_t data[TK_PATTERN_BYTES];
    enum { native_pattern = 0x1000, note_table = native_pattern + 0x6a50 };
    Events e = {0};
    const TkTrackBackend backend = {.output = track_sink, .context = &e, .voices = 4};
    tk_pattern_init(&pattern);
    tk_service_edit_pattern(&pattern);
    assert(tk_service_set_backend(0, &backend));
    assert(tk_trig_write(0, TK_CTL_CHORD, TK_CHORD_BUILD));
    TkBuild build = {.key = 1, .extension = TK_BUILD_7, .inversion = 1};
    assert(tk_trig_build_write(0, &build));
    /* TYPE on a keyed track changes the latch, never the diatonic default. */
    TkBuild edit;
    assert(tk_trig_build_edit(0, &edit) && edit.type == TK_BUILD_AUTO);
    edit.type = TK_BUILD_MAJ;
    assert(tk_trig_build_write(0, &edit));
    assert(tk_trig_build_edit(0, &edit) && edit.type == TK_BUILD_MAJ);
    assert(pattern.tracks[0].build.type == TK_BUILD_AUTO);
    assert(tk_trig_build_write(0, &build));
    assert(tk_trig_build_edit(0, &edit) && edit.type == TK_BUILD_AUTO);
    tk_capture_poll(native_pattern, 14400);

    /* MIDI records the root before the performance note-on. A held MAJ modifier plays
     * D7 in C major. The native commit can arrive after the player releases the modifier. */
    assert(tk_service_build_type(0, TK_DIN, 0, 14, TK_BUILD_MAJ, true));
    assert(tk_capture_input(0, TK_USB, 0, 62, 62, 100, false));
    assert(tk_service_press(0, TK_USB, 0, 62, 62, 100));
    const uint8_t borrowed[] = {66, 69, 72, 74};
    assert(e.count == sizeof borrowed);
    for (unsigned i = 0; i < sizeof borrowed; ++i)
        expect(&e, i, true, borrowed[i], TK_DIRECT);
    assert(tk_service_build_type(0, TK_DIN, 0, 14, TK_BUILD_MAJ, false));
    assert(e.count == sizeof borrowed + 2);
    expect(&e, sizeof borrowed, false, 66, TK_DIRECT);
    expect(&e, sizeof borrowed + 1, true, 65, TK_DIRECT);
    build = (TkBuild){.key = TK_BUILD_MINOR_C, .inversion = -1};
    assert(tk_trig_build_write(0, &build));
    tk_capture_shape_changed(0);

    tk_capture_note_commit(note_table, 0, 7, 62, 100);
    tk_capture_poll(native_pattern, 14400);
    assert(tk_capture_input(0, TK_USB, 0, 62, 62, 0, false));
    tk_service_release(0, TK_USB, 0, 62);

    e.count = 0;
    assert(tk_capture_input(0, TK_DIN, 0, 60, 60, 96, false));
    assert(tk_service_press(0, TK_DIN, 0, 60, 60, 96));
    assert(e.count == 3);
    expect(&e, 0, true, 55, TK_DIRECT);
    expect(&e, 1, true, 60, TK_DIRECT);
    expect(&e, 2, true, 63, TK_DIRECT);
    tk_capture_note_commit(note_table, 0, 8, 60, 96);
    tk_capture_poll(native_pattern, 14400);
    assert(tk_capture_input(0, TK_DIN, 0, 60, 60, 0, false));
    tk_service_release(0, TK_DIN, 0, 60);

    size_t length = tk_pattern_encoded_size(&pattern);
    assert(length <= sizeof data && tk_pattern_encode(&pattern, data, length));
    assert(tk_pattern_decode(&restored, data, length));
    const TkTrackConfig *settings = &restored.tracks[0];
    assert(settings->params.chord == TK_CHORD_BUILD && settings->build.key == TK_BUILD_MINOR_C &&
           settings->build.inversion == -1);

    TkStepAttachment first, second;
    assert(tk_pattern_step_attachment(&restored, 0, 7, &first));
    assert(first.seed.count == 1 && first.seed.notes[0].pitch == 62 &&
           first.locks.values[TK_CTL_CHORD] == TK_CHORD_USER &&
           (first.locks.mask & TK_RECIPE_OVERRIDE));
    expect_build(first.locks.user, (const int8_t[]){4, 7, 10, 12}, 4);
    assert(tk_pattern_step_attachment(&restored, 0, 8, &second));
    assert(second.seed.count == 1 && second.seed.notes[0].pitch == 60 &&
           second.locks.values[TK_CTL_CHORD] == TK_CHORD_USER);
    expect_build(second.locks.user, (const int8_t[]){-5, 0, 3}, 3);

    tk_service_edit_pattern(&restored);
    e.count = 0;
    assert(tk_service_seed(0, 7, &first.seed));
    assert(e.count == sizeof borrowed);
    for (unsigned i = 0; i < sizeof borrowed; ++i)
        expect(&e, i, true, borrowed[i], TK_DIRECT);
    tk_service_stop();
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(0, NULL));
    tk_capture_poll(0, 14400);
}

static void automatic_inversions_keep_pitches_and_freeze_capture(void)
{
    static TkPattern pattern, restored;
    static uint8_t data[TK_PATTERN_BYTES];
    enum { native_pattern = 0x1000, note_table = native_pattern + 0x6a50 };
    Events e = {0};
    const TkTrackBackend backend = {.output = track_sink, .context = &e, .voices = 4};
    TkBuild build = {.key = 1, .extension = TK_BUILD_7, .inversion = TK_BUILD_AUTO_INV};
    tk_pattern_init(&pattern);
    tk_service_edit_pattern(&pattern);
    assert(tk_service_set_backend(0, &backend));
    assert(tk_trig_write(0, TK_CTL_CHORD, TK_CHORD_BUILD));
    assert(tk_trig_build_write(0, &build));

    /* No previous chord: play Dm7 in root position. */
    assert(tk_service_press(0, TK_USB, 0, 62, 62, 100));
    assert(e.count == 4);
    expect(&e, 0, true, 62, TK_DIRECT);
    expect(&e, 1, true, 65, TK_DIRECT);
    expect(&e, 2, true, 69, TK_DIRECT);
    expect(&e, 3, true, 72, TK_DIRECT);
    tk_service_release(0, TK_USB, 0, 62);

    /* The panel's step recorder captures before the pitch is known. */
    tk_capture_poll(native_pattern, 14400);
    assert(tk_capture_input(0, TK_PANEL, 0, 1, 128, 100, true));
    e.count = 0;
    assert(tk_service_press(0, TK_PANEL, 0, 1, 67, 100));
    const uint8_t g7[] = {62, 65, 67, 71};
    assert(e.count == sizeof g7);
    for (unsigned i = 0; i < sizeof g7; ++i)
        expect(&e, i, true, g7[i], TK_DIRECT);

    assert(tk_service_press(0, TK_USB, 0, 60, 60, 100));
    assert(e.count == 8); /* Keep G and B on their original voices. */
    expect(&e, 6, true, 60, TK_DIRECT);
    expect(&e, 7, true, 64, TK_DIRECT);
    tk_service_release(0, TK_USB, 0, 60);
    assert(e.count == 12); /* Restore the G7 voicing of the still-held root. */
    expect(&e, 10, true, 62, TK_DIRECT);
    expect(&e, 11, true, 65, TK_DIRECT);
    tk_service_release(0, TK_PANEL, 0, 1);

    /* Move the live register away before the native note commit arrives. */
    assert(tk_service_press(0, TK_USB, 0, 84, 84, 100));
    tk_service_release(0, TK_USB, 0, 84);
    tk_capture_note_commit(note_table, 0, 7, 67, 100);
    tk_capture_poll(native_pattern, 14400);
    assert(tk_capture_input(0, TK_PANEL, 0, 1, 128, 0, true));

    size_t length = tk_pattern_encoded_size(&pattern);
    assert(length <= sizeof data && tk_pattern_encode(&pattern, data, length));
    assert(tk_pattern_decode(&restored, data, length));
    assert(restored.tracks[0].build.inversion == TK_BUILD_AUTO_INV);
    TkStepAttachment captured;
    assert(tk_pattern_step_attachment(&restored, 0, 7, &captured));
    expect_build(captured.locks.user, (const int8_t[]){-5, -2, 0, 4}, 4);

    tk_service_edit_pattern(&restored);
    e.count = 0;
    assert(tk_service_seed(0, 7, &captured.seed));
    assert(e.count == sizeof g7);
    for (unsigned i = 0; i < sizeof g7; ++i)
        expect(&e, i, true, g7[i], TK_DIRECT);
    tk_service_stop();
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(0, NULL));
    tk_capture_poll(0, 14400);
}

static unsigned length_attempts, lengths_written;
static uint64_t written_length;
static struct {
    TkPattern *fill_attachments;
    bool enabled, length_rejected;
    uint8_t root, position, occupied, reject_length_step, competing_seeds;
    uint16_t written;
    uint64_t lengths[TK_STEPS];
} split;

bool tk_capture_grid_position(uint32_t pattern, uint8_t track, TkCaptureGrid *grid)
{
    if (!split.enabled)
        return false;
    assert(pattern == 0x1000 && track == 0);
    *grid = (TkCaptureGrid){.step = split.position, .micro = -6};
    return true;
}

bool tk_capture_write_native_step(uintptr_t editor, uint32_t pattern, uint8_t track,
                                  TkCaptureGrid grid, uint8_t pitch, uint8_t velocity, bool enable)
{
    assert(split.enabled && editor == 0x2000 && pattern == 0x1000 && track == 0);
    assert(grid.micro == -6 && grid.step < 16 && pitch == 62 && velocity == 100);
    if (!enable) {
        split.written &= (uint16_t)~(1u << grid.step);
        split.lengths[grid.step] = 0;
        return false;
    }
    if (grid.step == split.occupied)
        return false;
    split.written |= (uint16_t)(1u << grid.step);
    return true;
}

TkCaptureLength tk_capture_write_native_length(uintptr_t editor, uint32_t pattern, uint8_t track,
                                               uint8_t step, uint8_t pitch, uint64_t ticks,
                                               bool await_stock)
{
    assert(editor == 0x2000 && pattern == 0x1000 && track == 0 && pitch == 62);
    if (split.enabled) {
        assert(step < TK_STEPS && (step == split.root || (split.written & (1u << step))));
        if (!await_stock && !split.length_rejected && step + 1u == split.reject_length_step) {
            split.length_rejected = true;
            return TK_CAPTURE_LENGTH_PENDING;
        }
        if (split.fill_attachments && step == split.root && ticks < split.lengths[step]) {
            // Another track takes the remaining seed capacity after the split preflight.
            const TkStepAttachment competing = {
                .seed = {.count = 1, .notes = {{.pitch = 60, .velocity = 90}}}};
            while (split.competing_seeds < TK_RECORDED_STEPS &&
                   tk_pattern_set_attachment(split.fill_attachments, 1, split.competing_seeds,
                                             &competing))
                ++split.competing_seeds;
            split.fill_attachments = NULL;
        }
        split.lengths[step] = ticks;
        return TK_CAPTURE_LENGTH_WRITTEN;
    }
    assert(step == 7);
    assert(await_stock);
    if (!length_attempts++)
        return TK_CAPTURE_LENGTH_PENDING; /* The native note-off is still queued. */
    ++lengths_written;
    written_length = ticks;
    return TK_CAPTURE_LENGTH_WRITTEN;
}

static void capture_overflow_is_lazy_and_preserves_the_take(void)
{
    static TkPattern pattern;
    enum { track = 15, native_pattern = 0x1000, note_table = native_pattern + 0x6a50 };
    Events e = {0};
    const TkTrackBackend backend = {.output = track_sink, .context = &e, .voices = 4};
    const uint16_t bpm = 14400;
    unsigned before = tk_test_capture_allocations;
    tk_pattern_init(&pattern);
    tk_service_edit_pattern(&pattern);
    assert(tk_service_set_backend(track, &backend));
    assert(tk_trig_write(track, TK_CTL_POLY, 1));
    assert(tk_trig_write(track, TK_CTL_CHORD, TK_CHORD_PLAY));

    capture_mode = TK_CAPTURE_STEP;
    tk_capture_poll(native_pattern, bpm);
    tk_test_capture_blocks(10);
    assert(tk_capture_input(track, TK_USB, 0, 60, 60, 100, true));
    tk_capture_note_commit(note_table, track, 0, 60, 100);
    tk_capture_poll(native_pattern, bpm);
    assert(tk_capture_input(track, TK_USB, 0, 60, 60, 0, true));
    assert(tk_test_capture_allocations == before + 1);
    tk_capture_poll(0, bpm);

    // Eight released notes can still receive stock placement, so the next
    // root starts in the overflow range of the capture history.
    assert(tk_trig_write(track, TK_CTL_CHORD, TK_CHORD_BUILD));
    TkBuild build = {.key = 1, .extension = TK_BUILD_7};
    assert(tk_trig_build_write(track, &build));
    capture_mode = TK_CAPTURE_LIVE;
    tk_capture_poll(native_pattern, bpm);
    tk_test_capture_blocks(100);
    for (uint8_t n = 60; n < 68; ++n)
        assert(tk_capture_input(track, TK_USB, 0, n, n, 100, false));
    tk_test_capture_blocks(130);
    for (uint8_t n = 60; n < 68; ++n)
        assert(tk_capture_input(track, TK_USB, 0, n, n, 0, false));

    const TkKey root = {.id = 72, .source = TK_USB, .pitch = 72};
    const TkRecipe fifth = {.count = 1, .notes = {{.interval = 7}}};
    const TkRecipe sixth = {.count = 1, .notes = {{.interval = 9}}};
    tk_test_capture_blocks(200);
    assert(tk_capture_input(track, TK_USB, 0, root.id, root.pitch, 100, false));
    tk_capture_note_commit(note_table, track, 10, root.pitch, 100);
    tk_capture_poll(native_pattern, bpm);
    assert(tk_test_capture_allocations == before + 1);

    tk_test_capture_blocks(250);
    uint32_t drops = tk_capture_dropped;
    tk_test_capture_reject_allocation = true;
    tk_capture_revoice(track, &root, &fifth);
    assert(tk_test_capture_allocations == before + 2 && !tk_test_capture_reject_allocation);
    assert(tk_capture_dropped == drops + 1);
    TkStepAttachment recorded;
    assert(tk_pattern_step_attachment(&pattern, track, 10, &recorded));
    assert(recorded.seed.count == 1 && recorded.seed.notes[0].pitch == root.pitch &&
           recorded.seed.change_count == 0);

    tk_test_capture_blocks(260);
    tk_capture_revoice(track, &root, &fifth);
    assert(tk_test_capture_allocations == before + 3);
    // A new note reclaims the expired group and moves the revoiced root from
    // overflow to the inline range. Its new change still follows the first.
    tk_test_capture_blocks(1900);
    assert(tk_capture_input(track, TK_USB, 0, 74, 74, 100, false));
    tk_test_capture_blocks(1910);
    tk_capture_revoice(track, &root, &sixth);
    tk_test_capture_blocks(1920);
    assert(tk_capture_input(track, TK_USB, 0, root.id, root.pitch, 0, false));
    assert(tk_test_capture_allocations == before + 3 && tk_capture_dropped == drops + 1);
    assert(tk_pattern_step_attachment(&pattern, track, 10, &recorded));
    assert(recorded.seed.change_count == 2);
    assert(recorded.seed.revoice.changes[0].ticks == 60u * 2u * bpm);
    assert(recorded.seed.revoice.changes[1].ticks == 1710u * 2u * bpm);
    assert(tk_voicing_pitch(recorded.seed.revoice.changes[0].voicing, 0) == root.pitch + 7);
    assert(tk_voicing_pitch(recorded.seed.revoice.changes[1].voicing, 0) == root.pitch + 9);
    assert(recorded.seed.notes[0].gate_ticks == 1720u * 2u * bpm);

    capture_mode = TK_CAPTURE_OFF;
    tk_capture_poll(0, bpm);
    tk_service_stop();
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(track, NULL));
}

static void records_held_revoicing_in_beat_time(void)
{
    static TkPattern pattern, restored;
    static uint8_t data[TK_PATTERN_BYTES];
    enum { native_pattern = 0x1000, note_table = native_pattern + 0x6a50 };
    Events e = {0};
    const TkTrackBackend backend = {.output = track_sink, .context = &e, .voices = 4};
    TkBuild build = {.key = 1, .extension = TK_BUILD_7};
    tk_pattern_init(&pattern);
    tk_service_edit_pattern(&pattern);
    assert(tk_service_set_backend(0, &backend));
    assert(tk_trig_write(0, TK_CTL_CHORD, TK_CHORD_BUILD));
    assert(tk_trig_build_write(0, &build));
    tk_capture_poll(native_pattern, 14400);
    capture_mode = TK_CAPTURE_LIVE;

    tk_test_capture_blocks(100);
    assert(tk_capture_input(0, TK_USB, 0, 62, 62, 100, false));
    assert(tk_service_press(0, TK_USB, 0, 62, 62, 100));
    tk_test_capture_blocks(250);
    assert(tk_service_build_type(0, TK_DIN, 0, 14, TK_BUILD_MAJ, true));
    /* The native step can be assigned after a first change. */
    tk_capture_live_commit(note_table, 0, 7, 62, 100, 0x2000);
    tk_capture_poll(native_pattern, 14400);
    tk_test_capture_blocks(400);
    assert(tk_service_build_type(0, TK_DIN, 0, 14, TK_BUILD_MAJ, false));
    tk_test_capture_blocks(700);
    assert(tk_capture_input(0, TK_USB, 0, 62, 62, 0, false));
    tk_service_release(0, TK_USB, 0, 62);
    tk_capture_poll(native_pattern, 14400);
    assert(lengths_written == 0); /* Wait for stock to finish its note-off. */
    tk_test_capture_blocks(701);
    tk_capture_poll(native_pattern, 14400);
    assert(length_attempts == 1 && lengths_written == 0);
    tk_test_capture_blocks(702);
    tk_capture_poll(native_pattern, 14400);
    assert(length_attempts == 2 && lengths_written == 1);
    assert(written_length == 4u * TK_TICKS_PER_QUARTER / 5u);
    tk_capture_poll(native_pattern, 14400);
    assert(lengths_written == 1); /* A later edit owns the native LEN. */
    capture_mode = TK_CAPTURE_OFF;
    tk_capture_poll(0, 14400);

    size_t length = tk_pattern_encoded_size(&pattern);
    assert(length <= sizeof data && tk_pattern_encode(&pattern, data, length));
    assert(tk_pattern_decode(&restored, data, length));
    TkStepAttachment captured;
    assert(tk_pattern_step_attachment(&restored, 0, 7, &captured));
    assert(captured.seed.count == 1 && captured.seed.change_count == 2);
    assert(captured.seed.revoice.changes[0].ticks == TK_TICKS_PER_QUARTER / 5u);
    assert(captured.seed.revoice.changes[1].ticks == 2u * TK_TICKS_PER_QUARTER / 5u);
    expect_build(captured.locks.user, (const int8_t[]){0, 3, 7, 10}, 4);

    tk_service_edit_pattern(&restored);
    tk_service_tick(0, 28800); /* 240 BPM. The changes must arrive twice as fast. */
    const uint64_t native_length = 3u * TK_TICKS_PER_QUARTER / 10u;
    const TkSeed native = {.count = 1,
                           .length_ticks = native_length,
                           .notes = {{.pitch = 62, .velocity = 100, .gate_ticks = native_length}}};
    e.count = 0;
    assert(tk_service_seed_for(&restored, 0, 7, &native, true));
    assert(e.count == 4);
    expect(&e, 1, true, 65, TK_DIRECT);
    assert(e.events[1].independent_chord);
    tk_service_tick(49999, 0);
    assert(e.count == 4);
    tk_service_tick(1, 0);
    assert(e.count == 6);
    expect(&e, 4, false, 65, TK_DIRECT);
    expect(&e, 5, true, 66, TK_DIRECT);
    tk_service_tick(50000, 0);
    assert(e.count == 8);
    expect(&e, 6, false, 66, TK_DIRECT);
    expect(&e, 7, true, 65, TK_DIRECT);
    tk_service_tick(100000, 0);
    assert(e.count == 12);

    /* The same length set on the step explicitly ends the sequence at LEN. */
    e.count = 0;
    assert(tk_service_seed(0, 7, &native));
    tk_service_tick(50000, 0);
    assert(e.count == 6);
    expect(&e, 5, true, 66, TK_DIRECT);
    tk_service_tick(25000, 0);
    assert(e.count == 10);
    for (unsigned i = 6; i < e.count; ++i)
        assert(!e.events[i].on);

    tk_service_stop();
    assert(tk_trig_write(0, TK_CTL_ARP, 1));
    assert(tk_trig_write(0, TK_CTL_GATE, 100));
    tk_service_tick(0, 14400);
    e.count = 0;
    assert(tk_service_seed(0, 7, &captured.seed));
    expect(&e, 0, true, 62, TK_ARP);
    tk_service_tick(100000, 0); /* D7 before the next arp attack. */
    assert(e.count == 1);
    tk_service_tick(25000, 0);
    expect(&e, 2, true, 66, TK_ARP);
    tk_service_tick(75000, 0); /* Dm7 again, while F-sharp's gate remains open. */
    assert(e.count == 3);
    tk_service_tick(50000, 0);
    expect(&e, 3, false, 66, TK_ARP);
    expect(&e, 4, true, 69, TK_ARP);

    tk_service_stop();
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(0, NULL));
}

static void chord_memory_tracks_current_root_and_recording(void)
{
    static TkPattern pattern;
    enum { native_pattern = 0x1000, note_table = native_pattern + 0x6a50 };
    Events e = {0};
    const TkTrackBackend backend = {.output = track_sink, .context = &e, .voices = 4};
    TkBuild build = {.key = 1, .extension = TK_BUILD_7};
    tk_pattern_init(&pattern);
    tk_service_edit_pattern(&pattern);
    assert(tk_service_set_backend(0, &backend));
    assert(tk_trig_write(0, TK_CTL_CHORD, TK_CHORD_BUILD));
    assert(tk_trig_build_write(0, &build));
    assert(!tk_trig_memory_store(0, 0));

    assert(tk_service_press(0, TK_USB, 0, 62, 62, 100));
    assert(tk_trig_memory_store(0, 0)); /* Dm7. */
    tk_service_release(0, TK_USB, 0, 62);
    assert(tk_service_press(0, TK_USB, 0, 60, 60, 100));
    assert(tk_trig_memory_store(0, 1)); /* Cmaj7. */
    uint8_t selected;
    assert(tk_trig_memories(0, &selected) == 3 && selected == 0);

    e.count = 0;
    assert(tk_trig_memory_recall(0, 0));
    assert(e.count == 4); /* C and G stay held while the third and seventh change. */
    expect(&e, 2, true, 63, TK_DIRECT);
    expect(&e, 3, true, 70, TK_DIRECT);
    assert(tk_trig_memories(0, &selected) == 3 && selected == 1);
    tk_service_release(0, TK_USB, 0, 60);

    tk_capture_poll(native_pattern, 14400);
    capture_mode = TK_CAPTURE_LIVE;
    tk_test_capture_blocks(100);
    assert(tk_capture_input(0, TK_USB, 0, 60, 60, 100, false));
    e.count = 0;
    assert(tk_service_press(0, TK_USB, 0, 60, 60, 100));
    expect(&e, 0, true, 60, TK_DIRECT);
    expect(&e, 1, true, 63, TK_DIRECT);
    expect(&e, 2, true, 67, TK_DIRECT);
    expect(&e, 3, true, 70, TK_DIRECT);
    tk_capture_note_commit(note_table, 0, 4, 60, 100);
    tk_capture_poll(native_pattern, 14400);
    tk_test_capture_blocks(250);
    assert(tk_trig_memory_recall(0, 1));
    assert(e.count == 8);
    expect(&e, 6, true, 64, TK_DIRECT);
    expect(&e, 7, true, 71, TK_DIRECT);
    tk_test_capture_blocks(400);
    assert(tk_capture_input(0, TK_USB, 0, 60, 60, 0, false));
    tk_service_release(0, TK_USB, 0, 60);
    TkStepAttachment captured;
    assert(tk_pattern_step_attachment(&pattern, 0, 4, &captured));
    assert(captured.seed.change_count == 1);
    assert(tk_voicing_pitch(captured.seed.revoice.changes[0].voicing, 1) == 64);
    expect_build(captured.locks.user, (const int8_t[]){0, 3, 7, 10}, 4);
    assert(tk_trig_memory_recall(0, 1));
    assert(tk_trig_memories(0, &selected) == 3 && selected == 0);
    capture_mode = TK_CAPTURE_OFF;
    tk_capture_poll(0, 14400);
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(0, NULL));
}

static void panel_build_types_latch_while_midi_types_stay_momentary(void)
{
    static TkPattern pattern, next;
    Events e = {0};
    const TkTrackBackend backend = {.output = track_sink, .context = &e, .voices = 4};
    const TkBuild build = {.key = 1}; /* C major: D plays D minor by default. */
    tk_pattern_init(&pattern);
    tk_pattern_init(&next);
    tk_service_edit_pattern(&pattern);
    assert(tk_service_set_backend(0, &backend));
    assert(tk_trig_write(0, TK_CTL_CHORD, TK_CHORD_BUILD));
    assert(tk_trig_build_write(0, &build));
    next.tracks[0] = pattern.tracks[0];

    uint8_t type;
    assert(tk_service_build_keys(0, &type) == tk_build_scale(1) && type == TK_BUILD_AUTO);
    assert(tk_service_build_type(0, TK_PANEL, 0, 14, TK_BUILD_MAJ, true));
    assert(tk_service_build_type(0, TK_PANEL, 0, 14, TK_BUILD_MAJ, false));
    assert(tk_service_build_keys(0, &type) == tk_build_scale(1) && type == TK_BUILD_MAJ);
    assert(tk_service_press(0, TK_USB, 0, 62, 62, 100));
    assert(e.count == 3);
    expect(&e, 1, true, 66, TK_DIRECT);

    assert(tk_service_build_type(0, TK_DIN, 0, 13, TK_BUILD_MIN, true));
    assert(e.count == 5);
    expect(&e, 3, false, 66, TK_DIRECT);
    expect(&e, 4, true, 65, TK_DIRECT);
    assert(tk_service_build_type(0, TK_DIN, 0, 13, TK_BUILD_MIN, false));
    assert(e.count == 7);
    expect(&e, 5, false, 65, TK_DIRECT);
    expect(&e, 6, true, 66, TK_DIRECT);

    assert(tk_service_build_type(0, TK_PANEL, 0, 15, TK_BUILD_SUS, true));
    assert(e.count == 9);
    expect(&e, 8, true, 67, TK_DIRECT);
    assert(tk_service_build_type(0, TK_PANEL, 0, 15, TK_BUILD_SUS, false));
    assert(e.count == 9);
    assert(tk_service_build_keys(0, &type) == tk_build_scale(1) && type == TK_BUILD_SUS);
    assert(tk_service_build_type(0, TK_PANEL, 0, 15, TK_BUILD_SUS, true));
    assert(e.count == 11);
    expect(&e, 10, true, 65, TK_DIRECT);
    assert(tk_service_build_type(0, TK_PANEL, 0, 15, TK_BUILD_SUS, false));
    assert(e.count == 11);
    /* without a latch the type keys show the quality of the chord of the KEY: D minor */
    assert(tk_service_build_keys(0, &type) == tk_build_scale(1) && type == TK_BUILD_MIN);
    tk_service_release(0, TK_USB, 0, 62);

    assert(tk_service_build_type(0, TK_PANEL, 0, 14, TK_BUILD_MAJ, true));
    tk_service_play_pattern(&pattern);
    tk_service_stop();
    assert(tk_service_build_keys(0, &type) == tk_build_scale(1) && type == TK_BUILD_MAJ);
    tk_service_play_pattern(&pattern);
    tk_service_edit_pattern(&next);
    assert(tk_service_build_keys(0, &type) == tk_build_scale(1) && type == TK_BUILD_MAJ);
    tk_service_play_pattern(&next);
    /* the latch went with the pattern: the type keys show the last chord of the KEY again */
    assert(tk_service_build_keys(0, &type) == tk_build_scale(1) && type == TK_BUILD_MIN);
    tk_service_stop();

    assert(tk_service_build_type(0, TK_PANEL, 0, 14, TK_BUILD_MAJ, true));
    assert(tk_trig_write(0, TK_CTL_CHORD, TK_CHORD_PLAY));
    assert(tk_trig_write(0, TK_CTL_CHORD, TK_CHORD_BUILD));
    assert(tk_service_build_keys(0, &type) == tk_build_scale(1) && type == TK_BUILD_MIN);
    assert(pattern.tracks[0].build.type == TK_BUILD_AUTO &&
           next.tracks[0].build.type == TK_BUILD_AUTO);
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(0, NULL));
}

static void harmony_mod_offsets_leave_saved_chords_intact(void)
{
    static TkPattern pattern;
    Events e = {0};
    const TkTrackBackend backend = {.output = track_sink, .context = &e, .voices = 4};
    TkBuild build = {.key = 1}; /* C major: D plays D minor. */
    tk_pattern_init(&pattern);
    tk_service_edit_pattern(&pattern);
    assert(tk_service_set_backend(0, &backend));
    assert(tk_trig_write(0, TK_CTL_CHORD, TK_CHORD_BUILD));
    assert(tk_trig_build_write(0, &build));
    pattern.tracks[0].memory[0] = (TkChordMemory){.count = 3, .intervals = {0, 8, 10}};

    assert(tk_service_press(0, TK_USB, 0, 62, 62, 100));
    assert(e.count == 3);
    expect(&e, 1, true, 65, TK_DIRECT);
    tk_service_harmony_mod(0, 0, 2); /* D major: only the third changes. */
    assert(e.count == 5);
    expect(&e, 3, false, 65, TK_DIRECT);
    expect(&e, 4, true, 66, TK_DIRECT);
    tk_service_harmony_mod(0, 1, 2); /* Memory intervals override the key. */
    assert(e.count == 9);
    expect(&e, 7, true, 70, TK_DIRECT);
    expect(&e, 8, true, 72, TK_DIRECT);
    tk_service_harmony_mod(0, INT8_MAX, 2); /* Empty M4 falls back to the saved BUILD. */
    assert(e.count == 13);
    expect(&e, 11, true, 66, TK_DIRECT);
    expect(&e, 12, true, 69, TK_DIRECT);
    assert(tk_trig_memory_store(0, 3));
    tk_service_harmony_mod(0, INT8_MAX, 0); /* M4 now holds the sounded D major voicing. */
    assert(e.count == 13);

    TkRecordedShape shape;
    assert(tk_service_edit_shape(0, &shape));
    assert(shape.build.key == 1 && !shape.memory.count);
    assert(tk_service_build_keys(0, NULL) == tk_build_scale(1));
    uint8_t selected;
    assert(tk_trig_memories(0, &selected) == 9 && selected == 0);
    tk_service_release(0, TK_USB, 0, 62);

    const TkSeed seed = {.count = 1, .notes = {{.pitch = 62, .velocity = 100}}};
    tk_service_harmony_mod(0, 1, -1);
    e.count = 0;
    assert(tk_service_seed(0, 0, &seed));
    assert(e.count == 3);
    expect(&e, 1, true, 70, TK_DIRECT);
    expect(&e, 2, true, 72, TK_DIRECT);
    tk_service_harmony_mod(0, 0, 2);
    assert(e.count == 3); /* A sequenced chord keeps its onset voicing. */

    const TkRecordedShape captured = {.chord = TK_CHORD_USER,
                                      .user = {.count = 1, .notes = {{.interval = 5}}}};
    assert(tk_service_store_edit_seed(0, 1, &seed, &captured));
    tk_service_harmony_mod(0, 1, 2);
    assert(tk_service_seed(0, 1, &seed));
    expect(&e, e.count - 1u, true, 67, TK_DIRECT);
    tk_service_stop();

    build.key = TK_BUILD_MINOR_C;
    assert(tk_trig_build_write(0, &build));
    tk_service_harmony_mod(0, 0, -1); /* C minor wraps to B minor, not B major. */
    e.count = 0;
    assert(tk_service_press(0, TK_USB, 0, 62, 62, 100));
    assert(e.count == 3);
    expect(&e, 1, true, 66, TK_DIRECT);
    tk_service_release(0, TK_USB, 0, 62);
    assert(pattern.tracks[0].build.key == TK_BUILD_MINOR_C);

    build = (TkBuild){.type = TK_BUILD_MIN};
    assert(tk_trig_build_write(0, &build));
    tk_service_harmony_mod(0, 0, 2); /* A chromatic BUILD stays chromatic. */
    e.count = 0;
    assert(tk_service_press(0, TK_USB, 0, 60, 60, 100));
    assert(e.count == 3);
    expect(&e, 1, true, 63, TK_DIRECT);
    tk_service_release(0, TK_USB, 0, 60);

    tk_service_harmony_mod(0, 0, 0);
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(0, NULL));
}

static void notes_timeline_edits_and_audition(void)
{
    static TkPattern pattern;
    Events e = {0};
    const TkTrackBackend backend = {.output = track_sink, .context = &e, .voices = 4};
    TkSeed captured = {
        .count = 1,
        .change_count = 2,
        .notes = {{.pitch = 60, .velocity = 90, .gate_ticks = TK_TICKS_PER_QUARTER}}};
    captured.revoice.changes[0] =
        (TkVoicingChange){.ticks = TK_TICKS_PER_QUARTER / 4u, .voicing = (1u << 28) | 64u};
    captured.revoice.changes[1] =
        (TkVoicingChange){.ticks = TK_TICKS_PER_QUARTER / 2u, .voicing = (1u << 28) | 65u};
    const TkRecordedShape opening = {.chord = TK_CHORD_USER,
                                     .user = {.count = 1, .notes = {{.interval = 3}}}};
    tk_pattern_init(&pattern);
    tk_service_edit_pattern(&pattern);
    assert(tk_service_set_backend(0, &backend));
    assert(tk_trig_lock_write(0, 7, TK_CTL_ARP, 1, false));
    assert(tk_service_store_edit_seed(0, 7, &captured, &opening));

    TkNotesDraft notes;
    TkSeed original, edit;
    assert(tk_notes_open(0, 7, true, &notes));
    assert(tk_notes_timeline_read(&notes, &original));
    const TkRecipe audition = {.count = 1, .notes = {{.interval = 7}}};
    tk_service_play_pattern(&pattern);
    assert(!tk_notes_audition(&notes, &audition, &original.notes[0]));
    assert(!e.count);
    tk_service_play_pattern(NULL);
    assert(tk_notes_audition(&notes, &audition, &original.notes[0]));
    expect(&e, 0, true, 67, TK_DIRECT);
    tk_notes_stop_audition();
    expect(&e, 1, false, 67, TK_DIRECT);
    assert(e.count == 2);

    edit = original;
    edit.revoice.changes[0].ticks = TK_TICKS_PER_QUARTER / 2u;
    assert(!tk_notes_timeline_commit(&notes, &original, &edit));
    assert(tk_pattern_seed(&pattern, 0, 7)->revoice.changes[0].ticks == TK_TICKS_PER_QUARTER / 4u);
    edit.change_count = 1;
    edit.revoice.changes[0].ticks = TK_TICKS_PER_QUARTER / 8u;
    edit.revoice.changes[0].voicing = (1u << 28) | 67u;
    notes.recipe.notes[0].interval = 2;
    assert(tk_notes_timeline_commit(&notes, &original, &edit));
    assert(!notes.open);
    TkStepAttachment saved;
    assert(tk_pattern_step_attachment(&pattern, 0, 7, &saved));
    assert(saved.seed.change_count == 1 && saved.seed.notes[0].pitch == 60 &&
           saved.seed.notes[0].gate_ticks == TK_TICKS_PER_QUARTER);
    assert(saved.seed.revoice.changes[0].ticks == TK_TICKS_PER_QUARTER / 8u &&
           tk_voicing_pitch(saved.seed.revoice.changes[0].voicing, 0) == 67u);
    assert(saved.locks.user.notes[0].interval == 2 && (saved.locks.mask & (1u << TK_CTL_ARP)) &&
           saved.locks.values[TK_CTL_ARP] == 1);

    assert(tk_notes_open(0, 7, true, &notes));
    assert(!tk_notes_timeline_commit(&notes, &original, &edit)); /* stale draft */
    assert(tk_notes_timeline_read(&notes, &original));
    edit = original;
    edit.change_count = 0;
    assert(tk_notes_timeline_commit(&notes, &original, &edit));
    assert(!tk_pattern_seed(&pattern, 0, 7)->change_count);
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(0, NULL));
}

static void records_linked_chords_across_loop_wrap(void)
{
    static TkPattern pattern, restored;
    static uint8_t data[TK_PATTERN_BYTES];
    enum { native_pattern = 0x1000, note_table = native_pattern + 0x6a50 };
    Events e = {0};
    const TkTrackBackend backend = {.output = track_sink, .context = &e, .voices = 4};
    const TkBuild build = {.key = 1, .extension = TK_BUILD_7};
    tk_pattern_init(&pattern);
    tk_service_edit_pattern(&pattern);
    assert(tk_service_set_backend(0, &backend));
    assert(tk_trig_write(0, TK_CTL_CHORD, TK_CHORD_BUILD));
    assert(tk_trig_build_write(0, &build));
    tk_capture_poll(native_pattern, 14400);
    capture_mode = TK_CAPTURE_LIVE;
    split.enabled = true;
    split.root = 15;
    split.occupied = 1;

    tk_test_capture_blocks(100);
    assert(tk_capture_input(0, TK_USB, 0, 62, 62, 100, false));
    assert(tk_service_press(0, TK_USB, 0, 62, 62, 100));
    tk_capture_live_commit(note_table, 0, 15, 62, 100, 0x2000);
    tk_capture_poll(native_pattern, 14400);
    tk_test_capture_blocks(250);
    split.position = 0;
    assert(tk_service_build_type(0, TK_DIN, 0, 14, TK_BUILD_MAJ, true));
    tk_test_capture_blocks(400);
    split.position = 1; /* Occupied. Keep the fallback change inside step 1's timeline. */
    assert(tk_service_build_type(0, TK_DIN, 0, 14, TK_BUILD_MAJ, false));
    tk_test_capture_blocks(550);
    split.position = 2;
    assert(tk_service_build_type(0, TK_DIN, 0, 14, TK_BUILD_MAJ, true));
    tk_test_capture_blocks(700);
    split.position = 3;
    assert(tk_service_build_type(0, TK_DIN, 0, 14, TK_BUILD_MAJ, false));
    /* Another root quantized to the same step is still held during the split. */
    tk_test_capture_blocks(820);
    assert(tk_capture_input(0, TK_DIN, 0, 65, 65, 90, false));
    tk_capture_note_commit(note_table, 0, 15, 65, 90);
    tk_capture_poll(native_pattern, 14400);
    tk_test_capture_blocks(850);
    assert(tk_capture_input(0, TK_USB, 0, 62, 62, 0, false));
    tk_service_release(0, TK_USB, 0, 62);
    tk_test_capture_blocks(851);
    tk_capture_poll(native_pattern, 14400);
    assert(split.written == ((1u << 0) | (1u << 2) | (1u << 3)));
    tk_test_capture_blocks(900);
    assert(tk_capture_input(0, TK_DIN, 0, 65, 65, 0, false));
    assert(tk_pattern_seed(&pattern, 0, 15)->next_step == 1);
    uint64_t length = TK_TICKS_PER_QUARTER / 5u;
    assert(split.lengths[15] == length && split.lengths[0] == length * 2u &&
           split.lengths[2] == length && split.lengths[3] == length);
    split.enabled = false;
    capture_mode = TK_CAPTURE_OFF;
    tk_capture_poll(0, 14400);

    size_t size = tk_pattern_encoded_size(&pattern);
    assert(size <= sizeof data && tk_pattern_encode(&pattern, data, size));
    assert(tk_pattern_decode(&restored, data, size));
    assert(!tk_pattern_seed(&restored, 0, 1));
    TkStepAttachment opening, fallback, last;
    assert(tk_pattern_step_attachment(&restored, 0, 15, &opening));
    assert(tk_pattern_step_attachment(&restored, 0, 0, &fallback));
    assert(tk_pattern_step_attachment(&restored, 0, 3, &last));
    assert(opening.seed.change_count == 0 && opening.seed.next_step == 1);
    assert(fallback.seed.previous_step == 16 && fallback.seed.next_step == 3);
    assert(fallback.seed.change_count == 1 && fallback.seed.revoice.changes[0].ticks == length);
    assert(last.seed.change_count == 0 && last.seed.previous_step == 3 && last.seed.next_step == 0);
    expect_build(last.locks.user, (const int8_t[]){0, 3, 7, 10}, 4);

    tk_service_edit_pattern(&restored);
    tk_service_tick(0, 14400);
    const TkSeed native = {.count = 1,
                           .length_ticks = length,
                           .notes = {{.pitch = 62, .velocity = 100, .gate_ticks = length}}};
    e.count = 0;
    assert(tk_service_seed_for(&restored, 0, 15, &native, false));
    assert(e.count == 4);
    for (unsigned i = 0; i < e.count; ++i)
        assert(e.events[i].independent_chord);
    tk_service_tick(101000, 0); /* Native due polling just after the previous LEN. */
    assert(e.count == 4);
    TkSeed longer = native;
    longer.length_ticks = longer.notes[0].gate_ticks = length * 2u;
    assert(tk_service_seed_for(&restored, 0, 0, &longer, false));
    assert(e.count == 6); /* Replace only the third, retain D, A and C. */
    expect(&e, 4, false, 65, TK_DIRECT);
    expect(&e, 5, true, 66, TK_DIRECT);
    tk_service_stop();

    /* A poll a frame late, past LEN and its hold: with the next trig's hit queued the seed waits for it. */
    e.count = 0;
    assert(tk_service_seed_for(&restored, 0, 15, &native, false));
    assert(e.count == 4);
    tk_service_seed_due(0, 0, 0);
    tk_service_tick(150000, 0);
    assert(e.count == 4);
    assert(tk_service_seed_for(&restored, 0, 0, &longer, false));
    assert(e.count == 6);
    expect(&e, 4, false, 65, TK_DIRECT);
    expect(&e, 5, true, 66, TK_DIRECT);
    tk_service_stop();

    e.count = 0;
    assert(tk_service_seed_for(&restored, 0, 15, &native, false));
    tk_service_seed_due(0, 0, 3); /* The hit of a trig the seed is not linked to holds nothing. */
    tk_service_tick(150000, 0);
    assert(e.count == 8);
    tk_service_seed_due(0, 0, 0); /* Nor does a hit hold a seed that has ended. */
    tk_service_tick(0, 0);
    assert(e.count == 8);
    tk_service_stop();

    TkSeed shorter = native;
    shorter.length_ticks = shorter.notes[0].gate_ticks = length / 2u;
    e.count = 0;
    assert(tk_service_seed_for(&restored, 0, 15, &shorter, false));
    assert(e.count == 4);
    tk_service_tick(50000, 0);
    assert(e.count == 8); /* An explicit shorter LEN releases at the edited time. */
    tk_service_stop();

    assert(tk_trig_write(0, TK_CTL_ARP, 1));
    assert(tk_trig_write(0, TK_CTL_GATE, 100));
    e.count = 0;
    assert(tk_service_seed_for(&restored, 0, 15, &native, false));
    assert(e.count == 1);
    expect(&e, 0, true, 62, TK_ARP);
    tk_service_tick(100000, 0);
    assert(e.count == 2);
    expect(&e, 1, false, 62, TK_ARP);
    tk_service_stop();

    assert(tk_trig_write(0, TK_CTL_ARP, 0));
    assert(tk_pattern_set_seed(&restored, 0, 0, NULL));
    e.count = 0;
    assert(tk_service_seed_for(&restored, 0, 15, &native, false));
    assert(e.count == 4);
    tk_service_tick(100000, 0);
    assert(e.count == 8); /* Deleting the successor removes the handoff. */
    tk_service_stop();
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(0, NULL));
}

static void split_failure_preserves_take(uint8_t rejected_step)
{
    static TkPattern pattern, restored;
    static uint8_t data[TK_PATTERN_BYTES];
    enum { native_pattern = 0x1000, note_table = native_pattern + 0x6a50 };
    Events e = {0};
    const TkTrackBackend backend = {.output = track_sink, .context = &e, .voices = 4};
    const TkBuild build = {.key = 1, .extension = TK_BUILD_7};
    tk_pattern_init(&pattern);
    tk_service_edit_pattern(&pattern);
    assert(tk_service_set_backend(0, &backend));
    assert(tk_trig_write(0, TK_CTL_CHORD, TK_CHORD_BUILD));
    assert(tk_trig_build_write(0, &build));
    tk_capture_poll(native_pattern, 14400);
    capture_mode = TK_CAPTURE_LIVE;
    memset(&split, 0, sizeof split);
    split.enabled = true;
    split.root = 7;
    split.position = 8;
    split.occupied = 9;
    if (rejected_step < TK_STEPS)
        split.reject_length_step = rejected_step + 1u;
    else
        split.fill_attachments = &pattern;

    tk_test_capture_blocks(100);
    assert(tk_capture_input(0, TK_USB, 0, 62, 62, 100, false));
    assert(tk_service_press(0, TK_USB, 0, 62, 62, 100));
    tk_capture_live_commit(note_table, 0, split.root, 62, 100, 0x2000);
    tk_capture_poll(native_pattern, 14400);
    tk_test_capture_blocks(250);
    assert(tk_service_build_type(0, TK_DIN, 0, 14, TK_BUILD_MAJ, true));
    tk_test_capture_blocks(400);
    split.position = split.occupied;
    assert(tk_service_build_type(0, TK_DIN, 0, 14, TK_BUILD_MAJ, false));
    tk_test_capture_blocks(700);
    assert(tk_capture_input(0, TK_USB, 0, 62, 62, 0, false));
    tk_service_release(0, TK_USB, 0, 62);
    tk_test_capture_blocks(701);
    tk_capture_poll(native_pattern, 14400);

    uint64_t change = TK_TICKS_PER_QUARTER / 5u, held = change * 4u;
    assert(split.length_rejected || split.competing_seeds);
    assert(!split.written && split.lengths[8] == 0 && split.lengths[9] == 0);
    assert(split.lengths[split.root] == held);
    if (rejected_step == TK_STEPS)
        assert(split.competing_seeds == TK_RECORDED_STEPS - 1u);
    TkStepAttachment attachment;
    assert(!tk_pattern_step_attachment(&pattern, 0, 8, &attachment));
    assert(!tk_pattern_step_attachment(&pattern, 0, 9, &attachment));
    split.enabled = false;
    capture_mode = TK_CAPTURE_OFF;
    tk_capture_poll(0, 14400);

    size_t size = tk_pattern_encoded_size(&pattern);
    assert(size <= sizeof data && tk_pattern_encode(&pattern, data, size));
    assert(tk_pattern_decode(&restored, data, size));
    assert(!tk_pattern_step_attachment(&restored, 0, 8, &attachment));
    assert(!tk_pattern_step_attachment(&restored, 0, 9, &attachment));
    for (uint8_t step = 0; step < split.competing_seeds; ++step) {
        const TkSeed *competing = tk_pattern_seed(&restored, 1, step);
        assert(competing && competing->count == 1 && competing->notes[0].pitch == 60);
    }
    const TkSeed *seed = tk_pattern_seed(&restored, 0, split.root);
    assert(seed && seed->count == 1 && seed->change_count == 2);
    assert(!seed->previous_step && !seed->next_step && seed->notes[0].gate_ticks == held);
    assert(seed->revoice.changes[0].ticks == change &&
           seed->revoice.changes[1].ticks == 2u * change);

    tk_service_edit_pattern(&restored);
    tk_service_tick(0, 14400);
    const TkSeed native = {.count = 1,
                           .length_ticks = held,
                           .notes = {{.pitch = 62, .velocity = 100, .gate_ticks = held}}};
    e.count = 0;
    assert(tk_service_seed_for(&restored, 0, split.root, &native, false));
    assert(e.count == 4);
    expect(&e, 1, true, 65, TK_DIRECT);
    tk_service_tick(100000, 0);
    assert(e.count == 6);
    expect(&e, 4, false, 65, TK_DIRECT);
    expect(&e, 5, true, 66, TK_DIRECT);
    tk_service_tick(100000, 0);
    assert(e.count == 8);
    expect(&e, 6, false, 66, TK_DIRECT);
    expect(&e, 7, true, 65, TK_DIRECT);
    tk_service_tick(200000, 0);
    assert(e.count == 12);

    tk_service_stop();
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(0, NULL));
}

static void edit_play_preserves_recorded_notes(void)
{
    static TkPattern pattern;
    Events e = {0};
    const TkTrackBackend backend = {.output = track_sink, .context = &e, .voices = 4};
    const TkSeed original = {
        .count = 3,
        .notes = {{.pitch = 60, .velocity = 76, .gate_ticks = 9000000},
                  {.pitch = 63, .velocity = 91, .delay_us = 18000, .gate_ticks = 7300000},
                  {.pitch = 67, .velocity = 107, .delay_us = 37000, .gate_ticks = 8000000}},
    };
    const TkRecordedShape played = {.chord = TK_CHORD_PLAY};
    tk_pattern_init(&pattern);
    tk_service_edit_pattern(&pattern);
    assert(tk_service_set_backend(0, &backend));
    assert(tk_trig_lock_write(0, 3, TK_CTL_POLY, 1, false));
    assert(tk_service_store_edit_seed(0, 3, &original, &played));

    TkNotesDraft draft, stale;
    assert(tk_notes_open(0, 3, true, &draft));
    stale = draft;
    TkSeed revised = original;
    revised.notes[1].pitch = 64;
    /* The native editor binding remains the same when only transport changes. */
    tk_service_play_pattern(&pattern);
    tk_service_stop();
    assert(tk_notes_play_commit(&draft, &original, &revised));
    assert(!draft.open);
    assert(!tk_notes_play_commit(&stale, &original, &original));
    TkStepAttachment result;
    assert(tk_pattern_step_attachment(&pattern, 0, 3, &result));
    assert(result.seed.count == 3 && (result.locks.mask & (1u << TK_CTL_POLY)) &&
           result.locks.values[TK_CTL_POLY] == 1 &&
           result.locks.values[TK_CTL_CHORD] == TK_CHORD_PLAY);
    for (unsigned i = 0; i < original.count; ++i) {
        TkSeedNote note = result.seed.notes[i];
        assert(note.pitch == revised.notes[i].pitch &&
               note.velocity == original.notes[i].velocity &&
               note.delay_us == original.notes[i].delay_us &&
               note.gate_ticks == original.notes[i].gate_ticks);
    }
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(0, NULL));
}

static void named_step_recipe_matches_fixed_voicing(void)
{
    TkParams params = tk_defaults();
    params.chord = TK_CHORD_DOM7;
    params.voicing = TK_VOICE_OPEN;
    TkRecipe recipe;
    assert(tk_fixed_chord_recipe(&params, 62, &recipe));
    expect_build(recipe, (const int8_t[]){0, 7, 10, 16}, 4);
    assert(tk_fixed_chord_recipe(&params, 125, &recipe));
    expect_build(recipe, (const int8_t[]){0}, 1);
    params.chord = TK_CHORD_PLAY;
    assert(!tk_fixed_chord_recipe(&params, 62, &recipe));
}

static bool progression_sink(void *context, uint8_t track, const TkNoteEvent *event)
{
    Events *captured = context;
    assert(track < 2);
    return sink(&captured[track], event);
}

static void follows_shared_harmony(void)
{
    static TkPattern pattern;
    Events captured[2] = {0};
    Events *a = &captured[0], *b = &captured[1];
    TkTrackBackend backend = {.output = progression_sink, .context = captured, .voices = 4};
    tk_pattern_init(&pattern);
    tk_service_edit_pattern(&pattern);
    assert(tk_service_set_backend(0, &backend));
    assert(tk_service_set_backend(1, &backend));
    assert(tk_trig_write(0, TK_CTL_CHORD, TK_CHORD_PROG));
    assert(tk_trig_write(1, TK_CTL_CHORD, TK_CHORD_PROG));
    assert(tk_service_write_selector(0, 5, -1));
    int8_t octave, channel;
    assert(tk_service_selector(0, true, &octave, &channel) && octave == -1 && channel == -1);
    const TkChordMemory major = {.count = 3, .intervals = {0, 4, 7}};
    const TkChordMemory minor = {.count = 3, .intervals = {0, 3, 7}};
    assert(tk_trig_progression_write(0, 0, &major));
    assert(tk_trig_progression_write(8, 2, &minor));
    tk_service_progression_position(0);
    TkFold fold;
    assert(tk_service_fold_notes(0, TK_STEPS, &fold) == 0x091 && fold.tonic == 0);
    assert(tk_service_fold_notes(1, 8, &fold) == 0x224 && fold.tonic == 2);

    assert(tk_service_press(0, TK_USB, 0, 60, 60, 100));
    assert(tk_service_panel_tone(1, 0, 64, 100, false, -1));
    expect(a, 0, true, 60, TK_DIRECT);
    expect(a, 1, true, 64, TK_DIRECT);
    expect(a, 2, true, 67, TK_DIRECT);
    expect(b, 0, true, 64, TK_DIRECT);
    tk_service_progression_position(8);
    expect(a, 6, true, 62, TK_DIRECT);
    expect(a, 7, true, 65, TK_DIRECT);
    expect(a, 8, true, 69, TK_DIRECT);
    assert(b->count == 1); /* A folded pad keeps its pitch through a chord change. */
    tk_service_release(0, TK_USB, 0, 60);
    tk_service_release(1, TK_PANEL, 0, 0);

    a->count = b->count = 0;
    assert(tk_trig_lock_write(1, 2, TK_CTL_CHORD, TK_CHORD_PLAY, false));
    const TkSeed note = {.count = 1, .notes = {{48, 100, 0, 0}}};
    assert(tk_service_seed_at_position(&pattern, 0, 0, 2, 8, &note, false));
    assert(tk_service_seed_at_position(&pattern, 0, 1, 2, 8, &note, false));
    expect(a, 0, true, 50, TK_DIRECT);
    expect(a, 1, true, 53, TK_DIRECT);
    expect(a, 2, true, 57, TK_DIRECT);
    expect(b, 0, true, 48, TK_DIRECT);
    assert(a->count == 3 && b->count == 1);
    tk_service_stop();
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(0, NULL) && tk_service_set_backend(1, NULL));
}

/* The pitches left sounding after every event so far, lowest first. */
static unsigned sounding(const Events *e, uint8_t pitches[TK_NOTES])
{
    uint8_t held[128] = {0};
    for (unsigned i = 0; i < e->count; ++i)
        held[e->events[i].pitch] = e->events[i].on;
    unsigned count = 0;
    for (unsigned pitch = 0; pitch < 128; ++pitch)
        if (held[pitch] && count < TK_NOTES)
            pitches[count++] = (uint8_t)pitch;
    return count;
}

static void lead_voicing_keeps_chords_above_the_played_pitch(void)
{
    static TkPattern pattern;
    Events captured[2] = {0};
    Events *e = &captured[0];
    uint8_t pitches[TK_NOTES];
    TkTrackBackend backend = {.output = progression_sink, .context = captured, .voices = 4};
    tk_pattern_init(&pattern);
    tk_service_edit_pattern(&pattern);
    assert(tk_service_set_backend(0, &backend));
    assert(tk_trig_write(0, TK_CTL_CHORD, TK_CHORD_PROG));
    assert(tk_trig_write(0, TK_CTL_VOICING, TK_VOICE_LEAD));
    const TkChordMemory major = {.count = 3, .intervals = {0, 4, 7}};
    assert(tk_trig_progression_write(0, 0, &major));
    assert(tk_trig_progression_write(8, 5, &major));
    tk_service_progression_position(0);

    /* C major from C, then F major without leaving the octave: C stays, E and G move a step */
    assert(tk_service_press(0, TK_USB, 0, 60, 60, 100));
    assert(sounding(e, pitches) == 3 && !memcmp(pitches, (uint8_t[]){60, 64, 67}, 3));
    tk_service_progression_position(8);
    assert(sounding(e, pitches) == 3 && !memcmp(pitches, (uint8_t[]){60, 65, 69}, 3));
    /* a higher key is another inversion of the same chord */
    assert(tk_service_press(0, TK_USB, 0, 70, 70, 100));
    tk_service_release(0, TK_USB, 0, 60);
    assert(sounding(e, pitches) == 3 && !memcmp(pitches, (uint8_t[]){72, 77, 81}, 3));
    tk_service_release(0, TK_USB, 0, 70);
    assert(!sounding(e, pitches));

    /* trigs of one pitch give the same smooth change */
    e->count = 0;
    const TkSeed note = {.count = 1, .notes = {{48, 100, 0, 0}}};
    assert(tk_service_seed_at_position(&pattern, 0, 0, 0, 0, &note, false));
    assert(sounding(e, pitches) == 3 && !memcmp(pitches, (uint8_t[]){48, 52, 55}, 3));
    assert(tk_service_seed_at_position(&pattern, 0, 0, 8, 8, &note, false));
    assert(sounding(e, pitches) == 3 && !memcmp(pitches, (uint8_t[]){48, 53, 57}, 3));
    tk_service_stop();
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(0, NULL));
}

static void whole_progression_edits(void)
{
    static TkPattern pattern, other;
    tk_pattern_init(&pattern);
    tk_pattern_init(&other);
    tk_service_edit_pattern(&pattern);
    const TkChordMemory major = {.count = 3, .intervals = {0, 4, 7}};
    const TkChordMemory wide = {.count = 2, .intervals = {0, 24}};
    assert(tk_trig_progression_edit(TK_PROG_TRANSPOSE, 0, 1) == 0);
    assert(tk_trig_progression_write(0, 0, &major));
    assert(tk_trig_progression_write(8, 5, &major));

    /* every chord moves together, round the twelve notes: a chord has no octave of its own */
    assert(tk_trig_progression_edit(TK_PROG_TRANSPOSE, 0, -2) == 2);
    assert(pattern.chords[0].root == 10 && pattern.chords[1].root == 3);
    /* so a wide voicing goes round with the others */
    assert(tk_trig_progression_write(12, 4, &wide));
    assert(tk_trig_progression_edit(TK_PROG_TRANSPOSE, 0, 4) == 3);
    assert(pattern.chords[0].root == 2 && pattern.chords[1].root == 7 &&
           pattern.chords[2].root == 8);
    assert(tk_trig_progression_edit(TK_PROG_TRANSPOSE, 0, -4) == 3);
    assert(pattern.chords[0].root == 10 && pattern.chords[1].root == 3);
    assert(tk_trig_progression_write(12, 0, NULL));

    /* one change moves onto a free step only */
    assert(tk_trig_progression_edit(TK_PROG_NUDGE, 8, -1) == 7 && pattern.chords[1].step == 7);
    assert(tk_trig_progression_edit(TK_PROG_NUDGE, 7, -7) == -1);
    assert(tk_trig_progression_edit(TK_PROG_NUDGE, 3, 1) == -1 && pattern.chord_count == 2);
    assert(tk_trig_progression_edit(TK_PROG_NUDGE, 7, 1) == 8);

    /* a copy pastes from the cursor: here it repeats the progression a bar later */
    assert(tk_trig_progression_edit(TK_PROG_COPY, 0, 0) == 2);
    assert(tk_trig_progression_edit(TK_PROG_PASTE, 16, 0) == 2 && pattern.chord_count == 4);
    assert(pattern.chords[2].step == 16 && pattern.chords[2].root == 10);
    assert(pattern.chords[3].step == 24 && pattern.chords[3].root == 3);
    /* pasting over the same steps replaces them */
    assert(tk_trig_progression_edit(TK_PROG_PASTE, 16, 0) == 2 && pattern.chord_count == 4);
    /* past the last step a copied change is left out; a full progression takes no more */
    assert(tk_trig_progression_edit(TK_PROG_PASTE, 124, 0) == 1 && pattern.chord_count == 5);
    for (uint8_t step = 40; pattern.chord_count < TK_PATTERN_CHORDS; ++step)
        assert(tk_trig_progression_write(step, 0, &major));
    assert(tk_trig_progression_edit(TK_PROG_PASTE, 100, 0) == -1);
    assert(pattern.chord_count == TK_PATTERN_CHORDS);

    /* the copy carries to another pattern */
    tk_service_edit_pattern(&other);
    assert(tk_trig_progression_edit(TK_PROG_PASTE, 0, 0) == 2 && other.chord_count == 2);
    assert(other.chords[1].step == 8 && other.chords[1].root == 3);
    /* rotating keeps the order of the stored changes by step */
    assert(tk_trig_progression_edit(TK_PROG_ROTATE, 0, -4) == 2 && other.chord_count == 2);
    assert(other.chords[0].step == 4 && other.chords[0].root == 3);
    assert(other.chords[1].step == 124 && other.chords[1].root == 10);
    static uint8_t bytes[TK_PATTERN_BYTES];
    assert(tk_pattern_encode_into(&other, bytes, sizeof bytes));

    /* A shorter pattern ends at its own last step for every edit. */
    static TkPattern shorter;
    tk_pattern_init(&shorter);
    tk_service_edit_pattern(&shorter);
    pattern_length = 16;
    assert(tk_trig_progression_edit(TK_PROG_LENGTH, 0, 0) == 16);
    assert(tk_trig_progression_write(0, 0, &major));
    assert(tk_trig_progression_write(14, 5, &major));
    assert(tk_trig_progression_edit(TK_PROG_NUDGE, 14, 1) == 15);
    assert(tk_trig_progression_edit(TK_PROG_NUDGE, 15, 1) == -1);
    assert(shorter.chord_count == 2 && shorter.chords[1].step == 15);
    /* The copy has changes on steps 0 and 8: the second has no room here. */
    assert(tk_trig_progression_edit(TK_PROG_PASTE, 10, 0) == 1 && shorter.chord_count == 3);
    assert(shorter.chords[1].step == 10 && shorter.chords[2].step == 15);
    assert(tk_trig_progression_edit(TK_PROG_PASTE, 16, 0) == -1 && shorter.chord_count == 3);
    /* so the changes can still rotate */
    assert(tk_trig_progression_edit(TK_PROG_ROTATE, 0, 1) == 3 && shorter.chords[0].step == 0);
    /* A change that a new length left past the end can come back, not go further. */
    pattern_length = 8;
    assert(tk_trig_progression_edit(TK_PROG_NUDGE, 11, 1) == -1);
    assert(tk_trig_progression_edit(TK_PROG_NUDGE, 11, -1) == 10);
    pattern_length = TK_STEPS;
    tk_service_edit_pattern(NULL);
}

static bool plain_sink(void *context, uint8_t track, const TkNoteEvent *event)
{
    assert(track == 2);
    return sink(context, event);
}

static void scale_follows_the_chord_without_retuning_notes(void)
{
    static TkPattern pattern, copy;
    static uint8_t bytes[TK_PATTERN_BYTES];
    Events e = {0};
    TkTrackBackend backend = {.output = track_sink, .context = &e, .voices = 4};
    tk_pattern_init(&pattern);
    pattern.tracks[0].build.key = 1; /* C major should not leak into SCALE. */
    pattern.tracks[0].params.follow_octave = 2;
    tk_service_edit_pattern(&pattern);
    assert(tk_service_set_backend(0, &backend));
    assert(tk_trig_write(0, TK_CTL_CHORD, TK_CHORD_PROG_SCALE));
    assert(tk_service_progression_mode(0) == TK_CHORD_PROG_SCALE);
    assert(tk_service_enabled(0) && !pattern.tracks[0].params.poly);
    TkFold fold;
    assert(tk_service_fold_notes(0, TK_STEPS, &fold) == 0xfff && !fold.chord && !fold.tonic);
    const TkChordMemory dm7 = {.count = 4, .intervals = {-5, -2, 0, 3}};
    const TkChordMemory d7 = {.count = 4, .intervals = {0, 4, 7, 10}};
    const TkChordMemory major = {.count = 3, .intervals = {4, 7, 12}};
    assert(tk_trig_progression_write(0, 2, &dm7));
    assert(tk_trig_progression_write(4, 2, &d7));
    assert(tk_trig_progression_write(8, 9, &major));
    tk_service_play_pattern(&pattern);
    tk_service_progression_position(0);
    uint16_t minor = tk_service_fold_notes(0, TK_STEPS, &fold);
    assert(minor == tk_build_scale(TK_BUILD_MINOR_C + 2));
    assert(fold.tonic == 2 && fold.root == 2 && fold.chord == 0x225);
    assert(tk_fold_pitch(minor, 62, 10) == 65);
    assert(tk_service_panel_tone(0, 10, 65, 100, false, -1));
    expect(&e, 0, true, 65, TK_DIRECT);
    tk_service_progression_position(4);
    uint16_t dominant = tk_service_fold_notes(0, TK_STEPS, &fold);
    assert(fold.tonic == 2 && fold.chord == 0x245);
    assert(tk_fold_pitch(dominant, 62, 10) == 66);
    assert(tk_fold_pitch(dominant, 62, 14) == 72); /* C, not C sharp. */
    assert(tk_service_fold_notes(0, 8, &fold) == tk_build_scale(10) && fold.tonic == 9);
    assert(tk_service_fold_notes(0, TK_STEPS, &fold) == dominant);
    tk_service_progression_position(8);
    assert(tk_service_fold_notes(0, TK_STEPS, &fold) == tk_build_scale(10));
    assert(e.count == 1); /* The F under the finger has not been retriggered. */
    tk_service_release(0, TK_PANEL, 0, 10);
    expect(&e, 1, false, 65, TK_DIRECT);
    assert(tk_service_press(0, TK_DIN, 0, 61, 61, 100));
    expect(&e, 2, true, 61, TK_DIRECT);
    tk_service_release(0, TK_DIN, 0, 61);
    tk_service_play_pattern(NULL);

    /* Recording a folded note on a fresh track keeps the literal pitch
     * and the lane enabled even after the progression has been edited. */
    enum { native_pattern = 0x1000, note_table = native_pattern + 0x6a50 };
    tk_capture_poll(native_pattern, 14400);
    capture_mode = TK_CAPTURE_STEP;
    tk_test_capture_blocks(100);
    tk_capture_panel_press(10, 0, 128, 100, 1, 1);
    tk_capture_note_commit(note_table, 0, 0, 65, 100);
    tk_capture_poll(native_pattern, 14400);
    tk_test_capture_blocks(200);
    tk_capture_panel_release(10);
    tk_capture_poll(native_pattern, 14400);
    capture_mode = TK_CAPTURE_OFF;
    tk_capture_poll(0, 14400);
    assert(tk_pattern_seed(&pattern, 0, 0) &&
           tk_pattern_seed(&pattern, 0, 0)->notes[0].pitch == 65);
    assert(tk_trig_progression_write(0, 9, &major));
    size_t size = tk_pattern_encode_into(&pattern, bytes, sizeof bytes);
    assert(size && tk_pattern_decode(&copy, bytes, size));
    assert(copy.tracks[0].params.chord == TK_CHORD_PROG_SCALE);
    tk_service_edit_pattern(&copy);
    TkSequencePolicy policy;
    tk_service_sequence_policy_for(&policy, &copy);
    assert(policy.steps[0][0] & 1u);
    const TkSeed native = {.count = 1, .notes = {{60, 100, 0, 0}}};
    e.count = 0;
    assert(tk_service_seed_at_position(&copy, 0, 0, 0, 0, &native, false));
    expect(&e, 0, true, 65, TK_DIRECT);
    assert(e.count == 1);
    tk_service_stop();
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(0, NULL));
}

static void roots_and_tones_follow_shared_harmony(void)
{
    static TkPattern pattern;
    Events captured[2] = {0};
    Events *bass = &captured[0], *line = &captured[1];
    TkTrackBackend backend = {.output = progression_sink, .context = captured, .voices = 4};
    tk_pattern_init(&pattern);
    tk_service_edit_pattern(&pattern);
    assert(tk_service_set_backend(0, &backend));
    assert(tk_service_set_backend(1, &backend));
    assert(tk_trig_write(0, TK_CTL_CHORD, TK_CHORD_PROG_ROOT));
    assert(tk_trig_write(1, TK_CTL_CHORD, TK_CHORD_PROG_TONE));
    assert(tk_service_progression_mode(0) == TK_CHORD_PROG_ROOT);
    assert(tk_service_progression_mode(1) == TK_CHORD_PROG_TONE);
    /* One note of the chord is not a POLY setting: the modes leave POLY as it was, and
     * the keyboard has the track all the same. */
    TkParams stored;
    assert(tk_trig_display(0, &stored) && !stored.poly && !stored.arp);
    assert(tk_trig_display(1, &stored) && !stored.poly && !stored.arp);
    assert(tk_service_enabled(0) && tk_service_enabled(1));
    const TkChordMemory major = {.count = 3, .intervals = {0, 4, 7}};
    const TkChordMemory minor7 = {.count = 4, .intervals = {0, 3, 7, 10}};
    assert(tk_trig_progression_write(0, 0, &major));
    assert(tk_trig_progression_write(8, 2, &minor7));
    tk_service_progression_position(0);

    /* A key on the ROOT track plays the root in its own octave. A key on the TONE
     * track is a chord degree: C# above C is the second note of the chord. */
    assert(tk_service_press(0, TK_USB, 0, 43, 43, 100));
    assert(tk_service_press(1, TK_USB, 0, 61, 61, 100));
    expect(bass, 0, true, 36, TK_DIRECT);
    expect(line, 0, true, 64, TK_DIRECT);
    assert(bass->count == 1 && line->count == 1);
    tk_service_progression_position(8);
    expect(bass, 2, true, 38, TK_DIRECT);
    tk_service_release(0, TK_USB, 0, 43);
    tk_service_release(1, TK_USB, 0, 61);

    /* The same trig pitches give other notes under the next chord. */
    bass->count = line->count = 0;
    const TkSeed low = {.count = 1, .notes = {{48, 100, 0, 0}}};
    const TkSeed third = {.count = 1, .notes = {{49, 100, 0, 0}}};
    const TkSeed above = {.count = 1, .notes = {{53, 100, 0, 0}}};
    assert(tk_service_seed_at_position(&pattern, 0, 0, 0, 0, &low, false));
    assert(tk_service_seed_at_position(&pattern, 0, 1, 0, 0, &third, false));
    expect(bass, 0, true, 48, TK_DIRECT);
    expect(line, 0, true, 52, TK_DIRECT);
    bass->count = line->count = 0;
    assert(tk_service_seed_at_position(&pattern, 0, 0, 8, 8, &low, false));
    assert(tk_service_seed_at_position(&pattern, 0, 1, 8, 8, &third, false));
    expect(bass, bass->count - 1, true, 50, TK_DIRECT);
    expect(line, line->count - 1, true, 53, TK_DIRECT);
    /* past the chord's four notes the degrees go on an octave higher */
    assert(tk_service_seed_at_position(&pattern, 0, 1, 9, 9, &above, false));
    expect(line, line->count - 1, true, 65, TK_DIRECT);
    /* VOIC is hidden in ROOT and TONE but keeps the value PROG had: LEAD there
     * still leaves a trig and a key on the root, and a TONE trig on its degree. */
    assert(tk_trig_write(0, TK_CTL_VOICING, TK_VOICE_LEAD));
    assert(tk_trig_write(1, TK_CTL_VOICING, TK_VOICE_LEAD));
    assert(tk_service_seed_at_position(&pattern, 0, 0, 8, 8, &low, false));
    assert(tk_service_seed_at_position(&pattern, 0, 1, 8, 8, &third, false));
    expect(bass, bass->count - 1, true, 50, TK_DIRECT);
    expect(line, line->count - 1, true, 53, TK_DIRECT);
    tk_service_stop();
    assert(tk_service_press(0, TK_USB, 0, 48, 48, 100));
    expect(bass, bass->count - 1, true, 50, TK_DIRECT);
    tk_service_release(0, TK_USB, 0, 48);
    assert(tk_trig_write(0, TK_CTL_VOICING, TK_VOICE_CLOSE));
    assert(tk_trig_write(1, TK_CTL_VOICING, TK_VOICE_CLOSE));

    /* The sequencer hands every step of such a track to the keyboard, and on a plain
     * track the one step that is locked to ROOT. */
    Events plain = {0};
    TkTrackBackend plain_backend = {.output = plain_sink, .context = &plain, .voices = 4};
    assert(tk_service_set_backend(2, &plain_backend));
    assert(tk_trig_lock_write(2, 5, TK_CTL_CHORD, TK_CHORD_PROG_ROOT, false));
    static TkSequencePolicy taken;
    tk_service_sequence_policy_for(&taken, &pattern);
    assert(taken.steps[0][0] == UINT32_MAX && taken.steps[1][1] == UINT32_MAX);
    assert(taken.steps[2][0] == 1u << 5 && !taken.steps[2][1]);
    assert(tk_service_seed_at_position(&pattern, 0, 2, 5, 8, &low, false));
    expect(&plain, plain.count - 1, true, 50, TK_DIRECT);
    assert(tk_trig_lock_write(2, 5, TK_CTL_CHORD, 0, true));
    assert(tk_service_set_backend(2, NULL));

    /* OCT puts a following track in one octave, whatever note its trigs and keys have:
     * the bass from C2, the line from C5. The same trigs under D minor 7 give D2 and F5. */
    assert(tk_trig_write(0, TK_CTL_FOLLOW_OCTAVE, 3));
    assert(tk_trig_write(1, TK_CTL_FOLLOW_OCTAVE, 6));
    assert(!tk_trig_write(0, TK_CTL_FOLLOW_OCTAVE, TK_FOLLOW_OCTAVES + 1));
    assert(tk_service_seed_at_position(&pattern, 0, 0, 8, 8, &low, false));
    assert(tk_service_seed_at_position(&pattern, 0, 1, 8, 8, &third, false));
    expect(bass, bass->count - 1, true, 38, TK_DIRECT);
    expect(line, line->count - 1, true, 77, TK_DIRECT);
    /* a step locks its own octave, and a step without a lock keeps the track's */
    assert(tk_trig_lock_write(0, 8, TK_CTL_FOLLOW_OCTAVE, 2, false));
    assert(!tk_trig_lock_write(0, 8, TK_CTL_VOICES, 2, false));
    assert(tk_service_seed_at_position(&pattern, 0, 0, 8, 8, &low, false));
    expect(bass, bass->count - 1, true, 26, TK_DIRECT);
    assert(tk_service_seed_at_position(&pattern, 0, 0, 9, 9, &low, false));
    expect(bass, bass->count - 1, true, 38, TK_DIRECT);
    tk_service_stop();
    /* a key of any octave plays there too */
    assert(tk_service_press(0, TK_USB, 0, 91, 91, 100));
    expect(bass, bass->count - 1, true, 38, TK_DIRECT);
    tk_service_release(0, TK_USB, 0, 91);

    /* The modes and octaves are stored with the pattern and mark it as using the progression. */
    static uint8_t bytes[TK_PATTERN_BYTES];
    static TkPattern copy;
    size_t size = tk_pattern_encode_into(&pattern, bytes, sizeof bytes);
    assert(size && tk_pattern_decode(&copy, bytes, size));
    assert(copy.tracks[0].params.chord == TK_CHORD_PROG_ROOT && copy.chord_count == 2);
    assert(copy.tracks[1].params.chord == TK_CHORD_PROG_TONE);
    assert(copy.tracks[0].params.follow_octave == 3 && copy.tracks[1].params.follow_octave == 6);
    unsigned locked = 0;
    for (unsigned i = 0; i < TK_LOCKED_STEPS; ++i)
        if (copy.steps[i].index == 9) {
            assert(copy.steps[i].locks.mask == 1u << TK_CTL_FOLLOW_OCTAVE &&
                   copy.steps[i].locks.values[TK_CTL_FOLLOW_OCTAVE] == 2);
            ++locked;
        }
    assert(locked == 1);
    /* OCT rides in the spare byte of the VCES word: a track at NOTE is stored as it always was */
    uint8_t record[TK_CONFIG_V2_BYTES], unset[TK_CONFIG_V2_BYTES];
    TkTrackConfig one = tk_track_defaults(), back;
    assert(tk_config_encode(&one, unset, sizeof unset) && !unset[8 + 22] &&
           unset[8 + 23] == one.params.voices);
    one.params.follow_octave = 5;
    assert(tk_config_encode(&one, record, sizeof record) && record[8 + 22] == 5);
    record[8 + 22] = 0;
    assert(!memcmp(record, unset, sizeof unset));
    record[8 + 22] = 5;
    assert(tk_config_decode(&back, record, sizeof record) && back.params.follow_octave == 5);
    record[8 + 22] = TK_FOLLOW_OCTAVES + 1;
    assert(!tk_config_decode(&back, record, sizeof record));
    tk_service_stop();
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(0, NULL) && tk_service_set_backend(1, NULL));
}

#include "track-net.h"
#include "performance-storage.h"
#include "performance-engine.h"
#include "performance-live.h"
#include "split-play.h"

int main(void)
{
    performance_storage();
    performance_engine();
    test_tonnetz();
    net_pattern_roundtrip();
    transport_chord_reads();
    net_live_ownership();
    stopped_sequence_audition();
    looping_progression();
    notes_timeline_edits_and_audition();
    edit_play_preserves_recorded_notes();
    named_step_recipe_matches_fixed_voicing();
    direct_notes();
    live_retrigs_keep_owned_pitches();
    full_pitch_pool_from_two_ports();
    steal_and_strum();
    arp_timing();
    late_arp_preserves_grid();
    sequence_and_learned_shape();
    pattern_controls();
    service_ownership();
    chord_display();
    manual_retrig_owns_arp_output();
    active_traversal_edits();
    traversal_edits_keep_active_locks();
    selector_retains_common_pitches();
    pattern_switch_keeps_held_keys();
    pattern_roundtrip();
    chord_memory_persists_with_track();
    chord_memory_tracks_current_root_and_recording();
    panel_build_types_latch_while_midi_types_stay_momentary();
    harmony_mod_offsets_leave_saved_chords_intact();
    copy_track_attachment();
    pattern_record_versions();
    pattern_progression_roundtrip();
    pattern_chord_root_octave();
    follows_shared_harmony();
    roots_and_tones_follow_shared_harmony();
    scale_follows_the_chord_without_retuning_notes();
    lead_voicing_keeps_chords_above_the_played_pitch();
    whole_progression_edits();
    copy_step_attachment();
    native_record_roundtrip();
    native_record_entries();
    track_native_checks();
    track_pool_checks();
    chord_copies();
    chord_building();
    folded_keyboard_pitches();
    chord_build_keeps_held_voicings();
    folded_tones_play_individually_and_restore_held_chords();
    folded_tones_bypass_packed_chords_and_feed_the_arp();
    revoice_changes_only_different_pitches();
    revoice_preserves_the_arp_gate_and_clock();
    recorded_build_survives_track_edits();
    automatic_inversions_keep_pitches_and_freeze_capture();
    capture_overflow_is_lazy_and_preserves_the_take();
    records_held_revoicing_in_beat_time();
    records_linked_chords_across_loop_wrap();
    split_failure_preserves_take(7);        /* The original trig could not be shortened. */
    split_failure_preserves_take(8);        /* The new trig could not be assigned its length. */
    split_failure_preserves_take(TK_STEPS); /* The attachment table filled during the split. */
    test_live_performance();
    test_split_tracks();
    test_pattern_split();
    test_split_row_leads_links();
}
