#include "track-config.h"

#ifdef __m68k__
/* Keep switch jump-table data out of executable sections on ColdFire. */
#pragma GCC optimize("no-jump-tables")
#endif

#include "track-memory.h"

bool tk_get_control(const TkParams *p, enum TkControl id, int *value)
{
    if (id < 0 || id >= TK_CONTROL_COUNT)
        return false;
    const int controls[] = {p->arp,      p->poly,          p->order, p->gate,  p->rate,
                            p->octaves,  p->swing,         p->reset, p->chord, p->voicing,
                            p->strum_ms, p->follow_octave, p->voices};
    *value = controls[id];
    return true;
}

bool tk_set_control(TkParams *p, enum TkControl id, int v)
{
    /* Validate before narrowing, then validate ranges and commit together. */
    if (v < -3 || v > 500 || (id != TK_CTL_OCTAVES && v < 0) ||
        (id != TK_CTL_STRUM && v > UINT8_MAX))
        return false;
    TkParams next = *p;
    uint8_t u = (uint8_t)v;
    switch (id) {
    case TK_CTL_ARP:
        next.arp = u;
        break;
    case TK_CTL_POLY:
        next.poly = u;
        break;
    case TK_CTL_ORDER:
        next.order = u;
        break;
    case TK_CTL_GATE:
        next.gate = u;
        break;
    case TK_CTL_RATE:
        next.rate = u;
        break;
    case TK_CTL_OCTAVES:
        next.octaves = (int8_t)v;
        break;
    case TK_CTL_SWING:
        next.swing = u;
        next.legacy_swing = 0;
        break;
    case TK_CTL_RESET:
        next.reset = u;
        break;
    case TK_CTL_CHORD:
        next.chord = u;
        break;
    case TK_CTL_VOICING:
        next.voicing = u;
        break;
    case TK_CTL_STRUM:
        next.strum_ms = (uint16_t)v;
        break;
    case TK_CTL_FOLLOW_OCTAVE:
        next.follow_octave = u;
        break;
    case TK_CTL_VOICES:
        next.voices = u;
        break;
    default:
        return false;
    }
    if (!tk_valid(&next))
        return false;
    *p = next;
    return true;
}

bool tk_set_lock(TkStepLocks *locks, enum TkControl control, int value)
{
    TkParams params = tk_defaults();
    if (control == TK_CTL_VOICES || !tk_set_control(&params, control, value))
        return false;
    locks->mask |= (uint16_t)(1u << control);
    locks->values[control] = (int16_t)value;
    return true;
}

void tk_clear_lock(TkStepLocks *locks, enum TkControl control)
{
    if (control >= 0 && control < TK_CTL_VOICES)
        locks->mask &= (uint16_t)~(1u << control);
}

bool tk_resolve_step(const TkTrackConfig *config, const TkStepLocks *locks, TkParams *params,
                     TkRecipe *user)
{
    if (!tk_valid(&config->params) || !tk_valid_recipe(&config->user))
        return false;
    TkParams next = config->params;
    const TkRecipe *recipe = &config->user;
    if (locks) {
        if (locks->mask & ~(TK_RECIPE_OVERRIDE | ((1u << TK_CTL_VOICES) - 1u)))
            return false;
        for (enum TkControl id = TK_CTL_ARP; id < TK_CTL_VOICES; ++id)
            if ((locks->mask & (1u << id)) && !tk_set_control(&next, id, locks->values[id]))
                return false;
        if (locks->mask & TK_RECIPE_OVERRIDE) {
            if (!tk_valid_recipe(&locks->user))
                return false;
            recipe = &locks->user;
        }
    }
    *params = next;
    *user = *recipe;
    return true;
}

static bool valid_helpers(uint16_t mask)
{
    uint8_t n = 0;
    while (mask) {
        mask &= (uint16_t)(mask - 1u);
        ++n;
    }
    return n <= 3;
}

bool tk_assign_helpers(TkTrackConfig *config, uint8_t owner, uint16_t request, uint16_t audio,
                       uint16_t empty, uint16_t already_reserved)
{
    if (owner >= TK_TRACKS || (request & (1u << owner)) || !valid_helpers(request))
        return false;
    if (request & ~(audio & empty & (uint16_t)~already_reserved))
        return false;
    config->helpers = request;
    return true;
}

TkTrackConfig tk_track_defaults(void)
{
    return (TkTrackConfig){.params = tk_defaults(), .selector_octave = -1, .selector_channel = -1};
}

/* TKEY, version, recipe count, helper mask, control words, recipe, metadata,
 * BUILD controls from v3, and the memory bank from v4. */
/* Twelve control words. VCES keeps the last one, and OCT rides in its high byte: every
 * record written before OCT has zero there, which is OCT at NOTE. */
enum { CONTROL_WORDS = 12, VOICES_WORD = CONTROL_WORDS - 1, RECIPE_OFFSET = 8 + 2 * CONTROL_WORDS };
_Static_assert((int)TK_CTL_FOLLOW_OCTAVE == VOICES_WORD && (int)TK_CTL_VOICES == CONTROL_WORDS,
               "track record control words");
enum { SELECTOR_OCTAVE = RECIPE_OFFSET + 2 * TK_NOTES, SELECTOR_CHANNEL, CANOPY_MIX, OVERRIDE };
_Static_assert(SELECTOR_OCTAVE == TK_CONFIG_V1_BYTES && OVERRIDE + 1 == TK_CONFIG_V2_BYTES &&
                   TK_CONFIG_V3_BYTES == TK_CONFIG_V2_BYTES + 4,
               "track record layout");

static void put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static unsigned get_u16(const uint8_t *p)
{
    return (unsigned)p[0] << 8 | p[1];
}

static bool valid_memories(const TkTrackConfig *config)
{
    if (config->selected_memory > TK_CHORD_MEMORIES ||
        (config->selected_memory && !config->memory[config->selected_memory - 1u].count))
        return false;
    for (unsigned slot = 0; slot < TK_CHORD_MEMORIES; ++slot)
        if (!tk_valid_memory(&config->memory[slot]))
            return false;
    return true;
}

static void encode_memories(const TkTrackConfig *config, uint8_t *tail)
{
    *tail++ = config->selected_memory;
    for (unsigned slot = 0; slot < TK_CHORD_MEMORIES; ++slot, tail += 1 + TK_BUILD_NOTES) {
        const TkChordMemory *memory = &config->memory[slot];
        tail[0] = memory->count;
        for (unsigned note = 0; note < memory->count; ++note)
            tail[1 + note] = (uint8_t)(memory->intervals[note] + 127);
    }
}

static bool decode_memories(TkTrackConfig *config, const uint8_t *tail)
{
    config->selected_memory = *tail++;
    for (unsigned slot = 0; slot < TK_CHORD_MEMORIES; ++slot, tail += 1 + TK_BUILD_NOTES) {
        TkChordMemory *memory = &config->memory[slot];
        memory->count = tail[0];
        if (memory->count > TK_BUILD_NOTES)
            return false;
        for (unsigned note = 0; note < TK_BUILD_NOTES; ++note) {
            uint8_t interval = tail[1 + note];
            if (note < memory->count) {
                if (interval == UINT8_MAX)
                    return false;
                memory->intervals[note] = (int8_t)(interval - 127);
            } else if (interval) {
                return false;
            }
        }
    }
    return valid_memories(config);
}

static uint8_t record_version(size_t size)
{
    switch (size) {
    case TK_CONFIG_V1_BYTES:
        return 1;
    case TK_CONFIG_V2_BYTES:
        return 2;
    case TK_CONFIG_V3_BYTES:
        return 3;
    case TK_CONFIG_BYTES:
        return 4;
    default:
        return 0;
    }
}

bool tk_config_encode(const TkTrackConfig *config, uint8_t *data, size_t size)
{
    uint8_t version = record_version(size);
    if (!data || version < 2 || (version < 4 && tk_config_has_memories(config)) ||
        !valid_memories(config) || !tk_valid_build(config->build) || !tk_valid(&config->params) ||
        !tk_valid_recipe(&config->user) || !valid_helpers(config->helpers) ||
        config->selector_octave < -1 || config->selector_octave > 10 ||
        config->selector_channel < -1 || config->selector_channel > 15 || config->canopy_mix > 127)
        return false;
    memset(data, 0, size);
    memcpy(data, "TKEY", 4);
    data[4] = version;
    data[5] = config->user.count;
    put_u16(data + 6, config->helpers);
    for (enum TkControl id = TK_CTL_ARP; id < TK_CTL_FOLLOW_OCTAVE; ++id) {
        int value = 0;
        tk_get_control(&config->params, id, &value);
        /* Bias signed controls so the representation is independent of C layout. */
        uint16_t stored = (uint16_t)(id == TK_CTL_OCTAVES ? value + 3 : value);
        if (id == TK_CTL_SWING && config->params.legacy_swing)
            stored |= (uint16_t)config->params.legacy_swing << 8;
        put_u16(data + 8 + 2 * id, stored);
    }
    put_u16(data + 8 + 2 * VOICES_WORD,
            (uint16_t)(config->params.voices | config->params.follow_octave << 8));
    for (uint8_t i = 0; i < config->user.count; ++i) {
        data[RECIPE_OFFSET + 2 * i] = (uint8_t)(config->user.notes[i].interval + 127);
        data[RECIPE_OFFSET + 2 * i + 1] = config->user.notes[i].velocity;
    }
    data[SELECTOR_OCTAVE] = (uint8_t)(config->selector_octave + 1);
    data[SELECTOR_CHANNEL] = (uint8_t)(config->selector_channel + 1);
    data[CANOPY_MIX] = config->canopy_mix;
    data[OVERRIDE] = config->override;
    if (version >= 3) {
        uint8_t *build = data + TK_CONFIG_V2_BYTES;
        build[0] = config->build.type;
        build[1] = config->build.extension;
        build[2] = config->build.key;
        build[3] = (uint8_t)(config->build.inversion + 3);
    }
    if (version == 4)
        encode_memories(config, data + TK_CONFIG_V3_BYTES);
    return true;
}

bool tk_config_decode(TkTrackConfig *config, const uint8_t *data, size_t size)
{
    uint8_t version = record_version(size);
    if (!data || !version || !tk_bytes_equal(data, "TKEY", 4) || data[5] > TK_NOTES ||
        data[4] != version)
        return false;
    TkTrackConfig next = tk_track_defaults();
    next.helpers = (uint16_t)get_u16(data + 6);
    if (version >= 2) {
        if (data[SELECTOR_OCTAVE] > 11 || data[SELECTOR_CHANNEL] > 16 || data[CANOPY_MIX] > 127 ||
            data[OVERRIDE] > 1)
            return false;
        next.selector_octave = (int8_t)(data[SELECTOR_OCTAVE] - 1);
        next.selector_channel = (int8_t)(data[SELECTOR_CHANNEL] - 1);
        next.canopy_mix = data[CANOPY_MIX];
        next.override = data[OVERRIDE];
    }
    if (version >= 3) {
        const uint8_t *build = data + TK_CONFIG_V2_BYTES;
        if (build[3] > TK_BUILD_AUTO_INV + 3)
            return false;
        next.build = (TkBuild){.type = build[0],
                               .extension = build[1],
                               .key = build[2],
                               .inversion = (int8_t)(build[3] - 3)};
        if (!tk_valid_build(next.build))
            return false;
    }
    if ((version == 4 && !decode_memories(&next, data + TK_CONFIG_V3_BYTES)) ||
        !valid_helpers(next.helpers))
        return false;
    unsigned last = get_u16(data + 8 + 2 * VOICES_WORD);
    if (!tk_set_control(&next.params, TK_CTL_VOICES, (int)(last & 255u)) ||
        !tk_set_control(&next.params, TK_CTL_FOLLOW_OCTAVE, (int)(last >> 8)))
        return false;
    for (enum TkControl id = TK_CTL_ARP; id < TK_CTL_FOLLOW_OCTAVE; ++id) {
        int value = (int)get_u16(data + 8 + 2 * id);
        unsigned legacy_swing = version >= 2 && id == TK_CTL_SWING ? (unsigned)value >> 8 : 0;
        if (legacy_swing > 75)
            return false;
        if (legacy_swing)
            value &= 255;
        if (!tk_set_control(&next.params, id, id == TK_CTL_OCTAVES ? value - 3 : value))
            return false;
        if (legacy_swing)
            next.params.legacy_swing = (uint8_t)legacy_swing;
    }
    next.user.count = data[5];
    for (uint8_t i = 0; i < TK_NOTES; ++i) {
        uint8_t interval = data[RECIPE_OFFSET + 2 * i], velocity = data[RECIPE_OFFSET + 2 * i + 1];
        if (i < next.user.count) {
            if (interval == UINT8_MAX || velocity > 127)
                return false;
            next.user.notes[i] = (TkRecipeNote){(int8_t)(interval - 127), velocity};
        } else if (interval || velocity)
            return false;
    }
    *config = next;
    return true;
}

/* A performance row contains thirteen settings bytes followed by a mask
 * for the custom rhythm. Keep edited hits even while playing a preset. */
size_t tk_performance_size(const TkPerformance *p)
{
    size_t n = TK_PERFORMANCE_ROW_BYTES;
    for (unsigned i = 0; i < 16; ++i)
        if (tk_hit_used(p->hit[i]))
            n += 3;
    return n;
}

size_t tk_performance_encode(const TkPerformance *p, uint8_t *data, size_t size)
{
    if (size < TK_PERFORMANCE_ROW_BYTES || !tk_performance_valid(p))
        return 0;
    data[0] = p->style;
    data[1] = p->jitter;
    data[2] = p->velocity;
    data[3] = p->span;
    /* Existing rows (0..9) keep their exact meaning. Never serialize the
     * compiler's bit-field layout, which differs between host and target. */
    data[4] = (uint8_t)(p->pattern | (p->parked_pattern << 4));
    data[5] = p->rotation;
    data[6] = p->zone;
    /* Legacy V7 split values leave the melody track at SELF (zero). */
    data[7] = (uint8_t)(p->split | (p->lead << 2));
    data[8] = p->source;
    data[9] = p->role;
    data[10] = (uint8_t)(p->transpose + 3);
    data[11] = p->gain;
    data[12] = p->legato;
    size_t n = TK_PERFORMANCE_ROW_BYTES;
    uint16_t mask = 0;
    for (unsigned i = 0; i < 16; ++i) {
        TkHit h = p->hit[i];
        if (!tk_hit_used(h))
            continue;
        if (size - n < 3)
            return 0;
        mask |= (uint16_t)(1u << i);
        data[n++] = h.action;
        data[n++] = h.velocity;
        data[n++] = h.chance;
    }
    put_u16(data + 13, mask);
    return n;
}

size_t tk_performance_decode(TkPerformance *p, const uint8_t *data, size_t size)
{
    if (size < TK_PERFORMANCE_ROW_BYTES || data[10] > 6)
        return 0;
    TkPerformance next = {.style = data[0],
                          .jitter = data[1],
                          .velocity = data[2],
                          .span = data[3],
                          .pattern = data[4] & 15u,
                          .parked_pattern = data[4] >> 4,
                          .rotation = data[5],
                          .zone = data[6],
                          .split = data[7] & 3u,
                          .lead = data[7] >> 2,
                          .source = data[8],
                          .role = data[9],
                          .transpose = (int8_t)(data[10] - 3),
                          .gain = data[11],
                          .legato = data[12]};
    size_t n = TK_PERFORMANCE_ROW_BYTES;
    unsigned mask = get_u16(data + 13);
    for (unsigned i = 0; i < 16; ++i) {
        if (!(mask & (1u << i)))
            continue;
        if (size - n < 3)
            return 0;
        next.hit[i] = (TkHit){data[n], data[n + 1], data[n + 2]};
        if (!tk_hit_used(next.hit[i]))
            return 0;
        n += 3;
    }
    if (!tk_performance_valid(&next) || !tk_performance_used(&next))
        return 0;
    *p = next;
    return n;
}
