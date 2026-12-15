/* The panel stack is mocked in trig-view.c. Use the real picker, UI poll and controls. */
#include "../src/track-capture.h"

static TkSplitConfig saved_split;
static unsigned split_writes;
static bool split_refuse, native_keyboard;
static uint32_t split_capture;
static TkSplitPreview panel_pads;
static bool split_redraw;

bool tk_split_preview_changed(void)
{
    bool changed = split_redraw;
    split_redraw = false;
    return changed;
}

void tk_split_preview(const TkSplitConfig *config, TkSplitPreview *preview)
{
    assert(tk_split_valid(config));
    *preview = panel_pads;
}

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

static void test_split_links(void)
{
    unsigned writes = split_writes;
    uint8_t chord = config.chord;
    config.chord = TK_CHORD_BUILD;
    TkPerformance before = saved_performance;
    saved_performance = (TkPerformance){0};
    other_performance = (TkPerformance){.lead = 1};
    assert(tk_prog_view_led(LED_PAGE + 2) == 0x21 && tk_prog_view_led(LED_PAGE + 3) == 0x02);
    memset(labels, 0, sizeof labels);
    tk_split_view_draw(bitmap, NULL);
    assert(!strcmp(split_title, "LINKS  SPL ON") && !strcmp(split_page, "< MIDI"));
    assert(!strcmp(labels[1][0], "T07") && !strcmp(labels[1][1], "OFF"));
    assert(!labels[0][2][0] && !labels[0][7][0]);
    split_key(FIRST_ENCODER_KEY);
    assert(!tk_split_learning() && !tk_prog_view_pad(2));
    split_turn(8, 24);
    split_turn(3, 12);
    assert(!saved_performance.zone && !saved_performance.role);
    split_turn(1, -64);
    split_turn(8, 24);
    /* Legacy LEAD can be a self route after a paste. Clear it on edit. */
    assert(!other_performance.lead && other_performance.zone == 6);
    split_turn(2, 4);
    assert(other_performance.source == 2);
    split_turn(3, 12);
    split_turn(4, -8);
    split_turn(5, 62);
    split_turn(6, 4);
    tk_split_view_draw(bitmap, NULL);
    assert(!strcmp(labels[1][0], "T01") && !strcmp(labels[1][1], "T02"));
    assert(!strcmp(labels[1][2], "FULL") && !strcmp(labels[1][3], "-2"));
    assert(!strcmp(labels[1][4], "62") && !strcmp(labels[1][5], "ON"));
    assert(!strcmp(labels[1][7], "C5") && !labels[0][6][0]);
    split_turn(2, -4);
    assert(!other_performance.source);
    invalid_parent = 2;
    split_turn(2, 4);
    assert(other_performance.source == 3);
    split_turn(2, -4);
    assert(!other_performance.source);
    invalid_parent = 0;
    assert(split_writes == writes && selected_track == 6 && !saved_performance.source);
    saved_performance = before;
    config.chord = chord;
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
    assert(!strcmp(split_title, "SPLIT") && !strcmp(split_page, "MIDI >"));
    assert(tk_prog_view_led(LED_PAGE) == 0x21 && tk_prog_view_led(LED_PAGE + 1) == 0x0a);
    assert(split_writes == 1 && saved_split.enabled);
    assert(!strcmp(labels[1][0], "T01") && !strcmp(labels[1][4], "T16"));
    assert(!strcmp(labels[1][1], "TONES") && !strcmp(labels[1][5], "BUILD"));
    assert(!strcmp(labels[1][3], "INH") && !strcmp(labels[1][7], "INH"));
    assert(!strcmp(labels[1][2], "+1") && !strcmp(labels[1][6], "0"));
    /* Both rows are physical, not chromatic. Dm7 followed on T01 plays
     * individual notes an octave higher, with a new register at TRIG 5. */
    const uint8_t notes[] = {74, 77, 81, 84, 86, 89, 93, 96};
    for (unsigned i = 0; i < 8; ++i)
        panel_pads.key[i].pitch = notes[i];
    panel_pads.key[8] = (TkSplitKey){60, {3, {0, 4, 7}}};
    panel_pads.key[9] = (TkSplitKey){62, {4, {0, 3, 7, 10}}};
    panel_pads.key[10] = (TkSplitKey){63, {4, {0, 4, 7, 11}}};
    panel_pads.key[11] = (TkSplitKey){60, {2, {0, 7}}};
    panel_pads.key[12] = (TkSplitKey){71, {4, {0, 3, 6, 10}}};
    panel_pads.key[13] = (TkSplitKey){61, {2, {0, 7}}};
    panel_pads.key[14] = (TkSplitKey){62, {4, {0, 3, 7, 11}}};
    panel_pads.key[15].pitch = TK_SPLIT_EMPTY;
    panel_pads.chord = panel_pads.key[9];
    panel_pads.held = (1u << 9) | (1u << 1);
    panel_pads.linked = (1u << 9);
    split_redraw = true;
    unsigned refresh = invalidations;
    tk_trig_refresh_keys();
    tk_trig_refresh_keys();
    assert(invalidations == refresh + 1);
    split_left = split_right = 0;
    tk_split_view_draw(bitmap, NULL);
    assert(split_left == 0xffff && split_right == 0xffff);
    assert(!strcmp(split_title, "SPLIT  Dm7"));
    assert(!strcmp(split_keys[1], "F"));
    assert(!strcmp(split_keys[9], "D") && !strcmp(split_suffix[9], "m7"));
    assert(!strcmp(split_keys[10], "D#") && !strcmp(split_suffix[10], "M7"));
    assert(!strcmp(split_keys[11], "C*") && !split_suffix[11][0]);
    assert(!strcmp(split_keys[12], "B") && !strcmp(split_suffix[12], "h7"));
    assert(!strcmp(split_keys[13], "C#") && !strcmp(split_suffix[13], "*"));
    assert(!strcmp(split_keys[14], "Dm") && !strcmp(split_suffix[14], "M7"));
    assert(!strcmp(split_keys[15], "-"));
    assert(split_held == panel_pads.held && split_linked == panel_pads.linked);
    assert(split_octaves == (1u << 4));
    /* Holding FUNC identifies both rows without hiding the sounding keys,
     * writing settings or continually redrawing the overlay. */
    func_down = true;
    tk_trig_refresh_keys();
    tk_trig_refresh_keys();
    assert(invalidations == refresh + 2);
    split_held = split_linked = split_octaves = 0;
    tk_split_view_draw(bitmap, NULL);
    assert(!strcmp(labels[1][0], "UPPER") && !strcmp(labels[1][4], "LOWER"));
    for (unsigned i = 0; i < 8; i += 4) {
        assert(!strcmp(labels[1][i + 1], "MODE"));
        assert(!strcmp(labels[1][i + 2], "OCT"));
        assert(!strcmp(labels[1][i + 3], "VEL"));
    }
    assert(split_held == panel_pads.held && split_linked == panel_pads.linked);
    assert(split_octaves == (1u << 4));
    func_down = false;
    tk_trig_refresh_keys();
    assert(invalidations == refresh + 3 && split_writes == 1);
    tk_split_view_draw(bitmap, NULL);
    assert(!strcmp(labels[1][0], "T01") && !strcmp(labels[1][4], "T16"));
    panel_pads = (TkSplitPreview){0};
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
    tk_split_view_draw(bitmap, NULL);
    assert(!strcmp(split_title, "LOWER VELOCITY"));
    blocks += 1200;
    tk_trig_refresh_keys();
    tk_split_view_draw(bitmap, NULL);
    assert(!strcmp(split_title, "SPLIT"));

    split_key(KEY_RIGHT);
    tk_split_view_draw(bitmap, NULL);
    assert(!strcmp(split_title, "SPLIT ON") && !strcmp(split_page, "<ROWS LINKS>"));
    assert(!strcmp(split_hint[0], "SET SPLIT KEY") && !strcmp(split_hint[1], "PUSH A THEN PLAY"));
    assert(tk_prog_view_led(LED_PAGE) == 0x0a && tk_prog_view_led(LED_PAGE + 1) == 0x21);
    assert(tk_prog_view_led(LED_PAGE + 2) == 0x0a);
    assert(saved_split.point == 60 && !strcmp(labels[1][0], "C5") && !strcmp(labels[1][1], "ON"));
    assert(!strcmp(labels[1][4], "BOTH"));
    split_turn(1, -64);
    assert(!saved_split.point && !tk_split_learn(65));
    split_key(FIRST_ENCODER_KEY);
    assert(tk_split_learning() && !tk_split_learn(0) && !tk_split_learn(128));
    tk_split_view_draw(bitmap, NULL);
    assert(!strcmp(split_hint[1], "PLAY A MIDI KEY"));
    assert(tk_prog_view_pad(16) && !tk_split_learning());
    test_split_links();
    assert(tk_prog_view_pad(16) && tk_prog_view_led(LED_PAGE) == 0x21);
    split_key(KEY_LEFT);
    assert(tk_prog_view_led(LED_PAGE + 2) == 0x21);
    split_key(KEY_RIGHT);
    assert(tk_prog_view_led(LED_PAGE) == 0x21);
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
