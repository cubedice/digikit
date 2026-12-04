#if defined(__m68k__) && defined(__GNUC__)
/* No implicit memcpy/memset calls: this object links without libc. */
#pragma GCC optimize("no-tree-loop-distribute-patterns")
#endif
#include "sound-record.h"
#include "sound-compact.h"
/* Field widths cover every value cp_valid accepts: both source banks, the
 * remembered FM bank, the family, keyboard mode and the effective shape. */
static const uint8_t control_bits[CP_CONTROLS] = {4, 2,  7, 7,  9, 7, 4, 3, 3, 7, 7, 2, 0, 0, 7, 7,
                                                  3, 10, 7, 10, 2, 2, 1, 8, 7, 7, 8, 8, 7, 4, 8, 8};
static const uint8_t fm_bits[13] = {7, 2, 7, 4, 4, 7, 7, 7, 7, 7, 8, 8, 8};
enum {
    DATA_AT = 1,
    CRC_AT = 38,
    DATA_BITS = (CRC_AT - DATA_AT) * 8,
    FOLD_TAIL_BITS = 6,
    WAVEFORM_BITS = 32 - FOLD_TAIL_BITS,
    PW_CHOICES = CP_SYNC_PW_MAX - CP_SYNC_PW_MIN + 1,
    TUNE_CHOICES = CP_SYNC_TUNE_MAX + 1
};
_Static_assert(4u * PW_CHOICES * PW_CHOICES * TUNE_CHOICES <= (1u << WAVEFORM_BITS),
               "Sound waveform encoding overlaps fold");

static int uses_tail(uint8_t format)
{
    return format == SR_SYNC_WAVEFORMS_FORMAT || format == SR_FOLD_FORMAT ||
           format == SR_FOLD_BIAS_FORMAT || format == SR_MOD_FORMAT;
}
static uint16_t crc_bytes(uint16_t crc, const uint8_t *p, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i) {
        crc ^= (uint16_t)p[i] << 8;
        for (uint32_t j = 0; j < 8; ++j)
            crc = (uint16_t)((crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0));
    }
    return crc;
}
static uint32_t payload_end(uint8_t format)
{
    return uses_tail(format) ? SR_TAIL_BYTES + sr_carrier_count(format) : SR_LEGACY_BYTES;
}
static uint16_t crc(const uint8_t *p)
{
    uint16_t sum = crc_bytes(0xffff, p, CRC_AT);
    return crc_bytes(sum, p + SR_LEGACY_BYTES, payload_end(p[0]) - SR_LEGACY_BYTES);
}

static void write_tail(uint8_t *b, uint32_t packed)
{
    for (uint32_t i = 0; i < SR_TAIL_BYTES - SR_LEGACY_BYTES; ++i)
        b[SR_LEGACY_BYTES + i] = (uint8_t)(packed >> (24 - 8 * i));
}
static uint32_t read_tail(const uint8_t *b)
{
    uint32_t packed = 0;
    for (uint32_t i = SR_LEGACY_BYTES; i < SR_TAIL_BYTES; ++i)
        packed = (packed << 8) | b[i];
    return packed;
}

static void write_waveforms(uint8_t *b, const CpPreset *p)
{
    const CpSyncWaveform *w = &p->sync_waveform;
    uint32_t packed = (uint32_t)p->sync_shape >> 1;
    packed |= (uint32_t)w->source_shape << 1;
    packed |= (uint32_t)(CP_SYNC_PW_NEUTRAL + w->source_pw) << 2;
    packed |= (uint32_t)(CP_SYNC_PW_NEUTRAL + w->carrier_pw) << 9;
    packed |= (uint32_t)(CP_SYNC_TUNE_BIAS + w->carrier_tune) << 16;
    write_tail(b, packed);
}
static int read_waveforms(CpPreset *p, const uint8_t *b)
{
    uint32_t packed = read_tail(b);
    uint32_t tune = packed >> 16;
    if (tune > CP_SYNC_TUNE_MAX)
        return 0;
    p->sync_shape |= (uint8_t)((packed & 1u) << 1);
    p->sync_waveform.source_shape = (uint8_t)((packed >> 1) & 1u);
    p->sync_waveform.source_pw = (int8_t)((int32_t)((packed >> 2) & 127u) - CP_SYNC_PW_NEUTRAL);
    p->sync_waveform.carrier_pw = (int8_t)((int32_t)((packed >> 9) & 127u) - CP_SYNC_PW_NEUTRAL);
    p->sync_waveform.carrier_tune = (int16_t)((int32_t)tune - CP_SYNC_TUNE_BIAS);
    return 1;
}

/* One remaining compact bit and six tail bits carry fold. The four Sync
 * waveform controls use mixed-radix encoding in the remaining tail bits. */
static void write_fold(uint8_t *b, uint32_t *at, const CpPreset *p)
{
    const CpSyncWaveform *w = &p->sync_waveform;
    uint32_t packed = ((uint32_t)p->sync_shape & 2u) | w->source_shape;
    packed = packed * PW_CHOICES + (CP_SYNC_PW_NEUTRAL + w->source_pw - CP_SYNC_PW_MIN);
    packed = packed * PW_CHOICES + (CP_SYNC_PW_NEUTRAL + w->carrier_pw - CP_SYNC_PW_MIN);
    packed = packed * TUNE_CHOICES + (CP_SYNC_TUNE_BIAS + w->carrier_tune);
    uint32_t fold = p->control[CP_FOLD];
    canopy_put_bits(b + DATA_AT, at, fold >> FOLD_TAIL_BITS, 1);
    write_tail(b, packed | ((fold & ((1u << FOLD_TAIL_BITS) - 1)) << WAVEFORM_BITS));
}
static int read_fold(CpPreset *p, const uint8_t *b, uint32_t *at)
{
    uint32_t tail = read_tail(b);
    p->control[CP_FOLD] = (uint16_t)((tail >> WAVEFORM_BITS) |
                                     (canopy_get_bits(b + DATA_AT, at, 1) << FOLD_TAIL_BITS));
    uint32_t packed = tail & ((1u << WAVEFORM_BITS) - 1);
    p->sync_waveform.carrier_tune = (int16_t)((int32_t)(packed % TUNE_CHOICES) - CP_SYNC_TUNE_BIAS);
    packed /= TUNE_CHOICES;
    p->sync_waveform.carrier_pw =
        (int8_t)((int32_t)(packed % PW_CHOICES) + CP_SYNC_PW_MIN - CP_SYNC_PW_NEUTRAL);
    packed /= PW_CHOICES;
    p->sync_waveform.source_pw =
        (int8_t)((int32_t)(packed % PW_CHOICES) + CP_SYNC_PW_MIN - CP_SYNC_PW_NEUTRAL);
    packed /= PW_CHOICES;
    p->sync_shape |= (uint8_t)(packed & 2u);
    p->sync_waveform.source_shape = (uint8_t)(packed & 1u);
    return packed < 4;
}

int sr_encode(const CpPreset *p, uint8_t out[SR_BYTES])
{
    if (!p || !out || !cp_valid(p) || p->clock != CP_ARP_CLOCK || p->bpm != CP_ARP_BPM_RESERVED)
        return -1;
    uint8_t b[SR_BYTES];
    for (uint32_t i = 0; i < SR_BYTES; ++i)
        b[i] = 0;
    uint32_t at = 0;
    uint16_t bias = p->control[CP_FOLD_BIAS];
    if (p->mod_targets || bias || p->control[CP_FOLD] || cp_has_sync_controls(p)) {
        int waveforms = cp_has_sync_waveforms(p);
        b[0] = p->mod_targets        ? SR_MOD_FORMAT
               : bias                ? SR_FOLD_BIAS_FORMAT
               : p->control[CP_FOLD] ? SR_FOLD_FORMAT
               : waveforms           ? SR_SYNC_WAVEFORMS_FORMAT
                                     : SR_SYNC_CONTROLS_FORMAT;
        canopy_write_compact(b + DATA_AT, &at, p);
        if (p->mod_targets || bias || p->control[CP_FOLD]) {
            write_fold(b, &at, p);
            b[SR_TAIL_BYTES] = (uint8_t)(bias >> 8);
            b[SR_TAIL_BYTES + 1] = (uint8_t)bias;
            b[SR_FOLD_BIAS_BYTES] = (uint8_t)(p->mod_targets >> 16);
            b[SR_FOLD_BIAS_BYTES + 1] = (uint8_t)(p->mod_targets >> 8);
            b[SR_FOLD_BIAS_BYTES + 2] = (uint8_t)p->mod_targets;
        } else if (waveforms) {
            write_waveforms(b, p);
        }
    } else {
        int sync = p->family == CP_FAMILY_SYNC || p->sync_amount;
        b[0] = sync ? SR_SYNC_FORMAT : SR_FORMAT;
        for (uint32_t i = 0; i < CP_CONTROLS; ++i)
            canopy_put_bits(b + DATA_AT, &at, p->control[i], control_bits[i]);
        for (uint32_t i = 0; i < 13; ++i)
            canopy_put_bits(b + DATA_AT, &at, p->fm[i], fm_bits[i]);
        canopy_put_bits(b + DATA_AT, &at, p->family, sync ? 3 : 2);
        canopy_put_bits(b + DATA_AT, &at, p->mode, 1);
        canopy_put_bits(b + DATA_AT, &at, p->shape.count, 3);
        /* Root is always zero. Format 2 uses that space for hard sync. */
        for (uint32_t i = sync ? 1 : 0; i < 4; ++i)
            canopy_put_bits(b + DATA_AT, &at, p->shape.intervals[i], 7);
        if (sync)
            canopy_put_bits(b + DATA_AT, &at, p->sync_amount, 7);
    }
    if (at > DATA_BITS)
        return -1;
    uint16_t sum = crc(b);
    b[CRC_AT] = (uint8_t)(sum >> 8);
    b[CRC_AT + 1] = (uint8_t)sum;
    for (uint32_t i = 0; i < SR_BYTES; ++i)
        out[i] = b[i];
    return 0;
}
int sr_decode(CpPreset *out, const uint8_t in[SR_BYTES])
{
    if (!out || !in ||
        (in[0] != SR_FORMAT && in[0] != SR_SYNC_FORMAT && in[0] != SR_SYNC_CONTROLS_FORMAT &&
         !uses_tail(in[0])))
        return -1;
    for (uint32_t i = payload_end(in[0]); i < SR_BYTES; ++i)
        if (in[i])
            return -1;
    uint16_t sum = crc(in);
    if (in[CRC_AT] != (uint8_t)(sum >> 8) || in[CRC_AT + 1] != (uint8_t)sum)
        return -1;
    CpPreset p;
    for (uint32_t i = 0; i < sizeof(p); ++i)
        ((volatile uint8_t *)&p)[i] = 0;
    uint32_t at = 0;
    if (in[0] == SR_SYNC_CONTROLS_FORMAT || uses_tail(in[0])) {
        if (!canopy_read_compact(&p, in + DATA_AT, &at) ||
            (in[0] == SR_SYNC_WAVEFORMS_FORMAT && !read_waveforms(&p, in)))
            return -1;
        if (in[0] == SR_FOLD_FORMAT || sr_carrier_count(in[0])) {
            if (!read_fold(&p, in, &at))
                return -1;
            if (in[0] == SR_FOLD_FORMAT && !p.control[CP_FOLD])
                return -1;
            if (sr_carrier_count(in[0]))
                p.control[CP_FOLD_BIAS] =
                    (uint16_t)(in[SR_TAIL_BYTES] << 8 | in[SR_TAIL_BYTES + 1]);
            if (in[0] == SR_FOLD_BIAS_FORMAT && !p.control[CP_FOLD_BIAS])
                return -1;
            if (in[0] == SR_MOD_FORMAT) {
                p.mod_targets = (uint32_t)in[SR_FOLD_BIAS_BYTES] << 16 |
                                (uint32_t)in[SR_FOLD_BIAS_BYTES + 1] << 8 |
                                in[SR_FOLD_BIAS_BYTES + 2];
                if (!p.mod_targets)
                    return -1;
            }
        }
    } else {
        for (uint32_t i = 0; i < CP_CONTROLS; ++i)
            p.control[i] = (uint16_t)canopy_get_bits(in + DATA_AT, &at, control_bits[i]);
        for (uint32_t i = 0; i < 13; ++i)
            p.fm[i] = (uint16_t)canopy_get_bits(in + DATA_AT, &at, fm_bits[i]);
        int sync = in[0] == SR_SYNC_FORMAT;
        p.family = (uint8_t)canopy_get_bits(in + DATA_AT, &at, sync ? 3 : 2);
        p.mode = (uint8_t)canopy_get_bits(in + DATA_AT, &at, 1);
        p.shape.count = (uint8_t)canopy_get_bits(in + DATA_AT, &at, 3);
        for (uint32_t i = sync ? 1 : 0; i < 4; ++i)
            p.shape.intervals[i] = (uint8_t)canopy_get_bits(in + DATA_AT, &at, 7);
        if (sync)
            p.sync_amount = (uint8_t)canopy_get_bits(in + DATA_AT, &at, 7);
    }
    while (at < DATA_BITS)
        if (canopy_get_bits(in + DATA_AT, &at, 1))
            return -1;
    p.clock = CP_ARP_CLOCK;
    p.bpm = CP_ARP_BPM_RESERVED;
    if (!cp_valid(&p))
        return -1;
    for (uint32_t i = 0; i < sizeof(p); ++i)
        ((volatile uint8_t *)out)[i] = ((const volatile uint8_t *)&p)[i];
    return 0;
}
int sr_present(const uint8_t in[SR_BYTES])
{
    return in && (((in[0] & 0xf0) == 0xc0 && in[0] != 0xc0) ||
                  (in[0] == 0xd1 && in[1] == 'R' && in[2] == 'L' && in[3] == 'Y'));
}
uint32_t sr_offset(uint32_t i)
{
    uint32_t position;
    if (i < 7)
        position = 4 * (i + 1);
    else if (i < SR_LEGACY_SLOTS)
        position = 77 + (i - 7);
    else
        position = i == SR_LEGACY_SLOTS ? 0 : 90;
    return 0x1c + 2 * position;
}
void sr_gather(const uint8_t *record, uint8_t out[SR_BYTES])
{
    int tail = uses_tail(record[sr_offset(0)]);
    for (uint32_t i = 0; i < SR_SLOTS; ++i) {
        uint32_t at = sr_offset(i);
        int used = i < SR_LEGACY_SLOTS || tail;
        out[2 * i] = used ? record[at] : 0;
        out[2 * i + 1] = used ? record[at + 1] : 0;
    }
    for (uint32_t i = SR_TAIL_BYTES; i < SR_BYTES; ++i)
        out[i] = 0;
    uint32_t carriers = sr_carrier_count(out[0]);
    for (uint32_t i = 0; i < carriers; ++i) {
        uint32_t at = 0x1c + 2 * (8 + sr_carrier_mirror(i));
        if (record[at] != 0x40) {
            out[0] = 0;
            return;
        }
        out[SR_TAIL_BYTES + i] = record[at + 1];
    }
}
void sr_scatter(uint8_t *record, const uint8_t in[SR_BYTES])
{
    uint32_t slots = uses_tail(in[0]) ? SR_SLOTS : SR_LEGACY_SLOTS;
    for (uint32_t i = 0; i < slots; ++i) {
        uint32_t at = sr_offset(i);
        record[at] = in[2 * i];
        record[at + 1] = in[2 * i + 1];
    }
    uint32_t carriers = sr_carrier_count(in[0]);
    for (uint32_t i = 0; i < carriers; ++i) {
        uint32_t at = 0x1c + 2 * (8 + sr_carrier_mirror(i));
        record[at] = 0x40;
        record[at + 1] = in[SR_TAIL_BYTES + i];
    }
}
