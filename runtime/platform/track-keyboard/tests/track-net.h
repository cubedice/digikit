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
