/* core/rattle on the host: the cooking (cook.c), the control link (link.c, included for its state) over a fake core/dsp-link, and
 * each pattern's values (store.c, included without its firmware side) over fake native memory.
 *
 *   harness cook    stdin lines "drive tone sag cab out rout rat flags pattern track seq": one line of 16 hex words each
 *   harness exp2    stdin lines "x": one line "x 2^x" each
 *   harness link    the link's cases, checked here: prints "ok"
 *   harness store   the store's cases, checked here: prints "ok" */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/cf/link.c"
#define RATTLE_HOST
#include "../src/cf/store.c"

const u8 rt_stage_buf = 0;

/* the fake link: what dl_send_buf was given, and what the next calls answer */
static struct {
    u32 calls;
    u32 buf, word, len;
    const void *src;
    int send_result; /* the answer of dl_send_buf */
    int poll_result; /* the answer of dl_poll_tagged */
    u32 poll_state;
    u32 ticket;
} fk;

int dl_send_buf(u32 buf, u32 word, const void *src, u32 len, u32 *ticket)
{
    fk.calls++;
    fk.buf = buf;
    fk.word = word;
    fk.src = src;
    fk.len = len;
    if (fk.send_result == 0)
        *ticket = ++fk.ticket;
    return fk.send_result;
}

int dl_poll_tagged(u32 ticket, DlStatus *s)
{
    if (ticket != fk.ticket)
        return -1;
    s->state = fk.poll_state;
    return fk.poll_result;
}

/* word k of a track's record as the DSP reads it */
static u32 wire(u32 track, u32 k)
{
    const u8 *b = rt_wire[track] + 4u * k;
    return (u32)b[0] | (u32)b[1] << 8 | (u32)b[2] << 16 | (u32)b[3] << 24;
}

#define CHECK(c)                                                                                   \
    do {                                                                                           \
        if (!(c)) {                                                                                \
            fprintf(stderr, "line %d: %s\n", __LINE__, #c);                                        \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

static RattleSettings on(u8 rat)
{
    RattleSettings s;
    memset(&s, 0, sizeof s);
    s.drive = 40;
    s.tone = 64;
    s.sag = 20;
    s.cab = 1;
    s.rat = rat;
    s.flags = RATTLE_ON;
    s.pattern = 3;
    return s;
}

static void link_cases(void)
{
    RattleSettings s = on(100);
    u8 snapshot[4u * RATTLE_REC_WORDS];
    CHECK(sizeof(RattleSettings) == 12);
    /* nothing changed: nothing is sent */
    rattle_tick();
    CHECK(fk.calls == 0);
    CHECK(rattle_set(16, &s) == -2 && rattle_set(0, 0) == -2);
    /* one track: its record, at its words */
    CHECK(rattle_set(3, &s) == 0);
    rattle_tick();
    CHECK(fk.calls == 1 && fk.word == 48 && fk.len == 64 && fk.src == rt_wire[3]);
    CHECK(wire(3, 0) == (1u << 24 | 1u) && wire(3, 15) == wire(3, 0) &&
          wire(3, 8) == (3u << 8 | 3u));
    CHECK(rattle_stats.cooked == 1 && rattle_stats.sent == 1);
    /* in flight: a change waits, the bytes on the wire stay as they are */
    memcpy(snapshot, rt_wire[3], sizeof snapshot);
    s.rat = 50;
    rattle_set(3, &s);
    rattle_set(5, &s);
    rattle_tick();
    CHECK(fk.calls == 1 && memcmp(snapshot, rt_wire[3], sizeof snapshot) == 0 &&
          rattle_stats.cooked == 1);
    /* done: both are cooked and go as one span, tracks 3 to 5 */
    fk.poll_result = 1;
    fk.poll_state = DL_DONE;
    rattle_tick();
    CHECK(rattle_stats.confirmed == 1 && rattle_stats.cooked == 3);
    CHECK(fk.calls == 2 && fk.word == 48 && fk.len == 3 * 64 && fk.src == rt_wire[3]);
    CHECK(wire(3, 0) == (1u << 24 | 2u) && wire(5, 0) == (1u << 24 | 1u));
    CHECK(wire(4, 0) == 0 &&
          wire(4, 15) == 0); /* a track never set: a zero record, which the DSP never publishes */
    /* an error: the same records go again, not cooked again */
    fk.poll_state = 3;
    memcpy(snapshot, rt_wire[3], sizeof snapshot);
    rattle_tick();
    CHECK(rattle_stats.again == 1 && rattle_stats.cooked == 3);
    CHECK(fk.calls == 3 && fk.word == 48 && fk.len == 3 * 64 &&
          memcmp(snapshot, rt_wire[3], sizeof snapshot) == 0);
    /* another sender's transfer came after ours (a stale ticket): ours goes again */
    fk.ticket += 7;
    fk.poll_state = DL_DONE;
    rattle_tick();
    CHECK(rattle_stats.again == 2 && fk.calls == 4 && fk.len == 3 * 64);
    /* the link is busy: kept, and sent at the next tick */
    rattle_tick(); /* the transfer of the last tick is done */
    CHECK(rattle_stats.confirmed == 2 && fk.calls == 4);
    s.rat = 0;
    rattle_set(9, &s);
    fk.send_result = -1;
    rattle_tick();
    CHECK(fk.calls == 5 && rattle_stats.busy == 1 && rt_dirty == 1u << 9 && !rt_ticket);
    fk.send_result = 0;
    rattle_tick();
    CHECK(fk.calls == 6 && fk.word == 144 && fk.len == 64 && rattle_stats.sent == 5 &&
          rattle_stats.cooked == 4);
    /* an invalid start is counted, and the record stays dirty */
    rattle_tick();
    rattle_set(15, &s);
    fk.send_result = -2;
    rattle_tick();
    CHECK(rattle_stats.refused == 1 && rt_dirty == 1u << 15);
    /* a cleared track: version 0, still its own track and pattern */
    fk.send_result = 0;
    s.flags = 0;
    rattle_set(15, &s);
    rattle_tick();
    CHECK(fk.calls == 8 && fk.word == 240 && wire(15, 0) == 2u && wire(15, 15) == 2u);
    CHECK(wire(15, 2) == 0 && wire(15, 8) == (3u << 8 | 15u));
    printf("ok\n");
}

/* ---- store.c's host side: native memory for the temporaries (four pattern-sized buffers from TEMP_BASE), the heap, the mask ---- */
#define TEMP_BASE 0x42000000u
static u8 temp_memory[4 * RT_PATTERN_BYTES];
static u32 allocations;

const u8 *rt_native(u32 address)
{
    if (address < TEMP_BASE || address - TEMP_BASE >= sizeof temp_memory)
        abort();
    return temp_memory + (address - TEMP_BASE);
}

void *rt_fw_alloc(u32 size)
{
    allocations++;
    return malloc(size);
}

u32 dkrt_irq_mask(void)
{
    return 0;
}

void dkrt_irq_restore(u32 sr)
{
    (void)sr;
}

static u32 pattern_at(u32 i)
{
    return RT_PROJECT_PATTERNS + i * RT_PATTERN_BYTES;
}

static RattleSettings values(u32 pattern, u32 track)
{
    RattleSettings s;
    rattle_values(pattern, track, &s);
    return s;
}

static RattleSettings custom(u8 drive, u8 rat, s8 out)
{
    RattleSettings s;
    rattle_defaults(&s, 0);
    s.drive = drive;
    s.rat = rat;
    s.out = out;
    return s;
}

static void store_cases(void)
{
    RattleSettings s = custom(90, 100, -6), d;
    RtPattern a, b;
    u8 entry[RATTLE_ENTRY_MAX + 8];
    u32 n, i, tmp = TEMP_BASE, tmp2 = TEMP_BASE + RT_PATTERN_BYTES;
    rattle_defaults(&d, 0);

    /* the initial values are not kept: no store is taken for them */
    CHECK(!rattle_store_put(3, 0, &d) && !rattle_store && !allocations);
    s = values(3, 0);
    CHECK(s.drive == 40 && s.tone == 64 && s.sag == 20 && s.cab == 1 && s.rat == 0 && !s.flags &&
          s.pattern == 3);
    CHECK(rattle_pattern_entry(pattern_at(3), entry, sizeof entry) == 0);

    /* a value that is not the initial one: the store, RATTLE_ON, and the owner pattern */
    s = custom(90, 100, -6);
    CHECK(rattle_store_put(3, 0, &s) && allocations == 1 && rattle_store);
    CHECK(!rattle_store_put(3, 0, &s)); /* unchanged */
    s = values(3, 0);
    CHECK(s.drive == 90 && s.rat == 100 && s.out == -6 && s.flags == RATTLE_ON && s.pattern == 3);
    CHECK(!values(3, 1).flags && !values(4, 0).flags);
    /* back to the initial values: no longer kept */
    CHECK(rattle_store_put(3, 0, &d) && !values(3, 0).flags);

    /* the entry: tracks 0 and 15, the round trip, and what does not decode */
    zero(&a, sizeof a);
    s = custom(127, 64, 6);
    s.cab = 2;
    s.rout = 1;
    pack(a.v[0], &s);
    pack(a.v[15], &d); /* initial: not in the entry */
    s = custom(0, 1, -18);
    pack(a.v[15], &s);
    n = rattle_entry_encode(&a, entry, sizeof entry);
    CHECK(n == 3 + 2 * 7 + 2 && entry[0] == RATTLE_ENTRY_VERSION && entry[1] == 0x80 &&
          entry[2] == 1);
    CHECK(rattle_entry_decode(&b, entry, n) && !memcmp(&a, &b, sizeof a));
    CHECK(rattle_entry_encode(&a, entry, n - 1) == 0); /* does not fit */
    entry[5] ^= 1;
    CHECK(!rattle_entry_decode(&b, entry, n) && empty(&b));
    entry[5] ^= 1;
    entry[0] = 2;
    CHECK(!rattle_entry_decode(&b, entry, n));
    entry[0] = RATTLE_ENTRY_VERSION;
    CHECK(!rattle_entry_decode(&b, entry, n - 1) && !rattle_entry_decode(&b, 0, 0));
    /* values past their ranges are stored as their limits */
    {
        u8 raw[3 + 7 + 2] = {RATTLE_ENTRY_VERSION, 0, 2, 200, 200, 200, 9, 100, 3, 200};
        u32 crc = crc16(raw, 10);
        raw[10] = (u8)(crc >> 8);
        raw[11] = (u8)crc;
        CHECK(rattle_entry_decode(&b, raw, sizeof raw));
        CHECK(b.v[1][0] == 127 && b.v[1][1] == 127 && b.v[1][2] == 127 && b.v[1][3] == 2 &&
              b.v[1][4] == 6 && b.v[1][5] == 1 && b.v[1][6] == 127 && b.v[1][RT_SET] == 1);
    }

    /* save and load: pattern 3's entry loads into pattern 9; a missing entry leaves a pattern without values */
    s = custom(90, 100, -6);
    rattle_store_put(3, 2, &s);
    n = rattle_pattern_entry(pattern_at(3), entry, sizeof entry);
    CHECK(n == 3 + 7 + 2);
    rattle_pattern_load(pattern_at(9), entry, n);
    CHECK(values(9, 2).rat == 100 && values(9, 2).flags && !values(9, 0).flags);
    rattle_pattern_load(pattern_at(9), 0, 0);
    CHECK(!values(9, 2).flags);
    entry[4] ^= 0x40;
    rattle_pattern_load(pattern_at(9), entry, n);
    CHECK(!values(9, 2).flags && rattle_store_info.invalid == 1);
    entry[4] ^= 0x40;

    /* a pattern copy between patterns of the project, and from one without values */
    rattle_pattern_copied(pattern_at(5), pattern_at(3), RT_PATTERN_BYTES);
    CHECK(values(5, 2).rat == 100);
    rattle_pattern_copied(pattern_at(5), pattern_at(8), RT_PATTERN_BYTES);
    CHECK(!values(5, 2).flags);

    /* through a clipboard: the copy keeps the values in a sealed temporary; the paste takes them while the bytes still match */
    for (i = 0; i < sizeof temp_memory; i++)
        temp_memory[i] = (u8)(i * 31u);
    rattle_pattern_copied(tmp, pattern_at(3), RT_PATTERN_BYTES);
    s = custom(10, 20, 0);
    rattle_store_put(3, 2, &s); /* an edit after the copy */
    rattle_pattern_copied(pattern_at(6), tmp, RT_PATTERN_BYTES);
    CHECK(values(6, 2).rat == 100 && values(6, 2).drive == 90);
    /* the clipboard's bytes changed: the temporary no longer matches, so a paste from there has no values */
    temp_memory[10] ^= 0xff;
    rattle_pattern_copied(pattern_at(7), tmp, RT_PATTERN_BYTES);
    CHECK(!values(7, 2).flags);
    temp_memory[10] ^= 0xff;
    /* an undo buffer of the pasted pattern, then the undo */
    rattle_pattern_copied(tmp2, pattern_at(6), RT_PATTERN_BYTES);
    rattle_pattern_copied(pattern_at(6), pattern_at(8), RT_PATTERN_BYTES);
    CHECK(!values(6, 2).flags);
    rattle_pattern_copied(pattern_at(6), tmp2, RT_PATTERN_BYTES);
    CHECK(values(6, 2).rat == 100);

    /* a track copy: pattern 3 track 2 (now 10/20) to pattern 4 track 7, through a track clipboard and back */
    rattle_pattern_copied(pattern_at(4) + 7 * RT_TRACK_BYTES, pattern_at(3) + 2 * RT_TRACK_BYTES,
                          RT_TRACK_BYTES);
    CHECK(values(4, 7).rat == 20 && values(4, 7).drive == 10 && !values(4, 2).flags);
    rattle_pattern_copied(tmp + 3, pattern_at(4) + 7 * RT_TRACK_BYTES, RT_TRACK_BYTES);
    rattle_pattern_copied(pattern_at(4) + 9 * RT_TRACK_BYTES, tmp + 3, RT_TRACK_BYTES);
    CHECK(values(4, 9).rat == 20);
    /* a track without values copied over one with them clears it */
    rattle_pattern_copied(pattern_at(4) + 9 * RT_TRACK_BYTES, pattern_at(4) + 0 * RT_TRACK_BYTES,
                          RT_TRACK_BYTES);
    CHECK(!values(4, 9).flags && values(4, 7).flags);

    /* the native track clear and pattern reset, and a fill of a pattern */
    rattle_track_clear(7, pattern_at(4) + 7 * RT_TRACK_BYTES);
    CHECK(!values(4, 7).flags && rattle_store_info.clears == 1);
    rattle_track_clear(6, pattern_at(4) + 7 * RT_TRACK_BYTES); /* not the track's data: nothing */
    CHECK(values(6, 2).flags);
    rattle_pattern_reset(pattern_at(6));
    CHECK(!values(6, 2).flags && values(3, 2).flags);
    rattle_pattern_cleared(pattern_at(3), RT_PATTERN_BYTES);
    CHECK(!values(3, 2).flags);

    /* 16 temporaries: a 17th copy takes the oldest's place */
    s = custom(50, 60, 0);
    rattle_store_put(1, 1, &s);
    for (i = 0; i < RT_TEMPS + 1u; i++)
        rattle_pattern_copied(TEMP_BASE + 2u * i, pattern_at(1), RT_PATTERN_BYTES);
    CHECK(!find_temp(TEMP_BASE) && find_temp(TEMP_BASE + 2u) &&
          find_temp(TEMP_BASE + 2u * RT_TEMPS));
    rattle_pattern_copied(pattern_at(2), TEMP_BASE + 2u * RT_TEMPS, RT_PATTERN_BYTES);
    CHECK(values(2, 1).rat == 60);
    /* a load into memory that is no pattern of the project (a pattern read from the card into a buffer) */
    n = rattle_pattern_entry(pattern_at(1), entry, sizeof entry);
    rattle_pattern_load(tmp2, entry, n);
    rattle_pattern_copied(pattern_at(11), tmp2, RT_PATTERN_BYTES);
    CHECK(values(11, 1).rat == 60);
    CHECK(allocations == 1);

    /* the marks for the working copy: every change of a pattern of the project but a load; nothing for an unchanged copy */
    for (i = 0; i < RT_PATTERNS / 32; i++)
        rattle_unwritten[i] = 0;
#define MARKED(p) (rattle_unwritten[(p) >> 5] >> ((p) & 31) & 1u)
    rattle_pattern_load(pattern_at(12), entry, n);
    rattle_pattern_load(pattern_at(11), 0, 0);
    CHECK(!MARKED(12) && !MARKED(11) && values(12, 1).rat == 60 && !values(11, 1).flags);
    rattle_pattern_copied(pattern_at(13), pattern_at(12), RT_PATTERN_BYTES);
    CHECK(MARKED(13) && !MARKED(12));
    rattle_unwritten[0] = 0;
    rattle_pattern_copied(pattern_at(13), pattern_at(12),
                          RT_PATTERN_BYTES); /* the same values again */
    rattle_pattern_copied(pattern_at(14), pattern_at(15), RT_PATTERN_BYTES); /* none over none */
    CHECK(!MARKED(13) && !MARKED(14));
    rattle_pattern_copied(pattern_at(14) + RT_TRACK_BYTES, pattern_at(13) + RT_TRACK_BYTES,
                          RT_TRACK_BYTES);
    CHECK(MARKED(14));
    rattle_pattern_cleared(pattern_at(13), RT_PATTERN_BYTES);
    rattle_track_clear(1, pattern_at(12) + RT_TRACK_BYTES);
    CHECK(MARKED(13) && MARKED(12));
    s = custom(1, 2, 3);
    rattle_store_put(40, 4, &s);
    CHECK(MARKED(40));
    printf("ok\n");
}

/* the model of the view's controls (controls.c), one stdin line each:
 *   t CELL VALUE STEPS   -> the value after the turn
 *   x CELL VALUE         -> the value's text
 *   p CELL VALUE         -> what put returns and get then reads, over the defaults
 *   c CELL               -> "LABEL LOW HIGH INITIAL KIND" (LABEL "-" for none)
 *   d PATTERN            -> the defaults: drive tone sag cab out rout rat flags pattern */
static void controls_lines(void)
{
    char line[256], text[16];
    int a, b, c;
    RattleSettings s;
    while (fgets(line, sizeof line, stdin)) {
        if (sscanf(line, "t %d %d %d", &a, &b, &c) == 3) {
            printf("%d\n", rattle_turn((u32)a, b, c));
        } else if (sscanf(line, "x %d %d", &a, &b) == 2) {
            rattle_text(text, (u32)a, b);
            printf("%s\n", text);
        } else if (sscanf(line, "p %d %d", &a, &b) == 2) {
            int put;
            rattle_defaults(&s, 0);
            put = rattle_put(&s, (u32)a, b);
            printf("%d %d\n", put, rattle_get(&s, (u32)a));
        } else if (sscanf(line, "c %d", &a) == 1) {
            const RattleControl *k = rattle_control((u32)a);
            printf("%s %d %d %d %d\n", k->label[0] ? k->label : "-", k->low, k->high, k->initial,
                   k->kind);
        } else if (sscanf(line, "d %d", &a) == 1) {
            memset(&s, 0xee, sizeof s);
            rattle_defaults(&s, (u32)a);
            printf("%d %d %d %d %d %d %d %d %d\n", s.drive, s.tone, s.sag, s.cab, s.out, s.rout,
                   s.rat, s.flags, s.pattern);
        } else {
            exit(3);
        }
    }
}

int main(int argc, char **argv)
{
    char line[256];
    if (argc < 2)
        return 2;
    if (!strcmp(argv[1], "link")) {
        link_cases();
        return 0;
    }
    if (!strcmp(argv[1], "store")) {
        store_cases();
        return 0;
    }
    if (!strcmp(argv[1], "controls")) {
        controls_lines();
        return 0;
    }
    while (fgets(line, sizeof line, stdin)) {
        if (!strcmp(argv[1], "exp2")) {
            float x = strtof(line, 0);
            printf("%.9g %.9g\n", (double)x, (double)rattle_exp2(x));
        } else {
            RattleSettings s;
            int v[11], j;
            u32 rec[RATTLE_REC_WORDS];
            if (sscanf(line, "%d %d %d %d %d %d %d %d %d %d %d", &v[0], &v[1], &v[2], &v[3], &v[4],
                       &v[5], &v[6], &v[7], &v[8], &v[9], &v[10]) != 11)
                return 3;
            memset(&s, 0, sizeof s);
            s.drive = (u8)v[0];
            s.tone = (u8)v[1];
            s.sag = (u8)v[2];
            s.cab = (u8)v[3];
            s.out = (s8)v[4];
            s.rout = (u8)v[5];
            s.rat = (u8)v[6];
            s.flags = (u8)v[7];
            s.pattern = (u8)v[8];
            rattle_cook(rec, &s, (u32)v[9], (u32)v[10]);
            for (j = 0; j < (int)RATTLE_REC_WORDS; j++)
                printf("%08x%c", rec[j], j + 1 < (int)RATTLE_REC_WORDS ? ' ' : '\n');
        }
    }
    return 0;
}
