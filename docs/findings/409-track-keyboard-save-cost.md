# 409. Track Keyboard pattern save cost

The stock save and working-copy writer now encode into their existing
buffers and use the returned length. They previously sized the pattern
twice and walked the track settings again to encode it. The bounded
encoder checks each write and stamps `TKPT` only after it finishes. The
working-copy writer sizes and encodes the same snapshot of each chord
seed, then checks the edit generation before publication.

On dense patterns, the encoder reuses one default configuration to
validate its locks. The record checksum handles four zero bytes with
one multiply. Multiplying by the fourth power of the FNV-1a prime gives
the same 32-bit hash as four separate zero-byte updates. Save and load
both use the checksum.

## DTII 1.17 emulator [D]

Both images called the real load hook to seed the pattern data, then
measured all ColdFire instructions in the save callback with interrupts
masked. The baseline was `0886a8270`. The sparse v2 fixture contains one
track setting, one lock and one chord seed (182 bytes). The dense v4
fixture contains 16 track settings, 128 locks and 32 four-note seeds
(10,784 bytes). Its native record has room in 48 lock entries, with 32
entries occupied by stock locks.

| Case | Before | After | Reduction |
| --- | ---: | ---: | ---: |
| Empty materialized pattern | 23,934 | 22,435 | 6.3% |
| Sparse pattern | 76,716 | 28,604 | 62.7% |
| Dense pattern | 313,701 | 257,782 | 17.8% |
| Dense pattern with only two native lock entries free | 304,565 | 248,646 | 18.4% |

Complete native record bytes matched in all four cases. Both versions
refused the low-space case and preserved the destination. The host
codec check also covers an undersized output buffer, an empty pattern,
and the exact byte count for a record containing settings, locks and a
chord seed.
