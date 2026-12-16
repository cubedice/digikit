/* TKPT v6+ files may still contain retired LFO source and path bytes. */

static const TkChordMemory net_major = {.count = 3, .intervals = {0, 4, 7}};

static void net_pattern_roundtrip(void)
{
    static TkPattern p, restored;
    uint8_t bytes[TK_NATIVE_TAIL_PAYLOAD];
    tk_pattern_init(&p);
    assert(tk_pattern_set_chord(&p, 3, 0, &net_major));
    size_t old = tk_pattern_encode_into(&p, bytes, sizeof bytes);
    assert(old && bytes[4] == 5 && tk_pattern_decode(&restored, bytes, old));
    assert(!restored.net.source && !restored.net.path && restored.net.grid == 4);
    p.net = (TkNetConfig){16, 2, 8};
    size_t size = tk_pattern_encode_into(&p, bytes, sizeof bytes);
    assert(size == old + 3 && size == tk_pattern_encoded_size(&p) && bytes[4] == 6);
    assert(tk_pattern_decode(&restored, bytes, size) && restored.chord_count == 1);
    assert(!memcmp(&p.net, &restored.net, sizeof p.net));
    assert(tk_pattern_chord_exact(&restored, 3)->root == 0);
    for (unsigned i = 0; i < 3; ++i) {
        assert(tk_pattern_encode_into(&p, bytes, sizeof bytes) == size);
        bytes[TK_PATTERN_HEADER + 2 + i] = i == 0 ? 17 : 3;
        pattern_rehash(bytes, size);
        assert(!tk_pattern_decode(&restored, bytes, size));
    }
    /* Configure an empty page before writing the first chord. */
    tk_pattern_init(&p);
    p.net = (TkNetConfig){0, 1, 1};
    size = tk_pattern_encode_into(&p, bytes, sizeof bytes);
    assert(size && tk_pattern_decode(&restored, bytes, size));
    assert(!restored.chord_count && !memcmp(&p.net, &restored.net, sizeof p.net));
}

static void stopped_sequence_audition(void)
{
    static TkPattern pattern;
    Events events[2] = {0};
    TkTrackBackend backend = {.output = progression_sink, .context = events, .voices = 4};
    uint8_t notes[TK_NOTES];
    tk_pattern_init(&pattern);
    tk_service_edit_pattern(&pattern);
    assert(tk_service_set_backend(0, &backend));
    assert(!tk_trig_progression_audition(TK_AUDITION_SEQUENCE, 60, NULL));
    assert(tk_trig_progression_write(2, 0, &net_major));
    assert(tk_trig_progression_write(6, 5, &net_major));
    assert(tk_trig_progression_write(8, 7, &net_major));
    TkPatternChord draft = {.step = 6, .root = 9, .voicing = {3, {0, 3, 7}}};
    assert(tk_trig_progression_audition(TK_AUDITION_SEQUENCE, 60, &draft));
    assert(tk_trig_progression_now() == -1 && !events->count);
    tk_service_tick(249999, 120 * 120);
    assert(!events->count && tk_trig_progression_edit(TK_PROG_PREVIEW_STEP, 0, 0) == 1);
    assert(tk_trig_progression_edit(TK_PROG_PREVIEW_TIME, 0, 0) == (125 << 16 | 1));
    tk_service_tick(1, 120 * 120);
    assert(tk_trig_progression_edit(TK_PROG_PREVIEW_TIME, 0, 0) == (125 << 16 | 125));
    assert(sounding(events, notes) == 3 && !memcmp(notes, (uint8_t[]){60, 64, 67}, 3));
    /* The ordinary one-chord gate has expired. The sequence sustains and
     * follows a tempo change without retriggering between changes. */
    tk_service_tick(500000, 60 * 120);
    assert(tk_trig_progression_edit(TK_PROG_PREVIEW_TIME, 0, 0) == (250 << 16 | 250));
    assert(events->count == 3 && tk_trig_progression_edit(TK_PROG_PREVIEW_STEP, 0, 0) == 4);
    tk_service_tick(250000, 120 * 120);
    assert(sounding(events, notes) == 3 && !memcmp(notes, (uint8_t[]){69, 72, 76}, 3));
    assert(pattern.chord_count == 3 && pattern.chords[1].root == 5);
    tk_service_tick(250000, 120 * 120);
    assert(sounding(events, notes) == 3 && !memcmp(notes, (uint8_t[]){67, 71, 74}, 3));
    tk_service_tick(14999999, 120 * 120);
    assert(tk_trig_progression_edit(TK_PROG_PREVIEW_STEP, 0, 0) == 127);
    tk_service_tick(1, 120 * 120);
    assert(!sounding(events, notes) && tk_trig_progression_edit(TK_PROG_PREVIEW_STEP, 0, 0) == -1);
    assert(tk_trig_progression_edit(TK_PROG_PREVIEW_TIME, 0, 0) == -1);
    assert(tk_trig_progression_audition(TK_AUDITION_SEQUENCE, 60, NULL));
    unsigned before = events->count;
    tk_service_tick(1000000, 120 * 120);
    assert(events->count == before + 3 && sounding(events, notes) == 3 && notes[0] == 67);
    tk_service_play_pattern(&pattern);
    assert(!sounding(events, notes) && tk_trig_progression_edit(TK_PROG_PREVIEW_STEP, 0, 0) == -1);
    assert(!tk_trig_progression_audition(TK_AUDITION_SEQUENCE, 60, NULL));
    tk_service_stop();
    assert(tk_trig_progression_audition(0, 60, &draft));
    tk_service_tick(300000, 120 * 120);
    assert(!sounding(events, notes));

    /* Release the ARP before its next hit on the exact boundary. */
    assert(tk_trig_write(0, TK_CTL_ARP, 1));
    assert(tk_trig_progression_write(0, 0, &net_major));
    assert(tk_trig_progression_write(1, 5, &net_major));
    before = events->count;
    assert(tk_trig_progression_audition(TK_AUDITION_SEQUENCE, 60, NULL));
    expect(events, before, true, 60, TK_ARP);
    tk_service_tick(125000, 120 * 120);
    assert(events->count == before + 3);
    expect(events, before + 1, false, 60, TK_ARP);
    expect(events, before + 2, true, 65, TK_ARP);
    tk_service_cancel_track(0);
    assert(!sounding(events, notes) && tk_trig_progression_edit(TK_PROG_PREVIEW_STEP, 0, 0) == -1);
    assert(tk_trig_progression_audition(TK_AUDITION_SEQUENCE, 60, NULL));
    assert(tk_service_set_backend(0, &backend));
    assert(!sounding(events, notes) && tk_trig_progression_edit(TK_PROG_PREVIEW_STEP, 0, 0) == -1);
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(0, NULL));
}

static void looping_progression(void)
{
    static TkPattern pattern;
    Events events[2] = {0};
    TkTrackBackend backend = {.output = progression_sink, .context = events, .voices = 4};
    uint8_t notes[TK_NOTES];
    const uint8_t loop = TK_AUDITION_SEQUENCE | TK_AUDITION_LOOP | 1;
    TkPatternChord chord = {.root = 9, .voicing = net_major};
    Events *selected = events + 1;
    tk_pattern_init(&pattern);
    tk_service_edit_pattern(&pattern);
    assert(tk_service_set_backend(0, &backend) && tk_service_set_backend(1, &backend));
    /* REC can start before the first change. Only FUNC+A previews a draft. */
    assert(tk_trig_progression_audition(loop, 60, &chord));
    tk_service_tick(225000, 120 * 120);
    assert(!selected->count && tk_trig_progression_now() == -1);
    assert(tk_trig_progression_edit(TK_PROG_PREVIEW_STEP, 0, 0) == 1);
    assert(tk_trig_progression_write(1, chord.root, &chord.voicing));
    assert(tk_trig_progression_audition(1, 60, &chord));
    assert(selected->count == 3 && sounding(selected, notes) == 3 && notes[0] == 69);
    assert(tk_trig_progression_edit(TK_PROG_PREVIEW_TIME, 0, 0) == (125 << 16 | 25));
    assert(tk_trig_progression_write(2, 5, &net_major));
    tk_service_tick(50000, 60 * 120);
    assert(tk_trig_progression_edit(TK_PROG_PREVIEW_STEP, 0, 0) == 2);
    assert(sounding(selected, notes) == 3 && notes[0] == 65);
    /* Erasing the current chord restores the one it replaced, then silence. */
    assert(tk_trig_progression_write(2, 0, NULL));
    assert(sounding(selected, notes) == 3 && notes[0] == 69);
    assert(tk_trig_progression_write(1, 0, NULL));
    assert(!sounding(selected, notes));
    assert(tk_trig_progression_write(2, 7, &net_major));
    /* An unsaved strike replaces the current sound only until the next change. */
    assert(tk_trig_progression_audition(1, 48, &chord));
    assert(sounding(selected, notes) == 3 && notes[0] == 57);
    tk_service_tick(15750000, 120 * 120);
    assert(tk_trig_progression_edit(TK_PROG_PREVIEW_STEP, 0, 0) == 0);
    assert(!sounding(selected, notes));
    tk_service_tick(250000, 120 * 120);
    assert(sounding(selected, notes) == 3 && notes[0] == 67);
    /* A late tick crossing a wrap dispatches only the last change it crossed. */
    assert(tk_trig_progression_write(0, 0, &net_major));
    unsigned before = selected->count;
    tk_service_tick(16010000, 120 * 120);
    assert(selected->count == before + 6 && sounding(selected, notes) == 3 && notes[0] == 67);
    assert(tk_trig_progression_edit(TK_PROG_PREVIEW_TIME, 0, 0) == (125 << 16 | 115));
    assert(!events->count && tk_trig_progression_now() == -1);
    tk_service_play_pattern(&pattern);
    assert(!sounding(selected, notes) && tk_trig_progression_edit(TK_PROG_PREVIEW_STEP, 0, 0) < 0);
    assert(!tk_trig_progression_audition(loop, 60, NULL));
    tk_service_stop();
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(0, NULL) && tk_service_set_backend(1, NULL));
}

static void transport_chord_reads(void)
{
    static TkPattern editor, transport;
    TkChordMemory voicing;
    uint8_t root;
    tk_pattern_init(&editor);
    tk_pattern_init(&transport);
    tk_service_edit_pattern(&editor);
    assert(tk_trig_progression_write(0, 9, &net_major));
    assert(tk_pattern_set_chord(&transport, 2, 0, &net_major));
    assert(tk_pattern_set_chord(&transport, 6, 5, &net_major));
    tk_service_play_address_at(1, &transport, 0);
    tk_service_tick(0, 120 * 120);
    /* No look-ahead into the first change during a leading rest. */
    assert(!tk_trig_progression_read(TK_PROG_CURRENT, false, &root, &voicing));
    assert(tk_trig_progression_edit(TK_PROG_PLAY_SPAN, 0, 0) == -1);
    tk_service_progression_position(4);
    assert(tk_trig_progression_read(4, false, &root, &voicing) && root == 9);
    assert(tk_trig_progression_read(TK_PROG_CURRENT, false, &root, &voicing) && !root);
    assert(tk_trig_progression_read(TK_PROG_NEXT, false, &root, &voicing) && root == 5);
    assert(tk_trig_progression_edit(TK_PROG_PLAY_SPAN, 0, 0) == (125 << 16 | 6 << 8 | 2));
    tk_service_progression_position(127);
    tk_service_tick(0, 60 * 120);
    assert(!tk_trig_progression_read(TK_PROG_NEXT, false, &root, &voicing));
    assert(tk_trig_progression_edit(TK_PROG_PLAY_SPAN, 0, 0) == (250 << 16 | 128 << 8 | 6));
    assert(tk_pattern_set_chord(&transport, 0, 7, &net_major));
    assert(tk_trig_progression_read(TK_PROG_NEXT, false, &root, &voicing) && root == 7);
    tk_service_stop();
    assert(!tk_trig_progression_read(TK_PROG_CURRENT, false, &root, &voicing));
    assert(!tk_trig_progression_read(TK_PROG_NEXT, false, &root, &voicing));
    tk_service_edit_pattern(NULL);
}

static void net_live_ownership(void)
{
    static TkPattern p;
    Events e[2] = {0};
    TkTrackBackend backend = {.output = progression_sink, .context = e, .voices = 4};
    tk_pattern_init(&p);
    tk_service_edit_pattern(&p);
    assert(tk_service_set_backend(0, &backend) && tk_service_set_backend(1, &backend));
    assert(tk_trig_write(0, TK_CTL_CHORD, TK_CHORD_PROG_ROOT));
    assert(tk_trig_write(1, TK_CTL_CHORD, TK_CHORD_PROG));
    assert(tk_trig_progression_write(0, 0, &net_major));
    p.net = (TkNetConfig){1, 2, 4};
    assert(tk_trig_snap(0) == 4 && !tk_trig_snap(3) && tk_trig_snap(8) == 8);
    assert(p.net.source == 1 && p.net.path == 2 && p.net.grid == 8);
    assert(tk_trig_progression_write(2, 7, &net_major));
    tk_service_play_pattern(&p);
    tk_service_progression_position(0);
    assert(tk_service_press(0, TK_USB, 0, 48, 48, 100));
    expect(e, 0, true, 48, TK_DIRECT);
    /* A legacy LFO configuration cannot move a held follower between saved changes. */
    tk_service_progression_position(1);
    assert(e->count == 1);
    tk_service_progression_position(2);
    expect(e, 2, true, 55, TK_DIRECT);
    tk_service_progression_position(0);
    expect(e, 4, true, 48, TK_DIRECT);
    tk_service_release(0, TK_USB, 0, 48);
    const TkSeed low = {.count = 1, .notes = {{48, 100, 0, 0}}};
    assert(tk_service_seed_at_position(&p, 0, 0, 1, 1, &low, false));
    expect(e, e->count - 1, true, 48, TK_DIRECT);
    tk_service_progression_position(1);
    /* The audition is literal, even though the sounding progression is C.
     * A timed release and a page exit both drop every preview note. */
    TkPatternChord preview = {.root = 2, .voicing = net_major};
    assert(tk_trig_progression_audition(1, 60, &preview));
    uint8_t notes[TK_NOTES];
    assert(sounding(e + 1, notes) == 3 && !memcmp(notes, (uint8_t[]){62, 66, 69}, 3));
    tk_service_tick(450000, 120 * 120);
    assert(!sounding(e + 1, notes));
    assert(tk_trig_progression_audition(1, 60, &preview));
    tk_notes_stop_audition();
    assert(!sounding(e + 1, notes));
    tk_service_stop();
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(0, NULL) && tk_service_set_backend(1, NULL));
}
