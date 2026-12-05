# Fork merge gate timing

**[D]** Compared the fork at `92b36a7f7` with the test changes on the same WSL host. Both assembly runs used a 24-core gate budget and identical stock firmware. No firmware behavior changed.

| Check | Before | After |
| --- | ---: | ---: |
| Runtime assembly tests, execution time | 147.83 s | 7.53 s |
| Runtime assembly target with prerequisites | 250.72 s | 129.58 s |
| CANOPY Sound transfer, Vitest duration | 422.94 s | 389.26 s |

Both assembly runs passed 128 tests with one ignored. The final fixture implementation passed the same tests in 9.02 s on a third run. The test process now decodes each stock firmware's hook-site bytes once, using an immutable map to initialize each independent fixture. The execution-time comparison excludes compiler and image-build variation.

Twelve CANOPY and RATTLE device-test setups now select CANOPY in the seeded card and load it at first boot. The instrument-ready and guest file checks still run where required. Tests of actual selection, missing services, preset persistence, and cold reopen retain those operations. Both Sound transfer runs passed with the same module checksum, Sound values, saved sector count, and persisted settings after cold reopen. The USB trace loses SELECT, RESTART, and the extra boot polls. Persistence diagnostics differ only in running timing counters.

Each FX gate run previously changed the render key through its diagnostic output directories, even with identical firmware, emulator, DSP options, and scenarios. The key now omits run and trace directories and canonicalizes the default passive read-audit destination. Explicit Python audit destinations stay in the key. The focused cache and input-audit suites passed 13 tests.

The prebuilt device phase can overlap its largest exact Nx batch with a smaller companion. Both queues use the same emulator slots, and each gets its own Nx profile file. A failed batch stops the group's remaining device work. The scheduler, process-group, and selection suite passed 84 tests. All eight replayed merge plans selected identical targets before and after. The 33-second conformance batch in the previous integration's device resume is an example of a serial batch that can overlap. End-to-end gate wall time has not been measured with these changes.
