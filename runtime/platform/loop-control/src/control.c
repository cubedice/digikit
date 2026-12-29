/* The home of the loop effect's controls (DTII): the crossfader and the counters of ARM and DROP, held outside the kit,
 * and the engine's status as the DSP returns it. No audio is read on the ColdFire.
 *
 * To the engine: the fx service asks fx_held_values for the effect's values instead of reading the kit, and sends them
 * as the parameter words of the effect's row, the way it sends any knob. From the engine: core/dsp-link returns the
 * status mailbox in fourteen spare words of the reply, the same carrier in each group of four blocks (dk_loop.inc,
 * LS_WIRE_HOLD). The phrase effect's reply takes the same cells in two groups of four of each sixteen blocks, and RELAY's
 * in others, so the block interrupt looks at every reply (loop_reply_frame) and keeps the newest status; loop_ui_tick takes
 * it on the UI task. */
#include <dk/loop.h>
typedef uint32_t u32;
typedef uint16_t u16;
extern u32 dkrt_irq_mask(void);
extern void dkrt_irq_restore(u32);

/* register::effect_id of the loop effect: the module id of Overloop and its effect id "loop" */
#define LOOP_EFFECT 0xca1bu
/* UI passes without a new heartbeat after which the status is not fresh */
#define STALE 60u

/* The raw values (LP_*): exported so that a device test reads what both pages set. */
u32 loop_control_raw[LP_COUNT];
#define raw loop_control_raw
static u32 status[LS_WORDS];
static volatile u32 age = 2 * STALE;
static u32 last_seq;
/* The newest carrier the block interrupt found in a reply, and how many it found (it writes both; the UI task copies them
 * with the interrupt masked). The count the UI task took last. */
static volatile u32 newest[LS_WIRE_WORDS], newest_count;
static volatile u32 taken_count;
/* The native FX page of the loop effect, as the fx service last said, and the UI passes since it said so. */
static u32 page, asked = 2 * STALE;
#include "wave.inc"
/* Diagnostics for the device test: status updates taken, and loops the home has seen. For a read on the device (the block
 * interrupt writes them): replies with the carrier's magic, and those refused by the check or the state (a copy that holds
 * rows of two blocks, finding 399). */
u32 loop_control_updates, loop_control_seen;
u32 loop_control_carriers, loop_control_refused;

u32 dkrt_loop_get(u32 index)
{
    return index < LP_COUNT ? raw[index] : 0;
}
void dkrt_loop_xfad(u32 value)
{
    raw[LP_XFAD] = value > LP_MAX ? LP_MAX : value;
}
void dkrt_loop_arm(void)
{
    raw[LP_ARM] = (raw[LP_ARM] + 1) & LP_MAX;
}
void dkrt_loop_drop(void)
{
    raw[LP_DROP] = (raw[LP_DROP] + 1) & LP_MAX;
}
u32 dkrt_loop_status(u32 *out)
{
    for (u32 i = 0; i < LS_WORDS; ++i)
        out[i] = status[i];
    return age < STALE;
}

/* The native FX page of the loop effect, or 0 while no loop effect is loaded (the fx service has not asked for its values
 * for a while). */
u32 dkrt_loop_page(void)
{
    return asked < STALE ? page : 0;
}

/* One UI pass: the status and the page grow older. */
extern void relay_ui_pass(void) __attribute__((weak));
void loop_control_pass(void)
{
    if (relay_ui_pass)
        relay_ui_pass();
    if (age < 2 * STALE)
        ++age;
    if (asked < 2 * STALE)
        ++asked;
}

/* The fx service's question (its `[[info]]` entry), once a UI pass for every effect that is loaded: the raw values of the
 * effect ID, on the kit's scale (a value 0 .. 127 in the high byte), when this home holds them. NATIVE_PAGE is the FX page
 * of that effect. */
static int32_t scene_blend;
int32_t loop_scene_value(void)
{
    return dkrt_loop_page() ? (int32_t)raw[LP_XFAD] : -1;
}
void loop_scene_apply(int32_t delta)
{
    scene_blend = delta;
}

int fx_held_values(u32 id, u32 native_page, u16 *out)
{
    if (id != LOOP_EFFECT)
        return 0;
    if (asked >= STALE || page != native_page)
        scene_blend = 0;
    page = native_page;
    asked = 0;
    for (u32 j = 0; j < 8; ++j)
        out[j] = j < LP_COUNT ? (u16)(raw[j] << 8) : 0;
    int blend = (int)raw[LP_XFAD] + scene_blend;
    out[LP_XFAD] = (u16)((blend < 0 ? 0 : blend > 127 ? 127 : blend) << 8);
    return 1;
}

/* A status the DSP returned (LS_WORDS words; words 7, 14 and 15 are 0). A new loop sets the crossfader to LOOP, where the
 * engine holds it until it reads this count back in LP_SEEN. */
static void loop_control_status(const u32 *words)
{
    int32_t advance = (int32_t)(words[LS_HEARTBEAT] - last_seq);
    if (!advance || (advance < 0 && age < STALE))
        return;
    last_seq = words[LS_HEARTBEAT];
    age = 0;
    ++loop_control_updates;
    for (u32 i = 0; i < LS_WORDS; ++i)
        status[i] = words[i];
    u32 count = (words[LS_STATE] >> LS_COUNT_SHIFT) & LP_MAX;
    if (count != raw[LP_SEEN]) {
        raw[LP_SEEN] = count;
        if (words[LS_STATE] & LS_LOOP)
            raw[LP_XFAD] = LP_MAX;
        ++loop_control_seen;
    }
}

/* core/dsp-link calls this once a block, in the block interrupt, with the copy of the DSP's last reply (as it calls
 * phrase_write_frame). It keeps the carrier when the reply holds one: the phrase reply and RELAY's have the same cells in up
 * to three groups of four blocks of each sixteen, and a status read once a UI pass could miss the carrier's group. A copy can
 * hold rows 17 to 20 of one block's reply and rows 29 to 31 of another's: the check refuses it, and since the DSP side sends
 * the same carrier in each group of four, a copy of two blocks of one group is whole. The same carrier again is no news.
 * Halfwords arrive low half first (the DSP and the ColdFire have different byte order). Short: fourteen words, no
 * allocation. */
void loop_reply_frame(const volatile u16 *p)
{
    u32 w[LS_WIRE_WORDS];
    if (!p)
        return;
    /* Check the envelope before interpreting either the state or the heartbeat. The same frame cells also carry PRISM
     * and RELAY replies, and a mixed copy can have plausible state and length under the loop marker. */
    u32 check = LS_WIRE_MAGIC;
    for (u32 j = 0; j < LS_WIRE_WORDS; ++j) {
        /* The carrier's cells: +0x44 and +0x48 of rows 17 to 20 and 29 to 31. FX diagnostics own rows 1 to 16,
         * instruments 21 to 28. */
        u32 row = j < 8 ? 17 + j / 2 : 29 + (j - 8) / 2;
        u32 off = (0x1c + 0x54 * row + 0x44 + (j & 1) * 4) / 2;
        w[j] = p[off] | ((u32)p[off + 1] << 16);
        if (!j && w[j] != LS_WIRE_MAGIC)
            return;
        if (j && j != LS_WIRE_CHECK)
            check = ((check << LS_WIRE_ROT) | (check >> (32 - LS_WIRE_ROT))) ^ w[j];
    }
    ++loop_control_carriers;
    if (w[LS_WIRE_CHECK] != check || ((w[LS_STATE] & LS_LOOP) != (w[LS_LOOP_FRAMES] != 0))) {
        ++loop_control_refused;
        return;
    }
    /* The checksum occupies a reserved carrier word, not part of the engine's logical status. */
    w[LS_WIRE_CHECK] = 0;
    /* Order against the last packet admitted by the interrupt, including any packet still waiting for the UI.
     * A genuinely restarted stream can begin at a lower heartbeat after the old stream expires. */
    int32_t advance = (int32_t)(w[LS_HEARTBEAT] - newest[LS_HEARTBEAT]);
    if (!advance || (advance < 0 && (age < STALE || newest_count != taken_count)))
        return;
    wave_accept(w);
    for (u32 j = 0; j < LS_WIRE_WORDS; ++j)
        newest[j] = w[j];
    ++newest_count;
}

/* Once a UI pass (the platform's optional tick): the newest status the block interrupt kept. Mask only during this bounded
 * copy. */
void loop_ui_tick(void)
{
    u32 words[LS_WORDS];
    loop_control_pass();
    u32 sr = dkrt_irq_mask();
    u32 count = newest_count;
    for (u32 j = 0; j < LS_WIRE_WORDS; ++j)
        words[j] = newest[j];
    dkrt_irq_restore(sr);
    if (count == taken_count)
        return;
    words[LS_MAGIC] = LS_MAGIC_VALUE;
    words[14] = words[15] = 0;
    loop_control_status(words);
    taken_count = count;
}
