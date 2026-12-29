#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../src/model.h"
/* The home: the values as the page sets them, and the engine's status as the home last had it. */
static uint32_t command;
uint32_t dkrt_aux_command(void)
{
    return command;
}
uint32_t dkrt_aux_confirm(uint32_t route)
{
    command = AX_TAG | (route << AX_MODE_SHIFT);
    return 1;
}
void dkrt_aux_push(uint32_t send)
{
    command ^= send ? AX_CUT : AX_PANIC;
}
void dkrt_aux_turn(uint32_t send, int32_t delta)
{
    if (command)
        command += (uint32_t)delta << (send ? 0 : 8);
}
static uint32_t xfad, arms, drops, st_words[LS_WORDS], st_fresh;
static uint16_t wave_override[LS_WAVE_COLUMNS];
static uint32_t write_column = LS_WAVE_COLUMNS;
uint32_t dkrt_loop_wave_peaks(uint16_t out[LS_WAVE_COLUMNS])
{
    memcpy(out, wave_override, sizeof(wave_override));
    return write_column;
}
uint32_t dkrt_loop_status(uint32_t *out)
{
    memcpy(out, st_words, sizeof(st_words));
    return st_fresh;
}
/* The engine: BLOCKS more blocks of its heartbeat, in which it read the home's ARM counter (each change of it toggles ARM). */
static uint32_t engine_arms;
static void engine(uint32_t blocks)
{
    if (arms != engine_arms)
        st_words[LS_STATE] ^= LS_ARMED;
    engine_arms = arms;
    st_words[LS_MAGIC] = LS_MAGIC_VALUE;
    st_words[LS_HEARTBEAT] += blocks;
    st_fresh = 1;
}
static uint32_t armed(void)
{
    return (st_words[LS_STATE] & LS_ARMED) != 0;
}
/* The engine's blocks, and the page reading the status as its update slot does. */
static void run(LoopUi *s, uint32_t blocks)
{
    engine(blocks);
    ld_observe(s, st_words, st_fresh);
}
uint32_t dkrt_loop_get(uint32_t index)
{
    return index == LP_XFAD ? xfad : index == LP_ARM ? arms : index == LP_DROP ? drops : 0;
}
void dkrt_loop_xfad(uint32_t value)
{
    assert(value <= LP_MAX);
    xfad = value;
}
void dkrt_loop_arm(void)
{
    ++arms;
}
void dkrt_loop_drop(void)
{
    ++drops;
}
static void init(LoopUi *s)
{
    memset(s, 0, sizeof(*s));
    s->active = 1;
    xfad = arms = drops = engine_arms = 0;
    memset(st_words, 0, sizeof(st_words));
    st_fresh = 0;
}
static void controls(void)
{
    LoopUi s;
    init(&s);
    /* H and LEVEL are the crossfader: a tick is a step, the ends are LIVE and LOOP. */
    assert(ld_turn(&s, LD_H, 5) == LD_OWN && xfad == 5);
    assert(ld_turn(&s, LD_LEVEL, 3) == LD_OWN && xfad == 8);
    assert(ld_turn(&s, LD_H, -2) == LD_OWN && xfad == 6);
    assert(ld_turn(&s, LD_LEVEL, 500) == LD_OWN && xfad == LP_MAX);
    assert(ld_turn(&s, LD_H, -500) == LD_OWN && xfad == 0);
    /* A to D, F and G are taken and move nothing. */
    xfad = 40;
    for (uint32_t encoder = 0; encoder < LD_H; ++encoder)
        if (encoder != LD_E)
            assert(ld_turn(&s, encoder, 9) == LD_OWN);
    assert(xfad == 40 && !arms && !drops);
    assert(ld_turn(&s, 9, 1) == LD_PASS);

    /* The press of H is ARM: once a press, whatever follows it; its release is this page's. */
    assert(ld_key(&s, LD_PUSH + LD_H, LD_PRESS, 0) == LD_OWN && arms == 1);
    assert(ld_key(&s, LD_PUSH + LD_H, LD_REPEAT, 0) == LD_OWN && arms == 1);
    assert(ld_key(&s, LD_PUSH + LD_H, LD_CHORD, 0) == LD_OWN && arms == 1);
    assert(ld_key(&s, LD_PUSH + LD_H, LD_RELEASE, 0) == LD_OWN && arms == 1);
    assert(ld_key(&s, LD_PUSH + LD_H, LD_RELEASE, 0) == LD_PASS);
    /* A second press takes the arm back: the engine toggles on every change of the counter. */
    assert(ld_key(&s, LD_PUSH + LD_H, LD_PRESS, 0) == LD_OWN && arms == 2);
    /* Its release is lost under another view: the next press is a press again. */
    s.active = 0;
    s.active = 1;
    assert(ld_key(&s, LD_PUSH + LD_H, LD_PRESS, 0) == LD_OWN && arms == 3);
    assert(ld_key(&s, LD_PUSH + LD_H, LD_RELEASE, 0) == LD_OWN);
    /* The presses of A to D, F and G are taken and do nothing. */
    for (uint32_t i = 0; i < LD_H; ++i) {
        if (i == LD_E)
            continue;
        assert(ld_key(&s, LD_PUSH + i, LD_PRESS, 0) == LD_OWN);
        assert(ld_key(&s, LD_PUSH + i, LD_RELEASE, 0) == LD_OWN);
    }
    assert(arms == 3 && !drops && xfad == 40);

    /* FUNC + NO drops the loop; NO alone, and every other key, is the stock view's. */
    assert(ld_key(&s, LD_NO, LD_PRESS, 1) == LD_OWN && drops == 1);
    assert(ld_key(&s, LD_NO, LD_RELEASE, 1) == LD_OWN && drops == 1);
    assert(ld_key(&s, LD_NO, LD_PRESS, 0) == LD_PASS &&
           ld_key(&s, LD_NO, LD_RELEASE, 0) == LD_PASS);
    /* a press that comes as a chord notice while FUNC is down */
    assert(ld_key(&s, LD_NO, LD_CHORD, 1) == LD_OWN && drops == 2);
    assert(ld_key(&s, LD_NO, LD_RELEASE, 1) == LD_OWN);
    assert(ld_key(&s, 5, LD_PRESS, 1) == LD_PASS && ld_key(&s, 11, LD_PRESS, 0) == LD_PASS);
    assert(ld_key(&s, 64, LD_PRESS, 0) == LD_PASS);
    assert(drops == 2);

    /* A page that is not on top takes nothing, but gives back a key it took. */
    assert(ld_key(&s, LD_PUSH + LD_H, LD_PRESS, 0) == LD_OWN && arms == 4);
    s.active = 0;
    assert(ld_key(&s, LD_PUSH + LD_H, LD_RELEASE, 0) == LD_OWN);
    assert(ld_key(&s, LD_PUSH + LD_H, LD_PRESS, 0) == LD_PASS && arms == 4);
    assert(ld_key(&s, LD_NO, LD_PRESS, 1) == LD_PASS && drops == 2);
    assert(ld_turn(&s, LD_H, 3) == LD_PASS && xfad == 40);
    assert(ld_turn(&s, LD_E, 3) == LD_PASS && ld_key(&s, LD_PUSH + LD_E, LD_PRESS, 0) == LD_PASS &&
           arms == 4);
}
/* E is ARM, where its label is: a press toggles, a turn to the right arms and to the left disarms. */
static void arm_on_e(void)
{
    LoopUi s;
    init(&s);
    run(&s, 32);
    /* A turn to the right arms; more turns to the right before the engine shows it do not take it back. */
    assert(ld_turn(&s, LD_E, 1) == LD_OWN && arms == 1);
    assert(ld_turn(&s, LD_E, 2) == LD_OWN && ld_turn(&s, LD_E, 1) == LD_OWN && arms == 1);
    run(&s, 4);
    assert(armed());
    assert(ld_turn(&s, LD_E, 1) == LD_OWN && arms == 1);
    /* To the left: disarmed, once. */
    assert(ld_turn(&s, LD_E, -1) == LD_OWN && arms == 2);
    assert(ld_turn(&s, LD_E, -3) == LD_OWN && arms == 2);
    run(&s, 4);
    assert(!armed() && ld_turn(&s, LD_E, -1) == LD_OWN && arms == 2);
    /* A turn of 0 does nothing. */
    assert(ld_turn(&s, LD_E, 0) == LD_OWN && arms == 2);
    /* A press of E toggles: armed, then a turn to the right before the engine shows it keeps it armed. */
    assert(ld_key(&s, LD_PUSH + LD_E, LD_PRESS, 0) == LD_OWN && arms == 3);
    assert(ld_key(&s, LD_PUSH + LD_E, LD_RELEASE, 0) == LD_OWN);
    assert(ld_turn(&s, LD_E, 1) == LD_OWN && arms == 3);
    run(&s, 4);
    assert(armed());
    assert(ld_key(&s, LD_PUSH + LD_E, LD_PRESS, 0) == LD_OWN && arms == 4);
    assert(ld_key(&s, LD_PUSH + LD_E, LD_REPEAT, 0) == LD_OWN && arms == 4);
    assert(ld_key(&s, LD_PUSH + LD_E, LD_RELEASE, 0) == LD_OWN);
    run(&s, 4);
    assert(!armed());
    /* H's press is ARM as well. */
    assert(ld_key(&s, LD_PUSH + LD_H, LD_PRESS, 0) == LD_OWN && arms == 5);
    assert(ld_key(&s, LD_PUSH + LD_H, LD_RELEASE, 0) == LD_OWN);
    run(&s, 4);
    assert(armed());
    /* An armed change took the loop and used the arm up: the status says so, and a turn to the right arms again. */
    st_words[LS_STATE] &= ~(uint32_t)LS_ARMED;
    run(&s, 4);
    assert(ld_turn(&s, LD_E, 1) == LD_OWN && arms == 6);
    run(&s, 4);
    assert(armed());
    /* What the page asked for counts LD_ARM_SETTLE blocks at most: an engine that does not show it is followed again. */
    assert(ld_turn(&s, LD_E, -1) == LD_OWN && arms == 7);
    engine_arms = arms; /* the engine missed it */
    run(&s, LD_ARM_SETTLE - 1);
    assert(armed() && ld_turn(&s, LD_E, -1) == LD_OWN && arms == 7);
    run(&s, 1);
    assert(ld_turn(&s, LD_E, -1) == LD_OWN && arms == 8);
    /* Without a fresh status every press is a change of the counter, as before. */
    st_fresh = 0;
    assert(ld_key(&s, LD_PUSH + LD_E, LD_PRESS, 0) == LD_OWN && arms == 9);
    assert(ld_key(&s, LD_PUSH + LD_E, LD_RELEASE, 0) == LD_OWN);
    assert(ld_key(&s, LD_PUSH + LD_E, LD_PRESS, 0) == LD_OWN && arms == 10);
    assert(xfad == 0 && drops == 0);
}
static void same(const char *got, const char *want)
{
    if (strcmp(got, want)) {
        fprintf(stderr, "got \"%s\", want \"%s\"\n", got, want);
        assert(0);
    }
}
static uint32_t bits(float f)
{
    uint32_t u;
    memcpy(&u, &f, 4);
    return u;
}
/* A status: state bits, the loop's frames and steps, the frames and steps of the cycle that plays, its step, the
 * loop's phase and the crossfader as applied. */
static void status(uint32_t *w, uint32_t state, uint32_t loop_frames, uint32_t loop_steps,
                   uint32_t next_frames, uint32_t steps, uint32_t step, uint32_t phase, float gain)
{
    memset(w, 0, 4 * LS_WORDS);
    w[LS_MAGIC] = LS_MAGIC_VALUE;
    w[LS_STATE] = state;
    w[LS_LOOP_FRAMES] = loop_frames;
    w[LS_NEXT_FRAMES] = next_frames;
    w[LS_PHASE] = phase;
    w[LS_GAIN] = bits(gain);
    w[LS_STEPS] = loop_steps | (steps << 8) | (step << 16);
    w[LS_CAPACITY] = 1031680;
}
static void texts(void)
{
    uint32_t w[LS_WORDS];
    LoopPage p;
    char t[16];
    ld_time(t, 18000);
    same(t, "375 MS");
    ld_time(t, 96000);
    same(t, "2.00 S");
    ld_time(t, 371520);
    same(t, "7.74 S");
    ld_time(t, 1031680);
    same(t, "21.5 S");

    /* Nothing plays, no loop. */
    status(w, 0, 0, 0, 0, 0, 0, 0, 0);
    ld_page(w, 1, 0, &p);
    same(p.title, "OVERLOOP");
    same(p.state, "IDLE");
    same(p.line1, "NO LOOP");
    same(p.line2, "");
    same(p.arm, "OFF");
    same(p.xfad, "LIVE");
    assert(!p.armed && !p.loop && p.mark == LD_NO_MARK && p.fader == 0);
    /* A pattern plays: its cycle, and the mark at its step. */
    status(w, LS_TRACK, 0, 0, 96000, 16, 4, 0, 0);
    ld_page(w, 1, 64, &p);
    same(p.line2, "CYCLE 16 ST 2.00 S");
    same(p.xfad, "64");
    /* without a loop the fader stands where XFAD is: the engine plays LIVE until a loop is taken */
    assert(p.mark == 250 && p.fader == 64);
    /* Armed: what the next change keeps. */
    status(w, LS_TRACK | LS_ARMED, 0, 0, 371520, 64, 32, 0, 0);
    ld_page(w, 1, 0, &p);
    same(p.state, "ARMED");
    same(p.line1, "NEXT CHANGE KEEPS");
    same(p.line2, "64 ST 7.74 S");
    same(p.arm, "ON");
    assert(p.armed && p.mark == 500);
    /* Armed while nothing plays: a change now takes nothing. */
    status(w, LS_ARMED, 0, 0, 0, 0, 0, 0, 0);
    ld_page(w, 1, 0, &p);
    same(p.line2, "NOTHING YET");
    /* Armed with a cycle longer than the buffer: the page says what will be kept. */
    status(w, LS_TRACK | LS_ARMED | LS_NEXT_CUT, 0, 0, 1536000, 128, 0, 0, 0);
    ld_page(w, 1, 0, &p);
    same(p.line2, "LAST 21.5 S ONLY");
    /* A loop at LOOP. */
    status(w, LS_LOOP | LS_TRACK, 96000, 16, 96000, 16, 3, 24000, 1.0f);
    ld_page(w, 1, LP_MAX, &p);
    same(p.state, "LOOP");
    same(p.line1, "LOOP 16 ST 2.00 S");
    same(p.line2, "");
    same(p.xfad, "LOOP");
    assert(p.loop && p.mark == 250 && p.fader == 127);
    /* The crossfader half way: the fader shows what sounds. */
    status(w, LS_LOOP, 96000, 16, 0, 0, 0, 95999, 0.5f);
    ld_page(w, 1, 64, &p);
    assert(p.fader == 63 && p.mark == 999);
    /* A loop at LIVE stays held. */
    status(w, LS_LOOP, 96000, 16, 0, 0, 0, 0, 0.0f);
    ld_page(w, 1, 0, &p);
    same(p.state, "LOOP");
    same(p.xfad, "LIVE");
    assert(p.fader == 0 && p.mark == 0);
    /* A loop that was cut, and armed again. */
    status(w, LS_LOOP | LS_CUT, 1031680, 128, 0, 0, 0, 0, 1.0f);
    ld_page(w, 1, LP_MAX, &p);
    same(p.line1, "LOOP 128 ST 21.5 S");
    same(p.line2, "CUT TO ITS LAST PART");
    status(w, LS_LOOP | LS_ARMED | LS_TRACK, 96000, 16, 48000, 8, 0, 0, 1.0f);
    ld_page(w, 1, LP_MAX, &p);
    same(p.state, "LOOP+ARM");
    same(p.line2, "8 ST 1.00 S");
    /* No status from the engine. */
    ld_page(w, 0, 30, &p);
    same(p.state, "NO LINK");
    same(p.line1, "");
    same(p.xfad, "30");
    assert(!p.loop && !p.armed && p.mark == LD_NO_MARK && p.fader == 30);
}
/* A canvas that checks what the page draws: inside the screen, every text inside its place. */
typedef struct {
    uint32_t boxes, texts, inverted;
    uint8_t dots[64][128];
    /* the texts drawn, their centres and tops */
    char text[16][28];
    int x[16], y[16];
} Drawn;
/* The centre of text S, or -1000 when it was not drawn; *Y its top. */
static int where(const Drawn *d, const char *s, int *y)
{
    for (uint32_t i = 0; i < d->texts && i < 16; ++i)
        if (!strcmp(d->text[i], s)) {
            *y = d->y[i];
            return d->x[i];
        }
    return -1000;
}
/* The stock FX view keeps the header (rows 0 to 9), the effect's tab (x 0 to 15 above row 38) and the page indicator
 * (x 124 to 127): the page draws its body and clears the level strip's place under the tab, nothing else. */
static void drawn_box(void *ctx, int x, int y, int w, int h, int ink)
{
    Drawn *d = ctx;
    assert(x >= 0 && y >= 10 && w > 0 && h > 0 && x + w <= 124 && y + h <= 64);
    assert(x >= 16 || y >= 38);
    assert(ink == 0 || ink == 1);
    for (int j = y; j < y + h; ++j)
        memset(&d->dots[j][x], ink, w);
    ++d->boxes;
}
static void drawn_text(void *ctx, int x, int y, const char *s, int ink)
{
    Drawn *d = ctx;
    /* The label font is at most 5 pixels a character with its gap, and 5 high. */
    int half = ((int)strlen(s) * 5 + 1) / 2;
    if (!(*s && x - half >= 16 && x + half <= 124 && y >= 10 && y + 5 <= 64)) {
        fprintf(stderr, "text \"%s\" at %d,%d leaves the screen\n", s, x, y);
        assert(0);
    }
    if (d->texts < 16) {
        strncpy(d->text[d->texts], s, 27);
        d->text[d->texts][27] = 0;
        d->x[d->texts] = x;
        d->y[d->texts] = y;
    }
    ++d->texts;
    d->inverted += !ink;
}
static void rendering(void)
{
    uint32_t w[LS_WORDS];
    LoopPage p;
    Drawn d = {0};
    LoopCanvas c = {&d, drawn_box, drawn_text};
    /* every state at both ends of the crossfader and of the timeline */
    static const uint32_t states[] = {0,
                                      LS_TRACK,
                                      LS_TRACK | LS_ARMED,
                                      LS_ARMED,
                                      LS_TRACK | LS_ARMED | LS_NEXT_CUT,
                                      LS_LOOP,
                                      LS_LOOP | LS_CUT,
                                      LS_LOOP | LS_ARMED | LS_TRACK};
    for (uint32_t i = 0; i < sizeof(states) / sizeof(*states); ++i)
        for (uint32_t end = 0; end < 2; ++end) {
            status(w, states[i], 1031680, 128, 1536000, 128, end ? 127 : 0, end ? 1031679 : 0,
                   end ? 1.0f : 0.0f);
            memset(&d, 0, sizeof(d));
            ld_page(w, 1, end ? LP_MAX : 0, &p);
            assert(strlen(p.line1) <= 24 && strlen(p.line2) <= 24);
            ld_render(&p, &c, 0, 0);
            /* the line under the timeline and the two captions; ARMD inverted while ARM is on */
            assert(d.inverted == ((states[i] & LS_ARMED) ? 1u : 0u));
            assert(d.texts == 5);
        }
    /* The cells at the stock centres, captions on the bottom row: ARM in E, XFAD in H. */
    assert(LD_CELL_E == 33 + 26 * (LD_E - 4) && LD_CELL_H == 33 + 26 * (LD_H - 4));
    status(w, LS_TRACK | LS_ARMED, 0, 0, 96000, 16, 4, 0, 0.0f);
    ld_page(w, 1, 64, &p);
    memset(&d, 0, sizeof(d));
    /* The engine's columns 10 to 13 land in the plot's columns 7 to 10 (x 33 to 36). */
    wave_override[10] = 0xffff;
    wave_override[11] = 0xff00;
    wave_override[12] = 0x00ff;
    wave_override[13] = 0xa0d0;
    ld_render(&p, &c, 0, 0);
    /* Adjacent pixels carry different peaks, at most 9 above and 9 below the centre line (row 22). Silence leaves the
     * centre line only. */
    for (int y = LD_WAVE_TOP; y <= LD_WAVE_BOTTOM; ++y) {
        assert(d.dots[y][33] == (y >= 13 && y <= 31));
        assert(d.dots[y][34] == (y >= 13 && y <= 22));
        assert(d.dots[y][35] == (y >= 22 && y <= 31));
        assert(d.dots[y][36] == (y >= 16 && y <= 30));
        assert(d.dots[y][37] == (y == 22));
    }
    memset(wave_override, 0, sizeof(wave_override));
    wave_override[10] = 0x2000;
    wave_override[11] = 0x1000;
    wave_override[12] = 0x0101;
    memset(&d, 0, sizeof(d));
    ld_render(&p, &c, 0, 0);
    for (int y = LD_WAVE_TOP; y <= LD_WAVE_BOTTOM; ++y) {
        assert(d.dots[y][33] == (y >= 13 && y <= 22));
        assert(d.dots[y][34] == (y >= 17 && y <= 22));
        assert(d.dots[y][35] == (y >= 21 && y <= 23));
    }
    wave_override[10] = wave_override[11] = 0;
    memset(&d, 0, sizeof(d));
    ld_render(&p, &c, 0, 0);
    /* The display gain cap keeps a single quiet LSB from filling the plot. */
    assert(!d.dots[20][35] && d.dots[21][35] && d.dots[23][35] && !d.dots[24][35]);
    /* The stock waveform's end markers: dotted, a flag on the second row pointing in; no frame. */
    assert(d.dots[12][25] && d.dots[13][25] && d.dots[13][26] && d.dots[14][25] && !d.dots[15][25]);
    assert(d.dots[12][121] && d.dots[13][121] && d.dots[13][120] && !d.dots[15][121]);
    assert(!d.dots[11][60] && !d.dots[33][60]);
    int trim_y;
    assert(where(&d, "OFF", &trim_y) == LD_CELL_F && where(&d, "RTN", &trim_y) == LD_CELL_G);
    /* ARM is on: its ring is filled and its caption ARMD inverted; XFAD's caption, its rail and knob. */
    assert(d.dots[47][LD_CELL_E] && d.dots[42][LD_CELL_E] && !d.dots[44][LD_CELL_E - 3]);
    int y_caption = 0;
    assert(where(&d, "ARMD", &y_caption) == LD_CELL_E && y_caption == 59 && d.inverted == 1);
    assert(where(&d, "XFAD", &y_caption) == LD_CELL_H && y_caption == 59);
    assert(where(&d, "ON", &y_caption) == -1000 && where(&d, "64", &y_caption) == -1000);
    /* FUNC + FX held: both captions are their values. */
    memset(&d, 0, sizeof(d));
    ld_render(&p, &c, 1, 0);
    assert(where(&d, "ON", &y_caption) == LD_CELL_E && y_caption == 59 && d.inverted == 0);
    assert(where(&d, "64", &y_caption) == LD_CELL_H && y_caption == 59);
    /* A turn: that cell's caption is its value for a moment, the other keeps its caption. */
    memset(&d, 0, sizeof(d));
    ld_render(&p, &c, 0, 1u << LD_H);
    assert(where(&d, "64", &y_caption) == LD_CELL_H && where(&d, "ARMD", &y_caption) == LD_CELL_E);
    memset(&d, 0, sizeof(d));
    ld_render(&p, &c, 0, 1u << LD_E);
    assert(where(&d, "ON", &y_caption) == LD_CELL_E && where(&d, "XFAD", &y_caption) == LD_CELL_H);
    /* No status: the line says NO LINK. */
    ld_page(w, 0, 0, &p);
    memset(&d, 0, sizeof(d));
    ld_render(&p, &c, 0, 0);
    assert(where(&d, "NO LINK", &y_caption) == (LD_WAVE_LEFT + LD_WAVE_RIGHT) / 2 &&
           y_caption == LD_LINE_Y);
}

static void waveform_cursor(void)
{
    uint32_t w[LS_WORDS];
    LoopPage p;
    Drawn without = {0}, with = {0};
    LoopCanvas clean = {&without, drawn_box, drawn_text}, cursor = {&with, drawn_box, drawn_text};
    static const uint32_t columns[] = {0, 54, LS_WAVE_COLUMNS - 1};
    memset(wave_override, 0, sizeof(wave_override));
    wave_override[10] = 0x2010;
    status(w, LS_TRACK | LS_ARMED, 0, 0, 96000, 16, 4, 0, 0.0f);
    ld_page(w, 1, 64, &p);
    ld_render(&p, &clean, 0, 0);
    for (uint32_t i = 0; i < sizeof(columns) / sizeof(*columns); ++i) {
        write_column = columns[i];
        memset(&with, 0, sizeof(with));
        ld_render(&p, &cursor, 0, 0);
        /* the engine's column in the plot's: x 26 to 120 */
        int at = LD_WAVE_LEFT + 1 + (int)(write_column * LD_WAVE_PLOT / LS_WAVE_COLUMNS);
        assert(at >= LD_WAVE_LEFT + 1 && at <= LD_WAVE_RIGHT - 1);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 128; ++x) {
                int dash = x == at && y >= LD_WAVE_TOP && y < LD_WAVE_BOTTOM - 2 &&
                           (y - LD_WAVE_TOP) % 4 < 2;
                assert(with.dots[y][x] == (without.dots[y][x] || dash));
            }
    }

    /* Even a supplied write column does not replace the retained loop's phase ticks (half way: x 73). */
    status(w, LS_LOOP, 96000, 16, 0, 0, 0, 48000, 0.5f);
    ld_page(w, 1, 64, &p);
    write_column = LS_WAVE_COLUMNS;
    memset(&without, 0, sizeof(without));
    ld_render(&p, &clean, 0, 0);
    assert(without.dots[12][72] && without.dots[12][74] && without.dots[14][73]);
    assert(!without.dots[20][73] && without.dots[31][73] && without.dots[32][73]);
    write_column = columns[1];
    memset(&with, 0, sizeof(with));
    ld_render(&p, &cursor, 0, 0);
    assert(!memcmp(with.dots, without.dots, sizeof(with.dots)));
    write_column = LS_WAVE_COLUMNS;
}

int main(void)
{
    controls();
    arm_on_e();
    texts();
    rendering();
    waveform_cursor();
    LoopUi ui;
    init(&ui);
    assert(ld_key(&ui, LD_PUSH, LD_PRESS, 0) == LD_OWN && ui.picking);
    assert(ld_turn(&ui, LD_A, 1) == LD_OWN && ui.choice == AX_SPLIT);
    ld_key(&ui, LD_PUSH, LD_RELEASE, 0);
    ld_key(&ui, LD_PUSH, LD_PRESS, 0);
    assert(!ui.picking && (command >> 24 & AX_ROUTE) == AX_SPLIT);
    ld_turn(&ui, LD_F, 45);
    ld_key(&ui, LD_PUSH + LD_F, LD_PRESS, 0);
    ld_key(&ui, LD_PUSH + LD_F, LD_REPEAT, 0);
    assert((command & 255) == (45 | AX_CUT));
    ld_key(&ui, LD_PUSH + LD_G, LD_PRESS, 0);
    assert(command & AX_PANIC);
    puts("loop page: ok");
    return 0;
}
