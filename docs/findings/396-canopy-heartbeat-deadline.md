# 396. CANOPY heartbeat on the watchdog tick

## Physical traces [D]

After a four-track CANOPY FM workload on a Digitakt II running OS 1.17, the instrument type and generation both cleared. The same failure occurred on the optimized candidate and on the previous firmware after rollback. The registry diagnostics read phase 9, `E_DSP_XFER`, cause 100 (`BootInvalidated`). The last accepted registry reply reported a healthy playing row. The DSP continued to publish stock block timing.

Both traces captured watchdog reason 1. The frame being read at expiry carried the PLAY reply magic and a heartbeat 898 or 899 DSP blocks ahead of the previously accepted heartbeat. The old guard checked the deadline before validating that frame. The captured header supports a deadline-ordering explanation. Its checksum and session token were unavailable, and the preceding gap in accepted replies remains unexplained.

## Guard change [D]

For a bound session, the watchdog tick now processes the reply before expiring the session. Only a checksum-valid, strictly advancing reply from the bound session refreshes it. An absent, repeated, reordered, corrupt or wrong-session reply still cannot keep it alive. The startup bind deadline, hardware reset invalidation, strictly late reply handling and permanent revocation on a genuine fault are preserved. The MIDI transport still requires the original epoch and message checks before accepting an acknowledgement.

The guard counts accepted deadline replies and saves the 16-word guard input on the first failure. These records are readable through the instrument service's address map. They can distinguish a malformed deadline reply from a stalled session when the device reproduces the problem.

## Verification [D]

The pure guard and production adapter regression tests fail against the original transport and pass against this change. They cover the recorded PLAY heartbeat advance, a STATUS reply at the deadline, counter wrap, startup expiry, and corrupt, foreign, backward, absent and strictly late replies. All 28 host tests and 104 ColdFire/SHARC tests in the MIDI-events suite passed.

The changed bytes are in `services/instrument.dks`. The static MIDI-events image objects matched the release. The exact release firmware, with only that service replaced, booted in the coupled DTII emulator with all seven modules, five services and 10,496 bytes in its largest free arena block.

The changed-file gate passed four tasks and preflight found zero problems across 41 halves. All ten selected emulator smoke cells passed. The Rust demo cell passed on a focused rerun with the existing ColdFire Rust toolchain on its build path.

## Physical verification [D]

The Digitakt II running image `8a6e3e16abbb7f5a` loaded instrument service `1d2040c3`. A 150-second replay covered 30 cycles of the 32-step A16 scratch pattern at 96 BPM. The replay used the four FM tracks, original trigs and FOLD values, FM RATIO A on all four LFO1 routes, RATTLE on track 14, and the same PRISM control values as the failing release run.

All 1,114 samples showed the same ready session and all four CANOPY admissions. Both remained intact after STOP. The fault record stayed clear. The last full health window reported a mean of 557,062 DSP cycles per block with all 1,500 reports present, consistent with the load before the earlier dropout. The highest sampled receive age was 154 blocks, and the exact-deadline acceptance count stayed at zero. The hardware replay verifies sustained playback under the reproduced load. The regression tests verify the exact-deadline path.

The updated service stayed installed. The original PRISM settings and the saved project's A02 pattern were restored and verified, including the two CANOPY track admissions. The temporary project slot was empty after the replay.
