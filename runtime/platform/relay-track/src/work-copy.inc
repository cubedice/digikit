// One settings-only working copy per track. Never carry a sample reference
// across boots here. Only a stock Sound or project can choose the tape.
extern int dkc_settings_get(const u8 *, u32, u8 *, u32);
extern int dkc_settings_put(const u8 *, u32, const u8 *, u32);
#ifdef DK_SERVICE
#include "dk_fw_project.h"
extern const volatile int8_t relay_project_slot;
extern const u8 relay_project_base;
static u32 work_project(void)
{
    // Use the same firmware listing as the project service. A different
    // project saved over this slot must not inherit the old routing.
    int slot = relay_project_slot;
    if (slot < 0)
        return 0;
    uintptr_t fs = dk_fw_project_mmcfs();
    if (!fs)
        return 0;
    const volatile u8 *row = (const volatile u8 *)(fs + (uintptr_t)&relay_project_base + slot * 28);
    if (!row[0] || !row[8])
        return 0;
    // As in the project service, reject a listing that changed during
    // the read. The firmware can be refreshing it on another task.
    u8 identity[20];
    for (unsigned i = 0; i < sizeof identity; ++i)
        identity[i] = row[8 + i];
    u32 key = 2166136261u ^ (unsigned)slot;
    for (unsigned i = 0; i < sizeof identity; ++i) {
        if (identity[i] != row[8 + i])
            return 0;
        key = (key ^ identity[i]) * 16777619u;
    }
    return row[0] && slot == relay_project_slot ? key : 0;
}
#else
extern u32 work_project(void);
#endif

// The project listing can take longer than the entire initial kit scan.
// Only count audio blocks once the directory has supplied the project.
enum { WORK_HZ = 48000 / 32, WORK_WINDOW = 20 * WORK_HZ, WORK_GRACE = 3 * WORK_HZ, WORK_QUIET = 8 };
static const u8 work_key[] = "relay/work/v1";
struct WorkRow {
    u32 scope;
    u8 controls[SR_LEGACY_BYTES];
};
static struct {
    u8 magic[4];
    struct WorkRow row[16];
} work;
_Static_assert(sizeof work == 708, "RELAY settings v1");
static unsigned work_window, work_last_block, work_quiet, work_applying;
static unsigned work_pending, work_edited;
static u32 work_boot_project;

static u32 work_scope(u32 project, int slot)
{
    if (slot < 0 || !project)
        return 0;
    u32 scope = (project ^ (unsigned)slot) * 16777619u;
    return scope ? scope : 1;
}

static void work_tick(unsigned next)
{
    if (!work.magic[0]) {
        int size = dkc_settings_get(work_key, sizeof work_key - 1, (u8 *)&work, sizeof work);
        if (size != sizeof work || work.magic[0] != 'R' || work.magic[1] != 'W' ||
            work.magic[2] != 1 || work.magic[3] != 16) {
            for (unsigned i = 0; i < sizeof work; ++i)
                ((volatile u8 *)&work)[i] = 0;
            work.magic[0] = 'R';
            work.magic[1] = 'W';
            work.magic[2] = 1;
            work.magic[3] = 16;
        }
        for (unsigned t = 0; t < 16; ++t)
            if (work.row[t].scope)
                work_pending |= 1u << t;
    }
    if (work_pending && !work_boot_project && !next) {
        // One lookup per track sweep while the directory is unavailable.
        work_boot_project = work_project();
        if (work_boot_project) {
            work_last_block = pp_position[2];
            work_window = WORK_WINDOW;
        }
    } else if (work_window) {
        u32 now = pp_position[2], elapsed = now - work_last_block;
        work_last_block = now;
        work_window = elapsed < work_window ? work_window - elapsed : 0;
        if (!work_window)
            work_pending = 0;
    }
    // Coalesce encoder bursts on the UI task. The core handles the delayed,
    // alternating card writes. No settings I/O in a DSP or save callback.
    if (work_quiet && !--work_quiet &&
        dkc_settings_put(work_key, sizeof work_key - 1, (const u8 *)&work, sizeof work))
        say("SETTINGS FULL");
}

static void work_edit(unsigned t)
{
    // A new edit always wins, even before the directory has finished loading.
    work_pending &= ~(1u << t);
    SaStore *store = ip_sa_store();
    if (!store)
        return;
    u32 scope = work_scope(work_project(), sa_slot(store, binding[t].sound));
    if (!scope) {
        work_edited |= 1u << t;
        return;
    }
    work_edited &= ~(1u << t);
    struct WorkRow *row = &work.row[t];
    row->scope = scope;
    encode_tape(row->controls, settings + t, 0, 0, 0);
    work_quiet = WORK_QUIET;
}

static int work_restore(unsigned t, u32 scope, struct TapeRecord *saved)
{
    const struct WorkRow *row = &work.row[t];
    struct TapeRecord edit;
    if (!scope || row->scope != scope || !decode_tape(row->controls, &edit) ||
        edit.source || edit.take || edit.grid)
        return 0;
    if (work_window > WORK_GRACE)
        work_window = WORK_GRACE;
    edit.source = saved->source;
    edit.take = saved->take;
    edit.grid = saved->grid;
    *saved = edit;
    work_applying |= 1u << t;
    return 1;
}
