# 402. Track Keyboard capture history memory

The first Track Keyboard recording input on a track reserves one 4 KiB
block from the stock heap. Recordings that use the first eight history
entries for live chord changes keep that footprint. Each entry in the
32-input history can hold up to 15 voicing changes. The last 24 entries
share a second 4 KiB block, allocated when one of those inputs first
records a voicing change. The service retains both blocks for reuse
across patterns until restart.

## ColdFire allocation sizes [D]

| Track capture history | Before | After |
| --- | ---: | ---: |
| Initial allocation request | 7,496 bytes | 3,900 bytes |
| First chord change in history entries 9–32 | — | 3,600 bytes |
| Stock heap footprint for step recording and unchanged voicings | 8 KiB | 4 KiB |
| Maximum stock heap footprint per recording track | 8 KiB | 8 KiB |

The request sizes are the immediate arguments to `tk_trig_stock_alloc` in
the original and rebuilt ColdFire objects. The heap sizes follow the
[stock buddy allocator geometry](162-memory-layout-options.md). If all 16
tracks have recorded and use only the first block, the saving is 64 KiB.

The capture path saves the grid position before requesting the second
block. If that request fails, the take keeps its existing notes and chord
changes and the next change can retry. The host regression exercises
failure, retry, and compaction from the second block to the first. It
checks the recovered voicings, their exact tick offsets, and the recorded
gate. First-change latency on physical hardware remains unmeasured.
