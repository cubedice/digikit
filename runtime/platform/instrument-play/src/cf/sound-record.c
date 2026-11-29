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
enum { DATA_AT = 1, CRC_AT = 38, DATA_BITS = (CRC_AT - DATA_AT) * 8 };
static uint16_t crc_bytes(uint16_t crc, const uint8_t *p, uint32_t count)
{
    for (uint32_t i = 0; i < count; ++i) {
        crc ^= (uint16_t)p[i] << 8;
        for (uint32_t j = 0; j < 8; ++j)
            crc = (uint16_t)((crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0));
    }
    return crc;
}
static uint16_t crc(const uint8_t *p)
{
    uint16_t sum = crc_bytes(0xffff, p, CRC_AT);
    return p[0] == SR_SYNC_WAVEFORMS_FORMAT
               ? crc_bytes(sum, p + SR_LEGACY_BYTES, SR_BYTES - SR_LEGACY_BYTES)
               : sum;
}

static void write_waveforms(uint8_t *b, const CpPreset *p)
{
    const CpSyncWaveform *w = &p->sync_waveform;
    uint32_t packed = (uint32_t)p->sync_shape >> 1;
    packed |= (uint32_t)w->source_shape << 1;
    packed |= (uint32_t)(CP_SYNC_PW_NEUTRAL + w->source_pw) << 2;
    packed |= (uint32_t)(CP_SYNC_PW_NEUTRAL + w->carrier_pw) << 9;
    packed |= (uint32_t)(CP_SYNC_TUNE_BIAS + w->carrier_tune) << 16;
    for (uint32_t i = 0; i < SR_BYTES - SR_LEGACY_BYTES; ++i)
        b[SR_LEGACY_BYTES + i] = (uint8_t)(packed >> (24 - 8 * i));
}
static int read_waveforms(CpPreset *p, const uint8_t *b)
{
    uint32_t packed = 0;
    for (uint32_t i = SR_LEGACY_BYTES; i < SR_BYTES; ++i)
        packed = (packed << 8) | b[i];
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

int sr_encode(const CpPreset *p, uint8_t out[SR_BYTES])
{
    if (!p || !out || !cp_valid(p) || p->clock != CP_ARP_CLOCK || p->bpm != CP_ARP_BPM_RESERVED)
        return -1;
    uint8_t b[SR_BYTES];
    for (uint32_t i = 0; i < SR_BYTES; ++i)
        b[i] = 0;
    uint32_t at = 0;
    if (cp_has_sync_controls(p)) {
        b[0] = cp_has_sync_waveforms(p) ? SR_SYNC_WAVEFORMS_FORMAT : SR_SYNC_CONTROLS_FORMAT;
        canopy_write_compact(b + DATA_AT, &at, p);
        if (b[0] == SR_SYNC_WAVEFORMS_FORMAT)
            write_waveforms(b, p);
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
         in[0] != SR_SYNC_WAVEFORMS_FORMAT))
        return -1;
    uint16_t sum = crc(in);
    if (in[CRC_AT] != (uint8_t)(sum >> 8) || in[CRC_AT + 1] != (uint8_t)sum)
        return -1;
    CpPreset p;
    for (uint32_t i = 0; i < sizeof(p); ++i)
        ((volatile uint8_t *)&p)[i] = 0;
    uint32_t at = 0;
    if (in[0] == SR_SYNC_CONTROLS_FORMAT || in[0] == SR_SYNC_WAVEFORMS_FORMAT) {
        if (!canopy_read_compact(&p, in + DATA_AT, &at) ||
            (in[0] == SR_SYNC_WAVEFORMS_FORMAT && !read_waveforms(&p, in)))
            return -1;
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
    int waveforms = record[sr_offset(0)] == SR_SYNC_WAVEFORMS_FORMAT;
    for (uint32_t i = 0; i < SR_SLOTS; ++i) {
        uint32_t at = sr_offset(i);
        int used = i < SR_LEGACY_SLOTS || waveforms;
        out[2 * i] = used ? record[at] : 0;
        out[2 * i + 1] = used ? record[at + 1] : 0;
    }
}
void sr_scatter(uint8_t *record, const uint8_t in[SR_BYTES])
{
    uint32_t slots = in[0] == SR_SYNC_WAVEFORMS_FORMAT ? SR_SLOTS : SR_LEGACY_SLOTS;
    for (uint32_t i = 0; i < slots; ++i) {
        uint32_t at = sr_offset(i);
        record[at] = in[2 * i];
        record[at + 1] = in[2 * i + 1];
    }
}
