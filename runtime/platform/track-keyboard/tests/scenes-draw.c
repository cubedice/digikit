/* A borrowed bitmap and text sink. Exercise the same frame transitions the
 * encoder and pads produce, without a firmware image. */
#include "../src/scenes.h"
#include "../src/mod-lanes.h"
#include "../src/motion.h"
#include "dk_fw_draw.h"
#include "dk_fw_text.h"

#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static uint8_t pixels[64][128], bitmap, font;
static char captions[32][40];
static unsigned count;

void dk_fw_draw_fill_rect(uint8_t *b, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t color)
{
    assert(b == &bitmap && x0 >= 0 && y0 >= 0 && x1 < 128 && y1 < 64 && x0 <= x1 && y0 <= y1);
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
            pixels[y][x] = color < 0 ? !pixels[y][x] : color;
}

void dk_fw_draw_rect(uint8_t *b, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t color)
{
    dk_fw_draw_fill_rect(b, x0, y0, x1, y0, color);
    dk_fw_draw_fill_rect(b, x0, y1, x1, y1, color);
    dk_fw_draw_fill_rect(b, x0, y0, x0, y1, color);
    dk_fw_draw_fill_rect(b, x1, y0, x1, y1, color);
}

int32_t dk_fw_text_draw_box(uint8_t *b, uint8_t *f, int32_t x, int32_t y, int32_t align,
                            int32_t flags, const char *prefix, const char *fmt, ...)
{
    assert(b == &bitmap && f == &font && align >= 0 && align <= 2 && !flags && !prefix);
    assert(x >= 0 && x < 128 && y >= 0 && y + 4 < 64 && count < 32);
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(captions[count], sizeof captions[count], fmt, args);
    va_end(args);
    assert(n > 0 && n < (int)sizeof captions[count]);
    ++count;
    return n;
}

static void paint(const ScenePanel *p)
{
    count = 0;
    tk_scenes_draw(p, &bitmap, &font);
}

static bool shown(const char *s)
{
    for (unsigned i = 0; i < count; ++i)
        if (!strcmp(captions[i], s))
            return true;
    return false;
}

static bool has_hint(const char *s)
{
    return count > 0 && strstr(captions[count - 1], s) != NULL;
}

/* A parked thumb stays visible on both sides, but its interior is clear. */
static void sweep(ScenePanel *p)
{
    int last = -1;
    for (int mix = 0; mix <= 100; ++mix) {
        p->mix = mix;
        paint(p);
        int x = 0;
        while (x < 128 && !pixels[40][x])
            ++x;
        assert(x > last && x + 6 < 128 && pixels[35][x + 1]);
        last = x;
        p->punch = 3;
        paint(p);
        assert(shown("PUNCH 03 BITE"));
        assert(pixels[35][x] && !pixels[35][x + 1] && pixels[35][x + 6]);
        p->punch = 0;
        p->bypass = true;
        paint(p);
        assert(pixels[35][x] && !pixels[35][x + 1] && pixels[35][x + 6]);
        p->bypass = false;
    }
}

static ModPanel mod;
static MotionPanel motion;
const MotionPanel *motion_panel(void)
{
    return &motion;
}
unsigned motion_count(unsigned steps)
{
    return steps;
}
int motion_point(unsigned i)
{
    return i % 2 ? 127 : -127;
}
const ModPanel *mod_panel(void)
{
    return &mod;
}
bool sc_limited(void)
{
    return false;
}
unsigned mod_ms(unsigned knob)
{
    return knob * knob / 8;
}
int sc_read(unsigned id)
{
    (void)id;
    return 0;
}

int main(void)
{
    ScenePanel p = {.name = "BITE", .left = "DUST", .right = "BLOOM", .edit = 2};
    paint(&p);
    assert(shown("LIVE PATTERN"));
    p.a = 1;
    p.b = 2;
    p.stored = 7;
    p.count = 3;
    p.rows[0] = (SceneRow){20, 24, 8, 80, 44, true};
    p.rows[1] = (SceneRow){23, 36, 44, 12, 28, true};
    p.rows[2] = (SceneRow){SC_FX, 16, 16, 96, 56, true};
    paint(&p);
    assert(shown("01 DUST") && shown("02 BLOOM"));
    assert(shown("T11 FOLD") && shown("44") && shown("T12 DRFT") && shown("28"));
    assert(shown("FX  HALO") && shown("56"));
    sweep(&p);

    p.mode = SC_PICK_B;
    paint(&p);
    assert(shown("02") && !shown("04") && pixels[33][24]);
    p.mode = SC_PICK_A;
    paint(&p);
    assert(pixels[33][8] && !pixels[33][24]);
    p.mode = SC_PICK_EDIT;
    paint(&p);
    assert(!pixels[33][8] && !pixels[33][24]);

    p.mode = SC_INSPECT;
    p.rows[1].base = SC_NONE;
    p.missing = 1;
    paint(&p);
    assert(shown("1 MISSING") && shown("MISSING") && !shown("28") && shown("8") && shown("80"));
    p.mode = SC_EDIT;
    p.rows[2].locked = false;
    paint(&p);
    assert(shown("24") && shown("--") && !shown("56") && has_hint("CLEAR"));
    p.cursor = 2;
    paint(&p);
    assert(has_hint("LEVEL ADD"));
    p.compare = true;
    paint(&p);
    assert(has_hint("HEAR DRAFT"));
    p.compare = false;
    p.count = 0;
    paint(&p);
    assert(shown("NO TARGETS"));
    p.mode = SC_CLEAR;
    paint(&p);
    assert(shown("CLEAR SCENE 02?"));
    p.mode = SC_NAME;
    p.name = "BLOOM ";
    p.cursor = 5;
    paint(&p);
    assert(shown("M") && pixels[26][104]);

    p.mode = SC_PAGE;
    p.page = 2;
    for (unsigned i = 0; i < 8; ++i)
        p.knobs[i].id = SC_NONE;
    paint(&p);
    assert(shown("NO TARGETS"));
    p.knobs[4] = (SceneRow){SC_FX, 16, 16, 96, 96, true};
    p.focus = SC_NONE;
    paint(&p);
    assert(shown("E02") && shown("PRISM") && shown("HALO") && !shown("96"));
    p.values = true;
    paint(&p);
    assert(shown("96") && !shown("HALO"));
    p.values = false;
    p.focus = 4;
    paint(&p);
    assert(shown("96") && shown("HALO +80"));
    mod = (ModPanel){.track = 15, .meter = 100, .draft = {1, 0, 36, 127, 127, 32, -127}};
    count = 0;
    mod_draw(&bitmap, &font);
    assert(shown("FOLLOW") && shown("T16") && shown("T01") && shown("FREQ") && shown("-127") &&
           pixels[27][123]);
    motion = (MotionPanel){.lane = 3,
                           .draft = {.key = 58, .steps = 128, .enabled = 1},
                           .running = true,
                           .play = 127,
                           .edit = 127};
    count = 0;
    mod_draw(&bitmap, &font);
    assert(shown("MOTION 3/3") && shown("PAN") && shown("128") && pixels[18][127]);
    motion.dirty = true;
    count = 0;
    mod_draw(&bitmap, &font);
    assert(shown("YES TO KEEP"));
    motion.state = MOTION_ARMED;
    count = 0;
    mod_draw(&bitmap, &font);
    assert(shown("ARM"));
    motion.state = MOTION_TAKE;
    count = 0;
    mod_draw(&bitmap, &font);
    assert(shown("REC"));
    return 0;
}
