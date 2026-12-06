# 410. CANOPY's shared modulation target declaration

`runtime/platform/mod-destinations/src/canopy-mod-targets.inc` defines
the 36 targets offered by CANOPY's native MOD picker. A row contains the
saved Sound ID, registry entry, voice mask, and packed DSP fields.
ColdFire derives the IDs, picker lookup and availability array from the
rows. SHARC derives its packed table in the same order. Compile-time
checks bind each ID to its row index because the transmitted ID is also
the index used to look up its DSP row.

The legacy six-slot maps and c7 encoding provide compatibility with
earlier Sounds. The declaration includes LFO targets for velocity
amount. The wheel and per-note velocity signal enter through the
performance path.

The four rebuilt objects (`mod-destinations-cf`, `play-cf`, `play-dsp`,
and `instrument`) match main `a0ec289f9` field for field after dropping
`source_sha256`. This compares the ColdFire and SHARC instructions, data,
symbol positions and relocations for the entire picker and table. Nx
tracks the shared include in all three object build targets.

The SHARC playback fixture resolves includes from the adapter's source
directory. The playback and modulation suites exercise its packed rows,
multiple LFOs on one target, and modulation on top of a trig lock.
