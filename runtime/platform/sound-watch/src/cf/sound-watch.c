/* core/sound-watch: the clients of the stock Sound loader, writer, initializer and machine-type write (sound-watch.s).
 *
 * The clients are CANOPY's Sound persistence (core/instrument-play: sound-persist.c, finding 351, and the instrument service's
 * load bracket through the forwarders of its seam.s) and RATTLE's values (core/rattle, docs/plans/rattle-track-fx.md step 4).
 * Every client is an optional symbol, so either module may be missing from the image. The order is fixed: CANOPY first, then
 * RATTLE, and the instrument service's bracket outermost around the stock load, as before. RATTLE takes no machine-type write,
 * because stock keeps a Sound's Track FX across a machine change.
 *
 * The hooks may run in any task and in interrupts. Each client serializes its own store. */
#include <stdint.h>

/* The loader's payload area of sound-watch.s: CANOPY's 48 bytes, then RATTLE's 16. */
enum { SW_CANOPY_KEEP = 48, SW_RATTLE_KEEP = 16 };

/* core/instrument-play (sound-persist.c; ip_sound_begin and ip_sound_end are forwarders into services/instrument.dks) */
extern void ip_sa_load_begin(uint32_t destination, uint32_t record, uint8_t *keep)
    __attribute__((weak));
extern void ip_sa_load_end(uint32_t destination, uint32_t result, const uint8_t *keep)
    __attribute__((weak));
extern uint32_t ip_sound_begin(uint32_t destination, uint32_t record) __attribute__((weak));
extern void ip_sound_end(uint32_t token) __attribute__((weak));
extern uint32_t ip_sa_saved(uint32_t record, uint32_t sound, uint32_t result) __attribute__((weak));
extern void ip_sa_reset(uint32_t sound) __attribute__((weak));
/* core/rattle */
extern void rattle_sound_load_begin(uint32_t destination, uint32_t record, uint8_t *keep)
    __attribute__((weak));
extern void rattle_sound_load_end(uint32_t destination, uint32_t result, const uint8_t *keep)
    __attribute__((weak));
extern uint32_t rattle_sound_saved(uint32_t record, uint32_t sound, uint32_t result)
    __attribute__((weak));
extern void rattle_sound_init(uint32_t sound) __attribute__((weak));

/* For tests: [0] loads, [1] saves, [2] initializations, [3] machine-type changes. */
volatile uint32_t sw_info[4];

/* Before the stock load: each client keeps what it needs of the record. The result is the instrument service's token for
 * sw_load_end (0 without it). */
uint32_t sw_load_begin(uint32_t destination, uint32_t record, uint8_t *keep)
{
    ++sw_info[0];
    if (ip_sa_load_begin)
        ip_sa_load_begin(destination, record, keep);
    if (rattle_sound_load_begin)
        rattle_sound_load_begin(destination, record, keep + SW_CANOPY_KEEP);
    return ip_sound_begin ? ip_sound_begin(destination, record) : 0;
}

/* After the stock load, with its result. A failed load wrote nothing; each client checks the result itself. */
void sw_load_end(uint32_t destination, uint32_t result, const uint8_t *keep, uint32_t token)
{
    if (ip_sa_load_end)
        ip_sa_load_end(destination, result, keep);
    if (rattle_sound_load_end)
        rattle_sound_load_end(destination, result, keep + SW_CANOPY_KEEP);
    if (ip_sound_end)
        ip_sound_end(token);
}

/* After the stock writer: each client may add its payload to the record or refuse the save (result 0). */
uint32_t sw_saved(uint32_t record, uint32_t sound, uint32_t result)
{
    ++sw_info[1];
    if (ip_sa_saved)
        result = ip_sa_saved(record, sound, result);
    if (rattle_sound_saved)
        result = rattle_sound_saved(record, sound, result);
    return result;
}

/* The Sound initializer: every client's state of the Sound goes back to its defaults. */
void sw_sound_init(uint32_t sound)
{
    ++sw_info[2];
    if (ip_sa_reset)
        ip_sa_reset(sound);
    if (rattle_sound_init)
        rattle_sound_init(sound);
}

/* A machine-type change of a Sound: CANOPY's settings go back to their defaults. RATTLE keeps its values, as stock keeps the
 * Track FX. */
void sw_sound_type(uint32_t sound)
{
    ++sw_info[3];
    if (ip_sa_reset)
        ip_sa_reset(sound);
}
