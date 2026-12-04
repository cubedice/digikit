# CANOPY destinations in the native MOD picker

DTII OS 1.17, CANOPY on an admitted audio track.

## Picker and Sound identity

The stock destination-vector builder at `0x4003d9a2` asks the current
parameter set for one logical descriptor per native mirror. CANOPY replaces
its six legacy entries in this vector with the current voice's catalog
before the stock sort. The native menu retains the other destination groups
and its normal navigation, preview and confirmation.

Explicit destinations use a 16-bit native DEST word. Mirrors 26, 27 and
28 are the private carriers for LFO 1, 2 and 3. The low byte identifies an
individual CANOPY control independent of the registry row number. The
picker, its current-label formatter and its cancel handler use the full
word. The low byte distinguishes two choices that use the same carrier.
A target unavailable in a different voice is silent while that voice is
active. Changing voices does not change its ID.

The stock Sound load (`0x400db44a`, `0x400db45a`, `0x400db468`) and save
(`0x400dbb12`, `0x400dbb20`, `0x400dbb2e`) remap the destination's high
byte. They zero the low byte. CANOPY's CRC-covered Sound extension c7
stores the three six-bit IDs separately and restores them on the matching
loaded carriers. Pattern destination-lock words retain both bytes
(`0x400dc6ae`, `0x400dc866`, `0x400dc9bc`). The separate CANOPY preset
format remains 144 bytes and uses previously reserved bytes for the IDs.

## Audio-block routing

The two sampler-conversion hooks at `0x4002e8e2` and `0x4002e978` already
bypass conversion for admitted CANOPY. The first hook reads the three
post-lock DEST words in the smoothed row. When an explicit route is
present, it normalizes other CANOPY destinations in that row to their
private carriers and marks their legacy indices. This keeps the original
meaning of the legacy route without changing the Sound or editing its
locks. The second hook sends the resulting target IDs in the unused
sampler aliases, after the stock LFO tick. A frame tag also distinguishes
a native lock that temporarily removes the final explicit route.

The DSP combines offsets bound for the same parameter before applying its
range. It applies the effective voice's allowable targets after the
parameter-lock overlay. The AMP, FLTR and other native destinations keep
their stock path. Neither hook writes route data for stock machines or
RELAY.

The ColdFire component proof covers seven stock, RELAY, legacy and
expanded-route rows. The DSP test covers three independent routes,
duplicate targets, voice changes and a frame destination that differs
from the Sound's stored target. In the DTII emulator, LFO 1 previewed
POSITION and NO restored its prior value. LFOs 1 and 2 saved POSITION and
BIA2 together. Both IDs came back from the +Drive Sound after a cold boot.
Physical DTII verification remains open.

The new firmware mirror-set binding grows the boot port allocation by one
16-byte entry. The two stock boot snapshots change from 3,280 to 3,296 bytes
for that block. Every other line in those snapshots is identical.
