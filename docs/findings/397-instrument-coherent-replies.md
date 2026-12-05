# 397. Coherent instrument replies on the alternating DTII records

## Captured failures [D]

The release and active-DSP images reproduced the CANOPY dropout with the [watchdog deadline fix](396-canopy-heartbeat-deadline.md) installed. The two optimized runs showed an ordinary PLAY header and registry body followed by the clock word, fault word and detail revision from a CANOPY STATUS packet. A clean release boot showed a STATUS header with a PLAY token, phase and generation in its last body rows. All three replies failed their full-frame checksum. The instrument heartbeat advanced 899 or 900 blocks between the last valid reply and the failed watchdog tick. Stock DSP timing kept advancing. The traces show a mixed receive record. The exact copy stage and maximum skew are open.

## Publisher [D]

The existing DSP tail copies one private 16-word mailbox to the alternating stock reply records. The instrument publisher now seals one frame and holds all its words for four physical DSP blocks. It increments its physical clock every block and takes a new wire heartbeat only on publication. If the words in a sampled record span at most three consecutive physical blocks, the final two slots in each four-block group can both carry the same whole frame. A reader of either alternating parity then sees at least one coherent copy. ColdFire still requires the complete checksum, bound session and forward heartbeat. A duplicate checksum-valid copy cannot advance the deadline or acknowledge another packet.

Three eligible snapshots cycle through ACK, STATUS, STATUS. This publishes an ordinary ACK at least once per 12 physical blocks while status is eligible. Its 4/8-block STATUS interval samples both halves of the existing CANOPY producer's eight-block fast/detail slots. The first eligible frame and every frame with unavailable status stay on the ordinary path. The format and the CANOPY producer remain compatible with existing module and service files.

## Verification [D]

The real SHARC publisher regression covers split PLAY/STATUS, STATUS/PLAY and same-kind frames, fixed word boundaries, zero to two blocks of skew, both receive parities and heartbeat wrap. A cadence regression checks every CANOPY cursor phase, starts detail assembly only after FAST, and verifies all 11 fragments arrive within the existing 150 ms timeout in the model. The two regressions fail on the previous publisher. All 165 targeted ColdFire/SHARC component tests passed with the new publisher. The changed-file gate passed four unit and static tasks with zero preflight problems across 41 halves. All 11 primary emulator smoke tasks passed. The exact release build with this DSP object booted in the coupled DTII emulator with all seven modules and five services using the existing instrument service and system package.

## Physical replay [D]

The freshly booted `159a5720ff327581` image ran the four-track FM workload in disposable pattern A16 for 150 seconds (30 cycles of 32 steps at 96 BPM). CANOPY's settings, native trigs and LFO pages matched the failed benchmark. PRISM used the same requested settings, RELAY was stopped with an empty tape, and RATTLE used RAT 23 on track 14 compared with 22 in the failed run. All four CANOPY tracks were admitted in all 1,103 samples and after STOP. The watchdog captured no faults. The highest sampled receive age was 24 ColdFire blocks. All sampled one-second health windows held 1,500 timing reports. The largest observed window peak was 628,590 cycles per block, against a block budget of about 666,667.

With CANOPY's SRC page selected and the transport stopped, a FOLD edit on scratch track 12 changed the confirmed DSP value from 110 to 94, then back to 110. Each edit received matching FAST and assembled DETAIL messages with an advanced control revision. This checks real control confirmation separately from the playback stress, during which the RELAY page was selected.

The new image stayed installed. The original PRISM values and saved A02 pattern were restored and verified, including both CANOPY admissions. The scratch slot was empty afterward.
