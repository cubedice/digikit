# 414. RATTLE partial wet mix

The RATTLE mixer interleaves the two voice calculations and writes a sample
pair while starting the next one. The wet and dry paths still use the same
float32 operations and advance the mix once per sample pair. The final
two stores drain the pipeline after exactly 32 input pairs.

## DTII 1.17 [D]

The baseline was `69ae378752`. An audit of the assembled ramp applied the
[repo timing model](../../tools/sharc_dev/sharc_timing.py) across the prime,
loop, and drain, including each loop boundary.

| Per active stereo track | Before | After |
| --- | ---: | ---: |
| Ramp instructions issued | 165 | 231 |
| Adjacent float forwarding stalls in the model | 128 | 0 |
| Instructions plus modeled forwarding stalls | 293 | 231 |

The model gives a reduction of 62 cycles per stereo track per block.
This estimate excludes memory and fetch effects. Physical DSP timing
remains open.

The paired SHARC rig compared 204 PRE and POST calls with all 16 tracks.
PCM matched bit for bit through dry, partial and full mix, mix changes,
cabinet changes, and routing changes. The sampled per-track state matched
in both builds. The RATTLE kernel and bench suites also passed.

Two alternating runs per build in the coupled DTII emulator used the
same sample and a bench build set to 50% wet. All four captures were
1.102 audio seconds and had identical PCM. Median DSP thread CPU per
audio second was 3.038 s before and 3.000 s after. The two paired ratios
ranged from 0.982 to 0.993. This measures host cost on the one-sample
fixture.

The five affected unit and static checks passed. The production DTII
CANOPY, Overloop, PRISM, RELAY, and RATTLE profile passed firmware preflight.
