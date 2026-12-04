#include "src-state.h"
static const uint16_t low[CP_CONTROLS] = {0, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0,
                                          0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0};
static const uint16_t high[CP_CONTROLS] = {
    11, 3,   127, 127,  500, 127, 8, 4,   6,   100, 75,  2,   127, UINT16_MAX, 127, 127,
    4,  700, 100, 1000, 2,   2,   1, 200, 127, 127, 200, 200, 100, 15,         200, 200};
static const uint16_t fm_high[12] = {3, 100, 15, 15, 100, 127, 127, 100, 127, 200, 200, 200};
uint32_t cs_pages(const CsState *s)
{
    (void)s;
    return CS_SHARED_PAGES;
}
static void remember(CsState *s)
{
    uint32_t source = cs_family(s);
    if (source == CP_FAMILY_SYNC) {
        s->sync_amount = (uint8_t)s->value[CP_SYNC_AMOUNT];
        s->sync_shape = (uint8_t)s->value[CP_SYNC_SHAPE];
        s->sync_window = (uint8_t)s->value[CP_SYNC_WINDOW];
        s->sync_env = (int8_t)((int)s->value[CP_SYNC_ENV] - CP_SYNC_ENV_NEUTRAL);
        s->sync_waveform = (CpSyncWaveform){
            .source_shape = (uint8_t)s->value[CP_SYNC_SOURCE_SHAPE],
            .source_pw = (int8_t)((int)s->value[CP_SYNC_SOURCE_PW] - CP_SYNC_PW_NEUTRAL),
            .carrier_pw = (int8_t)((int)s->value[CP_SYNC_CARRIER_PW] - CP_SYNC_PW_NEUTRAL),
            .carrier_tune = (int16_t)((int)s->value[CP_SYNC_CARRIER_TUNE] - CP_SYNC_TUNE_BIAS),
        };
        for (uint32_t id = CP_SYNC_ATTACK; id <= CP_SYNC_RELEASE; ++id)
            s->fm[id - 15] = (uint8_t)s->value[id];
    } else if (source == CP_FAMILY_FM) {
        s->fm[0] = (uint8_t)s->value[CP_COLOR];
        for (uint32_t i = 0; i < 12; ++i)
            s->fm[i + 1] = (uint8_t)s->value[16 + i];
    } else {
        s->legacy_color = (uint8_t)s->value[CP_COLOR];
        for (uint32_t i = 0; i < 12; ++i)
            s->wavetable[i] = s->value[16 + i];
    }
}
static void activate_sync(const CsState *s, uint16_t values[CP_CONTROLS])
{
    values[CP_SYNC_AMOUNT] = s->sync_amount;
    values[CP_SYNC_SHAPE] = s->sync_shape;
    values[CP_SYNC_WINDOW] = s->sync_window;
    values[CP_SYNC_SOURCE_SHAPE] = s->sync_waveform.source_shape;
    values[CP_SYNC_SOURCE_PW] = (uint16_t)(s->sync_waveform.source_pw + CP_SYNC_PW_NEUTRAL);
    values[CP_SYNC_CARRIER_PW] = (uint16_t)(s->sync_waveform.carrier_pw + CP_SYNC_PW_NEUTRAL);
    values[CP_SYNC_CARRIER_TUNE] = (uint16_t)(s->sync_waveform.carrier_tune + CP_SYNC_TUNE_BIAS);
    values[CP_SYNC_ENV] = (uint16_t)(s->sync_env + CP_SYNC_ENV_NEUTRAL);
    for (uint32_t id = CP_SYNC_ATTACK; id <= CP_SYNC_RELEASE; ++id)
        values[id] = s->fm[id - 15];
}
static void activate(CsState *s)
{
    uint32_t source = cs_family(s);
    s->value[CP_COLOR] = source == CP_FAMILY_FM ? s->fm[0] : s->legacy_color;
    for (uint32_t i = 0; i < 12; ++i)
        s->value[16 + i] = source == CP_FAMILY_FM ? s->fm[i + 1] : s->wavetable[i];
    if (source == CP_FAMILY_SYNC)
        activate_sync(s, s->value);
}
void cs_use_wave(CsState *s, uint32_t wave)
{
    uint32_t source = cp_wave_family(wave);
    s->metadata = (s->metadata & ~CS_FAMILY_MASK) | (source << 4);
    activate(s);
    if (source == CP_FAMILY_WT)
        s->value[CP_WT_TABLE] = (uint16_t)(wave - 2);
}
static uint32_t minimum(const CsState *s, uint32_t id)
{
    if (cs_family(s) == CP_FAMILY_SYNC && (id == CP_SYNC_SOURCE_PW || id == CP_SYNC_CARRIER_PW))
        return CP_SYNC_PW_MIN;
    return id == CS_BPM ? 30 : id >= CP_CONTROLS || (cs_family(s) == 3 && id >= 16) ? 0 : low[id];
}
static uint32_t range_max(const CsState *s, uint32_t id)
{
    uint32_t source = cs_family(s);
    /* Use a data lookup so the ColdFire compiler has no inline jump table. */
    static const uint16_t sync_high[] = {CP_SYNC_SHAPE_MAX,
                                         127,
                                         CP_SYNC_SOURCE_MAX,
                                         CP_SYNC_PW_MAX,
                                         CP_SYNC_PW_MAX,
                                         127,
                                         127,
                                         100,
                                         127,
                                         200,
                                         CP_SYNC_TUNE_MAX};
    if (source == CP_FAMILY_SYNC && id >= CP_SYNC_SHAPE && id <= CP_SYNC_CARRIER_TUNE)
        return sync_high[id - CP_SYNC_SHAPE];
    if (source == CP_FAMILY_FM && id >= 16 && id < 28)
        return fm_high[id - 16];
    if (cs_is_fold_bias(id))
        return 2 * CP_FOLD_BIAS_MAX;
    if (id == CS_FOLD_MOD)
        return 1;
    return id < CP_CONTROLS ? high[id] : 0;
}
static void list_reset(CsState *s)
{
    for (uint32_t i = 0; i < 8; ++i) {
        ((volatile int8_t *)s->list_delta)[i] = 0;
        ((volatile uint8_t *)s->list_id)[i] = CS_NONE;
    }
}
static int is_list(const CsState *s, uint32_t control)
{
    if (control == CS_WAVE || control == CS_FOLD_MOD)
        return 1;
    if (cs_family(s) == CP_FAMILY_SYNC)
        return control == CP_SYNC_SHAPE || control == CP_SYNC_SOURCE_SHAPE;
    if (control == CP_WTFM_RATIO)
        return 1;
    if (cs_family(s) == 3 && control >= 16 && control < 28)
        return control == CP_FM_ALG || control == CP_FM_RTA || control == CP_FM_RTB;
    return control == CP_WT_SHAPE || control == CP_WT_RESET || control == CP_WT_CLOCK ||
           (control == CP_WT_RATE && s->value[CP_WT_CLOCK]);
}
static int32_t list_steps(CsState *s, uint32_t encoder, uint32_t control, int32_t movement)
{
    int32_t prior = s->list_delta[encoder];
    if (s->list_id[encoder] != control || (movement > 0 && prior < 0) ||
        (movement < 0 && prior > 0))
        prior = 0;
    /* Divide before adding the remainder so INT_MIN/MAX remain safe. Event
     * timestamps and coarse/fine flags do not accelerate a discrete list. */
    int32_t steps = movement / CS_LIST_TICKS;
    prior += movement % CS_LIST_TICKS;
    steps += prior / CS_LIST_TICKS;
    s->list_delta[encoder] = (int8_t)(prior % CS_LIST_TICKS);
    s->list_id[encoder] = (uint8_t)control;
    return steps;
}
void cs_init(CsState *s)
{
    for (uint32_t i = 0; i < sizeof(*s); ++i)
        ((volatile uint8_t *)s)[i] = 0;
    cp_wavetable_defaults(s->value);
    s->token = 1;
    s->revision = 1;
    s->focus_id = CS_NONE;
    s->clock = CP_ARP_CLOCK;
    s->metadata = (CP_ARP_BPM_RESERVED << 8) | (CP_ARP_CLOCK << 2);
    s->native_tune = 0x4000;
    s->value[CP_COLOR] = 64;
    s->value[CP_RATE] = 4;
    s->value[CP_OCTAVES] = 3;
    s->value[CP_GATE] = 50;
    s->value[CP_ATTACK] = 5;
    s->value[CP_RELEASE] = 15;
    uint16_t fm[13];
    cp_fm_defaults(fm);
    for (uint32_t i = 0; i < 13; ++i)
        s->fm[i] = (uint8_t)fm[i];
    /* the track keyboard plays every CANOPY track: its pages (VOICE, FM ENV, DETAIL) are the only layout */
    s->layout = CS_SHARED_KEYBOARD;
    remember(s);
    list_reset(s);
}
uint32_t cs_context(CsState *s, uint32_t track, uint32_t generation, int visible, uint32_t page,
                    uint32_t mode, uint32_t clock, int learned, int modal)
{
    /* Legacy callers/presets may still supply the removed selector. ARP has
     * one clock domain now; its tempo comes from the pattern. */
    clock = CP_ARP_CLOCK;
    if (track >= 16 || page >= cs_pages(s) || mode > KB_ROOT) {
        visible = 0;
        track = 0;
        page = 0;
    }
    if (s->track != track || s->generation != generation || s->visible != !!visible ||
        s->page[track] != page || s->mode != mode || s->clock != clock || s->learned != !!learned ||
        s->modal != !!modal) {
        /* Exhaustion fails closed instead of reusing a live event token. */
        if (s->token == UINT32_MAX) {
            s->visible = 0;
            s->focus = 0;
            return 0;
        }
        ++s->token;
        s->focus = 0;
        s->focus_id = CS_NONE;
        list_reset(s);
    }
    if (s->generation != generation) {
        s->pending = UINT32_MAX;
        s->native_tune_pending = 1;
    }
    s->track = track;
    s->generation = generation;
    s->visible = (uint8_t)!!visible;
    s->page[track] = (uint8_t)page;
    s->mode = (uint8_t)mode;
    s->clock = (uint8_t)clock;
    s->learned = (uint8_t)!!learned;
    s->modal = (uint8_t)!!modal;
    return s->visible && generation ? s->token : 0;
}
void cs_sync(CsState *s, const uint16_t values[CP_CONTROLS])
{
    if (!cp_fold_bias_valid(values[CP_FOLD_BIAS]))
        return;
    uint32_t changed = 0;
    for (uint32_t i = 0; i < CP_CONTROLS; ++i) {
        if (values[i] < minimum(s, i) || values[i] > range_max(s, i))
            return;
        if (values[i] != s->value[i])
            changed |= 1u << i;
    }
    if (cs_family(s) < CP_FAMILY_FM && values[CP_WT_CLOCK] && values[CP_WT_RATE] > 7)
        return;
    if (!changed || s->revision == UINT32_MAX)
        return;
    list_reset(s);
    for (uint32_t i = 0; i < CP_CONTROLS; ++i)
        s->value[i] = values[i];
    remember(s);
    ++s->revision;
    s->pending |= changed;
}
uint32_t cs_mapped_control(const CsState *s, uint32_t encoder)
{
    if (encoder >= 8)
        return CS_NONE;
    uint32_t page = s->page[s->track], source = cs_family(s);
    static const uint8_t voice[4][8] = {
        {CS_WAVE, CP_COLOR, CS_NONE, CS_NONE, CS_NONE, CS_NONE, CS_NONE, CP_DRIFT},
        {CS_WAVE, CP_WT_POS, CP_WT_DEPTH, CP_WT_RATE, CP_WT_SHAPE, CP_WT_CLOCK, CP_WT_RESET,
         CP_DRIFT},
        {CS_WAVE, CP_FM_ALG, CP_FM_BAL, CP_FM_RTA, CP_FM_RTB, CP_FM_FB, CS_NONE, CP_DRIFT},
        {CS_WAVE, CP_SYNC_AMOUNT, CP_SYNC_SHAPE, CP_SYNC_SOURCE_SHAPE, CP_SYNC_CARRIER_PW,
         CP_SYNC_SOURCE_PW, CP_SYNC_CARRIER_TUNE, CP_DRIFT}};
    static const uint8_t envelopes[3][8] = {
        {CP_WT_ATTACK, CP_WT_RELEASE, CS_NONE, CP_WT_ENV, CP_WTFM_DEPTH, CP_WTFM_RATIO,
         CP_WT_VELOCITY, CP_WTFM_ENV},
        {CP_FM_ATTACK, CP_FM_DECAY, CP_FM_SUSTAIN, CP_FM_RELEASE, CP_COLOR, CP_FM_ENV,
         CP_FM_VELOCITY, CS_NONE},
        {CP_SYNC_ATTACK, CP_SYNC_DECAY, CP_SYNC_SUSTAIN, CP_SYNC_RELEASE, CP_SYNC_ENV,
         CP_SYNC_WINDOW, CS_NONE, CS_NONE}};
    static const uint8_t detail[8] = {CS_TUNE,       CP_FOLD,     CS_FOLD_BIAS1, CS_FOLD_BIAS2,
                                      CS_FOLD_BIAS3, CS_FOLD_MOD, CP_ARP_MIX,    CS_LEVEL};
    uint32_t bank = source >= CP_FAMILY_WT && source <= CP_FAMILY_SYNC ? source - 1 : 0;
    if (page == CS_VOICE)
        return voice[bank][encoder];
    if (page == CS_DETAIL)
        return !bank && encoder >= 1 && encoder <= 5 ? CS_NONE : detail[encoder];
    return page == CS_FM_ENV && bank ? envelopes[bank - 1][encoder] : CS_NONE;
}
uint32_t cs_choice_value(const CsState *s, uint32_t control)
{
    if (control == CS_CLOCK)
        return CP_ARP_CLOCK;
    if (control == CS_BPM)
        return CP_ARP_BPM_RESERVED;
    if (control == CS_WAVE) {
        uint32_t f = cs_family(s);
        return f == CP_FAMILY_SYNC ? CP_WAVE_SYNC
               : f == CP_FAMILY_FM ? CP_WAVE_FM
               : f == CP_FAMILY_WT ? 2u + s->value[CP_WT_TABLE]
                                   : f;
    }
    if (cs_is_fold_bias(control))
        return (uint32_t)(cp_fold_bias(s->value[CP_FOLD_BIAS], control - CS_FOLD_BIAS1) +
                          CP_FOLD_BIAS_MAX);
    if (control == CS_FOLD_MOD)
        return !!(s->value[CP_FOLD_BIAS] & CP_FOLD_MOD);
    return control < CP_CONTROLS ? s->value[control] : 0;
}
uint32_t cs_choice_max(const CsState *s, uint32_t control)
{
    if (control == CS_CLOCK)
        return 2;
    if (control == CS_BPM)
        return 300;
    if (control == CS_WAVE)
        return CP_WAVE_SYNC;
    if (cs_family(s) < CP_FAMILY_FM && control == CP_WT_RATE && s->value[CP_WT_CLOCK])
        return 7;
    return range_max(s, control);
}
void cs_metadata(CsState *s, uint32_t metadata)
{
    if (s->metadata == metadata || s->revision == UINT32_MAX)
        return;
    if ((s->metadata ^ metadata) & CS_FAMILY_MASK) {
        s->focus = 0;
        list_reset(s);
        if (s->token == UINT32_MAX) {
            s->visible = 0;
            return;
        }
        ++s->token;
    }
    int changed_family = (s->metadata ^ metadata) & CS_FAMILY_MASK;
    s->metadata = metadata;
    s->layout = (uint8_t)((s->layout & CS_SHARED_KEYBOARD) | cs_family(s));
    if (changed_family)
        activate(s);
    ++s->revision;
    s->pending = UINT32_MAX;
}
/* A new configuration revision with unchanged values: resends the bank (the
 * instance became the DSP status focus). Pending markers are unaffected. */
void cs_touch(CsState *s)
{
    if (s->revision != UINT32_MAX)
        ++s->revision;
}
void cs_import(CsState *s, const CpPreset *p)
{
    /* Choose the incoming family before range-checking its active bank. Never
     * reinterpret queued WT values as FM ratios/envelopes during a preset load. */
    s->legacy_color = p->control[CP_COLOR];
    s->sync_amount = p->sync_amount;
    s->sync_shape = p->sync_shape;
    s->sync_window = p->sync_window;
    s->sync_env = p->sync_env;
    s->sync_waveform = p->sync_waveform;
    for (uint32_t i = 0; i < 12; ++i)
        s->wavetable[i] = p->control[16 + i];
    for (uint32_t i = 0; i < 13; ++i)
        s->fm[i] = (uint8_t)p->fm[i];
    cs_metadata(s, p->mode | (CP_ARP_CLOCK << 2) | ((uint32_t)p->family << 4) |
                       (CP_ARP_BPM_RESERVED << 8));
    uint16_t active[CP_CONTROLS];
    for (uint32_t i = 0; i < CP_CONTROLS; ++i)
        active[i] = p->control[i];
    if (p->family == 3) {
        active[CP_COLOR] = p->fm[0];
        for (uint32_t i = 0; i < 12; ++i)
            active[16 + i] = p->fm[i + 1];
    } else if (p->family == CP_FAMILY_SYNC)
        activate_sync(s, active);
    cs_sync(s, active);
}
void cs_native_tune(CsState *s, uint32_t raw)
{
    if (raw < 0x400 || raw > 0x7c00 || raw == s->native_tune || s->revision == UINT32_MAX)
        return;
    s->native_tune = raw;
    ++s->revision;
    s->native_tune_pending = 1;
}
/* The checks and bounded stepping shared by bank and trig-lock edits, from
 * `current`. CS_EDIT leaves the movement in *detents; nothing else returns
 * CS_EDIT. Only focus and list remainders change. */
static int move(CsState *s, uint32_t token, uint32_t encoder, int32_t *detents, uint32_t now,
                uint32_t *id, const uint32_t *current_override)
{
    if (!token || token != s->token || !s->generation || !s->visible || encoder >= 8 || !*detents)
        return CS_STALE;
    uint32_t control = cs_mapped_control(s, encoder);
    *id = control;
    if (s->modal || control == CS_NONE)
        return CS_READONLY;
    s->focus = 1;
    s->focus_id = (uint8_t)control;
    s->focus_at = now;
    if (control == CS_TUNE || control == CS_LEVEL)
        return CS_NATIVE;
    if ((control >= 16 && control < CP_CONTROLS && cs_family(s) < 2) || control == CP_SOURCE)
        return CS_READONLY;
    /* Clamp before addition; even a malformed INT_MIN event cannot overflow. */
    uint32_t maximum = cs_choice_max(s, control),
             current = current_override ? *current_override : cs_choice_value(s, control);
    int32_t d = *detents;
    if (cs_family(s) == CP_FAMILY_SYNC && control == CP_SYNC_SHAPE && current_override)
        maximum = 1; /* Original packed shape ordinals. */
    if (is_list(s, control)) {
        /* Turning further into an endpoint must not bank motion that makes the
         * next reversal feel delayed or causes a later external edit to jump. */
        if ((d > 0 && current >= maximum) || (d < 0 && current <= minimum(s, control))) {
            s->list_delta[encoder] = 0;
            return CS_READONLY;
        }
        d = list_steps(s, encoder, control, d);
        if (!d)
            return CS_READONLY;
    } else {
        s->list_delta[encoder] = 0;
        s->list_id[encoder] = CS_NONE;
        if (cs_family(s) == CP_FAMILY_SYNC && control == CP_SYNC_CARRIER_TUNE) {
            /* One detent is a quarter semitone. Clamp before multiplying. */
            const int32_t span = CP_SYNC_TUNE_MAX / 16;
            d = d > span ? CP_SYNC_TUNE_MAX : d < -span ? -CP_SYNC_TUNE_MAX : d * 16;
        }
    }
    int32_t room = (int32_t)maximum - (int32_t)current;
    if (d > room)
        d = room;
    room = (int32_t)minimum(s, control) - (int32_t)current;
    if (d < room)
        d = room;
    if (!d || s->revision == UINT32_MAX)
        return CS_READONLY;
    *detents = d;
    return CS_EDIT;
}
int cs_lock_step(CsState *s, uint32_t token, uint32_t encoder, int32_t detents, uint32_t now,
                 uint32_t current, uint32_t *id, uint32_t *next)
{
    uint32_t control = CS_NONE;
    int result = move(s, token, encoder, &detents, now, &control, &current);
    if (id)
        *id = control;
    if (result != CS_EDIT)
        return result;
    *next = (uint32_t)((int32_t)current + detents);
    uint32_t maximum =
        cs_family(s) == CP_FAMILY_SYNC && control == CP_SYNC_SHAPE ? 1 : cs_choice_max(s, control);
    if (is_list(s, control) && (*next == maximum || *next == minimum(s, control)))
        s->list_delta[encoder] = 0;
    return CS_EDIT;
}
int cs_edit(CsState *s, uint32_t token, uint32_t encoder, int32_t detents, uint32_t now,
            uint32_t *id)
{
    uint32_t control = CS_NONE;
    int result = move(s, token, encoder, &detents, now, &control, 0);
    if (id && result != CS_STALE)
        *id = control;
    if (result != CS_EDIT)
        return result;
    uint32_t maximum = cs_choice_max(s, control), current = cs_choice_value(s, control);
    int discrete = is_list(s, control);
    uint32_t next = (uint32_t)((int32_t)current + detents), metadata = s->metadata;
    if (control == CS_WAVE)
        metadata = (metadata & ~CS_FAMILY_MASK) | (cp_wave_family(next) << 4);
    int context_changed = !!((metadata ^ s->metadata) & CS_FAMILY_MASK);
    if (context_changed && s->token == UINT32_MAX) {
        s->visible = 0;
        return CS_READONLY;
    }
    uint32_t changed = control;
    if (cs_is_fold_bias(control)) {
        s->value[CP_FOLD_BIAS] = cp_fold_bias_set(s->value[CP_FOLD_BIAS], control - CS_FOLD_BIAS1,
                                                  (int)next - CP_FOLD_BIAS_MAX);
        changed = CP_FOLD_BIAS;
    } else if (control == CS_FOLD_MOD) {
        s->value[CP_FOLD_BIAS] =
            (uint16_t)((s->value[CP_FOLD_BIAS] & ~CP_FOLD_MOD) | (next ? CP_FOLD_MOD : 0));
        changed = CP_FOLD_BIAS;
    } else if (control < CP_CONTROLS) {
        s->value[control] = (uint16_t)next;
        if (cs_family(s) == 2 && control == CP_WT_CLOCK) {
            s->value[CP_WT_RATE] = (uint16_t)(next ? 3 : 10);
            s->pending |= 1u << CP_WT_RATE;
            list_reset(s);
        }
    }
    s->metadata = metadata;
    s->layout = (uint8_t)((s->layout & CS_SHARED_KEYBOARD) | cs_family(s));
    if (control == CS_WAVE)
        cs_use_wave(s, next);
    remember(s);
    if (context_changed) {
        ++s->token;
        list_reset(s);
        s->pending = UINT32_MAX;
    }
    if (discrete && (next == maximum || next == minimum(s, control)))
        s->list_delta[encoder] = 0;
    ++s->revision;
    s->pending |= changed >= CP_CONTROLS ? UINT32_MAX : 1u << changed;
    return CS_EDIT;
}
int cs_focused(const CsState *s, uint32_t now)
{
    return s->visible && !s->modal && s->focus && now - s->focus_at < CS_FOCUS_MS;
}
void cs_applied(CsState *s, uint32_t generation, uint32_t revision, const uint32_t values[32],
                uint32_t tune)
{
    if (generation != s->generation || revision != s->revision)
        return;
    /* The status assembler keeps the exact wire snapshot for retransmission
     * checks. Compare the tagged Sync value here, without changing it. */
    for (uint32_t i = 0; i < CP_CONTROLS; ++i) {
        uint32_t applied = values[i];
        if (i == CP_SYNC_SHAPE && cs_family(s) == CP_FAMILY_SYNC && (applied & CP_SYNC_WIRE))
            applied &= ~(CP_SYNC_WIRE | CP_SYNC_WAVEFORM_WIRE);
        if (applied == s->value[i])
            s->pending &= ~(1u << i);
    }
    if (tune == s->native_tune)
        s->native_tune_pending = 0;
}
