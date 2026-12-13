/* Exercise the same per-track dispatcher used by routed MIDI and the panel. */
static bool live_sink(void *context, uint8_t track, const TkNoteEvent *event)
{
    assert(track < 3);
    return sink(context, event);
}

static bool inherit_live(uint8_t track, TkTrackConfig *config)
{
    assert(track == 0);
    *config = tk_track_defaults();
    config->params.poly = 1;
    config->params.chord = TK_CHORD_MIN;
    return true;
}

static void test_live_performance(void)
{
    static TkPattern p;
    tk_pattern_init(&p);
    tk_service_edit_pattern(&p);
    Events e[3] = {0};
    TkTrackBackend sound = {
        .output = live_sink, .context = &e[0], .voices = 8, .inherit = inherit_live};
    assert(tk_service_set_backend(0, &sound));
    TkPerformance inherited = {.rotation = 4};
    assert(tk_trig_performance(0, &inherited, true));
    assert(!p.tracks[0].override && !p.tracks[0].params.poly);
    assert(p.tracks[0].params.chord == TK_CHORD_PLAY);
    for (uint8_t t = 0; t < 3; ++t) {
        TkTrackBackend b = {.output = live_sink, .context = &e[t], .voices = 8};
        assert(tk_service_set_backend(t, &b));
        assert(tk_trig_write(t, TK_CTL_VOICES, 8));
    }
    assert(tk_trig_write(0, TK_CTL_CHORD, TK_CHORD_BUILD));
    TkBuild build = {.key = 1};
    assert(tk_trig_build_write(0, &build));
    TkPerformance in = {.zone = 6, .split = TK_SPLIT_SCALE};
    assert(tk_trig_performance(0, &in, true));
    TkPerformance bass = {.source = 1, .transpose = -2, .gain = 83, .legato = 1};
    assert(tk_trig_performance(1, &bass, true));
    TkPerformance pad = {.source = 1, .role = TK_FOLLOW_UPPER, .legato = 1};
    assert(tk_trig_performance(2, &pad, true));
    TkPerformance cycle = {.source = 3};
    assert(!tk_trig_performance(0, &cycle, true));
    assert(tk_service_split(0, 60, 9) == 62 && tk_service_split(0, 60, 0) == 72);
    assert(tk_service_press(0, TK_USB, 0, 62, 62, 100));
    expect(&e[1], 0, true, 38, TK_DIRECT);
    assert(e[1].events[0].velocity == 83);
    expect(&e[2], 0, true, 65, TK_DIRECT);
    expect(&e[2], 1, true, 69, TK_DIRECT);
    assert(tk_service_press(0, TK_USB, 0, 76, 76, 94));
    expect(&e[0], 3, true, 76, TK_DIRECT);
    assert(e[1].count == 1 && e[2].count == 2);
    tk_service_release(0, TK_USB, 0, 76);
    assert(tk_service_select_key(0, TK_DIN, 0, 29, 29, true)); /* 7 */
    expect(&e[2], 2, true, 72, TK_DIRECT);
    assert(tk_service_select_key(0, TK_DIN, 0, 31, 31, true)); /* 9 */
    assert(tk_service_select_key(0, TK_DIN, 0, 31, 31, false));
    TkRecipe notes;
    int root;
    assert(tk_trig_build_display(0, &build, &root, &notes));
    assert(build.extension == TK_BUILD_7 && notes.count == 4 && root == 62);
    assert(tk_service_select_key(0, TK_DIN, 0, 29, 29, false));
    assert(tk_trig_memory_store(0, 0) && tk_trig_memory_recall(0, 0));
    const TkChordMemory saved = p.tracks[0].memory[0];
    assert(tk_service_select_key(0, TK_USB, 0, 26, 26, true)); /* MAJ */
    assert(tk_service_select_key(0, TK_USB, 0, 29, 29, true)); /* 7 */
    assert(tk_trig_build_display(0, &build, &root, &notes));
    expect_build(notes, (const int8_t[]){0, 4, 7, 10}, 4);
    assert(tk_trig_build_edit(0, &build) && !build.type && !build.extension);
    assert(tk_service_select_key(0, TK_USB, 0, 26, 26, false));
    assert(tk_trig_build_display(0, &build, &root, &notes));
    expect_build(notes, (const int8_t[]){0, 3, 7, 10}, 4);
    assert(tk_service_select_key(0, TK_USB, 0, 29, 29, false));
    assert(tk_trig_build_display(0, &build, &root, &notes));
    build.extension = TK_BUILD_9;
    assert(tk_trig_build_write(0, &build));
    assert(tk_trig_build_display(0, &build, &root, &notes));
    expect_build(notes, (const int8_t[]){0, 3, 10, 14}, 4);
    build.key = 3;
    assert(tk_trig_build_write(0, &build));
    assert(p.tracks[0].selected_memory == 1 && p.tracks[0].build.key == 3);
    assert(p.tracks[0].build.extension == TK_BUILD_TRI);
    build.key = 1;
    assert(tk_trig_build_write(0, &build));
    assert(tk_trig_memory_recall(0, 0));
    assert(p.tracks[0].selected_memory == 1);
    assert(tk_trig_build_display(0, &build, &root, &notes));
    expect_build(notes, (const int8_t[]){0, 3, 7}, 3);
    assert(!memcmp(&saved, &p.tracks[0].memory[0], sizeof saved));
    in.split = TK_SPLIT_CHORD;
    assert(tk_trig_performance(0, &in, true));
    assert(tk_service_split(0, 60, 1) == 77);
    tk_service_release(0, TK_USB, 0, 62);
    expect(&e[1], 1, false, 38, TK_DIRECT);
    assert(e[1].count == 2);
    uint16_t held;
    assert(!tk_trig_pitch_display(2, &held) && !held);
    /* Local keyboard takes priority until the last held local note releases. */
    e[1].count = 0;
    assert(tk_service_press(0, TK_PANEL, 0, 2, 62, 100));
    expect(&e[1], 0, true, 38, TK_DIRECT);
    assert(tk_service_press(1, TK_USB, 0, 55, 55, 100));
    expect(&e[1], 1, false, 38, TK_DIRECT);
    expect(&e[1], 2, true, 55, TK_DIRECT);
    tk_service_release(1, TK_USB, 0, 55);
    expect(&e[1], 3, false, 55, TK_DIRECT);
    expect(&e[1], 4, true, 38, TK_DIRECT);
    tk_service_release(0, TK_PANEL, 0, 2);
    expect(&e[1], 5, false, 38, TK_DIRECT);
    /* Reconfiguring the destination while its source is held keeps the link. */
    assert(tk_service_press(0, TK_PANEL, 0, 3, 62, 100));
    assert(tk_trig_write(1, TK_CTL_STRUM, 30));
    assert(tk_trig_pitch_display(1, &held) && held == (1u << (38 % 12)));
    tk_service_release(0, TK_PANEL, 0, 3);
    assert(!tk_trig_pitch_display(1, &held) && !held);
    assert(tk_trig_write(0, TK_CTL_ARP, 1));
    assert(tk_trig_write(0, TK_CTL_POLY, 0));
    in.pattern = TK_PATTERN_PULSE;
    in.hit[0] = (TkHit){.action = TK_HIT_TOP, .velocity = 77};
    assert(tk_trig_performance(0, &in, true));
    for (int delta = -9; delta <= 9; delta += 18) {
        tk_service_pattern_mod(0, (int8_t)delta);
        e[0].count = 0;
        assert(tk_service_press(0, TK_PANEL, 0, 1, 60, 100));
        tk_service_tick(0, 14400);
        expect(&e[0], 0, true, delta < 0 ? 60 : 67, TK_ARP);
        assert(p.tracks[0].performance.pattern == TK_PATTERN_PULSE);
        tk_service_release(0, TK_PANEL, 0, 1);
    }
    tk_service_pattern_mod(0, 0);
    tk_service_edit_pattern(NULL);
    for (uint8_t i = 0; i < 3; ++i)
        assert(tk_service_set_backend(i, NULL));
}
