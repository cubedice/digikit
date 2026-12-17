/* The image part of core/relay-track: what the forwarders of seam.s jump to while services/relay.dks is not loaded (the slot
 * relay_vec is 0). RELAY's code is in the service file; the image keeps its DSP objects, its parameter entries, the seam and these
 * two block-interrupt paths, because core/dsp-link reserves RELAY's frame words whenever this adapter is in the image. */
#include "../../instrument-play/src/cf/sound-assoc.h"
#include <stdint.h>
typedef uint32_t u32;
typedef uint16_t u16;
extern void pp_record_timing(u32 out[4]);
extern const volatile u32 rtm_audio_mute_lit, rtm_audio_solo_lit, rtm_pattern_mute_lit;

/* A running tape has no further sequencer trigs for the stock mute to suppress.
 * Sample the same masks as the audio ISR, including the currently playing row.
 * Only changes in the beat serial matter. Keep its low half and use the other
 * half for the 16 output mutes, even during file transfers. The image provides
 * both ends of this encoding. The service just forwards the four words. */
void rtm_record_timing(u32 out[4])
{
    pp_record_timing(out);
    u32 solo = *(const volatile u32 *)(uintptr_t)rtm_audio_solo_lit;
    u32 muted = solo ? ~solo : *(const volatile u32 *)(uintptr_t)rtm_audio_mute_lit;
    muted |= *(const volatile u16 *)(uintptr_t)rtm_pattern_mute_lit;
    out[3] = (out[3] & 0xffffu) | (muted << 16);
}

/* relay_write_frame without the service: the timing words and no command (files.c writes the same when nothing is pending), so
 * the DSP engine sees an idle tape transport and never a stale command. */
void relay_idle_frame(uintptr_t queue, u32 at)
{
    volatile u16 *dst = (volatile u16 *)(queue + 4 * at + 2);
    u32 timing[4];
    rtm_record_timing(timing);
    for (unsigned i = 0; i < 4; ++i) {
        dst[0] = (u16)timing[i];
        dst[2] = (u16)(timing[i] >> 16);
        dst += 4;
    }
    dst[0] = dst[2] = 0;
}

/* rtm_gate_frame without the service: the stock frame unchanged. */
const u16 *rtm_gate_pass(const u16 *src)
{
    return src;
}

/* Relay image seam v2 retains its 40-byte buffers. Only the shared Sound
 * store accommodates the four extra CANOPY bytes. */
int rtm_sa_get_legacy(SaStore *store, uintptr_t sound, uint8_t out[SR_LEGACY_BYTES], uint32_t *seq)
{
    uint8_t payload[SR_BYTES];
    int found = sa_get(store, sound, payload, seq);
    if (found)
        for (unsigned i = 0; i < SR_LEGACY_BYTES; ++i)
            ((volatile uint8_t *)out)[i] = payload[i];
    return found;
}

uint32_t rtm_sa_put_legacy(SaStore *store, uintptr_t sound, const uint8_t in[SR_LEGACY_BYTES])
{
    if (!in)
        return 0;
    uint8_t payload[SR_BYTES];
    for (unsigned i = 0; i < SR_LEGACY_BYTES; ++i)
        ((volatile uint8_t *)payload)[i] = in[i];
    for (unsigned i = SR_LEGACY_BYTES; i < SR_BYTES; ++i)
        ((volatile uint8_t *)payload)[i] = 0;
    return sa_put(store, sound, payload);
}
