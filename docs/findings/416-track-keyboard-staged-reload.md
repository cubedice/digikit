# Track Keyboard prepares dense reloads before the stock load

Track Keyboard snapshots a record that spills beyond the native pattern tail
and decodes it before the stock loader can replace the live pattern. The stock
loader then runs normally. Its successful return allows the keyboard hook to
compare the source with the snapshot and copy the decoded state into the
existing pattern address under the interrupt mask. The comparison covers the
exact keyboard record, including bytes stored in unused native lock slots.

The original in-place path still handles a changed input, a small record, a
temporary destination, a caller that already masked interrupts, or a failed
preparation. If the native loader refuses the operation, the hook frees its
scratch and leaves the previous keyboard state in place. The scratch uses the
stock heap and lasts one call. On ColdFire it takes 16,868 bytes plus the
serialized keyboard record. The dense fixture used 27,652 bytes of scratch.

## Matched DTII 1.17 emulator calls

The probe replayed a genuine emulated working-copy pattern with the dense
10,784-byte v4 keyboard record from [finding 413](413-track-keyboard-reload-cost.md).
Both stock loaders returned success. Both keyboard save hooks produced identical
native records, including all 128 locks and 32 chord seeds. The base was
`c106d0ec8b`. Counts include the native call and firmware wrapper. **[D]**

| ColdFire instructions | Base | Staged |
| --- | ---: | ---: |
| Longest continuous interrupt-masked interval | 480,742 | 52,484 |
| Total masked instructions | 480,843 | 60,915 |
| Whole load call | 748,681 | 823,391 |

The longest masked section fell 89.1%. At 132 million modeled instructions per
second, it went from 3.64 ms to 0.40 ms. Total work rose 10.0% because of the
private snapshot and the byte comparison. Physical audio timing was unmeasured.

A second probe isolated the wrapper with a matching stub for the stock return.
Sparse and dense saved bytes matched, and a destination with too few native
lock entries still refused the save. A masked caller used the in-place path.
When the stock call changed the input after preparation, the hook loaded the
replacement record. A refused stock call kept the previously loaded record.
