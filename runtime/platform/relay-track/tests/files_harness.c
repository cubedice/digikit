/* Host the production file worker on a byte-addressed fake +Drive and exchange
 * its real wire frames with a small PCM peer. Assertions cover every byte and
 * that failure never commits a replacement or clears dirty state. */
#include "../src/files.h"
#include "dk_fw_storage.h"
#include "../../../../sdk/dsp/contract/dk_relay_track.inc"
#include "../../../../sdk/dsp/contract/dk_relay_transfer.inc"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint32_t u32;
typedef uint8_t u8;
extern void relay_write_frame(uintptr_t, u32);
enum { N = 4800, RECALL_FRAMES = 4 * 48000 };
static struct Entry {
    char path[50];
    u8 bytes[64 + RECALL_FRAMES * 4 + 16];
    unsigned used;
} files[16];
static int nf, active = -1, reader, read_at, fail_write, busy_write;
static int (*work)(void *);
static void (*finish)(void *, int);
static u32 pcm[RECALL_FRAMES], loaded[RECALL_FRAMES], staging[RECALL_FRAMES];
static u32 response[14], read_count, write_count, target, expected, dirty = 1;
static unsigned accept_save = 1, accepted_saves;
static unsigned burst_capable, control_pending, control_frames, abort_count, commit_count;
static unsigned link_clock;
enum { DROP_FEED = 1, TEAR_PCM_REPLIES = 2, MUTE_FEED_REPLIES = 4, REORDER_READ = 8 };
static unsigned dropped, replayed, torn, reordered;
static uint16_t tx[100], rx[1400];
u32 dkrt_irq_mask(void)
{
    return 0;
}
void dkrt_irq_restore(u32 v)
{
    (void)v;
}
static int awoken;
int rtm_load_current(unsigned track)
{
    return track < 16;
}
int rtm_accept_saved_tape(unsigned track)
{
    assert(relay_files.action == RF_SAVE && track == relay_files.slot && active < 0 && nf);
    ++accepted_saves;
    return accept_save;
}
int rtm_write_command(volatile uint16_t *dst)
{
    if (!control_pending)
        return 0;
    dst[0] = (uint16_t)RT_MAGIC;
    dst[2] = RT_MAGIC >> 16;
    ++control_frames;
    return 1;
}
void dkrt_io_wake(int id)
{
    assert(id == 1);
    awoken = 1;
}
void rtm_record_timing(u32 out[4])
{
    memset(out, 0, 16);
}
int dkrt_io_post_image(int (*s)(void *), void (*d)(void *, int), void *p)
{
    (void)p;
    work = s;
    finish = d;
    return 1;
}
int dk_fw_storage_directory_open(const u8 *path, u32 *state)
{
    (void)state;
    for (int i = 0; i < nf; i++)
        if (!strncmp(files[i].path, (const char *)path + 1, strlen((const char *)path) - 1))
            return 0;
    return -1;
}
int dkrt_image_file_create(void *f, u32 root, const u8 *p, u32 size, const u8 *hash, u32 flags)
{
    (void)f;
    (void)hash;
    assert(root == 1 && !flags && size <= 64 + RECALL_FRAMES * 4 && active < 0);
    for (int i = 0; i < nf; i++)
        if (!strcmp((const char *)p, files[i].path))
            return -18;
    active = nf;
    snprintf(files[nf].path, 50, "%s", p);
    files[nf].used = 0;
    return 12;
}
int dkrt_image_file_write(void *f, int h, u32 off, const u8 *buf, u32 n)
{
    (void)f;
    assert(h == 12 && active == nf && off == files[nf].used);
    assert(!((uintptr_t)buf & 15) && !(off % 512));
    if (busy_write) {
        --busy_write;
        return -12;
    }
    if (fail_write)
        return -57;
    memcpy(files[nf].bytes + off, buf, n);
    files[nf].used += n;
    return 0;
}
int dkrt_image_file_close(void *f, int h, u8 *hash)
{
    (void)f;
    (void)hash;
    assert(active == nf && h == 12);
    memset(files[nf].bytes + files[nf].used, 0, 16);
    files[nf].used += 16;
    active = -1;
    nf++;
    return 0;
}
int dkrt_image_file_abort(void *f, int h)
{
    (void)f;
    (void)h;
    active = -1;
    return 0;
}
int dk_fw_storage_path_open(const u8 *p, const u8 *mode, u32 *handle)
{
    assert(mode[0] == 'r');
    for (int i = 0; i < nf; i++)
        if (!strcmp(files[i].path, (const char *)p + 1)) {
            reader = i;
            handle[0] = i;
            read_at = 0;
            return 0;
        }
    return -1;
}
u32 dk_fw_storage_path_size(u32 i)
{
    return files[i].used;
}
int dk_fw_storage_path_read(u8 *p, u32 n, u32 *h)
{
    assert(h[0] == (u32)reader);
    if (read_at + n > files[reader].used)
        return -1;
    memcpy(p, files[reader].bytes + read_at, n);
    read_at += n;
    return (int)n;
}
int dk_fw_storage_path_close(u32 *h)
{
    (void)h;
    return 0;
}
static u32 wire(unsigned i)
{
    return tx[16 + 4 * i + 1] | ((u32)tx[16 + 4 * i + 3] << 16);
}
static void reply(unsigned i, u32 v)
{
    unsigned row = i < 8 ? 17 + i / 2 : 29 + (i - 8) / 2;
    unsigned k = (0x1c + 0x54 * row + 0x44 + (i & 1) * 4) / 2;
    rx[k] = v;
    rx[k + 1] = v >> 16;
}
static void send_reply(const u32 words[14], unsigned torn)
{
    for (unsigned i = 0; i < 14; ++i)
        reply(i, words[i] ^ (i == 13 ? torn : 0));
    relay_files_reply(rx);
}
static unsigned peak_batches, partial_scans, pcm_frames = N;
static unsigned quantize(int v)
{
    if (v < 0)
        return 128 - (-v + 255) / 256;
    return v > 32512 ? 255 : 128 + (v + 255) / 256;
}
static unsigned stereo_envelope(unsigned a, unsigned end)
{
    int lo = 32767, hi = -32768;
    for (; a < end; ++a) {
        int ch[2] = {(int16_t)(pcm[a] >> 16), (int16_t)pcm[a]};
        for (unsigned c = 0; c < 2; ++c) {
            if (ch[c] < lo)
                lo = ch[c];
            if (ch[c] > hi)
                hi = ch[c];
        }
    }
    return quantize(lo) | quantize(hi) << 8;
}
static void peer_request(void)
{
    assert(wire(0) == RX_MAGIC && wire(1) == wire(15));
    response[0] = RX_REPLY;
    response[1] = wire(1);
    u32 op = wire(2), a = wire(3), b = wire(4), result = 0;
    if (op == RX_PIN) {
        response[3] = a + 1;
        response[4] = 16;
        result = pcm_frames;
    } else if (op == RX_READ) {
        assert(a + b <= pcm_frames && b <= RX_FRAMES);
        for (unsigned i = 0; i < b; i++)
            response[3 + i] = pcm[a + i];
        result = b;
        read_count++;
    } else if (op == RX_PEAKS) {
        assert(b && b <= 10);
        ++peak_batches;
        for (unsigned i = 0; i < b; ++i) {
            unsigned limit = wire(5 + i);
            assert(a < limit && limit <= pcm_frames);
            response[3 + i] = stereo_envelope(a, limit);
            a = limit;
        }
        result = b;
    } else if (op == RX_PEAK) {
        assert(a + b <= pcm_frames && b && b <= RX_PEAK_FRAMES);
        response[3] = stereo_envelope(a, a + b);
        result = b;
    } else if (op == RX_UNPIN) {
        if (b) {
            dirty = 0;
            result = RX_UNPIN_SAVED;
        }
    } else if (op == RX_LOAD) {
        target = a;
        expected = b;
        write_count = 0;
        result = burst_capable ? RX_FEED_READY : 0;
    } else if (op == RX_WRITE || op == RX_FEED) {
        assert(b && a + b <= expected && b <= (op == RX_FEED ? RX_FEED_FRAMES : RX_FRAMES));
        if (op == RX_FEED) {
            assert(burst_capable);
            u32 check = (wire(1) * 31 + a) * 31 + b;
            for (unsigned i = 0; i < b; ++i)
                check = check * 31 + wire(5 + i);
            assert(check == wire(RX_FEED_CHECK));
        } else
            assert(a == write_count);
        if (a == write_count)
            for (unsigned i = 0; i < b; i++)
                staging[write_count++] = wire(5 + i);
        result = op == RX_FEED ? write_count : b;
    } else if (op == RX_COMMIT) {
        assert(write_count == expected);
        memcpy(loaded, staging, write_count * 4);
        ++commit_count;
    } else {
        assert(op == RX_ABORT);
        ++abort_count;
    }
    response[2] = result;
    u32 check = response[1];
    for (unsigned i = 2; i < 13; ++i)
        check = check * 31 + response[i];
    response[13] = check;
}
static void check_partial_scan(void)
{
    if (relay_files.action != RF_SCAN || !relay_files.progress ||
        2 * relay_files.progress >= relay_files.total)
        return;
    unsigned slot = relay_files.slot, revision = relay_files.revision;
    const struct RelayOverview *partial = rtm_wave_pending(slot, revision, pcm_frames);
    assert(partial && partial->peaks[0] != RELAY_WAVE_EMPTY &&
           partial->peaks[RELAY_WAVE_BINS - 1] == RELAY_WAVE_EMPTY);
    assert(!rtm_wave_pending(slot ^ 1, revision, pcm_frames) &&
           !rtm_wave_pending(slot, revision + 1, pcm_frames));
    ++partial_scans;
}
// Model co-resident PRISM and Overloop using reply beats 0–7. File replies
// use beats 8–15, with a control snapshot occupying 12–15 if its latch at
// beat 12 saw an idle or control request, or on every fourth turn. The
// ColdFire consumes the previous DSP reply and sends its next frame in
// the same interrupt. The woken worker runs after that interrupt.
static unsigned run_link(unsigned controls, unsigned faults)
{
    unsigned previous_reply = 0, response_op = 0, response_offset = 0;
    unsigned tear_until = 0, hold_state = 0, hold_offset = 0;
    unsigned control_held = 0;
    u32 held_reply[14];
    control_pending = controls;
    for (unsigned block = 0; block < RECALL_FRAMES * 2; ++block) {
        if (previous_reply) {
            unsigned pcm_reply = response_op == RX_READ || response_op == RX_FEED;
            if ((faults & TEAR_PCM_REPLIES) && !tear_until && pcm_reply)
                tear_until = block + 32;
            if (block < tear_until) {
                send_reply(response, 1);
                assert(!awoken);
                ++torn;
            } else if ((faults & REORDER_READ) && response_op == RX_READ && hold_state == 0) {
                hold_offset = response_offset;
                memcpy(held_reply, response, sizeof(held_reply));
                hold_state = 1;
            } else if (hold_state == 2) {
                send_reply(held_reply, 0);
                hold_state = 3;
                ++reordered;
            } else {
                // Check that the bad copy by itself cannot complete an exchange.
                send_reply(response, 1);
                assert(!awoken);
                send_reply(response, 0);
                if (hold_state == 1 && response_op == RX_READ && response_offset > hold_offset)
                    hold_state = 2;
            }
        }
        relay_write_frame((uintptr_t)tx, 0);
        unsigned beat = ++link_clock & 15;
        unsigned file = wire(0) == RX_MAGIC;
        if (beat == 12)
            control_held = !file || !(link_clock & 0x30);
        previous_reply = 0;
        if (file) {
            unsigned op = wire(2);
            if ((faults & DROP_FEED) && op == RX_FEED && wire(3) == RX_FEED_FRAMES && !dropped)
                ++dropped;
            else {
                if (wire(1) != response[1]) {
                    if (dropped && op == RX_FEED && wire(3) == RX_FEED_FRAMES)
                        ++replayed;
                    peer_request();
                    response_op = op;
                    response_offset = wire(3);
                }
                previous_reply = beat >= 8 && (beat < 12 || !control_held) &&
                                 (!(faults & MUTE_FEED_REPLIES) || response_op != RX_FEED);
            }
        }
        relay_files_tick();
        if (!awoken)
            continue;
        awoken = 0;
        int s;
        do {
            s = work(0);
            check_partial_scan();
        } while (s == 1);
        if (s <= 0) {
            control_pending = 0;
            finish(0, s);
            return block + 1;
        }
    }
    assert(0);
    return 0;
}
static void run(void)
{
    (void)run_link(0, 0);
}
static void align_link(void)
{
    // Choose the same phase of the carrier when timing each operation.
    while (link_clock & 63) {
        relay_write_frame((uintptr_t)tx, 0);
        ++link_clock;
    }
}
static void recall_native(unsigned caps, unsigned controls, unsigned faults, unsigned *blocks)
{
    burst_capable = caps;
    control_frames = 0;
    align_link();
    assert(relay_file_start(RF_LOAD, 6, 2, 1, 0, 5));
    *blocks = run_link(controls, faults);
    assert((control_frames > 0) == (controls > 0));
}
static void check_benchmark_pcm(void)
{
    assert(expected == RECALL_FRAMES && target == 6);
    assert(!memcmp(pcm, loaded, RECALL_FRAMES * 4));
}
static void benchmark(int legacy_only)
{
    for (unsigned i = 0; i < RECALL_FRAMES; ++i)
        pcm[i] = (i * UINT32_C(2654435761)) ^ (i << 16);
    pcm_frames = RECALL_FRAMES;
    fail_write = 0;
    unsigned before_files = nf;
    align_link();
    assert(relay_file_start(RF_SAVE, 2, 2, 1, 0, 5));
    unsigned saved = run_link(0, 0);
    assert(relay_files.state == RF_SAVED && (unsigned)nf == before_files + 1);

    unsigned legacy, fast, impaired, timed_out;
    recall_native(0, 0, 0, &legacy);
    assert(relay_files.state == RF_LOADED);
    check_benchmark_pcm();
    if (legacy_only) {
        printf("RELAY 4 s tape, blocks: legacy save %u, legacy recall %u\n", saved, legacy);
        return;
    }
    recall_native(1, 0, 0, &fast);
    if (relay_files.state != RF_LOADED || fast >= legacy)
        fprintf(stderr, "RELAY recall failed speed check: state=%u legacy=%u fast=%u frames=%u\n",
                relay_files.state, legacy, fast, write_count);
    assert(relay_files.state == RF_LOADED && fast < legacy);
    check_benchmark_pcm();
    recall_native(1, 1, DROP_FEED | TEAR_PCM_REPLIES, &impaired);
    assert(relay_files.state == RF_LOADED && dropped == 1 && replayed && torn);
    check_benchmark_pcm();
    unsigned committed = commit_count, aborted = abort_count;
    recall_native(1, 0, MUTE_FEED_REPLIES, &timed_out);
    assert(relay_files.state == RF_FAILED && abort_count == aborted + 1 &&
           commit_count == committed);
    check_benchmark_pcm();
    unsigned recall_torn = torn;

    // Advance onto a separate filename, and check the whole saved payload even
    // when later packets arrive ahead of an earlier one.
    align_link();
    assert(relay_file_start(RF_SAVE, 3, 3, 1, 0, 5));
    unsigned save_impaired = run_link(1, TEAR_PCM_REPLIES | REORDER_READ);
    assert(relay_files.state == RF_SAVED && (unsigned)nf == before_files + 2);
    assert(reordered == 1 && torn > recall_torn);
    const u8 *saved_pcm = files[nf - 1].bytes + 64;
    assert(files[nf - 1].used == 64 + 4 * RECALL_FRAMES + 16);
    for (unsigned i = 0; i < RECALL_FRAMES; ++i) {
        const u8 *p = saved_pcm + 4 * i;
        u32 v = ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
        assert(v == pcm[i]);
    }
    printf("RELAY 4 s tape, blocks: save %u, legacy recall %u, fast recall %u, "
           "contended/retried save %u, contended/retried recall %u, unacknowledged recall %u\n",
           saved, legacy, fast, save_impaired, impaired, timed_out);
}
int main(int argc, char **argv)
{
    assert(argc == 1 || (argc == 2 && !strcmp(argv[1], "--legacy-timing")));
    for (int i = 0; i < N; i++) {
        short l = (short)(i % 9 - 4);
        short r = (short)-l;
        if (i == 1)
            l = r = 0;
        if (i == 2) {
            l = 32767;
            r = -32768;
        }
        if (i == 2200) {
            l = 12000;
            r = -21000;
        }
        if (i == 4200) {
            l = -32768;
            r = 18000;
        }
        pcm[i] = ((u32)(uint16_t)l << 16) | (uint16_t)r;
    }
    assert(relay_file_start(RF_SCAN, 12, 12, 1, 0, 1));
    run();
    assert(relay_files.state == RF_SCANNED && relay_files.overview_frames == N);
    assert(peak_batches == 12 && partial_scans && read_count == 0 && nf == 0);
    assert(!rtm_wave_pending(12, relay_files.revision, N));
    unsigned main_revision = relay_files.revision;
    const struct RelayOverview *cached = rtm_wave(12, main_revision, N);
    assert(cached && cached->peaks[55] == 0xaf2d && cached->peaks[105] == 0xc700 &&
           !rtm_wave(12, relay_files.revision + 1, N));
    assert(relay_file_start(RF_SCAN, 6, 6, 1, 1, 5));
    run();
    const struct RelayOverview *with_hits = rtm_wave(6, relay_files.revision, N);
    assert(with_hits);
    assert(!memcmp(cached->peaks, with_hits->peaks, sizeof(cached->peaks)));
    assert(rtm_wave(12, main_revision, N) == cached);
    pcm_frames = 3;
    assert(relay_file_start(RF_SCAN, 14, 14, 1, 0, 5));
    run();
    const struct RelayOverview *short_take = rtm_wave(14, relay_files.revision, 3);
    assert(short_take && short_take->peaks[0] == 0x817f &&
           short_take->peaks[1] == RELAY_WAVE_EMPTY && short_take->peaks[40] == RELAY_WAVE_SILENT &&
           short_take->peaks[80] == 0xff00 && short_take->peaks[119] == RELAY_WAVE_EMPTY);
    pcm_frames = N;

    /* RELAY_WAVE_CACHED of the 48 slots keep a scan. As many new slots take every entry (12, 6 and
     * 14 go); a slot shown since keeps its entry when a new slot comes, the least recently used one
     * gives it up, and a slot scanned again keeps its own entry. */
    _Static_assert(RELAY_WAVE_CACHED >= 12 && 20 + RELAY_WAVE_CACHED <= 40, "the slots below");
    unsigned rev[48];
    for (unsigned s = 20; s < 20 + RELAY_WAVE_CACHED; ++s) {
        assert(relay_file_start(RF_SCAN, s, s, 1, 0, 5));
        run();
        assert(relay_files.state == RF_SCANNED);
        rev[s] = relay_files.revision;
    }
    for (unsigned s = 20; s < 20 + RELAY_WAVE_CACHED; ++s)
        assert(rtm_wave(s, rev[s], N));
    assert(!rtm_wave(12, main_revision, N));
    const struct RelayOverview *kept = rtm_wave(20, rev[20], N);
    assert(relay_file_start(RF_SCAN, 40, 40, 1, 0, 5));
    run();
    rev[40] = relay_files.revision;
    assert(!rtm_wave(21, rev[21], N) && rtm_wave(20, rev[20], N) == kept &&
           rtm_wave(40, rev[40], N));
    const struct RelayOverview *again = rtm_wave(30, rev[30], N);
    assert(relay_file_start(RF_SCAN, 30, 30, 1, 0, 5));
    run();
    assert(rtm_wave(30, relay_files.revision, N) == again && rtm_wave(22, rev[22], N));

    const char *full = "RELAY/T02-0001/FULL";
    busy_write = 2;
    assert(relay_file_start(RF_SAVE, 1, 1, 1, 1, 5));
    run();
    assert(relay_files.state == RF_SAVED && !dirty && nf == 4 && relay_files.overview_frames == N &&
           relay_files.saved_revision && accepted_saves == 1);
    const struct RelayOverview *saved_wave = rtm_wave(1, relay_files.revision, N);
    assert(saved_wave && saved_wave->peaks[55] == 0xaf2d && saved_wave->peaks[105] == 0xc700);
    assert(!strcmp(files[0].path, full) && files[0].used == 64 + N * 4 + 16);
    unsigned offset = 0;
    for (int i = 1; i < nf; i++) {
        unsigned n = files[i].used - 80;
        assert(!memcmp(files[0].bytes + 64 + offset, files[i].bytes + 64, n));
        offset += n;
    }
    assert(offset == N * 4);
    assert(relay_file_start(RF_LOAD, 2, 1, 1, 0, 5));
    run();
    assert(relay_files.state == RF_LOADED && target == 2 && !memcmp(pcm, loaded, N * 4));
    dirty = 1;
    fail_write = 1;
    assert(relay_file_start(RF_SAVE, 1, 1, 1, 0, 5));
    run();
    assert(relay_files.state == RF_FAILED && dirty && nf == 4 && active == -1 &&
           relay_files.number == 2 && !relay_files.saved_revision && accepted_saves == 1);
    files[0].bytes[1] = 0;
    assert(relay_file_start(RF_LOAD, 0, 1, 1, 0, 5));
    run();
    assert(relay_files.state == RF_FAILED && target == 2 && !memcmp(pcm, loaded, N * 4));
    accept_save = fail_write = 0;
    assert(relay_file_start(RF_SAVE, 4, 4, 1, 0, 5));
    run();
    assert(relay_files.state == RF_SAVED && dirty && nf == 5 && !relay_files.saved_revision &&
           accepted_saves == 2);
    assert(!strcmp(files[4].path, "RELAY/T05-0001/FULL") && files[4].used == 64 + N * 4 + 16);
    accept_save = 1;
    benchmark(argc == 2);
    puts("RELAY native FULL, HITS, recall and failure recovery passed");
}
