# 412. RELAY track scan cost

Each initialized block still visits all 16 tracks. RELAY now sets the track
and tape row pointers once and advances both in row order. The tape motor
path restores the current pointers after using the pool. The final status
report also reuses its tape pointer for the grid field.

## SHARC rig [D]

Both runs started from the same commands and stereo input. The rig measured
16 blocks per case against baseline `f53241576`. Each block saved 164 guest
instructions. All raw stereo output words, focus-track words, and checksummed
status packets matched across the paired cases.

| 32-sample block | Baseline median | Sequential scan median |
| --- | ---: | ---: |
| Initialized, empty | 928 | 764 |
| Playing at unity | 4,792 | 4,628 |
| Parked motor | 1,623 | 1,459 |
| Playing at half speed | 6,236 | 6,072 |

The RELAY DSP suite also exercises dirty empty tracks, simultaneous modern
tapes, track 16, and STOP fades. [Track scan](../../runtime/platform/relay-track/src/dsp/engine.s) ·
[Tape quality rig](../../modules/machine/digikit/relay-machine/tests/tape-quality.rig.test.ts)
