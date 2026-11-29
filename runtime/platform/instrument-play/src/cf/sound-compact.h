/* 295-bit CANOPY format-3 payload for native Sounds and the inline proof
 * codec. The enclosing record reserves the final payload bit as zero. */
#ifndef DK_CANOPY_SOUND_COMPACT_H
#define DK_CANOPY_SOUND_COMPACT_H
#include "preset.h"

static void canopy_put_bits(uint8_t *b, uint32_t *at, uint32_t value, uint32_t width)
{
    for (uint32_t i = width; i > 0; --i) {
        uint32_t bit = (*at)++;
        b[bit / 8] |= (uint8_t)(((value >> (i - 1)) & 1u) << (7 - bit % 8));
    }
}
static uint32_t canopy_get_bits(const uint8_t *b, uint32_t *at, uint32_t width)
{
    uint32_t value = 0;
    for (uint32_t i = 0; i < width; ++i) {
        uint32_t bit = (*at)++;
        value = (value << 1) | ((b[bit / 8] >> (7 - bit % 8)) & 1u);
    }
    return value;
}
/* Format 3 saves bits by using valid ranges rather than the next power of
 * two. Each group fits in a 32-bit integer, so decoding a Sound lock only
 * divides once per digit. The other controls keep their ordinary bit widths. */
enum { COMPACT_FM_FIRST = CP_CONTROLS, COMPACT_FAMILY = COMPACT_FM_FIRST + 13, COMPACT_ENV };
static const uint8_t compact_control_bits[CP_CONTROLS] = {
    [CP_VOICING] = 2,    [CP_COLOR] = 7,      [CP_DRIFT] = 7,   [CP_STRUM] = 9,
    [CP_ARP_MIX] = 7,    [CP_ATTACK] = 7,     [CP_RELEASE] = 7, [CP_WT_ATTACK] = 7,
    [CP_WT_RELEASE] = 7, [CP_WTFM_RATIO] = 4,
};
static const uint8_t compact_fm_bits[13] = {7, 2, 0, 4, 4, 0, 7, 7, 0, 7, 0, 0, 0};
static const struct {
    uint16_t radix;
    uint8_t id;
} compact_digits[] = {
    {12, CP_CHORD},
    {5, CP_ORDER},
    {7, CP_OCTAVES},
    {3, CP_RESTART},
    {5, CP_WT_TABLE},
    {3, CP_WT_SHAPE},
    {3, CP_WT_RESET},
    {5, COMPACT_FAMILY},
    {100, CP_GATE},
    {76, CP_SWING},
    {101, CP_WT_DEPTH},
    {701, CP_WT_POS},
    {101, CP_WTFM_DEPTH},
    {101, COMPACT_FM_FIRST + 2},
    {101, COMPACT_FM_FIRST + 5},
    {101, COMPACT_FM_FIRST + 8},
    {201, CP_WT_ENV},
    {201, CP_WT_VELOCITY},
    {201, CP_WT_WHEEL},
    {201, CP_WTFM_ENV},
    {201, CP_WTFM_WHEEL},
    {201, COMPACT_FM_FIRST + 10},
    {201, COMPACT_FM_FIRST + 11},
    {201, COMPACT_FM_FIRST + 12},
    {201, COMPACT_ENV},
};
static const struct {
    uint8_t digits, bits;
} compact_groups[] = {{8, 19}, {4, 30}, {4, 27}, {3, 23}, {3, 23}, {3, 23}};

static uint32_t compact_value(const CpPreset *p, uint32_t id)
{
    if (id < CP_CONTROLS)
        return p->control[id] - (id == CP_GATE);
    if (id < COMPACT_FAMILY)
        return p->fm[id - COMPACT_FM_FIRST];
    return id == COMPACT_FAMILY ? p->family : (uint32_t)(p->sync_env + 100);
}
static void compact_store(CpPreset *p, uint32_t id, uint32_t value)
{
    if (id < CP_CONTROLS)
        p->control[id] = (uint16_t)(value + (id == CP_GATE));
    else if (id < COMPACT_FAMILY)
        p->fm[id - COMPACT_FM_FIRST] = (uint16_t)value;
    else if (id == COMPACT_FAMILY)
        p->family = (uint8_t)value;
    else
        p->sync_env = (int8_t)((int32_t)value - 100);
}

/* Chord cardinalities have consecutive ranges. A chord with a root has up to
 * three strictly increasing intervals from 1..127. Rank those combinations
 * by their largest interval using binomial coefficients. The five range
 * lengths are 1, 1, 127, choose(127, 2) and choose(127, 3). */
static const uint32_t chord_offset[] = {0, 1, 2, 129, 8130, 341505};

static uint32_t choose(uint32_t n, uint32_t k)
{
    if (k == 1)
        return n;
    if (k == 2)
        return n * (n - 1) / 2;
    return n * (n - 1) * (n - 2) / 6;
}
static uint32_t chord_rank(const KbShape *shape)
{
    uint32_t rank = chord_offset[shape->count];
    for (uint32_t i = 1; i < shape->count; ++i)
        rank += choose(shape->intervals[i] - 1, i);
    return rank;
}
static int chord_unrank(KbShape *shape, uint32_t rank)
{
    if (rank >= chord_offset[5])
        return 0;
    uint32_t count = 0;
    while (rank >= chord_offset[count + 1])
        ++count;
    shape->count = (uint8_t)count;
    rank -= chord_offset[count];
    uint32_t end = 127;
    for (uint32_t i = count; i > 1; --i) {
        uint32_t k = i - 1, first = k - 1;
        while (first + 1 < end) {
            uint32_t mid = (first + end) / 2;
            if (choose(mid, k) <= rank)
                first = mid;
            else
                end = mid;
        }
        shape->intervals[k] = (uint8_t)(first + 1);
        rank -= choose(first, k);
        end = first;
    }
    return 1;
}

static void canopy_write_compact(uint8_t *b, uint32_t *at, const CpPreset *p)
{
    for (uint32_t i = 0; i < CP_CONTROLS; ++i)
        canopy_put_bits(b, at, p->control[i], compact_control_bits[i]);
    for (uint32_t i = 0; i < 13; ++i)
        canopy_put_bits(b, at, p->fm[i], compact_fm_bits[i]);
    uint32_t digit = 0;
    for (uint32_t i = 0; i < sizeof(compact_groups) / sizeof(compact_groups[0]); ++i) {
        uint32_t value = 0;
        for (uint32_t n = 0; n < compact_groups[i].digits; ++n, ++digit)
            value =
                value * compact_digits[digit].radix + compact_value(p, compact_digits[digit].id);
        canopy_put_bits(b, at, value, compact_groups[i].bits);
    }
    canopy_put_bits(b, at, p->control[CP_RATE] - 1, 3);
    /* The first 1000 codes are free rates; only seven rates use the clock. */
    canopy_put_bits(b, at, p->control[CP_WT_RATE] - 1 + 1000u * p->control[CP_WT_CLOCK], 10);
    canopy_put_bits(b, at, chord_rank(&p->shape), 19);
    canopy_put_bits(b, at, p->mode, 1);
    canopy_put_bits(b, at, p->sync_amount, 7);
    canopy_put_bits(b, at, p->sync_shape, 1);
    canopy_put_bits(b, at, p->sync_window, 7);
}

static int canopy_read_compact(CpPreset *p, const uint8_t *b, uint32_t *at)
{
    for (uint32_t i = 0; i < CP_CONTROLS; ++i)
        p->control[i] = (uint16_t)canopy_get_bits(b, at, compact_control_bits[i]);
    for (uint32_t i = 0; i < 13; ++i)
        p->fm[i] = (uint16_t)canopy_get_bits(b, at, compact_fm_bits[i]);
    uint32_t digit = 0;
    for (uint32_t i = 0; i < sizeof(compact_groups) / sizeof(compact_groups[0]); ++i) {
        uint32_t value = canopy_get_bits(b, at, compact_groups[i].bits);
        for (uint32_t n = compact_groups[i].digits; n > 0; --n) {
            uint32_t index = digit + n - 1;
            uint32_t radix = compact_digits[index].radix, quotient = value / radix;
            compact_store(p, compact_digits[index].id, value - quotient * radix);
            value = quotient;
        }
        if (value)
            return 0;
        digit += compact_groups[i].digits;
    }
    p->control[CP_RATE] = (uint16_t)(canopy_get_bits(b, at, 3) + 1);
    uint32_t rate = canopy_get_bits(b, at, 10);
    p->control[CP_WT_CLOCK] = rate >= 1000;
    p->control[CP_WT_RATE] = (uint16_t)(rate < 1000 ? rate + 1 : rate - 999);
    if (!chord_unrank(&p->shape, canopy_get_bits(b, at, 19)))
        return 0;
    p->mode = (uint8_t)canopy_get_bits(b, at, 1);
    p->sync_amount = (uint8_t)canopy_get_bits(b, at, 7);
    p->sync_shape = (uint8_t)canopy_get_bits(b, at, 1);
    p->sync_window = (uint8_t)canopy_get_bits(b, at, 7);
    return 1;
}
#endif
