#ifndef TK_MOTION_H
#define TK_MOTION_H
#include "scenes-catalog.h"
enum { MOTION_LANES = 3, MOTION_POINTS = 128 };
enum { MOTION_IDLE, MOTION_ARMED, MOTION_TAKE, MOTION_ERASE };
typedef struct {
    unsigned char key, steps, enabled, slide;
    int8_t depth, data[MOTION_POINTS];
} Motion;
typedef struct {
    Motion draft;
    unsigned char lane, state, edit, play;
    bool dirty, running, missing;
    int8_t value;
    const char *notice;
} MotionPanel;
/* One pattern at a time. The transport is sampled once per UI pass. */
void motion_bind(uint32_t epoch, unsigned pattern);
void motion_page(unsigned track, unsigned lane);
const MotionPanel *motion_panel(void);
bool motion_tick(ModValues *out);
void motion_turn(unsigned knob, int amount);
void motion_key(unsigned key);
unsigned motion_count(unsigned steps);
int motion_point(unsigned index);
#endif
