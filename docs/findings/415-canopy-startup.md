# CANOPY starts sooner with chained writes and DSP-side clears

On a matched Digitakt II 1.17 emulator restart, CANOPY became ready in **5.37 s**
instead of **7.90 s**. The fixture used the full firmware profile, with CANOPY,
Overloop, PRISM and Remote selected. All four packages loaded successfully on
each run. These timings use the emulated ColdFire clock. **[D]**

| Variant | Upload to publication | Restart to publication |
| --- | ---: | ---: |
| Reused records, original upload | 5,516 ms | 7,902 ms |
| Start the next write in the drained ACK pass | 3,916 ms | 6,302 ms |
| Also clear BSS on the DSP | 3,013 ms | 5,369 ms |

The paired runs used the same stock firmware, card service code, module bytes and
native SHARC core key `4b77f8273a5f`. The clear variant updated the firmware's
DSP-link hook as well as the system package. The sampler observed the loader
at a 1 ms interval through upload and publication. The preceding start of DSP
upload was at 2,386 ms in the first two runs and 2,356 ms in the clear variant.
The upload interval isolates the measured benefit from that earlier scheduling
difference. Physical startup and first-note latency remain unmeasured.

After the tagged poll confirms the END frames drained, the upload pump can
fill and offer one next span in the same UI pass. Timeout, uncertain starts
and source validation failures retain their existing recovery paths.

The owned DSP-link clear command sends one count word per BSS span. Both sides
check the destination and count, and the DSP verifies the frame checksum before
writing. Each operation clears at most 1,024 words and acknowledges completion
after both data caches are synchronized. An older link can reject the command
before starting it, in which case the loader sends the same literal zeros.
An accepted command keeps the usual completion and drain requirements.

The tested CANOPY DSP image has 105,000 BSS bytes. With RATTLE installed, the
DTII link can carry 15 payload words per data frame. Clearing the BSS in
4,096-byte spans reduces the wire minimum from 1,925 to 182 frames including
END frames, about 1.28 to 0.12 s at 1,500 frames/s. The observed boot times also
include card reads, acknowledgements, UI scheduling and instrument initialization.
The coupled emulator saw 26 contiguous window 5 requests for exactly 26,250
words. A separate audition of native machine type 16 after publication produced
48,000 interleaved samples with a 0.0288 peak and 0.0187 RMS.

## Preparation

The instrument loader reads a V2 file during normal module loading, then stages
and verifies it again before uploading its DSP image. Both parses already
validate that every six-byte relocation fits inside executable text and that no
48-byte descriptor overlaps text. These checks also prove that no relocation
can change a descriptor. The section parser can therefore skip the raw record
decoder's relocation scan. The coordinator uses the parsed records when it
builds the placed rows, so it avoids a third scan. The raw packed admission API
still validates its own slices.

The tested CANOPY file had one descriptor and 2,281 relocations. This removes
6,843 relocation visits across the two parses and admission. The current DSP
grant, row mapping, aggregate process budget, reset budget and state extents are
still checked at admission. File identity is checked at restaging, and image and
relocation content are checked again during upload before the instrument is
published.

The preparation-only comparison used base `a08afba3ff` and changed only the
system package. The sampler used 20,000 ColdFire instructions per observation
near admission and readiness, about 0.15 modeled ms. **[D]**

| Boot event | Base | Reused records |
| --- | ---: | ---: |
| Main-loop gap during CANOPY preparation | 60.15 ms | 58.18 ms |
| DSP upload began | 2,387.69 ms | 2,386.17 ms |
| Instrument published | 7,901.78 ms | 7,901.78 ms |

All four packages reported a successful load. The 3.3% shorter main-loop gap is
an emulator result in this fixture. The phase where the instrument became
available stayed in the same sample, and physical startup and first-note
latency remain unmeasured. The [historical 1.04-second pause](350-canopy-boot-loading.md)
was observed on an older build.

## Checks

The SDK suite covers malformed relocation bounds, equivalent rows from raw and
parsed records, current admission limits, exact BSS output, same-pass chaining,
legacy fallback and timeout precedence. All 381 SDK host tests and 119 DSP-link
tests passed. The DSP-link tests exercise actual ColdFire and SHARC handlers,
both device geometries, checksum rejection and canaries around the clear range.
The resulting DTII firmware image passed preflight.
