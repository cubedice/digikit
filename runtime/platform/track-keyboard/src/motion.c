/* One destination per lane. Playback follows the committed pattern
 * boundaries. Recording writes a separate buffer until one lap completes. */
#include "motion-store.h"
#include "track-memory.h"
#include "track-keyboard.h"
#include <dk/shared/keys.h>
#ifdef __m68k__
#pragma GCC optimize("no-jump-tables", "no-tree-loop-distribute-patterns")
#endif

#ifdef __m68k__
extern uint32_t dkrt_irq_mask(void);
extern void dkrt_irq_restore(uint32_t);
#endif
extern volatile uint32_t pp_position[16];
extern uint32_t pp_record_frames(uint32_t bars);
static MotionPanel ui;
static struct {
    Motion lanes[16 * MOTION_LANES];
    uint32_t epoch, seq, generation, origin, start, step_frames;
    /* A new take starts at the next downbeat, even if its length does
     * not divide the pattern. Do not rephase the other playing lanes. */
    uint32_t shift[16 * MOTION_LANES], draft_shift;
    unsigned pattern, track, filled;
    unsigned active, indices[16 * MOTION_LANES];
    uint8_t broken;
    int8_t scratch[MOTION_POINTS];
    bool clocked;
} bank;

const MotionPanel *motion_panel(void)
{
    return &ui;
}

static unsigned slot(void)
{
    return bank.track * MOTION_LANES + ui.lane - 1;
}

static const Motion *lane(unsigned index)
{
    return ui.lane && index == slot() ? &ui.draft : &bank.lanes[index];
}

static void scan(void)
{
    bank.active = 0;
    for (unsigned i = 0; i < 16 * MOTION_LANES; i++) {
        const Motion *m = lane(i);
        if (m->enabled && m->key && !(bank.broken & (1u << (i / (2 * MOTION_LANES)))))
            bank.indices[bank.active++] = i;
    }
}

void motion_bind(uint32_t epoch, unsigned pattern)
{
    memset(&bank, 0, sizeof bank);
    memset(&ui, 0, sizeof ui);
    bank.epoch = epoch;
    bank.pattern = pattern;
    if (!epoch || pattern >= 128)
        return;
    for (unsigned i = 0; i < 8; i++)
        if (!motion_load(epoch, pattern, i, bank.lanes + 2 * MOTION_LANES * i))
            bank.broken |= 1u << i;
    scan();
}

void motion_page(unsigned track, unsigned number)
{
    memset(&ui, 0, sizeof ui);
    bank.track = track;
    if (track < 16 && number && number <= MOTION_LANES) {
        ui.lane = number;
        bank.draft_shift = bank.shift[slot()];
        if (bank.broken & (1u << (track / 2))) {
            ui.missing = true;
            ui.notice = "CHECK MOTION";
        } else
            ui.draft = bank.lanes[slot()];
        if (!ui.draft.key)
            ui.draft = (Motion){.key = 36, .steps = 16, .depth = 127, .slide = 1};
        ui.value = ui.draft.data[0];
    }
    scan();
}

static void finish(void)
{
    ui.state = MOTION_IDLE;
    bank.draft_shift = bank.start - bank.origin;
    memcpy(ui.draft.data, bank.scratch, motion_count(ui.draft.steps));
    ui.draft.enabled = 1;
    ui.dirty = true;
    ui.value = ui.draft.data[ui.edit];
    ui.notice = NULL;
    scan();
}

static void stop_take(void)
{
    ui.state = MOTION_IDLE;
    ui.notice = "CANCELED";
    ui.value = ui.draft.data[ui.edit];
}

static void save(bool erase)
{
    unsigned i = slot(), first = (bank.track & ~1u) * MOTION_LANES;
    Motion empty = {0};
    const Motion *m = erase ? &empty : &ui.draft;
    if (!motion_store(bank.epoch, bank.pattern, bank.track / 2, bank.lanes + first, i - first, m)) {
        ui.notice = "SAVE FAILED";
        return;
    }
    bank.lanes[i] = *m;
    bank.shift[i] = erase ? 0 : bank.draft_shift;
    motion_page(bank.track, ui.lane);
    ui.notice = erase ? "CLEARED" : NULL;
}

void motion_key(unsigned key)
{
    if (ui.missing)
        return;
    if (ui.state == MOTION_ERASE) {
        if (key == DK_KEY_YES)
            save(true);
        else {
            ui.state = MOTION_IDLE;
            ui.notice = NULL;
        }
        return;
    }
    if (ui.state == MOTION_TAKE || ui.state == MOTION_ARMED) {
        if (key == DK_KEY_ENC8 || key == DK_KEY_NO)
            stop_take();
        return;
    }
    ui.notice = NULL;
    if (key == DK_KEY_YES && ui.dirty)
        save(false);
    if (key == DK_KEY_ENC7) {
        ui.state = MOTION_ERASE;
        ui.notice = "CLEAR? YES/NO";
    }
    if (key == DK_KEY_ENC8) {
        if (sc_read(sc_id(bank.track, ui.draft.key)) < 0) {
            ui.notice = "NO DEST";
            return;
        }
        ui.state = MOTION_ARMED;
        ui.notice = "ARMED  STEP 1";
        bank.filled = 0;
        ui.value = 0;
    }
}

/* Preserve the gesture's shape when changing length. */
static void resize(unsigned steps)
{
    Motion *m = &ui.draft;
    unsigned old = motion_count(m->steps), n = motion_count(steps);
    if (steps == m->steps)
        return;
    for (unsigned i = 0; i < n; i++)
        bank.scratch[i] = m->data[i * old / n];
    memcpy(m->data, bank.scratch, n);
    m->steps = steps;
    ui.edit = 0;
    ui.play = 0;
    ui.value = m->data[0];
}

void motion_turn(unsigned knob, int amount)
{
    if (ui.missing || ui.state == MOTION_ERASE)
        return;
    Motion *m = &ui.draft;
    if (ui.state != MOTION_IDLE) {
        if (knob == 8 || knob == 9)
            ui.value = tk_clamp(ui.value + amount, -127, 127);
        return;
    }
    ui.notice = NULL;
    switch (knob) {
    case 1:
        m->enabled = amount > 0;
        break;
    case 2:
        resize(tk_clamp(m->steps + amount, 1, 128));
        break;
    case 3:
    case 4:
        m->key = sc_select(bank.track, m->key, knob == 3, amount);
        break;
    case 5:
        m->slide = amount > 0;
        break;
    case 6:
        m->depth = tk_clamp(m->depth + amount, -127, 127);
        break;
    case 7:
        ui.edit = tk_clamp(ui.edit + amount, 0, (int)motion_count(m->steps) - 1);
        ui.value = m->data[ui.edit];
        return;
    case 8:
    case 9:
        ui.value = tk_clamp(ui.value + amount, -127, 127);
        m->data[ui.edit] = ui.value;
        m->enabled = 1;
        break;
    default:
        return;
    }
    ui.dirty = true;
    scan();
}

static int value_at(const Motion *m, unsigned pos)
{
    unsigned i = pos >> 8, fraction = pos & 255;
    int v = m->data[i];
    if (m->slide && fraction) {
        unsigned next = i + 1 == motion_count(m->steps) ? 0 : i + 1;
        v += (m->data[next] - v) * (int)fraction / 256;
    }
    return v;
}
/* The wire counter advances once per nominal master step. Use its
 * committed block as the fraction origin so a slow UI pass cannot drift. */
bool motion_tick(ModValues *out)
{
    if (!ui.lane && !bank.active)
        return false;
    unsigned prev = ui.play, state = ui.state;
    bool running = ui.running;
    /* The audio interrupt publishes all these fields at one boundary.
     * A torn read here could otherwise cancel a valid recording. */
#ifdef __m68k__
    uint32_t saved = dkrt_irq_mask();
#endif
    unsigned serial = pp_position[3], generation = pp_position[4], flags = pp_position[5];
    unsigned step = pp_position[7], length = pp_position[8],
             since = pp_position[12] - pp_position[10];
#ifdef __m68k__
    dkrt_irq_restore(saved);
#endif
    if ((flags & 3) != 3 || !length || step >= length) {
        if (ui.state == MOTION_TAKE || (ui.state == MOTION_ARMED && running && !(flags & 2)))
            stop_take();
        bank.clocked = false;
        ui.running = false;
        return running || state != ui.state;
    }
    ui.running = true;
    bool start = !bank.clocked || generation != bank.generation;
    bool edge = start || serial != bank.seq;
    if (start && state == MOTION_TAKE)
        stop_take();
    if (edge) {
        if (start) {
            bank.origin = serial - step;
            memset(bank.shift, 0, sizeof bank.shift);
            bank.draft_shift = 0;
        }
        bank.clocked = true;
        bank.generation = generation;
        bank.seq = serial;
        bank.step_frames = pp_record_frames(0) / length;
        if (!step && ui.state == MOTION_ARMED) {
            ui.state = MOTION_TAKE;
            ui.notice = NULL;
            bank.start = serial;
        }
    }
    unsigned fraction = bank.step_frames && since < 65536 ? since * 8192u / bank.step_frames : 0;
    if (fraction > 255)
        fraction = 255;
    if (ui.state == MOTION_TAKE) {
        unsigned passed = serial - bank.start;
        unsigned count = motion_count(ui.draft.steps);
        if (passed >= ui.draft.steps) {
            while (bank.filled < count)
                bank.scratch[bank.filled++] = ui.value;
            finish();
        } else {
            unsigned i = (passed * 256 + fraction) * (count / ui.draft.steps) / 256;
            while (bank.filled <= i)
                bank.scratch[bank.filled++] = ui.value;
            ui.play = i;
            int delta = ui.value * ui.draft.depth / 127;
            unsigned id = sc_id(bank.track, ui.draft.key);
            if (delta && sc_read(id) >= 0)
                out->locks[out->n++] = (ScLock){id, delta};
        }
    }
    for (unsigned k = 0; k < bank.active; k++) {
        unsigned i = bank.indices[k];
        const Motion *m = lane(i);
        unsigned shift = ui.lane && i == slot() ? bank.draft_shift : bank.shift[i];
        unsigned pos = (((serial - bank.origin - shift) % m->steps) * 256 + fraction) *
                       (motion_count(m->steps) / m->steps);
        if (ui.lane && i == slot()) {
            if (ui.state == MOTION_TAKE)
                continue;
            ui.play = pos >> 8;
        }
        int delta = value_at(m, pos) * m->depth / 127;
        unsigned id = sc_id(i / MOTION_LANES, m->key);
        if (delta && sc_read(id) >= 0)
            out->locks[out->n++] = (ScLock){id, delta};
    }
    return ui.lane && (prev != ui.play || running != ui.running || state != ui.state);
}

int motion_point(unsigned index)
{
    if (index >= motion_count(ui.draft.steps))
        return 0;
    if (ui.state == MOTION_TAKE)
        return index < bank.filled ? bank.scratch[index] : 0;
    return ui.draft.data[index];
}
