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
    generation = 0;
    assert(instrument_mod_param(CANOPY_TYPE, 31) == UINT32_MAX);
    return 0;
}
