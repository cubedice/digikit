#include "../src/tonnetz.h"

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
    p.net = (TkNetConfig){16, TK_NET_MIN3, 8};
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
    p.net = (TkNetConfig){0, TK_NET_MAJ3, 1};
    size = tk_pattern_encode_into(&p, bytes, sizeof bytes);
    assert(size && tk_pattern_decode(&restored, bytes, size));
    assert(!restored.chord_count && !memcmp(&p.net, &restored.net, sizeof p.net));
}

static void net_shared_clock(void)
{
    static TkPattern p;
    Events e[2] = {0};
    TkTrackBackend backend = {.output = progression_sink, .context = e, .voices = 4};
    tk_pattern_init(&p);
    tk_service_edit_pattern(&p);
    assert(tk_service_set_backend(0, &backend) && tk_service_set_backend(1, &backend));
    assert(tk_trig_write(0, TK_CTL_CHORD, TK_CHORD_PROG_ROOT));
    assert(tk_trig_write(1, TK_CTL_CHORD, TK_CHORD_PROG_TONE));
    assert(tk_trig_progression_write(0, 0, &net_major));
    assert(tk_trig_progression_write(5, 2, &net_major));
    assert(tk_trig_progression_write(24, 5, &net_major));
    TkNetConfig config = {2, TK_NET_5TH, 2};
    assert(tk_trig_net(TK_NET_SET, &config));
    tk_service_play_pattern(&p);
    tk_service_net_mod(0, -32768);
    tk_service_net_mod(1, 16384);
    TkPatternChord heard;
    tk_service_net_position(0, 8, 100);
    assert(!tk_trig_net(TK_NET_CURRENT, &heard) && heard.root == 0);
    tk_service_net_position(1, 8, 101);
    const TkSeed bass = {.count = 1, .notes = {{48, 100, 0, 0}}};
    const TkSeed third = {.count = 1, .notes = {{49, 100, 0, 0}}};
    /* A negative microtiming onset samples once, before the normal boundary. */
    assert(tk_service_seed_at_position(&p, 0, 0, 2, 2, &bass, false));
    expect(e, 0, true, 55, TK_DIRECT);
    tk_service_net_mod(1, -16384);
    tk_service_net_position(2, 8, 102);
    assert(tk_trig_net(TK_NET_CURRENT, &heard) == 2 && heard.root == 7);
    tk_service_net_position(2, 8, 102);
    tk_service_net_position(3, 8, 103);
    assert(tk_service_seed_at_position(&p, 0, 1, 2, 2, &third, false));
    expect(e + 1, 0, true, 59, TK_DIRECT);
    uint8_t tonic;
    assert(tk_service_fold_chord(1, TK_STEPS, &tonic) == 0x884 && tonic == 7);
    assert(tk_service_fold_chord(1, 3, &tonic) == 0x091 && tonic == 0);
    tk_service_net_position(4, 8, 104);
    assert(tk_trig_net(TK_NET_CURRENT, &heard) == -2 && heard.root == 5);
    tk_service_retrig_seed(&p, 0, 2, &bass, 0, false);
    assert(e->count > 1);
    expect(e, e->count - 1, true, 55, TK_DIRECT);
    tk_service_net_position(5, 8, 105);
    assert(!tk_trig_net(TK_NET_CURRENT, &heard) && heard.root == 2);
    tk_service_net_mod(1, 0);
    tk_service_net_position(6, 8, 106);
    tk_service_net_position(7, 8, 107);
    assert(!tk_trig_net(TK_NET_CURRENT, &heard) && heard.root == 2);
    assert(tk_trig_net(TK_NET_REVIEW, NULL) == 5);
    assert(tk_trig_net(TK_NET_KEEP, NULL) == -1 && p.chord_count == 3);
    /* Review freezes the take while another pass plays without modulation. */
    for (uint8_t i = 0; i < 8; ++i)
        tk_service_net_position(i, 8, 108 + i);
    tk_service_stop();
    heard.step = 1;
    assert(tk_trig_net(TK_NET_ROW, &heard) && heard.step == 2 && heard.root == 7);
    assert(tk_trig_net(TK_NET_KEEP, NULL) == 1 && !p.net.source && p.chord_count == 5);
    assert(p.chords[2].step == 4 && p.chords[2].root == 5 && p.chords[4].step == 24);
    assert(!tk_trig_net(TK_NET_REVIEW, NULL));
    tk_service_net_mod(0, 0);
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(0, NULL) && tk_service_set_backend(1, NULL));
}

static void net_take_guards(void)
{
    static TkPattern p;
    tk_pattern_init(&p);
    tk_service_edit_pattern(&p);
    assert(tk_trig_progression_write(0, 0, &net_major));
    TkNetConfig config = {1, TK_NET_5TH, 1};
    assert(tk_trig_net(TK_NET_SET, &config));
    tk_service_play_pattern(&p);
    TkPatternChord heard;
    tk_service_net_mod(0, 8192);
    tk_service_net_position(0, 4, 1);
    tk_service_net_position(2, 4, 3);
    tk_service_net_position(3, 4, 4);
    assert(!tk_trig_net(TK_NET_REVIEW, NULL));
    assert(tk_trig_net(TK_NET_REC_ON, NULL));
    tk_service_net_position(0, 4, 5);
    tk_service_net_position(1, 4, 6);
    assert(tk_trig_net(TK_NET_REC_OFF, NULL));
    tk_service_net_position(1, 4, 6);
    assert(tk_trig_net(TK_NET_CURRENT, &heard) == 99);
    tk_service_net_position(2, 4, 7);
    assert(tk_trig_net(TK_NET_CURRENT, &heard) == 1 && heard.root == 4);
    tk_service_net_position(3, 4, 8);
    assert(!tk_trig_net(TK_NET_REVIEW, NULL));
    for (uint8_t i = 0; i < 17; ++i) {
        tk_service_net_mod(0, i % 2 ? -8192 : 8192);
        tk_service_net_position(i, 17, 9 + i);
    }
    tk_service_stop();
    assert(tk_trig_net(TK_NET_REVIEW, NULL) == -1);
    assert(!tk_trig_net(TK_NET_KEEP, NULL) && p.net.source == 1 && p.chord_count == 1);
    tk_service_play_pattern(&p);
    for (uint8_t i = 0; i < 4; ++i)
        tk_service_net_position(i, 4, 26 + i);
    tk_service_stop();
    assert(tk_trig_net(TK_NET_REVIEW, NULL) == 2);
    assert(tk_trig_net(TK_NET_CANCEL, NULL) && !tk_trig_net(TK_NET_KEEP, NULL));
    assert(tk_trig_progression_write(1, 5, &net_major));
    assert(!tk_trig_net(TK_NET_REVIEW, NULL) && p.chord_count == 2);
    assert(tk_trig_progression_write(1, 0, NULL));
    tk_service_play_pattern(&p);
    for (uint8_t i = 0; i < 16; ++i) {
        tk_service_net_mod(0, i % 2 ? -8192 : 8192);
        tk_service_net_position(i, 16, 30 + i);
    }
    tk_service_stop();
    assert(tk_trig_net(TK_NET_REVIEW, NULL) == 16);
    assert(tk_trig_net(TK_NET_KEEP, NULL) == 1 && p.chord_count == TK_PATTERN_CHORDS);
    assert(!p.net.source && p.chords[15].root == 9 && p.chords[15].step == 15);
    tk_service_net_mod(0, 0);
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
    TkNetConfig config = {1, TK_NET_5TH, 1};
    assert(tk_trig_net(TK_NET_SET, &config));
    tk_service_play_pattern(&p);
    tk_service_net_position(0, 2, 1);
    assert(tk_service_press(0, TK_USB, 0, 48, 48, 100));
    expect(e, 0, true, 48, TK_DIRECT);
    tk_service_net_mod(0, 16384);
    tk_service_net_position(1, 2, 2);
    expect(e, 2, true, 55, TK_DIRECT);
    tk_service_net_position(0, 2, 3);
    expect(e, 4, true, 48, TK_DIRECT);
    tk_service_release(0, TK_USB, 0, 48);
    /* In a two-step loop the next grid point shares a step index with the
     * last pass. The next onset must use this pass's sample. */
    tk_service_net_mod(0, -16384);
    const TkSeed low = {.count = 1, .notes = {{48, 100, 0, 0}}};
    assert(tk_service_seed_at_position(&p, 0, 0, 1, 1, &low, false));
    expect(e, e->count - 1, true, 53, TK_DIRECT);
    tk_service_net_position(1, 2, 4);
    /* The audition is literal, even though the sounding progression is F.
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
    tk_service_net_mod(0, 0);
    tk_service_edit_pattern(NULL);
    assert(tk_service_set_backend(0, NULL) && tk_service_set_backend(1, NULL));
}
