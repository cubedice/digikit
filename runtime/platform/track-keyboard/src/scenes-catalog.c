/* One description drives the picker, the eight cells, the inspector and
 * the saved-address validator. Aliases on one knob are mutually exclusive
 * by machine/voice. A different engine must never reinterpret a lock. */
#include "scenes-catalog.h"
#include <dk/shared/keys.h>
#include <stddef.h>

static const struct {
    uint8_t key;
    char title[9];
} pages[SC_PAGES] = {
    [SC_VOICE] = {DK_KEY_SRC, "VOICE"},
    [SC_DETAIL] = {DK_KEY_SRC, "DETAIL"},
    [SC_ENV] = {DK_KEY_SRC, "ENV"},
    [SC_SAMPLE] = {DK_KEY_SRC, "SRC"},
    [SC_RELAY] = {DK_KEY_SRC, "RELAY"},
    [SC_SETUP] = {DK_KEY_SRC, "SETUP"},
    [SC_FILTER] = {DK_KEY_FLTR, "FLTR"},
    [SC_WIDTH] = {DK_KEY_FLTR, "BASE"},
    [SC_AMP] = {DK_KEY_AMP, "AMP"},
    [SC_TRACK_FX] = {DK_KEY_FX, "FX"},
    [SC_RATTLE] = {DK_KEY_FX, "RATTLE"},
    [SC_MOD1] = {DK_KEY_MOD, "LFO 1"},
    [SC_MOD2] = {DK_KEY_MOD, "LFO 2"},
    [SC_MOD3] = {DK_KEY_MOD, "LFO 3"},
    [SC_PHRASE] = {SC_SEND_KEY, "PRISM"},
    [SC_CHORUS] = {SC_SEND_KEY, "CHORUS"},
    [SC_DELAY] = {SC_SEND_KEY, "DELAY"},
    [SC_REVERB] = {SC_SEND_KEY, "REVERB"},
    [SC_OVERLOOP] = {SC_SEND_KEY, "OVERLOOP"},
    [SC_MIX] = {SC_MIX_KEY, "MIX"},
    [SC_INPUT] = {SC_MIX_KEY, "INPUT"},
    [SC_SEND] = {SC_MIX_KEY, "IN SEND"},
    [SC_MASTER] = {SC_MIX_KEY, "MASTER"},
};

#define C(id, page, knob, label) {SC_CAN + id, SC_##page, knob, label}
#define F(idx, page, knob, label) {SC_BUS + idx, SC_##page, knob, label}
#define M(lane, k)                                                                                 \
    {k + 1, lane, 0, "SPD"}, {k + 3, lane, 2, "FADE"}, {k + 6, lane, 5, "SPH"},                    \
        {k + 8, lane, 7, "DEP"}
static const ScDef controls[] = {
    /* CANOPY IDs are the native MOD catalog IDs. The two legacy controls
     * remain first in the picker. Ratio lists and clock divisions are discrete. */
    C(7, DETAIL, 1, "FOLD"),
    C(2, VOICE, 7, "DRFT"),
    C(1, VOICE, 1, "COLR"),
    C(11, VOICE, 1, "POS"),
    C(12, VOICE, 2, "SCAN"),
    C(13, VOICE, 3, "RATE"),
    C(22, VOICE, 2, "BAL"),
    C(25, VOICE, 5, "FDBK"),
    C(32, VOICE, 1, "SYNC"),
    C(35, VOICE, 4, "CPW"),
    C(34, VOICE, 5, "SPW"),
    C(36, VOICE, 6, "CTUN"),
    C(15, ENV, 0, "ATK"),
    C(16, ENV, 1, "REL"),
    C(14, ENV, 3, "PENV"),
    C(18, ENV, 4, "FM"),
    C(17, ENV, 6, "VEL"),
    C(20, ENV, 7, "FENV"),
    C(27, ENV, 0, "ATK"),
    C(28, ENV, 1, "DEC"),
    C(29, ENV, 2, "SUS"),
    C(30, ENV, 3, "REL"),
    C(21, ENV, 4, "DPTH"),
    C(26, ENV, 5, "ENV"),
    C(31, ENV, 6, "VEL"),
    C(33, ENV, 5, "WIND"),
    C(8, DETAIL, 2, "BIA1"),
    C(9, DETAIL, 3, "BIA2"),
    C(10, DETAIL, 4, "BIA3"),
    C(3, DETAIL, 6, "MIX"),
    {25, SC_SAMPLE, 0, "TUNE"},
    {27, SC_SAMPLE, 2, "XFAD"},
    {31, SC_SAMPLE, 4, "STRT"},
    {32, SC_SAMPLE, 5, "LEN"},
    {33, SC_SAMPLE, 6, "LOOP"},
    {34, SC_SAMPLE, 7, "LEV"},
    {SC_SLICE_LEN, SC_SAMPLE, 5, "LEN"},
    {SC_TAPE, SC_RELAY, 1, "RATE"},
    {SC_TAPE + 1, SC_RELAY, 3, "FDBK"},
    {SC_TAPE + 2, SC_RELAY, 7, "MIX"},
    {SC_TAPE + 3, SC_SETUP, 0, "GAIN"},
    {SC_TAPE + 4, SC_SETUP, 3, "TONE"},
    {40, SC_FILTER, 0, "ATK"},
    {41, SC_FILTER, 1, "DEC"},
    {42, SC_FILTER, 2, "SUS"},
    {43, SC_FILTER, 3, "REL"},
    {36, SC_FILTER, 4, "FREQ"},
    {37, SC_FILTER, 5, "RESO"},
    {SC_GAIN, SC_FILTER, 5, "GAIN"},
    {SC_FEEDBACK, SC_FILTER, 5, "FDBK"},
    {SC_Q, SC_FILTER, 6, "Q"},
    {SC_LPF, SC_FILTER, 6, "LPF"},
    {SC_FILTER_TYPE, SC_FILTER, 6, "TYPE"},
    {38, SC_FILTER, 7, "ENV"},
    {45, SC_WIDTH, 0, "BASE"},
    {46, SC_WIDTH, 1, "WDTH"},
    {39, SC_WIDTH, 4, "DEL"},
    {48, SC_WIDTH, 5, "KEYT"},
    {50, SC_AMP, 0, "ATK"},
    {51, SC_AMP, 1, "HOLD"},
    {52, SC_AMP, 2, "DEC"},
    {53, SC_AMP, 2, "SUS"},
    {54, SC_AMP, 3, "REL"},
    {49, SC_AMP, 4, "DEL"},
    {58, SC_AMP, 6, "PAN"},
    {59, SC_AMP, 7, "VOL"},
    {64, SC_TRACK_FX, 0, "BR"},
    {67, SC_TRACK_FX, 1, "OVER"},
    {65, SC_TRACK_FX, 2, "SRR"},
    {55, SC_TRACK_FX, 4, "DEL"},
    {56, SC_TRACK_FX, 5, "REV"},
    {57, SC_TRACK_FX, 6, "CHR"},
    {SC_RAT, SC_RATTLE, 0, "DRIV"},
    {SC_RAT + 1, SC_RATTLE, 1, "TONE"},
    {SC_RAT + 2, SC_RATTLE, 2, "SAG"},
    {SC_RAT + 4, SC_RATTLE, 4, "OUT"},
    {SC_RAT + 7, SC_RATTLE, 7, "RAT"},
    M(SC_MOD1, 0),
    M(SC_MOD2, 8),
    M(SC_MOD3, 16),
    {SC_LEVEL, SC_MIX, 0, "LVL"},
    {SC_PRISM + 2, SC_PHRASE, 4, "HALO"},
    {SC_PRISM + 3, SC_PHRASE, 3, "COLR"},
    {SC_PRISM + 4, SC_PHRASE, 1, "RATE"},
    {SC_PRISM + 5, SC_PHRASE, 2, "RPTS"},
    {SC_PRISM + 6, SC_PHRASE, 5, "SKEW"},
    {SC_PRISM + 7, SC_PHRASE, 7, "MIX"},
    {SC_LOOP, SC_OVERLOOP, 0, "XFAD"},
    F(25, CHORUS, 0, "DPTH"),
    F(26, CHORUS, 1, "SPD"),
    F(27, CHORUS, 2, "HPF"),
    F(28, CHORUS, 3, "WDTH"),
    F(29, CHORUS, 4, "DEL"),
    F(30, CHORUS, 5, "REV"),
    F(31, CHORUS, 7, "VOL"),
    F(32, DELAY, 0, "TIME"),
    F(34, DELAY, 2, "WID"),
    F(35, DELAY, 3, "FDBK"),
    F(36, DELAY, 4, "HPF"),
    F(37, DELAY, 5, "LPF"),
    F(38, DELAY, 6, "REV"),
    F(39, DELAY, 7, "VOL"),
    F(41, REVERB, 0, "PRE"),
    F(42, REVERB, 1, "DEC"),
    F(43, REVERB, 2, "FREQ"),
    F(44, REVERB, 3, "GAIN"),
    F(45, REVERB, 4, "HPF"),
    F(46, REVERB, 5, "LPF"),
    F(47, REVERB, 7, "VOL"),
    F(49, INPUT, 0, "IN L"),
    F(50, INPUT, 1, "IN R"),
    F(51, INPUT, 2, "LPAN"),
    F(52, INPUT, 3, "RPAN"),
    F(53, SEND, 0, "LCHR"),
    F(54, SEND, 1, "RCHR"),
    F(55, SEND, 2, "LDEL"),
    F(56, SEND, 3, "RDEL"),
    F(57, SEND, 4, "LREV"),
    F(58, SEND, 5, "RREV"),
    F(60, MASTER, 0, "THR"),
    F(61, MASTER, 1, "ATK"),
    F(62, MASTER, 2, "REL"),
    F(63, MASTER, 3, "MUP"),
    F(66, MASTER, 6, "SCF"),
    F(67, MASTER, 7, "MIX"),
    F(68, MIX, 6, "MOVD"),
    F(69, MIX, 7, "PTNV"),
};
#undef C
#undef F
#undef M

enum { COUNT = sizeof controls / sizeof *controls };
_Static_assert(COUNT + SC_LOCKS <= SC_ROWS, "selected track and global controls plus draft");

unsigned sc_id(unsigned track, unsigned key)
{
    if (key == SC_CAN + 7 || key == SC_CAN + 2)
        return track * 2 + (key == SC_CAN + 2);
    if (key == SC_PRISM + 2 || key == SC_PRISM + 3)
        return SC_FX + key - SC_PRISM - 2;
    return key >= SC_PRISM ? key : ((track + 1) << 8) | key;
}

unsigned sc_owner(unsigned id)
{
    return id < SC_FX ? id / 2 : id < 256 ? 16 : (id >> 8) - 1;
}

const ScDef *sc_def(unsigned id)
{
    unsigned track = sc_owner(id);
    if (track > 16)
        return NULL;
    unsigned k = id < SC_FX       ? SC_CAN + (id & 1 ? 2 : 7)
                 : id < SC_LEGACY ? SC_PRISM + 2 + id - SC_FX
                                  : id & 255;
    if ((track == 16) != (k >= SC_PRISM) || sc_id(track, k) != id)
        return NULL;
    // Only the UI calls this lookup. Keep IDs independent of the display order.
    static uint8_t index[256];
    if (!index[SC_CAN + 7])
        for (unsigned i = 0; i < COUNT; i++)
            index[controls[i].key] = i + 1;
    return index[k] ? controls + index[k] - 1 : NULL;
}

const char *sc_title(unsigned page)
{
    return page < SC_PAGES ? pages[page].title : "";
}
unsigned sc_page_key(unsigned page)
{
    return page < SC_PAGES ? pages[page].key : 0;
}

void sc_candidates(Scenes *s)
{
    ScenePanel *p = &s->panel;
    unsigned used = p->count;
    bool canopy = sc_read(sc_id(p->track, SC_CAN + 2)) >= 0;
    bool sync = canopy && sc_read(sc_id(p->track, SC_CAN + 32)) >= 0;
    for (unsigned i = 0; i < SC_PAGES; i++)
        for (unsigned j = 0; j < 8; j++)
            s->cells[i][j] = SC_NONE;
    for (unsigned i = 0; i < COUNT; i++) {
        const ScDef *d = &controls[i];
        unsigned id = sc_id(p->track, d->key);
        unsigned j = 0;
        while (j < used && s->list[j].id != id)
            j++;
        int base = j == used ? sc_read(id) : s->list[j].base;
        if (base < 0 || base > 127)
            continue;
        if (j == used)
            s->list[p->count++] = (ScEntry){.id = id, .base = base};
        unsigned page = d->page, knob = d->knob;
        if (page == SC_SAMPLE && canopy)
            page = SC_DETAIL;
        if (d->key == SC_CAN + 26 && sync)
            knob = 4;
        if (d->key == 52 && sc_read(sc_id(p->track, 53)) >= 0)
            knob = 1;
        s->cells[page][knob] = id;
    }
}

unsigned sc_at(unsigned track, unsigned page, unsigned knob)
{
    for (unsigned i = 0; i < COUNT; i++) {
        const ScDef *d = &controls[i];
        if (d->page == page && d->knob == knob && sc_read(sc_id(track, d->key)) >= 0)
            return d->key;
    }
    return 0;
}

unsigned sc_select(unsigned track, unsigned key, bool by_page, int delta)
{
    const ScDef *d = sc_def(sc_id(track, key));
    int step = delta < 0 ? -1 : 1;
    unsigned page = d ? d->page : SC_FILTER, knob = d ? d->knob : 4;
    unsigned count = delta < 0 ? -delta : delta;
    if (count > 8)
        count = 8;
    for (unsigned n = 0; n < count; n++) {
        for (int j = 0; j < (by_page ? SC_PAGES : 8); j++) {
            if (by_page)
                page = (page + SC_PAGES + step) % SC_PAGES;
            else
                knob = (knob + 8 + step) % 8;
            unsigned found = 0;
            if (by_page) {
                for (knob = 0; knob < 8 && !found; knob++)
                    found = sc_at(track, page, knob);
            } else
                found = sc_at(track, page, knob);
            if (found) {
                key = found;
                break;
            }
        }
    }
    return key;
}

unsigned sc_cell(const Scenes *s, unsigned knob)
{
    return s->cells[s->panel.page][knob];
}

unsigned sc_next_page(const Scenes *s, unsigned key)
{
    const ScenePanel *p = &s->panel;
    unsigned first = p->mode == SC_PAGE && sc_page_key(p->page) == key ? p->page + 1 : 0;
    for (unsigned i = 0; i < SC_PAGES; i++) {
        unsigned page = (first + i) % SC_PAGES;
        if (sc_page_key(page) == key)
            for (unsigned k = 0; k < 8; k++)
                if (s->cells[page][k] != SC_NONE)
                    return page;
    }
    return SC_NONE;
}
