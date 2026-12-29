/* The control provider of the phrase effect (PRISM): its settings, the control words it publishes once a block and the
 * status it gets back (layout: sdk/dsp/contract/dk_phrase.inc, version 3). No audio is read on the ColdFire. */
#include <dk/phrase.h>
#include "scene.h"
typedef uint32_t u32;
typedef uint16_t u16;
extern u32 dkrt_irq_mask(void);
extern void dkrt_irq_restore(u32);
extern int dkrt_settings_get(const char *, void *, u32);
extern int dkrt_settings_put(const char *, const void *, u32);

static u32 raw[PH_PARAM_COUNT], control[2][PH_CONTROL_WORDS];
static int8_t scene_amount[8];
static volatile u32 published;
static u32 owner, page_code, row_index, generation;
static u32 frame, reply_frame, status[PH_STATUS_WORDS];
/* The block in which the engine's heartbeat last moved. The DSP side returns its latest snapshot again and again; only a
 * heartbeat that moves shows that the engine still runs. */
static u32 beat_frame, beat, beating;
/* The snapshots being assembled from their three packets (reply): two at a time, each with its serial, the packets it has
 * (bits 0 to 2) and the 36 words of the signed snapshot (the check, PH_REPLY_CHECK, is word 32). The serial of the snapshot
 * taken last, once one was taken. */
enum { PIECES = 2, PIECE_WORDS = 36, LATE_SERIALS = 8 };
#define SERIAL_MASK PH_REPLY_SERIAL_MASK
static u32 piece_serial[PIECES], piece_parts[PIECES], pieces[PIECES][PIECE_WORDS];
static u32 taken_serial, taken_any;
/* What the reply cells brought, for a read on the device (the block interrupt writes them):
 *   0 PRISM's packets, 1 snapshots taken, 2 late packets (of the snapshot taken last or of one before it: each packet
 *   comes in several blocks and turns), 3 whole snapshots refused (magic, version, heartbeat, owner or check), 4 packets
 *   read before the first packet of their snapshot, 5 packets read again, 6 the longest time in blocks between two
 *   snapshots taken, 7 the times that was half a second or more (PRISM's page showed NO LINK), 8 packets whose own check
 *   differs (a copy that holds two blocks' rows, finding 399). The assembly before 2026-12 lost a snapshot at each of 4
 *   and 5. */
u32 phrase_control_link[9];
static char key[48], sends_key[48];
static char title[24];
/* Format 4 stores an explicit route. Format 3 stored a switch, or an older prefix without tracks or routing. */
enum { LEGACY_FORMAT = 3, CENTRED_FORMAT = 4, SAVE_FORMAT = 5 };

static u32 bits(float v)
{
    union {
        float f;
        u32 u;
    } x;
    x.f = v;
    return x.u;
}
static u32 limit(u32 p)
{
    if (p == PH_P_ZONE)
        return PH_ZONES - 1;
    if (p == PH_P_RATE)
        return PH_RATE_MAX;
    if (p == PH_P_RATIO)
        return PH_SYNC_RATIOS - 1;
    if (p == PH_P_SYNC || p == PH_P_FLIP || p == PH_P_HOLD || p == PH_P_INPT)
        return 1;
    if (p == PH_P_ROUTE)
        return PH_ROUTE_SWAP;
    if (p == PH_P_TRKS)
        return PH_TRACKS_ALL;
    return 127;
}
static void defaults(void)
{
    for (u32 i = 0; i < PH_PARAM_COUNT; ++i)
        raw[i] = 0;
    /* Zone 5 (150 ms to 1 s) in its middle, the zone's 1/1 with SYNC, half the way to unity, uncoloured, no halo, both sides
     * alike, the wet signal most of the way up. */
    raw[PH_P_ZONE] = 4;
    raw[PH_P_RATE] = PH_RATE_MAX / 2;
    raw[PH_P_RATIO] = PH_SYNC_UNITY;
    raw[PH_P_RPTS] = PH_RPTS_UNITY / 2;
    raw[PH_P_COLR] = PH_COLR_CLEAN;
    raw[PH_P_SKEW] = 64;
    raw[PH_P_MIX] = 100;
}
/* What survives a restart: everything but HOLD, which is a gesture, INPT, which follows the loop (after a restart there is
 * none), and XFAD, which is the loop effect's. */
static u32 saved_value(u32 i)
{
    return i == PH_P_HOLD || i == PH_P_INPT || i == PH_P_XFAD ? 0 : raw[i];
}
static void save(void)
{
    /* Versioned byte encoding, independent of host endianness. */
    uint8_t value[4 + PH_PARAM_COUNT * 4];
    value[0] = 'P';
    value[1] = 'H';
    value[2] = SAVE_FORMAT;
    value[3] = PH_PARAM_COUNT;
    for (u32 i = 0; i < PH_PARAM_COUNT; ++i) {
        u32 v = saved_value(i);
        for (u32 j = 0; j < 4; ++j)
            value[4 + 4 * i + j] = (uint8_t)(v >> (24 - 8 * j));
    }
    dkrt_settings_put(key, value, sizeof(value));
}
/* The tracks the effect heard before they were one of its values: the send amounts of the fx service's record of the
 * effect (fx/send/<module id>, one byte a track, finding 64) when it set them from a cell of the send page. A track with
 * an amount above 0 is heard; without the record none is. */
static u32 carried_tracks(void)
{
    uint8_t amount[PH_TRACKS];
    u32 tracks = 0;
    if (dkrt_settings_get(sends_key, amount, sizeof(amount)) != (int)sizeof(amount))
        return 0;
    for (u32 t = 0; t < PH_TRACKS; ++t)
        if (amount[t])
            tracks |= 1u << t;
    return tracks;
}
static void load(void)
{
    uint8_t value[4 + PH_PARAM_COUNT * 4];
    defaults();
    int n = dkrt_settings_get(key, value, sizeof(value));
    u32 count = 0;
    if (n >= 4 && value[0] == 'P' && value[1] == 'H' && value[2] >= LEGACY_FORMAT &&
        value[2] <= SAVE_FORMAT && value[3] >= PH_P_TRKS && value[3] <= PH_PARAM_COUNT &&
        n == 4 + 4 * (int)value[3])
        count = value[3];
    for (u32 i = 0; i < count; ++i) {
        u32 v = 0;
        for (u32 j = 0; j < 4; ++j)
            v = (v << 8) | value[4 + 4 * i + j];
        raw[i] = v > limit(i) ? limit(i) : v;
    }
    if (count > PH_P_ROUTE && value[2] == LEGACY_FORMAT && raw[PH_P_ROUTE])
        raw[PH_P_ROUTE] = raw[PH_P_SKEW] == 64 ? PH_ROUTE_PONG : PH_ROUTE_SWAP;
    /* Up to format 4 COLR was uncoloured at 64, its centre: the same share of the way to either end now. */
    if (count > PH_P_COLR && value[2] <= CENTRED_FORMAT) {
        u32 v = raw[PH_P_COLR];
        raw[PH_P_COLR] =
            v < 64 ? v * PH_COLR_CLEAN / 64 : PH_COLR_CLEAN + (v - 64) * (127 - PH_COLR_CLEAN) / 63;
    }
    raw[PH_P_HOLD] = raw[PH_P_INPT] = raw[PH_P_XFAD] = 0;
    /* No tracks of its own (a record from before, another format or none): the ones the send amounts gave. They are saved
     * with the next change of any value. */
    if (count <= PH_P_TRKS)
        raw[PH_P_TRKS] = carried_tracks();
}
/* SYNC (dk_phrase.inc): the beat is the 1/1 of the zone Z0 it fits best, the zone doubles or halves it by its distance from
 * Z0, RATIO multiplies it. In integers, as this runs in the block interrupt: a beat is 345 600 000 / TEMPO frames (TEMPO is
 * BPM * 120, 48 000 frames a second), kept as its whole frames and the remainder. */
static const uint8_t ratio_num[PH_SYNC_RATIOS] = {1, 4, 3, 2, 3, 4, 1, 5, 4, 3, 5, 7, 2};
static const uint8_t ratio_den[PH_SYNC_RATIOS] = {2, 7, 5, 3, 4, 5, 1, 4, 3, 2, 3, 4, 1};
#define BEAT_120 345600000u
/* Z0, the zone (0..7) the beat at TEMPO fits best. */
static u32 sync_zone(u32 tempo)
{
    static const u32 edges[PH_ZONES - 1] = {PH_SYNC_EDGE_1, PH_SYNC_EDGE_2, PH_SYNC_EDGE_3,
                                            PH_SYNC_EDGE_4, PH_SYNC_EDGE_5, PH_SYNC_EDGE_6,
                                            PH_SYNC_EDGE_7};
    u32 beat = BEAT_120 / tempo, z = 0;
    while (z < PH_ZONES - 1 && beat >= edges[z])
        ++z;
    return z;
}
/* The frames of RATIO in ZONE (0..7) at TEMPO: beat * 2 ^ (ZONE - Z0) * num / den, to the nearest, at most PH_SYNC_MAX. */
static u32 sync_time_of(u32 tempo, u32 zone, u32 ratio)
{
    u32 z0 = sync_zone(tempo), num = ratio_num[ratio], den = ratio_den[ratio];
    if (zone >= z0)
        num <<= zone - z0;
    else
        den <<= z0 - zone;
    /* beat * num / den with the beat's remainder: at most 96 000 * 7 * 128 and 36 000 * 7 * 128, inside 32 bits */
    u32 whole = BEAT_120 / tempo, rest = BEAT_120 % tempo;
    u32 frames = (whole * num + rest * num / tempo + den / 2) / den;
    return frames > PH_SYNC_MAX ? PH_SYNC_MAX : frames;
}
/* SYNC_TIME of this block from the position suffix's TEMPO: without a tempo the last one stays (120 BPM before any). */
static u32 sync_tempo = 14400;
static u32 sync_frames(u32 tempo)
{
    if (tempo)
        sync_tempo = tempo;
    u32 zone = raw[PH_P_ZONE], ratio = raw[PH_P_RATIO];
    return sync_time_of(sync_tempo, zone < PH_ZONES ? zone : PH_ZONES - 1,
                        ratio < PH_SYNC_RATIOS ? ratio : PH_SYNC_UNITY);
}
/* RPTS as the engine takes it: 0 .. PH_RPTS_UNITY is 0 .. 0.75 (unity exactly), the rest of the way up to 1. */
static float repeats(u32 v)
{
    if (v <= PH_RPTS_UNITY)
        return (float)v * (0.75f / PH_RPTS_UNITY);
    return 0.75f + (float)(v - PH_RPTS_UNITY) * (0.25f / (127 - PH_RPTS_UNITY));
}
/* A control with its centre at 64: -1 .. 1, both ends exact. */
static float centred(u32 v)
{
    return v >= 64 ? (float)(v - 64) / 63.0f : -(float)(64 - v) / 64.0f;
}
/* COLR as the engine takes it: 0 .. PH_COLR_CLEAN is -1 .. 0.5 (uncoloured, exactly), the rest of the way up to 1. */
static float colour(u32 v)
{
    if (v <= PH_COLR_CLEAN)
        return (float)v * (1.5f / PH_COLR_CLEAN) - 1.0f;
    return 0.5f + (float)(v - PH_COLR_CLEAN) * (0.5f / (127 - PH_COLR_CLEAN));
}
/* Raw holds the knobs, including while another parameter is saved mid-morph. */
static u32 scene_value(u32 param, int32_t delta)
{
    int32_t base = (int32_t)raw[param];
    return delta < -base ? 0 : delta > 127 - base ? 127 : (u32)(base + delta);
}
static void publish(void)
{
    u32 next = published ^ 1, *c = control[next];
    for (u32 i = 0; i < PH_CONTROL_WORDS; ++i)
        c[i] = 0;
#define W(name, v) c[(name) / 4] = (v)
    W(PH_C_MAGIC, PH_CONTROL_MAGIC);
    W(PH_C_VERSION, PH_VERSION);
    W(PH_C_SIZE, PH_CONTROL_WORDS * 4);
    W(PH_C_ENABLED, owner != 0);
    W(PH_C_ZONE, raw[PH_P_ZONE] + 1);
    int rate = (int)raw[PH_P_RATE] + scene_amount[SCENE_RATE] * (PH_RATE_MAX / 127);
    W(PH_C_RATE, bits((float)(rate < 0             ? 0
                              : rate > PH_RATE_MAX ? PH_RATE_MAX
                                                   : rate) /
                      (float)PH_RATE_MAX));
    u32 route = raw[PH_P_ROUTE];
    W(PH_C_FLAGS, (raw[PH_P_SYNC] ? PH_F_SYNC : 0) | (raw[PH_P_FLIP] ? PH_F_FLIP : 0) |
                      (raw[PH_P_HOLD] ? PH_F_HOLD : 0) | (route ? PH_F_PING_PONG : 0) |
                      (route == PH_ROUTE_SWAP ? PH_F_SWAP : 0));
    /* SYNC_TIME is filled in per block from the tempo (sync_frames). */
    W(PH_C_RPTS, bits(repeats(scene_value(PH_P_RPTS, scene_amount[SCENE_RPTS]))));
    W(PH_C_COLR, bits(colour(scene_value(PH_P_COLR, scene_amount[SCENE_COLR]))));
    W(PH_C_HALO, bits((float)scene_value(PH_P_HALO, scene_amount[SCENE_HALO]) / 127.0f));
    W(PH_C_SKEW,
      route == PH_ROUTE_PONG ? 0 : bits(centred(scene_value(PH_P_SKEW, scene_amount[SCENE_SKEW]))));
    W(PH_C_MIX, bits((float)scene_value(PH_P_MIX, scene_amount[SCENE_MIX]) / 127.0f));
    W(PH_C_INPUT, raw[PH_P_INPT]);
    /* PH_C_XFADE and PH_C_ARM_SEQ stay 0: the crossfader and ARM are the loop effect's (core/loop-control). */
    W(PH_C_OWNER_ROW, row_index);
    W(PH_C_OWNER_GENERATION, generation);
#undef W
    u32 sr = dkrt_irq_mask();
    published = next;
    dkrt_irq_restore(sr);
}

int32_t phrase_scene_value(u32 param)
{
    if (!owner)
        return -1;
    if (param == SCENE_HALO)
        return raw[PH_P_HALO];
    if (param == SCENE_COLR)
        return raw[PH_P_COLR];
    if (param == SCENE_RATE && !raw[PH_P_SYNC])
        return (raw[PH_P_RATE] * 127 + PH_RATE_MAX / 2) / PH_RATE_MAX;
    if (param == SCENE_RPTS)
        return raw[PH_P_RPTS];
    if (param == SCENE_SKEW && raw[PH_P_ROUTE] != PH_ROUTE_PONG)
        return raw[PH_P_SKEW];
    if (param == SCENE_MIX)
        return raw[PH_P_MIX];
    return -1;
}

void phrase_scene_apply(const int8_t *amount)
{
    if (!owner)
        return;
    int changed = 0;
    for (unsigned i = 2; i < 8; i++) {
        changed |= scene_amount[i] != amount[i];
        scene_amount[i] = amount[i];
    }
    if (changed)
        publish();
}

/* The fx service calls this for the one effect that imports the control mailbox, when its page is registered, and
 * with owner 0 when the effect leaves. physical_row is the row of the effect table, native_page the FX page code. */
void phrase_bind(u32 own, u32 physical_row, u32 native_page, const char *module, const char *name)
{
    if (owner == own && own && page_code == native_page)
        return;
    owner = 0;
    for (unsigned i = 0; i < 8; i++)
        scene_amount[i] = 0;
    page_code = 0;
    raw[PH_P_HOLD] = 0;
    ++generation;
    for (u32 i = 0; i < PH_STATUS_WORDS; ++i)
        status[i] = 0;
    reply_frame = 0;
    piece_parts[0] = piece_parts[1] = 0;
    taken_any = 0;
    beating = 0;
    if (own) {
        u32 j = 0;
        for (; j < 23 && name[j]; ++j)
            title[j] = name[j];
        title[j] = 0;
        static const char prefix[] = "phrase/", sends[] = "fx/send/";
        u32 n = 0, s = 0;
        for (; n < 7; ++n)
            key[n] = prefix[n];
        for (; s < 8; ++s)
            sends_key[s] = sends[s];
        for (u32 i = 0; i < 31 && module[i]; ++i) {
            key[n++] = module[i];
            sends_key[s++] = module[i];
        }
        key[n] = 0;
        sends_key[s] = 0;
        load();
        row_index = physical_row;
        page_code = native_page;
        owner = own;
    }
    publish();
}
/* The fx service calls this once a UI pass for the effect's row (an `[[info]]` entry, like phrase_bind): the send amount of
 * each of the 16 tracks into AMOUNTS, PH_SEND_FULL for a track the effect hears (PH_P_TRKS) and 0 for the others. It
 * returns 1, or 0 without an owner, and then writes nothing. The send route mixes the tracks by these amounts. */
u32 phrase_sends(uint8_t *amounts)
{
    if (!owner || !amounts)
        return 0;
    for (u32 t = 0; t < PH_TRACKS; ++t)
        amounts[t] = (raw[PH_P_TRKS] >> t) & 1 ? PH_SEND_FULL : 0;
    return 1;
}
u32 dkrt_phrase_active(void)
{
    return owner ? page_code : 0;
}
const char *dkrt_phrase_title(void)
{
    return title;
}
u32 dkrt_phrase_get(u32 i)
{
    return i < PH_PARAM_COUNT ? raw[i] : 0;
}
u32 dkrt_phrase_snapshot(u32 *out, u32 words)
{
    if (!out || words < PH_STATUS_WORDS)
        return 0;
    u32 sr = dkrt_irq_mask();
    for (u32 i = 0; i < PH_STATUS_WORDS; ++i)
        out[i] = status[i];
    u32 fresh = reply_frame && (u32)(frame - reply_frame) < 750 && beating &&
                (u32)(frame - beat_frame) < 750 && status[PH_S_OWNER_GENERATION / 4] == generation;
    dkrt_irq_restore(sr);
    return fresh;
}
int32_t dkrt_phrase_set(u32 i, u32 value)
{
    if (!owner || i >= PH_PARAM_COUNT)
        return -1;
    /* XFAD is the loop effect's crossfader, held by core/loop-control. */
    if (i == PH_P_XFAD)
        return -2;
    if (value > limit(i))
        value = limit(i);
    if (raw[i] == value)
        return 0;
    raw[i] = value;
    publish();
    if (i != PH_P_HOLD && i != PH_P_INPT)
        save();
    return 0;
}

static u32 queued(u32 queue, u32 entry)
{
    volatile u16 *p = (volatile u16 *)(queue + 4 * entry + 2);
    return p[0] | ((u32)p[2] << 16);
}
/* The check the DSP side signs a status snapshot with (dk_phrase.inc): the reply's magic, rotated left by PH_REPLY_ROT and
 * XORed with each word in index order. */
static u32 snapshot_check(const u32 *s)
{
    u32 check = PH_REPLY_MAGIC;
    for (u32 i = 0; i < PH_STATUS_WORDS; ++i)
        check = ((check << PH_REPLY_ROT) | (check >> (32 - PH_REPLY_ROT))) ^ s[i];
    return check;
}
/* The check a packet carries in the high half of its tag (dk_phrase.inc): the reply's magic XOR the tag's low half,
 * rotated left by PH_REPLY_ROT and XORed with each of the packet's twelve words, its high half XORed onto its low half. */
static u32 packet_check(const u32 *w)
{
    u32 check = PH_REPLY_MAGIC ^ (w[1] & 0xffffu);
    for (u32 i = 2; i < 14; ++i)
        check = ((check << PH_REPLY_ROT) | (check >> (32 - PH_REPLY_ROT))) ^ w[i];
    return (check >> 16) ^ (check & 0xffffu);
}
/* Same reply cells as the loop UI, explicitly time multiplexed by magic.
 * A 32-word status snapshot comes in three packets. The cells lie in two groups about 1.1 KB apart in the reply (rows 17 to
 * 20 and 29 to 31), and Overloop and RELAY write the same cells: on the device a copy can carry one block's reply in the
 * first group and another block's in the second, with a good magic, part and serial (finding 363 saw such copies in
 * Overloop's status; while the transport played most copies of PRISM's packets were, finding 399). The DSP side sends
 * each packet the same in four blocks in a row (groups 1 and 2 of each sixteen; Overloop and RELAY hold theirs in groups 0
 * and 3), and each packet carries its own check: a copy that mixed two blocks of one packet is that packet, a copy that
 * mixed two packets is dropped. The second group of the first packet holds the
 * engine's times, which PRISM's page shows as RATE's text; the snapshot's own check is taken as well.
 *
 * The packets of a snapshot are taken in any order, and a packet read again changes nothing. On the device the ColdFire
 * reads a reply late, twice, or after the next one (findings 363, 367 and 376; the reply records alternate and are sent
 * while the next block runs), and more so while the transport plays. The assembly before took a snapshot only when its
 * first packet came before the other two and no first packet came between them: a reader that saw two replies in turn
 * swapped (the second packet, then the first, then Overloop's reply, then the third) lost every snapshot, and after half
 * a second PRISM's page showed NO LINK (finding 392). */
static u32 behind(u32 serial, u32 than)
{
    /* SERIAL 1 to LATE_SERIALS before THAN; any other distance is a newer snapshot or a DSP side that started again */
    return ((than - serial) & SERIAL_MASK) - 1u < LATE_SERIALS;
}
/* What piece K holds for a packet of snapshot SERIAL: 0 nothing (or a snapshot from long ago), 1 an older snapshot, 2 a
 * newer one. */
static u32 rank(u32 k, u32 serial)
{
    if (!piece_parts[k])
        return 0;
    if (behind(piece_serial[k], serial))
        return 1;
    return behind(serial, piece_serial[k]) ? 2 : 0;
}
static void reply(const volatile u16 *p)
{
    if (!p)
        return;
    u32 w[14];
    for (u32 j = 0; j < 14; ++j) {
        u32 row = j < 8 ? 17 + j / 2 : 29 + (j - 8) / 2;
        u32 off = (0x1c + 0x54 * row + 0x44 + (j & 1) * 4) / 2;
        w[j] = p[off] | ((u32)p[off + 1] << 16);
    }
    if (w[0] != PH_REPLY_MAGIC)
        return;
    u32 part = w[1] & 3, serial = (w[1] >> 2) & SERIAL_MASK, *link = phrase_control_link;
    if (part > 2)
        return;
    ++link[0];
    if (packet_check(w) != w[1] >> 16) {
        ++link[8];
        return;
    }
    if (taken_any && (serial == taken_serial || behind(serial, taken_serial))) {
        ++link[2];
        return;
    }
    u32 k = piece_parts[0] && piece_serial[0] == serial   ? 0
            : piece_parts[1] && piece_serial[1] == serial ? 1
                                                          : PIECES;
    if (k == PIECES) {
        /* a snapshot not seen yet: in a free piece, else in place of an older one; both newer: this one is late */
        u32 r0 = rank(0, serial), r1 = rank(1, serial);
        k = r0 <= r1 ? 0 : 1;
        if ((k ? r1 : r0) == 2) {
            ++link[2];
            return;
        }
        piece_serial[k] = serial;
        piece_parts[k] = 0;
    }
    u32 *a = pieces[k];
    if (piece_parts[k] & (1u << part))
        ++link[5];
    else if (part && !(piece_parts[k] & 1))
        ++link[4];
    for (u32 i = 0; i < 12; ++i)
        a[part * 12 + i] = w[i + 2];
    piece_parts[k] |= 1u << part;
    if (piece_parts[k] != 7)
        return;
    if (a[0] != PH_STATUS_MAGIC || a[1] != PH_VERSION ||
        a[PH_S_HEARTBEAT / 4] != a[PH_S_SEQ_END / 4] ||
        a[PH_S_OWNER_GENERATION / 4] != generation || snapshot_check(a) != a[PH_REPLY_CHECK]) {
        /* a copy that mixed replies: the piece stays, and the same packet read again whole can finish it */
        ++link[3];
        return;
    }
    for (u32 i = 0; i < PH_STATUS_WORDS; ++i)
        status[i] = a[i];
    ++link[1];
    if (reply_frame) {
        u32 gap = frame - reply_frame;
        if (gap > link[6])
            link[6] = gap;
        if (gap >= 750)
            ++link[7];
    }
    reply_frame = frame;
    if (!beating || status[PH_S_HEARTBEAT / 4] != beat) {
        beat = status[PH_S_HEARTBEAT / 4];
        beat_frame = frame;
        beating = 1;
    }
    taken_serial = serial;
    taken_any = 1;
    /* this snapshot and any before it are done; a newer one being assembled goes on */
    for (u32 j = 0; j < PIECES; ++j)
        if (!behind(serial, piece_serial[j]))
            piece_parts[j] = 0;
}
/* The tempo of the position suffix (core/pattern-position): word 5 holds BPM * 120 in its upper half. */
static u32 tempo_of(u32 flags)
{
    u32 tempo = flags >> 16;
    return tempo < 3600 || tempo > 36000 ? 0 : tempo;
}
/* The control words of this block: the published ones, the tempo and the SYNC time from the position suffix's word 5, the
 * block sequence at both ends and the checksum the DSP side checks. */
static void frame_words(u32 *c, u32 position_flags)
{
    for (u32 i = 0; i < PH_CONTROL_WORDS; ++i)
        c[i] = control[published][i];
    u32 tempo = tempo_of(position_flags);
    c[PH_C_TEMPO_120 / 4] = tempo;
    c[PH_C_SYNC_TIME / 4] = sync_frames(tempo);
    c[PH_C_SEQ / 4] = c[PH_C_SEQ_END / 4] = frame;
    u32 check = PH_CHECK_SALT;
    for (u32 i = 0; i < PH_CONTROL_WORDS - 1; ++i)
        check ^= c[i];
    c[PH_C_CHECK / 4] = check;
}
/* core/dsp-link calls this once a block, in the block interrupt, with the frame it is about to send. The phrase suffix
 * starts at 0x8b4 (ENTRY), the position suffix at 0xa7c. */
void phrase_write_frame(u32 queue, u32 entry, const volatile u16 *rec)
{
    u32 c[PH_CONTROL_WORDS];
    ++frame;
    reply(rec);
    frame_words(c, queued(queue, 0xa7c / 2 + 2 * 5));
    volatile u16 *out = (volatile u16 *)(queue + 4 * entry + 2);
    for (u32 i = 0; i < PH_CONTROL_WORDS; ++i) {
        out[0] = (u16)c[i];
        out[2] = (u16)(c[i] >> 16);
        out += 4;
    }
}
