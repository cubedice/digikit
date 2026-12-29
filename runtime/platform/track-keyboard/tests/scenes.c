#include "../src/scenes-model.h"
#include "../src/scenes-view.h"
#include "../src/pattern-page.h"
#include "../src/track-pattern-fw.h"
#include "../src/trig-view.h"
#include "dk_fw_input.h"
#include "dk_fw_view.h"
#include <dk/shared/keys.h>
#include <dk/fxview.h>
#include <assert.h>
#include <string.h>

/* Fake the physical boundary, including inverse transitions and rejected saves. */
static uint32_t now, epoch = 1, pattern, changes, writes;
static uint8_t screen, data[SC_BYTES], selected = 10;
static unsigned size;
static bool visible, selecting, full, armed, func, missing;
static int applied[SC_TARGETS];
static ScenePanel frame;

uint32_t dkrt_project_epoch(void)
{
    return epoch;
}
int32_t dkrt_project_get(uint32_t token, const char *key, void *buf, uint32_t cap)
{
    assert(token == epoch && !strcmp(key, "scenes") && cap >= size);
    memcpy(buf, data, size);
    return size;
}
int32_t dkrt_project_put(uint32_t token, const char *key, const void *buf, uint32_t n)
{
    assert(!strcmp(key, "scenes") && n <= SC_BYTES);
    if (full || token != epoch)
        return -1;
    size = n;
    memcpy(data, buf, size);
    ++writes;
    return 0;
}
int32_t instrument_scene_value(uint32_t track, uint32_t param)
{
    if (track == 10 && !missing)
        return param ? 32 : 24;
    if (track == 11)
        return param ? 36 : 12;
    return -1;
}
void instrument_scene_apply(uint32_t track, int32_t fold, int32_t drift)
{
    assert(track == 10 || track == 11);
    applied[2 * track] = fold;
    applied[2 * track + 1] = drift;
    ++changes;
}
int32_t phrase_scene_value(uint32_t param)
{
    assert(param == 2 || param == 3);
    return param == 2 ? 16 : 64;
}
void phrase_scene_apply(int32_t halo, int32_t color)
{
    applied[32] = halo;
    applied[33] = color;
    ++changes;
}
uint32_t dkrt_blocks(void)
{
    return now;
}
uint32_t tk_pattern_fw_selected_index(void)
{
    return pattern;
}
uint8_t tk_pattern_page_track(void)
{
    return selected;
}
uint8_t *tk_pattern_page_visible(void)
{
    return visible ? &screen : NULL;
}
void tk_pattern_page_close(void)
{
    visible = false;
}
bool tk_pattern_page_recording(void)
{
    return armed;
}
bool tk_pattern_page_selecting(void)
{
    return selecting;
}
bool tk_pattern_page_scenes(void)
{
    assert(selecting);
    if (visible)
        tk_scenes_close();
    else {
        visible = true;
        tk_scenes_open(selected);
    }
    return true;
}
void tk_split_notice(const char *message)
{
    assert(message && *message);
}
uint32_t dk_fw_input_key_down(uint32_t key)
{
    return (key == DK_KEY_PTN && selecting) || (key == DK_KEY_FUNC && func);
}
void dk_fw_view_invalidate(uint8_t *v)
{
    assert(v == &screen);
}
uint32_t fxv_key_flags(uint32_t flags)
{
    return flags & FXV_RELEASE  ? FXV_RELEASE
           : flags & FXV_REPEAT ? FXV_REPEAT
           : flags & FXV_PRESS  ? FXV_PRESS
                                : FXV_CHORD;
}
void tk_scenes_draw(const ScenePanel *p, uint8_t *bitmap, uint8_t *font)
{
    (void)bitmap;
    (void)font;
    frame = *p;
}

static void tick(unsigned blocks)
{
    now += blocks;
    tk_scenes_tick();
    tk_scenes_paint(NULL, NULL);
}

static void tap(unsigned key)
{
    assert(tk_scenes_key(key, FXV_PRESS));
    assert(tk_scenes_key(key, FXV_REPEAT));
    assert(tk_scenes_key(key, FXV_RELEASE));
    tick(32);
}

static void enter(void)
{
    selecting = true;
    tap(DK_KEY_MOD);
    selecting = false;
    tick(40);
}

static void edit(unsigned slot)
{
    tap(DK_KEY_YES);
    assert(frame.mode == SC_PICK_EDIT);
    tap(DK_KEY_TRIG(slot));
    assert(frame.mode == SC_EDIT && frame.edit == slot);
    assert(tk_scenes_led(LED_TRIG + slot - 1) == 0x11);
}

static void turn(unsigned knob, int amount)
{
    tk_scenes_turn(knob, amount, false);
    tick(40);
}

static void exercise(void)
{
    assert(!tk_scenes_key(DK_KEY_MOD, FXV_PRESS));
    armed = true;
    enter();
    assert(!visible);
    armed = false;
    enter();
    assert(visible && frame.mode == SC_PLAY && !frame.stored);
    assert(!tk_scenes_key(DK_KEY_TRIG3, FXV_RELEASE));
    assert(!tk_scenes_key(DK_KEY_PLAY, FXV_PRESS));
    assert(!tk_scenes_key(DK_KEY_STOP, FXV_PRESS));
    tap(DK_KEY_TRIG2);
    assert(frame.notice && !writes);
    edit(2);
    tap(DK_KEY_DOWN);
    tap(DK_KEY_DOWN);
    assert(frame.rows[frame.cursor - frame.top].id == 22);
    missing = true;
    tick(160);
    assert(frame.cursor == 0 && frame.rows[0].id == 22);
    missing = false;
    tick(160);
    assert(frame.cursor == 2 && frame.rows[frame.cursor - frame.top].id == 22);
    tap(DK_KEY_SRC);
    tap(DK_KEY_SRC);
    assert(frame.mode == SC_PAGE && frame.page == 1 && frame.knobs[1].base == 24);
    tk_scenes_turn(2, 56, false);
    tick(6);
    assert(applied[20] == 28);
    tick(6);
    assert(applied[20] == 56 && frame.knobs[1].value == 80);
    selected = 11;
    tick(151);
    assert(tk_scenes_key(DK_KEY_ENC2, FXV_PRESS));
    selected = 10;
    tick(151);
    assert(tk_scenes_key(DK_KEY_ENC2, FXV_RELEASE));
    tick(32);
    assert(frame.knobs[1].locked && applied[20] == 56);
    selected = 11;
    tick(151);
    tap(DK_KEY_SRC);
    turn(8, -24);
    assert(applied[23] == -24);
    func = true;
    assert(tk_scenes_key(DK_KEY_FX, FXV_PRESS | FXV_CHORD));
    tick(32);
    assert(frame.values && frame.knobs[4].id == SC_FX);
    assert(tk_scenes_key(DK_KEY_FX, FXV_RELEASE));
    func = false;
    turn(5, 80);
    assert(!frame.values && applied[32] == 80);
    tap(DK_KEY_NO);
    tap(DK_KEY_RIGHT);
    assert(frame.compare && !applied[32] && !applied[20]);
    tap(DK_KEY_RIGHT);
    tap(DK_KEY_YES);
    assert(writes == 1 && frame.stored == 2 && !frame.a && frame.b == 2);
    assert(!applied[20] && !applied[23] && !applied[32]);
    turn(9, 50);
    assert(applied[20] == 28 && applied[23] == -12 && applied[32] == 40);
    assert(frame.rows[0].value == 52 && frame.rows[1].value == 24 && frame.rows[2].value == 56);

    edit(1);
    turn(9, -16);
    for (int i = 0; i < 3; ++i)
        tap(DK_KEY_DOWN);
    turn(9, 8);
    for (int i = 0; i < 4; ++i)
        tap(DK_KEY_UP);
    assert(frame.cursor == SC_NONE);
    tap(DK_KEY_RIGHT);
    assert(frame.mode == SC_NAME);
    turn(9, 1);
    tap(DK_KEY_YES);
    assert(frame.name[0] == 'T');
    full = true;
    tap(DK_KEY_YES);
    assert(frame.mode == SC_EDIT && frame.notice && writes == 1 && frame.stored == 2);
    full = false;
    tap(DK_KEY_YES);
    tap(DK_KEY_LEFT);
    tap(DK_KEY_TRIG1);
    assert(frame.a == 1 && frame.b == 2 && frame.mix == 50);
    assert(applied[20] == 20 && applied[23] == -8 && applied[32] == 40);
    assert(tk_scenes_led(LED_TRIG) == 0x71);
    tap(DK_KEY_UP);
    assert(frame.mode == SC_INSPECT && frame.rows[0].a == 8 && frame.rows[0].b == 80);
    tap(DK_KEY_NO);

    assert(tk_scenes_key(DK_KEY_TRIG1, FXV_PRESS));
    tick(32);
    assert(applied[20] == -16 && !applied[32]);
    assert(tk_scenes_key(DK_KEY_TRIG2, FXV_PRESS));
    turn(9, 10);
    assert(frame.punch == 2 && applied[32] == 80);
    assert(tk_scenes_key(DK_KEY_TRIG2, FXV_RELEASE));
    tick(31);
    assert(frame.punch == 1 && applied[20] == -16);
    assert(tk_scenes_key(DK_KEY_TRIG1, FXV_RELEASE));
    tick(31);
    assert(!frame.punch && frame.mix == 60 && applied[32] == 48);
    tap(DK_KEY_DOWN);
    turn(9, -10);
    assert(frame.bypass && !applied[20]);
    tap(DK_KEY_DOWN);
    assert(applied[20] == 20);
    uint32_t steady = changes;
    for (int i = 0; i < 100; ++i)
        tick(52);
    assert(steady == changes);
    missing = true;
    ++pattern;
    tick(40);
    tick(40);
    assert(!applied[20] && frame.missing == 1 && applied[32] == 40);
    missing = false;
    tick(160);
    tick(32);
    assert(applied[20] == 20 && !frame.missing);
    edit(2);
    tap(DK_KEY_SRC);
    assert(tk_scenes_key(DK_KEY_ENC8, FXV_PRESS));
    turn(8, 1);
    assert(tk_scenes_key(DK_KEY_ENC8, FXV_RELEASE));
    tick(32);
    assert(frame.knobs[7].locked && applied[23] == -20);
    tap(DK_KEY_ENC8);
    assert(!frame.knobs[7].locked && applied[23] == 0);
    ++pattern;
    tick(60);
    assert(frame.mode == SC_PLAY && frame.notice && writes == 2);

    assert(tk_scenes_key(DK_KEY_TRIG1, FXV_PRESS));
    tick(31);
    selecting = true;
    tick(15);
    assert(!frame.punch && tk_scenes_led(LED_TRIG) == -1);
    assert(!tk_scenes_key(DK_KEY_TRIG4, FXV_PRESS));
    selecting = false;
    tap(DK_KEY_NO);
    assert(!visible && !applied[20] && !applied[23] && !applied[32]);
    assert(tk_scenes_key(DK_KEY_TRIG1, FXV_RELEASE));
    enter();
    assert(frame.bypass && frame.mix == 50);
    tap(DK_KEY_DOWN);
    edit(1);
    tap(DK_KEY_LEFT);
    tap(DK_KEY_DOWN);
    tap(DK_KEY_LEFT);
    tap(DK_KEY_YES);
    assert(frame.mode == SC_CLEAR);
    tap(DK_KEY_NO);
    tap(DK_KEY_NO);
    assert(frame.a == 1 && writes == 2);
    ++epoch;
    tick(160);
    assert(!visible && !applied[20] && !applied[32]);
    enter();
    assert(frame.stored == 3 && frame.a == 0 && frame.b == 0);
    edit(1);
    assert(frame.rows[0].value == 8 && frame.name[0] == 'T');
    tap(DK_KEY_LEFT);
    tap(DK_KEY_DOWN);
    tap(DK_KEY_LEFT);
    tap(DK_KEY_YES);
    tap(DK_KEY_YES);
    assert(frame.stored == 2 && writes == 3);
    assert(!tk_scenes_key(DK_KEY_RECORD, FXV_PRESS) && !visible);
    ++epoch;
    size = 0;
    enter();
    assert(!frame.stored);
    tap(DK_KEY_NO);
    ++epoch;
    data[0] = 1;
    size = 1;
    enter();
    assert(!visible);
}

static void codec(void)
{
    SceneBank bank = {0}, read;
    for (unsigned i = 0; i < SC_SLOTS; ++i) {
        Scene *q = &bank.slots[i];
        q->n = SC_LOCKS;
        memcpy(q->name, "DUST", 4);
        for (unsigned j = 0; j < SC_LOCKS; ++j) {
            q->locks[j].id = 2 * j;
            q->locks[j].offset = j & 1 ? -127 : 127;
        }
    }
    int len = sc_encode(&bank, data);
    assert(len == SC_BYTES && sc_decode(&read, data, len));
    assert(!memcmp(&read, &bank, sizeof bank));
    assert(!sc_decode(&read, data, -1));
    assert(!sc_decode(&read, data, len - 1));
    data[14] = data[12];
    assert(!sc_decode(&read, data, len));
    data[14] = SC_TARGETS;
    assert(!sc_decode(&read, data, len));
    data[14] = 2;
    data[4 + 40] = 1;
    assert(!sc_decode(&read, data, len));
}

int main(void)
{
    exercise();
    codec();
    return 0;
}
