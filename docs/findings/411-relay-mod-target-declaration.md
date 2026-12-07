# 411. RELAY's shared modulation target declaration

RELAY shares one declaration between the ColdFire MOD lookup and SHARC's
packed frame reads. Each target names its native registry entry, frame word,
and halfword. ColdFire derives the Sound mirror from that frame position and
uses the same mirror list to neutralize the base values. SHARC selects the
matching low or high half of the word before applying each target's scale.

| Native target | Sound mirror | SHARC frame halfword |
| --- | ---: | ---: |
| RATE | 26 | 110 |
| HEAD | 27 | 111 |
| FDBK | 28 | 112 |
| MIX | 31 | 115 |
| GAIN | 32 | 116 |
| POS | 33 | 117 |

The two reserved mirrors 29 and 30 keep their zero return. Existing registry
entries and the service seam retain their IDs and layout. The RELAY service
and track DSP objects match baseline `6e9a2e5f4` field for field after
dropping `source_sha256`. The track ColdFire image object and the packed
RELAY service file match byte for byte.

The tape rig supplies a distinct value to each of the six packed halfwords.
It checks effective values, bounds, audio, and the response to a foreign
track owner. The DTII RELAY suite exercises the native FDBK destination.
[Shared declaration](../../runtime/platform/relay-track/src/relay-mod-targets.inc) ·
[Tape rig](../../modules/machine/digikit/relay-machine/tests/tape.rig.test.ts)
