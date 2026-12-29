#include "../src/scenes-catalog.h"
#include "../src/mod-lanes.h"
#include "../src/motion.h"
#include "../src/track-pool.h"
#include "../../instrument-play/src/cf/scene.h"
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
static int applied[SC_LEGACY];
static ScenePanel frame;
volatile uint32_t pp_position[16];
int tk_pattern_fw_index(uint32_t address)
{
    return (int)address - 1;
}
static uint8_t follow[160];
static unsigned follow_n;
static uint8_t motion_data[1024];
static unsigned motion_n;
uint32_t pp_record_frames(uint32_t bars)
{
    assert(!bars);
    return 16 * 32 * 100;
}

uint32_t dkrt_project_epoch(void)
{
    return epoch;
}
int32_t dkrt_project_get(uint32_t token, const char *key, void *buf, uint32_t cap)
{
    if (!strncmp(key, "motion", 6)) {
        if (strcmp(key, "motion0045"))
            return 0;
        assert(token == epoch && cap >= motion_n);
        memcpy(buf, motion_data, motion_n);
        return motion_n;
    }
    if (!strncmp(key, "follow", 6)) {
        assert(token == epoch && cap >= follow_n);
        if (strcmp(key, "follow004"))
            return 0;
        memcpy(buf, follow, follow_n);
        return follow_n;
    }
    assert(token == epoch && !strcmp(key, "scenes") && cap >= size);
    memcpy(buf, data, size);
    return size;
}
int32_t dkrt_project_put(uint32_t token, const char *key, const void *buf, uint32_t n)
{
    if (!strncmp(key, "motion", 6)) {
        assert(!strcmp(key, "motion0045") && n <= sizeof motion_data);
        if (full || token != epoch)
            return -1;
        memcpy(motion_data, buf, n);
        motion_n = n;
        return 0;
    }
    if (!strncmp(key, "follow", 6)) {
        if (full || token != epoch)
            return -1;
        assert(!strcmp(key, "follow004") && n <= sizeof follow);
        memcpy(follow, buf, n);
        follow_n = n;
        return 0;
    }
    assert(!strcmp(key, "scenes") && n <= SC_BYTES);
    if (full || token != epoch)
        return -1;
    size = n;
    memcpy(data, buf, size);
    ++writes;
    return 0;
}
uintptr_t sc_test_kit;
static unsigned lfo_checked;
void sc_frame(uint16_t *frame);
int sc_frame_active(void);
void sc_lfo(uint16_t *rows, uint32_t tempo, uint32_t triggers);
void sc_stock_lfo(uint16_t *rows, uint32_t tempo, uint32_t triggers)
{
    assert(tempo == 7 && triggers == 13);
    assert(rows[17 + 8] == 0x7ffe && rows[17 + 71 + 19] == 0x0f00);
    rows[17 + 36] += 12;
    lfo_checked++;
}

int32_t instrument_scene_value(uint32_t track, uint32_t param)
{
    if (param != SCENE_FOLD && param != SCENE_DRFT)
        return -1;
    if (track == 10 && !missing)
        return param == SCENE_DRFT ? 32 : 24;
    if (track == 11)
        return param == SCENE_DRFT ? 36 : 12;
    return -1;
}
void instrument_scene_apply(const ScCanopy *packet)
{
    memset(applied, 0, SC_FX * sizeof(int));
    for (unsigned i = 0; i < packet->count; i++) {
        unsigned word = (packet->words[1 + i / 2] >> (16 * (i % 2))) & 65535;
        unsigned t = (packet->words[0] >> (4 * (word >> 14))) & 15;
        unsigned id = word >> 8 & 63;
        assert(t == 10 || t == 11);
        assert(id == 7 || id == 2);
        applied[2 * t + (id == 2)] = (int8_t)word;
    }
    ++changes;
}
int32_t phrase_scene_value(uint32_t param)
{
    return param == 2 ? 16 : param == 3 ? 64 : -1;
}
void phrase_scene_apply(const int8_t *v)
{
    applied[32] = v[2];
    applied[33] = v[3];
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
    // Only the selected track and the global controls follow the locks.
    assert(frame.count == 4 && frame.rows[0].id == 20);
    selected = 11;
    tick(151);
    assert(frame.rows[0].id == 22);
    selected = 10;
    tick(151);
    missing = true;
    tick(160);
    assert(frame.count == 2 && frame.rows[0].id == 32);
    missing = false;
    selected = 11;
    tick(160);
    selected = 10;
    tick(160);
    assert(frame.cursor == 0 && frame.rows[0].id == 20);
    tap(DK_KEY_SRC);
    tap(DK_KEY_SRC);
    assert(frame.mode == SC_PAGE && frame.page == SC_DETAIL && frame.knobs[1].base == 24);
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

    selected = 10;
    tick(160);
    edit(1);
    turn(9, -16);
    selected = 11;
    tick(160);
    tap(DK_KEY_DOWN);
    turn(9, 8);
    while (frame.cursor != SC_NONE)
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
    data[16] = data[13]; // duplicate id
    assert(!sc_decode(&read, data, len));
    data[16] = SC_NONE;
    assert(!sc_decode(&read, data, len));
    data[16] = 2;
    data[4 + 56] = 1;
    assert(!sc_decode(&read, data, len));
    const uint8_t v1[] = {'S', 'C', 'N', '1', 4, 'O', 'L', 'D', ' ', ' ', ' ', 2, 23, 12, 32, 245};
    assert(sc_decode(&read, v1, sizeof v1));
    assert(read.slots[3].locks[1].offset == -11);
    len = sc_encode(&read, data);
    assert(data[3] == '2' && sc_decode(&bank, data, len) && !memcmp(&bank, &read, sizeof bank));
}

static void stock(void)
{
    static uint16_t kit[0x5600 / 2], saved[0x5600 / 2];
    sc_test_kit = (uintptr_t)kit;
    uint8_t *sound = (uint8_t *)kit + 0x34;
    uint16_t *v = kit + 0x48 / 2;
    v[36] = 0x2371;
    v[58] = 0x4000;
    v[60] = 0x100;
    v[25] = 0x4000;
    kit[0x14 / 2] = 0x6000;
    kit[0x4534 / 2 + 35] = 0x3500;
    memcpy(saved, kit, sizeof saved);
    assert(sc_read(sc_id(0, 36)) == 35 && sc_read(sc_id(0, SC_LEVEL)) == 96);
    assert(sc_read(sc_id(0, SC_BUS + 35)) == 53);
    assert(sc_read(sc_id(0, 51)) < 0 && sc_read(sc_id(0, 53)) == 0);
    ScValues targets = {.n = 8,
                        .locks = {{sc_id(0, 36), 20},
                                  {sc_id(0, 58), -127},
                                  {sc_id(0, SC_LEVEL), -10},
                                  {sc_id(0, 25), 127},
                                  {sc_id(0, SC_BUS + 35), -5},
                                  {sc_id(0, 8), 127},
                                  {sc_id(1, 19), -1},
                                  {sc_id(15, 67), 22}}};
    sc_send(&targets);
    assert(sc_frame_active());
    uint16_t frame[0x401] = {0}, lfo[17 + 71 * 16] = {0};
    lfo[17 + 71 + 19] = 0x1000;
    sc_lfo(lfo, 7, 13);
    assert(lfo_checked == 1 && lfo[17 + 71 + 19] == 0x1000 && !lfo[25] && lfo[17 + 36] == 12);
    frame[0xfc / 2] = 0x3023; // cutoff after a step lock, not the kit value
    frame[0x128 / 2] = 0x4000;
    frame[0x74 / 2] = 0x6000;
    frame[0xda / 2] = 0x4000;
    frame[0x6ee / 2] = 0x3500;
    sc_frame(frame);
    assert(frame[0xfc / 2] == 0x4423 && frame[0x128 / 2] == 0 && frame[0x74 / 2] == 0x5600);
    assert(frame[0x6ee / 2] == 0x3000 && frame[0xda / 2] == 0x7c00 &&
           frame[(0x136 + 15 * 0x60) / 2] == 0x1600);
    assert(!memcmp(kit, saved, sizeof kit));
    sc_send(&(ScValues){0});
    assert(!sc_frame_active());
    // Every direct page uses the same stable ID as a lock in the list.
    Scenes s = {0};
    sc_start(&s);
    sc_key(&s, DK_KEY_YES);
    sc_pad(&s, 1, true);
    unsigned keys[] = {DK_KEY_SRC, DK_KEY_FLTR, DK_KEY_AMP, DK_KEY_FX,
                       DK_KEY_MOD, SC_SEND_KEY, SC_MIX_KEY};
    for (unsigned i = 0; i < sizeof keys / sizeof *keys; i++) {
        sc_key(&s, keys[i]);
        assert(s.panel.mode == SC_PAGE && sc_page_key(s.panel.page) == keys[i]);
    }
    sc_key(&s, DK_KEY_FLTR);
    sc_turn(&s, 4, 23);
    assert(s.target.n == 1 && s.target.locks[0].id == sc_id(0, 36));
    sc_key(&s, DK_KEY_MOD);
    sc_key(&s, DK_KEY_MOD);
    sc_turn(&s, 7, 12);
    assert(s.target.n == 2);
    sc_key(&s, SC_MIX_KEY);
    sc_turn(&s, 0, -20);
    assert(s.target.n == 3);
    SceneBank bank;
    s.bank.slots[0] = s.draft;
    size = sc_encode(&s.bank, data);
    assert(sc_decode(&bank, data, size));
    assert(bank.slots[0].n == 3 && bank.slots[0].locks[0].id == sc_id(0, 16));
    sound[0xa2] = 5;
    assert(sc_read(sc_id(0, 36)) == -1);
    sc_test_kit = 0;
}

static void sample(unsigned track, unsigned peak, unsigned seq, unsigned corrupt)
{
    uint16_t reply[52] = {0}, *p = reply + 48;
    p[0] = 0x4f20 | track;
    p[1] = peak;
    p[2] = seq;
    p[3] = 0xb16d ^ peak ^ (track ^ 0x471) ^ seq ^ corrupt;
    tk_pool_link_reply(reply);
}

static void follower(void)
{
    static uint16_t kit[0x5600 / 2];
    sc_test_kit = (uintptr_t)kit;
    pattern = 4;
    selected = 10;
    visible = true;
    mod_open(selected);
    assert(mod_panel()->open && !mod_panel()->draft.enabled);
    mod_turn(1, 1);
    mod_turn(2, 15);
    mod_turn(6, -100);
    mod_turn(7, -3);
    mod_turn(8, -127);
    uint16_t tx[4 * TK_POOL_LINK_WORDS] = {0};
    tk_pool_link_write((uintptr_t)tx, 0);
    assert(tx[1] == 0x8000 && tx[3] == 0xc725);
    assert(mod_panel()->draft.key == 36 && mod_panel()->draft.depth == -63);
    sample(15, 0x3f00, 1, 1);
    tick(5);
    assert(!sc_frame_active());
    sample(15, 0x3f00, 2, 0);
    sample(15, 0, 3, 0); // A short transient between UI passes survives.
    tick(6);
    unsigned f = 0xfc / 2 + 48 * 10;
    uint16_t out[0x401] = {0};
    out[f] = 0x6000;
    sc_frame(out);
    assert(out[f] == 0x4000);
    ScValues hand = {.n = 1, .locks = {{sc_id(10, 36), 12}}};
    sc_send(&hand);
    out[f] = 0x6000;
    sc_frame(out);
    assert(out[f] == 0x4c00);
    sc_send(&(ScValues){0});
    out[f] = 0x6000;
    sc_frame(out);
    assert(out[f] == 0x4000);
    tick(8);
    assert(!sc_frame_active());
    full = true;
    tap(DK_KEY_YES);
    assert(!follow_n && mod_panel()->dirty);
    full = false;
    tap(DK_KEY_YES);
    tap(DK_KEY_NO);
    assert(!mod_panel()->open && follow_n);
    sample(15, 0x3f80, 4, 0);
    tick(10);
    out[f] = 0x6000;
    sc_frame(out);
    assert(out[f] == 0x2100);
    for (unsigned i = 0; i < 50; i++)
        sample(15, 0x3f80, 4, 0);
    tick(50);
    assert(!sc_frame_active());
    pp_position[5] = 3;
    pp_position[6] = 5;
    pattern = 7;
    tick(48); // queued, old pattern still audible
    sample(15, 0x3f80, 5, 0);
    tick(12);
    assert(sc_frame_active());
    pp_position[6] = 8;
    tick(10);
    assert(!sc_frame_active());
    pp_position[5] = 0;
    pattern = 4;
    ++epoch;
    tick(55);
    visible = true;
    mod_open(selected);
    assert(mod_panel()->draft.source == 15 && mod_panel()->draft.depth == -63);
    mod_turn(3, 2);
    mod_turn(4, -2);
    assert(mod_panel()->draft.key == 58);
    mod_turn(5, 36);
    mod_turn(6, 36);
    sample(15, 0x3f80, 6, 0);
    tick(100);
    out[f + 22] = 0x6000;
    sc_frame(out);
    assert(out[f + 22] > 0x2100 && out[f + 22] < 0x6000);
    sample(15, 0, 7, 0);
    tick(100);
    uint16_t before = out[f + 22];
    out[f + 22] = 0x6000;
    sc_frame(out);
    assert(out[f + 22] > before && out[f + 22] < 0x6000);
    tap(DK_KEY_NO);
    ++epoch;
    follow[0] = 'X';
    tick(40);
    assert(!sc_frame_active());
    sc_test_kit = 0;
}

static void motion_clock(unsigned seq, unsigned step, unsigned blocks)
{
    pp_position[3] = seq;
    pp_position[5] = 3;
    pp_position[6] = 5;
    pp_position[7] = step;
    pp_position[8] = 16;
    pp_position[10] = 100;
    pp_position[12] = 100 + blocks;
    tick(48);
}

static int audible(void)
{
    uint16_t frame[0x401] = {0};
    unsigned f = 0xfc / 2 + 48 * 10;
    frame[f] = 64 * 256;
    sc_frame(frame);
    return (frame[f] >> 8) - 64;
}

static void motion(void)
{
    static uint16_t kit[0x5600 / 2];
    sc_test_kit = (uintptr_t)kit;
    /* All three lanes, Follow and a manual scene can hit the same
     * destination. A saturating add per lane would give a different value. */
    unsigned id = sc_id(10, 36);
    sc_send(&(ScValues){.n = 1, .locks = {{id, 100}}});
    sc_modulate(&(ModValues){.n = 4, .locks = {{id, 100}, {id, -100}, {id, -100}, {id, 17}}});
    assert(audible() == 17);
    sc_modulate(&(ModValues){.n = 4, .locks = {{id, -100}, {id, 17}, {id, 100}, {id, -100}}});
    assert(audible() == 17);
    sc_send(&(ScValues){0});
    sc_modulate(&(ModValues){0});
    assert(!sc_frame_active());
    follow_n = 0;
    ++epoch;
    pattern = 4;
    selected = 10;
    visible = true;
    mod_open(10);
    tap(DK_KEY_PAGE);
    assert(motion_panel()->lane == 1);
    /* Three steps do not divide this 16-step pattern. The take starts
     * one pattern after the transport and should wrap from that point. */
    mod_turn(2, -13);
    mod_turn(5, -1);
    tap(DK_KEY_ENC8);
    assert(motion_panel()->state == MOTION_ARMED);
    mod_turn(9, -32);
    motion_clock(15, 15, 0);
    assert(!audible());
    motion_clock(16, 0, 0);
    assert(audible() == -32 && motion_panel()->state == MOTION_TAKE);
    mod_turn(9, 48);
    motion_clock(16, 0, 1);
    assert(motion_point(0) == -32);
    motion_clock(16, 0, 25);
    assert(audible() == 16);
    motion_clock(17, 1, 0);
    motion_clock(18, 2, 0);
    assert(audible() == 16 && motion_panel()->state == MOTION_TAKE);
    motion_clock(19, 3, 0);
    assert(audible() == -32 && motion_panel()->dirty && !motion_n);
    assert(motion_panel()->value == motion_point(motion_panel()->edit));
    mod_turn(5, 1);
    motion_clock(19, 3, 12);
    assert(audible() == -8 || audible() == -9 || audible() == -10);
    full = true;
    tap(DK_KEY_YES);
    assert(motion_panel()->dirty && !motion_n);
    full = false;
    tap(DK_KEY_YES);
    assert(!motion_panel()->dirty && motion_n == 22);
    motion_clock(22, 6, 0);
    assert(audible() == -32);
    tap(DK_KEY_PAGE);
    assert(motion_panel()->lane == 2);
    mod_turn(8, 8);
    tap(DK_KEY_YES);
    tap(DK_KEY_NO);
    pp_position[5] = 0;
    tick(60);
    assert(!sc_frame_active());
    ++epoch;
    ++pp_position[4];
    motion_clock(23, 0, 0);
    assert(audible() == -24);
    visible = true;
    mod_open(10);
    tap(DK_KEY_PAGE);
    tap(DK_KEY_ENC8);
    assert(motion_panel()->state == MOTION_ARMED);
    motion_clock(39, 0, 0);
    mod_turn(9, -50);
    tick(30);
    assert(audible() == -42);
    pp_position[5] = 0;
    tick(40);
    assert(!audible() && !motion_panel()->dirty);
    motion_clock(40, 0, 0);
    assert(audible() == -24);
    tap(DK_KEY_ENC7);
    tap(DK_KEY_NO);
    assert(audible() == -24);
    tap(DK_KEY_ENC7);
    tap(DK_KEY_YES);
    assert(audible() == 8);
    tap(DK_KEY_PAGE);
    tap(DK_KEY_PAGE);
    assert(motion_panel()->lane == 3);
    mod_turn(2, 112);
    mod_turn(7, 127);
    mod_turn(8, -70);
    assert(motion_point(127) == -70);
    tap(DK_KEY_YES);
    tap(DK_KEY_NO);
    ++epoch;
    motion_data[5] = 0;
    tick(42);
    assert(!sc_frame_active());
    pp_position[5] = 0;
    sc_test_kit = 0;
}

int main(void)
{
    exercise();
    codec();
    stock();
    follower();
    motion();
    return 0;
}
