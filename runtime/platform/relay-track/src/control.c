#if defined(__m68k__) && defined(__GNUC__)
#pragma GCC optimize("no-jump-tables", "no-tree-loop-distribute-patterns")
#endif
#include <stdint.h>
#include <dk/fxview.h>
#include <dk/platform/ui.h>
#include "../../instrument-play/src/cf/sound-persist.h"
#include "dk_fw_view.h"
#include "dk_fw_input.h"
#include "dk_fw_text.h"
#include "files.h"
#include "../../instrument-play/src/cf/src-pages.h"
#include "../../../../sdk/dsp/contract/dk_relay_track.inc"
#include "relay-mod-targets.inc"
#include "relay-seam.h"

typedef uint32_t u32;
typedef uint8_t u8;
enum { RATE_ONE = 1000, RATE_LIMIT = 2 * RATE_ONE };
enum { SRC_WAVE, SRC_SETUP, SRC_PAGES };
enum { CONFIRM_CLEAR = 1, RECALL_CANCEL = 3, RECALL_SAVE, RECALL_DISCARD };
extern const u32 rows_info[];
extern volatile u32 pp_position[16];
#ifdef DK_SERVICE
/* services/relay.dks: the image's data through the image table (relay-seam.h) */
#define rows_info ((const u32 *)RT_DATA(rows_info))
#define pp_position ((volatile u32 *)RT_DATA(pp_position))
#endif
extern u32 rtm_type(u8 *), rtm_track(u32), pp_record_frames(u32), pp_record_steps(void);
extern u32 dkrt_irq_mask(void);
extern void dkrt_irq_restore(u32);
extern void ip_src_draw_rotary(u8 *view, u8 *canvas, u32 cell, u32 value);
extern void ip_src_focus_touch(u8 *, u32);
extern u8 ip_src_focus_active(u8 *, u32);
struct Settings {
    unsigned input, hits, sensitivity;
    int rate;
    unsigned gain, feedback, mix, spacing; // 65536 is one complete lap.
    unsigned loop_q16, tone, throw_mode, gain_db_code;
    unsigned armed; // Session control. Sound recall starts with the mode's default.
    // Manual offsets in frames. UINT32_MAX keeps the blank-tape cue until length is known.
    unsigned write_offset, play_offset;
    uint16_t cue[2]; // WRITE as a fraction of the full pattern, PLAY as a fraction of LEN.
};
static struct Settings settings[16];
static unsigned relay_type, mod_ready;
static unsigned initialized, configured, view_pending, stop_pending;
struct Command {
    u32 sequence, operation, track, source, length, arg, end;
};
static struct Command queue[8];
static unsigned head, count, sequence, track = 16, page, confirm, held;
static int travel[8];
static enum { RATE_RELEASED, RATE_HELD, RATE_TURNED } rate_gesture;
static unsigned pending_settings, focused_encoders, paint_values;
static uint16_t live_peaks[RELAY_WAVE_BINS];
static unsigned live_track = 16, live_frames, live_revision, live_mode, live_reference;
static unsigned live_next, live_bin, live_span;
/* The DSP holds each write window for four replies. Keep the distinct windows
 * between UI passes so a short transient or a quiet overwrite isn't skipped.
 * The interrupt fills one bank while the UI bins the other. */
struct WaveWindow {
    u32 first, next, peak;
};
enum { WAVE_WINDOWS = 8 };
struct WaveBatch {
    unsigned count;
    struct WaveWindow windows[WAVE_WINDOWS];
};
static volatile struct WaveBatch wave_batches[2];
static volatile unsigned wave_bank;
static volatile u32 latest[14], received;
static u32 status[14], seen, read_offset;
static volatile u32 latest_read_offset;
extern int rtm_sa_get_legacy(SaStore *, uintptr_t, u8 out[SR_LEGACY_BYTES], u32 *);
extern u32 rtm_sa_put_legacy(SaStore *, uintptr_t, const u8 in[SR_LEGACY_BYTES]);
static unsigned scan_slot = 48, scan_revision;
static void num(char *s, unsigned n);
static void refresh_waveform(void);
static void refresh_launch(void);
static void preview_waveform(const volatile struct WaveBatch *batch);
static const char *notice;
static unsigned redraw = 1;
extern dk_ui *dk_ui_core_handle(void);
static const char *const inputs[] = {"EXT LR", "EXT L", "EXT R", "T01", "T02", "T03", "T04",
                                     "T05",    "T06",   "T07",   "T08", "T09", "T10", "T11",
                                     "T12",    "T13",   "T14",   "T15", "T16", "MAIN"};
static void say(const char *s)
{
    redraw = 1;
    notice = s;
}
extern u32 ip_current_machine_sound(u32 track, u32 type);
static int8_t scene_offsets[16][5];
static unsigned scene_mask;
static void scene_settings(struct Settings *out, unsigned t);

static int send_to(unsigned track, unsigned op, unsigned arg, unsigned end)
{
    if (track >= 16)
        return 0;
    struct Settings *s = &settings[track];
    struct Settings temporary;
    if (op == RT_SETTINGS && (scene_mask & (1u << track))) {
        scene_settings(&temporary, track);
        s = &temporary;
    }
    unsigned fallback = op == RT_SETTINGS && s->armed && !end ? RT_ARM_GRID | pp_record_steps() : 0;
    u32 sr = dkrt_irq_mask();
    if (!++sequence)
        ++sequence;
    struct Command command = {sequence, op, track, s->input, 0, arg, end};
    if (op == RT_SETTINGS) {
        command.source |= s->gain << 5 | s->feedback << 12 | s->mix << 19;
        if (mod_ready & (1u << track))
            command.source |= relay_type << 26;
        command.length = (u32)(s->rate * 65536 / RATE_ONE);
        command.arg = s->spacing | (100 - s->tone) << 17 | s->throw_mode << RT_THROW_SHIFT |
                      s->gain_db_code << RT_GAIN_DB_SHIFT | s->armed << RT_ARM_SHIFT;
        command.end = (end & 65535) | fallback | s->loop_q16 << 16;
    } else if (op == RT_RESTORE_HEADS || op == RT_CLEAR)
        command.length = s->cue[0] | (u32)s->cue[1] << 16;
    // Combine adjacent detents without changing the command already in flight.
    if (count > 1 && (op == RT_SEEK_READ || op == RT_SEEK_WRITE)) {
        struct Command *tail = &queue[(head + count - 1) & 7];
        if (tail->operation == op && tail->track == track && tail->end == end) {
            if (end)
                command.arg = ((int32_t)tail->arg + (int32_t)arg) % (int32_t)end;
            *tail = command;
            dkrt_irq_restore(sr);
            return 1;
        }
    }
    if (count > 1 && op == RT_SETTINGS && !end) {
        struct Command *tail = &queue[(head + count - 1) & 7];
        if (tail->operation == op && tail->track == track &&
            (!(tail->end & 65535) || (tail->end & RT_ARM_GRID))) {
            *tail = command;
            dkrt_irq_restore(sr);
            return 1;
        }
    }
    if (count == 8) {
        dkrt_irq_restore(sr);
        if (op != RT_SETTINGS)
            say("CONTROLS BUSY");
        return 0;
    }
    if (op == RT_SETTINGS)
        configured |= 1u << track;
    queue[(head + count) & 7] = command;
    ++count;
    dkrt_irq_restore(sr);
    return 1;
}
static int send(unsigned op, unsigned arg, unsigned end)
{
    if (track >= 16)
        return 0;
    unsigned bit = 1u << track;
    if (op == RT_SETTINGS || (pending_settings & bit)) {
        if (!send_to(track, RT_SETTINGS, 0, 0)) {
            pending_settings |= bit;
            return 0;
        }
        pending_settings &= ~bit;
        if (op == RT_SETTINGS)
            return 1;
    }
    return send_to(track, op, arg, end);
}
static unsigned fraction_frames(unsigned length, unsigned fraction)
{
    return (length >> 16) * fraction + ((length & 65535) * fraction >> 16);
}
static unsigned loop_frames(unsigned length, unsigned loop_q16)
{
    if (!loop_q16 || length < 4)
        return length;
    unsigned span = fraction_frames(length, loop_q16);
    return span < 4 ? 4 : span;
}
static unsigned offset_frames(unsigned offset, unsigned cue, unsigned length)
{
    return offset == UINT32_MAX ? fraction_frames(length, cue) : offset;
}
// Preserve a start selected on recorded tape as a portable blank-tape cue
// too. The longest tape fits in 23 bits, but offset * 65536 would overflow.
static unsigned cue_fraction(unsigned offset, unsigned span)
{
    if (offset >= span)
        return 0;
    unsigned cue = 0;
    for (unsigned i = 0; i < 16; ++i) {
        cue <<= 1;
        offset <<= 1;
        if (offset >= span) {
            ++cue;
            offset -= span;
        }
    }
    return cue;
}
static void fit_offsets(struct Settings *s, unsigned total)
{
    unsigned span = loop_frames(total, s->loop_q16);
    s->write_offset = offset_frames(s->write_offset, s->cue[0], total);
    s->play_offset = offset_frames(s->play_offset, s->cue[1], span);
    if (s->write_offset >= span)
        s->write_offset = 0;
    if (s->play_offset >= span)
        s->play_offset = 0;
}
// A reply from before a recall still describes the old tape's length.
static int restoring_heads(unsigned t)
{
    for (unsigned i = 0; i < count; ++i) {
        const struct Command *c = queue + ((head + i) & 7);
        if (c->operation == RT_RESTORE_HEADS && c->track == t)
            return 1;
    }
    return 0;
}
static unsigned loop_steps(unsigned steps, unsigned loop_q16)
{
    if (!loop_q16)
        return steps;
    unsigned shown = (steps * loop_q16 + 32768) >> 16;
    return shown ? shown : 1;
}
static unsigned current_loop_q16(void)
{
    return settings[track].loop_q16;
}
static int writing_here(void)
{
    return (status[2] & 15) && (status[2] >> 8) == track;
}
int rtm_write_command(volatile uint16_t *dst)
{
    if (!count)
        return 0;
    const struct Command *c = queue + head;
    u32 packet[8] = {RT_MAGIC,  c->sequence, c->operation, c->track,
                     c->source, c->length,   c->arg,       c->end};
    for (unsigned i = 0; i < 8; ++i) {
        dst[4 * i] = packet[i];
        dst[4 * i + 2] = packet[i] >> 16;
    }
    dst[60] = c->sequence;
    dst[62] = c->sequence >> 16;
    return 1;
}
/* Replies with the control snapshot's marker, and those refused by its check, for a read on the device. core/dsp-link
 * holds a snapshot for four blocks (its relay-status.inc): a copy of the reply can hold rows 17 to 20 of one block and
 * rows 29 to 31 of another (finding 399), and a copy of two blocks of one snapshot is whole. */
u32 relay_control_replies, relay_control_refused;
static void collect_waveform(const u32 *words)
{
    volatile struct WaveBatch *batch = &wave_batches[wave_bank];
    unsigned mode = words[2] & 31, owner = words[2] >> 8;
    if ((mode != 1 && mode != 2) || owner != (words[4] & 255)) {
        batch->count = 0;
        return;
    }
    if (words[2] != latest[2] || owner != (latest[4] & 255) || words[5] != latest[5] ||
        words[9] != latest[9])
        batch->count = 0;
    else if (words[12] == latest[12] && words[6] == latest[6] && words[13] == latest[13])
        return;
    unsigned peak = words[13] >> 8;
    if (peak == RELAY_WAVE_EMPTY)
        return;
    unsigned i = batch->count;
    if (i == WAVE_WINDOWS)
        --i;
    batch->windows[i].first = words[12];
    batch->windows[i].next = words[6];
    batch->windows[i].peak = peak;
    batch->count = i + 1;
}
void relay_reply_frame(const volatile uint16_t *p)
{
    relay_files_reply(p);
    if (!p || (p[762] | ((u32)p[763] << 16)) != 0x524c5932)
        return;
    ++relay_control_replies;
    u32 words[14];
    for (unsigned i = 0; i < 14; ++i) {
        unsigned row = i < 8 ? 17 + i / 2 : 29 + (i - 8) / 2,
                 k = (0x1c + 0x54 * row + 0x44 + (i & 1) * 4) / 2;
        words[i] = p[k] | ((u32)p[k + 1] << 16);
    }
    unsigned check = (words[3] >> 24) | ((words[13] >> 16) & 0xff00);
    words[3] &= 0xffffff;
    words[13] &= 0xffffff;
    u32 hash = 0;
    for (unsigned i = 1; i < 14; ++i)
        hash = hash * 31 + words[i];
    if (((hash ^ (hash >> 16)) & 0xffff) != check) {
        ++relay_control_refused;
        return;
    }
    latest_read_offset = (words[2] >> 16) | ((words[4] & 0xff00) << 8);
    words[2] &= 0xffff;
    words[4] &= 0xffff00ff;
    collect_waveform(words);
    for (unsigned i = 0; i < 14; ++i)
        latest[i] = words[i];
    ++received;
}
static void tape_sound_tick(void);
static int tape_saved(void);
static void tape_file_failed(void);
static void share_result(unsigned t, unsigned error);
static int save_tape(unsigned t, unsigned hits, unsigned sensitivity);
static void tape_loaded(void);
static void publish_sound(unsigned t);
static unsigned recall_choice(unsigned key);
static void clear_tape(unsigned accepted);
void relay_ui_pass(void)
{
    static unsigned last_file_state, last_scan_progress;
    relay_files_tick();
    tape_sound_tick();
    unsigned progress = relay_files.action == RF_SCAN && relay_files.slot == scan_slot &&
                                track < 16 && scan_slot % 16 == track
                            ? relay_files.progress
                            : 0;
    if (progress != last_scan_progress) {
        last_scan_progress = progress;
        redraw = 1;
    }
    if (last_file_state != relay_files.state) {
        last_file_state = relay_files.state;
        redraw = 1;
        if (last_file_state == RF_SAVED && tape_saved())
            say("SAVE SOUND AGAIN");
        if (last_file_state == RF_LOADED)
            tape_loaded();
        if (last_file_state == RF_FAILED)
            tape_file_failed();
        if (last_file_state == RF_FAILED && relay_files.action != RF_SCAN)
            say(relay_files.error ? relay_files.error : "FILE FAILED");
        if (!relay_files.overview_frames && relay_files.action != RF_SCAN &&
            (last_file_state == RF_SAVED || last_file_state == RF_FAILED))
            scan_slot = 48;
    }
    if (notice) {
        if (track < 16)
            dk_ui_toast(dk_ui_core_handle(), notice);
        notice = 0;
    }
    if (seen == received)
        return;
    u32 sr = dkrt_irq_mask();
    int focused = track < 16 && (latest[4] & 255) == track;
    if (focused &&
        (status[4] != track || status[2] != latest[2] || status[5] != latest[5] ||
         (page != SRC_SETUP && status[6] != latest[6]) || ((status[7] ^ latest[7]) & 3) ||
         ((status[8] ^ latest[8]) & 7) || status[9] != latest[9] ||
         ((status[10] ^ latest[10]) & 1) || status[11] != latest[11] ||
         (page != SRC_SETUP && read_offset != latest_read_offset)))
        redraw = 1;
    if (focused)
        for (unsigned i = 0; i < 14; ++i)
            status[i] = latest[i];
    if (focused) {
        status[4] = track;
        read_offset = latest_read_offset;
    }
    seen = received;
    unsigned batch = wave_bank;
    wave_bank ^= 1;
    wave_batches[wave_bank].count = 0;
    int ack = count && queue[head].sequence == latest[1];
    unsigned ack_track = ack ? queue[head].track : 16;
    if (ack) {
        if (queue[head].operation == RT_SHARE)
            share_result(queue[head].track, latest[13] & 255);
        head = (head + 1) & 7;
        --count;
    }
    if (focused && !restoring_heads(track)) {
        struct Settings *s = settings + track;
        if (!status[5])
            s->write_offset = s->play_offset = UINT32_MAX;
        else
            fit_offsets(s, status[5]);
    }
    dkrt_irq_restore(sr);
    if (ack && pending_settings) {
        for (unsigned t = 0; t < 16; ++t) {
            if ((pending_settings & (1u << t)) && send_to(t, RT_SETTINGS, 0, 0)) {
                pending_settings &= ~(1u << t);
                break;
            }
        }
    }
    static const char *const errors[] = {
        "",      "RAM FULL",    "LANES FULL", "NO TAKE", "RECORDER BUSY",
        "LIMIT", "SET PAT LEN", "SAME TRACK"};
    unsigned error = status[13] & 255;
    if (focused && ack_track == track && error && error < 8) {
        static char detail[24];
        if (error == 1) {
            const char *prefix = "RAM FULL ";
            unsigned i = 0;
            while (prefix[i]) {
                detail[i] = prefix[i];
                ++i;
            }
            num(detail + i, status[3] / 48000);
            while (detail[i])
                ++i;
            detail[i++] = 's';
            detail[i] = 0;
            say(detail);
        } else if (error == 4 && (status[2] & 15)) {
            unsigned writer = 1 + (status[2] >> 8);
            static char owner[] = "REC ON T00";
            owner[8] = '0' + writer / 10;
            owner[9] = '0' + writer % 10;
            say(owner);
        } else
            say(errors[error]);
    }
    if (stop_pending && send_to(0, RT_TRANSPORT_STOP, 0, 0))
        stop_pending = 0;
    if (view_pending && track < 16 && send(RT_VIEW, 0, 0))
        view_pending = 0;
    refresh_launch();
    if (focused) {
        preview_waveform(&wave_batches[batch]);
        refresh_waveform();
    }
}
int rtm_is_type(unsigned type)
{
    /* the machine rows of core/rows' table rows_info: words M_FIRST 5, M_COUNT 6, M_ROWS 3, M_ROW_SIZE 4, and O_NAME 18 the name's offset in a row */
    unsigned first = rows_info[5];
    if (type < first || type - first >= rows_info[6])
        return 0;
    const char *n =
        *(const char **)(uintptr_t)(rows_info[3] + rows_info[4] * (type - first) + rows_info[18]);
    return n && n[0] == 'R' && n[1] == 'E' && n[2] == 'L' && n[3] == 'A' && n[4] == 'Y' && !n[5];
}
#define RELAY_MOD_DECLARE(registry, word, half) extern const u8 registry;
RELAY_MOD_TARGETS(RELAY_MOD_DECLARE)
#undef RELAY_MOD_DECLARE

#define RELAY_MOD_LOW 0
#define RELAY_MOD_HIGH 1
#define RELAY_MOD_MIRROR(registry, word, half) (2 * (word) + (half) - RELAY_MOD_FRAME_FIRST),
static const u8 mod_mirrors[] = {RELAY_MOD_TARGETS(RELAY_MOD_MIRROR)};
#undef RELAY_MOD_MIRROR
#undef RELAY_MOD_HIGH
#undef RELAY_MOD_LOW

u32 rtm_mod_param(u32 type, u32 mirror)
{
    // the registry codes of the params entries (RT_VALUE: the symbol's address in the image, the image table's word in the service)
#define RELAY_MOD_DESCRIPTOR(registry, word, half) RT_VALUE(registry),
    const u32 descriptors[] = {RELAY_MOD_TARGETS(RELAY_MOD_DESCRIPTOR)};
#undef RELAY_MOD_DESCRIPTOR
    if (!rtm_is_type(type))
        return UINT32_MAX;
    for (unsigned i = 0; i < sizeof mod_mirrors / sizeof mod_mirrors[0]; ++i)
        if (mirror == mod_mirrors[i])
            return descriptors[i];
    return mirror == 29 || mirror == 30 ? 0 : UINT32_MAX;
}
int rtm_mod_carrier(u32 type)
{
    return type == relay_type && rtm_is_type(type);
}
static u32 sent_launch;
static volatile u32 need_sound;
extern int ip_refresh_machine_track(u32 track, u32 type);
static void refresh_launch(void)
{
    static unsigned prepared;
    unsigned need = need_sound;
    prepared &= need;
    unsigned missing = need & ~prepared;
    if (!missing || !relay_type)
        return;
    for (unsigned t = 0; t < 16; ++t)
        if ((missing & (1u << t)) && ip_refresh_machine_track(t, relay_type))
            prepared |= 1u << t;
}
static uint16_t gate_frame[0x401];
static unsigned continuous;

// The stock frame driver consumes the returned frame synchronously. Keep its
// source intact: the sequencer reuses it, including while step recording.
static const uint16_t *project_gate(const uint16_t *src, unsigned rising)
{
    unsigned owned = 0;
    for (unsigned t = 0; t < 16; ++t)
        if (src[0x4a + t] == relay_type)
            owned |= 1u << t;
    unsigned inject = rising & owned;
    need_sound = rising & ~inject;
    sent_launch |= inject;
    continuous |= inject;
    unsigned release = continuous & owned & src[0x12];
    unsigned velocity = inject | (continuous & owned & src[0x11]);
    if (!(velocity | release))
        return src;
    for (unsigned i = 0; i < 0x401; ++i)
        ((volatile uint16_t *)gate_frame)[i] = src[i];
    gate_frame[0x11] |= inject;
    gate_frame[0x12] &= ~(inject | release);
    for (unsigned t = 0; t < 16; ++t)
        if (velocity & (1u << t))
            gate_frame[0x1a + t] = 127u << 8;
    return gate_frame;
}
const uint16_t *rtm_gate_frame(const uint16_t *src)
{
    unsigned want = latest[7] >> 16, rising = want & ~sent_launch;
    sent_launch &= want;
    need_sound &= want;
    // A tape launch has no physical key to release. Its carrier
    // stays at full velocity on subsequent note edges until the motor stops.
    continuous &= latest[4] >> 16;
    if (!src || src[0x15] || !(rising | (continuous & (src[0x11] | src[0x12]))) || !relay_type ||
        !rtm_is_type(relay_type))
        return src;
    return project_gate(src, rising);
}
static void leave(int changed_track)
{
    notice = 0;
    if (changed_track || confirm == CONFIRM_CLEAR)
        confirm = 0;
    held = focused_encoders = 0;
    rate_gesture = RATE_RELEASED;
    for (unsigned i = 0; i < 8; ++i)
        travel[i] = 0;
}
static const struct RelayOverview *current_wave(void)
{
    if (track >= 16 || status[4] != track)
        return 0;
    return rtm_wave(track, status[9], status[5]);
}
static unsigned wave_reference(unsigned reference, uint16_t wave)
{
    int down = 128 - (int)(wave & 255), up = (int)(wave >> 8) - 128;
    int peak = down > up ? down : up;
    return peak > (int)reference ? (unsigned)peak : reference;
}
static void print_window(const volatile struct WaveWindow *window, unsigned span)
{
    unsigned first = window->first % span, next = window->next % span;
    unsigned reverse = (next + span - first) % span > span / 2;
    /* The next head position is exclusive. A nonempty window returning
     * exactly to its start has written a full lap. */
    unsigned last = reverse ? (next + 1) % span : (next ? next - 1 : span - 1);
    unsigned end = (span - 1) * RELAY_WAVE_BINS / live_frames;
    unsigned bin = first * RELAY_WAVE_BINS / live_frames;
    unsigned stop = last * RELAY_WAVE_BINS / live_frames;
    unsigned join = span == live_span && first == live_next && bin == live_bin;
    if (first == next) {
        bin = 0;
        stop = end;
        join = 0;
    } else if (!end && (reverse ? next > first || first == span - 1 : next < first || !first))
        join = 0; // A very short LEN can wrap inside a single bin.
    uint16_t wave = window->peak;
    live_reference = wave_reference(live_reference, wave);
    for (;;) {
        /* Only adjacent windows within the same visit to a bin share
         * extrema. A new pass replaces the tape, including silent writes. */
        uint16_t peak = join ? relay_wave_join(live_peaks[bin], wave) : wave;
        if (peak != live_peaks[bin]) {
            live_peaks[bin] = peak;
            if (page != SRC_SETUP)
                redraw = 1;
        }
        if (bin == stop)
            break;
        join = 0;
        if (reverse)
            bin = bin ? bin - 1 : end;
        else
            bin = bin == end ? 0 : bin + 1;
    }
    live_span = first == next ? 0 : span;
    live_bin = stop;
    live_next = next;
}
static void preview_waveform(const volatile struct WaveBatch *batch)
{
    unsigned mode = status[2] & 31, length = status[5], revision = status[9];
    if ((status[2] >> 8) != track || (mode != 1 && mode != 2) || !length) {
        if (live_track == track && revision == live_revision)
            live_track = 16;
        return;
    }
    if (live_track != track || live_frames != length || live_revision != revision ||
        live_mode != mode) {
        if (live_track != track || live_frames != length || live_revision + 1 != revision ||
            mode != 2)
            live_reference = 4;
        const struct RelayOverview *base = mode == 2 ? current_wave() : 0;
        live_span = 0;
        for (unsigned i = 0; base && i < RELAY_WAVE_BINS; ++i)
            live_reference = wave_reference(live_reference, base->peaks[i]);
        for (unsigned i = 0; i < RELAY_WAVE_BINS; ++i)
            ((volatile uint16_t *)live_peaks)[i] = RELAY_WAVE_EMPTY;
        live_track = track;
        live_frames = length;
        live_revision = revision;
        live_mode = mode;
    }
    unsigned span = loop_frames(length, current_loop_q16());
    for (unsigned i = 0; i < batch->count; ++i)
        print_window(&batch->windows[i], span);
}
static void refresh_waveform(void)
{
    if (track >= 16 || !seen || status[4] != track || !status[5])
        return;
    if ((status[2] & 15) && (status[2] >> 8) == track)
        return;
    if (current_wave())
        return;
    if (track == scan_slot && scan_revision == status[9] && relay_files.action == RF_SCAN &&
        (relay_files.state == RF_WORK || relay_files.state == RF_FAILED))
        return;
    if (relay_files.state == RF_WORK && relay_files.action != RF_SCAN)
        return;
    if (!relay_file_start(RF_SCAN, track, track, 1, 0, 1))
        return;
    scan_slot = track;
    scan_revision = status[9];
}
static unsigned clamp(int x, unsigned hi)
{
    return x < 0 ? 0 : (unsigned)x > hi ? hi : (unsigned)x;
}
/* Keep the original linear gain for older Sounds and readers. Code zero uses it verbatim. */
static const u8 gain_percent[] = {0,  13, 14, 16, 18, 20, 22, 25, 28, 32,
                                  35, 40, 45, 50, 56, 63, 71, 79, 89, 100};
enum { GAIN_UNITY = sizeof(gain_percent) - 1 };
static unsigned gain_step(const struct Settings *s)
{
    if (s->gain_db_code || !s->gain)
        return s->gain_db_code;
    unsigned i = 1;
    while (i < GAIN_UNITY && s->gain * 2 >= (unsigned)gain_percent[i] + gain_percent[i + 1])
        ++i;
    return i;
}
/* Only RT_SETTINGS uses this copy. Never touch arm, head positions, LEN,
 * tape commands or the Sound being saved. Give scenes the same coalescing
 * and retry rules as knob turns without changing the focused track. */
static void scene_settings(struct Settings *out, unsigned t)
{
    const int8_t *d = scene_offsets[t];
    *out = settings[t];
    int rate = d[0] * 2 * RATE_LIMIT;
    out->rate =
        (int)clamp(out->rate + RATE_LIMIT + (rate + (rate < 0 ? -63 : 63)) / 127, 2 * RATE_LIMIT) -
        RATE_LIMIT;
    out->feedback = clamp((int)out->feedback + (d[1] * 100 + (d[1] < 0 ? -63 : 63)) / 127, 100);
    out->mix = clamp((int)out->mix + (d[2] * 100 + (d[2] < 0 ? -63 : 63)) / 127, 100);
    out->tone = clamp((int)out->tone + (d[4] * 100 + (d[4] < 0 ? -63 : 63)) / 127, 100);
    if (d[3]) {
        unsigned step = clamp((int)gain_step(out) +
                                  (d[3] * (int)RT_GAIN_DB_STEPS + (d[3] < 0 ? -63 : 63)) / 127,
                              RT_GAIN_DB_STEPS);
        out->gain_db_code = step;
        out->gain = gain_percent[step > GAIN_UNITY ? GAIN_UNITY : step];
    }
}
int32_t relay_scene_value(u32 t, u32 param)
{
    if (t >= 16 || !initialized || !relay_type || !(mod_ready & (1u << t)) ||
        !ip_current_machine_sound(t, relay_type))
        return -1;
    const struct Settings *s = &settings[t];
    if (param == 0)
        return ((s->rate + RATE_LIMIT) * 127 + RATE_LIMIT) / (2 * RATE_LIMIT);
    if (param == 1)
        return (s->feedback * 127 + 50) / 100;
    if (param == 2)
        return (s->mix * 127 + 50) / 100;
    if (param == 3)
        return (gain_step(s) * 127 + RT_GAIN_DB_STEPS / 2) / RT_GAIN_DB_STEPS;
    if (param == 4)
        return (s->tone * 127 + 50) / 100;
    return -1;
}
void relay_scene_apply(u32 t, const int8_t *d)
{
    if (t >= 16)
        return;
    unsigned changed = 0, active = 0, bit = 1u << t;
    for (unsigned i = 0; i < 5; i++) {
        changed |= scene_offsets[t][i] != d[i];
        scene_offsets[t][i] = d[i];
        active |= d[i] != 0;
    }
    scene_mask = (scene_mask & ~bit) | (active << t);
    if (!changed || !initialized || !relay_type || !ip_current_machine_sound(t, relay_type))
        return;
    if (send_to(t, RT_SETTINGS, 0, 0))
        pending_settings &= ~bit;
    else
        pending_settings |= bit;
}
static const char *gain_text(char *out, const struct Settings *s)
{
    if (!s->gain_db_code && !s->gain)
        return "MUTE";
    static const int8_t quiet_db[] = {0,   -40, -34, -30, -28, -26, -24,
                                      -23, -22, -21, -20, -19, -18};
    int db = !s->gain_db_code && s->gain < sizeof(quiet_db) ? quiet_db[s->gain]
                                                            : (int)gain_step(s) - GAIN_UNITY;
    char *p = out;
    if (db)
        *p++ = db < 0 ? '-' : '+';
    num(p, db < 0 ? -db : db);
    while (*p)
        ++p;
    *p++ = 'd';
    *p++ = 'B';
    *p = 0;
    return out;
}
static int route_ok(unsigned destination, unsigned input);
static unsigned grid(void)
{
    unsigned n = status[4] == track && status[5] ? status[11] >> 8 : 0;
    if (!n)
        n = pp_record_steps();
    return n ? n : 1;
}
static void set_cue(unsigned enc, unsigned fraction)
{
    struct Settings *s = settings + track;
    if (s->cue[enc - 5] == fraction || !send(enc == 5 ? RT_SEEK_WRITE : RT_SEEK_READ, fraction, 0))
        return;
    s->cue[enc - 5] = fraction;
    if (enc == 5)
        s->write_offset = UINT32_MAX;
    else
        s->play_offset = UINT32_MAX;
    publish_sound(track);
    redraw = 1;
}
// C sets a direction, E toggles. The latch survives a closed writer and STOP.
static void set_write(unsigned wanted)
{
    struct Settings *s = settings + track;
    if (s->armed == wanted)
        return;
    if (wanted && !s->throw_mode) {
        // Only one RESET can own the next PLAY. Idle THROW tracks wait for a note.
        for (unsigned t = 0; t < 16; ++t) {
            if (t != track && ((settings[t].armed && !settings[t].throw_mode) ||
                               ((status[2] & 15) && (status[2] >> 8) == t))) {
                say("RECORDER BUSY");
                return;
            }
        }
    }
    s->armed = wanted;
    send(RT_SETTINGS, 0, 0);
    redraw = 1;
}
static void turn(unsigned enc, int delta)
{
    if (enc > 8 || !enc || confirm)
        return;
    if (enc == 2 && delta && rate_gesture == RATE_HELD && page != SRC_SETUP)
        rate_gesture = RATE_TURNED;
    struct Settings *s = settings + track;
    int *t = &travel[enc - 1];
    *t += delta;
    delta = *t / 2;
    *t -= delta * 2;
    if (!delta)
        return;
    if (enc == 1 && page != SRC_SETUP) {
        int input = clamp((int)s->input + delta, RT_INPUT_MAIN);
        if (input == (int)track + 3)
            input += delta < 0 ? -1 : 1;
        if (!route_ok(track, input))
            return;
        s->input = input;
    } else if (enc == 1) {
        unsigned step = gain_step(s);
        if (!s->gain_db_code && s->gain && s->gain < gain_percent[1] && delta > 0)
            step = 0;
        step = clamp((int)step + delta, RT_GAIN_DB_STEPS);
        s->gain_db_code = step;
        s->gain = gain_percent[step > GAIN_UNITY ? GAIN_UNITY : step];
    } else if (enc == 2 && page == SRC_SETUP) {
        unsigned mode = delta > 0;
        if (mode == s->throw_mode)
            return;
        if (writing_here()) {
            say("END WRITE FIRST");
            return;
        }
        s->armed = s->throw_mode = mode;
    } else if (enc == 2) {
        int fine = rate_gesture == RATE_TURNED;
        int rate =
            (int)clamp(s->rate + RATE_LIMIT + delta * (fine ? 1 : 10), 2 * RATE_LIMIT) - RATE_LIMIT;
        if (!fine) {
            static const int stops[] = {-RATE_ONE, -RATE_ONE / 2, 0, RATE_ONE / 2, RATE_ONE};
            for (unsigned i = 0; i < 5; ++i) {
                int stop = stops[delta > 0 ? i : 4 - i];
                if ((delta > 0 && s->rate < stop && rate > stop) ||
                    (delta < 0 && s->rate > stop && rate < stop)) {
                    rate = stop;
                    break;
                }
            }
        }
        s->rate = rate;
    } else if (enc == 3) {
        set_write(delta > 0);
        return;
    } else if (enc == 4) {
        unsigned *value = page == SRC_SETUP ? &s->tone : &s->feedback;
        *value = clamp((int)*value + delta, 100);
    } else if (enc == 5 || enc == 6) {
        if (status[4] == track && status[5]) {
            unsigned fraction = current_loop_q16();
            unsigned steps = loop_steps(grid(), fraction);
            unsigned length = loop_frames(status[5], fraction);
            int ticks = delta % (int)steps;
            unsigned n = ticks < 0 ? -ticks : ticks;
            int frames = (length / steps) * n + ((length % steps) * n + steps / 2) / steps;
            int shift = ticks < 0 ? -frames : frames;
            if (shift && send(enc == 5 ? RT_SEEK_WRITE : RT_SEEK_READ, shift, length)) {
                unsigned *offset = enc == 5 ? &s->write_offset : &s->play_offset;
                unsigned origin = enc == 5 ? status[5] : loop_frames(status[5], s->loop_q16);
                int pos = (int)(offset_frames(*offset, s->cue[enc - 5], origin) % length) + shift;
                *offset = (pos + (int)length) % (int)length;
                s->cue[enc - 5] = cue_fraction(*offset, origin);
                publish_sound(track);
                redraw = 1;
            }
        } else {
            // WRITE stays in pattern coordinates, even when THROW limits its travel to LEN.
            int pattern = grid(), loop = loop_steps(pattern, s->loop_q16);
            int units = enc == 5 ? pattern : loop;
            int step = (s->cue[enc - 5] * units + 32768) >> 16;
            if (step >= loop)
                step = 0;
            int next = (step + delta % loop + loop) % loop;
            set_cue(enc, (next * 65536 + units / 2) / units);
        }
        return;
    } else if (enc == 7 && page != SRC_SETUP) {
        unsigned steps = grid();
        unsigned step = clamp((int)loop_steps(steps, s->loop_q16) + delta, steps);
        if (!step)
            step = 1;
        unsigned length = step == steps ? 0 : (step * 65536 + steps / 2) / steps;
        if (s->loop_q16 == length)
            return;
        s->loop_q16 = length;
        if (status[4] == track && status[5]) {
            fit_offsets(s, status[5]);
            s->cue[0] = cue_fraction(s->write_offset, status[5]);
            s->cue[1] = cue_fraction(s->play_offset, loop_frames(status[5], length));
        }
        redraw = 1;
    } else if (enc == 8)
        s->mix = clamp((int)s->mix + delta, 100);
    else
        return;
    send(RT_SETTINGS, 0, 0);
    publish_sound(track);
}
/* A push and turn is a fine edit. A push and release with no turn resets to unity. */
static void rate_key(unsigned flags)
{
    if (flags & FXV_PRESS) {
        rate_gesture = RATE_HELD;
        travel[1] = 0;
        redraw = 1;
    } else if (flags & FXV_RELEASE) {
        int reset = rate_gesture == RATE_HELD && !confirm;
        if (rate_gesture)
            redraw = 1;
        rate_gesture = RATE_RELEASED;
        travel[1] = 0;
        if (reset && settings[track].rate != RATE_ONE) {
            settings[track].rate = RATE_ONE;
            send(RT_SETTINGS, 0, 0);
            publish_sound(track);
        }
    }
}
static void press(unsigned key)
{
    if (confirm == CONFIRM_CLEAR) {
        if (key == 10 || key == 12 || key == 47) {
            confirm = 0;
            redraw = 1;
            if (key == 10)
                clear_tape(1);
        }
        return;
    }
    if (confirm) {
        recall_choice(key);
        return;
    }
    if (key == 45)
        set_write(!settings[track].armed);
    else if (key == 46 && status[4] == track && status[5]) {
        if (send(RT_HOME_READ, 0, loop_frames(status[5], current_loop_q16()))) {
            settings[track].play_offset = 0;
            settings[track].cue[1] = 0;
            publish_sound(track);
            redraw = 1;
        }
    } else if (key == 46)
        set_cue(6, 0);
    else if (key == 47 && page == SRC_SETUP)
        clear_tape(0);
}
static int route_ok(unsigned destination, unsigned input)
{
    unsigned visited = 1u << destination;
    while (input >= 3 && input < 19) {
        unsigned source = input - 3;
        if (visited & (1u << source)) {
            say("CIRCULAR INPUT");
            return 0;
        }
        if (!ip_current_machine_sound(source, relay_type))
            break;
        visited |= 1u << source;
        input = settings[source].input;
    }
    return 1;
}
static void num(char *s, unsigned n)
{
    char rev[10];
    unsigned i = 0;
    do {
        rev[i++] = '0' + n % 10;
        n /= 10;
    } while (n);
    while (i)
        *s++ = rev[--i];
    *s = 0;
}
static int wave_height(unsigned level, unsigned gain)
{
    int sample = (int)level - 128;
    unsigned amplitude = (unsigned)(sample < 0 ? -sample : sample);
    int height = (int)((amplitude * gain + 128) >> 8);
    return sample < 0 ? height : -height;
}
/* Draw a five-pixel pointer with a dark edge so it survives a full-scale peak or an end flag. */
static void head_marker(u8 *b, int x, int y, int direction)
{
    for (int half = 2; half >= 0; --half, y += direction) {
        fxv_box(b, x - half - 1, y, 2 * half + 3, 1, 0);
        fxv_box(b, x - half, y, 2 * half + 1, 1, 1);
    }
}
static void draw_waveform(u8 *b, const struct RelayOverview *overview, unsigned live,
                          unsigned total, unsigned span, unsigned write, unsigned read)
{
    /* Stock waveform boundaries and centre line. The pointers sit between the controls and tape. */
    enum { left = 26, cols = 95, top = 26, bottom = 54, middle = 39 };
    fxv_box(b, left - 1, middle, cols + 2, 1, 1);
    for (int y = top; y <= bottom; y += 2) {
        fxv_box(b, left - 1, y, 1, 1, 1);
        fxv_box(b, left + cols, y, 1, 1, 1);
    }
    fxv_box(b, left - 1, top + 1, 2, 1, 1);
    fxv_box(b, left + cols - 1, top + 1, 2, 1, 1);
    // One step of a long pattern can occupy less than a single pixel.
    // Keep at least a quarter of the timeline for the active loop.
    unsigned bins = RELAY_WAVE_BINS;
    /* Hold the recording scale through overdubs and the completed scan.
     * Rescaling each redraw makes uniform feedback decay look constant. */
    unsigned reference = live_track == track && live_frames == total &&
                                 (live || (overview && live_revision + 1 == status[9]))
                             ? live_reference
                             : 4;
    if (span && span < total / 4) {
        unsigned visible = 4 * span;
        bins = (visible * RELAY_WAVE_BINS + total - 1) / total;
        total = visible;
    }
    uint16_t columns[cols];
    /* Enlarge quiet tape by up to 32x, then scale to the strongest visible peak. */
    for (unsigned col = 0; col < (unsigned)cols; ++col) {
        unsigned bin = col * bins / cols, end = (col + 1) * bins / cols;
        if (end == bin)
            ++end; // Repeat a bin when the magnified overview is coarser than the OLED.
        uint16_t wave = RELAY_WAVE_EMPTY;
        for (; bin < end; ++bin) {
            uint16_t peak = live ? live_peaks[bin] : RELAY_WAVE_EMPTY;
            if (peak == RELAY_WAVE_EMPTY && overview)
                peak = overview->peaks[bin];
            wave = relay_wave_join(wave, peak);
        }
        if (wave == RELAY_WAVE_EMPTY)
            wave = RELAY_WAVE_SILENT;
        columns[col] = wave;
        reference = wave_reference(reference, wave);
    }
    unsigned gain = (((middle - top - 1) << 8) + reference / 2) / reference;
    for (unsigned col = 0; col < (unsigned)cols; ++col) {
        int high = wave_height(columns[col] >> 8, gain);
        int low = wave_height(columns[col] & 255, gain);
        if (low >= bottom - middle)
            low = bottom - middle - 1;
        fxv_box(b, left + col, middle + high, 1, low - high + 1, 1);
    }
    if (!span)
        return;
    if (span < total) {
        unsigned end = left + span * cols / total;
        for (int y = top; y <= bottom; y += 2)
            fxv_box(b, end, y, 1, 1, -1);
    }
    unsigned head = left + write * cols / total;
    unsigned playback = left + read * cols / total;
    head_marker(b, head, top - 2, 1);
    head_marker(b, playback, bottom + 1, -1);
}
static void time_text(char *text, unsigned frames)
{
    unsigned tenths = frames / 4800;
    num(text, tenths / 10);
    while (*text)
        ++text;
    *text++ = '.';
    *text++ = '0' + tenths % 10;
    *text = 0;
}
/* With SRC held the stock help bubble names the machine and the sample in the header ("ONE: 1-sine220"); a RELAY track's
 * says "RLY:" and has no sample: the tape stands where the sample's name would. The bubble (HelpBubbleView) clears its bar,
 * writes its text in its own font (+0x9c) at y 0x42 minus its height (+0xa4: it slides in, 10 when it is all in) and
 * inverts the bar; the tape's text is written the same way beside it. */
/* "RLY: " ends at x 40: the stock leaves six pixels from the colon to the name, as in "ONE: 1-sine220" */
enum { HEADER_NAME_X = 41, HELP_FONT = 0x9c, HELP_HEIGHT = 0xa4 };
static char header_text[16];
static unsigned header_frame;
static void header_tape(u8 *help, u8 *b, const char *text)
{
    int height = *(int32_t *)(help + HELP_HEIGHT);
    if (height <= 0)
        return;
    if (height > 10)
        height = 10;
    fxv_box(b, HEADER_NAME_X, 0, 128 - HEADER_NAME_X, height, 0);
    dk_fw_text_draw(b, *(u8 **)(help + HELP_FONT), HEADER_NAME_X, 0x42 - height,
                    128 - HEADER_NAME_X, text);
    fxv_box(b, HEADER_NAME_X, 0, 128 - HEADER_NAME_X, height, -1);
}
/* The stock waveform page's small widget frame: 21 by 9 with rounded corners, rows 13 to 21, centred at X. */
static void compact_box(u8 *b, int x)
{
    fxv_box(b, x - 9, 13, 19, 1, 1);
    fxv_box(b, x - 9, 21, 19, 1, 1);
    fxv_box(b, x - 10, 14, 1, 7, 1);
    fxv_box(b, x + 10, 14, 1, 7, 1);
}
static void transport_mark(u8 *b, unsigned writing, unsigned waiting)
{
    int x = 82, y = 17;
    if (writing) {
        fxv_box(b, x + 2, y, 3, 7, 1);
        fxv_box(b, x + 1, y + 1, 5, 5, 1);
        fxv_box(b, x, y + 2, 7, 3, 1);
        if (waiting)
            fxv_box(b, x + 2, y + 2, 3, 3, 0);
    } else if (status[7] & 2) {
        for (int i = 0; i < 4; ++i)
            fxv_box(b, x + 1 + i, y + i, 1, 7 - 2 * i, 1);
    } else {
        fxv_box(b, x + 1, y + 1, 5, 5, 1);
    }
}
/* Empty tape has no audio motor. Preview the cued heads against the playing
 * master step, interpolating between its boundaries using the audio block clock.
 * No tape allocation, recording command or change to the saved cues is involved. */
static int blank_travel(unsigned frames, int rate)
{
    if (!rate || !(status[7] & 2))
        return 0;
    u32 sr = dkrt_irq_mask();
    unsigned flags = pp_position[5], step = pp_position[7], steps = pp_position[8];
    unsigned blocks = pp_position[12] - pp_position[10];
    dkrt_irq_restore(sr);
    if ((flags & 3) != 3 || !steps || steps > 1024 || step >= steps || frames < steps)
        return 0;
    unsigned per_step = frames / steps;
    // 32 frames per block, 1024 subdivisions per step. Stop at the next boundary.
    unsigned sub = blocks > (per_step - 1) / 32 ? 1023 : blocks * 32768 / per_step;
    int phase = ((step * 1024 + sub) << 6) / steps;
    return phase * rate / RATE_ONE;
}
static unsigned preview_head(int cue, int travel, int span)
{
    int head = (cue + travel) % span;
    return head < 0 ? head + span : head;
}
static void draw(u8 *view, u8 *b, unsigned values)
{
    const struct Settings *s = settings + track;
    unsigned setup = page == SRC_SETUP;
    unsigned writing = writing_here();
    unsigned total = status[4] == track ? status[5] : 0, span = loop_frames(total, s->loop_q16);
    unsigned write = span ? status[6] % span : 0, read = span ? (write + read_offset) % span : 0;
    unsigned planned = total ? 0 : pp_record_frames(0);
    unsigned limit = s->loop_q16 ? s->loop_q16 : 65536;
    unsigned write_cue = s->cue[0] < limit ? s->cue[0] : 0;
    unsigned write_offset = span ? offset_frames(s->write_offset, s->cue[0], total) % span
                                 : fraction_frames(planned, write_cue);
    unsigned play_offset = span ? offset_frames(s->play_offset, s->cue[1], span) % span
                                : fraction_frames(loop_frames(planned, s->loop_q16), s->cue[1]);
    unsigned steps = grid(), length = loop_steps(steps, s->loop_q16);
    char rate[7], feedback[4], mix[4], gain[8], len[8], write_at[8], read_at[8];
    unsigned return_knob = setup ? s->tone : s->feedback;
    const char *trigger = s->throw_mode ? "THROW" : "RESET";
    unsigned admitting = writing && s->throw_mode && (status[11] & 2);
    const char *transport = status[7] & 2 ? "PLAY" : "STOP";
    if (writing)
        transport = admitting ? "IN" : (status[2] & 16) ? "ARMED" : "REC";
    else if (s->armed)
        transport = "ARMED";
    const char *const labels[8] = {setup ? "GAIN" : "INPT",
                                   setup ? "TRIG" : "RATE",
                                   transport,
                                   setup ? "TONE" : "FDBK",
                                   "WRITE",
                                   "HOME",
                                   setup ? "CLEAR" : "LEN",
                                   "MIX"};
    unsigned speed = s->rate < 0 ? -s->rate : s->rate;
    rate[0] = s->rate < 0 ? '-' : '+';
    rate[1] = '0' + speed / RATE_ONE;
    rate[2] = '.';
    rate[3] = '0' + speed / 100 % 10;
    rate[4] = '0' + speed / 10 % 10;
    rate[5] = rate_gesture || speed % 10 ? '0' + speed % 10 : 0;
    rate[6] = 0;
    num(feedback, return_knob);
    num(mix, s->mix);
    num(len, length);
    time_text(write_at, write_offset);
    time_text(read_at, play_offset);
    const char *input = inputs[s->input];
    const char *const shown[8] = {setup ? gain_text(gain, s) : input,
                                  setup ? trigger : rate,
                                  transport,
                                  setup && s->tone == 100 ? "OPEN" : feedback,
                                  span || planned ? write_at : "-",
                                  span || planned ? read_at : "-",
                                  setup ? "CLEAR" : len,
                                  mix};

    /* Keep the native header, track column and page indicators. */
    fxv_box(b, 16, 10, 108, 54, 0);
    if (setup) {
        transport_mark(b, writing || s->armed,
                       !writing || (status[2] & 16) || (s->throw_mode && !admitting));
        ip_src_draw_rotary(view, b, 0, gain_step(s) * 127 / RT_GAIN_DB_STEPS);
        ip_src_draw_rotary(view, b, 3, s->tone * 127 / 100);
        ip_src_draw_rotary(view, b, 4, span ? write_offset * 127 / span : write_cue * 127 / limit);
        ip_src_draw_rotary(view, b, 5, span ? play_offset * 127 / span : s->cue[1] * 127u >> 16);
        ip_src_draw_rotary(view, b, 7, s->mix * 127 / 100);
        fxv_text(b, 59, 18, trigger, 1);
        if (total) {
            fxv_box(b, 84, 44, 3, 1, 1);
            fxv_box(b, 81, 45, 9, 1, 1);
            fxv_box(b, 82, 47, 7, 6, 1);
            fxv_box(b, 84, 48, 1, 3, 0);
            fxv_box(b, 86, 48, 1, 3, 0);
        } else
            fxv_box(b, 83, 49, 5, 1, 1);
    } else {
        fxv_text(b, 85, 15, transport, 1);
        if (values & 1) {
            fxv_text(b, 33, 15, input, 1);
        } else {
            compact_box(b, 33);
            fxv_text(b, 33, 15, s->input < 3 ? input + 4 : input, 1);
        }
        if (rate_gesture || (values & (1u << 1))) {
            fxv_text(b, 59, 15, rate, 1);
        } else {
            fxv_box(b, 49, 17, 21, 1, 1);
            fxv_box(b, 59, 15, 1, 5, 1);
            fxv_box(b, 49 + (s->rate + RATE_LIMIT) * 18 / (2 * RATE_LIMIT), 14, 3, 7, 1);
        }
        compact_box(b, 111);
        if (values & 8)
            fxv_text(b, 111, 15, shown[3], 1);
        else
            fxv_box(b, 103, 16, (int)(return_knob * 15 / 100), 3, 1);
    }
    for (unsigned i = setup ? 0 : 4; i < 8; ++i) {
        int x = 33 + (i % 4) * 26;
        unsigned show = (values & (1u << i)) || (i == 1 && rate_gesture);
        if (setup && i == 1)
            show = 0; /* The selected trig mode already sits above its caption. */
        fxv_text(b, x, i >= 4 ? 58 : 30, show ? shown[i] : labels[i], 1);
    }
    if (!setup) {
        const struct RelayOverview *o = current_wave();
        unsigned live =
            live_track == track && live_frames == total &&
            ((writing && live_revision == status[9]) || (!o && live_revision + 1 == status[9]));
        if (!o && live && live_mode == 2)
            o = rtm_wave(track, live_revision, live_frames);
        if (!o && !live)
            o = rtm_wave_pending(track, status[9], total);
        if (planned && s->throw_mode) {
            // The DSP clocks the blank loop at the effective rate. Its phase
            // survives pattern wraps even when LEN does not divide the pattern.
            unsigned loop = loop_frames(planned, s->loop_q16);
            unsigned phase = (status[7] & 2) ? status[6] : 0;
            draw_waveform(b, 0, 0, planned, loop, (write_offset + phase) % loop,
                          (play_offset + phase) % loop);
        } else if (planned) {
            int travel = blank_travel(planned, s->rate);
            unsigned reader = fraction_frames(limit, s->cue[1]);
            draw_waveform(b, 0, 0, 65536, limit, preview_head(write_cue, travel, limit),
                          preview_head(reader, travel, limit));
        } else
            draw_waveform(b, o, live, total, span, write, read);
    }

    if (confirm == CONFIRM_CLEAR) {
        char prompt[] = "CLEAR T00? Y/N";
        prompt[7] = '0' + (track + 1) / 10;
        prompt[8] = '0' + (track + 1) % 10;
        fxv_text(b, 70, 35, prompt, 0);
    } else if (confirm >= RECALL_CANCEL) {
        static const char *const choices[] = {"CANCEL? YES", "SAVE? YES", "DISCARD? YES"};
        fxv_text(b, 70, setup ? 35 : 33, choices[confirm - RECALL_CANCEL], 0);
    }
    /* SRC held: the tape in the header where a sample's name would stand, its track and length ("T13 4.2 S"). The help view
     * draws the header after this page: it is painted there (rtm_help_draw), in the same frame. */
    header_frame = values == 255;
    if (header_frame) {
        char *tape = header_text, *o = tape;
        *o++ = 'T';
        *o++ = (char)('0' + (track + 1) / 10);
        *o++ = (char)('0' + (track + 1) % 10);
        *o++ = ' ';
        if (span) {
            time_text(o, span);
            while (*o)
                ++o;
            *o++ = ' ';
            *o++ = 'S';
        } else
            for (const char *e = "EMPTY"; *e;)
                *o++ = *e++;
        *o = 0;
    }
}
/* core/fxview, after the stock help view HELP has drawn: the tape's text of the frame the SRC page drew with SRC held, once. */
void rtm_help_draw(u8 *help, u8 *bitmap)
{
    if (header_frame && track < 16)
        header_tape(help, bitmap, header_text);
    header_frame = 0;
}
static void initialize_settings(void)
{
    if (!initialized) {
        for (unsigned n = 0; n < 16; ++n) {
            settings[n].sensitivity = 4;
            settings[n].rate = RATE_ONE;
            settings[n].gain = settings[n].feedback = settings[n].mix = 100;
            settings[n].spacing = 65536;
            settings[n].tone = 100;
        }
        initialized = 1;
    }
}
/* Each recently turned encoder follows the stock value timer for its own cell. */
static unsigned visible_values(u8 *view)
{
    if (view[0x190])
        return 255;
    for (unsigned i = 0; i < 8; ++i) {
        unsigned bit = 1u << i;
        if ((focused_encoders & bit) && !ip_src_focus_active(view + 0x94, i))
            focused_encoders &= ~bit;
    }
    return focused_encoders;
}
int rtm_src(u8 *view, unsigned action, u8 *data)
{
    initialize_settings();
    unsigned type = rtm_type(view), t = rtm_track(*(u32 *)(view + 0x74));
    if (!rtm_is_type(type) || t >= 16 || action == 4) {
        if (track < 16) {
            leave(1);
            track = 16;
        }
        return 0;
    }
    relay_type = type;
    unsigned p = *(u32 *)(view + 0x90);
    if (p >= SRC_PAGES)
        p = SRC_WAVE;
    if (track != t || page != p) {
        redraw = 1;
        int changed_track = track != t;
        leave(changed_track);
        track = t;
        page = p;
        if (changed_track) {
            if (!(configured & (1u << t)))
                send(RT_SETTINGS, 0, 0);
            view_pending = !send(RT_VIEW, 0, 0);
        }
        if (!seen || status[4] != track) {
            for (unsigned i = 0; i < 14; ++i)
                status[i] = 0;
            status[4] = 16;
        }
    }
    if (action == 0) {
        static const MfSrcCapability cap = {MF_SRC_ABI, sizeof(cap), SRC_PAGES, RT_MAGIC};
        mf_src_register(type, &cap);
        return 1;
    }
    if (action == 1 || action == 5) {
        unsigned values = visible_values(view);
        if (action == 5) {
            // The normal SRC refresh throttle also drives a moving blank tape.
            int preview = page == SRC_WAVE && !status[5] && (status[7] & 2) && settings[t].rate;
            return redraw || values != paint_values || preview ? 2 : 1;
        }
        draw(view, data, values);
        paint_values = values;
        redraw = 0;
        return 1;
    }
    unsigned key = *(u32 *)(data + 12), v = *(u32 *)(data + 16);
    if (action == 3) {
        if (!key || key > 8)
            return 0;
        if (key == 3)
            turn(key, (int)v);
        else if (!confirm && !(page == SRC_SETUP && key == 7)) {
            turn(key, (int)v);
            focused_encoders |= 1u << (key - 1);
            ip_src_focus_touch(view + 0x94, key - 1);
            redraw = 1;
        }
    } else {
        if (!((key >= 41 && key <= 48) ||
              (confirm && (key == 10 || key == 12 || key == 14 || key == 15))))
            return 0;
        unsigned flags = fxv_key_flags(v);
        if (key == 42 && page != SRC_SETUP && (!confirm || rate_gesture))
            rate_key(flags);
        if (key == 41) {
            if ((flags & FXV_PRESS) && !confirm && page != SRC_SETUP)
                held = 1;
            if (flags & FXV_RELEASE)
                held = 0;
        }
        if ((flags & FXV_PRESS) && ((seen && status[4] == track) || (key >= 43 && key <= 46)))
            press(key);
    }
    dk_fw_view_invalidate(view);
    return 1;
}
// A second STOP releases the current writer without changing the track's arm.
void rtm_stop_key(u32 flags)
{
    if (configured && (fxv_key_flags(flags) & FXV_PRESS) && !dk_fw_input_key_down(FXV_FUNC) &&
        !dk_fw_input_key_down(16)) {
        if (pp_position[14] == 0)
            stop_pending = !send_to(0, RT_TRANSPORT_STOP, 0, 0);
    }
}
int relay_trig(u8 *e)
{
    unsigned key = *(u32 *)(e + 12);
    if (!held || page == SRC_SETUP || track >= 16 || key < 25 || key >= 41)
        return 0;
    if (fxv_key_flags(*(u32 *)(e + 16)) & FXV_PRESS) {
        if (key - 25 == track)
            say("SAME TRACK");
        else {
            if (!route_ok(track, key - 22))
                return 1;
            settings[track].input = key - 22;
            send(RT_SETTINGS, 0, 0);
            publish_sound(track);
        }
    }
    return 1;
}

#include "tape-sound.inc"
