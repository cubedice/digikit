/* core/rattle, ColdFire: the seven controls of the RATTLE view (docs/plans/rattle-track-fx.md, "Track FX and detail controls").
 *
 * A control is a cell of the detail view, A to H (G has none), and RAT is also cell H of the Track FX extension page. This file is
 * the model the view draws and turns (ui.c): the labels, the ranges, the defaults, a turn of an encoder and the text of a value. No
 * firmware here, so the host tests compile it (tests/cf.test.ts). */
#include "rattle.h"

#ifdef __m68k__
/* a switch's jump table would land in the code, which the object's instruction check refuses */
#pragma GCC optimize("no-jump-tables")
#endif

/* The cells of the view, A to H. */
static const RattleControl rt_controls[RATTLE_CONTROLS] = {
    {"DRIVE", 0, 127, 40, RATTLE_KNOB},   /* A */
    {"TONE", 0, 127, 64, RATTLE_KNOB},    /* B */
    {"SAG", 0, 127, 20, RATTLE_KNOB},     /* C */
    {"CAB", 0, 2, 1, RATTLE_CHOICE},      /* D: OPEN, BOX, RADIO */
    {"OUT", -18, 6, 0, RATTLE_KNOB},      /* E: dB */
    {"ROUT", 0, 1, 0, RATTLE_CHOICE},     /* F: PRE, POST */
    {"", 0, 0, 0, RATTLE_NONE},           /* G */
    {RATTLE_CODE, 0, 127, 0, RATTLE_KNOB} /* H */
};

const RattleControl *rattle_control(u32 cell)
{
    return cell < RATTLE_CONTROLS ? &rt_controls[cell] : &rt_controls[RATTLE_CELL_NONE];
}

void rattle_defaults(RattleSettings *s, u32 pattern)
{
    s->drive = (u8)rt_controls[RATTLE_CELL_DRIVE].initial;
    s->tone = (u8)rt_controls[RATTLE_CELL_TONE].initial;
    s->sag = (u8)rt_controls[RATTLE_CELL_SAG].initial;
    s->cab = (u8)rt_controls[RATTLE_CELL_CAB].initial;
    s->out = (s8)rt_controls[RATTLE_CELL_OUT].initial;
    s->rout = (u8)rt_controls[RATTLE_CELL_ROUT].initial;
    s->rat = (u8)rt_controls[RATTLE_CELL_RAT].initial;
    s->flags = RATTLE_ON;
    s->pattern = (u8)pattern;
}

int rattle_get(const RattleSettings *s, u32 cell)
{
    switch (cell) {
    case RATTLE_CELL_DRIVE:
        return s->drive;
    case RATTLE_CELL_TONE:
        return s->tone;
    case RATTLE_CELL_SAG:
        return s->sag;
    case RATTLE_CELL_CAB:
        return s->cab;
    case RATTLE_CELL_OUT:
        return s->out;
    case RATTLE_CELL_ROUT:
        return s->rout;
    case RATTLE_CELL_RAT:
        return s->rat;
    default:
        return 0;
    }
}

int rattle_put(RattleSettings *s, u32 cell, int value)
{
    const RattleControl *c = rattle_control(cell);
    if (c->kind == RATTLE_NONE)
        return 0;
    if (value < c->low)
        value = c->low;
    if (value > c->high)
        value = c->high;
    switch (cell) {
    case RATTLE_CELL_DRIVE:
        s->drive = (u8)value;
        break;
    case RATTLE_CELL_TONE:
        s->tone = (u8)value;
        break;
    case RATTLE_CELL_SAG:
        s->sag = (u8)value;
        break;
    case RATTLE_CELL_CAB:
        s->cab = (u8)value;
        break;
    case RATTLE_CELL_OUT:
        s->out = (s8)value;
        break;
    case RATTLE_CELL_ROUT:
        s->rout = (u8)value;
        break;
    default:
        s->rat = (u8)value;
        break;
    }
    return value;
}

int rattle_turn(u32 cell, int value, int steps)
{
    const RattleControl *c = rattle_control(cell);
    if (c->kind == RATTLE_NONE)
        return value;
    /* a choice moves one step at a time, however fast the encoder turned */
    if (c->kind == RATTLE_CHOICE)
        steps = steps > 0 ? 1 : steps < 0 ? -1 : 0;
    value += steps;
    if (value < c->low)
        value = c->low;
    if (value > c->high)
        value = c->high;
    return value;
}

static char *decimal(char *out, int value)
{
    unsigned v;
    if (value < 0) {
        *out++ = '-';
        v = (unsigned)-value;
    } else {
        v = (unsigned)value;
    }
    if (v >= 100)
        *out++ = (char)('0' + v / 100);
    if (v >= 10)
        *out++ = (char)('0' + v / 10 % 10);
    *out++ = (char)('0' + v % 10);
    return out;
}

char *rattle_text(char *out, u32 cell, int value)
{
    static const char *const cabs[] = {"OPEN", "BOX", "RADIO"};
    const char *word = 0;
    if (cell == RATTLE_CELL_CAB)
        word = cabs[value < 0 || value > 2 ? 1 : value];
    else if (cell == RATTLE_CELL_ROUT)
        word = value ? "POST" : "PRE";
    if (word) {
        while (*word)
            *out++ = *word++;
    } else {
        if (cell == RATTLE_CELL_OUT && value > 0)
            *out++ = '+';
        out = decimal(out, value);
    }
    *out = 0;
    return out;
}
