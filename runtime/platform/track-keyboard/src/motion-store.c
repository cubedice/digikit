/* Each pair of tracks gets one sparse record. A full pair of 3 x 128
 * points per track fits atomically in a single 1024-byte project value. */
#include "motion.h"
#include "track-memory.h"
#include "motion-store.h"
#ifdef __m68k__
#pragma GCC optimize("no-jump-tables", "no-tree-loop-distribute-patterns")
#endif
extern int32_t dkrt_project_get(uint32_t, const char *, void *, uint32_t);
extern int32_t dkrt_project_put(uint32_t, const char *, const void *, uint32_t);
enum { PAIR = MOTION_LANES * 2, MAX_BYTES = 4 + PAIR * (6 + MOTION_POINTS) };
unsigned motion_count(unsigned steps)
{
    return steps * (steps <= 32 ? 4 : steps <= 64 ? 2 : 1);
}

static void key(char name[11], unsigned pattern, unsigned pair)
{
    memcpy(name, "motion0000", 11);
    name[6] += pattern / 100;
    name[7] += pattern / 10 % 10;
    name[8] += pattern % 10;
    name[9] += pair;
}

bool motion_load(uint32_t epoch, unsigned pattern, unsigned pair, Motion *bank)
{
    uint8_t data[MAX_BYTES];
    char name[11];
    key(name, pattern, pair);
    int n = dkrt_project_get(epoch, name, data, sizeof data);
    if (!n)
        return true;
    if (n < 4 || n > MAX_BYTES || !tk_bytes_equal(data, "MTN1", 4))
        return false;
    int last = -1;
    for (int i = 4; i < n;) {
        if (n - i < 6)
            return false;
        int j = data[i++];
        if (j <= last || j >= PAIR)
            return false;
        last = j;
        Motion *m = bank + j;
        m->key = data[i++];
        m->steps = data[i++];
        m->enabled = data[i++];
        m->slide = data[i++];
        m->depth = (int8_t)data[i++];
        if (!m->key || !sc_def(sc_id(2 * pair + j / MOTION_LANES, m->key)) || !m->steps ||
            m->steps > 128 || m->enabled > 1 || m->slide > 1 || m->depth == -128)
            return false;
        unsigned count = motion_count(m->steps);
        if ((unsigned)(n - i) < count)
            return false;
        for (unsigned k = 0; k < count; k++) {
            m->data[k] = (int8_t)data[i++];
            if (m->data[k] == -128)
                return false;
        }
    }
    return true;
}

bool motion_store(uint32_t epoch, unsigned pattern, unsigned pair, const Motion *bank,
                  unsigned slot, const Motion *draft)
{
    uint8_t data[MAX_BYTES];
    char name[11];
    key(name, pattern, pair);
    memcpy(data, "MTN1", 4);
    unsigned at = 4;
    for (unsigned i = 0; i < PAIR; i++) {
        const Motion *m = i == slot ? draft : bank + i;
        if (!m->key)
            continue;
        data[at++] = i;
        data[at++] = m->key;
        data[at++] = m->steps;
        data[at++] = m->enabled;
        data[at++] = m->slide;
        data[at++] = (uint8_t)m->depth;
        unsigned count = motion_count(m->steps);
        memcpy(data + at, m->data, count);
        at += count;
    }
    return dkrt_project_put(epoch, name, data, at) == 0;
}
