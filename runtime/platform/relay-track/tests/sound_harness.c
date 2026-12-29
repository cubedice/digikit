#include "../src/control.c"
#include <assert.h>
#include <string.h>
const u32 rows_info[19];
volatile u32 pp_position[16];
struct RelayFiles relay_files;
static unsigned rotary_cells, text_count, rotary_value[8];
static unsigned native_focus_bits;
u8 ip_src_focus_active(u8 *cells, u32 index)
{
    (void)cells;
    assert(index < 8);
    return (native_focus_bits >> index) & 1;
}
static struct {
    int x, y;
    char text[24];
} labels[16];
void ip_src_draw_rotary(u8 *view, u8 *canvas, u32 cell, u32 value)
{
    (void)view;
    (void)canvas;
    assert(cell < 8 && value <= 127);
    rotary_cells |= 1u << cell;
    rotary_value[cell] = value;
}
void fxv_text(void *bitmap, int x, int y, const char *text, int ink)
{
    (void)bitmap;
    (void)ink;
    assert(text_count < sizeof(labels) / sizeof(labels[0]) &&
           strlen(text) < sizeof(labels[0].text));
    labels[text_count].x = x;
    labels[text_count].y = y;
    strcpy(labels[text_count++].text, text);
}
static int has_text(int x, int y, const char *text)
{
    for (unsigned i = 0; i < text_count; ++i)
        if (x == labels[i].x && y == labels[i].y && !strcmp(labels[i].text, text))
            return 1;
    return 0;
}
/* The firmware's text (the header's tape, with SRC held): the text, its place and the font are recorded. The help view is
 * a stand-in that has a font and its height, as HelpBubbleView keeps them. */
static char drawn_header[24];
static int drawn_header_x, drawn_header_y;
static uint8_t *drawn_font;
int32_t dk_fw_text_draw(uint8_t *bitmap, uint8_t *font, int32_t x, int32_t y, int32_t maxw,
                        const char *s)
{
    (void)bitmap;
    assert(maxw == 128 - x && strlen(s) < sizeof(drawn_header));
    strcpy(drawn_header, s);
    drawn_header_x = x;
    drawn_header_y = y;
    drawn_font = font;
    return 0;
}
static uint8_t help_font[4], help_view[0xb0];
static uint8_t *help_bubble(int32_t height)
{
    uint8_t *font = help_font;
    memcpy(help_view + HELP_FONT, &font, sizeof(font));
    memcpy(help_view + HELP_HEIGHT, &height, sizeof(height));
    return help_view;
}
void fxv_box(void *bitmap, int x, int y, int width, int height, int ink)
{
    uint8_t (*pixels)[128] = bitmap;
    assert(x >= 0 && y >= 0 && x + width <= 128 && y + height <= 64);
    for (int row = y; row < y + height; ++row)
        for (int col = x; col < x + width; ++col)
            pixels[row][col] = ink < 0 ? !pixels[row][col] : ink;
}
const struct RelayOverview *rtm_wave(unsigned slot, unsigned revision, unsigned length)
{
    (void)slot;
    (void)revision;
    (void)length;
    return 0;
}
const struct RelayOverview *rtm_wave_pending(unsigned slot, unsigned revision, unsigned length)
{
    (void)slot;
    (void)revision;
    (void)length;
    return 0;
}
void relay_files_reply(const volatile uint16_t *frame)
{
    (void)frame;
}
dk_ui *dk_ui_core_handle(void)
{
    return 0;
}
int32_t dk_ui_toast(dk_ui *ui, const char *message)
{
    (void)ui;
    assert(message && *message);
    return 0;
}
static SaStore store;
static u8 sound[0x450], record[SR_BYTES];
static u32 serial;
static u32 project, live_project, kit, puts, no_relay;
static u8 card[sizeof work];
u32 work_project(void)
{
    return project;
}
u32 work_live_project(void)
{
    return live_project;
}
int dkc_settings_get(const u8 *key, u32 n, u8 *out, u32 cap)
{
    assert(n == 13 && !memcmp(key, "relay/work/v1", n) && cap == sizeof card);
    memcpy(out, card, cap);
    return cap;
}
int dkc_settings_put(const u8 *key, u32 n, const u8 *value, u32 size)
{
    assert(n == 13 && !memcmp(key, "relay/work/v1", n) && size == sizeof card);
    ++puts;
    memcpy(card, value, size);
    return 0;
}
/* A legacy D1 RELAY Sound payload with its original 38-byte CRC. */
static const u8 legacy_sound[SR_LEGACY_BYTES] = {
    0xd1, 0x52, 0x4c, 0x59, 0x02, 0x00, 0x25, 0x00, 0x20, 0x13, 0x58, 0x21, 0x1d, 0x00,
    0x7f, 0x00, 0x30, 0x00, 0x01, 0x06, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x41, 0x9f,
};
int ip_refresh_machine_track(u32 t, u32 type)
{
    return ip_current_machine_sound(t, type) != 0;
}
u32 pp_record_frames(u32 bars)
{
    assert(!bars);
    return 96000;
}
u32 pp_record_steps(void)
{
    return 16;
}
u32 dkrt_irq_mask(void)
{
    return 0;
}
void dkrt_irq_restore(u32 flags)
{
    (void)flags;
}
SaStore *ip_sa_store(void)
{
    return &store;
}
u32 ip_current_machine_sound(unsigned t, unsigned type)
{
    return !no_relay && !t && type == sound[0xa2] ? (u32)(uintptr_t)sound : 0;
}
int sa_slot(const SaStore *s, uintptr_t addr)
{
    (void)s;
    return addr == (uintptr_t)sound ? (int)(16 * kit) : -1;
}
u32 sa_seq(const SaStore *s, uintptr_t addr)
{
    (void)s;
    (void)addr;
    return serial;
}
u32 sa_put(SaStore *s, uintptr_t addr, const u8 bytes[SR_BYTES])
{
    (void)s;
    assert(addr == (uintptr_t)sound);
    memcpy(record, bytes, SR_BYTES);
    return ++serial;
}
int sa_get(SaStore *s, uintptr_t addr, u8 out[SR_BYTES], u32 *seq)
{
    (void)s;
    assert(addr == (uintptr_t)sound);
    *seq = serial;
    memcpy(out, record, SR_BYTES);
    return serial != 0;
}
int relay_file_start(unsigned a, unsigned t, unsigned source, unsigned take, unsigned hits,
                     unsigned sens)
{
    (void)hits;
    (void)sens;
    assert(!t);
    relay_files.action = a;
    relay_files.source = source;
    relay_files.number = take;
    relay_files.state = RF_WORK;
    return 1;
}
static void tick(void)
{
    for (unsigned i = 0; i < 16; ++i)
        tape_sound_tick();
}
// Keep only the settings card, plus an optional explicitly saved Sound.
static void cold_boot(const u8 *saved)
{
    track = head = count = initialized = work_window = work_applying = work_quiet = 0;
    work_pending = work_edited = work_boot_project = work_last_block = 0;
    page = SRC_WAVE;
    relay_type = sound[0xa2] = 21;
    file_track = 16;
    relay_files.state = RF_IDLE;
    latest[8] = latest[10] = 0;
    memset(settings, 0, sizeof settings);
    memset(binding, 0, sizeof binding);
    memset(&work, 0, sizeof work);
    memset(status, 0, sizeof status);
    serial = saved != 0;
    if (saved)
        memcpy(record, saved, SR_LEGACY_BYTES);
    tick();
}
static void restart_settings(void)
{
    // The firmware layout puts the stamp before the name. A full-width
    // name does not have a terminator, and all 16 bytes are significant.
    u8 header[28] = {0}, listing[20] = "ABCDEFGHIJKLMNOP";
    listing[16] = 0x12;
    listing[19] = 0x34;
    memcpy(header + 8, listing + 16, 4);
    memcpy(header + 12, listing, 16);
    u32 named = work_identity(5, listing, listing + 16);
    assert(named && named == work_live_identity(5, header));
    assert(!work_live_identity(-1, header) && named != work_live_identity(6, header));
    header[27] ^= 1;
    assert(work_live_identity(5, header) != named);
    header[27] ^= 1;
    header[11] ^= 1;
    assert(work_live_identity(5, header) != named);
    header[12] = 0;
    assert(!work_live_identity(5, header));
    project = 42;
    cold_boot(0);
    assert(!serial && !puts && settings[0].rate == RATE_ONE);
    settings[0].input = 12;
    settings[0].tone = 41;
    settings[0].feedback = 47;
    settings[0].mix = 65;
    settings[0].rate = -753;
    settings[0].loop_q16 = 32768;
    settings[0].armed = 1;
    // Even if the current recording has an associated file, no sample
    // number or live motor position can become a boot-time reference.
    binding[0].folder = 3;
    binding[0].take = 123;
    status[5] = 8000000;
    status[11] = 16 << 8;
    turn(5, 2);
    turn(6, 4);
    assert(settings[0].write_offset == 500000 && settings[0].play_offset == 1000000);
    assert(!puts);
    tick();
    assert(puts == 1);
    struct TapeRecord saved;
    assert(decode_tape(work.row[0].controls, &saved) && !saved.take && !saved.source &&
           !saved.grid);
    cold_boot(0);
    assert(settings[0].input == 12 && settings[0].rate == -753 && settings[0].mix == 65 &&
           settings[0].feedback == 47 && settings[0].tone == 41 && settings[0].loop_q16 == 32768);
    assert(!settings[0].armed && settings[0].cue[0] == 4096 && settings[0].cue[1] == 16384);
    assert(work_window == WORK_GRACE);
    assert(!binding[0].take && relay_files.state == RF_IDLE && serial &&
           decode_tape(record, &saved) && !saved.take && saved.rate == -753);
    tick();
    assert(puts == 1);
    // A deliberate reload wins, even within the boot window.
    serial = 0;
    tick();
    tick();
    assert(settings[0].rate == RATE_ONE);
    // The project's own audio and grid win over a newer working edit.
    cold_boot(legacy_sound);
    assert(relay_files.action == RF_LOAD && relay_files.source == 2 && relay_files.number == 37);
    tape_loaded();
    tick();
    assert(settings[0].rate == -753 && binding[0].take == 37 && binding[0].grid == 32);
    // First kit scan with no card listing: use the matching live project.
    project = 0;
    live_project = 42;
    cold_boot(0);
    assert(settings[0].rate == -753 && settings[0].input == 12 && !work_pending);
    assert(binding[0].generation == 1 && serial && !work_applying && puts == 1);
    u32 adopted = serial;
    project = 42;
    tick();
    assert(serial == adopted && settings[0].rate == -753); // only once
    // An available listing takes precedence over stale live memory.
    ++project;
    cold_boot(0);
    assert(!serial && settings[0].input == 0);
    assert(work_window == WORK_WINDOW); // A different project cannot shorten the search.
    --project;
    kit = 1;
    project = 0;
    cold_boot(0);
    assert(!serial && work_pending == 1 && !work_window);
    project = 42;
    tick();
    assert(!serial && !work_pending && settings[0].input == 0);
    cold_boot(0);
    assert(!serial && settings[0].input == 0);
    kit = 0;
    // A kit can be ready before the project directory on hardware.
    // Even a delay longer than the window must work.
    project = 0;
    live_project = 43;
    cold_boot(0);
    for (unsigned i = 0; i < 100; ++i)
        tick();
    pp_position[2] += 2 * WORK_WINDOW;
    tick();
    assert(binding[0].sound && !serial && work_pending == 1 && !work_window);
    live_project = 0;
    pp_position[2] = UINT32_MAX - 20;
    project = 42;
    tick();
    assert(settings[0].rate == -753 && work_window == WORK_GRACE && !work_pending);
    assert(serial && settings[0].cue[0] == 4096 && settings[0].cue[1] == 16384);
    pp_position[2] += WORK_GRACE;
    tick();
    assert(!work_window);
    // A take that the saved Sound loads before the directory is ready
    // must not be reloaded or dropped when its controls arrive.
    project = 0;
    cold_boot(legacy_sound);
    assert(file_track == 0 && loading_tape);
    tape_loaded();
    tick();
    assert(binding[0].take == 37 && settings[0].rate != -753);
    project = 42;
    tick();
    assert(file_track == 16 && binding[0].take == 37 && binding[0].grid == 32);
    assert(settings[0].rate == -753 && !binding[0].pending);
    // Loading a Sound while waiting cancels recovery.
    project = 0;
    cold_boot(0);
    ++serial;
    memcpy(record, card + 8, SR_LEGACY_BYTES);
    tick();
    serial = 0;
    tick();
    project = 42;
    tick();
    assert(!work_pending && !serial && settings[0].input == 0);
    // A track that was absent at startup cannot recover on a later load.
    no_relay = 1;
    cold_boot(0);
    assert(work_pending == 1 && work_window == WORK_WINDOW && !binding[0].sound);
    pp_position[2] += WORK_WINDOW;
    no_relay = 0;
    tick();
    assert(!work_pending && !serial && settings[0].input == 0);
    card[8 + 10] ^= 1;
    cold_boot(0);
    assert(!serial && settings[0].input == 0 && puts == 1);
    card[8 + 10] ^= 1;
    // A newer knob turn while the project name is pending takes priority.
    project = 0;
    cold_boot(0);
    turn(2, 2);
    assert(!work_pending && work_edited == 1 && settings[0].rate == 1010);
    project = 42;
    tick();
    tick();
    assert(!work_edited && puts == 2 && settings[0].rate == 1010);
    cold_boot(0);
    assert(settings[0].rate == 1010);
    // A second edit before the card listing arrives can persist too.
    project = 0;
    live_project = 42;
    cold_boot(0);
    turn(2, 2);
    tick();
    assert(!work_pending && !work_edited && puts == 3);
    cold_boot(0);
    assert(settings[0].rate == 1020);
}
static void snapshot(uint16_t *packet, const u32 words[14])
{
    u32 hash = 0;
    for (unsigned i = 1; i < 14; ++i)
        hash = hash * 31 + words[i];
    hash ^= hash >> 16;
    for (unsigned i = 0; i < 14; ++i) {
        unsigned row = i < 8 ? 17 + i / 2 : 29 + (i - 8) / 2,
                 k = (0x60 + 0x54 * row + (i & 1) * 4) / 2;
        u32 word = words[i];
        if (i == 3)
            word |= hash << 24;
        if (i == 13)
            word |= (hash >> 8) << 24;
        packet[k] = word;
        packet[k + 1] = word >> 16;
    }
}
int main(void)
{
    relay_type = sound[0xa2] = 21;
    track = 0;
    tick();
    assert(binding[0].sound == (uintptr_t)sound);

    // The wire settings can move together, without recalling a take,
    // touching the underlying Sound or sending a transport command.
    head = count = 0;
    struct Settings original = settings[0];
    unsigned revision = serial;
    assert(relay_scene_value(0, 0) >= 0 && relay_scene_value(1, 0) < 0);
    relay_scene_apply(0, (int8_t[5]){-127, -127, -127, -127, -127});
    assert(count == 1 && queue[0].operation == RT_SETTINGS && queue[0].track == 0);
    assert(queue[0].length == (u32)(-2 * 65536) && !(queue[0].source & 0x3ffffe0u));
    assert(!memcmp(&settings[0], &original, sizeof original) && revision == serial);
    relay_scene_apply(0, (int8_t[5]){0});
    assert(count == 2 && queue[1].operation == RT_SETTINGS && queue[1].length == 65536);
    assert(!memcmp(&settings[0], &original, sizeof original) && revision == serial);
    head = count = 0;

    /* Model the original v2 service's 40-byte buffer surrounded by nonzero
     * stack data. Let the 44-byte shared store write/read across the seam. */
    struct {
        u8 payload[SR_LEGACY_BYTES];
        u8 canary[SR_BYTES - SR_LEGACY_BYTES];
    } old_caller;
    memset(&old_caller, 0xa5, sizeof(old_caller));
    memcpy(old_caller.payload, legacy_sound, sizeof(legacy_sound));
    assert(rtm_sa_put_legacy(&store, (uintptr_t)sound, old_caller.payload));
    assert(memcmp(record, legacy_sound, sizeof(legacy_sound)) == 0);
    for (unsigned i = SR_LEGACY_BYTES; i < SR_BYTES; ++i)
        assert(record[i] == 0);
    memset(old_caller.payload, 0, sizeof(old_caller.payload));
    memset(record + SR_LEGACY_BYTES, 0x5a, SR_BYTES - SR_LEGACY_BYTES);
    u32 read_serial = 0;
    assert(rtm_sa_get_legacy(&store, (uintptr_t)sound, old_caller.payload, &read_serial));
    assert(read_serial == serial &&
           memcmp(old_caller.payload, legacy_sound, sizeof(legacy_sound)) == 0);
    for (unsigned i = 0; i < sizeof(old_caller.canary); ++i)
        assert(old_caller.canary[i] == 0xa5);
    struct TapeRecord legacy;
    assert(decode_tape(old_caller.payload, &legacy) && legacy.source == 2 && legacy.take == 37 &&
           legacy.grid == 32 && legacy.rate == -730 && legacy.loop_q16 == 32768 &&
           legacy.tone == 100 && !legacy.throw_mode && !legacy.gain_db_code && legacy.gain == 88);
    assert(!legacy.cue[0] && !legacy.cue[1] && legacy.write_offset == UINT32_MAX &&
           legacy.play_offset == UINT32_MAX);
    binding[0].sequence = serial;
    settings[0].rate = -731;
    settings[0].tone = 33;
    settings[0].feedback = 33;
    settings[0].throw_mode = 1;
    settings[0].spacing = 12288;
    settings[0].mix = 29;
    settings[0].input = RT_INPUT_MAIN;
    settings[0].loop_q16 = 32768;
    page = SRC_SETUP;
    turn(1, 12); /* unity to +6 dB */
    struct TapeRecord value;
    assert(decode_tape(record, &value) && value.rate == -731 && value.tone == 33 &&
           value.throw_mode && value.take == 0 && value.input == RT_INPUT_MAIN &&
           value.loop_q16 == 32768 && value.gain_db_code == RT_GAIN_DB_STEPS && value.gain == 100);
    for (unsigned i = SR_LEGACY_BYTES; i < SR_BYTES; ++i)
        assert(record[i] == 0);
    latest[8] = latest[10] = 1u << 16;
    assert(!rtm_can_save(binding[0].sound));
    tick();
    assert(file_track == 0 && relay_files.action == RF_SAVE && !rtm_can_save(binding[0].sound));
    relay_files.number = 37;
    relay_files.grid = 32;
    settings[0].cue[0] = 8192;
    settings[0].cue[1] = 32768;
    settings[0].write_offset = 0x123456;
    settings[0].play_offset = 0x234567;
    publish_sound(0); /* A parameter edit retains the file's Sound owner. */
    assert(rtm_accept_saved_tape(0));
    relay_files.state = RF_SAVED;
    relay_files.saved_revision = 1;
    latest[10] = 0;
    assert(tape_saved());
    assert(decode_tape(record, &value) && value.take == 37 && value.grid == 32 &&
           rtm_can_save(binding[0].sound));
    assert(value.write_offset == 0x123456 && value.play_offset == 0x234567 &&
           value.cue[0] == 8192 && value.cue[1] == 32768);

    // An identical association replaced in-place must supersede a queued
    // save as well as an in-flight write. Before or after the UI sees it,
    // the completed file must leave the current Sound's reference alone.
    latest[10] = 1u << 16;
    assert(!rtm_can_save(binding[0].sound));
    ++serial;
    tick();
    assert(!save_requests && file_track == 16);
    for (unsigned observed = 0; observed < 2; ++observed) {
        assert(!rtm_can_save(binding[0].sound));
        tick();
        assert(file_track == 0);
        ++serial;
        if (observed)
            tick();
        relay_files.number = 38;
        relay_files.grid = 64;
        assert(!rtm_accept_saved_tape(0));
        relay_files.saved_revision = 0;
        assert(!tape_saved() && !save_requests);
        assert(binding[0].take == 37 && binding[0].grid == 32 && decode_tape(record, &value) &&
               value.take == 37 && value.grid == 32);
        tick();
    }

    // Save-before-recall leaves the incoming Sound reference intact. A
    // newer live tape revision must stay available instead of being dropped.
    binding[0].pending = 2;
    for (unsigned cleaned = 0; cleaned < 2; ++cleaned) {
        confirm = RECALL_SAVE;
        assert(recall_choice(10) && binding[0].pending == 3);
        relay_files.number = 38;
        assert(rtm_accept_saved_tape(0) && binding[0].take == 37);
        relay_files.saved_revision = cleaned;
        assert(!tape_saved() && binding[0].discard == cleaned &&
               binding[0].pending == (cleaned ? 1 : 2));
    }
    latest[10] = 0;
    memset(binding, 0, sizeof(binding));
    memset(settings, 0, sizeof(settings));
    initialized = 0;
    relay_files.state = RF_IDLE;
    latest[8] = 0;
    count = 0;
    tick();
    assert(loading_tape && file_track == 0 && relay_files.action == RF_LOAD &&
           relay_files.number == 37);
    assert(rtm_load_current(0) && settings[0].rate == RATE_ONE);
    tape_loaded();
    tick();
    assert(settings[0].rate == -731 && settings[0].tone == 33 && settings[0].throw_mode &&
           settings[0].mix == 29 && settings[0].spacing == 12288 && binding[0].grid == 32 &&
           settings[0].loop_q16 == 32768 && settings[0].input == RT_INPUT_MAIN &&
           settings[0].gain_db_code == RT_GAIN_DB_STEPS);
    assert(settings[0].write_offset == 0x123456 && settings[0].play_offset == 0x234567);
    const struct Command *heads = &queue[(head + count - 1) & 7];
    assert(restoring_heads(0) && !restoring_heads(1) && heads->operation == RT_RESTORE_HEADS &&
           heads->arg == 0x123456 && heads->end == 0x234567 && heads->length == 0x80002000u);
    head = count = 0;
    turn(4, 2);
    assert(settings[0].tone == 34 && settings[0].feedback == 33);
    unsigned gain_arg = RT_GAIN_DB_STEPS << RT_GAIN_DB_SHIFT;
    const unsigned arm = 1u << RT_ARM_SHIFT;
    assert(settings[0].armed);
    assert(queue[0].arg == (12288u | 66u << 17 | 1u << RT_THROW_SHIFT | gain_arg | arm));
    turn(2, -2);
    assert(!settings[0].throw_mode && !settings[0].armed &&
           queue[1].arg == (12288u | 66u << 17 | gain_arg));
    status[2] = 17; /* The selected trigger role cannot change mid-arm. */
    turn(2, 2);
    assert(!settings[0].throw_mode);
    status[2] = 0;
    turn(1, -100);
    assert(decode_tape(record, &value) && !value.gain_db_code && !value.gain);
    turn(1, 2);
    assert(decode_tape(record, &value) && value.gain_db_code == 1 && value.gain == 13);
    binding[0].incoming = legacy;
    // A recall cannot apply just the settings when its heads would not fit.
    head = 1;
    count = 7;
    assert(!restore_controls(0) && count == 7 && settings[0].write_offset == 0x123456);
    count = 6;
    assert(restore_controls(0));
    assert(settings[0].gain == 88 && !settings[0].gain_db_code);
    const struct Command *restored = &queue[(head + count - 2) & 7];
    assert((restored->arg >> RT_GAIN_DB_SHIFT) == 0 && ((restored->source >> 5) & 127) == 88);
    assert(count == 8 && queue[0].operation == RT_RESTORE_HEADS && !queue[0].length &&
           queue[0].arg == UINT32_MAX && queue[0].end == UINT32_MAX);
    count = head = 0;
    settings[0].tone = 34;
    page = SRC_WAVE;
    turn(4, 2);
    assert(settings[0].tone == 34 && settings[0].feedback == 34);
    // A run of encoder events keeps the in-flight value stable and replaces the waiting value.
    count = head = 0;
    for (unsigned i = 1; i <= 100; ++i) {
        settings[0].mix = i;
        assert(send(RT_SETTINGS, 0, 0));
    }
    assert(count == 2 && ((queue[0].source >> 19) & 127) == 1 &&
           ((queue[1].source >> 19) & 127) == 100);
    // A queued recall carries the recorded grid even if the performer adjusts a knob immediately.
    assert(send_to(0, RT_SETTINGS, 0, 32));
    assert(send(RT_SETTINGS, 0, 0));
    assert(count == 4 && queue[2].end == ((32768u << 16) | 32) && queue[3].end == (32768u << 16));
    // Commands keep their order when a full queue delays the latest encoder value.
    while (count < 8)
        assert(send(RT_FOCUS, 0, 0));
    assert(!send(RT_SETTINGS, 0, 0) && pending_settings == 1);
    head = (head + 2) & 7;
    count -= 2;
    assert(send(RT_RECORD, 100, 4) && !pending_settings && count == 8);
    assert(queue[0].operation == RT_SETTINGS && queue[1].operation == RT_RECORD);
    // C controls WRITE across both pages. Detents can arrive before
    // the DSP acknowledges the preceding turn or E press.
    head = count = 0;
    status[2] = 0;
    page = SRC_WAVE;
    turn(3, -2);
    assert(!count);
    page = SRC_SETUP;
    turn(3, 4);
    page = SRC_WAVE;
    turn(3, 2);
    assert(count == 1 && queue[0].operation == RT_SETTINGS && (queue[0].arg & arm) &&
           (queue[0].end & 65535) == (RT_ARM_GRID | 16));
    turn(3, -2);
    page = SRC_SETUP;
    turn(3, -6);
    assert(count == 2 && queue[1].operation == RT_SETTINGS && !(queue[1].arg & arm));
    page = SRC_WAVE;
    press(45);
    turn(3, 2);
    assert(count == 2 && (queue[1].arg & arm) && settings[0].armed);
    head = count = 0;
    status[2] = 17;
    turn(3, 2);
    turn(3, -2);
    assert(count == 1 && !(queue[0].arg & arm) && !settings[0].armed);
    status[2] = 0;
    page = SRC_SETUP;
    turn(2, 2);
    assert(settings[0].armed && settings[0].throw_mode);
    press(45);
    turn(4, 2);
    assert(!settings[0].armed && !(queue[1].arg & arm));
    turn(2, -2);
    page = SRC_WAVE;
    // Fast turns land on a musical ratio before continuing on the next turn.
    head = count = 0;
    settings[0].rate = 490;
    turn(2, 8);
    assert(settings[0].rate == 500);
    turn(2, 2);
    assert(settings[0].rate == 510);
    turn(2, -8);
    assert(settings[0].rate == 500);
    // Pushing B leaves the motor speed intact until a turn or a click.
    rate_key(FXV_PRESS);
    assert(settings[0].rate == 500);
    turn(2, 2);
    rate_key(FXV_RELEASE);
    assert(settings[0].rate == 501 &&
           queue[(head + count - 1) & 7].length == 501u * 65536 / RATE_ONE);
    rate_key(FXV_PRESS);
    rate_key(FXV_RELEASE);
    assert(settings[0].rate == RATE_ONE);
    unsigned generation = binding[0].generation;
    latest[8] = latest[10] = 1u << 16;
    ++serial;
    tick();
    assert(binding[0].generation == generation && !binding[0].pending && file_track == 16);
    record[12] ^= 1;
    assert(!decode_tape(record, &value));
    sound[0xa2] = 17;
    assert(rtm_can_save((u32)(uintptr_t)sound));
    sound[0xa2] = 21;
    head = count = 0;
    status[4] = track;
    status[5] = 512;
    status[11] = 16u << 8;
    settings[0].loop_q16 = 0;
    turn(5, -2);
    turn(6, 2);
    turn(6, 4);
    assert(count == 2 && queue[0].operation == RT_SEEK_WRITE && (int)queue[0].arg == -32);
    assert(queue[1].operation == RT_SEEK_READ && queue[1].arg == 96);
    assert(settings[track].write_offset == 480 && settings[track].play_offset == 96);
    assert(decode_tape(record, &value) && value.write_offset == 480 && value.play_offset == 96);
    press(43);
    assert(count == 2);
    press(46);
    assert(count == 3 && queue[2].operation == RT_HOME_READ && queue[2].end == 512);
    assert(settings[track].write_offset == 480 && settings[track].play_offset == 0);
    assert(decode_tape(record, &value) && value.write_offset == 480 && value.play_offset == 0);
    sound[0xa2] = 17;
    press(43);
    assert(count == 3);
    status[2] = 1;
    press(43);
    assert(count == 3);
    status[2] = 0;
    status[5] = 0;
    press(43);
    press(46);
    assert(count == 3);
    status[5] = 512;
    count = head = 0;
    page = SRC_WAVE;
    turn(7, -16);
    assert(settings[0].loop_q16 == 32768 && loop_frames(512, settings[0].loop_q16) == 256);
    assert(settings[track].write_offset == 0 && settings[track].play_offset == 0);
    assert(count == 1 && queue[0].operation == RT_SETTINGS && queue[0].end == (32768u << 16));
    turn(6, 2);
    assert(count == 2 && queue[1].operation == RT_SEEK_READ && queue[1].end == 256 &&
           queue[1].arg == 32);
    // Even the first RESET pass seeks within the selected LEN.
    head = count = redraw = 0;
    status[2] = 1;
    settings[0].loop_q16 = 0;
    turn(7, -16);
    assert(settings[0].loop_q16 == 32768 && redraw);
    assert(count == 1 && queue[0].operation == RT_SETTINGS && queue[0].end == (32768u << 16));
    assert(current_loop_q16() == 32768);
    turn(6, 2);
    assert(count == 2 && queue[1].operation == RT_SEEK_READ && queue[1].end == 256);
    // The same first write in THROW already uses LEN for seek and HOME.
    head = count = 0;
    settings[0].throw_mode = 1;
    assert(current_loop_q16() == 32768);
    turn(6, 2);
    press(46);
    assert(count == 2 && queue[0].end == 256 && queue[0].arg == 32);
    assert(queue[1].operation == RT_HOME_READ && queue[1].end == 256);
    settings[0].throw_mode = 0;
    status[2] = 0;
    assert(current_loop_q16() == 32768);
    // Cue blank tape even if the last reply still describes a different track.
    head = count = redraw = 0;
    status[4] = 16;
    status[11] = 32u << 8;
    settings[0].loop_q16 = 0;
    turn(7, -16);
    assert(settings[0].loop_q16 == 32768 && redraw);
    assert(count == 1 && queue[0].operation == RT_SETTINGS && queue[0].end == (32768u << 16));
    turn(5, -2);
    turn(5, -2);
    turn(6, 8);
    assert(count == 3 && queue[1].operation == RT_SEEK_WRITE && !queue[1].end &&
           queue[1].arg == 24576);
    assert(queue[2].operation == RT_SEEK_READ && !queue[2].end && queue[2].arg == 32768);
    u8 blank_record[SR_LEGACY_BYTES];
    encode_tape(blank_record, settings, 0, 0, 0);
    assert(decode_tape(blank_record, &value) && value.cue[0] == 24576 && value.cue[1] == 32768 &&
           value.write_offset == UINT32_MAX && value.play_offset == UINT32_MAX);
    uint8_t blank[64][128] = {0};
    draw(0, blank[0], 255);
    assert(has_text(33, 58, "0.7") && has_text(59, 58, "0.5") && has_text(85, 58, "8"));
    assert(blank[24][61] && blank[55][49] && !strcmp(header_text, "T01 EMPTY"));
    page = SRC_SETUP;
    turn(7, -2);
    assert(settings[0].loop_q16 == 32768); // G is a push action on this page.
    text_count = 0;
    draw(0, blank[0], 255);
    assert(rotary_value[4] == 95 && rotary_value[5] == 63);
    status[4] = track;
    status[5] = 96000;
    status[2] = 1;
    for (unsigned position = 1000; position < 50000; position += 24000) {
        status[6] = position;
        text_count = 0;
        draw(0, blank[0], 255);
        assert(has_text(33, 58, "0.7") && has_text(59, 58, "0.5"));
    }
    status[5] = status[2] = 0;
    press(46);
    assert(count == 3 && !settings[0].cue[1] && !queue[2].arg && !queue[2].end);
    text_count = rotary_cells = header_frame = 0;
    page = SRC_WAVE;
    // An armed first pass has no published tape yet. Use the selected grid.
    head = count = 0;
    status[2] = 17;
    status[5] = status[11] = 0;
    settings[0].loop_q16 = 0;
    turn(7, -16);
    assert(settings[0].loop_q16 == 32768 && count == 1 && current_loop_q16() == 32768);
    settings[0].cue[0] = 57344;
    // Switching to THROW fits an old WRITE cue outside LEN to zero. Turning
    // back one step selects the last playable step, stored against the pattern.
    settings[0].throw_mode = 1;
    text_count = 0;
    draw(0, blank[0], 255);
    assert(has_text(33, 58, "0.0"));
    text_count = 0;
    turn(5, -2);
    assert(settings[0].cue[0] == 28672 && queue[1].arg == 28672);
    turn(5, 2);
    assert(!settings[0].cue[0] && !queue[1].arg);

    // Preview empty tape at step 4 plus 50 audio blocks. The clock wraps,
    // and both cues and the WRITE command queue must stay unchanged.
    status[7] = 2;
    pp_position[5] = 3;
    pp_position[7] = 3;
    pp_position[8] = 16;
    pp_position[10] = UINT32_MAX - 9;
    pp_position[12] = 40;
    assert(blank_travel(96000, RATE_ONE) == 13380);
    assert(blank_travel(96000, -RATE_ONE / 2) == -6690);
    assert(!blank_travel(96000, 0));
    int old_rate = settings[0].rate;
    settings[0].rate = RATE_ONE;
    settings[0].cue[1] = 32768;
    status[6] = 19600; // THROW phase from the DSP, including 50 elapsed blocks.
    for (unsigned armed = 0; armed <= 1; ++armed) {
        status[2] = armed ? 17 : 0;
        text_count = 0;
        draw(0, blank[0], 255);
        assert(blank[24][45] && blank[55][69] && !blank[24][26]);
        assert(has_text(33, 58, "0.0") && has_text(59, 58, "0.5"));
        assert(!settings[0].cue[0] && settings[0].cue[1] == 32768 && count == 2);
    }
    pp_position[7] += 8;
    assert(preview_head(0, blank_travel(96000, RATE_ONE), 32768) == 13380);
    assert(preview_head(0, blank_travel(96000, -RATE_ONE), 32768) == 19388);
    pp_position[5] = 2;
    assert(!blank_travel(96000, RATE_ONE));
    pp_position[5] = 3;
    status[7] = 0;
    assert(!blank_travel(96000, RATE_ONE));
    settings[0].rate = old_rate;
    settings[0].cue[1] = 0;
    text_count = header_frame = 0;
    settings[0].throw_mode = 0;
    // Older or imported tapes can lack their recorded grid.
    head = count = 0;
    status[2] = 0;
    status[5] = 512;
    settings[0].loop_q16 = 0;
    turn(7, -16);
    assert(grid() == 16 && settings[0].loop_q16 == 32768 && count == 1);
    status[11] = 16u << 8;
    // Accept an intact wire snapshot, then drop a reused row with its old tag.
    uint16_t packet[0x600] = {0}, native[0x401] = {0};
    u32 words[14] = {0x524c5932, 4, 0, 1000, 1u << 16, 512, 96, 1u << 16};
    snapshot(packet, words);
    relay_reply_frame(packet);
    assert(received == 1 && latest[5] == 512);
    packet[847] = 0; // zero the running mask inside a previously signed reply
    relay_reply_frame(packet);
    assert(received == 1 && (latest[4] >> 16) == 1);
    native[0x4a] = relay_type;
    native[0x11] = 1;
    native[0x12] = 1;
    native[0x1a] = 12 << 8;
    const uint16_t *projected = project_gate(native, 1);
    assert(projected[0x11] == 1 && projected[0x12] == 0 && projected[0x1a] == 127 << 8);
    assert(native[0x12] == 1 && native[0x1a] == 12 << 8);
    latest[7] = 0;
    native[0x11] = 0;
    assert(project_gate(native, 0)[0x12] == 0);
    native[0x4a] = 3;
    assert(project_gate(native, 0) == native);

    // The overview enlarges the waveform without changing its horizontal scale.
    uint8_t pixels[64][128] = {0};
    struct RelayOverview wave = {.frames = RELAY_WAVE_BINS};
    for (unsigned i = 0; i < RELAY_WAVE_BINS; ++i)
        wave.peaks[i] = RELAY_WAVE_SILENT;
    wave.peaks[0] = 0xff00;
    status[5] = 0;
    page = SRC_WAVE;
    /* The waveform page: the stock waveform's place (columns from x 26 between the end markers at 25 and 121, rows 26 to
     * 54, the centre line on row 39), its first column at full scale, 12 rows up and down. */
    draw_waveform(pixels[0], &wave, 0, 0, 0, 0, 0);
    for (unsigned y = 26; y <= 54; ++y) {
        assert(pixels[y][26] == (y >= 27 && y <= 51));
        assert(pixels[y][27] == (y == 39));
        assert(pixels[y][25] == ((y & 1) == 0 || y == 27 || y == 39));
    }
    // Quiet transients expand while keeping their relative heights.
    memset(pixels, 0, sizeof(pixels));
    wave.peaks[0] = 0x837d;
    wave.peaks[1] = 0x827e;
    draw_waveform(pixels[0], &wave, 0, 0, 0, 0, 0);
    for (unsigned y = 26; y <= 54; ++y) {
        assert(pixels[y][26] ==
               ((y >= 30 && y <= 48) || y == 27)); /* and the start marker's flag */
        assert(pixels[y][27] == (y >= 33 && y <= 45));
    }
    memset(pixels, 0, sizeof(pixels));
    status[5] = 1200;
    draw_waveform(pixels[0], &wave, 0, 1200, 600, 120, 300);
    assert(pixels[24][33] && pixels[24][37] && !pixels[26][34] && pixels[26][35]);  // writer
    assert(pixels[55][47] && pixels[55][51] && !pixels[53][48] && pixels[53][49]);  // reader
    assert(pixels[26][73] && !pixels[27][73] && pixels[28][73] && !pixels[28][74]); // trim boundary
    memset(pixels, 0, sizeof(pixels));
    wave.peaks[0] = 0xff00;
    draw_waveform(pixels[0], &wave, 0, 1200, 1200, 0, 0);
    assert(pixels[24][26] && pixels[26][26] && pixels[53][26] && pixels[55][26]);
    assert(!pixels[26][25] && !pixels[53][25]); // both tips readable over a full-scale start

    // One step in 128 must have visible travel, with peaks and LEN on
    // the same scale from the first pass.
    memset(pixels, 0, sizeof(pixels));
    draw_waveform(pixels[0], &wave, 0, 12800, 100, 50, 85);
    assert(pixels[24][37] && pixels[55][46] && pixels[26][49]);
    assert(pixels[34][35] && !pixels[34][55]);
    memset(pixels, 0, sizeof(pixels));
    draw_waveform(pixels[0], &wave, 0, 12800, 12800, 6400, 3200);
    assert(pixels[24][73] && pixels[55][49]);

    // Capture one telemetry window across the loop boundary without losing its
    // previously measured column or coloring the unwritten middle of the tape.
    settings[track].loop_q16 = 0;
    status[2] = 1;
    struct WaveBatch windows = {1, {{1190, 22, wave.peaks[0]}}};
    preview_waveform(&windows);
    assert(live_track == track && live_peaks[0] == wave.peaks[0] &&
           live_peaks[2] == wave.peaks[0] && live_peaks[119] == wave.peaks[0] &&
           live_peaks[30] == RELAY_WAVE_EMPTY);
    status[2] = 0;
    preview_waveform(&windows);
    assert(live_track == 16); // A canceled recording never becomes the fallback waveform.
    windows.windows[0].first = 590;
    settings[track].loop_q16 = 32768;
    for (unsigned mode = 1; mode <= 2; ++mode) {
        status[2] = mode;
        settings[track].throw_mode = mode == 1;
        preview_waveform(&windows);
        assert(live_peaks[0] == wave.peaks[0] && live_peaks[2] == wave.peaks[0] &&
               live_peaks[59] == wave.peaks[0] && live_peaks[60] == RELAY_WAVE_EMPTY &&
               live_peaks[119] == RELAY_WAVE_EMPTY);
        // Two windows share one bin. A later visit replaces it, including
        // silence, without touching the border just outside the loop.
        words[2] = mode;
        words[5] = 1200;
        words[12] = 22;
        words[6] = 25;
        words[13] = 0xa060u << 8;
        snapshot(packet, words);
        for (unsigned copy = 0; copy < 4; ++copy)
            relay_reply_frame(packet);
        words[12] = 25;
        words[6] = 30;
        words[13] = RELAY_WAVE_SILENT << 8;
        snapshot(packet, words);
        relay_reply_frame(packet);
        assert(wave_batches[wave_bank].count == 2);
        preview_waveform(&wave_batches[wave_bank]);
        assert(live_peaks[2] == 0xff00 && live_peaks[3] == RELAY_WAVE_EMPTY);
        redraw = 0;
        struct WaveBatch decay = {2, {{590, 10, 0xc040}, {10, 30, RELAY_WAVE_SILENT}}};
        preview_waveform(&decay);
        assert(redraw && live_peaks[59] == 0xc040 && live_peaks[0] == 0xc040 &&
               live_peaks[1] == RELAY_WAVE_SILENT && live_peaks[2] == RELAY_WAVE_SILENT &&
               live_peaks[60] == RELAY_WAVE_EMPTY);
        memset(pixels, 0, sizeof(pixels));
        draw_waveform(pixels[0], 0, 1, 1200, 600, 120, 300);
        assert(pixels[33][26] && !pixels[32][26]); // −6 dB stays half-height.
        // Reverse wraps in the opposite direction, also ending exclusively.
        struct WaveBatch reverse = {1, {{9, 589, RELAY_WAVE_SILENT}}};
        preview_waveform(&reverse);
        assert(live_peaks[0] == RELAY_WAVE_SILENT && live_peaks[59] == RELAY_WAVE_SILENT &&
               live_peaks[58] == RELAY_WAVE_EMPTY);
    }
    // A single-bin loop must not retain a lifetime maximum.
    settings[track].loop_q16 = 512;
    struct WaveBatch tiny = {2, {{0, 0, 0xff00}, {0, 0, 0x9060}}};
    preview_waveform(&tiny);
    assert(live_peaks[0] == 0x9060);
    settings[track].loop_q16 = 32768;

    // WAVE opens on the timeline. The moving pointers and the user-set offsets are independent.
    settings[track].rate = -500;
    settings[track].gain = 64;
    settings[track].gain_db_code = 0;
    settings[track].feedback = 42;
    settings[track].mix = 37;
    settings[track].input = RT_INPUT_MAIN;
    settings[track].write_offset = 15000;
    settings[track].play_offset = 45000;
    status[2] = 0;
    status[5] = 120000;
    status[6] = 12000;
    status[7] = 0;
    read_offset = 18000;
    relay_files.state = RF_IDLE;
    memset(pixels, 0, sizeof(pixels));
    draw(0, pixels[0], 0);
    assert(!rotary_cells && has_text(33, 15, "MAIN") && has_text(85, 15, "STOP"));
    assert(has_text(33, 58, "WRITE") && has_text(59, 58, "HOME"));
    assert(has_text(85, 58, "LEN") && has_text(111, 58, "MIX") && text_count == 6);
    assert(pixels[24][35] && pixels[55][49]); // writer closed, motor stopped
    rtm_help_draw(help_bubble(10), pixels[0]);
    assert(!pixels[14][16] && !drawn_header[0]);
    text_count = 0;
    settings[track].input = 0; /* EXT LR */
    draw(0, pixels[0], 0);
    assert(has_text(33, 15, "LR"));
    text_count = 0;
    draw(0, pixels[0], 1);
    assert(has_text(33, 15, "EXT LR"));
    settings[track].input = RT_INPUT_MAIN;
    text_count = 0;
    status[7] = 3;
    status[6] = 37000;
    draw(0, pixels[0], 255);
    assert(has_text(33, 15, "MAIN") && has_text(59, 15, "-0.50") && has_text(111, 58, "37"));
    assert(has_text(33, 58, "0.3") && has_text(59, 58, "0.9"));
    assert(has_text(85, 58, "8") && has_text(85, 15, "PLAY") && text_count == 8);
    assert(pixels[24][55] && pixels[55][69]); // both pointers follow the running motor
    /* SRC held: the tape in the header where the sample's name would stand, painted after the help view's draw, once */
    assert(!drawn_header[0]);
    /* while the bubble has not slid in yet, nothing */
    rtm_help_draw(help_bubble(0), pixels[0]);
    assert(!drawn_header[0]);
    draw(0, pixels[0], 255);
    rtm_help_draw(help_bubble(10), pixels[0]);
    assert(!strncmp(drawn_header, "T01 ", 4) && drawn_header_x == HEADER_NAME_X);
    /* in the bubble's own font, at the bubble's text height, black on its white bar */
    assert(drawn_font == help_font && drawn_header_y == 0x42 - 10);
    assert(pixels[0][HEADER_NAME_X] && pixels[9][127]);
    drawn_header[0] = 0;
    rtm_help_draw(help_bubble(10), pixels[0]);
    assert(!drawn_header[0]);

    // The compact widgets leave the middle of the timeline clear during recording.
    text_count = rotary_cells = 0;
    page = SRC_WAVE;
    status[2] = 2;
    draw(0, pixels[0], 0);
    /* its top row: small graphics, no captions (A: the input in a small frame) */
    assert(!rotary_cells && has_text(33, 15, "MAIN") && !has_text(59, 13, "RATE"));
    assert(!has_text(111, 13, "FDBK") && has_text(33, 58, "WRITE") && has_text(59, 58, "HOME"));
    assert(has_text(85, 58, "LEN") && has_text(111, 58, "MIX") && text_count == 6);
    assert(pixels[13][24] && pixels[21][42] && pixels[14][23] && pixels[20][43]); // A's frame
    assert(pixels[17][49] && pixels[17][69] && pixels[15][59] && pixels[14][55]); // RATE at -0.50
    assert(pixels[16][103] && pixels[18][108] && !pixels[16][109]);               // FDBK at 42
    /* the stock waveform: no frame, a centre line between dotted end markers with their flags */
    assert(!pixels[22][17] && !pixels[54][17] && pixels[39][25] && pixels[39][121]);
    assert(pixels[26][25] && pixels[27][26] && !pixels[29][25] && pixels[54][25]);
    assert(pixels[26][121] && pixels[27][120] && !pixels[29][121] && pixels[54][121]);
    assert(!pixels[11][57] && !pixels[55][31] && !pixels[55][57]); // no mini dials
    assert(has_text(85, 15, "REC"));
    rtm_help_draw(help_bubble(10), pixels[0]);
    assert(!pixels[12][16] && !drawn_header[0]);

    // Held SRC reveals values without hiding the source or transport state.
    text_count = 0;
    status[2] |= 16;
    draw(0, pixels[0], 255);
    assert(!rotary_cells && has_text(33, 15, "MAIN") && has_text(59, 15, "-0.50"));
    assert(has_text(33, 58, "0.3") && has_text(59, 58, "0.9"));
    assert(has_text(85, 58, "8") && has_text(111, 58, "37") && text_count == 8);
    assert(pixels[39][25] && pixels[54][25] && !pixels[22][17]);
    assert(has_text(85, 15, "ARMED"));
    rtm_help_draw(help_bubble(10), pixels[0]);
    assert(!strncmp(drawn_header, "T01 ", 4));
    const char *captions[] = {"WRITE", "HOME", "LEN", "MIX"};
    const char *values[] = {"0.3", "0.9", "8", "37"};
    for (unsigned edited = 0; edited < 4; ++edited) {
        text_count = 0;
        draw(0, pixels[0], 1u << (4 + edited));
        for (unsigned i = 0; i < 4; ++i)
            assert(has_text(33 + i * 26, 58, i == edited ? values[i] : captions[i]));
    }
    settings[track].rate = RATE_ONE + 1;
    text_count = 0;
    draw(0, pixels[0], 1u << 1);
    assert(has_text(59, 15, "+1.001"));
    text_count = 0;
    settings[track].throw_mode = 1;
    settings[track].tone = 100;
    status[2] = 2;
    status[11] |= 2;
    draw(0, pixels[0], 8);
    assert(has_text(85, 15, "IN") && has_text(111, 15, "42"));
    page = SRC_SETUP;
    status[2] = status[7] = 0;
    text_count = rotary_cells = 0;
    draw(0, pixels[0], 0);
    assert(rotary_cells == 0xb9 && !has_text(70, 35, "SETUP"));
    assert(rotary_value[4] == 31 && rotary_value[5] == 95);
    assert(pixels[20][83] && pixels[20][87] && !pixels[20][88]);
    assert(has_text(33, 30, "GAIN") && has_text(59, 30, "TRIG") && has_text(59, 18, "THROW"));
    assert(has_text(85, 30, "STOP") && has_text(111, 30, "TONE"));
    assert(has_text(33, 58, "WRITE") && has_text(59, 58, "HOME") && has_text(85, 58, "CLEAR"));
    turn(7, -8);
    assert(settings[track].loop_q16 == 32768);
    status[10] = 1;
    text_count = 0;
    draw(0, pixels[0], 255);
    assert(has_text(33, 30, "-4dB") && has_text(111, 30, "OPEN") && has_text(85, 58, "CLEAR"));
    turn(1, 100);
    text_count = 0;
    draw(0, pixels[0], 1);
    assert(has_text(33, 30, "+6dB"));
    turn(1, -100);
    text_count = 0;
    draw(0, pixels[0], 1);
    assert(has_text(33, 30, "MUTE"));
    u8 src_view[0x194] = {0};
    focused_encoders = native_focus_bits = 0xf0;
    assert(visible_values(src_view) == 0xf0);
    native_focus_bits = 0x90;
    assert(visible_values(src_view) == 0x90);
    src_view[0x190] = 1;
    assert(visible_values(src_view) == 255);
    src_view[0x190] = native_focus_bits = 0;
    assert(visible_values(src_view) == 0);
    confirm = RECALL_SAVE;
    leave(0);
    assert(confirm == RECALL_SAVE); /* Cycling pages keeps the selected recall choice. */
    leave(1);
    assert(!confirm);

    track = 12;
    head = count = 0;
    status[2] = status[5] = 0;
    status[4] = track;
    press(47);
    assert(!confirm && !count && !strcmp(notice, "TAPE EMPTY"));
    status[5] = 120000;
    status[2] = (track << 8) | 17; /* WRITE armed on this track. */
    press(47);
    assert(!confirm && !count && !strcmp(notice, "END WRITE FIRST"));
    status[2] = 0;
    file_track = track;
    press(47);
    assert(!confirm && !count && !strcmp(notice, "FILE BUSY"));
    file_track = 16;
    page = SRC_WAVE;
    press(47);
    assert(!confirm && !count);
    page = SRC_SETUP;
    press(47);
    assert(confirm == CONFIRM_CLEAR && !count);
    text_count = 0;
    draw(0, pixels[0], 0);
    assert(has_text(70, 35, "CLEAR T13? Y/N"));
    press(12);
    assert(!confirm && !count);
    press(47);
    leave(0);
    press(10);
    assert(!confirm && !count); /* Leaving SETUP cancels, including a later YES. */
    press(47);
    ++status[9];
    press(10);
    assert(!confirm && !count && !strcmp(notice, "TAPE CHANGED"));
    press(47);
    press(10);
    assert(!confirm && count == 1 && queue[0].operation == RT_CLEAR && queue[0].track == track &&
           queue[0].arg == 0);
    restart_settings();
    return 0;
}
