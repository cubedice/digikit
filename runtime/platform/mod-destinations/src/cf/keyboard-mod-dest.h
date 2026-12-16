#ifndef DK_KEYBOARD_MOD_DEST_H
#define DK_KEYBOARD_MOD_DEST_H

/* Native selectors keep None in the high byte. The low byte names the
 * keyboard route without borrowing a stock or CANOPY parameter mirror.
 * Leave 0x00a9 (former Tonnetz) reserved. Old Sounds keep that byte
 * through track-mod-save.s but play and display it as stock None. */
#define TK_MOD_DEST_CHORD_MEMORY 0x00a7
#define TK_MOD_DEST_KEY 0x00a8
#define TK_MOD_DEST_ARP_PATTERN 0x00aa

#endif
