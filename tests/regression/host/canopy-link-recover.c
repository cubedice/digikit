/* Host test of the automatic recovery of the note transport (control.c recover_tick): the real control code with the
 * modeled adapter of canopy-settings.c. */
#define main settings_driver_main
#include "canopy-settings.c"
#undef main
#undef phase
#include <assert.h>

static void ticks(int n)
{
    for (int i = 0; i < n; ++i)
        instrument_play_tick();
}

static void config_follows_revision(void)
{
    IpInst *in = &inst[0];
    healthy = 1;
    mi_transport.faults = 0;
    in->phase = 1;
    config_count = 0;
    tick_instance(0, in);
    assert(config_count == 32 && config_revision == src_state.revision);

    /* The modeled adapter rejects submissions. Simulate a committed bank,
     * then a Sound edit with no SRC view open and a busy submit retry. */
    in->phase = 3;
    mi_transport.applied[0] = config_revision;
    config_count = 0;
    tick_instance(0, in);
    assert(!config_count);
    pad_color = 87;
    tick_instance(0, in);
    assert(config_count == 32 && config_words[2] == 87);
    assert(config_revision > mi_transport.applied[0]);
    config_count = 0;
    tick_instance(0, in);
    assert(config_count == 32 && config_revision == src_state.revision);
    mi_transport.applied[0] = config_revision;
    config_count = 0;
    tick_instance(0, in);
    assert(!config_count);
}

static void src_fallback_reports_admission_state(void)
{
    admitted = listed_type = 16;
    ip_tracks[0] = 0;
    ip_tracks[1] = 4;
    ip_tracks[2] = 10;
    ip_tracks[3] = 11;
    const uint32_t owners = (1u << 0) | (1u << 4) | (1u << 10) | (1u << 11);
    assert(instrument_src_unavailable(12, admitted) == (IP_SRC_FULL | owners));
    assert(instrument_src_unavailable(12, 5) == 0);
    assert(instrument_src_unavailable(2, admitted) == IP_SRC_LOADING);
    assignment_pending = 1;
    assert(instrument_src_unavailable(12, admitted) == IP_SRC_LOADING);
    assignment_pending = 0;
    ip_tracks[3] = IP_NONE;
    assert(instrument_src_unavailable(12, admitted) == IP_SRC_LOADING);

    fault_generation = admitted;
    assert(instrument_src_unavailable(12, admitted) == IP_SRC_LOST);
    admitted = 0;
    assert(instrument_src_unavailable(12, listed_type) == IP_SRC_LOST);
    listed_type = 0;
    assert(instrument_src_unavailable(12, 16) == 0);
}

static void scene_targets_follow_admission(void)
{
    /* Editing a non-selected track reads its base, never the foreground Sound. */
    ip_tracks[1] = inst[1].track = inst[1].bound = 10;
    inst[1].pad_fold = 24;
    inst[1].pad_drift = 36;
    inst[1].phase = 2;
    assert(instrument_scene_value(10, SCENE_DRFT) == -1);
    inst[1].phase = 3;
    assert(instrument_scene_value(10, SCENE_DRFT) == 36);
    assert(instrument_scene_value(10, SCENE_FOLD) == -1);
    cur = &inst[1];
    pad_family = CP_FAMILY_FM;
    cur = &inst[0];
    assert(instrument_scene_value(10, SCENE_FOLD) == 24);
    assert(instrument_scene_value(10, 0) == -1);
    ip_tracks[1] = IP_NONE;
    assert(instrument_scene_value(10, SCENE_FOLD) == -1);
    assert(instrument_scene_value(16, SCENE_DRFT) == -1);
}

int main(void)
{
    admitted = 1;
    /* A healthy transport is left alone. */
    ticks(3 * RECOVER_TICKS);
    assert(!recover_calls && !ip_recoveries);

    /* A fault is given about a second; then the recovery is tried. With an invalid reply guard the adapter refuses and
     * the fault stays: that case needs the restart the menu names. */
    mi_transport.faults = 1;
    ticks(RECOVER_TICKS - 1);
    assert(!recover_calls);
    ticks(1);
    assert(recover_calls == 1 && !ip_recoveries && mi_transport.faults);

    /* With a valid guard the next attempt recovers and counts it. */
    recover_result = 0;
    ticks(RECOVER_TICKS);
    assert(recover_calls == 2 && ip_recoveries == 1 && !mi_transport.faults);

    /* A fault that clears by itself restarts the wait. */
    mi_transport.faults = 1;
    ticks(RECOVER_TICKS - 1);
    mi_transport.faults = 0;
    ticks(1);
    mi_transport.faults = 1;
    ticks(RECOVER_TICKS - 1);
    assert(recover_calls == 2);
    ticks(1);
    assert(recover_calls == 3 && ip_recoveries == 2);

    /* A voice fault the DSP reported for this generation is not recovered here. */
    mi_transport.faults = 1;
    fault_generation = admitted;
    ticks(2 * RECOVER_TICKS);
    assert(recover_calls == 3 && mi_transport.faults);
    fault_generation = 0;

    /* The number of recoveries per boot is bounded. */
    for (int i = 0; i < 2 * RECOVER_LIMIT; ++i) {
        mi_transport.faults = 1;
        ticks(RECOVER_TICKS);
    }
    assert(ip_recoveries == RECOVER_LIMIT && mi_transport.faults);
    config_follows_revision();
    scene_targets_follow_admission();
    src_fallback_reports_admission_state();
    return 0;
}
