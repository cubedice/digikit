#include "../src/track-canopy.h"
#include "../../instrument-play/src/cf/shared-notes.h"

/* These tests share the public note sink with the original keyboard checks. */
static void performance_balanced(const Events *e)
{
    unsigned ons = 0;
    for (unsigned i = 0; i < e->count; ++i) {
        const TkNoteEvent *on = &e->events[i];
        if (!on->on)
            continue;
        ++ons;
        assert(on->pitch < 128 && on->velocity && on->velocity < 128);
        unsigned releases = 0;
        for (unsigned j = i + 1; j < e->count; ++j)
            if (e->events[j].token == on->token) {
                assert(!e->events[j].on && e->events[j].pitch == on->pitch);
                ++releases;
            }
        assert(releases == 1);
    }
    assert(ons * 2 == e->count);
}

static void test_gesture_attacks(void)
{
    Events e = {0};
    TkState s;
    tk_init(&s, sink, &e);
    tk_set_backend(&s, 3, false);
    TkParams p = tk_defaults();
    p.chord = TK_CHORD_MAJ;
    p.poly = 1;
    p.strum_ms = 60;
    const TkRecipe none = {0};
    assert(tk_configure(&s, &p, &none));
    const TkSeed seed = {.count = 1, .notes = {{60, 100, 0, 0}}};
    s.performance.style = TK_STYLE_DOWN;
    assert(tk_seed(&s, &seed));
    expect(&e, 0, true, 67, TK_DIRECT);
    tk_tick(&s, 29999, 14400);
    assert(e.count == 1);
    tk_tick(&s, 1, 0);
    expect(&e, 1, true, 64, TK_DIRECT);
    tk_stop_seed(&s);
    tk_tick(&s, 100000, 0);
    assert(e.count == 4);

    s.performance.style = TK_STYLE_ALT;
    for (unsigned i = 0; i < 2; ++i) {
        unsigned before = e.count;
        assert(tk_press(&s, TK_PANEL, 0, 1, 60, 100));
        expect(&e, before, true, i ? 67 : 60, TK_DIRECT);
        tk_tick(&s, 60000, 0);
        expect(&e, before + 2, true, i ? 60 : 67, TK_DIRECT);
        tk_release(&s, TK_PANEL, 0, 1);
    }

    s.performance = (TkPerformance){.style = TK_STYLE_HARP, .span = 2};
    unsigned before = e.count;
    assert(tk_seed(&s, &seed));
    tk_tick(&s, 60000, 0);
    const uint8_t harp[] = {60, 64, 67, 72, 76, 79, 84, 88, 91};
    unsigned rise = 0, held = 0;
    for (unsigned i = before; i < e.count; ++i) {
        if (e.events[i].on) {
            assert(rise < sizeof harp && e.events[i].pitch == harp[rise++]);
            ++held;
        } else
            --held;
        assert(held <= 3);
    }
    assert(rise == sizeof harp);
    tk_stop_seed(&s);

    /* A captured shape reproduces the player's slop, independent of tick size. */
    for (unsigned i = 0; i < 2; ++i) {
        s.performance = (TkPerformance){
            .style = i ? TK_STYLE_ROLL : TK_STYLE_SLOP, .velocity = 15, .jitter = 100};
        unsigned live = e.count;
        assert(tk_press(&s, TK_USB, 0, 2, 60, 100));
        uint32_t due = s.strum_due;
        assert(due && due < 60000);
        if (!i)
            assert(due != 30000);
        tk_tick(&s, due - 1u, 0);
        assert(e.count == live + 1);
        tk_tick(&s, 1, 0);
        assert(e.count == live + 2);
        tk_tick(&s, 60000, 0);
        tk_release(&s, TK_USB, 0, 2);
        unsigned saved = e.count;
        assert(tk_seed(&s, &seed) && s.strum_due == due);
        tk_tick(&s, 60000, 0);
        for (unsigned j = 0; j < 3; ++j) {
            assert(e.events[saved + j].pitch == e.events[live + j].pitch);
            assert(e.events[saved + j].velocity == e.events[live + j].velocity);
        }
        tk_stop_seed(&s);
    }
    performance_balanced(&e);
}

static void test_pattern_pulses(void)
{
    Events e = {0};
    TkState s;
    tk_init(&s, sink, &e);
    tk_set_backend(&s, 4, false);
    TkParams p = tk_defaults();
    p.arp = 1;
    p.chord = TK_CHORD_BUILD;
    p.swing = 60;
    p.gate = 50;
    s.performance.pattern = TK_PATTERN_PULSE;
    const TkRecipe none = {0};
    assert(tk_configure(&s, &p, &none));
    assert(tk_press(&s, TK_PANEL, 0, 1, 60, 95));
    tk_tick(&s, 0, 14400);
    expect(&e, 0, true, 60, TK_ARP);
    expect(&e, 1, true, 64, TK_ARP);
    expect(&e, 2, true, 67, TK_ARP);
    tk_tick(&s, 74999, 0);
    tk_set_build(&s, (TkBuild){.type = TK_BUILD_MIN, .extension = TK_BUILD_7});
    tk_revoice_build(&s);
    assert(e.count == 3);
    tk_tick(&s, 1, 0);
    assert(e.count == 6);
    tk_tick(&s, 75000, 0); /* The inserted seventh must not move the rest. */
    assert(e.count == 6);
    tk_tick(&s, 100000, 0);
    expect(&e, 6, true, 60, TK_ARP);
    expect(&e, 7, true, 63, TK_ARP);
    expect(&e, 8, true, 67, TK_ARP);
    expect(&e, 9, true, 70, TK_ARP);
    tk_mute_output(&s, true);
    assert(e.count == 14);
    tk_mute_output(&s, false);
    tk_tick(&s, 250000, 0);
    assert(e.count == 18);
    tk_retire_arp(&s);
    assert(e.count == 22);
    tk_panic(&s);
    performance_balanced(&e);

    /* PULSE can play the full voicing on a stock single-track sample. */
    e.count = 0;
    tk_set_backend(&s, 1, false);
    tk_set_copies(&s, TK_COPIES);
    assert(tk_press(&s, TK_USB, 0, 1, 60, 90));
    tk_tick(&s, 0, 14400);
    assert(e.count == 1 && e.events[0].copies == 3);
    assert(!memcmp(e.events[0].intervals, (int8_t[]){3, 7, 10}, 3));
    tk_panic(&s);
    performance_balanced(&e);
}

/* Pass the scheduler's actual notes through CANOPY's voice selection and wire
 * queue. The DSP uses the token bit to choose its bank and the snapshot to mix it. */
static bool canopy_pattern_note(void *context, const TkNoteEvent *event)
{
    IsnSnapshot snapshot = {.valid = 1};
    uint8_t lane = tk_canopy_voice_lane(event, &snapshot.lanes);
    return isn_submit_locked(context, event->token, event->pitch, event->velocity, event->on, lane,
                             &snapshot);
}

static void test_canopy_pattern_voices(void)
{
    IsnQueue queue = {0};
    MiEvent wire[8];
    TkState s;
    tk_init(&s, canopy_pattern_note, &queue);
    tk_set_backend(&s, 4, true);
    TkParams p = tk_defaults();
    p.arp = 1;
    p.order = TK_ORDER_PATTERN;
    p.chord = TK_CHORD_MIN7;
    const TkRecipe none = {0};
    const uint8_t chord[] = {60, 63, 67, 70};
    assert(tk_configure(&s, &p, &none));
    s.performance.pattern = TK_PATTERN_POCKET;
    assert(tk_press(&s, TK_PANEL, 0, 1, 60, 100));
    tk_tick(&s, 0, 14400);
    assert(isn_take(&queue, wire) == 4 && wire[0].shared_lanes == 1);
    for (unsigned i = 0; i < 4; ++i) {
        assert(wire[i].kind == MI_NOTE_ON && wire[i].note == chord[i]);
        assert(!(wire[i].token & ISN_ARP_TOKEN));
    }
    tk_tick(&s, 125000, 0); /* Hold the whole chord through the tie. */
    assert(queue.active_count == 4 && !queue.count);
    tk_tick(&s, 62500, 0);
    assert(!queue.active_count && isn_take(&queue, wire) == 4);
    for (unsigned i = 0; i < 4; ++i)
        assert(wire[i].kind == MI_NOTE_OFF && !(wire[i].token & ISN_ARP_TOKEN));
    tk_panic(&s);

    /* BLOOM starts with just the root. Each ADD must leave all prior voices up. */
    s.performance.pattern = TK_PATTERN_BLOOM;
    const TkSeed seed = {.count = 1, .notes = {{60, 100, 0, 0}}};
    assert(tk_seed(&s, &seed));
    for (unsigned i = 0; i <= 12; ++i) {
        tk_tick(&s, i ? 125000 : 0, 14400);
        if (!(i % 4)) {
            assert(isn_take(&queue, wire) == 1 && wire[0].shared_lanes == 1);
            assert(wire[0].note == chord[i / 4] && !(wire[0].token & ISN_ARP_TOKEN));
        }
        assert(queue.active_count == i / 4 + 1 && !queue.count);
    }
    tk_stop_seed(&s);
    assert(!queue.active_count && isn_take(&queue, wire) == 4);

    /* Ordinary order still plays one timed voice. A live PAD + ARP blend
     * keeps both banks and the Sound's own mix even during a pattern. */
    s.performance.pattern = TK_PATTERN_OFF;
    p.order = TK_ORDER_UP;
    assert(tk_configure(&s, &p, &none));
    assert(tk_press(&s, TK_PANEL, 0, 1, 60, 100));
    tk_tick(&s, 0, 14400);
    assert(isn_take(&queue, wire) == 1 && !wire[0].shared_lanes);
    assert(wire[0].token & ISN_ARP_TOKEN);
    tk_panic(&s);
    assert(!queue.active_count && isn_take(&queue, wire) == 1);
    p.poly = 1;
    p.chord = TK_CHORD_PLAY;
    p.order = TK_ORDER_PATTERN;
    s.performance.pattern = TK_PATTERN_POCKET;
    assert(tk_configure(&s, &p, &none));
    assert(tk_press(&s, TK_PANEL, 0, 1, 60, 100));
    tk_tick(&s, 0, 14400);
    assert(isn_take(&queue, wire) == 2 && !wire[0].shared_lanes);
    assert(!(wire[0].token & ISN_ARP_TOKEN) && (wire[1].token & ISN_ARP_TOKEN));
    tk_panic(&s);
    assert(!queue.active_count && isn_take(&queue, wire) == 2);
}

static void test_performance_steps(void)
{
    Events e = {0};
    TkState s;
    tk_init(&s, sink, &e);
    tk_set_backend(&s, 4, false);
    TkParams p = tk_defaults();
    p.arp = 1;
    p.chord = TK_CHORD_MIN7;
    p.octaves = -1;
    p.gate = 10;
    p.reset = TK_RESET_CONTINUE;
    s.performance = (TkPerformance){.pattern = TK_PATTERN_USER, .rotation = 1};
    s.performance.hit[15] = (TkHit){TK_HIT_ALL, 77, 100};
    s.performance.hit[0] = (TkHit){.action = TK_HIT_TIE};
    s.performance.hit[2] = (TkHit){.action = TK_HIT_TOP};
    const TkRecipe none = {0};
    const TkSeed seed = {.count = 1, .notes = {{60, 100, 0, 0}}};
    assert(tk_configure(&s, &p, &none));
    assert(tk_seed(&s, &seed));
    tk_tick(&s, 0, 14400);
    assert(e.count == 4 && e.events[3].velocity == 77);
    tk_tick(&s, 125000, 0);
    assert(e.count == 4); /* No gap and no retrigger across TIE. */
    tk_tick(&s, 12500, 0);
    assert(e.count == 8);
    tk_tick(&s, 112500, 0);
    assert(e.count == 8);
    tk_tick(&s, 125000, 0);
    expect(&e, 8, true, 70, TK_ARP);
    assert(e.events[8].velocity == 100);
    tk_tick(&s, 10000, 0);
    uint64_t next = s.next;
    assert(tk_seed(&s, &seed) && s.next == next && e.count == 9);
    tk_tick(&s, 13 * 125000 - 10000, 0);
    expect(&e, 10, true, 48, TK_ARP);
    expect(&e, 13, true, 58, TK_ARP);
    tk_stop_transport(&s);
    performance_balanced(&e);

    /* Probability skips the attack, not the clock. */
    e.count = 0;
    s.performance.rotation = 0;
    for (unsigned i = 0; i < 16; ++i)
        s.performance.hit[i] = (TkHit){TK_HIT_ROOT, 0, 50};
    tk_panic(&s);
    assert(tk_seed(&s, &seed));
    tk_tick(&s, 0, 14400);
    for (unsigned i = 1; i < 16; ++i)
        tk_tick(&s, 125000, 0);
    assert(s.cursor == 16);
    tk_stop_seed(&s);
    assert(e.count && e.count < 32);
    performance_balanced(&e);

    /* A short gate should still let BLOOM layer each new tone over all the
     * previous notes. Each pitch gets exactly one attack in the first bar. */
    e.count = 0;
    tk_panic(&s);
    s.performance = (TkPerformance){.pattern = TK_PATTERN_BLOOM};
    for (unsigned i = 0; i < 16; ++i)
        s.performance.hit[i] = tk_performance_hit(&s.performance, i);
    assert(tk_seed(&s, &seed));
    tk_tick(&s, 0, 14400);
    for (unsigned i = 1; i < 16; ++i) {
        if (i == 6)
            s.performance.pattern = TK_PATTERN_USER;
        tk_tick(&s, 125000, 0);
        assert(e.count == 1 + i / 4);
    }
    expect(&e, 0, true, 60, TK_ARP);
    expect(&e, 1, true, 63, TK_ARP);
    expect(&e, 2, true, 67, TK_ARP);
    expect(&e, 3, true, 70, TK_ARP);
    tk_tick(&s, 12500, 0);
    assert(e.count == 8);
    performance_balanced(&e);
    tk_stop_seed(&s);
}

static void test_pattern_members(void)
{
    /* A monophonic arp can still address all sixteen held pitches. Play them
     * high to low so each HIT has to pick its member from the sorted chord. */
    static const uint8_t actions[] = {
        TK_HIT_ROOT,       TK_HIT_SECOND,     TK_HIT_THIRD,     TK_HIT_FOURTH,
        TK_HIT_FIFTH,      TK_HIT_SIXTH,      TK_HIT_SEVENTH,   TK_HIT_EIGHTH,
        TK_HIT_NINTH,      TK_HIT_TENTH,      TK_HIT_ELEVENTH,  TK_HIT_TWELFTH,
        TK_HIT_THIRTEENTH, TK_HIT_FOURTEENTH, TK_HIT_FIFTEENTH, TK_HIT_SIXTEENTH,
    };
    TkState s;
    Events e = {0};
    tk_init(&s, sink, &e);
    tk_set_backend(&s, 1, false);
    TkParams p = tk_defaults();
    p.arp = 1;
    p.voices = 1;
    s.performance.pattern = TK_PATTERN_USER;
    assert(tk_configure(&s, &p, &(TkRecipe){0}));
    for (unsigned i = 0; i < sizeof actions; ++i) {
        s.performance.hit[i].action = actions[i];
        assert(tk_press(&s, TK_USB, 0, 75 - i, 75 - i, 95 - i));
    }
    for (unsigned i = 0; i < sizeof actions; ++i) {
        tk_tick(&s, i ? 62500 : 0, 14400);
        expect(&e, 2 * i, true, 60 + i, TK_ARP);
        assert(e.events[2 * i].velocity == 80 + i && !e.events[2 * i].copies);
        tk_tick(&s, 62500, 0); /* A numbered hit never ties the previous gate. */
        expect(&e, 2 * i + 1, false, 60 + i, TK_ARP);
        assert(e.count == 2 * i + 2);
    }
    tk_panic(&s);
    performance_balanced(&e);

    /* A shorter sequenced USER voicing falls back to TOP only when the
     * requested member is missing. */
    e.count = 0;
    p.chord = TK_CHORD_USER;
    const TkRecipe user = {.count = 6,
                           .notes = {{0, 0}, {4, 0}, {7, 0}, {11, 0}, {14, 0}, {17, 0}}};
    s.performance.hit[0] = (TkHit){.action = TK_HIT_FIFTH, .velocity = 88};
    s.performance.hit[1] = (TkHit){.action = TK_HIT_SIXTEENTH};
    assert(tk_configure(&s, &p, &user));
    assert(tk_seed(&s, &(TkSeed){.count = 1, .notes = {{60, 100, 0, 0}}}));
    tk_tick(&s, 0, 14400);
    expect(&e, 0, true, 74, TK_ARP);
    assert(e.events[0].velocity == 88);
    tk_tick(&s, 125000, 0);
    expect(&e, 2, true, 77, TK_ARP);
    tk_stop_seed(&s);
    performance_balanced(&e);
}

static void test_free_melody(void)
{
    Events e = {0};
    TkState s;
    tk_init(&s, sink, &e);
    tk_set_backend(&s, 4, false);
    TkParams p = tk_defaults();
    p.poly = 1;
    p.chord = TK_CHORD_BUILD;
    const TkRecipe none = {0};
    s.performance.split = TK_SPLIT_SCALE;
    assert(tk_configure(&s, &p, &none));
    assert(tk_press(&s, TK_PANEL, 0, 1, 60, 90));
    assert(tk_press_tone(&s, TK_PANEL, 0, 2, 43, 80, 0, -1));
    expect(&e, 3, true, 43, TK_DIRECT);
    assert(e.count == 4 && tk_held_build(&s, 60).count == 3);
    tk_release(&s, TK_PANEL, 0, 1);
    assert(e.count == 7);
    tk_release(&s, TK_PANEL, 0, 2);
    expect(&e, 7, false, 43, TK_DIRECT);

    s.performance = (TkPerformance){.zone = 4};
    p.arp = 1;
    p.poly = 0;
    assert(tk_configure(&s, &p, &none));
    assert(tk_press(&s, TK_DIN, 0, 60, 60, 100));
    tk_tick(&s, 0, 14400);
    assert(tk_press_tone(&s, TK_DIN, 0, 79, 79, 91, 0, -1));
    expect(&e, 8, true, 60, TK_ARP);
    expect(&e, 9, true, 79, TK_DIRECT);
    tk_tick(&s, 125000, 0);
    expect(&e, 11, true, 64, TK_ARP);
    tk_release(&s, TK_DIN, 0, 79);
    expect(&e, 12, false, 79, TK_DIRECT);
    tk_tick(&s, 125000, 0);
    expect(&e, 14, true, 67, TK_ARP);
    tk_panic(&s);
    performance_balanced(&e);

    e.count = 0;
    p.arp = 0;
    p.poly = 1;
    assert(tk_configure(&s, &p, &none));
    tk_set_build(&s, (TkBuild){.type = TK_BUILD_MIN, .extension = TK_BUILD_7});
    assert(tk_press_gesture(&s, TK_DIN, 0, 60, 60, 100, 1, -1));
    /* A melody at the chord's own pitch shares it despite its glide ticket. */
    assert(tk_press_tone(&s, TK_PANEL, 0, 2, 60, 85, 2, -1));
    tk_release(&s, TK_PANEL, 0, 2);
    assert(e.count == 4 && !s.free_notes);
    /* A different pitch takes the fourth voice only for as long as held. */
    assert(tk_press_tone(&s, TK_DIN, 0, 79, 79, 91, 3, -1));
    expect(&e, 4, false, 70, TK_DIRECT);
    expect(&e, 5, true, 79, TK_DIRECT);
    tk_release(&s, TK_DIN, 0, 79);
    expect(&e, 6, false, 79, TK_DIRECT);
    expect(&e, 7, true, 70, TK_DIRECT);
    assert(!s.free_notes);
    tk_release(&s, TK_DIN, 0, 60);
    assert(e.count == 12 && !s.key_count && !s.direct_count);
    performance_balanced(&e);
}

static void test_harp_melody(void)
{
    Events e = {0};
    TkState s;
    tk_init(&s, sink, &e);
    tk_set_backend(&s, 3, false);
    TkParams p = tk_defaults();
    p.poly = 1;
    p.strum_ms = 50;
    p.chord = TK_CHORD_BUILD;
    s.performance = (TkPerformance){.split = TK_SPLIT_SCALE, .style = TK_STYLE_HARP, .span = 1};
    assert(tk_configure(&s, &p, &(TkRecipe){0}));
    assert(tk_press(&s, TK_PANEL, 0, 1, 60, 90));
    tk_tick(&s, 40000, 14400);
    expect(&e, 6, true, 76, TK_DIRECT);
    /* Playing a melody mid-sweep should not trigger the earlier octaves again. */
    assert(tk_press_tone(&s, TK_PANEL, 0, 2, 43, 80, 0, -1));
    expect(&e, 7, false, 67, TK_DIRECT);
    expect(&e, 8, true, 43, TK_DIRECT);
    tk_tick(&s, 9999, 0);
    assert(e.count == 9);
    tk_tick(&s, 1, 0);
    expect(&e, 10, true, 79, TK_DIRECT);
    tk_release(&s, TK_PANEL, 0, 2);
    expect(&e, 11, false, 43, TK_DIRECT);
    tk_tick(&s, 100000, 0);
    assert(e.count == 12 && !s.free_notes);
    assert(tk_press_tone(&s, TK_PANEL, 0, 2, 60, 80, 0, -1));
    tk_release(&s, TK_PANEL, 0, 2);
    expect(&e, 12, true, 60, TK_DIRECT);
    expect(&e, 13, false, 60, TK_DIRECT);
    tk_release(&s, TK_PANEL, 0, 1);
    performance_balanced(&e);
}

static void performance_engine(void)
{
    test_gesture_attacks();
    test_pattern_pulses();
    test_canopy_pattern_voices();
    test_performance_steps();
    test_pattern_members();
    test_free_melody();
    test_harp_melody();
}
