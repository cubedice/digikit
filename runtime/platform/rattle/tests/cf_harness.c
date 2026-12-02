/* core/rattle on the host: the cooking (cook.c) and the control link (link.c, included for its state) over a fake core/dsp-link.
 *
 *   harness cook    stdin lines "drive tone sag cab out rout rat flags pattern track seq": one line of 16 hex words each
 *   harness exp2    stdin lines "x": one line "x 2^x" each
 *   harness link    the link's cases, checked here: prints "ok" */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/cf/link.c"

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
