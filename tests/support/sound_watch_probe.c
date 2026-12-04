/* core/sound-watch's loader and writer entries (sound-watch.s) around the real DT2 1.17 Sound deserializer and writer, on
 * synthetic RAM records: each case runs the stock routine directly on one copy and through the entry on another, and compares
 * the results, the bytes and the clients' calls. A case returns 0 when it holds. */
#include <stdint.h>

extern uint32_t sw_load_entry(uint32_t destination, uint32_t record);
extern uint32_t sw_save_entry(uint32_t record, uint32_t sound, uint32_t flag);
extern volatile uint32_t sw_info[4];

#define STOCK_LOAD 0x400db3b2u
#define STOCK_SAVE 0x400dba94u

enum { SOUND_WORDS = 0x450 / 4, RECORD_WORDS = 0x460 / 4, CANOPY_KEEP = 52, LOG = 32 };
static uint32_t sound_a[SOUND_WORDS], sound_b[SOUND_WORDS], record_a[RECORD_WORDS],
    record_b[RECORD_WORDS];

/* the clients' calls: an id and three arguments each */
static uint32_t log_words[LOG][4], logged;
static void note(uint32_t id, uint32_t a, uint32_t b, uint32_t c)
{
    if (logged < LOG) {
        log_words[logged][0] = id;
        log_words[logged][1] = a;
        log_words[logged][2] = b;
        log_words[logged][3] = c;
    }
    ++logged;
}

void ip_sa_load_begin(uint32_t d, uint32_t r, uint8_t *k)
{
    for (uint32_t i = 0; i < CANOPY_KEEP; ++i)
        k[i] = 0xc1; /* CANOPY's area is its own: RATTLE's must stay apart */
    note(1, d, r, (uint32_t)k);
}
void ip_sa_load_end(uint32_t d, uint32_t res, const uint8_t *k)
{
    note(2, d, res, (uint32_t)k);
}
uint32_t ip_sound_begin(uint32_t d, uint32_t r)
{
    note(3, d, r, 0);
    return 0x5a5a0001u;
}
void ip_sound_end(uint32_t token)
{
    note(4, token, 0, 0);
}
uint32_t ip_sa_saved(uint32_t r, uint32_t s, uint32_t res)
{
    note(5, r, s, res);
    return res;
}
void ip_sa_reset(uint32_t s)
{
    note(6, s, 0, 0);
}
void rattle_sound_load_begin(uint32_t d, uint32_t r, uint8_t *k)
{
    for (uint32_t i = 0; i < 16; ++i)
        k[i] = 0x52;
    note(7, d, r, (uint32_t)k);
}
void rattle_sound_load_end(uint32_t d, uint32_t res, const uint8_t *k)
{
    uint32_t ok = 1;
    for (uint32_t i = 0; i < 16; ++i)
        ok &= k[i] == 0x52;
    note(8, d, res, ok ? (uint32_t)k : 0);
}
uint32_t rattle_sound_saved(uint32_t r, uint32_t s, uint32_t res)
{
    note(9, r, s, res);
    return res;
}
void rattle_sound_init(uint32_t s)
{
    note(10, s, 0, 0);
}

static int same(const uint32_t *a, const uint32_t *b, uint32_t n)
{
    for (uint32_t i = 0; i < n; ++i)
        if (a[i] != b[i])
            return 0;
    return 1;
}

static void fill(uint32_t kind)
{
    for (uint32_t i = 0; i < SOUND_WORDS; ++i)
        sound_a[i] = sound_b[i] = 0x11110000u + i;
    for (uint32_t i = 0; i < RECORD_WORDS; ++i)
        record_a[i] = record_b[i] = 0;
    /* a v3 record: the version word, a header word, a parameter byte and the machine type (finding 351) */
    record_a[1] = record_b[1] = kind == 1 ? 0 : 3; /* kind 1: a format the stock loader refuses */
    record_a[2] = record_b[2] = 0x23456789u;
    ((uint8_t *)record_a)[0xd2] = ((uint8_t *)record_b)[0xd2] = 1;
    ((uint8_t *)sound_a)[0xa2] = ((uint8_t *)sound_b)[0xa2] = 1;
    logged = 0;
}

/* kind 0: a load the stock accepts; kind 1: one it refuses. */
uint32_t sw_load_case(uint32_t kind)
{
    fill(kind);
    uint32_t want =
        ((uint32_t (*)(uint32_t, uint32_t))STOCK_LOAD)((uint32_t)sound_a, (uint32_t)record_a);
    uint32_t loads = sw_info[0];
    uint32_t got = sw_load_entry((uint32_t)sound_b, (uint32_t)record_b);
    if ((got & 0xffu) != (want & 0xffu) || (want & 0xffu) != (kind == 0))
        return 100 + (got & 0xffu) * 10 + (want & 0xffu);
    if (!same(sound_a, sound_b, SOUND_WORDS) || !same(record_a, record_b, RECORD_WORDS))
        return 2;
    if (sw_info[0] != loads + 1 || logged != 6)
        return 300 + logged;
    uint32_t keep = log_words[0][3], s = (uint32_t)sound_b, r = (uint32_t)record_b;
    /* the order of core/instrument-play's former entry, RATTLE inside the instrument bracket */
    if (log_words[0][0] != 1 || log_words[0][1] != s || log_words[0][2] != r)
        return 4;
    if (log_words[1][0] != 7 || log_words[1][1] != s || log_words[1][2] != r ||
        log_words[1][3] != keep + CANOPY_KEEP)
        return 5;
    if (log_words[2][0] != 3 || log_words[2][1] != s || log_words[2][2] != r)
        return 6;
    if (log_words[3][0] != 2 || log_words[3][1] != s || log_words[3][2] != got ||
        log_words[3][3] != keep)
        return 7;
    if (log_words[4][0] != 8 || log_words[4][1] != s || log_words[4][2] != got ||
        log_words[4][3] != keep + CANOPY_KEEP)
        return 8; /* RATTLE's bytes survived CANOPY's write and the stock body */
    if (log_words[5][0] != 4 || log_words[5][1] != 0x5a5a0001u)
        return 9;
    return 0;
}

/* The writer on the Sound the stock loaded: the same record bytes and result directly and through the entry. The writer returns a
 * C bool: only the low byte of d0 is defined, and its callers test that. */
uint32_t sw_save_case(uint32_t flag)
{
    fill(0);
    ((uint32_t (*)(uint32_t, uint32_t))STOCK_LOAD)((uint32_t)sound_a, (uint32_t)record_a);
    for (uint32_t i = 0; i < SOUND_WORDS; ++i)
        sound_b[i] = sound_a[i];
    for (uint32_t i = 0; i < RECORD_WORDS; ++i)
        record_a[i] = record_b[i] = 0xeeeeeeeeu;
    uint32_t want = ((uint32_t (*)(uint32_t, uint32_t, uint32_t))STOCK_SAVE)(
        (uint32_t)record_a, (uint32_t)sound_a, flag);
    uint32_t saves = sw_info[1];
    logged = 0;
    uint32_t got = sw_save_entry((uint32_t)record_b, (uint32_t)sound_b, flag);
    if ((got & 0xffu) != (want & 0xffu) || (want & 0xffu) != 1)
        return 0x100u | (got & 0xffu) << 4 | (want & 0xffu);
    if (!same(record_a, record_b, RECORD_WORDS) || !same(sound_a, sound_b, SOUND_WORDS))
        return 2;
    if (sw_info[1] != saves + 1 || logged != 2)
        return 300 + logged;
    if (log_words[0][0] != 5 || log_words[0][1] != (uint32_t)record_b ||
        log_words[0][2] != (uint32_t)sound_b || log_words[0][3] != got)
        return 4;
    if (log_words[1][0] != 9 || log_words[1][3] != got)
        return 5;
    return 0;
}
