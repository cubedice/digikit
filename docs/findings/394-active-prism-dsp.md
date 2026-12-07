# 394. PRISM forward drift and crossfade cost

DTII OS 1.17, DigiKit 0.16.0. The baseline is fork commit `ed316f150`. This is the first optimization from the active DSP work in the fork review. It keeps PRISM's tape, filter and glide laws and improves the cost of the read heads.

## PRISM on the SHARC rig [D]

The forward head can glide with the tape when it has material, the drift is nonzero, the other head has no crossfade, and the current delay is at least one block clear of its seam and minimum delay. The drift calculation, clamp, fractional read and velocity stores use the same operations as before. The block guard lets that loop skip the per-sample seam, snap and crossfade checks. The general path still handles short delays, hold, reverse, a fading second head, and the glide to an exact delay with drift off. It holds the fade counter in a register and publishes it at the end of the block.

| Existing rig case | Before | After |
| --- | ---: | ---: |
| Steady forward, dark COLR, HALO off | 8,240 | 6,502 |
| Same block returning through Overloop | 8,470 | 6,732 |
| Neutral COLR, HALO off | 3,475 | 3,475 |
| Neutral COLR, HALO at 0.5 | 7,529 | 7,529 |
| Reverse, HALO off, mean over 300 blocks | 5,419 | 5,370 |
| Peak in the effect suite, including HOLD release | 20,307 | 20,191 |

The 32-sample counts include the FX dispatcher. The forward drift saves 1,738 instructions per block, or 21.1% in the first row. All 78 engine, rest and active-pin rig tests passed. The active-pin test checks the measured workload on both returns. A separate direct read-head comparison covered 168 initial states, including both sides of the 64-frame guard, ring wrap, fraction, maximum glide speed, zero drift, and live seams and fades. Both PCM buffers and the 64 head-state words matched the baseline every time. [Read heads](../../modules/fx/digikit/prism/src/dsp/heads.s) · [Active PCM and tape pins](../../modules/fx/digikit/prism/tests/active-pins.rig.test.ts) · [Baseline path analysis](378-prism-rest.md)

## Coupled playback [D]

Two cold boots used the same 464 KiB diagnostic image, seven selected modules, stock sample fixture, 16-step pattern and control settings. Only the PRISM package changed. Tracks 5, 6, 7 and 9 sent to PRISM at COLR 24, HALO 70 and RPTS 70. Counted six seconds of playback after the effect had settled. The executed instruction totals sum the emulator's interpreted, fast-tier and AOT counters and exclude idle skips.

| Six-second window | Before | After |
| --- | ---: | ---: |
| Whole DSP instructions | 2,805,363,264 | 2,789,714,544 |
| Missing audio blocks | 0 | 0 |
| Peak sample amplitude | 0.36059 | 0.36059 |

The reduction was 15,648,720 instructions, about 1,739 per block and 0.56% of the full DSP workload. The PCM captures start one 32-sample block apart. Once aligned, all 287,968 overlapping stereo frames match bit for bit. Neither capture has clipped or nonfinite samples. This pair measures DSP instruction count. Physical deadline and a controlled host wall-time comparison remain open.

## Related DSP budgets [D]

Fresh CANOPY FOLD cases exercise eight onsets and seven sounding groups, with changing stage bias. The larger count of the busy and following blocks was 73,852 instructions for SYNC, 84,805 for FM, and 77,436 for wavetable FM on the protected callback. The limit is 90,000 for one instance. The 615,000 whole-block pressure threshold refers to the physical timing budget. The two quantities measure different scopes.

With all 16 RATTLE tracks engaged, the baseline rig used about 640 instructions per voice block at partial mix and 871 during a cabinet crossfade. RELAY's tape and head-position rig passed alongside it. Use a coupled or physical playback measurement when combining these paths with CANOPY. [CANOPY stress case](../../modules/machine/digikit/canopy/tests/test_canopy_fold.py) · [RATTLE cost case](../../runtime/platform/rattle/tests/kernel.rig.test.ts) · [Prior hardware voice-start measurements](377-canopy-dsp-load-budget.md)

## HALO diffuser cost [D]

The early diffuser keeps its shared cursor in bytes for the duration of each 32-sample block. It loads the address constants once and issues the first line's delay write alongside the multiply that starts its output. It converts the cursor back to a sample index at the end of the block.

| Steady HALO 0.5 | Baseline `07047a68b` | Optimized | Instructions saved per block |
| --- | ---: | ---: | ---: |
| FX return | 7,529 | 7,405 | 124 |
| Return through Overloop | 7,759 | 7,635 | 124 |

The five active pins matched the output, wet mailbox and tape words across 4,650 blocks. The SHARC rig also measured the same cost with HALO off on both returns. [Diffuser](../../modules/fx/digikit/prism/src/dsp/halo.s) · [Active pins and cost limits](../../modules/fx/digikit/prism/tests/active-pins.rig.test.ts)

## Block-rate glide and tape reads [D]

The steady forward drift path estimates its target velocity at the middle of each 32-sample block. The ramp uses two additions per sample to approach that velocity with the end velocity and displacement of the original easing curve for a fixed target. Fractional interpolation still runs at the sample rate. A linear tape pointer follows the fractional carries and borrows when the entire block fits inside the tape. Near wrap, the head uses its wrapped frame addresses with the same ramp.

| Steady dark COLR, HALO off | Baseline `ee884a21d` | Ramp and pointer | Instructions saved |
| --- | ---: | ---: | ---: |
| FX return | 6,502 | 4,864 | 1,638 |
| Return through Overloop | 6,732 | 5,094 | 1,638 |

The ramp alone saved 774 instructions per block in the tonal run. The pointer saved a further 864 in the ring interior. On all five active workloads the pointer and the ramp-only build produced exactly the same output, wet mailbox and tape words. The wrap regression also compares both channels' output and ending delay and velocity words for positive and negative velocities across the guard boundaries.

The ramp changed four of the five active pins. Their RMS difference was at least 57 dB below the baseline signal and their overall levels matched to 0.001 dB. In a separate tonal run with repeats and three RATE moves, the difference was 98 dB below the steady signal and about 46 dB below the output during the RATE move that differed most. These are SHARC rig instruction counts and captured audio measurements. [Read heads](../../modules/fx/digikit/prism/src/dsp/heads.s) · [Wrap regression](../../modules/fx/digikit/prism/tests/drift-pointer.rig.test.ts)
