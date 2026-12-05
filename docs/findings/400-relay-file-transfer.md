# 400. RELAY tape transfer

The DTII sends a frame every 32 stereo samples. With PRISM and Overloop both
active, the shared schedule described in [finding 399](399-prism-reply-hold.md)
gives RELAY file replies 28 beats in each 64-block cycle. Each reply carries up
to ten PCM16 stereo frames. The save ceiling is 6,562.5 frames per second, so
four seconds of audio needs at least 29.26 seconds on the link. Recall
acknowledgments carry an offset, so they can acknowledge
several uploads at once. A checked upload packet carries nine stereo frames.
At one upload per block its ceiling is 13,500 frames per second, or 14.22 seconds
for the same take. Control traffic and the +Drive add to these times.

## Transfer and integrity

The ColdFire requests up to 32 reads in flight into the existing 2 KiB file
buffer. Each reply identifies its slice and is verified before the buffer is
written to the +Drive in order. A stalled window keeps one request stable so a
reply can arrive whole even when its rows are copied in different blocks.

Recall sends checksummed PCM from the same file buffer. The DSP acknowledges
the contiguous staged offset. Duplicate, early, and corrupt packets leave the
writer unchanged. If progress stalls, the ColdFire holds a packet at the last
acknowledged offset and advances only when the DSP confirms it. An older DSP
that does not advertise this operation still uses the single-packet recall.

The DSP copies contiguous spans of the pinned take or staged writer, one span
lookup per page or copy-on-write group. The take remains pinned while a save
finishes. Failed recalls abort the staged replacement and preserve the previous
tape. The tape file format and stock Sound save and confirmation flow are the
same.

## Paired measurements [D]

The host C fixture ran the original worker from `865de4c25` and the windowed
worker against the same stereo takes and reply schedule. The I/O
worker resumes after the ColdFire send and receive interrupt. Seconds below
convert the measured block counts at 1,500 blocks per second. Physical +Drive
I/O time is outside this model.

| Audio | Before, either direction | Windowed save | Windowed recall |
| --- | ---: | ---: | ---: |
| 2 s | 44,587 blocks (29.72 s) | 23,993 (16.00 s) | 12,011 (8.01 s) |
| 4 s | 89,151 blocks (59.43 s) | 47,996 (32.00 s) | 24,011 (16.01 s) |
| 16 s | 356,587 blocks (237.72 s) | 191,996 (128.00 s) | 96,011 (64.01 s) |

The four-second save took 46% fewer blocks and the recall took 73% fewer.
The optimized save reached 91% of the link's ceiling in this schedule.

The fixture checks all stereo PCM, read replies out of order, torn reply rows,
a dropped upload, timeout with the previous tape intact, the legacy recall
fallback, FULL and HITS, and native write failure. With sustained control
traffic and injected faults, save took 78,060 blocks and recall 45,161 blocks.

The assembled SHARC handler took 364 instructions to read a ten-frame packet
crossing a page boundary, down from 1,310. The matching write took 414, down
from 899. A four-frame read across a copy-on-write group took 964, down from
1,236. The rig compares the stereo samples and checks that the parent take
remains intact.

In the DTII emulator, a stock project save finalized a 113,020-byte tape file
with 28,235 stereo frames. The emulator card overlay held CRC-valid references
to that take and its four-step grid in both the project and Temp records.
The rebased RELAY suite passed all four cases. Its persistence case clears the
in-memory take and waits until the active Sound drops the reference. Reloading
Temp then restores the original frame count, grid and audible transport
playback from the saved file.
