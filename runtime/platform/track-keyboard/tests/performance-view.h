/* Hosted by trig-view.c, using the same stock page, button and drawing fixtures. */
#include "../src/performance-view.h"
#include "../src/trig-view.h"

static TkPerformance saved_performance;
static uint8_t invalid_parent;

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

static void test_performance_view(void)
{
    active = true;
    record = held = false;
    selected_track = 0;
    config = tk_defaults();
    config.strum_ms = 32;
    write(view, PAGE_INDEX, KEYS_PAGE);
    tk_trig_draw(view, bitmap);

    /* STRM leads to the attack editor. The other rows must not turn the
     * underlying CHRD, VCES or POOL controls or take the ordinary keyboard. */
    assert(key(44, 1) && key(44, 16));
    assert(tk_perform_shown(0, KEYS_PAGE, true));
    assert(!strcmp(last_toast, "Strum style (1/3)"));
    assert(!tk_perform_pad(0) && tk_perform_led(LED_TRIG) == -1);
    assert(turn(1, 2) && saved_performance.style == TK_STYLE_UP);
    assert(turn(1, 10) && saved_performance.style == TK_STYLE_SLOP);
    assert(turn(2, 12) && config.strum_ms == 44);
    assert(turn(3, -4) && turn(4, 3));
    tk_trig_draw(view, bitmap);
    assert(!strcmp(labels[1][0], "SLOP") && !strcmp(labels[1][1], "44"));
    assert(!strcmp(labels[1][2], "61") && !strcmp(labels[1][3], "14"));
    assert(turn(1, 4) && saved_performance.style == TK_STYLE_HARP);
    assert(turn(5, 4) && saved_performance.span == 2);
    assert(key(KEY_NO, 1) && key(KEY_NO, 16));
    assert(!tk_perform_shown(0, KEYS_PAGE, true));

    /* ORDR opens the pattern immediately. TRIGs move the cursor without writing.
     * The first edit detaches the preset in place, preserving all other steps. */
    write(view, PAGE_INDEX, ARP_PAGE);
    assert(key(42, 1) && key(42, 16));
    assert(!strcmp(last_toast, "Arp pattern (2/3)"));
    assert(key(41, 1) && key(41, 16) && config.arp);
    assert(turn(2, 4) && turn(3, 12));
    TkPerformance before = saved_performance;
    assert(before.pattern == TK_PATTERN_BROKEN && before.rotation == 3);
    assert(tk_perform_pad(3) && !tk_perform_pad(16));
    assert(tk_perform_led(LED_TRIG + 3) == 0x71 && tk_perform_led(LED_PAGE) == -1);
    tk_trig_draw(view, bitmap);
    assert(!strcmp(labels[1][3], "4") && !strcmp(labels[1][4], "ROOT"));
    assert(turn(5, 24) && turn(6, 52) && turn(7, -40));
    assert(saved_performance.pattern == TK_PATTERN_USER);
    for (unsigned i = 0; i < 16; ++i) {
        TkHit h = tk_performance_hit(&saved_performance, i);
        if (i == 3)
            assert(h.action == TK_HIT_TIE && h.velocity == 52 && h.chance == 60);
        else
            assert(h.action == tk_performance_hit(&before, i).action);
    }
    assert(tk_perform_pad(6) && tk_perform_led(LED_TRIG + 3) == 0x21);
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

    /* Input routing skips this track in the source picker in both directions. */
    assert(key(KEY_RIGHT, 1) && key(KEY_RIGHT, 16));
    assert(!strcmp(last_toast, "Input 3/3 H=melody"));
    assert(!tk_perform_pad(0) && tk_perform_led(LED_TRIG) == -1);
    assert(turn(1, 24) && turn(2, 8) && turn(3, 4));
    assert(saved_performance.zone == 6 && saved_performance.split == TK_SPLIT_CHORD);
    assert(saved_performance.source == 2);
    assert(turn(4, 12) && turn(5, -8) && turn(6, 62) && turn(7, 4));
    tk_trig_draw(view, bitmap);
    assert(!strcmp(labels[1][0], "C4") && !strcmp(labels[1][2], "T02"));
    assert(!strcmp(labels[1][3], "FULL") && !strcmp(labels[1][4], "-2"));
    assert(!strcmp(labels[1][5], "62") && !strcmp(labels[1][6], "ON"));
    assert(turn(3, -4) && !saved_performance.source);
    invalid_parent = 2;
    assert(turn(3, 4) && saved_performance.source == 3);
    assert(turn(3, -4) && !saved_performance.source);
    invalid_parent = 0;
    /* H routes melody on INPUT. Self replaces T01, leaving T02 as the first turn.
     * The press still navigates and turning H on the other tabs still selects pages. */
    saved_performance.lead = 1; /* A track pasted onto its own melody destination. */
    tk_trig_draw(view, bitmap);
    assert(!strcmp(labels[0][7], "LEAD") && !strcmp(labels[1][7], "SELF"));
    assert(turn(8, -4) && !saved_performance.lead);
    assert(turn(8, 2) && !saved_performance.lead);
    assert(turn(8, 2) && saved_performance.lead == 2);
    assert(turn(8, 64) && saved_performance.lead == 16);
    tk_trig_draw(view, bitmap);
    assert(!strcmp(labels[1][7], "T16") && !strcmp(labels[1][2], "OFF"));
    assert(key(48, 1) && key(48, 16));
    tk_trig_draw(view, bitmap);
    assert(!strcmp(labels[0][7], "PAGE") && !strcmp(labels[1][7], "1/3"));
    assert(turn(8, 4) && tk_perform_pad(8));
    assert(turn(8, 4) && !tk_perform_pad(8));
    assert(saved_performance.lead == 16 && saved_performance.split == TK_SPLIT_CHORD);
    assert(turn(8, -56) && saved_performance.lead == 2);
    assert(turn(8, -4) && !saved_performance.lead);
    assert(key(KEY_LEFT, 1) && key(KEY_LEFT, 16) && tk_perform_pad(8));
    /* A hidden or retired TRIG view cannot own any key or light. */
    view[0x30] = 1;
    assert(!tk_perform_pad(5) && tk_perform_led(LED_TRIG) == -1);
    view[0x30] = 0;
    assert(!tk_perform_shown(1, ARP_PAGE, true));
    assert(!tk_perform_pad(5) && !tk_perform_turn(view, 5, 4));
    assert(!tk_perform_key(view, KEY_RIGHT, 1));

    /* T08 as the destination of a paste starts at SELF. Cross the gap in both directions. */
    selected_track = 7;
    saved_performance.lead = 8;
    tk_perform_open(view, selected_track, KEYS_PAGE, TK_TAB_INPUT);
    assert(tk_perform_turn(view, 8, 28) && saved_performance.lead == 7);
    assert(tk_perform_turn(view, 8, 4) && saved_performance.lead == 9);
    assert(tk_perform_turn(view, 8, -4) && saved_performance.lead == 7);
    tk_perform_close();
    selected_track = 0;
}
