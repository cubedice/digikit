/* Pattern Split survives even with no per-track record or with Split off. */
static void split_storage(void)
{
    static TkPattern p, restored;
    uint8_t bytes[64];
    tk_pattern_init(&p);
    assert(!tk_split_used(&p.split));
    p.split = tk_split_defaults(15);
    assert(!p.split.enabled && p.split.row[0].track == 0 && p.split.row[1].track == 15);
    size_t size = tk_pattern_encoded_size(&p);
    assert(size < sizeof bytes && tk_pattern_encode(&p, bytes, size));
    assert(bytes[4] == 8 && tk_pattern_decode(&restored, bytes, size));
    assert(!memcmp(&p.split, &restored.split, sizeof p.split));
    assert(!tk_pattern_has_track(&restored, 0) && !tk_pattern_has_track(&restored, 15));

    p.split = (TkSplitConfig){.row = {{15, TK_ROW_DRUM, -3, 127}, {0, TK_ROW_MEM, 3, 1}},
                              .enabled = 1,
                              .record = 2,
                              .transpose = {3, -3}};
    assert(tk_pattern_encode(&p, bytes, size) && tk_pattern_decode(&restored, bytes, size));
    assert(!memcmp(&p.split, &restored.split, sizeof p.split));
    assert(tk_pattern_copy_track(&restored, 15, NULL, 0));
    assert(!memcmp(&p.split, &restored.split, sizeof p.split));

    /* Reject malformed or truncated records without changing the current routes. */
    p.split = tk_split_defaults(3);
    const unsigned first = TK_PATTERN_HEADER + 2 + 3;
    const uint8_t bad[][2] = {{0, 12}, {1, 128}, {2, 128}, {3, 7}, {6, 112}, {7, 128}};
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        assert(tk_pattern_encode(&p, bytes, size));
        bytes[first + bad[i][0]] = bad[i][1];
        pattern_rehash(bytes, size);
        assert(!tk_pattern_decode(&restored, bytes, size));
        assert(restored.split.enabled && restored.split.record == 2);
    }
    for (size_t n = TK_PATTERN_HEADER; n < size; ++n) {
        assert(tk_pattern_encode(&p, bytes, size));
        pattern_rehash(bytes, n);
        assert(!tk_pattern_decode(&restored, bytes, n));
        assert(!tk_pattern_encode_into(&p, bytes, n));
    }
    p.split.row[0].track = TK_TRACKS;
    assert(!tk_pattern_encode_into(&p, bytes, sizeof bytes));
    p.split.row[0].track = p.split.row[1].track;
    assert(!tk_pattern_encode_into(&p, bytes, sizeof bytes));
    p.split = tk_split_defaults(3);
    p.split.transpose[1] = -4;
    assert(!tk_pattern_encode_into(&p, bytes, sizeof bytes));
    p.split = (TkSplitConfig){0};
    assert(tk_split_valid(&p.split));
    assert(tk_pattern_encode_into(&p, bytes, sizeof bytes) == TK_PATTERN_HEADER);
    assert(tk_pattern_decode(&restored, bytes, TK_PATTERN_HEADER));
    assert(!tk_split_used(&restored.split));
}

/* V7 keeps its extra rows sparse, both across tracks and within a rhythm. */
static void performance_storage(void)
{
    split_storage();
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
    b->hit[4] = (TkHit){.action = TK_HIT_FIFTH};
    b->hit[9].velocity = 76;
    b->hit[15] = (TkHit){.action = TK_HIT_SIXTEENTH};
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

    /* A bypassed USER rhythm keeps its hits and its place in the selector.
     * Active and parked IDs are mutually exclusive, even on corrupt input. */
    TkPerformance parked = *b, roundtrip;
    parked.pattern = 0;
    parked.parked_pattern = TK_PATTERN_USER;
    size_t row = tk_performance_encode(&parked, bytes, sizeof bytes);
    assert(row && bytes[4] == (TK_PATTERN_USER << 4));
    assert(tk_performance_decode(&roundtrip, bytes, row) == row);
    assert(!memcmp(&roundtrip, &parked, sizeof parked));
    /* Keep the original ALL code and append the new members after ADD4. */
    assert(bytes[TK_PERFORMANCE_ROW_BYTES] == 6);
    assert(bytes[TK_PERFORMANCE_ROW_BYTES + 3] == 11);
    assert(bytes[TK_PERFORMANCE_ROW_BYTES + 9] == 22);
    bytes[4] |= TK_PATTERN_POCKET;
    assert(!tk_performance_decode(&roundtrip, bytes, row));
    bytes[4] = (TK_PATTERN_USER + 1) << 4;
    assert(!tk_performance_decode(&roundtrip, bytes, row));

    /* Recompute the checksum to exercise the row validator. No early
     * settings may escape into the destination when a later row fails. */
    const unsigned second = first + TK_PERFORMANCE_ROW_BYTES + 3;
    const unsigned bad[] = {first + 7,   first + 7,   second + 8, second + 10,
                            second + 15, second + 16, second + 17};
    const uint8_t values[] = {3, (TK_TRACKS + 1) << 2, 1, 7, TK_HIT_SIXTEENTH + 1, 128, 101};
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
    assert(bytes[4] == 7);
    p.split = tk_split_defaults(0);
    p.split.enabled = 1;
    p.split.record = 1;
    p.split.point = 127;
    assert(tk_pattern_encode_into(&p, old, sizeof old) == size + TK_SPLIT_BYTES);
    assert(tk_pattern_decode(&restored, old, size + TK_SPLIT_BYTES));
    assert(!memcmp(&p.split, &restored.split, sizeof p.split));
    assert(restored.net.path == 1 && restored.chords[0].root == 5);
    assert(!memcmp(b, &restored.tracks[15].performance, sizeof *b));
    assert(tk_pattern_decode(&restored, bytes, size) && !tk_split_used(&restored.split));
    p.split = (TkSplitConfig){0};
    *a = *b = (TkPerformance){0};
    size_t legacy = tk_pattern_encode_into(&p, old, sizeof old);
    assert(legacy && old[4] == 6);
    assert(tk_pattern_decode(&restored, old, legacy));
    assert(!tk_performance_used(&restored.tracks[15].performance));
    assert(tk_pattern_encode_into(&restored, bytes, sizeof bytes) == legacy);
    assert(!memcmp(old, bytes, legacy));
}
