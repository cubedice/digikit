# 403. CANOPY track admission in SRC

When a published CANOPY track has no SRC owner and all four slots are
occupied by lower tracks, SRC shows **CANOPY FULL** and the owners in
track order. TUNE and LEV keep their stock positions, and the header
identifies the selected machine as CANOPY.

During a queued pattern change or a Sound load, the retained slot map
may still belong to the outgoing pattern or Sound. SRC shows **LOADING**
while ownership settles. A confirmed failed session for a previously
published CANOPY row shows **LINK LOST**. Before publication the stock
view cannot identify CANOPY from its machine type.

## DTII emulator [D]

The registered track-switch test filled the slots with tracks 1, 5, 11
and 12. Track 13 showed those owners and had no custom SRC edit token.
Changing track 11 to stock MIDI cleared the status on that track and
allowed track 13 to take the freed slot. Its CANOPY controls returned
and the DSP sent fresh status for track 13. The test also exercised
normal track switches between two admitted tracks without a fault toast.
