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

The changed-file gate passed four tasks and preflight found zero problems across 41 halves. All ten selected emulator smoke cells passed. The Rust demo cell passed on a focused rerun with the existing ColdFire Rust toolchain on its build path. The updated service awaits the physical four-track stress test.
