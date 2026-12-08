# PRISM's selected send loop

Overloop used its captured master mix as PRISM's LOOP input. That included
every track in the master even when PRISM's G + TRIG selection excluded
some of them. The master contains a stereo sum, so the selection needs to
be applied before that sum is recorded.

PRISM now publishes its stereo send before the repeater, including during
rest and control-link gaps. Overloop consumes it in the same audio block
and keeps its history alongside the master. An armed change captures both
ranges. The second loop uses the same seam, playhead, transport fade, and
crossfader. The master still provides the dry loop. LIVE uses the current
track selection for the next pattern.

## Verification [D]

The coupled SHARC rig captured two distinct tones in the master and sent
one to PRISM. The master played back both tones. PRISM's tape took only
the selected tone in LOOP and took the destination tone when switched
back to LIVE. The rig also checked a restart during a crossfade, the seam,
and the wet return with the two recordings active.

Both DTII emulator transition tests passed. The PRISM test read the
selected send tap after the real SEND-to-MASTER handoff and found the
captured audio there. It also verified that edits to the LIVE selection
during LOOP left the loop's repeating output intact.

Two 8 MiB banks preserve the full 21.5-second capture and allow immediate
re-arm. DTII images with the PRISM provider have 360 MiB of stock sample
space, or 328 MiB with RELAY. The allocator regression checked the limits
of all four configurations, with and without both providers.

The heaviest measured Overloop block rose from 5,501 instructions without
the selected send to 9,169 with it. The case overlaps a transport restart,
a fader move, preservation of the held audio, and the wet return. With
PRISM resting and no held loop, Overloop's measured maximum was 1,403
instructions, including its rolling send copy and waveform publication.
