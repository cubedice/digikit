# Digitakt II sequencer lights: step light and page LEDs

Measured on the Digitakt II emulator (**[D]**), each state once. The LED
bytes were read with `session.leds()` about every 20 ms of emulated time
while a 64-step pattern (four pages) played, from a temporary block in the
Track Keyboard MIDI device test. Steps were about 146 ms apart. Colours
are not read here: the values are the bytes of
[finding 19](19-sequencer-and-leds.md).

## Step light [D]

| State | TRIG LED of the playing step | Other TRIG LEDs |
| --- | --- | --- |
| Playing, GRID RECORDING off | `0x11` | the selected track's key `0x06`; some keys flash `0x71` briefly (taken as track activity, not checked) |
| Playing, GRID RECORDING on, page shown | `0x71`, also over a trig | trigs `0x11` |
| Stopped | none | as above without the step light |

In GRID RECORDING the light shows only while the page shown holds the
playing step. Another page shows its trigs alone. The page shown does not
follow the playing step.

## Page LEDs [D]

PAGE1 to PAGE8 are LED indices 41 to 48 (logical 42 to 49).

| Page | GRID RECORDING off | GRID RECORDING on |
| --- | --- | --- |
| In the pattern | `0x0a` | `0x0a`; the page shown `0x21` |
| Past the pattern's length | `0x02` | `0x02` |
| Holds the playing step, first two steps of each four | `0x41` | its value above |
| Holds the playing step, last two steps of each four | `0x0a` | `0x02` |

The blink follows the step: bit 1 of the playing step chooses the half.
Each half lasted 265 to 305 ms as sampled, two steps. PAGE in GRID
RECORDING goes round the pages of the pattern: from page 4 of four it
returns to page 1.

## Page setup [D]

FUNC + PAGE opens SEQUENCER PAGE SETUP. There PAGE sets the pattern length
by pages: 16, 32, 48 and 64 steps on successive presses from a 128-step
pattern. At 64 steps all sixteen TRIG LEDs read `0x11`, and the page LEDs
read `0x11` for the four pages in use and `0x01` for the others.

## Use

The CHORDS editor of the Track Keyboard copies the GRID RECORDING page
values and the `0x11` step light (`tk_prog_view_led`).
