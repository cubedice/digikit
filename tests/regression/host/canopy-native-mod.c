#include <assert.h>
#include <stdint.h>
#include "../../../runtime/platform/instrument-play/src/cf/preset.h"
#include "../../../runtime/platform/instrument-play/src/cf/seam.h"
#include "../../../runtime/platform/instrument-play/src/cf/src-mod.h"

enum { CANOPY_TYPE = 16, RELAY_TYPE = 17, RELAY_CODE = 201 };
static uint32_t generation = 1;
volatile uint32_t ip_img[IP_SEAM_WORDS];
void ip_seam_rows(void);

uint32_t dkrt_instrument_type(void)
{
    return CANOPY_TYPE;
}

uint32_t dkrt_instrument_generation(void)
{
    return generation;
}

uint32_t rtm_mod_param(uint32_t type, uint32_t mirror)
{
    assert(type != CANOPY_TYPE || !generation);
    return type == RELAY_TYPE && mirror == 31 ? RELAY_CODE : UINT32_MAX;
}

int main(void)
{
    for (uint32_t i = IPX_ip_mod_color; i < IP_SEAM_WORDS; ++i)
        ip_img[i] = i + 1;
    ip_img[IPX_rtm_mod_param] = 1;
    ip_seam_rows();

    const uint32_t mirrors[6] = {26, 27, 28, 31, 32, 33};
    const uint32_t families[4][6] = {
        {IPX_ip_mod_color, IPX_ip_mod_drift, IPX_ip_mod_mix, IPX_ip_mod_strum, IPX_ip_mod_gate,
         IPX_ip_mod_swing},
        {IPX_ip_mod_position, IPX_ip_mod_scan_depth, IPX_ip_mod_scan_rate, IPX_ip_mod_timbre_env,
         IPX_ip_mod_wtfm_depth, IPX_ip_mod_wtfm_env},
        {IPX_ip_mod_fm_depth, IPX_ip_mod_balance, IPX_ip_mod_feedback, IPX_ip_mod_fm_env,
         IPX_ip_mod_fm_attack, IPX_ip_mod_fm_release},
        {IPX_ip_mod_sync_amount, IPX_ip_mod_drift, IPX_ip_mod_mix, IPX_ip_mod_sync_source_pw,
         IPX_ip_mod_sync_carrier_pw, IPX_ip_mod_sync_carrier_tune}};
    for (uint32_t family = 0; family <= CP_FAMILY_SYNC; ++family) {
        for (uint32_t fold = 0; fold < 2; ++fold) {
            instrument_mod_publish(family, fold ? CP_FOLD_MOD_BANK : 0);
            for (uint32_t lane = 0; lane < 6; ++lane) {
                uint32_t expected = families[family < 2 ? 0 : family - 1][lane];
                if (fold && family >= CP_FAMILY_WT && lane >= 3)
                    expected = IPX_ip_mod_fold_bias_1 + lane - 3;
                assert(instrument_mod_param(CANOPY_TYPE, mirrors[lane]) == expected + 1);
            }
            assert(instrument_mod_param(CANOPY_TYPE, 29) == 0);
            assert(instrument_mod_param(CANOPY_TYPE, 30) == 0);
            assert(instrument_mod_param(RELAY_TYPE, 31) == RELAY_CODE);
        }
    }
    for (uint32_t target = 1; target < IM_TARGET_COUNT; ++target) {
        uint32_t code = instrument_mod_code(target);
        assert(code && instrument_mod_target(code) == target);
    }
    assert(instrument_mod_available(CP_FAMILY_WT, IM_WT_FM_DEPTH));
    assert(instrument_mod_available(CP_FAMILY_WT, IM_BIA2));
    assert(!instrument_mod_available(CP_FAMILY_WT, IM_FM_RATIO_A));
    assert(instrument_mod_available(CP_FAMILY_FM, IM_FM_RATIO_A));
    assert(instrument_mod_available(CP_FAMILY_SYNC, IM_TIMBRE_SUSTAIN));
    assert(instrument_mod_available(CP_FAMILY_SYNC, IM_SYNC_SOURCE_PW));
    assert(!instrument_mod_available(0, IM_BIA2));
    /* Both kinds of route can coexist in the picker and differ in the
     * parameter low byte, even when the native carrier is the same. */
    uint16_t position = instrument_mod_raw(0, IM_WT_POS);
    uint16_t bias = instrument_mod_raw(0, IM_BIA2);
    assert(position != bias && (position >> 8) == (bias >> 8));
    assert(instrument_mod_raw_target(0, position) == IM_WT_POS);
    assert(instrument_mod_raw_target(0, bias) == IM_BIA2);
    assert(instrument_mod_raw_target(1, bias) == IM_NONE);
    assert(instrument_mod_raw_target(0, position & 0xff00) == IM_NONE);
    generation = 0;
    assert(instrument_mod_param(CANOPY_TYPE, 31) == UINT32_MAX);
    return 0;
}
