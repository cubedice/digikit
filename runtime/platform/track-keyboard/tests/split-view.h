/* The panel stack is mocked in trig-view.c. Use the real picker, UI poll and controls. */
#include "../src/track-capture.h"

static TkSplitConfig saved_split;
static unsigned split_writes;
static bool split_refuse, native_keyboard;
static uint32_t split_capture;

bool tk_pattern_page_keyboard(void)
{
    return native_keyboard;
}

uint32_t tk_capture_midi_mode(void)
{
    return split_capture;
}

bool tk_split_settings(TkSplitConfig *config, bool write)
{
    if (write) {
        assert(tk_split_valid(config) && config->row[0].track != config->row[1].track);
        if (split_refuse)
            return false;
        ++split_writes;
        saved_split = *config;
    } else
        *config = tk_split_used(&saved_split) ? saved_split : tk_split_defaults(selected_track);
    return true;
}

static void split_key(unsigned code)
{
    assert(tk_split_view_key(view, code, 1) && tk_split_view_key(view, code, 16));
}

static void split_turn(unsigned knob, int delta)
{
    assert(tk_split_view_turn(view, knob, delta));
}

static void split_shortcut(void)
{
    track_down = true;
    assert(tk_prog_view_pad(17));
    tk_trig_refresh_keys();
    assert(tk_pattern_page_pending);
    track_down = false;
    tk_trig_refresh_keys();
    assert(!tk_pattern_page_pending);
}

static void test_split_view(void)
{
    selected_track = 15;
    track_down = pattern_down = true;
    assert(!tk_prog_view_pad(17));
    track_down = pattern_down = false;
    split_shortcut();
    assert(tk_split_visible() && !tk_prog_view_is_open());
    assert(tk_prog_view_led(LED_KEYBOARD) == 0x71);
    assert(!tk_split_view_key(view, 16, 1) && !tk_split_view_turn(view, 0, 4));
    tk_split_view_draw(bitmap, NULL);
    assert(!strcmp(split_title, "SPLIT ON") && !strcmp(split_page, "ROWS >"));
    assert(tk_prog_view_led(LED_PAGE) == 0x21 && tk_prog_view_led(LED_PAGE + 1) == 0x0a);
    assert(split_writes == 1 && saved_split.enabled);
    assert(!strcmp(labels[0][0], "UPPER") && !strcmp(labels[1][0], "T01"));
    assert(!strcmp(labels[0][4], "LOWER") && !strcmp(labels[1][4], "T16"));
    assert(!strcmp(labels[1][1], "CHRD") && !strcmp(labels[1][5], "BUILD"));
    assert(!strcmp(labels[1][3], "INH") && !strcmp(labels[1][7], "INH"));
    assert(tk_split_view_key(view, KEY_YES, 3) && tk_split_view_key(view, KEY_YES, 9));
    assert(split_writes == 1 && saved_split.enabled);
    selected_track = 6;
    assert(!tk_prog_view_pad(2) && tk_prog_view_led(LED_TRIG) == -1);

    /* Either track encoder picks the next TRIG. Stock selectors take priority.
     * Swapping destinations must not swap the roles played by each row. */
    split_key(FIRST_ENCODER_KEY);
    assert(tk_prog_view_led(LED_TRIG) == 0x71 && tk_prog_view_led(LED_TRIG + 15) == 0x02);
    pattern_down = true;
    assert(!tk_prog_view_pad(5) && tk_prog_view_led(LED_TRIG) == -1);
    assert(!tk_prog_view_pad(16) && tk_prog_view_led(LED_PAGE) == -1);
    pattern_down = false;
    assert(!tk_prog_view_pad_key(16, true) && tk_prog_view_pad(15));
    assert(saved_split.row[0].track == 15 && saved_split.row[1].track == 0);
    assert(saved_split.row[0].mode == TK_ROW_CHRD && saved_split.row[1].mode == TK_ROW_BUILD);
    assert(!tk_prog_view_pad(15) && tk_prog_view_led(LED_TRIG) == -1);
    split_key(FIRST_ENCODER_KEY + 4);
    assert(tk_prog_view_pad(3) && saved_split.row[1].track == 3);
    split_turn(1, -2);
    assert(saved_split.row[0].track == 15);
    split_turn(1, -2);
    split_turn(5, 4);
    assert(saved_split.row[0].track == 14 && saved_split.row[1].track == 4);
    split_turn(2, -40);
    split_turn(6, 40);
    split_turn(3, 32);
    split_turn(7, -32);
    split_turn(4, 57);
    split_turn(8, 64);
    split_turn(8, 64);
    assert(saved_split.row[0].mode == TK_ROW_CHRM && saved_split.row[1].mode == TK_ROW_DRUM);
    assert(saved_split.row[0].octave == 3 && saved_split.row[1].octave == -3);
    assert(saved_split.row[0].velocity == 57 && saved_split.row[1].velocity == 127);

    split_key(KEY_RIGHT);
    tk_split_view_draw(bitmap, NULL);
    assert(!strcmp(split_title, "SPLIT ON") && !strcmp(split_page, "< MIDI"));
    assert(tk_prog_view_led(LED_PAGE) == 0x0a && tk_prog_view_led(LED_PAGE + 1) == 0x21);
    assert(tk_prog_view_led(LED_PAGE + 2) == 0x02);
    assert(!strcmp(labels[1][0], "C4") && !strcmp(labels[1][1], "ON"));
    assert(!strcmp(labels[1][4], "BOTH"));
    split_turn(1, -64);
    assert(!saved_split.point && !tk_split_learn(65));
    split_key(FIRST_ENCODER_KEY);
    assert(tk_split_learning() && !tk_split_learn(0) && !tk_split_learn(128));
    assert(tk_prog_view_pad(16) && !tk_split_learning() && tk_prog_view_led(LED_PAGE) == 0x21);
    assert(tk_prog_view_pad(16) && tk_prog_view_led(LED_PAGE + 1) == 0x21);
    split_key(FIRST_ENCODER_KEY);
    assert(tk_split_learn(61) && !tk_split_learn(67) && !saved_split.point);
    tk_trig_refresh_keys();
    assert(!tk_split_learning() && saved_split.point == 61);
    split_turn(2, -4);
    split_turn(3, -8);
    split_turn(4, 32);
    assert(!saved_split.link && saved_split.transpose[0] == -2 && saved_split.transpose[1] == 3);
    split_turn(5, 4);
    assert(saved_split.record == 1);
    split_turn(5, 4);
    assert(saved_split.record == 2);
    split_key(FIRST_ENCODER_KEY);
    split_key(KEY_NO);
    assert(tk_split_visible() && !tk_split_learning());
    split_key(KEY_LEFT);
    split_refuse = true;
    split_key(KEY_YES);
    assert(saved_split.enabled && !strcmp(last_toast, "SPLIT UNAVAILABLE"));
    split_refuse = false;
    split_key(KEY_NO);
    assert(!panel_open && !tk_split_visible() && saved_split.enabled);
    unsigned writes = split_writes;
    TkSplitConfig configured = saved_split;
    split_shortcut();
    assert(split_writes == writes && !memcmp(&configured, &saved_split, sizeof configured));
    split_key(FIRST_ENCODER_KEY);
    tk_prog_view_reset();
    assert(!panel_open && !tk_prog_view_pad(3) && tk_prog_view_led(LED_TRIG) == -1);
    split_shortcut();
    split_key(KEY_YES);
    tk_split_view_draw(bitmap, NULL);
    assert(!strcmp(split_title, "SPLIT OFF"));
    assert(tk_prog_view_led(LED_KEYBOARD) == -1);
    split_shortcut();
    assert(!panel_open && !saved_split.enabled && saved_split.row[1].track == 4);
    /* Re-entering after an explicit OFF restores the same rows, MIDI and recording options. */
    selected_track = 0;
    split_refuse = true;
    last_toast[0] = 0;
    split_shortcut();
    assert(!panel_open && !tk_split_visible() && !saved_split.enabled);
    assert(!strcmp(last_toast, "SPLIT UNAVAILABLE"));
    split_refuse = false;
    split_shortcut();
    assert(tk_split_visible() && split_writes == writes + 2);
    assert(!memcmp(&configured, &saved_split, sizeof configured));
    split_key(KEY_NO);
    assert(!panel_open && saved_split.enabled);
    assert(tk_prog_view_led(LED_PAGE) == -1 && !tk_prog_view_pad(16));
    assert(tk_prog_view_led(LED_KEYBOARD) == -1);
    /* NO keeps the split ready for the next stock KB press. */
    assert(!tk_prog_view_pad(17) && saved_split.enabled);
    native_keyboard = true;
    split_capture = TK_CAPTURE_STEP;
    assert(!tk_prog_view_pad(17) && saved_split.enabled);
    split_capture = TK_CAPTURE_OFF;
    assert(!tk_prog_view_pad_key(17, true) && saved_split.enabled);
    assert(tk_prog_view_pad(17) && !saved_split.enabled);
    assert(!tk_prog_view_pad(17)); /* a second press is stock */

    /* KB closes the editor, including any unfinished assignment or MIDI learn.
     * Only pass the press to stock if it still needs to turn KEYBOARD on. */
    split_shortcut();
    split_key(FIRST_ENCODER_KEY);
    assert(tk_prog_view_pad(17) && !panel_open && !saved_split.enabled);
    native_keyboard = false;
    split_shortcut();
    assert(!memcmp(&configured, &saved_split, sizeof configured));
    split_key(KEY_RIGHT);
    split_key(FIRST_ENCODER_KEY);
    assert(tk_split_learning());
    split_refuse = true;
    last_toast[0] = 0;
    assert(tk_prog_view_pad(17) && saved_split.enabled && tk_split_visible());
    assert(!strcmp(last_toast, "SPLIT UNAVAILABLE"));
    split_refuse = false;
    assert(!tk_prog_view_pad(17) && !panel_open && !saved_split.enabled);
    assert(!tk_split_learning() && tk_prog_view_led(LED_KEYBOARD) == -1);
    configured.enabled = 0;
    assert(!memcmp(&configured, &saved_split, sizeof configured));
}
