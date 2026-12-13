/* V7 keeps its extra rows sparse, both across tracks and within a rhythm. */
static void performance_storage(void)
{
    static TkPattern p, restored;
    static uint8_t bytes[TK_PATTERN_BYTES], old[TK_PATTERN_BYTES];
    tk_pattern_init(&p);
    size_t empty = tk_pattern_encode_into(&p, old, sizeof old);
    assert(empty == TK_PATTERN_HEADER);
    p.tracks[0].performance.split = TK_SPLIT_SCALE;
    assert(tk_pattern_has_track(&p, 0));
    size_t split = tk_pattern_encoded_size(&p);
    const unsigned first = TK_PATTERN_HEADER + 2 + 3 + 2;
    assert(split < empty + TK_CONFIG_V2_BYTES && tk_pattern_encode(&p, bytes, split));
    assert(bytes[first + 7] == TK_SPLIT_SCALE);
    assert(tk_pattern_decode(&restored, bytes, split));
    assert(restored.tracks[0].performance.split == TK_SPLIT_SCALE);
    assert(!restored.tracks[0].performance.lead);
    assert(tk_pattern_copy_track(&restored, 0, NULL, 0) && !tk_pattern_has_track(&restored, 0));
    assert(tk_pattern_encode_into(&restored, bytes, sizeof bytes) == empty);
    assert(!memcmp(old, bytes, empty));

    TkPerformance *a = &p.tracks[0].performance;
    /* Turning off the split retains the destination without a full TKEY. */
    *a = (TkPerformance){.lead = 2};
    assert(tk_pattern_has_track(&p, 0) && tk_pattern_encoded_size(&p) == split);
    assert(tk_pattern_encode(&p, bytes, split) && tk_pattern_decode(&restored, bytes, split));
    assert(restored.tracks[0].performance.lead == 2 && !restored.tracks[0].performance.split);
    *a = (TkPerformance){.style = TK_STYLE_HARP,
                         .jitter = 100,
                         .velocity = 127,
                         .span = 3,
                         .pattern = TK_PATTERN_WALTZ,
                         .rotation = 15,
                         .zone = 10,
                         .split = TK_SPLIT_CHORD,
                         .lead = TK_TRACKS,
                         .source = 16,
                         .role = TK_FOLLOW_THIRD,
                         .transpose = -3,
                         .gain = 127,
                         .legato = 1};
    assert(tk_pattern_encoded_size(&p) == split);
    a->hit[15] = (TkHit){TK_HIT_TIE, 127, 100};
    assert(tk_pattern_encoded_size(&p) == split + 3);
    TkPerformance *b = &p.tracks[15].performance;
    b->lead = 1;
    b->source = 4;
    b->transpose = 3;
    b->pattern = TK_PATTERN_USER;
    b->hit[0] = (TkHit){TK_HIT_ALL, 87, 33};
    b->hit[9].velocity = 76;
    assert(!tk_follow_valid(p.tracks, 3, 1) && !tk_follow_valid(p.tracks, 3, 4));
    assert(tk_follow_valid(p.tracks, 3, 5));
    size_t sparse = tk_pattern_encoded_size(&p);
    assert(tk_pattern_encode(&p, bytes, sparse));
    assert(tk_pattern_decode(&restored, bytes, sparse));
    assert(!memcmp(a, &restored.tracks[0].performance, sizeof *a));
    assert(!memcmp(b, &restored.tracks[15].performance, sizeof *b));
    assert(!tk_performance_used(&restored.tracks[8].performance));
    assert(tk_pattern_copy_track(&restored, 8, &restored, 15));
    assert(!memcmp(b, &restored.tracks[8].performance, sizeof *b));

    /* Recompute the checksum to exercise the row validator. No early
     * settings may escape into the destination when a later row fails. */
    const unsigned second = first + TK_PERFORMANCE_ROW_BYTES + 3;
    const unsigned bad[] = {first + 7,   first + 7,   second + 8, second + 10,
                            second + 15, second + 16, second + 17};
    const uint8_t values[] = {3, (TK_TRACKS + 1) << 2, 1, 7, TK_HIT_ADD4 + 1, 128, 101};
    for (unsigned i = 0; i < sizeof values; ++i) {
        assert(tk_pattern_encode(&p, bytes, sparse));
        bytes[bad[i]] = values[i];
        pattern_rehash(bytes, sparse);
        assert(!tk_pattern_decode(&restored, bytes, sparse));
        assert(!memcmp(b, &restored.tracks[8].performance, sizeof *b));
    }
    assert(tk_pattern_encode(&p, bytes, sparse));
    for (size_t n = TK_PATTERN_HEADER; n < sparse; ++n) {
        pattern_rehash(bytes, n);
        assert(!tk_pattern_decode(&restored, bytes, n));
    }
    memset(bytes, 0xa5, sparse);
    assert(!tk_pattern_encode_into(&p, bytes, sparse - 1));
    assert(bytes[sparse - 1] == 0xa5 && memcmp(bytes, "TKPT", 4));
    b->source = 1;
    assert(!tk_pattern_encode_into(&p, bytes, sizeof bytes));
    b->source = 4;
    b->lead = TK_TRACKS + 1;
    assert(!tk_pattern_encode_into(&p, bytes, sizeof bytes));
    b->lead = 1;
    b->hit[8].chance = 101;
    assert(!tk_pattern_encode_into(&p, bytes, sizeof bytes));
    b->hit[8].chance = 0;

    /* Coexist with memories and a non-default Tonnetz progression. */
    p.tracks[15].memory[0] = (TkChordMemory){3, {0, 4, 7}};
    p.tracks[15].selected_memory = 1;
    assert(tk_pattern_set_chord(&p, 3, 5, &p.tracks[15].memory[0]));
    p.net = (TkNetConfig){16, 1, 8};
    size_t size = tk_pattern_encoded_size(&p);
    assert(tk_pattern_encode(&p, bytes, size) && tk_pattern_decode(&restored, bytes, size));
    assert(restored.net.grid == 8 && restored.net.source == 16 && restored.chords[0].root == 5);
    assert(restored.tracks[15].selected_memory == 1);
    assert(!memcmp(b, &restored.tracks[15].performance, sizeof *b));
    *a = *b = (TkPerformance){0};
    size_t legacy = tk_pattern_encode_into(&p, old, sizeof old);
    assert(legacy && old[4] == 6);
    assert(tk_pattern_decode(&restored, old, legacy));
    assert(!tk_performance_used(&restored.tracks[15].performance));
    assert(tk_pattern_encode_into(&restored, bytes, sizeof bytes) == legacy);
    assert(!memcmp(old, bytes, legacy));
}
