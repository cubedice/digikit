/* Digitakt II 1.17. Resolve only on the UI task. The frame interrupt sees
 * precomputed word offsets and limits in one published buffer, never a kit
 * pointer. The layout follows findings 04, 64, 148 and 369. */
#include "scenes-catalog.h"
#include "track-memory.h"
#define SCENE_OPTIONAL
#include "../../instrument-play/src/cf/scene.h"
#include "../../phrase-control/src/scene.h"

#ifdef __m68k__
#pragma GCC optimize("no-jump-tables", "no-tree-loop-distribute-patterns")
static uintptr_t kit(void)
{
    return *(volatile uint32_t *)0x80004704u;
}
#else
extern uintptr_t sc_test_kit;
static uintptr_t kit(void)
{
    return sc_test_kit;
}
#endif

extern int32_t relay_scene_value(uint32_t, uint32_t) __attribute__((weak));
extern void relay_scene_apply(uint32_t, const int8_t *) __attribute__((weak));
extern int32_t rattle_scene_value(uint32_t, uint32_t) __attribute__((weak));
extern void rattle_scene_apply(uint32_t, const int8_t *) __attribute__((weak));
extern int32_t loop_scene_value(void) __attribute__((weak));
extern void loop_scene_apply(int32_t) __attribute__((weak));
extern void sc_stock_lfo(uint16_t *, uint32_t, uint32_t);

typedef struct {
    uint16_t word, low, high;
    int16_t amount;
    uint8_t track, type, filter;
} Adjustment;
enum { TOTAL = SC_UNION + MOD_CAP };
typedef struct {
    unsigned n;
    ScLock locks[TOTAL];
} LiveValues;
static bool limited;
typedef struct {
    uint8_t n, lfos;
    Adjustment words[TOTAL];
} Native;
static Native live[2];
static volatile unsigned published;

static unsigned mirror(unsigned k)
{
    if (k == SC_Q || k == SC_LPF || k == SC_FILTER_TYPE)
        return 35;
    if (k == SC_GAIN || k == SC_FEEDBACK)
        return 37;
    if (k == SC_SLICE_LEN)
        return 32;
    return k;
}

unsigned sc_high(unsigned k)
{
    if (k == 25)
        return 0x7c00;
    if (k == 31 || k == 32 || k == 33)
        return 0x7800;
    if (k == SC_SLICE_LEN)
        return 0x3f00;
    if (k == 48)
        return 0x6400;
    if (k < 25 && (k % 8 == 1 || k % 8 == 0))
        return 0x7ffe;
    return 0x7f00;
}

static unsigned word(unsigned t, unsigned k)
{
    if (t == 16)
        return 0x6da / 2 + k - SC_BUS - 25;
    if (k == SC_LEVEL)
        return 0x74 / 2 + t;
    unsigned i = mirror(k);
    if (i < 25)
        return 0x22 / 2 + t * 71 + i;
    return (i < 35 ? 0xda / 2 + i - 25 : i < 64 ? 0xfa / 2 + i - 35 : 0x130 / 2 + i - 64) + 48 * t;
}

static int native_read(unsigned t, unsigned k, uintptr_t base)
{
    if (!base)
        return -1;
    if (t == 16)
        return *(const uint16_t *)(base + 0x4534 + 2 * (k - SC_BUS)) >> 8;
    const uint8_t *sound = (const uint8_t *)(base + 0x34 + 0x450 * t);
    const uint16_t *params = (const uint16_t *)(sound + 0x14);
    unsigned type = sound[0xa2], filter = sound[0xa3];
    if (type == 5 || type == 255)
        return -1;
    if (k == SC_LEVEL)
        return *(const uint16_t *)(base + 0x14 + 2 * t) >> 8;
    unsigned i = mirror(k);
    if (i >= 25 && i <= 34) {
        if (type > 6 &&
            !((k == 25 || k == 34) && instrument_scene_value && instrument_scene_value(t, 2) >= 0))
            return -1;
        if (k == 27 && type != 0 && type != 6)
            return -1;
        if ((k == 31 || k == 32) && type != 0 && type != 2 && type != 3)
            return -1;
        if (k == SC_SLICE_LEN && type != 4 && type != 6)
            return -1;
        if (k == 33 && type != 0)
            return -1;
    }
    if (i >= 35 && i <= 37) {
        if (filter > 5)
            return -1;
        if (i == 35 && k != (filter == 0                  ? SC_FILTER_TYPE
                             : filter == 2                ? SC_Q
                             : filter == 3 || filter == 5 ? SC_LPF
                                                          : 0))
            return -1;
        if (i == 37 && k != (filter == 2 ? SC_GAIN : filter == 3 || filter == 5 ? SC_FEEDBACK : 37))
            return -1;
    }
    if (k == 51 && params[60])
        return -1;
    if ((k == 53 || k == 54) && !params[60])
        return -1;
    unsigned value = params[i];
    if (k == 33 && value > 0x7800)
        return -1; /* special LOOP modes */
    if (sc_high(k) == 0x7ffe)
        return (value * 127u + 16383u) / 32766u;
    return value >> 8;
}

int sc_read(unsigned id)
{
    const ScDef *d = sc_def(id);
    if (!d)
        return -1;
    unsigned k = d->key, t = sc_owner(id);
    if (k == SC_LOOP)
        return loop_scene_value && loop_scene_apply ? loop_scene_value() : -1;
    if (k >= SC_PRISM && k < SC_LOOP)
        return phrase_scene_value && phrase_scene_apply ? phrase_scene_value(k - SC_PRISM) : -1;
    if (k >= SC_TAPE && k < SC_PRISM)
        return relay_scene_value && relay_scene_apply ? relay_scene_value(t, k - SC_TAPE) : -1;
    if (k >= SC_RAT && k < SC_TAPE) {
        if (!kit() || *(const uint8_t *)(kit() + 0x34 + 0x450 * t + 0xa2) == 5)
            return -1;
        return rattle_scene_value && rattle_scene_apply ? rattle_scene_value(t, k - SC_RAT) : -1;
    }
    if (k >= SC_CAN && k < SC_RAT)
        return instrument_scene_value && instrument_scene_apply
                   ? instrument_scene_value(t, k - SC_CAN)
                   : -1;
    return native_read(t, k, kit());
}

static unsigned clamp(unsigned value, int delta, unsigned low, unsigned high)
{
    int next = (int)value + delta;
    if (next < (int)low)
        return low;
    return next > (int)high ? high : (unsigned)next;
}

/* Called before helper voices borrow their owner's filter and level. */
int sc_frame_active(void)
{
    return live[published].n != 0;
}
void sc_frame(uint16_t *frame)
{
    const Native *n = &live[published];
    for (unsigned i = 0; i < n->n; i++) {
        const Adjustment *a = n->words + i;
        if (a->type != 255 && frame[0x94 / 2 + a->track] != a->type)
            continue;
        if (a->filter != 255 && frame[0xb4 / 2 + a->track] != a->filter)
            continue;
        uint16_t *v = frame + a->word;
        *v = clamp(*v, a->amount, a->low, a->high);
    }
}

/* LFO parameters never cross the DSP link. The stock tick receives the
 * smoothed mirror, writes destinations into it and returns. Undo only our
 * contribution, preserving any additional modulation of these same rows. */
static int16_t actual[TOTAL];
void sc_lfo(uint16_t *rows, uint32_t tempo, uint32_t triggers)
{
    const Native *n = &live[published];
    for (unsigned i = 0; i < n->lfos; i++) {
        const Adjustment *a = n->words + TOTAL - 1 - i;
        unsigned old = rows[a->word], value = clamp(old, a->amount, 0, a->high);
        actual[i] = (int)value - (int)old;
        rows[a->word] = value;
    }
    sc_stock_lfo(rows, tempo, triggers);
    for (unsigned i = 0; i < n->lfos; i++) {
        const Adjustment *a = n->words + TOTAL - 1 - i;
        rows[a->word] = clamp(rows[a->word], -actual[i], 0, a->high);
    }
}

static void native_add(Native *n, unsigned t, unsigned k, int delta)
{
    if (!kit() || native_read(t, k, kit()) < 0)
        return;
    unsigned hi = sc_high(k);
    unsigned lo = k == 25 ? 0x400 : 0;
    unsigned i = mirror(k);
    const uint8_t *sound = (const uint8_t *)(kit() + 0x34 + 0x450 * t);
    int change = delta * 256;
    if (hi == 0x7ffe)
        change = (delta * 32766 + (delta < 0 ? -63 : 63)) / 127;
    unsigned pos = i < 25 ? TOTAL - 1 - n->lfos++ : n->n++;
    n->words[pos] = (Adjustment){word(t, k),
                                 lo,
                                 hi,
                                 change,
                                 t,
                                 i >= 25 && i <= 34 ? sound[0xa2] : 255,
                                 i >= 35 && i <= 37 ? sound[0xa3] : 255};
}

/* Construct a complete scene, including zeros for owners leaving the
 * pair. Each machine receives one update even if several knobs changed. */
static void publish(const LiveValues *v)
{
    limited = false;
    static uint16_t last_rat, last_tape;
    static bool last_phrase, last_loop, last_can;
    uint16_t rat = 0, tape = 0;
    bool phrase = false;
    int8_t ph[8] = {0}, loop = 0;
    unsigned next = published ^ 1;
    Native *n = live + next;
    n->n = n->lfos = 0;
    ScCanopy packet = {0};
    for (unsigned i = 0; i < v->n; i++) {
        unsigned id = v->locks[i].id, t = sc_owner(id), k = sc_def(id)->key;
        int delta = v->locks[i].offset;
        if (k == SC_LOOP)
            loop = delta;
        else if (k >= SC_PRISM && k < SC_LOOP) {
            ph[k - SC_PRISM] = delta;
            phrase = true;
        } else if (k >= SC_TAPE && k < SC_PRISM)
            tape |= 1u << t;
        else if (k >= SC_RAT && k < SC_TAPE)
            rat |= 1u << t;
        else if ((k >= SC_CAN && k < SC_RAT) ||
                 (k == 25 && instrument_scene_value && instrument_scene_value(t, 2) >= 0)) {
            if (instrument_scene_value && instrument_scene_value(t, 2) >= 0) {
                unsigned count = packet.count;
                sc_canopy_add(&packet, t, k == 25 ? SC_CAN_TUNE : k - SC_CAN, delta);
                limited |= packet.count == count;
            }
        } else
            native_add(n, t, k, delta);
    }
    __asm__ volatile("" ::: "memory");
    published = next;
    if ((packet.count || last_can) && instrument_scene_apply)
        instrument_scene_apply(&packet);
    if ((phrase || last_phrase) && phrase_scene_apply)
        phrase_scene_apply(ph);
    if ((loop || last_loop) && loop_scene_apply)
        loop_scene_apply(loop);
    for (unsigned t = 0; t < 16; t++) {
        unsigned bit = 1u << t;
        if (!((rat | tape | last_rat | last_tape) & bit))
            continue;
        int8_t a[8] = {0}, b[5] = {0};
        for (unsigned j = 0; j < v->n; j++) {
            unsigned id = v->locks[j].id;
            if (sc_owner(id) != t)
                continue;
            unsigned k = sc_def(id)->key;
            if (k >= SC_RAT && k < SC_TAPE)
                a[k - SC_RAT] = v->locks[j].offset;
            if (k >= SC_TAPE && k < SC_PRISM)
                b[k - SC_TAPE] = v->locks[j].offset;
        }
        if (((rat | last_rat) & bit) && rattle_scene_apply)
            rattle_scene_apply(t, a);
        if (((tape | last_tape) & bit) && relay_scene_apply)
            relay_scene_apply(t, b);
    }
    last_rat = rat;
    last_tape = tape;
    last_phrase = phrase;
    last_loop = loop != 0;
    last_can = packet.count != 0;
}

/* Two independent publishers. Sum coincident destinations before clamping.
 * Scene bypass releases only its own layer. */
static ScValues manual;
static ModValues automatic;
static void combine(void)
{
    static LiveValues out;
    static int16_t sum[TOTAL];
    out.n = manual.n;
    for (unsigned i = 0; i < manual.n; ++i) {
        out.locks[i] = manual.locks[i];
        sum[i] = manual.locks[i].offset;
    }
    for (unsigned i = 0; i < automatic.n; ++i) {
        ScLock lock = automatic.locks[i];
        unsigned j = 0;
        while (j < out.n && out.locks[j].id != lock.id)
            ++j;
        if (j == out.n) {
            out.locks[out.n++] = lock;
            sum[j] = 0;
        }
        sum[j] += lock.offset;
    }
    /* Opposite lanes cancel before saturation, independently of lane order. */
    unsigned n = 0;
    for (unsigned i = 0; i < out.n; i++) {
        int v = sum[i];
        if (v)
            out.locks[n++] = (ScLock){out.locks[i].id, v < -127 ? -127 : v > 127 ? 127 : v};
    }
    out.n = n;
    publish(&out);
}

void sc_send(const ScValues *v)
{
    manual = *v;
    combine();
}

void sc_modulate(const ModValues *v)
{
    automatic = *v;
    combine();
}

bool sc_limited(void)
{
    return limited;
}
