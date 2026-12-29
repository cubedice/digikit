#ifndef TK_SCENES_CATALOG_H
#define TK_SCENES_CATALOG_H
#include "scenes-model.h"

/* The codec uses the track number in the high byte, zero for the global
 * effects. Keep the original 34 SCN1 IDs as aliases, including in RAM.
 * All other low bytes are persistent IDs, independent of page order. */
enum {
    SC_LEVEL = 70,
    SC_Q,
    SC_LPF,
    SC_GAIN,
    SC_FEEDBACK,
    SC_FILTER_TYPE,
    SC_SLICE_LEN,
    SC_CAN = 100,
    SC_RAT = 150,
    SC_TAPE = 160,
    SC_PRISM = 170,
    SC_LOOP = 180,
    SC_BUS = 181, /* plus Fx mirror 25..69 */
};
enum { SC_SEND_KEY = 96, SC_MIX_KEY };
typedef struct {
    uint8_t key, page, knob;
    char label[5];
} ScDef;
const ScDef *sc_def(unsigned id);
/* Pick one compatible destination in panel order. */
unsigned sc_select(unsigned track, unsigned key, bool by_page, int delta);
unsigned sc_at(unsigned track, unsigned page, unsigned knob);
unsigned sc_id(unsigned track, unsigned key);
unsigned sc_owner(unsigned id);
const char *sc_title(unsigned page);
unsigned sc_page_key(unsigned page);
unsigned sc_next_page(const Scenes *s, unsigned key);
unsigned sc_cell(const Scenes *s, unsigned knob);
void sc_candidates(Scenes *s);
unsigned sc_high(unsigned key);
int sc_read(unsigned id);
void sc_send(const ScValues *v);
enum { MOD_CAP = 16 * 4 };
typedef struct {
    unsigned n;
    ScLock locks[MOD_CAP];
} ModValues;
void sc_modulate(const ModValues *v);
bool sc_limited(void);
#endif
