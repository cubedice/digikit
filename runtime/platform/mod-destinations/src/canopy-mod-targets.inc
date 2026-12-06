// The native MOD destinations for CANOPY, in saved ID order. Both targets use
// this file with their own CANOPY_MOD_TARGET macro.
//
// Each row gives the Sound ID, native registry entry and DSP symbol, followed
// by the voice mask and the packed DSP fields. The scalar is the duplicate
// control word plus one, or zero when there is no duplicate. Bias targets use
// the signed path on word 29. Their packed range fields are zero.
#define IM_MASK_PAD 3
#define IM_MASK_WT 4
#define IM_MASK_FM 8
#define IM_MASK_SYNC 16
#define IM_MASK_TIMBRE 24
#define IM_MASK_FOLD 28
#define IM_MASK_ALL 31

//                ID                      Saved  Registry              DSP symbol                          Mask            Word, high, scalar, min, max, Sync flags
CANOPY_MOD_TARGET(IM_COLOR,                  1, color,                 _iv_mod_catalog_color,               IM_MASK_PAD,    18, 0, 3, 0, 127, 0)
CANOPY_MOD_TARGET(IM_DRIFT,                  2, drift,                 _iv_mod_catalog_drift,               IM_MASK_ALL,    19, 0, 4, 0, 127, 0)
CANOPY_MOD_TARGET(IM_MIX,                    3, mix,                   _iv_mod_catalog_mix,                 IM_MASK_ALL,    21, 0, 7, 0, 127, 0)
CANOPY_MOD_TARGET(IM_STRUM,                  4, strum,                 _iv_mod_catalog_strum,               IM_MASK_PAD,    20, 0, 16, 0, 500, 0)
CANOPY_MOD_TARGET(IM_GATE,                   5, gate,                  _iv_mod_catalog_gate,                IM_MASK_PAD,    25, 0, 10, 1, 100, 0)
CANOPY_MOD_TARGET(IM_SWING,                  6, swing,                 _iv_mod_catalog_swing,               IM_MASK_PAD,    26, 0, 13, 0, 75, 0)
CANOPY_MOD_TARGET(IM_FOLD,                   7, fold,                  _iv_mod_catalog_fold,                IM_MASK_FOLD,   28, 0, 0, 0, 127, 0)
CANOPY_MOD_TARGET(IM_BIA1,                   8, fold_bias_1,           _iv_mod_catalog_bias_1,              IM_MASK_FOLD,   29, 0, 0, 0, 0, 0)
CANOPY_MOD_TARGET(IM_BIA2,                   9, fold_bias_2,           _iv_mod_catalog_bias_2,              IM_MASK_FOLD,   29, 0, 0, 0, 0, 0)
CANOPY_MOD_TARGET(IM_BIA3,                  10, fold_bias_3,           _iv_mod_catalog_bias_3,              IM_MASK_FOLD,   29, 0, 0, 0, 0, 0)
CANOPY_MOD_TARGET(IM_WT_POS,                11, position,              _iv_mod_catalog_wt_pos,              IM_MASK_WT,     17, 1, 0, 0, 700, 0)
CANOPY_MOD_TARGET(IM_WT_SCAN_DEPTH,         12, scan_depth,            _iv_mod_catalog_wt_scan_depth,       IM_MASK_WT,     18, 1, 0, 0, 100, 0)
CANOPY_MOD_TARGET(IM_WT_SCAN_RATE,          13, scan_rate,             _iv_mod_catalog_wt_scan_rate,        IM_MASK_WT,     19, 1, 0, 1, 1000, 0)
CANOPY_MOD_TARGET(IM_WT_ENV,                14, timbre_env,            _iv_mod_catalog_wt_env,              IM_MASK_WT,     23, 1, 0, 0, 200, 0)
CANOPY_MOD_TARGET(IM_WT_ATTACK,             15, wt_attack,             _iv_mod_catalog_wt_attack,           IM_MASK_WT,     24, 1, 0, 0, 127, 0)
CANOPY_MOD_TARGET(IM_WT_RELEASE,            16, wt_release,            _iv_mod_catalog_wt_release,          IM_MASK_WT,     25, 1, 0, 0, 127, 0)
CANOPY_MOD_TARGET(IM_WT_VELOCITY,           17, wt_velocity,           _iv_mod_catalog_wt_velocity,         IM_MASK_WT,     26, 1, 0, 0, 200, 0)
CANOPY_MOD_TARGET(IM_WT_FM_DEPTH,           18, wtfm_depth,            _iv_mod_catalog_wt_fm_depth,         IM_MASK_WT,     28, 1, 0, 0, 100, 0)
CANOPY_MOD_TARGET(IM_WT_FM_RATIO,           19, wtfm_ratio,            _iv_mod_catalog_wt_fm_ratio,         IM_MASK_WT,     29, 1, 0, 0, 15, 0)
CANOPY_MOD_TARGET(IM_WT_FM_ENV,             20, wtfm_env,              _iv_mod_catalog_wt_fm_env,           IM_MASK_WT,     30, 1, 0, 0, 200, 0)
CANOPY_MOD_TARGET(IM_FM_DEPTH,              21, fm_depth,              _iv_mod_catalog_fm_depth,            IM_MASK_FM,     18, 0, 3, 0, 127, 0)
CANOPY_MOD_TARGET(IM_FM_BAL,                22, balance,               _iv_mod_catalog_fm_bal,              IM_MASK_FM,     17, 1, 0, 0, 100, 0)
CANOPY_MOD_TARGET(IM_FM_RATIO_A,            23, fm_ratio_a,            _iv_mod_catalog_fm_ratio_a,          IM_MASK_FM,     18, 1, 0, 0, 15, 0)
CANOPY_MOD_TARGET(IM_FM_RATIO_B,            24, fm_ratio_b,            _iv_mod_catalog_fm_ratio_b,          IM_MASK_FM,     19, 1, 0, 0, 15, 0)
CANOPY_MOD_TARGET(IM_FM_FEEDBACK,           25, feedback,              _iv_mod_catalog_fm_feedback,         IM_MASK_FM,     20, 1, 0, 0, 100, 0)
CANOPY_MOD_TARGET(IM_TIMBRE_ENV,            26, fm_env,                _iv_mod_catalog_timbre_env,          IM_MASK_TIMBRE, 25, 1, 0, 0, 200, 2)
CANOPY_MOD_TARGET(IM_TIMBRE_ATTACK,         27, fm_attack,             _iv_mod_catalog_timbre_attack,       IM_MASK_TIMBRE, 21, 1, 0, 0, 127, 2)
CANOPY_MOD_TARGET(IM_TIMBRE_DECAY,          28, fm_decay,              _iv_mod_catalog_timbre_decay,        IM_MASK_TIMBRE, 22, 1, 0, 0, 127, 2)
CANOPY_MOD_TARGET(IM_TIMBRE_SUSTAIN,        29, fm_sustain,            _iv_mod_catalog_timbre_sustain,      IM_MASK_TIMBRE, 23, 1, 0, 0, 100, 2)
CANOPY_MOD_TARGET(IM_TIMBRE_RELEASE,        30, fm_release,            _iv_mod_catalog_timbre_release,      IM_MASK_TIMBRE, 24, 1, 0, 0, 127, 2)
CANOPY_MOD_TARGET(IM_FM_VELOCITY,           31, fm_velocity,           _iv_mod_catalog_fm_velocity,         IM_MASK_FM,     26, 1, 0, 0, 200, 0)
CANOPY_MOD_TARGET(IM_SYNC_AMOUNT,           32, sync_amount,           _iv_mod_catalog_sync_amount,         IM_MASK_SYNC,   18, 0, 3, 0, 127, 0)
CANOPY_MOD_TARGET(IM_SYNC_WINDOW,           33, sync_window,           _iv_mod_catalog_sync_window,         IM_MASK_SYNC,   17, 1, 0, 0, 127, 2)
CANOPY_MOD_TARGET(IM_SYNC_SOURCE_PW,        34, sync_source_pw,        _iv_mod_catalog_sync_source_pw,      IM_MASK_SYNC,   19, 1, 0, 5, 95, 1)
CANOPY_MOD_TARGET(IM_SYNC_CARRIER_PW,       35, sync_carrier_pw,       _iv_mod_catalog_sync_carrier_pw,     IM_MASK_SYNC,   20, 1, 0, 5, 95, 1)
CANOPY_MOD_TARGET(IM_SYNC_CARRIER_TUNE,     36, sync_carrier_tune,     _iv_mod_catalog_sync_carrier_tune,   IM_MASK_SYNC,   26, 1, 0, 0, 1536, 1)
