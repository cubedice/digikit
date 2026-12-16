#include "../src/split-play.h"
#include "../src/split-view.h"
#include "../src/track-pattern-fw.h"

static TkPattern rows;
static uint8_t focus, cursor, grid[TK_TRACKS];
static unsigned warnings, advances;
static unsigned row_reads, preview_checks;
static struct {
    uint8_t note, velocity;
    int8_t micro;
    uint64_t ticks;
} native_rows[2][TK_STEPS];

uint32_t tk_pattern_fw_selected(void)
{
    return 1;
}
uint32_t tk_pattern_fw_generation(uint32_t address)
{
    assert(address == 1);
    ++preview_checks;
    return 0;
}
const TkPattern *tk_pattern_fw_read(uint32_t address)
{
    return address == 1 ? &rows : NULL;
}
TkPattern *tk_pattern_fw_get(uint32_t address)
{
    return address == 1 ? &rows : NULL;
}
TkPattern *tk_pattern_fw_peek(uint32_t address)
{
    return tk_pattern_fw_get(address);
}
void tk_pattern_fw_dirty(uint32_t address)
{
    assert(address == 1);
}
uint8_t tk_midi_selected_track(void)
{
    return focus;
}
uint32_t pp_selected_tempo(void)
{
    return 14400;
}
uint8_t tk_chord_view_root_base(uint8_t track)
{
    assert(track < TK_TRACKS);
    ++row_reads;
    return 60;
}
bool tk_split_visible(void)
{
    return false;
}
bool tk_split_learn(uint8_t pitch)
{
    (void)pitch;
    return false;
}
void tk_split_notice(const char *text)
{
    assert(text);
    ++warnings;
}

bool tk_split_grid(uint8_t track, bool step, TkCaptureGrid *g)
{
    if (step)
        assert(track == focus);
    *g = (TkCaptureGrid){.step = step ? cursor : grid[track], .micro = step ? 0 : (int)track - 1};
    return true;
}

bool tk_split_native(uint8_t track, TkCaptureGrid g, uint8_t pitch, uint8_t vel, uint64_t ticks)
{
    assert(track < 2 && g.step < TK_STEPS);
    if (ticks) {
        assert(native_rows[track][g.step].note == pitch);
        native_rows[track][g.step].ticks = ticks;
        return true;
    }
    if (vel && native_rows[track][g.step].velocity)
        return false;
    native_rows[track][g.step].note = pitch;
    native_rows[track][g.step].velocity = vel;
    native_rows[track][g.step].micro = g.micro;
    return true;
}

void tk_split_advance(uint8_t track, uint8_t step)
{
    assert(focus == track && cursor == step);
    ++cursor;
    ++advances;
}

static void test_pattern_split(void)
{
    tk_pattern_init(&rows);
    tk_service_edit_pattern(&rows);
    Events events[2] = {0};
    for (unsigned i = 0; i < 2; ++i) {
        TkTrackBackend b = {.output = live_sink, .context = events + i, .voices = 4};
        assert(tk_service_set_backend(i, &b));
    }
    TkSplitConfig c = tk_split_defaults(0);
    c.row[0].velocity = 81;
    c.enabled = 1;
    assert(tk_split_settings(&c, true));
    assert(!tk_split_pad(0, true, false));
    TkSplitPreview preview;
    row_reads = 0;
    tk_split_preview(&c, &preview);
    assert(row_reads == 2); /* Read the root once per row, not once per pad. */
    preview_checks = 0;
    for (unsigned block = 0; block < 160; ++block) {
        tk_test_capture_blocks(block);
        assert(!tk_split_preview_changed());
    }
    assert(preview_checks == 3 && row_reads == 2); /* 40-block cadence, no redraw. */
    assert(!preview.held && !preview.linked && !preview.chord.voice.count);
    assert(preview.key[9].pitch == 62 && preview.key[9].voice.count == 3 &&
           preview.key[9].voice.intervals[1] == 3 && preview.key[0].pitch == 72);
    assert(!events[0].count && !events[1].count && !warnings);
    assert(tk_split_led(0, false) == -1);
    for (unsigned pad = 0; pad < 16; ++pad)
        assert(tk_split_led(pad, true) == (pad < 8 ? 0x71 : 0x31));
    /* No prior keyboard or poly setup on either track. Leave a third
     * track in focus, with a different clock for each destination. */
    focus = 7;
    grid[0] = 5;
    grid[1] = 11;
    capture_mode = TK_CAPTURE_LIVE;
    tk_test_capture_blocks(200);
    assert(tk_split_pad(9, true, true)); /* Dm */
    assert(events[0].count == 3 && !events[1].count);
    expect(events, 0, true, 62, TK_DIRECT);
    expect(events, 1, true, 65, TK_DIRECT);
    tk_test_capture_blocks(250);
    assert(tk_split_pad(1, true, true)); /* linked F */
    assert(tk_split_led(1, true) == 0x11 && tk_split_led(9, true) == 0x11);
    expect(events + 1, 0, true, 77, TK_DIRECT);
    assert(tk_split_preview_changed() && !tk_split_preview_changed());
    tk_split_preview(&c, &preview);
    assert(preview.held == ((1u << 9) | (1u << 1)) && preview.linked == (1u << 9));
    assert(preview.chord.pitch == 2 && preview.chord.voice.count == 3);
    assert(preview.key[1].pitch == 77 && preview.key[5].pitch == 93);
    assert(events[1].events[0].velocity == 81);
    tk_test_capture_blocks(300);
    assert(tk_split_pad(1, false, false));
    assert(tk_split_led(1, true) == 0x71 && tk_split_led(9, true) == 0x11);
    assert(events[0].count == 3 && events[1].count == 2);
    c.enabled = 0;
    assert(tk_split_settings(&c, true));
    assert(tk_split_led(9, true) == -1);
    tk_test_capture_blocks(600);
    assert(tk_split_pad(9, false, false));
    assert(!warnings && events[0].count == 6);
    assert(native_rows[0][5].note == 62 && native_rows[0][5].micro == -1);
    assert(native_rows[0][5].ticks == 400u * 28800u);
    assert(native_rows[1][11].note == 77 && native_rows[1][11].velocity == 81);
    assert(native_rows[1][11].ticks == 50u * 28800u);
    TkStepAttachment a;
    assert(tk_pattern_step_attachment(&rows, 0, 5, &a));
    assert(a.locks.user.count == 3 && a.locks.user.notes[1].interval == 3 &&
           a.locks.values[TK_CTL_POLY] && (a.locks.mask & TK_RECIPE_OVERRIDE));
    assert(tk_pattern_step_attachment(&rows, 1, 11, &a));
    assert(!a.seed.count && a.locks.values[TK_CTL_CHORD] == TK_CHORD_PLAY);
    /* Play the saved trig with Split disabled. */
    tk_service_play_pattern(&rows);
    TkSeed seed = {.count = 1, .notes = {{.pitch = 62, .velocity = 100}}};
    assert(tk_service_seed(0, 5, &seed));
    tk_service_tick(0, 14400);
    expect(events, 6, true, 62, TK_DIRECT);
    expect(events, 7, true, 65, TK_DIRECT);
    expect(events, 8, true, 69, TK_DIRECT);
    tk_service_stop();
    tk_service_play_pattern(NULL);

    /* Record only the upper part from USB while the DIN bass still plays.
     * Changing destinations before note-off must not redirect either tail. */
    c.enabled = 1;
    c.record = 1;
    c.row[0].mode = TK_ROW_CHRM;
    c.row[0].velocity = 0;
    c.transpose[0] = 1;
    grid[0] = grid[1] = 7;
    assert(tk_split_settings(&c, true));
    tk_split_midi(0, 60, 92);
    tk_split_midi(16, 48, 103);
    c.row[0].track = 2;
    assert(tk_split_settings(&c, true));
    tk_test_capture_blocks(700);
    tk_split_midi(0, 60, 0);
    tk_split_disconnect(16);
    assert(native_rows[1][7].note == 72 && native_rows[1][7].velocity == 92);
    assert(native_rows[1][7].ticks == 100u * 28800u && !native_rows[0][7].velocity);
    uint16_t keys;
    assert(!tk_trig_pitch_display(0, &keys) && !keys);
    assert(!tk_trig_pitch_display(1, &keys) && !keys);

    c.row[0].track = 1;
    c.record = 0;
    assert(tk_split_settings(&c, true));
    capture_mode = TK_CAPTURE_STEP;
    cursor = 3;
    assert(tk_split_pad(8, true, true) && tk_split_pad(0, true, true));
    assert(tk_split_pad(4, true, true));
    assert(tk_split_pad(0, false, false) && tk_split_pad(4, false, false));
    assert(!advances && !warnings);
    assert(tk_split_pad(8, false, false));
    assert(advances == 1 && cursor == 4);
    assert(native_rows[0][3].note == 60 && native_rows[1][3].note == 72);
    assert(tk_pattern_step_attachment(&rows, 1, 3, &a) && a.seed.count == 2);
    assert(a.seed.notes[1].pitch == 76 && !a.seed.notes[1].delay_us);
    cursor = 3;
    assert(tk_split_pad(2, true, true) && tk_split_pad(2, false, false));
    assert(warnings == 1 && advances == 1 && native_rows[1][3].note == 72);
    assert(tk_pattern_step_attachment(&rows, 1, 3, &a) && a.seed.count == 2);
    static uint8_t bytes[TK_PATTERN_BYTES];
    static TkPattern restored;
    size_t size = tk_pattern_encoded_size(&rows);
    assert(size <= sizeof bytes && tk_pattern_encode(&rows, bytes, size));
    assert(tk_pattern_decode(&restored, bytes, size));
    assert(!memcmp(&restored.split, &c, sizeof c));
    assert(tk_pattern_step_attachment(&restored, 0, 5, &a) && a.locks.user.count == 3);
    assert(tk_pattern_step_attachment(&restored, 1, 3, &a) && a.seed.count == 2);
    assert(!tk_pattern_has_track(&restored, focus));
    capture_mode = TK_CAPTURE_OFF;
    tk_split_cancel();
    /* A held F stays an F after Dm changes to Em, then resolves to G
     * when released. Only the last chord stays marked after release. */
    c.row[0].mode = TK_ROW_CHRD;
    assert(tk_split_settings(&c, true));
    assert(tk_split_pad(9, true, true) && tk_split_pad(9, false, true));
    assert(tk_split_pad(1, true, true));
    assert(tk_split_pad(10, true, true) && tk_split_pad(10, false, true));
    tk_split_preview(&c, &preview);
    assert(preview.key[0].pitch == 76 && preview.key[1].pitch == 77);
    assert(preview.linked == 1u << 10 && preview.held == 2);
    assert(tk_split_pad(1, false, true));
    tk_split_preview(&c, &preview);
    assert(preview.key[1].pitch == 79 && !preview.held && preview.linked == 1u << 10);
    tk_split_cancel();
    c.row[0].mode = TK_ROW_MEM;
    c.row[1].mode = TK_ROW_PROG;
    tk_split_preview(&c, &preview);
    assert(preview.key[0].pitch == TK_SPLIT_EMPTY && preview.key[15].pitch == TK_SPLIT_EMPTY);
    assert(warnings == 1); /* No EMPTY MEMORY / NO PROGRESSION from a redraw. */

    /* A progression is pattern-wide, but a recalled memory and the KEY
     * scale belong to the destination, even with another track in focus. */
    TkChordMemory major = {.count = 3, .intervals = {0, 4, 7}};
    TkChordMemory minor = {.count = 3, .intervals = {0, 3, 7}};
    assert(tk_pattern_set_chord(&rows, 0, 0, &major));
    assert(tk_pattern_set_chord(&rows, 5, 9, &minor));
    rows.tracks[1].build.key = 3;
    rows.tracks[1].memory[0] = minor;
    c.link = 0;
    c.row[0].octave = 0;
    const struct {
        uint8_t mode, pad, count, first, second;
    } layouts[] = {
        {TK_ROW_KEY, 1, 1, 64, 0},  {TK_ROW_CHRD, 1, 1, 64, 0}, {TK_ROW_PROG, 3, 3, 69, 72},
        {TK_ROW_ROOT, 1, 1, 69, 0}, {TK_ROW_MEM, 4, 3, 74, 77}, {TK_ROW_DRUM, 3, 1, 39, 0},
    };
    for (unsigned i = 0; i < sizeof layouts / sizeof layouts[0]; ++i) {
        c.row[0].mode = layouts[i].mode;
        assert(tk_split_settings(&c, true));
        tk_split_preview(&c, &preview);
        assert(preview.key[layouts[i].pad].pitch == layouts[i].first);
        events[1].count = 0;
        assert(tk_split_pad(layouts[i].pad, true, true));
        assert(events[1].count == layouts[i].count);
        expect(events + 1, 0, true, layouts[i].first, TK_DIRECT);
        if (layouts[i].second)
            expect(events + 1, 1, true, layouts[i].second, TK_DIRECT);
        assert(tk_split_pad(layouts[i].pad, false, false));
        assert(events[1].count == layouts[i].count * 2u);
    }
    tk_split_cancel();
    tk_service_edit_pattern(NULL);
    for (unsigned i = 0; i < 2; ++i)
        assert(tk_service_set_backend(i, NULL));
}

/* The row voices its own chord with CHRD at PLAY, and a linked track plays that chord. */
static void test_split_row_leads_links(void)
{
    tk_pattern_init(&rows);
    tk_service_edit_pattern(&rows);
    Events events[3] = {0};
    for (unsigned i = 0; i < 3; ++i) {
        TkTrackBackend b = {.output = live_sink, .context = events + i, .voices = 4};
        assert(tk_service_set_backend(i, &b));
    }
    TkSplitConfig c = tk_split_defaults(0);
    c.enabled = 1;
    assert(tk_split_settings(&c, true));
    TkPerformance full = {.source = 1, .role = TK_FOLLOW_FULL};
    assert(tk_trig_performance(2, &full, true));
    assert(rows.tracks[0].params.chord == TK_CHORD_PLAY);

    uint8_t pitches[TK_NOTES];
    assert(tk_split_pad(9, true, true)); /* Dm */
    assert(sounding(&events[0], pitches) == 3 && !memcmp(pitches, (uint8_t[]){62, 65, 69}, 3));
    assert(sounding(&events[2], pitches) == 3 && !memcmp(pitches, (uint8_t[]){62, 65, 69}, 3));
    assert(tk_split_pad(10, true, true)); /* Em */
    assert(sounding(&events[2], pitches) == 3 && !memcmp(pitches, (uint8_t[]){64, 67, 71}, 3));
    assert(tk_split_pad(10, false, false));
    assert(sounding(&events[2], pitches) == 3 && !memcmp(pitches, (uint8_t[]){62, 65, 69}, 3));
    assert(tk_split_pad(9, false, false));
    assert(!sounding(&events[0], pitches) && !sounding(&events[2], pitches));

    /* A fixed chord on the row's track is for its own keys, not for the row. */
    assert(tk_trig_write(0, TK_CTL_CHORD, TK_CHORD_MAJ));
    assert(tk_split_pad(9, true, true));
    assert(sounding(&events[2], pitches) == 3 && !memcmp(pitches, (uint8_t[]){62, 65, 69}, 3));
    assert(tk_split_pad(9, false, false));

    /* Two voices on the row's track: the linked track gets the two that sound. */
    assert(tk_trig_write(0, TK_CTL_VOICES, 2));
    assert(tk_split_pad(9, true, true));
    assert(sounding(&events[0], pitches) == 2);
    assert(sounding(&events[2], pitches) == 2 && !memcmp(pitches, (uint8_t[]){62, 65}, 2));
    assert(tk_split_pad(9, false, false));
    tk_split_cancel();
    tk_service_edit_pattern(NULL);
    for (unsigned i = 0; i < 3; ++i)
        assert(tk_service_set_backend(i, NULL));
}
