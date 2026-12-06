# 404. CANOPY upload scratch

The V2 loader reserves a resident block for the module and its keys, and a
separate 5,120-byte upload block for the relocation chunk and two card
sectors. The upload owner returns that block when the DSP link confirms
release, before exposing the ready instrument. A blocked upload keeps its
scratch until reboot. The loader returns both allocations if placement is
abandoned before the upload starts.

## Cold-boot arena measurement [D]

The DTII 1.17 emulator ran the same CANOPY needs fixture before and after
the change, with the same module file and card contents. The baseline
was the tested tree of fork merge `aa6f042a5`. Service and port
allocations were 285,632 bytes in both boots.

| Measure | Before | After |
| --- | ---: | ---: |
| CANOPY resident arena | 5,536 bytes | 416 bytes |
| Separate upload block, including its header | 0 bytes | 5,136 bytes |
| CANOPY arena requirement during upload | 5,536 bytes | 5,552 bytes |
| Arena used after CANOPY is ready | 291,168 bytes | 286,048 bytes |
| Total free arena | 159,392 bytes | 164,512 bytes |
| Largest free arena block | 155,152 bytes | 160,272 bytes |
| DSP area used | 206,336 bytes | 206,336 bytes |

The additional 16 bytes during upload are the second arena header. The
registered test verifies the resident total against the public CAPACITY
reply and checks the MODULES row. Host tests exercise both allocation
refusals, cancellation before handoff, and confirmed release of the
scratch. The paired measurement ran on the emulator.
