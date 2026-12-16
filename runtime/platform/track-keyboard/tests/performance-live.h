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

static unsigned mix_reads;
static uint8_t sound_mix;

static bool inherit_mix(uint8_t track, TkTrackConfig *config)
{
    ++mix_reads;
    if (sound_mix == UINT8_MAX)
        return false;
    inherit_live(track, config);
    config->canopy_mix = sound_mix;
    config->params.poly = sound_mix < 127;
    config->params.arp = sound_mix != 0;
    return true;
}

static void test_inherited_lanes(void)
{
    static TkPattern p, prepared;
    tk_pattern_init(&p);
    tk_pattern_init(&prepared);
    p.tracks[0].performance = (TkPerformance){.source = 2, .role = TK_FOLLOW_FULL};
    p.tracks[1].params.poly = 1;
    p.tracks[1].params.chord = TK_CHORD_MAJ;
    tk_service_edit_pattern(&p);
    Events pad = {0}, source = {0};
    TkTrackBackend sound = {
        .output = live_sink, .context = &pad, .voices = 4, .inherit = inherit_mix, .blend = true};
    TkTrackBackend keys = {.output = live_sink, .context = &source, .voices = 4};
    sound_mix = 0;
    assert(tk_service_set_backend(1, &keys) && tk_service_set_backend(0, &sound));
    /* Track 1 occupies the high nibble: present, inherits, ARP, PAD. */
    mix_reads = 0;
    tk_service_lane_hints(true);
    assert(tk_service_sync_lanes(0) == 1);
    assert((tk_service_sequence_backends(NULL) >> 60) == 11);
    assert((tk_service_sequence_backends(&prepared) >> 60) == 11 && mix_reads == 1);
    prepared.tracks[0].override = 1;
    assert((tk_service_sequence_backends(&prepared) >> 60) == 3 && mix_reads == 1);
    prepared.tracks[0].override = 0;
    /* If the Sound disappears during a poll, retry rather than keeping PAD. */
    sound_mix = UINT8_MAX;
    assert(!tk_service_sync_lanes(0));
    sound_mix = 127;
    assert((tk_service_sequence_backends(NULL) >> 60) == 7 && mix_reads == 3);
    sound_mix = 0;
    assert(tk_service_sync_lanes(0) == 1);
    tk_service_lane_hints(false);
    assert(tk_service_press(1, TK_USB, 0, 60, 60, 100));
    assert(pad.count == 3);
    expect(&pad, 1, true, 64, TK_DIRECT);

    /* Adding ARP keeps the held major chord, even though the Sound plays minor.
     * Moving within the blend leaves its notes and clock alone. */
    mix_reads = 0;
    sound_mix = 40;
    assert((tk_service_sequence_backends(NULL) >> 60) == 15 && mix_reads == 1);
    tk_service_lane_hints(true);
    assert((tk_service_sequence_backends(NULL) >> 60) == 15 && mix_reads == 2);
    mix_reads = 0;
    assert(tk_service_sync_lanes(0) == 3 && mix_reads == 1);
    assert((tk_service_sequence_backends(NULL) >> 60) == 15 && mix_reads == 1);
    tk_service_lane_hints(false);
    tk_service_tick(0, 14400);
    expect(&pad, 3, true, 60, TK_ARP);
    sound_mix = 80;
    assert(tk_service_sync_lanes(0) == 3 && tk_service_sync_lanes(0) == 3 && mix_reads == 3);
    assert(pad.count == 4);
    tk_service_tick(125000, 14400);
    expect(&pad, 5, true, 64, TK_ARP);
    sound_mix = 127;
    assert(tk_service_sync_lanes(0) == 2 && pad.count == 9);
    tk_service_release(1, TK_USB, 0, 60);
    expect(&pad, 9, false, 64, TK_ARP);

    /* A local key returns from ARP to the pad without another key press. */
    pad.count = 0;
    assert(tk_service_press(0, TK_PANEL, 0, 0, 60, 100));
    tk_service_tick(0, 14400);
    expect(&pad, 0, true, 60, TK_ARP);
    sound_mix = 0;
    assert(tk_service_sync_lanes(0) == 1 && !p.tracks[0].override);
    expect(&pad, 1, false, 60, TK_ARP);
    expect(&pad, 3, true, 63, TK_DIRECT);
    tk_service_release(0, TK_PANEL, 0, 0);
    assert(tk_trig_write(0, TK_CTL_GATE, 65) && p.tracks[0].override);
    sound_mix = 127;
    mix_reads = 0;
    tk_service_lane_hints(true);
    assert(tk_service_sync_lanes(0) == 1 && !mix_reads);
    assert((tk_service_sequence_backends(NULL) >> 60) == 3 && !mix_reads);
    assert((tk_service_sequence_backends(&prepared) >> 60) == 7 && mix_reads == 1);
    tk_service_lane_hints(false);
    /* An explicit edit consults today's Sound MIX, not yesterday's override. */
    assert(tk_trig_write(0, TK_CTL_ARP, 1) && tk_service_sync_lanes(0) == 3);
    assert(tk_trig_write(0, TK_CTL_ARP, 0));
    sound_mix = 0;
    assert(tk_trig_write(0, TK_CTL_ARP, 1) && tk_service_sync_lanes(0) == 2);
    assert(tk_trig_write(0, TK_CTL_POLY, 1) && tk_service_sync_lanes(0) == 3);
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(0, NULL) && tk_service_set_backend(1, NULL));
}

static void test_split_tracks(void)
{
    static TkPattern p;
    tk_pattern_init(&p);
    tk_service_edit_pattern(&p);
    Events e[3] = {0};
    for (uint8_t i = 0; i < 3; ++i) {
        TkTrackBackend b = {.output = live_sink, .context = &e[i], .voices = 4};
        assert(tk_service_set_backend(i, &b));
    }
    assert(tk_trig_write(0, TK_CTL_CHORD, TK_CHORD_BUILD));
    TkBuild build = {.key = 1};
    assert(tk_trig_build_write(0, &build));
    TkPerformance in = {.zone = 6, .split = TK_SPLIT_CHORD, .lead = 2};
    assert(tk_trig_performance(0, &in, true));

    /* D minor on T1 with F5 on a stock mono T2. Releasing a new lead
     * returns to the preceding note without touching the chord. */
    assert(tk_service_split(0, 60, 9) == 62);
    assert(tk_service_press(0, TK_PANEL, 0, 9, 62, 100));
    assert(e[0].count == 3 && tk_service_split(0, 60, 1) == 77);
    assert(tk_service_panel_tone(0, 1, 77, 89, true, -1));
    assert(!tk_service_enabled(1) && !p.tracks[1].override);
    expect(&e[1], 0, true, 77, TK_DIRECT);
    assert(e[1].events[0].velocity == 89);
    assert(tk_service_panel_tone(0, 2, 81, 101, true, -1));
    expect(&e[1], 1, false, 77, TK_DIRECT);
    expect(&e[1], 2, true, 81, TK_DIRECT);
    tk_service_release(0, TK_PANEL, 0, 2);
    expect(&e[1], 3, false, 81, TK_DIRECT);
    expect(&e[1], 4, true, 77, TK_DIRECT);
    assert(e[0].count == 3);

    /* A new LEAD selection affects the next key. A second BUILD track
     * with its own routing still plays just one pitch, exactly one hop. */
    assert(tk_trig_write(2, TK_CTL_CHORD, TK_CHORD_BUILD));
    TkPerformance back = {.split = TK_SPLIT_SCALE, .lead = 1};
    assert(tk_trig_performance(2, &back, true));
    in.lead = 3;
    assert(tk_trig_performance(0, &in, true));
    assert(tk_service_panel_tone(0, 2, 81, 100, true, -1));
    assert(e[0].count == 3 && e[1].count == 5 && e[2].count == 1);
    expect(&e[2], 0, true, 81, TK_DIRECT);
    tk_service_release(0, TK_PANEL, 0, 9);
    assert(e[0].count == 6 && e[1].count == 5 && e[2].count == 1);
    tk_service_release(0, TK_PANEL, 0, 1);
    expect(&e[1], 5, false, 77, TK_DIRECT);
    tk_service_release(0, TK_PANEL, 0, 2);
    expect(&e[2], 1, false, 81, TK_DIRECT);

    /* Same pitch and channel on two ports. Only the original pedal owns
     * the sustained lead, even after reverting the routing to SELF. */
    assert(tk_service_press(0, TK_DIN, 4, 62, 62, 98));
    assert(e[0].count == 9);
    tk_service_pedal(0, TK_USB, 4, true);
    assert(tk_service_press(0, TK_USB, 4, 76, 76, 85));
    assert(tk_service_press(0, TK_DIN, 4, 76, 76, 90));
    expect(&e[2], 2, true, 76, TK_DIRECT);
    tk_service_release(0, TK_USB, 4, 76);
    tk_service_release(0, TK_DIN, 4, 76);
    in.lead = 0;
    assert(tk_trig_performance(0, &in, true));
    assert(e[2].count == 3);
    tk_service_pedal(0, TK_USB, 4, false);
    expect(&e[2], 3, false, 76, TK_DIRECT);
    assert(tk_service_panel_tone(0, 0, 74, 95, false, -1));
    expect(&e[0], 9, true, 74, TK_DIRECT);
    tk_service_release(0, TK_PANEL, 0, 0);
    tk_service_release(0, TK_DIN, 4, 62);
    assert(e[0].count == 14);

    /* Port loss and a track change must not leave virtual keys behind. */
    in.lead = 2;
    assert(tk_trig_performance(0, &in, true));
    assert(tk_service_press(0, TK_DIN, 1, 75, 75, 100));
    tk_service_clear_source(0, TK_DIN, 1);
    expect(&e[1], 7, false, 75, TK_DIRECT);
    assert(tk_service_panel_tone(0, 1, 77, 89, true, -1));
    tk_service_cancel_track(0);
    expect(&e[1], 9, false, 77, TK_DIRECT);
    tk_service_edit_pattern(NULL);
    for (uint8_t i = 0; i < 3; ++i)
        assert(tk_service_set_backend(i, NULL));
}

static void test_linked_source_release(void)
{
    static TkPattern p;
    tk_pattern_init(&p);
    p.tracks[0].params.poly = p.tracks[1].params.poly = 1;
    p.tracks[0].params.chord = TK_CHORD_MAJ;
    p.tracks[1].performance = (TkPerformance){.source = 1, .transpose = -1};
    Events e[2] = {0};
    TkTrackBackend backend = {.output = progression_sink, .context = e, .voices = 4};
    tk_service_edit_pattern(&p);
    assert(tk_service_set_backend(0, &backend) && tk_service_set_backend(1, &backend));
    tk_service_play_pattern(&p);
    uint8_t notes[TK_NOTES];
    assert(tk_service_press(0, TK_PANEL, 0, 0, 60, 100));
    assert(sounding(&e[1], notes) == 1 && notes[0] == 48);

    /* Both timeout and page exit end the preview without a new source attack. */
    TkPatternChord preview = {.root = 2, .voicing = {.count = 3, .intervals = {0, 4, 7}}};
    assert(tk_trig_progression_audition(1, 60, &preview));
    assert(sounding(&e[1], notes) == 3 && !memcmp(notes, (uint8_t[]){62, 66, 69}, 3));
    tk_service_tick(450000, 120 * 120);
    assert(sounding(&e[1], notes) == 1 && notes[0] == 48);
    assert(tk_trig_progression_audition(1, 60, &preview));
    tk_notes_stop_audition();
    assert(sounding(&e[1], notes) == 1 && notes[0] == 48);

    /* A second local input still owns the track until its own reset. */
    assert(tk_service_press(1, TK_USB, 0, 55, 55, 100));
    assert(tk_service_press(1, TK_DIN, 4, 72, 72, 100));
    tk_service_clear_source(1, TK_USB, 0);
    assert(sounding(&e[1], notes) == 1 && notes[0] == 72);
    tk_service_clear_source(1, TK_DIN, 4);
    assert(sounding(&e[1], notes) == 1 && notes[0] == 48);
    unsigned before = e[1].count;
    tk_service_clear_source(1, TK_DIN, 4);
    assert(e[1].count == before);

    tk_service_cancel_track(1);
    assert(!sounding(&e[1], notes));
    before = e[1].count;
    tk_service_clear_source(1, TK_USB, 0);
    tk_service_clear_source(1, TK_DIN, 4);
    assert(e[1].count == before);
    assert(e[0].count == 3 && sounding(e, notes) == 3);
    tk_service_release(0, TK_PANEL, 0, 0);
    tk_service_stop();
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(0, NULL) && tk_service_set_backend(1, NULL));
}

static void test_live_performance(void)
{
    test_inherited_lanes();
    test_linked_source_release();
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
    TkParams panel;
    assert(tk_trig_display(0, &panel) && panel.order == TK_ORDER_PATTERN);
    for (unsigned order = TK_ORDER_PLAY; order <= TK_ORDER_RANDOM; ++order) {
        assert(tk_trig_write(0, TK_CTL_ORDER, order));
        assert(tk_trig_display(0, &panel) && panel.order == order);
        assert(!p.tracks[0].performance.pattern);
        assert(tk_trig_write(0, TK_CTL_ORDER, TK_ORDER_PATTERN));
        assert(p.tracks[0].performance.pattern == TK_PATTERN_PULSE);
    }
    assert(tk_trig_write(0, TK_CTL_ORDER, TK_ORDER_DOWN));
    e[0].count = 0;
    assert(tk_service_press(0, TK_PANEL, 0, 1, 60, 100));
    tk_service_tick(0, 14400);
    expect(&e[0], 0, true, 67, TK_ARP);
    assert(e[0].count == 1);
    tk_service_release(0, TK_PANEL, 0, 1);
    assert(tk_trig_write(0, TK_CTL_ORDER, TK_ORDER_PATTERN));
    assert(p.tracks[0].performance.hit[0].velocity == 77);
    tk_service_edit_pattern(NULL);
    for (uint8_t i = 0; i < 3; ++i)
        assert(tk_service_set_backend(i, NULL));
}
