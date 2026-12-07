# Track Keyboard panel and RATTLE card test latency

On the DTII 1.17 coupled emulator, the RATTLE card scenarios can occupy two
slots. The plain Sound and CANOPY Sound now have independent Nx targets,
cards, and sessions. Both retain the stock save and load checks, cold reopen,
and the plain Sound's playback on firmware without RATTLE.

The card harness advances after the stock write to +Drive A:001 returns, the
pool Sound contains the edits, and both the project and Temp writes return.
The load check observes the native loader, the Temp write, and selection of
the requested slot in the same operation. The restored card data still
supplies the persistence assertions.

The Track Keyboard panel boots the two patched comparison images from the
same fixture card. It waits for the native TRIG page and show-values state
and samples the OLED when the relevant pixels change or return. It removes
32.2 seconds of fixed guest-time steps and the preliminary stock boot.
Screenshots use the same frames as the pixel comparisons.

## Observed durations [D]

| Vitest case | Before | After |
| --- | ---: | ---: |
| Track Keyboard panel | 187.6 s | 133.0 s |
| RATTLE plain Sound | 213.1 s | 207.8 s |
| RATTLE CANOPY Sound | 161.4 s | 179.7 s |

The earlier RATTLE file ran both cases serially in 377.1 s. The split CANOPY
case passed alongside a plain run. The final plain run passed with the
unchanged CANOPY result replayed from cache. The new panel and CANOPY timings
were collected alongside other emulator slots. Treat the longer individual
CANOPY case and the shorter panel case as observations under different load.
With two available slots, the card cases can overlap up to the shorter case's
duration. Total merge-gate wall time depends on the other targets and cache hits.

Eight historical merge plans replayed on the same base. Both keyboard reload
samples went from 40 to 34 selected device targets before smoke. Seven
unrelated RATTLE cases dropped out, and the CANOPY card case gained its own
target. Both card cases, all seven RATTLE lock cases and the serializer facts
case remain selected. The RATTLE mixer sample retains its prior coverage and
adds the split CANOPY target. Other samples retained the same device targets
and all eight retained the same host task sets.

The affected unit and static checks, regression type check and all three
changed DTII cases passed. The ledger has the same number of emulator cases
and one new selector regression. The CANOPY card case kept its test name
and gained a new source path.
