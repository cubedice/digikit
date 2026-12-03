/* test/frame-pad-probe: plants a value in the pad halfword before core/dsp-link's frame tail (frame entry e0 - 1, wire halfword
 * 0x401, ring byte 0x802) on every block, for finding 388's proof that no stock DSP code uses it. It takes core/rattle's place in
 * core/dsp-link (`rattle_write_frame`) and writes the pad alone, never RATTLE's word. */
typedef unsigned int u32;
typedef unsigned short u16;

/* 0: the pad as the stock leaves it (no write); 1: fpp_constant; 2: a 16-bit LFSR, another nonzero value every block */
volatile u32 fpp_mode;
volatile u32 fpp_constant = 0xa5c3u;
/* blocks written and the last value */
volatile u32 fpp_blocks, fpp_last;
static u32 fpp_lfsr = 1u;

void rattle_write_frame(u32 queue, u32 pad, u32 word)
{
    u32 v;
    (void)word;
    if (!fpp_mode)
        return;
    if (fpp_mode == 1u) {
        v = fpp_constant & 0xffffu;
    } else {
        fpp_lfsr = (fpp_lfsr >> 1) ^ ((0u - (fpp_lfsr & 1u)) & 0xb400u);
        v = fpp_lfsr;
    }
    *(volatile u16 *)(queue + 4u * pad + 2u) = (u16)v;
    fpp_last = v;
    ++fpp_blocks;
}
