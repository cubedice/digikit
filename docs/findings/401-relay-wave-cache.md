# 401. RELAY waveform cache memory

RELAY caches 120 peak bins per tape in a 16-entry cache keyed by slot,
revision and length. An incoming entry replaces the least recently used tape
when the cache is full. The active file job keeps one set of hit boundaries
and uses it to write the HITS slices in tape order. SRC reads the cached peaks
or the active scan's partial peaks. The file status keeps the frame count SRC
uses to decide when to retry a scan.

## Measured fit [D]

A paired cold-boot test used DTII OS 1.17 image `bd6da80f9b723069` with its
475,136-byte arena and the same seven-module selection, settings and card.
The second boot used the rebuilt `services/relay.dks`.

| Measure | Before | After |
| --- | ---: | ---: |
| ColdFire waveform cache BSS | 8,320 bytes | 4,096 bytes |
| RELAY service BSS | 18,352 bytes | 13,624 bytes |
| Resident RELAY allocation | 43,424 bytes | 38,528 bytes |
| Packed RELAY service | 36,432 bytes | 36,192 bytes |
| Arena used | 442,016 bytes | 437,120 bytes |
| Total arena free | 33,120 bytes | 38,016 bytes |
| Largest free arena block | 12,624 bytes | 12,624 bytes |

Both emulator boots loaded all seven selected modules and five card services.
The waveform cache and published file result account for 4,728 bytes of removed
BSS. The actual arena use fell by 4,896 bytes, including code and allocation
overhead.

The host harness checked peak values, partial scans, revision-aware eviction,
and exact stereo tape recall. On identical input it also produced a
byte-identical FULL file and three byte-identical HITS files before and after
the change.
