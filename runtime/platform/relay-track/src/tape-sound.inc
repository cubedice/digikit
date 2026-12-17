// Stock Sound records carry the settings and the source +Drive folder/number.
// The asynchronous file job must finish before a new reference is published.
enum { RELAY_FINE_RATE_AT = 22, RELAY_TONE_AT = 24, RELAY_TRIGGER_AT = 25, RELAY_GAIN_DB_AT = 26,
       RELAY_CRC_AT = SR_LEGACY_BYTES - 2 };
_Static_assert(RELAY_GAIN_DB_AT < RELAY_CRC_AT, "gain belongs inside the checked Sound payload");
struct TapeRecord {
    unsigned source, take, grid, input, gain, feedback, mix, spacing, hits, sensitivity, loop_q16;
    unsigned tone, throw_mode, gain_db_code;
    int rate;
    unsigned write_offset, play_offset;
    uint16_t cue[2];
};
struct TapeBinding {
    u32 sound, sequence, generation;
    unsigned folder, take, grid, pending, discard, has_record;
    u8 record[SR_LEGACY_BYTES];
    struct TapeRecord incoming;
};
static struct TapeBinding binding[16];
static unsigned save_requests, file_track = 16, file_generation, loading_tape;
static u32 save_sound, save_sequence;

static unsigned record_check(const u8 *p)
{
    unsigned crc = 0xffff;
    for (unsigned i = 0; i < RELAY_CRC_AT; ++i) {
        crc ^= (unsigned)p[i] << 8;
        for (unsigned j = 0; j < 8; ++j)
            crc = ((crc << 1) ^ (crc & 0x8000 ? 0x1021 : 0)) & 65535;
    }
    return crc;
}
static void put16(u8 *p, unsigned n)
{
    p[0] = n >> 8;
    p[1] = n;
}
static unsigned get16(const u8 *p)
{
    return (unsigned)p[0] << 8 | p[1];
}
static int decode_tape(const u8 *p, struct TapeRecord *v)
{
    if (p[0] != 0xd1 || p[1] != 'R' || p[2] != 'L' || p[3] != 'Y' ||
        get16(p + RELAY_CRC_AT) != record_check(p))
        return 0;
    v->hits = p[18];
    v->sensitivity = p[19];
    v->loop_q16 = get16(p + 20);
    v->source = p[4];
    v->take = get16(p + 5);
    v->grid = get16(p + 7);
    v->input = p[9];
    v->gain = p[10];
    v->feedback = p[11];
    v->mix = p[12];
    unsigned fine_rate = get16(p + RELAY_FINE_RATE_AT);
    v->rate = fine_rate ? (int)fine_rate - RATE_LIMIT - 1 : ((int)get16(p + 13) - 200) * 10;
    v->tone = 100u - p[RELAY_TONE_AT];
    v->throw_mode = p[RELAY_TRIGGER_AT];
    v->gain_db_code = p[RELAY_GAIN_DB_AT];
    v->spacing = p[15] ? 65536 : get16(p + 16);
    // Zero is the blank-tape cue sentinel, including older Sounds whose
    // reserved bytes are all zero. Recorded frames are stored one-based.
    v->cue[0] = get16(p + 27);
    v->cue[1] = get16(p + 29);
    v->write_offset = ((p[31] << 16) | get16(p + 32)) - 1u;
    v->play_offset = ((p[34] << 16) | get16(p + 35)) - 1u;
    return v->source < 16 && v->take <= 9999 && v->grid <= 1024 && v->input <= RT_INPUT_MAIN && v->hits <= 1 &&
           v->sensitivity <= 8 && v->gain <= 100 && v->gain_db_code <= RT_GAIN_DB_STEPS &&
           v->feedback <= 100 && v->mix <= 100 &&
           v->rate >= -RATE_LIMIT && v->rate <= RATE_LIMIT && v->tone <= 100 && v->throw_mode <= 1;
}
static void encode_tape(u8 *bytes, const struct Settings *s, unsigned folder, unsigned take,
                        unsigned grid)
{
    for (unsigned i = 0; i < SR_LEGACY_BYTES; ++i)
        ((volatile u8 *)bytes)[i] = 0;
    bytes[0] = 0xd1;
    bytes[1] = 'R';
    bytes[2] = 'L';
    bytes[3] = 'Y';
    bytes[4] = folder;
    put16(bytes + 5, take);
    put16(bytes + 7, grid);
    bytes[9] = s->input;
    bytes[10] = s->gain;
    bytes[11] = s->feedback;
    bytes[12] = s->mix;
    put16(bytes + 13, (unsigned)(s->rate / 10 + RATE_LIMIT / 10));
    bytes[15] = s->spacing == 65536;
    put16(bytes + 16, s->spacing);
    bytes[18] = s->hits;
    bytes[19] = s->sensitivity;
    put16(bytes + 20, s->loop_q16);
    put16(bytes + RELAY_FINE_RATE_AT, (unsigned)(s->rate + RATE_LIMIT + 1));
    bytes[RELAY_TONE_AT] = 100 - s->tone;
    bytes[RELAY_TRIGGER_AT] = s->throw_mode;
    bytes[RELAY_GAIN_DB_AT] = s->gain_db_code;
    put16(bytes + 27, s->cue[0]);
    put16(bytes + 29, s->cue[1]);
    // All 8,372,224 tape frames fit in 24 bits. UINT32_MAX + 1 wraps to
    // zero for a cue that has not yet been resolved against the tape.
    unsigned writer = take ? s->write_offset + 1u : 0;
    unsigned reader = take ? s->play_offset + 1u : 0;
    bytes[31] = writer >> 16;
    put16(bytes + 32, writer);
    bytes[34] = reader >> 16;
    put16(bytes + 35, reader);
    put16(bytes + RELAY_CRC_AT, record_check(bytes));
}
#include "work-copy.inc"
static int store_sound(unsigned t, unsigned folder, unsigned take, unsigned grid)
{
    struct TapeBinding *b = binding + t;
    SaStore *store = ip_sa_store();
    if (!store || !b->sound || b->pending)
        return 0;
    u8 bytes[SR_LEGACY_BYTES];
    encode_tape(bytes, settings + t, folder, take, grid);
    u32 sr = dkrt_irq_mask();
    u32 sequence = 0;
    if (ip_current_machine_sound(t, relay_type) == b->sound &&
        sa_seq(store, b->sound) == b->sequence)
        sequence = rtm_sa_put_legacy(store, b->sound, bytes);
    if (sequence) {
        // A knob turn edits the same binding. External stock copies and loads
        // go through tape_sound_tick and don't advance the file's save token.
        if (!loading_tape && file_track == t && save_sound == b->sound &&
            save_sequence == b->sequence)
            save_sequence = sequence;
        b->sequence = sequence;
        b->folder = folder;
        b->take = take;
        b->grid = grid;
        b->has_record = 1;
        for (unsigned i = 0; i < SR_LEGACY_BYTES; ++i)
            b->record[i] = bytes[i];
    }
    dkrt_irq_restore(sr);
    return sequence != 0;
}
static void publish_sound(unsigned t)
{
    const struct TapeBinding *b = binding + t;
    if (store_sound(t, b->folder, b->take, b->grid))
        work_edit(t);
}
static int save_tape(unsigned t, unsigned hits, unsigned sens)
{
    if (file_track < 16 || !relay_file_start(RF_SAVE, t, t, 1, hits, sens))
        return 0;
    file_track = t;
    file_generation = binding[t].generation;
    save_sound = binding[t].sound;
    save_sequence = binding[t].sequence;
    loading_tape = 0;
    return 1;
}
// Called by the synchronous stock serializer. No I/O in its calling context.
int rtm_can_save(u32 sound)
{
    if (!relay_type || !sound || *(const volatile u8 *)(uintptr_t)(sound + 0xa2) != relay_type)
        return 1;
    for (unsigned t = 0; t < 16; ++t) {
        if (!sound || binding[t].sound != sound)
            continue;
        if ((latest[2] & 15) && latest[2] >> 8 == t)
            return 0;
        if (binding[t].pending || file_track == t)
            return 0;
        if (((latest[8] & latest[10]) >> (16 + t)) & 1u) {
            save_requests |= 1u << t;
            return 0;
        }
    }
    return 1;
}
// The binding can be reloaded with identical bytes at the same address. The
// stock association sequence still changes, so an old save cannot claim it.
static int save_current(unsigned t)
{
    const struct TapeBinding *b = binding + t;
    SaStore *store = ip_sa_store();
    if (!store || !save_sound || b->sound != save_sound || b->sequence != save_sequence ||
        b->generation != file_generation)
        return 0;
    u32 sr = dkrt_irq_mask();
    int current = ip_current_machine_sound(t, relay_type) == save_sound &&
                  sa_seq(store, save_sound) == save_sequence;
    dkrt_irq_restore(sr);
    return current;
}
int rtm_accept_saved_tape(unsigned t)
{
    if (t >= 16 || file_track != t || loading_tape || !save_current(t))
        return 0;
    // Save-before-recall preserves the old tape on disk without attaching
    // it to the incoming Sound.
    return binding[t].pending == 3 ||
           store_sound(t, relay_files.source, relay_files.number, relay_files.grid);
}
static int tape_saved(void)
{
    if (file_track >= 16 || loading_tape)
        return 0;
    unsigned t = file_track;
    int saved = relay_files.saved_revision && save_current(t);
    file_track = 16;
    struct TapeBinding *b = binding + t;
    unsigned retry = save_requests & (1u << t);
    save_requests &= ~(1u << t);
    if (b->pending == 3) {
        b->discard = saved;
        b->pending = saved ? 1 : 2;
        return 0;
    }
    return saved && retry && !b->pending;
}
static int restore_controls(unsigned t)
{
    struct TapeBinding *b = binding + t;
    struct TapeRecord *r = &b->incoming;
    struct Settings *s = settings + t;
    unsigned input = route_ok(t, r->input) ? r->input : 0;
    // Reserve the pair together. The DSP must know LEN and RATE before
    // placing the saved starts, including on an offscreen track.
    u32 sr = dkrt_irq_mask();
    if (count > 6) {
        dkrt_irq_restore(sr);
        return 0;
    }
    s->input = input;
    s->hits = r->hits;
    s->sensitivity = r->sensitivity;
    s->gain = r->gain;
    s->gain_db_code = r->gain_db_code;
    s->feedback = r->feedback;
    s->mix = r->mix;
    s->spacing = r->spacing;
    s->loop_q16 = r->loop_q16;
    s->rate = r->rate;
    s->tone = r->tone;
    s->armed = s->throw_mode = r->throw_mode;
    s->write_offset = r->write_offset;
    s->play_offset = r->play_offset;
    s->cue[0] = r->cue[0];
    s->cue[1] = r->cue[1];
    send_to(t, RT_SETTINGS, 0, r->grid);
    send_to(t, RT_RESTORE_HEADS, s->write_offset, s->play_offset);
    b->folder = r->source;
    b->take = r->take;
    b->grid = r->grid;
    b->pending = b->discard = 0;
    dkrt_irq_restore(sr);
    if (track == t)
        redraw = 1;
    if (work_applying & (1u << t)) {
        work_applying &= ~(1u << t);
        // A subsequent explicit save should include the recovered edits.
        store_sound(t, b->folder, b->take, b->grid);
    }
    return 1;
}
static void share_result(unsigned t, unsigned error)
{
    if (binding[t].pending != 5)
        return;
    binding[t].pending = error ? 1 : 4;
    if (error)
        binding[t].discard = 2; // Source changed before the DSP accepted. Load the file.
}
static void tape_loaded(void)
{
    if (file_track >= 16 || !loading_tape)
        return;
    unsigned t = file_track;
    file_track = 16;
    if (binding[t].generation == file_generation)
        binding[t].pending = 4;
}
static void tape_file_failed(void)
{
    if (relay_files.action == RF_SCAN || file_track >= 16)
        return;
    save_requests &= ~(1u << file_track);
    if (file_generation == binding[file_track].generation && binding[file_track].pending)
        binding[file_track].pending = 2;
    file_track = 16;
}
int rtm_load_current(unsigned t)
{
    return t < 16 && file_track == t && loading_tape && binding[t].generation == file_generation &&
           ip_current_machine_sound(t, relay_type) == binding[t].sound && ip_sa_store() &&
           binding[t].sequence == sa_seq(ip_sa_store(), binding[t].sound);
}
static void clear_tape(unsigned accepted)
{
    static unsigned generation, revision;
    struct TapeBinding *b = binding + track;
    if (writing_here())
        say("END WRITE FIRST");
    else if (file_track == track || b->pending || (save_requests & (1u << track)))
        say("FILE BUSY");
    else if (status[4] != track || !status[5])
        say("TAPE EMPTY");
    else if (!accepted) {
        generation = b->generation;
        revision = status[9];
        confirm = CONFIRM_CLEAR;
        redraw = 1;
    } else if (b->generation != generation || status[9] != revision)
        say("TAPE CHANGED");
    else
        send(RT_CLEAR, 0, 0);
}
static unsigned recall_choice(unsigned key)
{
    if (track >= 16)
        return 0;
    struct TapeBinding *b = binding + track;
    if (key == 14 || key == 15) {
        confirm = RECALL_CANCEL + (confirm - RECALL_CANCEL + (key == 14 ? 2 : 1)) % 3;
        return 1;
    }
    if (key == 12 || (key == 10 && confirm == RECALL_CANCEL)) {
        b->pending = b->discard = confirm = 0;
        publish_sound(track);
        return 1;
    }
    if (key != 10)
        return 0;
    if (confirm == RECALL_SAVE) {
        if (!save_tape(track, 0, 1)) {
            say("FILE BUSY");
            return 1;
        }
        b->pending = 3;
    } else {
        b->pending = 1;
        b->discard = 1;
    }
    confirm = 0;
    return 1;
}
static void tape_sound_tick(void)
{
    static unsigned next;
    initialize_settings();
    if (!relay_type) {
        unsigned first = rows_info[5], count_types = rows_info[6];
        if (count_types > 128)
            return;
        for (unsigned i = 0; i < count_types; ++i)
            if (rtm_is_type(first + i)) {
                relay_type = first + i;
                break;
            }
        if (!relay_type)
            return;
    }
    SaStore *store = ip_sa_store();
    if (!store)
        return;
    work_tick(next);
    unsigned t = next;
    next = (next + 1) & 15;
    u32 sound = ip_current_machine_sound(t, relay_type);
    struct TapeBinding *b = binding + t;
    int slot = sound ? sa_slot(store, sound) : -1;
    unsigned bit = 1u << t;
    if (((work_pending | work_edited) & bit) && b->sound &&
        (sound != b->sound || slot < 0 || sa_seq(store, sound) != b->sequence)) {
        // A deliberate Sound or kit change while waiting wins over recovery.
        work_pending &= ~bit;
        work_edited &= ~bit;
    }
    if (slot < 0) {
        // A different machine must not inherit an armed recorder on this track.
        if (!sound && settings[t].armed) {
            settings[t].armed = 0;
            if (!send_to(t, RT_SETTINGS, 0, 0))
                pending_settings |= 1u << t;
        }
        mod_ready &= ~(1u << t);
        return;
    }
    // Admit the stock Sound immediately. If the directory arrives later,
    // apply just the controls to that same, still untouched Sound.
    u32 scope = 0;
    if (work_edited & bit)
        work_edit(t);
    if ((work_pending & bit) && work_boot_project) {
        u32 project = work_project();
        if (project) {
            work_pending &= ~bit;
            if (project == work_boot_project)
                scope = work_scope(project, slot);
        }
        if (scope && b->sound) {
            if (work_restore(t, scope, &b->incoming) && !b->pending)
                b->pending = 4;
            scope = 0;
        }
    }
    // Only the unused base mirrors are neutralized. Stock LFO routing and
    // depth belong to the Sound, and effective offsets live in its DSP frame.
    if (!(mod_ready & (1u << t)) || sound != b->sound || sa_seq(store, sound) != b->sequence) {
        int refresh = !(mod_ready & (1u << t));
        for (unsigned i = 0; i < sizeof mod_mirrors / sizeof mod_mirrors[0]; ++i) {
            volatile uint16_t *cell =
                (volatile uint16_t *)(uintptr_t)(sound + 0x14 + 2 * mod_mirrors[i]);
            if (*cell != 0x4000) {
                *cell = 0x4000;
                refresh = 1;
            }
        }
        if (refresh && ip_refresh_machine_track(t, relay_type)) {
            mod_ready |= 1u << t;
            if (!send_to(t, RT_SETTINGS, 0, 0))
                pending_settings |= 1u << t;
        }
    }
    u32 sr = dkrt_irq_mask(), seq = sa_seq(store, sound);
    if (sound != b->sound || seq != b->sequence) {
        u8 payload[SR_LEGACY_BYTES];
        int has = rtm_sa_get_legacy(store, sound, payload, &seq);
        dkrt_irq_restore(sr);
        save_requests &= ~(1u << t);
        // Stock republishes a Sound association during navigation. Only different
        // record bytes represent a recall; an unchanged association owns the live tape.
        unsigned same = b->sound && b->has_record == (unsigned)has && (has || sound == b->sound);
        for (unsigned i = 0; same && has && i < SR_LEGACY_BYTES; ++i)
            same = b->record[i] == payload[i];
        if (same) {
            b->sequence = seq;
            b->sound = sound;
        } else {
            struct TapeRecord incoming;
            incoming.source = incoming.take = incoming.grid = incoming.input = incoming.hits = incoming.loop_q16 = 0;
            incoming.sensitivity = 4;
            incoming.gain = incoming.feedback = incoming.mix = 100;
            incoming.spacing = 65536;
            incoming.rate = RATE_ONE;
            incoming.tone = 100;
            incoming.throw_mode = incoming.gain_db_code = 0;
            incoming.write_offset = incoming.play_offset = UINT32_MAX;
            incoming.cue[0] = incoming.cue[1] = 0;
            int valid = has && decode_tape(payload, &incoming);
            if (has && !valid) {
                say("SOUND DATA ERROR");
                return;
            }
            if (valid && incoming.take && !incoming.grid) {
                incoming.grid = pp_record_steps();
                if (!incoming.grid)
                    incoming.grid = 1;
            }
            work_applying &= ~(1u << t);
            if (scope && work_restore(t, scope, &incoming))
                valid = 1;
            b->has_record = has;
            for (unsigned i = 0; has && i < SR_LEGACY_BYTES; ++i)
                b->record[i] = payload[i];
            unsigned previous = b->sound;
            pending_settings &= ~(1u << t);
            ++b->generation;
            b->sequence = seq;
            b->sound = sound;
            b->incoming = incoming;
            if (!valid && !previous) {
                send_to(t, RT_SETTINGS, 0, 0);
            } else
                b->pending = 1;
        }
    } else
        dkrt_irq_restore(sr);
    if (file_track == t)
        return;
    unsigned dirty = (latest[10] >> (16 + t)) & 1, has_audio = (latest[8] >> (16 + t)) & 1;
    if (!has_audio && dirty && b->take && !b->pending) {
        store_sound(t, b->folder, 0, 0);
    }
    if (b->pending == 4) {
        restore_controls(t);
        return;
    }
    if (b->pending == 1) {
        if (b->incoming.take == b->take && b->incoming.source == b->folder && !b->discard &&
            (b->incoming.take ? has_audio && !dirty : !has_audio)) {
            restore_controls(t);
            return;
        }
        if (has_audio && dirty && !b->discard)
            b->pending = 2;
        else if (b->incoming.take) {
            if (b->discard != 2) {
                unsigned clean = latest[8] & ~latest[10];
                for (unsigned other = 0; other < 16; ++other) {
                    if (other == t || !(clean & (1u << (16 + other))) || binding[other].pending ||
                        binding[other].folder != b->incoming.source ||
                        binding[other].take != b->incoming.take)
                        continue;
                    if (send_to(t, RT_SHARE, other, 0))
                        b->pending = 5;
                    return;
                }
            }
            if (file_track < 16 || relay_files.state == RF_WORK)
                return;
            if (!relay_file_start(RF_LOAD, t, b->incoming.source, b->incoming.take, 0, 1))
                return;
            file_track = t;
            file_generation = b->generation;
            loading_tape = 1;
            return;
        } else {
            if (has_audio && !send_to(t, RT_CLEAR, 0, 0))
                return;
            b->pending = 4;
            return;
        }
    }
    if (b->pending == 2 && track == t && !confirm)
        confirm = RECALL_CANCEL;
    if ((save_requests & (1u << t)) && file_track >= 16 && !b->pending)
        save_tape(t, 0, 1);
}
