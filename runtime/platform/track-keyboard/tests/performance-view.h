/* Hosted by trig-view.c, using the same stock page, button and drawing fixtures. */
#include "../src/performance-view.h"
#include "../src/trig-view.h"

static TkPerformance saved_performance;
static uint8_t invalid_parent;
static TkState performance_state;

uint8_t tk_trig_pitches(uint8_t track, TkPitch notes[TK_NOTES])
{
    assert(track == selected_track);
    return tk_pattern_pitches(&performance_state, notes);
}

bool tk_trig_performance(uint8_t track, TkPerformance *p, bool store)
{
    assert(track == selected_track && track < TK_TRACKS);
    if (store) {
        assert(tk_performance_valid(p));
        assert(p->source != track + 1 && p->lead != track + 1);
        if (invalid_parent && p->source == invalid_parent)
            return false;
        saved_performance = *p;
    } else
        *p = saved_performance;
    return true;
}

/* The pattern editor is already open. Work on an isolated USER rhythm. */
static void test_pattern_note_editor(void)
{
    TkPerformance previous = saved_performance;
    saved_performance = (TkPerformance){.pattern = TK_PATTERN_USER};
    tk_trig_draw(view, bitmap);
    assert(!strcmp(labels[0][4], "NOTE") && !strcmp(labels[1][4], "REST"));
    assert(!labels[0][5][0] && !labels[0][6][0]);
    assert(turn(6, 60) && turn(7, -20) && !tk_hit_used(saved_performance.hit[0]));
    /* No predecessor on an empty pattern. Both directions skip TIE. */
    assert(turn(5, -4) && saved_performance.hit[0].action == TK_HIT_TOP);
    assert(turn(5, 4) && saved_performance.hit[0].action == TK_HIT_REST);
    assert(turn(5, 16) && saved_performance.hit[0].action == TK_HIT_FOURTH);
    /* Directly played notes arrive out of order. Rank uses the actual
     * deduplicated input, even if an ordinary arp has an octave spread. */
    performance_state.params = tk_defaults();
    performance_state.params.octaves = 2;
    performance_state.key_count = 5;
    static const uint8_t pitches[] = {57, 53, 50, 60, 50};
    for (unsigned i = 0; i < sizeof pitches; ++i)
        performance_state.keys[i] = (TkKey){.pitch = pitches[i], .velocity = 100};
    unsigned refresh = invalidations;
    tk_perform_refresh();
    assert(invalidations == refresh + 1);
    tk_trig_draw(view, bitmap);
    assert(!strcmp(labels[1][7], "> C") && !labels[0][7][0]);
    tk_perform_refresh();
    assert(invalidations == refresh + 1);
    assert(turn(5, 4) && saved_performance.hit[0].action == TK_HIT_FIFTH);
    assert(turn(5, 44) && saved_performance.hit[0].action == TK_HIT_SIXTEENTH);
    assert(!strcmp(last_toast, "Rhythm 16TH > C"));
    tk_trig_draw(view, bitmap);
    assert(!strcmp(labels[1][4], "16TH") && !strcmp(labels[1][7], "> C"));
    performance_state.keys[3].pitch = 61;
    tk_trig_draw(view, bitmap);
    assert(!strcmp(labels[1][7], "> C#"));
    performance_state.key_count = 0;
    tk_trig_draw(view, bitmap);
    assert(!labels[1][7][0]);
    /* The full chord and additions remain close to REST. */
    assert(turn(5, -64) && turn(5, -8) && saved_performance.hit[0].action == TK_HIT_ALL);
    assert(turn(5, -12) && saved_performance.hit[0].action == TK_HIT_ADD4);
    assert(turn(5, 20) && saved_performance.hit[0].action == TK_HIT_REST);

    /* A tied chain can wrap. Deleting the preceding attack under ROT clears
     * precisely that chain. The next independent hit survives. */
    assert(tk_perform_pad(15) && turn(5, 4));
    assert(tk_perform_pad(0) && turn(5, -4) && saved_performance.hit[0].action == TK_HIT_TIE);
    assert(turn(6, 70) && !saved_performance.hit[0].velocity);
    assert(turn(7, -25) && saved_performance.hit[0].chance == 75);
    tk_trig_draw(view, bitmap);
    assert(!strcmp(labels[1][4], "TIE") && !labels[0][5][0] && !strcmp(labels[1][6], "75"));
    assert(tk_perform_pad(1) && turn(5, -4));
    assert(tk_perform_pad(2) && turn(5, 8));
    assert(tk_perform_led(LED_TRIG) == 0x21 && tk_perform_led(LED_TRIG + 1) == 0x21);
    assert(turn(3, 4) && tk_perform_pad(0) && turn(5, -4));
    assert(!tk_hit_used(saved_performance.hit[15]) && !tk_hit_used(saved_performance.hit[0]) &&
           !tk_hit_used(saved_performance.hit[1]) &&
           saved_performance.hit[2].action == TK_HIT_SECOND);
    assert(tk_perform_led(LED_TRIG + 1) == 1 && tk_perform_led(LED_TRIG + 2) == 1);

    /* Old orphan ties display as rests. Simply viewing them changes no data. */
    saved_performance.hit[0].action = saved_performance.hit[1].action = TK_HIT_TIE;
    TkPerformance legacy = saved_performance;
    assert(tk_perform_pad(1));
    tk_trig_draw(view, bitmap);
    assert(!strcmp(labels[1][4], "REST") && tk_perform_led(LED_TRIG + 2) == 1);
    assert(!memcmp(&legacy, &saved_performance, sizeof legacy));
    assert(tk_perform_pad(0));
    saved_performance = previous;
    tk_trig_draw(view, bitmap);
}

static void test_performance_view(void)
{
    active = true;
    record = held = false;
    selected_track = 0;
    config = tk_defaults();
    focus = 0;
    view[SHOW_VALUES] = 0;
    write(view, PAGE_INDEX, KEYS_PAGE);
    tk_trig_draw(view, bitmap);

    /* STRM opens a single detail. D remains time and no style turns it on. */
    assert(key(44, 1) && key(44, 16));
    assert(tk_perform_shown(0, KEYS_PAGE, true));
    assert(!strcmp(last_toast, "Strum"));
    assert(!tk_perform_pad(0) && tk_perform_led(LED_TRIG) == -1);
    assert(turn(1, 2) && saved_performance.style == TK_STYLE_UP);
    assert(turn(1, 10) && saved_performance.style == TK_STYLE_SLOP);
    assert(!config.strum_ms);
    assert(turn(4, 44) && config.strum_ms == 44);
    assert(turn(2, -4) && turn(3, 3));
    performance_state.params = tk_defaults();
    performance_state.params.chord = TK_CHORD_MIN7;
    performance_state.keys[0] = (TkKey){.pitch = 50, .velocity = 100};
    performance_state.key_count = 1;
    tk_trig_draw(view, bitmap);
    assert(!strcmp(attack_legend[0], "D") && !strcmp(attack_legend[1], "F") &&
           !strcmp(attack_legend[2], "A") && !strcmp(attack_legend[3], "C"));
    performance_state.key_count = 0;
    assert(!strcmp(labels[1][0], "SLOP") && !strcmp(labels[0][3], "44"));
    assert(!strcmp(labels[0][1], "61") && !strcmp(labels[0][2], "14"));
    assert(widget_draw[3].code == PARAMETER_CFADE && widget_draw[3].raw == (44 * 127 / 500) << 8);
    focus = 0;
    tk_trig_draw(view, bitmap);
    assert(!strcmp(labels[0][1], "JITR") && !strcmp(labels[0][2], "VEL") &&
           !strcmp(labels[0][3], "TIME"));
    view[SHOW_VALUES] = 1;
    tk_trig_draw(view, bitmap);
    assert(!strcmp(labels[0][3], "44") && !strcmp(labels[0][1], "61") &&
           !strcmp(labels[0][2], "14"));
    view[SHOW_VALUES] = 0;
    held = true;
    write(editor, HELD_STEP_MASK, 1u << 17);
    assert(turn(4, 6) && strum_lock == 50 && config.strum_ms == 44);
    focus = 0;
    tk_trig_draw(view, bitmap);
    assert(locks_drawn == 1 && !strcmp(labels[0][3], "50"));
    assert(key(44, 1) && key(44, 16) && strum_lock < 0);
    held = false;
    assert(config.strum_ms == 44 && tk_perform_active());
    assert(turn(1, 4) && saved_performance.style == TK_STYLE_HARP);
    assert(turn(2, 4) && saved_performance.span == 2);
    assert(turn(8, 4) && key(KEY_RIGHT, 1) && key(KEY_RIGHT, 16));
    assert(!tk_perform_pad(0) && turn(4, -44) && !config.strum_ms);
    assert(key(KEY_NO, 1) && key(KEY_NO, 16));
    assert(!tk_perform_shown(0, KEYS_PAGE, true));

    /* ORDR opens the pattern immediately. TRIGs move the cursor without writing.
     * The first edit detaches the preset in place, preserving all other steps. */
    write(view, PAGE_INDEX, ARP_PAGE);
    assert(key(42, 1) && key(42, 16));
    assert(!strcmp(last_toast, "Rhythm"));
    assert(key(41, 1) && key(41, 16) && turn(1, 12) && !config.arp);
    labels[0][0][0] = labels[1][0][0] = 0;
    tk_trig_draw(view, bitmap);
    assert(!labels[0][0][0] && !labels[1][0][0] &&
           !strcmp(labels[1][1], tk_trig_orders[config.order]));
    assert(!strcmp(labels[0][1], "ORDR") && !strcmp(labels[1][5], "PUSH B FOR BRKN"));
    assert(!tk_perform_pad(0) && tk_perform_led(LED_TRIG) == -1);
    assert(key(42, 1) && key(42, 16) && saved_performance.pattern == TK_PATTERN_BROKEN);
    test_pattern_note_editor();
    assert(key(42, 1) && key(42, 16) && !saved_performance.pattern);
    assert(turn(2, 4) && turn(3, 12));
    TkPerformance before = saved_performance;
    assert(before.pattern == TK_PATTERN_BROKEN && before.rotation == 3);
    assert(tk_perform_pad(3) && !tk_perform_pad(16));
    assert(tk_perform_led(LED_TRIG + 3) == 0x71 && tk_perform_led(LED_PAGE) == -1);
    tk_trig_draw(view, bitmap);
    assert(!strcmp(labels[1][3], "4") && !strcmp(labels[1][4], "1ST"));
    assert(turn(5, 16) && turn(6, 52) && turn(7, -40));
    assert(saved_performance.pattern == TK_PATTERN_USER);
    for (unsigned i = 0; i < 16; ++i) {
        TkHit h = tk_performance_hit(&saved_performance, i);
        if (i == 3)
            assert(h.action == TK_HIT_FIFTH && h.velocity == 52 && h.chance == 60);
        else
            assert(h.action == tk_performance_hit(&before, i).action);
    }
    TkPerformance user = saved_performance;
    config.order = TK_ORDER_DOWN;
    assert(key(42, 1) && key(42, 16));
    tk_trig_draw(view, bitmap);
    assert(!strcmp(labels[1][1], "DOWN") && !strcmp(labels[1][5], "PUSH B FOR USER"));
    assert(turn(3, 4) && turn(4, 4) && turn(5, 4) && turn(6, 4) && turn(7, -4));
    assert(key(42, 1) && key(42, 16) && !memcmp(&saved_performance, &user, sizeof user));
    assert(config.order == TK_ORDER_DOWN && !config.arp);
    assert(tk_perform_pad(6) && tk_perform_led(LED_TRIG + 3) == 0x41);
    /* A second preset can't silently replace an edited phrase. */
    assert(turn(2, -24) && saved_performance.pattern == TK_PATTERN_PULSE);
    assert(turn(5, 4));
    tk_trig_draw(view, bitmap);
    assert(turn(6, 8) && key(KEY_NO, 1) && key(KEY_NO, 16));
    assert(saved_performance.pattern == TK_PATTERN_PULSE);
    assert(saved_performance.hit[0].velocity == 52);
    assert(turn(5, 4) && key(KEY_YES, 1) && key(KEY_YES, 16));
    assert(saved_performance.pattern == TK_PATTERN_USER && !saved_performance.hit[0].velocity);
    assert(tk_performance_hit(&saved_performance, 6).action == TK_HIT_ROOT);

    /* H and the arrows must not open another editor or release rhythm pads. */
    assert(key(KEY_RIGHT, 1) && key(KEY_RIGHT, 16));
    assert(turn(8, 4) && key(48, 1) && key(48, 16) && tk_perform_pad(8));
    assert(key(KEY_NO, 1) && key(KEY_NO, 16) && !tk_perform_active());
    /* Direct KEYS G. Skip this track in the source picker in both directions. */
    write(view, PAGE_INDEX, KEYS_PAGE);
    assert(key(47, 1) && key(47, 16));
    assert(!strcmp(last_toast, "Live input"));
    assert(!tk_perform_pad(0) && tk_perform_led(LED_TRIG) == -1);
    assert(turn(1, 24) && turn(2, 8) && turn(3, 4));
    assert(saved_performance.zone == 6 && saved_performance.split == TK_SPLIT_OFF);
    assert(saved_performance.source == 2);
    assert(turn(4, 12) && turn(5, -8) && turn(6, 62) && turn(7, 4));
    tk_trig_draw(view, bitmap);
    assert(!strcmp(labels[1][0], "C5") && !strcmp(labels[1][2], "T02"));
    assert(!strcmp(labels[1][3], "FULL") && !strcmp(labels[1][4], "-2"));
    assert(!strcmp(labels[1][5], "62") && !strcmp(labels[0][6], "LGTO"));
    assert(widget_draw[6].code == PARAMETER_RTRG && widget_draw[6].raw == 0x100);
    assert(turn(3, -4) && !saved_performance.source);
    invalid_parent = 2;
    assert(turn(3, 4) && saved_performance.source == 3);
    assert(turn(3, -4) && !saved_performance.source);
    invalid_parent = 0;
    /* The retired Split slot and H both stay empty. */
    saved_performance.lead = 2;
    tk_trig_draw(view, bitmap);
    assert(!labels[0][1][0] && !labels[1][1][0]);
    assert(!labels[0][7][0] && !labels[1][7][0]);
    assert(turn(8, -4) && !tk_perform_pad(8) && saved_performance.lead == 2);
    assert(key(48, 1) && key(48, 16));
    assert(key(KEY_LEFT, 1) && key(KEY_LEFT, 16) && !tk_perform_pad(8));
    tk_trig_draw(view, bitmap);
    assert(!strcmp(labels[0][2], "FROM") && !labels[0][7][0] && !labels[1][7][0]);
    assert(key(KEY_NO, 1) && key(KEY_NO, 16));
    write(view, PAGE_INDEX, ARP_PAGE);
    assert(key(42, 1) && key(42, 16) && tk_perform_pad(8));
    /* A hidden or retired TRIG view cannot own any key or light. */
    view[0x30] = 1;
    assert(!tk_perform_pad(5) && tk_perform_led(LED_TRIG) == -1);
    view[0x30] = 0;
    assert(!tk_perform_shown(1, ARP_PAGE, true));
    assert(!tk_perform_pad(5) && !tk_perform_turn(view, 5, 4));
    assert(!tk_perform_key(view, KEY_RIGHT, 1));

    /* An old LEAD route cannot become a self route on a paste. */
    selected_track = 7;
    saved_performance.lead = 8;
    tk_perform_open(view, selected_track, KEYS_PAGE, TK_TAB_INPUT);
    assert(tk_perform_turn(view, 6, 1) && !saved_performance.lead);
    tk_perform_close();
    selected_track = 0;
}
