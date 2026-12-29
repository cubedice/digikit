#ifndef TK_MOD_LANES_H
#define TK_MOD_LANES_H
#include "scenes-catalog.h"
typedef struct {
    uint8_t enabled, source, key, attack, release, gain;
    int8_t depth;
} Follow;
typedef struct {
    bool open, dirty;
    uint8_t track, pattern, meter;
    Follow draft;
    const char *notice;
} ModPanel;
bool mod_tick(void);
void mod_open(unsigned track);
void mod_close(void);
bool mod_key(unsigned key, bool func);
void mod_turn(unsigned knob, int delta);
void mod_draw(uint8_t *bitmap, uint8_t *font);
const ModPanel *mod_panel(void);
unsigned mod_ms(unsigned knob);
#endif
