#include "../src/track-capture.h"
#include "../src/track-native.h"
#include "../src/track-sequence.h"

#include <assert.h>

static uint32_t blocks, policy_edit;

uint32_t tk_pattern_fw_generation(uint32_t address)
{
    (void)address;
    return policy_edit;
}

unsigned tk_progression_length(uint32_t pattern)
{
    (void)pattern;
    return TK_STEPS;
}

static TkPattern bank_a, bank_b;
static TkNoteEvent events[64];
static unsigned count;

static uint8_t native_ticket;
static int8_t native_rate;
static unsigned native_notes, native_releases;

int8_t tk_native_canopy_retrig_rate(uint8_t track)
{
    assert(track == 0);
    return 12;
}

bool tk_native_try_canopy_shadow(uint8_t track, uint8_t pitch, uint8_t velocity, int8_t retrig_rate,
                                 uint8_t ticket)
{
    assert(track == 0 && pitch == 60 && ticket);
    if (velocity) {
        native_ticket = ticket;
        native_rate = retrig_rate;
        ++native_notes;
    } else {
        assert(ticket == native_ticket);
        ++native_releases;
    }
    return true;
}

uint32_t dkrt_blocks(void)
{
    return blocks;
}

uint32_t tk_capture_midi_mode(void)
{
    return TK_CAPTURE_OFF;
}

uint32_t dkrt_irq_mask(void)
{
    return 0;
}

void dkrt_irq_restore(uint32_t sr)
{
    assert(sr == 0);
}

static bool output(void *unused, uint8_t track, const TkNoteEvent *event)
{
    (void)unused;
    assert(track == 0 && count < sizeof events / sizeof events[0]);
    events[count++] = *event;
    return true;
}

static void native_due(void)
{
    const uint32_t lengths[128] = {[0] = 5400000, [1] = 10800000};
    uint32_t id = 0x41800000;
    TkSequenceHit hit = {.pattern = id,
                         .track = 0,
                         .step = 4,
                         .count = 3,
                         .notes = {{60, 90, 1}, {64, 80, 0}, {67, 70, 127}},
                         .audio = {.sound = 1, .count = 1, .locks = {{4, 8}}}};
    tk_service_tick(0, 14400);
    assert(!tk_sequence_offer(TK_SEQUENCE_MIDI, &hit));
    tk_sequence_drain(id, true, 0, lengths);
    assert(!tk_sequence_wants_seed(id, 0, 4));
    assert(tk_trig_write(0, TK_CTL_POLY, true));
    assert(tk_trig_lock_write(0, 5, TK_CTL_POLY, false, false));
    ++policy_edit;
    tk_sequence_drain(id, true, 0, lengths);
    assert(tk_sequence_wants_seed(id, 0, 4));
    assert(!tk_sequence_wants_seed(id, 0, 5));
    assert(!tk_sequence_wants_seed(id + 1u, 0, 4));
    assert(tk_sequence_offer(TK_SEQUENCE_AUDIO, &hit));
    tk_sequence_drain(id, true, 0, lengths);
    assert(count == 3 && events[0].pitch == 60 && events[0].velocity == 90);
    assert(events[1].pitch == 64 && events[2].pitch == 67);
    const TkSequenceHit automation = {.pattern = id,
                                      .track = 0,
                                      .step = 5,
                                      .parameters_only = true,
                                      .audio = {.count = 2, .locks = {{4, 10}, {5, 12}}}};
    assert(tk_sequence_offer(TK_SEQUENCE_AUDIO, &automation));
    tk_sequence_drain(id, true, 0, lengths);
    const TkSequenceAudio *audio = tk_sequence_audio(0);
    assert(count == 3 && audio && audio->sound == 1 && audio->count == 2);
    assert(audio->locks[0].value == 10 && audio->locks[1].value == 12);
    tk_service_tick(249999, 14400);
    assert(count == 3);
    tk_service_tick(1, 14400);
    assert(count == 4 && !events[3].on && events[3].pitch == 64);
    tk_sequence_drain(id, true, 1, lengths);
    assert(count == 6 && !events[4].on && !events[5].on);

    hit.step = 8;
    for (unsigned i = 0; i < 31; ++i)
        assert(tk_sequence_offer(TK_SEQUENCE_AUDIO, &hit));
    assert(!tk_sequence_offer(TK_SEQUENCE_AUDIO, &hit));
    tk_sequence_drain(id + 1u, true, 0, lengths);
    assert(count == 6); /* Queued outgoing hits cannot play the new pattern. */

    hit.pattern = id + 1u;
    hit.audio = (TkSequenceAudio){0};
    assert(tk_sequence_offer(TK_SEQUENCE_MIDI, &hit));
    tk_sequence_drain(hit.pattern, true, 0, lengths);
    assert(count == 9);
    hit.count = 0;
    hit.step = 5; /* Step lock turns POLY off. Stock owns the new hit. */
    assert(tk_sequence_offer(TK_SEQUENCE_MIDI, &hit));
    tk_sequence_drain(hit.pattern, true, 0, lengths);
    assert(count == 12);
    tk_sequence_drain(0, false, 0, lengths);
    assert(!tk_sequence_wants_seed(hit.pattern, 0, 4));
}

static void queue_payloads(void)
{
    const uintptr_t id = 0x41800000;
    const uint32_t lengths[128] = {0};
    const unsigned last = TK_NATIVE_LOCKS_PER_HIT - 1;
    TkSequenceHit hit = {
        .pattern = id,
        .step = 4,
        .count = 1,
        .notes = {{60, 90, 127}},
        .audio = {.sound = 7, .flags = 123, .count = TK_NATIVE_LOCKS_PER_HIT, .pool_sound = 9}};
    for (uint16_t i = 0; i <= last; ++i)
        hit.audio.locks[i] = (TkSequenceLock){i, 100 + i};
    tk_sequence_drain(id, true, 0, lengths);
    assert(tk_sequence_offer(TK_SEQUENCE_AUDIO, &hit));
    TkSequenceQueueEnds first = tk_sequence_queue_ends();
    hit.audio.locks[last].value = 0;
    hit.audio.count = TK_NATIVE_LOCKS_PER_HIT + 1;
    assert(!tk_sequence_offer(TK_SEQUENCE_AUDIO, &hit));

    /* A later MIDI chord has no Sound. It must neither overwrite the queued
     * snapshot nor inherit the accepted audio locks when its turn arrives. */
    hit.audio = (TkSequenceAudio){0};
    hit.count = 4;
    for (uint8_t i = 0; i < hit.count; ++i)
        hit.notes[i] = (TkSequenceNote){64 + i, 80 + i, 127};
    assert(tk_sequence_offer(TK_SEQUENCE_MIDI, &hit));
    count = 0;
    tk_sequence_drain_through(id, true, 0, lengths, first);
    const TkSequenceAudio *audio = tk_sequence_audio(0);
    assert(audio && audio->sound == 7 && audio->pool_sound == 9 && audio->flags == 123);
    assert(audio->count == TK_NATIVE_LOCKS_PER_HIT && audio->locks[last].value == 100 + last);
    assert(count == 1 && events[0].pitch == 60);
    tk_sequence_drain(id, true, 0, lengths);
    assert(!tk_sequence_audio(0) && count == 6 && !events[1].on);
    assert(events[5].on && events[5].pitch == 67 && events[5].velocity == 83);
    tk_sequence_reset();

    /* Stock takes the second trig before the service has seen the first.
     * Both native sources must keep the ordered end marker through wrap. */
    for (uint8_t source = 0; source < TK_SEQUENCE_SOURCES; ++source) {
        tk_sequence_drain(id, true, 0, lengths);
        count = 0;
        hit.count = 0;
        for (unsigned i = 0; i < 31; ++i)
            assert(tk_sequence_offer(source, &hit));
        assert(!tk_sequence_offer(source, &hit));
        tk_sequence_drain(id, true, 0, lengths);
        hit.count = 1;
        assert(tk_sequence_offer(source, &hit));
        hit.count = 0;
        assert(tk_sequence_offer(source, &hit));
        tk_sequence_drain(id, true, 0, lengths);
        assert(count == 2 && events[0].on && !events[1].on && events[0].token == events[1].token);
        tk_sequence_reset();
    }
}

static void arm_while_stopped(void)
{
    const uint32_t lengths[128] = {0};
    const uintptr_t selected = 0x41800000;
    TkSequenceHit first = {
        .pattern = selected, .track = 0, .step = 0, .count = 1, .notes = {{71, 95, 127}}};
    const unsigned before = count;
    tk_sequence_drain(selected, false, 0, lengths);
    assert(tk_sequence_wants_seed(selected, 0, 0));
    assert(!tk_sequence_wants_seed(selected, 0, 5)); /* Step lock still applies. */
    assert(!tk_sequence_wants_seed(selected + 1, 0, 0));

    /* The timer starts after this poll snapshots its stopped queue. It must
     * not discard the new native hit when its STOP drain runs afterward. */
    TkSequenceQueueEnds stopped = tk_sequence_queue_ends();
    assert(tk_sequence_offer(TK_SEQUENCE_AUDIO, &first));
    assert(count == before);
    tk_sequence_drain_through(selected, false, 0, lengths, stopped);
    assert(count == before);
    tk_sequence_drain(selected, true, 0, lengths);
    assert(count == before + 1 && events[before].on && events[before].pitch == 71);

    first.notes[0].pitch = 75;
    assert(tk_sequence_offer(TK_SEQUENCE_AUDIO, &first));
    tk_sequence_drain(selected, false, 0, lengths);
    assert(count == before + 2 && !events[before + 1].on && events[before + 1].pitch == 71);
    assert(tk_sequence_wants_seed(selected, 0, 0)); /* STOP also rearms PLAY. */
    tk_sequence_drain(selected, true, 0, lengths);
    assert(count == before + 2); /* The outgoing hit cannot start at the next PLAY. */
    tk_sequence_reset();
}

static void prepared_destination(void)
{
    const uint32_t lengths[128] = {0};
    const uintptr_t outgoing = 0x41800000, incoming = 0x4181db8c;
    static TkPattern destination;
    tk_pattern_init(&destination);
    destination.tracks[0].params.poly = true;
    const TkSeed recorded = {.count = 1, .notes = {{75, 94, 0, 0}}};
    assert(tk_pattern_set_seed(&destination, 0, 3, &recorded));

    TkSequenceHit a = {
        .pattern = outgoing, .track = 0, .step = 15, .count = 1, .notes = {{60, 90, 127}}};
    TkSequenceHit b = {
        .pattern = incoming, .track = 0, .step = 3, .count = 1, .notes = {{64, 91, 127}}};
    TkSequenceTarget target = {.address = incoming, .pattern = &destination, .blocked_tracks = 1};
    tk_service_play_address((uint32_t)outgoing, &bank_a);
    tk_sequence_drain(outgoing, true, 0, lengths);
    tk_sequence_prepare(&target, 1);
    assert(!tk_sequence_wants_seed(incoming, 0, 3));
    target.blocked_tracks = 0;
    tk_sequence_prepare(&target, 1);
    assert(tk_sequence_wants_seed(outgoing, 0, 15));
    assert(tk_sequence_wants_seed(incoming, 0, 3));

    /* A queued pattern can change while its address and blocked mask stay put. */
    destination.tracks[0].params.poly = false;
    ++policy_edit;
    tk_sequence_prepare(&target, 1);
    assert(!tk_sequence_wants_seed(incoming, 0, 3));
    destination.tracks[0].params.poly = true;
    ++policy_edit;
    tk_sequence_prepare(&target, 1);
    assert(tk_sequence_wants_seed(incoming, 0, 3));

    const unsigned before = count;
    assert(tk_sequence_offer(TK_SEQUENCE_AUDIO, &a));
    tk_sequence_drain(outgoing, true, 0, lengths);
    assert(count == before + 1 && events[before].on && events[before].pitch == 60);
    /* Native negative microtiming can put the destination note before the
     * master boundary. Its own recorded notes must already be effective. */
    assert(tk_sequence_offer(TK_SEQUENCE_AUDIO, &b));
    tk_sequence_drain(outgoing, true, 0, lengths);
    assert(count == before + 3 && !events[before + 1].on);
    assert(events[before + 2].on && events[before + 2].pitch == 75);
    assert(tk_sequence_offer(TK_SEQUENCE_AUDIO, &a));
    tk_service_play_address((uint32_t)incoming, &destination);
    tk_sequence_drain(incoming, true, 0, lengths);
    assert(count == before + 3); /* Neither a new note nor a cut at the boundary. */

    tk_sequence_reset();
    tk_service_play_address((uint32_t)outgoing, &bank_a);
    tk_sequence_drain(outgoing, true, 0, lengths);
    tk_sequence_prepare(&target, 1);
    const unsigned before_direct = count;
    assert(tk_sequence_offer(TK_SEQUENCE_MIDI, &a));
    assert(tk_sequence_offer(TK_SEQUENCE_MIDI, &b));
    tk_service_play_address((uint32_t)incoming, &destination);
    tk_sequence_drain(incoming, true, 0, lengths);
    assert(count == before_direct + 1 && events[before_direct].pitch == 75);
    tk_sequence_reset();
    tk_service_play_address((uint32_t)outgoing, &bank_a);
    destination.tracks[0].params.poly = 0;
    destination.tracks[0].params.arp = 1;
    ++policy_edit;
    destination.tracks[0].params.reset = TK_RESET_PATTERN;
    const TkSeed chord = {.count = 2, .notes = {{75, 94, 0, 0}, {79, 90, 0, 0}}};
    assert(tk_pattern_set_seed(&destination, 0, 3, &chord));
    tk_sequence_drain(outgoing, true, 0, lengths);
    tk_sequence_prepare(&target, 1);
    const unsigned before_arp = count;
    assert(tk_sequence_offer(TK_SEQUENCE_AUDIO, &b));
    tk_sequence_drain(outgoing, true, 0, lengths);
    assert(count == before_arp + 1 && events[before_arp].pitch == 75);
    tk_service_play_address((uint32_t)incoming, &destination);
    tk_service_boundary();
    tk_service_tick(125000, 14400);
    assert(count == before_arp + 3 && events[before_arp + 2].on &&
           events[before_arp + 2].pitch == 79);
    tk_sequence_reset();
    tk_service_play_pattern(NULL);
}

static void recorded_notes(void)
{
    const uint32_t id = 0x41800000;
    const uint32_t note_table = id + 0x6a50u;
    tk_capture_poll(id, 14400);
    blocks = 100;
    tk_capture_panel_press(0, 0, 128, 90, 1, 0);
    tk_capture_note_commit(note_table, 0, 13, 67, 91);
    blocks = 160;
    assert(tk_capture_input_at(0, TK_USB, 2, 30, 60, 75, true, blocks));
    tk_capture_note_commit(note_table, 0, 13, 60, 75);
    tk_capture_poll(id, 14400);
    const TkSeed *seed = tk_pattern_seed(&bank_a, 0, 13);
    assert(seed && seed->count == 2 && seed->notes[0].pitch == 67 && seed->notes[1].pitch == 60);
    assert(seed->notes[0].velocity == 91 && seed->notes[1].velocity == 75);
    assert(seed->notes[0].delay_us == 0 && seed->notes[1].delay_us == 0);
    blocks = 175;
    tk_capture_panel_release(0);
    assert(tk_capture_input_at(0, TK_USB, 2, 30, 60, 0, true, 250));
    assert(seed->notes[0].gate_ticks == 2160000u && seed->notes[1].gate_ticks == 4320000u);
    const TkSeed stock = {.count = 1, .notes = {{60, 100, 0, 0}}};
    count = 0;
    assert(tk_service_seed_for(&bank_a, 0, 13, &stock, false));
    assert(count == 2 && events[0].on && events[1].on);
    assert(events[0].pitch == 67 && events[0].velocity == 91);
    assert(events[1].pitch == 60 && events[1].velocity == 75);
    tk_service_end_seed(0);
    TkParams settings;
    uint16_t locks;
    assert(tk_trig_write(0, TK_CTL_CHORD, TK_CHORD_MIN));
    assert(tk_trig_lock_display(0, 13, &settings, &locks));
    assert(settings.chord == TK_CHORD_PLAY);

    blocks = 300;
    assert(tk_capture_input(0, TK_DIN, 1, 18, 63, 89, false));
    tk_capture_note_commit(note_table, 0, 14, 63, 89);
    blocks = 350;
    assert(tk_capture_input(0, TK_DIN, 1, 19, 66, 90, false));
    tk_capture_note_commit(note_table, 0, 15, 66, 90);
    tk_capture_poll(id, 14400);
    assert(tk_pattern_seed(&bank_a, 0, 14)->notes[0].pitch == 63);
    assert(tk_pattern_seed(&bank_a, 0, 15)->notes[0].pitch == 66);
    assert(tk_trig_write(0, TK_CTL_CHORD, TK_CHORD_MAJ));
    tk_capture_shape_changed(0);
    assert(tk_trig_lock_display(0, 14, &settings, &locks));
    assert(settings.chord == TK_CHORD_MAJ);

    blocks = 400;
    assert(tk_capture_input(0, TK_DIN, 1, 20, 69, 93, false));
    tk_capture_note_commit(note_table, 0, 16, 69, 93);
    tk_service_edit_pattern(&bank_b);
    tk_capture_poll(id + 1u, 14400);
    assert(!tk_pattern_seed(&bank_a, 0, 16) && !tk_pattern_seed(&bank_b, 0, 16));

    assert(tk_trig_write(0, TK_CTL_POLY, true));
    for (uint8_t i = 0; i < TK_NOTES; ++i) {
        ++blocks;
        assert(tk_capture_input(0, TK_DIN, 1, i, 60 + i, 70 + i, false));
        tk_capture_note_commit(note_table + 1u, 0, 17, 60 + i, 70 + i);
    }
    tk_capture_poll(id + 1u, 14400);
    seed = tk_pattern_seed(&bank_b, 0, 17);
    assert(seed && seed->count == TK_NOTES && seed->notes[15].pitch == 75);
    uint32_t drops = tk_capture_dropped;
    assert(!tk_capture_input(0, TK_DIN, 1, 16, 76, 90, false));
    assert(tk_capture_dropped == drops + 1);
    assert(seed->count == TK_NOTES && seed->notes[15].velocity == 85);

    /* A full step is not a full gesture. Keep a drone and start a new step. */
    for (uint8_t i = 1; i < TK_NOTES; ++i)
        assert(tk_capture_input(0, TK_DIN, 1, i, 60 + i, 0, false));
    blocks += 150;
    /* An actual seventeenth attack on that same step still cannot fit. */
    assert(tk_capture_input(0, TK_DIN, 1, 17, 77, 90, false));
    assert(tk_capture_dropped == drops + 1);
    tk_capture_note_commit(note_table + 1u, 0, 17, 77, 90);
    tk_capture_poll(id + 1u, 14400);
    assert(tk_capture_input(0, TK_DIN, 1, 17, 77, 0, false));
    assert(tk_capture_dropped == drops + 2);
    /* The rejected attack must not consume a later commit of the same pitch. */
    assert(tk_capture_input(0, TK_DIN, 1, 17, 77, 80, false));
    tk_capture_note_commit(note_table + 1u, 0, 18, 77, 80);
    tk_capture_poll(id + 1u, 14400);
    assert(tk_capture_input(0, TK_DIN, 1, 17, 77, 0, false));
    assert(tk_capture_input(0, TK_DIN, 1, 0, 60, 0, false));
    assert(tk_capture_dropped == drops + 2);
    assert(tk_pattern_seed(&bank_b, 0, 17)->count == TK_NOTES);
    seed = tk_pattern_seed(&bank_b, 0, 18);
    assert(seed && seed->count == 1 && seed->notes[0].pitch == 77 && seed->notes[0].velocity == 80);
}

static void recorded_long_gesture(void)
{
    const uint32_t id = 0x41830000, table = id + 0x6a50u;
    const uint32_t before = tk_capture_dropped;
    tk_pattern_init(&bank_a);
    tk_service_edit_pattern(&bank_a);
    assert(tk_trig_write(0, TK_CTL_POLY, true));
    tk_capture_poll(id, 14400);
    blocks = 100;
    assert(tk_capture_input(0, TK_USB, 0, 36, 36, 95, false));
    tk_capture_note_commit(table, 0, 0, 36, 95);
    tk_capture_poll(id, 14400);
    /* More attacks than fit in the history. One held note pins its step,
     * including a second pitch which has already been released. */
    for (uint8_t step = 0; step <= 22; ++step) {
        for (uint8_t i = 0; i < 2; ++i) {
            blocks = 100 + step * 180u + i * 15u;
            uint8_t pitch = 60 + step + 4 * i;
            assert(tk_capture_input(0, TK_DIN, 1, pitch, pitch, 90, false));
            /* Delay one native placement until history has compacted. It
             * temporarily shares step 14 with its already released anchor. */
            if (step != 14 || i != 1)
                tk_capture_note_commit(table, 0, step, pitch, 90);
            if (step == 15 && i == 1)
                tk_capture_note_commit(table, 0, 23, 78, 90);
            tk_capture_poll(id, 14400);
            blocks += 10;
            assert(tk_capture_input(0, TK_DIN, 1, pitch, pitch, 0, false));
        }
    }
    assert(tk_capture_input(0, TK_USB, 0, 36, 36, 0, false));
    assert(tk_capture_dropped == before);
    const TkSeed *first = tk_pattern_seed(&bank_a, 0, 0);
    assert(first && first->count == 3 && first->notes[0].pitch == 36);
    assert(first->notes[0].gate_ticks == (blocks - 100u) * 28800u);
    for (uint8_t step = 0; step <= 22; ++step) {
        const TkSeed *seed = tk_pattern_seed(&bank_a, 0, step);
        if (step == 14) {
            assert(seed && seed->count == 1 && seed->notes[0].pitch == 74);
            const TkSeed *late = tk_pattern_seed(&bank_a, 0, 23);
            assert(late && late->count == 1 && late->notes[0].pitch == 78);
            assert(!late->notes[0].delay_us && late->notes[0].gate_ticks == 10u * 28800u);
            continue;
        }
        unsigned offset = step == 0;
        assert(seed && seed->count == offset + 2);
        assert(seed->notes[offset].pitch == 60 + step);
        assert(seed->notes[offset + 1].pitch == 64 + step);
        assert(seed->notes[offset + 1].delay_us == 10000);
        assert(seed->notes[offset + 1].gate_ticks == 25u * 28800u);
    }
}

static void recorded_dense_gesture(void)
{
    const uint32_t id = 0x41850000, table = id + 0x6a50u;
    const uint32_t before = tk_capture_dropped;
    tk_pattern_init(&bank_a);
    tk_service_edit_pattern(&bank_a);
    assert(tk_trig_write(0, TK_CTL_POLY, true));
    tk_capture_poll(id, 14400);
    /* One held note pins the entire first step, the next is also full.
     * The following pitch needs room before the recorder tells us its step. */
    for (uint8_t i = 0; i <= 2 * TK_NOTES; ++i) {
        blocks = 100 + i * 10;
        assert(tk_capture_input(0, TK_USB, 0, i, 40 + i, 80, false));
        tk_capture_note_commit(table, 0, i / TK_NOTES, 40 + i, 80);
        tk_capture_poll(id, 14400);
        ++blocks;
        if (i)
            assert(tk_capture_input(0, TK_USB, 0, i, 40 + i, 0, false));
    }
    assert(tk_capture_input(0, TK_USB, 0, 0, 40, 0, false));
    assert(tk_capture_dropped == before);
    assert(tk_pattern_seed(&bank_a, 0, 0)->count == TK_NOTES);
    const TkSeed *second = tk_pattern_seed(&bank_a, 0, 1);
    assert(second && second->count == TK_NOTES && second->notes[15].pitch == 71);
    const TkSeed *third = tk_pattern_seed(&bank_a, 0, 2);
    assert(third && third->count == 1 && third->notes[0].pitch == 72);
}

static void recorded_mixed_timestamps(void)
{
    const uint32_t id = 0x41840000, table = id + 0x6a50u;
    const uint32_t before = tk_capture_dropped;
    tk_pattern_init(&bank_a);
    tk_service_edit_pattern(&bank_a);
    assert(tk_trig_write(0, TK_CTL_POLY, true));
    tk_capture_poll(id, 14400);
    /* MIDI arrival is timestamped before dispatch. Both inputs can therefore
     * arrive out of timestamp order, even across the block counter wrap. */
    uint32_t start = UINT32_MAX - 10;
    blocks = start;
    tk_capture_panel_press(0, 0, 60, 96, 0, 0);
    tk_capture_note_commit(table, 0, 1, 60, 96);
    tk_capture_poll(id, 14400);
    assert(tk_capture_input_at(0, TK_USB, 0, 64, 64, 92, false, start - 5));
    assert(tk_capture_input_at(0, TK_USB, 0, 64, 64, 0, false, start - 2));
    blocks += 15;
    tk_capture_panel_press(1, 0, 67, 100, 0, 0);
    assert(tk_capture_input_at(0, TK_DIN, 0, 69, 69, 90, false, start + 10));
    assert(tk_capture_input_at(0, TK_DIN, 0, 69, 69, 0, false, start + 30));
    blocks += 20;
    tk_capture_panel_release(1);
    tk_capture_panel_release(0);
    const TkSeed *seed = tk_pattern_seed(&bank_a, 0, 1);
    assert(seed && seed->count == 4 && seed->notes[1].delay_us == 0);
    assert(seed->notes[1].gate_ticks == 3u * 28800u);
    assert(seed->notes[2].delay_us == 10000 && seed->notes[3].delay_us == 10000);
    assert(seed->notes[3].gate_ticks == 35u * 28800u);
    assert(tk_capture_dropped == before);
}

static void recorded_held_chord(void)
{
    const uint32_t id = 0x41810000;
    const uint32_t note_table = id + 0x6a50u;
    const uint32_t lengths[128] = {0};
    tk_pattern_init(&bank_a);
    tk_service_edit_pattern(&bank_a);
    assert(tk_trig_write(0, TK_CTL_POLY, true));
    tk_capture_poll(id, 14400);

    blocks = 1000;
    assert(tk_capture_input(0, TK_USB, 1, 60, 60, 100, false));
    tk_capture_note_commit(note_table, 0, 6, 60, 100);
    tk_capture_poll(id, 14400);
    blocks = 1015;
    assert(tk_capture_input(0, TK_USB, 1, 64, 64, 85, false));
    blocks = 1030;
    assert(tk_capture_input(0, TK_USB, 1, 67, 67, 90, false));
    /* The stock audio trig retains only the root of the held chord. */
    tk_capture_note_commit(note_table, 0, 6, 60, 100);
    tk_capture_poll(id, 14400);
    const TkSeed *chord = tk_pattern_seed(&bank_a, 0, 6);
    assert(chord && chord->count == 3);
    assert(chord->notes[1].pitch == 64 && chord->notes[1].velocity == 85 &&
           chord->notes[1].delay_us == 10000);
    assert(chord->notes[2].pitch == 67 && chord->notes[2].delay_us == 20000);

    blocks = 1100;
    assert(tk_capture_input(0, TK_USB, 1, 60, 60, 0, false));
    assert(tk_capture_input(0, TK_USB, 1, 64, 64, 0, false));
    assert(tk_capture_input(0, TK_USB, 1, 67, 67, 0, false));
    assert(chord->notes[1].gate_ticks == 2880000u);

    count = 0;
    tk_sequence_drain(id, false, 0, lengths);
    const TkSequenceHit root = {
        .pattern = id, .track = 0, .step = 6, .count = 1, .notes = {{60, 100, 127}}};
    assert(tk_sequence_offer(TK_SEQUENCE_AUDIO, &root));
    tk_sequence_drain(id, true, 0, lengths);
    assert(count == 1 && events[0].on && events[0].pitch == 60);
    tk_service_tick(10000, 14400);
    assert(count == 2 && events[1].on && events[1].pitch == 64 && events[1].velocity == 85);
    tk_service_tick(10000, 14400);
    assert(count == 3 && events[2].on && events[2].pitch == 67 && events[2].velocity == 90);
    tk_sequence_reset();

    /* A later native placement takes precedence over the inferred one. */
    tk_capture_note_commit(note_table, 0, 7, 67, 90);
    tk_capture_poll(id, 14400);
    assert(chord->count == 2);
    const TkSeed *next = tk_pattern_seed(&bank_a, 0, 7);
    assert(next && next->count == 1 && next->notes[0].pitch == 67);

    /* As stored, the remaining two notes are 10 ms apart. They are a
     * single attack on playback, while the longer roll above is preserved. */
    count = 0;
    const TkSeed stock = {.count = 1, .notes = {{60, 100, 0, 0}}};
    assert(tk_service_seed_for(&bank_a, 0, 6, &stock, false));
    assert(count == 2 && events[0].on && events[1].on);
    assert(events[0].pitch == 60 && events[1].pitch == 64 && events[1].velocity == 85);
    assert(chord->notes[1].delay_us == 10000);
    tk_service_end_seed(0);
}

static void full_recording_pool(void)
{
    tk_pattern_init(&bank_b);
    tk_service_edit_pattern(&bank_b);
    TkSeed note = {.count = 1, .notes = {{.pitch = 64, .velocity = 100}}};
    TkRecordedShape shape = {.chord = TK_CHORD_MAJ, .voicing = TK_VOICE_OPEN};
    for (uint8_t step = 0; step < TK_RECORDED_STEPS; ++step)
        assert(tk_service_store_edit_seed(0, step, &note, &shape));

    const uint8_t spare = TK_RECORDED_STEPS;
    assert(tk_trig_lock_write(0, spare, TK_CTL_RATE, 14, false));
    assert(!tk_service_store_edit_seed(0, spare, &note, &shape));
    TkParams params;
    uint16_t locks;
    assert(tk_trig_lock_display(0, spare, &params, &locks));
    assert(locks == (1u << TK_CTL_RATE) && params.rate == 14);
    assert(!tk_pattern_seed(&bank_b, 0, spare));

    const TkSeed *saved = tk_pattern_seed(&bank_b, 0, 0);
    assert(saved && saved->count == 1 && saved->notes[0].pitch == 64);
    note.count = TK_NOTES + 1;
    shape.chord = TK_CHORD_MIN;
    assert(!tk_service_store_edit_seed(0, 0, &note, &shape));
    assert(tk_trig_lock_display(0, 0, &params, &locks));
    assert(params.chord == TK_CHORD_MAJ);
    assert(saved->count == 1 && saved->notes[0].pitch == 64);

    note.count = 1;
    note.notes[0].pitch = 67;
    assert(tk_service_store_edit_seed(0, 0, &note, &shape));
    assert(saved->notes[0].pitch == 67);
}

static bool pending_helper;

static bool awaiting_helper(uint8_t track)
{
    assert(track == 0);
    return pending_helper;
}

static void short_native_gate(void)
{
    tk_service_stop();
    tk_pattern_init(&bank_b);
    tk_service_edit_pattern(&bank_b);
    bank_b.tracks[0].params.poly = true;
    bank_b.tracks[0].params.chord = TK_CHORD_PLAY;
    const TkTrackBackend backend = {.output = output, .voices = 4, .seed_waiting = awaiting_helper};
    assert(tk_service_set_backend(0, &backend));

    /* A held root with two rolled 11 ms gates at 120 BPM. Their gate time
     * must survive the 16 ms witness when the backend is borrowing helpers. */
    const TkSeed chord = {
        .count = 3,
        .notes = {{60, 100, 0, 8640000}, {64, 100, 14000, 1080000}, {67, 100, 14000, 1080000}},
    };
    count = 0;
    assert(tk_service_seed(0, 3, &chord));
    tk_service_tick(14000, 14400);
    assert(count == 3 && events[1].pitch == 64 && events[2].pitch == 67);
    pending_helper = true;
    tk_service_tick(16000, 14400);
    assert(count == 3);
    pending_helper = false;
    tk_service_tick(11000, 14400);
    assert(count == 5 && !events[3].on && !events[4].on);
    pending_helper = true;
    tk_service_stop();
    assert(count == 6 && !events[5].on && events[5].pitch == 60);
    tk_service_tick(50000, 14400);
    assert(count == 6);

    /* ARP follows transport time even if the backend reports a wait. */
    bank_b.tracks[0].params.arp = true;
    assert(tk_service_seed(0, 3, &chord));
    unsigned on = count;
    tk_service_tick(70000, 14400);
    assert(count > on && !events[on].on);
    tk_service_stop();
    pending_helper = false;
}

static void edit_arp_gate(void)
{
    const TkTrackBackend backend = {.output = output, .voices = 4};
    const TkSeed seed = {
        .count = 1, .length_ticks = TK_TICKS_PER_QUARTER, .notes = {{60, 100, 0, 0}}};
    for (unsigned mode = 0; mode < 3; ++mode) {
        bool sequence = mode != 0;
        bool locked = mode == 2;
        tk_service_stop();
        tk_pattern_init(&bank_b);
        tk_service_edit_pattern(&bank_b);
        assert(tk_service_set_backend(0, &backend));
        assert(tk_trig_write(0, TK_CTL_ARP, 1));
        if (locked)
            assert(tk_trig_lock_write(0, 3, TK_CTL_GATE, 50, false));

        count = 0;
        if (sequence) {
            tk_service_play_pattern(&bank_b);
            assert(tk_service_seed(0, 3, &seed));
        } else {
            assert(tk_service_press(0, TK_PANEL, 0, 60, 60, 100));
            tk_service_tick(0, 14400);
        }
        assert(count == 1 && events[0].on && events[0].lane == TK_ARP);

        /* 1/16 at 120 BPM: the first gate keeps its 50% release, and the next
         * onset stays on the grid with the new gate unless the seed locks it. */
        tk_service_tick(20000, 14400);
        assert(tk_trig_write(0, TK_CTL_GATE, 80));
        tk_service_tick(42499, 14400);
        assert(count == 1);
        tk_service_tick(1, 14400);
        assert(count == 2 && !events[1].on);
        tk_service_tick(62499, 14400);
        assert(count == 2);
        tk_service_tick(1, 14400);
        assert(count == 3 && events[2].on && events[2].lane == TK_ARP);
        tk_service_tick(locked ? 62499 : 99999, 14400);
        assert(count == 3);
        tk_service_tick(1, 14400);
        assert(count == 4 && !events[3].on && events[3].token == events[2].token);
        if (!sequence)
            tk_service_release(0, TK_PANEL, 0, 60);
    }
    tk_service_stop();
}

static void native_retrigs(void)
{
    const uint32_t lengths[128] = {[127] = 10800000};
    const uintptr_t pattern = 0x41800000;
    tk_service_stop();
    tk_sequence_reset();
    tk_pattern_init(&bank_b);
    tk_service_edit_pattern(&bank_b);
    bank_b.tracks[0].params.poly = true;
    bank_b.tracks[0].params.chord = TK_CHORD_PLAY;
    const TkTrackBackend backend = {.output = output, .voices = 4};
    assert(tk_service_set_backend(0, &backend));
    tk_sequence_drain(pattern, true, 0, lengths);
    TkSequenceHit hit = {.pattern = pattern,
                         .step = 1,
                         .count = 3,
                         .notes = {{60, 120, 127}, {64, 10, 127}, {67, 80, 127}},
                         .audio = {.sound = 7, .count = 1, .locks = {{5, 12}}}};
    TkSequenceHit repeat = hit;
    repeat.retrig = TK_RETRIG_SEQUENCE;
    repeat.audio.sound = 0; /* Repeats retain the accepted Sound/lock snapshot. */
    repeat.velocity_delta = -32;
    count = 0;
    assert(tk_sequence_offer(TK_SEQUENCE_AUDIO, &repeat));
    tk_sequence_drain(pattern, true, 0, lengths);
    assert(!count); /* No accepted seed. */
    assert(tk_sequence_offer(TK_SEQUENCE_AUDIO, &hit));
    assert(tk_sequence_offer(TK_SEQUENCE_AUDIO, &repeat));
    tk_sequence_drain(pattern, true, 0, lengths);
    assert(count == 9);
    for (unsigned i = 0; i < 3; ++i) {
        assert(events[i].on && !events[i + 3].on && events[i + 6].on);
        assert(events[i].pitch == events[i + 6].pitch);
        assert(events[i].token != events[i + 6].token);
    }
    assert(events[6].velocity == 88 && events[7].velocity == 1 && events[8].velocity == 48);
    assert(tk_sequence_audio(0) && tk_sequence_audio(0)->sound == 7 &&
           tk_sequence_audio(0)->locks[0].value == 12);

    /* Resolved ARP owns the repeats of this seed. */
    bank_b.tracks[0].params.arp = true;
    assert(tk_sequence_offer(TK_SEQUENCE_AUDIO, &hit));
    tk_sequence_drain(pattern, true, 0, lengths);
    unsigned before = count;
    assert(tk_sequence_offer(TK_SEQUENCE_AUDIO, &repeat));
    tk_sequence_drain(pattern, true, 0, lengths);
    assert(count == before);

    tk_sequence_drain(pattern, false, 0, lengths);
    count = 0;
    tk_service_manual_retrig(0, true);
    TkSequenceHit manual = {.count = 1,
                            .retrig = TK_RETRIG_MANUAL,
                            .retrig_id = tk_service_manual_retrig_id(0),
                            .notes = {{71, 100, 0}}};
    assert(tk_sequence_offer(TK_SEQUENCE_AUDIO, &manual));
    tk_sequence_drain(pattern, false, 0, lengths);
    assert(count == 1 && events[0].on && events[0].manual_retrig && events[0].lanes == 1);
    assert(tk_sequence_offer(TK_SEQUENCE_AUDIO, &manual));
    tk_sequence_drain(pattern, false, 0, lengths);
    assert(count == 3 && !events[1].on && events[2].on && events[2].token != events[0].token);
    tk_service_manual_retrig(0, false);
    assert(count == 4 && !events[3].on && events[3].token == events[2].token);
    tk_service_manual_retrig(0, true);
    assert(tk_sequence_offer(TK_SEQUENCE_AUDIO, &manual));
    tk_sequence_drain(pattern, false, 0, lengths);
    assert(count == 4); /* An earlier gesture's delayed pulse cannot restart this one. */
    tk_service_manual_retrig(0, false);
}

static void live_retrig_queue(void)
{
    const uintptr_t pattern = 0x41800000;
    const uint32_t lengths[128] = {0};
    tk_service_stop();
    tk_pattern_init(&bank_b);
    bank_b.tracks[0].params.poly = true;
    tk_service_edit_pattern(&bank_b);
    const TkTrackBackend backend = {.output = output, .voices = 4, .live_native = true};
    assert(tk_service_set_backend(0, &backend));
    count = native_notes = native_releases = 0;
    assert(tk_service_play_press(0, TK_PANEL, 0, 1, 60, 100, TK_RETRIG_TRACK_DEFAULT));
    assert(native_notes == 1 && native_rate == 12 && count == 1);
    TkSequenceHit repeat = {
        .count = 1, .retrig = TK_RETRIG_LIVE, .retrig_id = native_ticket, .notes = {{60, 100, 0}}};
    assert(!tk_sequence_offer(TK_SEQUENCE_MIDI, &repeat));
    assert(tk_sequence_offer(TK_SEQUENCE_AUDIO, &repeat));
    tk_sequence_drain(pattern, false, 0, lengths);
    assert(count == 3 && !events[1].on && events[2].on && events[2].pitch == 60);
    assert(events[2].glide_ticket == events[0].glide_ticket);
    /* Queued pulses cannot restart a released key, or a newer same-pitch press. */
    assert(tk_sequence_offer(TK_SEQUENCE_AUDIO, &repeat));
    tk_service_release(0, TK_PANEL, 0, 1);
    assert(native_releases == 1 && count == 4);
    assert(tk_service_play_press(0, TK_USB, 0, 60, 60, 110, 0));
    assert(native_notes == 2 && native_rate == 0 && native_ticket != repeat.retrig_id);
    tk_sequence_drain(pattern, false, 0, lengths);
    assert(count == 5);
    tk_service_release(0, TK_USB, 0, 60);
    assert(native_releases == 2 && count == 6);
}

/* Two linked trigs of one held chord, the second a change of its third. The poll that delivers the second trig's hit
 * runs a frame late, past the first trig's LEN and hold. */
static void linked_trig_late_poll(void)
{
    const uint32_t id = 0x41820000;
    uint32_t lengths[128] = {0};
    lengths[8] = TK_TICKS_PER_QUARTER / 4u; /* Half ticks: a LEN of two steps, 250 ms at 120 BPM. */
    const uint64_t held = TK_TICKS_PER_QUARTER / 2u;
    tk_pattern_init(&bank_a);
    tk_service_edit_pattern(&bank_a);
    assert(tk_trig_write(0, TK_CTL_POLY, true));
    TkStepAttachment first = {
        .locks = {.mask = TK_RECIPE_OVERRIDE,
                  .user = {.count = 3, .notes = {{0, 100}, {3, 100}, {7, 100}}}},
        .seed = {.count = 1,
                 .next_step = 7,
                 .notes = {{.pitch = 62, .velocity = 100, .gate_ticks = held}}}};
    TkStepAttachment second = {
        .locks = {.mask = TK_RECIPE_OVERRIDE,
                  .user = {.count = 3, .notes = {{0, 100}, {4, 100}, {7, 100}}}},
        .seed = {.count = 1,
                 .previous_step = 5,
                 .notes = {{.pitch = 62, .velocity = 100, .gate_ticks = held}}}};
    assert(tk_set_lock(&first.locks, TK_CTL_CHORD, TK_CHORD_USER));
    assert(tk_set_lock(&second.locks, TK_CTL_CHORD, TK_CHORD_USER));
    assert(tk_pattern_set_attachment(&bank_a, 0, 4, &first));
    assert(tk_pattern_set_attachment(&bank_a, 0, 6, &second));
    ++policy_edit;

    for (unsigned queued = 0; queued < 2; ++queued) {
        count = 0;
        tk_sequence_drain(id, false, 0, lengths);
        TkSequenceHit hit = {
            .pattern = id, .track = 0, .step = 4, .count = 1, .notes = {{62, 100, 8}}};
        assert(tk_sequence_offer(TK_SEQUENCE_AUDIO, &hit));
        tk_sequence_drain(id, true, 0, lengths);
        assert(count == 3 && events[0].pitch == 62 && events[1].pitch == 65 &&
               events[2].pitch == 69);
        hit.step = 6;
        if (queued)
            assert(tk_sequence_offer(TK_SEQUENCE_AUDIO, &hit));
        tk_sequence_due();
        tk_service_tick(290000, 14400);
        if (queued) {
            /* The seed waited for the queued hit: only the third changes. */
            assert(count == 3);
            tk_sequence_drain(id, true, 0, lengths);
            assert(count == 5 && !events[3].on && events[3].pitch == 65);
            assert(events[4].on && events[4].pitch == 66);
        } else {
            /* No hit: the trig after it is muted or gone, and the chord ends with its hold. */
            assert(count == 6 && !events[3].on && !events[4].on && !events[5].on);
        }
        tk_sequence_reset();
    }
}

int main(void)
{
    assert(tk_service_init());
    assert(tk_sequence_init());
    tk_pattern_init(&bank_a);
    tk_pattern_init(&bank_b);
    tk_service_edit_pattern(&bank_a);
    TkTrackBackend backend = {.output = output, .voices = 4};
    assert(tk_service_set_backend(0, &backend));
    native_due();
    queue_payloads();
    arm_while_stopped();
    prepared_destination();
    recorded_notes();
    recorded_long_gesture();
    recorded_dense_gesture();
    recorded_mixed_timestamps();
    recorded_held_chord();
    linked_trig_late_poll();
    full_recording_pool();
    short_native_gate();
    edit_arp_gate();
    native_retrigs();
    live_retrig_queue();
    return 0;
}
