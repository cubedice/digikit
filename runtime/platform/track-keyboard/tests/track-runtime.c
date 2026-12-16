#include <assert.h>

/* Exercise the real TRIG fast path. Link only the query and its native inputs,
 * without starting a player or a firmware UI on the host. */
#include "../src/track-runtime.c"

static uint32_t now, selected, stamp, running;
static bool reserved;
static int machine;
volatile uint32_t pp_position[16];

uint32_t dkrt_blocks(void)
{
    return now;
}
uint32_t pp_transport_running(void)
{
    return running;
}
uint32_t pp_current_pattern(void)
{
    return selected;
}
uint32_t tk_pattern_fw_selected(void)
{
    return selected;
}
uint32_t tk_pattern_fw_revision(void)
{
    return stamp;
}
uint32_t dkrt_irq_mask(void)
{
    return 0;
}
void dkrt_irq_restore(uint32_t sr)
{
    assert(!sr);
}
bool tk_pool_fw_reserved(uint8_t track)
{
    assert(track == 0);
    return reserved;
}
int tk_native_kind(uint8_t track)
{
    assert(track == 0);
    return machine;
}

int main(void)
{
    /* Even a first touch in block zero must bring up the player. */
    assert(!touch_current(0));
    editing_pattern = selected = 100;
    kind[0] = machine = TK_NATIVE_AUDIO;
    assert(!touch_current(0));
    registered = 1;
    assert(touch_current(0) && !touch_current(1));
    now++;
    assert(!touch_current(0));
    block = now;
    assert(touch_current(0));

    /* Same clock, new pattern, paste, pool admission or machine. */
    selected++;
    assert(!touch_current(0));
    editing_pattern = selected;
    stamp++;
    assert(!touch_current(0));
    revision = stamp;
    reserved = true;
    assert(!touch_current(0));
    reserved = false;
    machine = TK_NATIVE_MIDI;
    assert(!touch_current(0));
    kind[0] = machine;
    assert(touch_current(0));

    /* START, audible pattern handoff, step edge, STOP. */
    running = 1;
    assert(!touch_current(0));
    was_running = true;
    pattern = selected;
    assert(touch_current(0));
    pp_position[5] = 3;
    polled_serial = pp_position[3] = 1;
    pp_position[6] = 200;
    assert(!touch_current(0));
    pattern = pp_position[6];
    assert(touch_current(0));
    pp_position[3]++;
    assert(!touch_current(0));
    polled_serial = pp_position[3];
    running = 0;
    assert(!touch_current(0));
}
