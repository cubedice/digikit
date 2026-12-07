# 413. Track Keyboard pattern reload cost

The pattern codec validates the complete record before updating the live
pattern. The second pass copies previously validated lock values and chord
recipes and skips the repeated semantic validation of chord seeds. It
initializes defaults only for tracks absent from the record. Storage versions
1–4 and the live pattern address are preserved, with no extra allocation.

## DTII 1.17 emulator [D]

The two images called the firmware load hook on the same records from
[finding 409](409-track-keyboard-save-cost.md). The dense v4 record holds
16 track settings, 128 locks and 32 four-note seeds in 10,784 bytes. The
paired ColdFire probe counted instructions in the longest continuous interval
with a nonzero interrupt mask. The baseline was `a07a72dc7`.

| Record | Longest masked interval before | After | Reduction |
| --- | ---: | ---: | ---: |
| Empty v2 | 27,978 | 27,930 | 0.2% |
| Sparse v2 | 41,499 | 40,007 | 3.6% |
| Dense v4 | 619,974 | 480,614 | 22.5% |
| Dense v4, two native lock entries free at resave | 619,990 | 480,630 | 22.5% |

The complete saved native records matched byte for byte in all four
cases. Both images refused the resave with too little space and
preserved its destination. The host codec test also checks a late
invalid chord seed with a valid checksum and verifies that the prior
pattern still encodes identically.

The decode still runs inside the firmware hook's interrupt mask. These
counts measure instruction length in the emulator. Physical panel gaps
and audio timing were outside this measurement.
