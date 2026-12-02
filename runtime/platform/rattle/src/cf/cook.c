/* core/rattle, ColdFire: the seven settings of a track into its record (the layout: the header of src/dsp/rattle.s).
 *
 *   mix   RAT / 127
 *   drive 2^(8 x - 3 x^2) with x = DRIVE / 127: 0 dB to +30 dB into the first stage, the slope easing toward the top (finding 383:
 *         the first curve, 2^(8 x), reached +48 dB and aliased far more than the stock overdrive)
 *   pre   the pre-emphasis k = 0.5 - 0.38 x^2: e = x + k (x - x1), from 0.5 down to 0.12 at the top (less treble into the stages)
 *   bias  0.12, the stages' asymmetry
 *   sag   8 SAG / 127: the drive is divided by 1 + sag x the envelope (the previous block's peak)
 *   tone  t = (TONE - 64) / 63 in -1..1; the high band 2^(1.5 t) (+-9 dB), the low band 2^(-t) (+-6 dB), split at the kernel's 700 Hz
 *   out   OUT dB plus the makeup of the DRIVE (rattle_makeup_db), into both tone gains
 *
 * Plain float arithmetic (the ColdFire libgcc's soft float): a record is cooked when its settings change, not per block. */
#include "rattle.h"

#define RT_BIAS 0.12f
#define RT_SAG_MAX 8.0f
#define RT_DB_TO_OCT 0.16609640f /* 1 / (20 log10 2) */

/* The makeup gain at DRIVE 0, 16, ..., 128 in dB: minus the wet/dry level of a 220 Hz sine at a block level of 0.25 (-12 dBFS) through the
 * pre-emphasis, both stages and the DC blocker, with the bias above and the drive and pre-emphasis curves above (the host model of
 * findings 382 and 383). Louder input gets quieter than dry, quieter input louder: past DRIVE 48 the wet level no longer follows the
 * input. */
static const float rt_makeup[9] = {-5.6f,  -10.4f, -13.1f, -14.1f, -14.4f,
                                   -14.6f, -14.7f, -14.7f, -14.7f};

float rattle_exp2(float x)
{
    union {
        float f;
        u32 w;
    } u;
    int i = (int)(x + 64.0f) - 64; /* the floor of x */
    float f = x - (float)i;        /* 0 .. 1 */
    /* 2^f = e^(f ln 2), the series to the fifth power: under 2e-4 relative */
    u.f = 1.0f + f * (0.6931472f +
                      f * (0.2402265f + f * (0.05550411f + f * (0.009618129f + f * 0.001333356f))));
    u.w += (u32)i << 23;
    return u.f;
}

float rattle_makeup_db(u32 drive)
{
    u32 k;
    float f;
    if (drive > 127u)
        drive = 127u;
    k = drive >> 4;
    f = (float)(drive & 15u) * 0.0625f;
    return rt_makeup[k] + f * (rt_makeup[k + 1u] - rt_makeup[k]);
}

static u32 fw(float x)
{
    union {
        float f;
        u32 w;
    } u;
    u.f = x;
    return u.w;
}

void rattle_cook(u32 *rec, const RattleSettings *s, u32 track, u32 seq)
{
    u32 head = seq & 0xffffffu; /* version 0: a cleared record, words 1 to 7 zero */
    u32 flags = 0, mix = 0, drv = 0, bias = 0, sag = 0, tl = 0, th = 0, pre = 0;
    if (s->flags & RATTLE_ON) {
        u32 drive = s->drive > 127u ? 127u : s->drive;
        u32 cab = s->cab > 2u ? 1u : s->cab;
        int tone = s->tone > 127u ? 127 : (int)s->tone;
        int out = s->out < -18 ? -18 : s->out > 6 ? 6 : s->out;
        float t = (float)(tone - 64) * (1.0f / 63.0f);
        float x = (float)drive * (1.0f / 127.0f);
        float high, low, gain;
        if (t < -1.0f)
            t = -1.0f;
        high = rattle_exp2(1.5f * t);
        low = rattle_exp2(-t);
        gain = rattle_exp2(((float)out + rattle_makeup_db(drive)) * RT_DB_TO_OCT);
        head |= RATTLE_VERSION << 24;
        flags = (s->rout & 1u) | cab << 1;
        mix = fw((float)(s->rat > 127u ? 127u : s->rat) * (1.0f / 127.0f));
        drv = fw(rattle_exp2(x * (8.0f - 3.0f * x)));
        pre = fw(0.5f - 0.38f * x * x);
        bias = fw(RT_BIAS);
        sag = fw((float)(s->sag > 127u ? 127u : s->sag) * (RT_SAG_MAX / 127.0f));
        tl = fw((low - high) * gain);
        th = fw(high * gain);
    }
    /* every word by itself: a loop of stores can become a call of memset, which no core object has */
    rec[0] = head;
    rec[1] = flags;
    rec[2] = mix;
    rec[3] = drv;
    rec[4] = bias;
    rec[5] = sag;
    rec[6] = tl;
    rec[7] = th;
    rec[8] = (u32)s->pattern << 8 | (track & 0xffu);
    rec[9] = pre;
    rec[10] = 0;
    rec[11] = 0;
    rec[12] = 0;
    rec[13] = 0;
    rec[14] = 0;
    rec[15] = head;
}
