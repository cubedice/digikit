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
    src_fallback_reports_admission_state();
    return 0;
}
