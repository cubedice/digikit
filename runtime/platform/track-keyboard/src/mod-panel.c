/* TRK + MOD. The top and bottom halves correspond to the two encoder rows. */
#include "mod-lanes.h"
#include "motion.h"
#include "dk_fw_draw.h"
#include "dk_fw_text.h"
#ifdef __m68k__
#pragma GCC optimize("no-jump-tables")
#endif

static void cell(uint8_t *b, uint8_t *font, int k, const char *name, const char *format, int value)
{
    int x = 16 + 32 * (k % 4), y = k < 4 ? 43 : 12;
    dk_fw_text_draw_box(b, font, x, y, 1, 0, 0, format, value);
    dk_fw_text_draw_box(b, font, x, y - 8, 1, 0, 0, "%s", name);
}

static void text(uint8_t *b, uint8_t *font, int k, const char *name, const char *value)
{
    int x = 16 + 32 * (k % 4), y = k < 4 ? 43 : 12;
    dk_fw_text_draw_box(b, font, x, y, 1, 0, 0, "%s", value);
    dk_fw_text_draw_box(b, font, x, y - 8, 1, 0, 0, "%s", name);
}

static void draw_motion(uint8_t *b, uint8_t *font, unsigned track)
{
    const MotionPanel *p = motion_panel();
    const Motion *m = &p->draft;
    unsigned id = sc_id(track, m->key);
    const ScDef *d = sc_def(id);
    dk_fw_text_draw_box(b, font, 19, 57, 0, 0, 0, "MOTION %d/3", p->lane);
    const char *hint = p->notice                 ? p->notice
                       : p->state == MOTION_TAKE ? "REC  H CANCEL"
                       : sc_limited()            ? "CANOPY LIMIT"
                       : sc_read(id) < 0         ? "NO DEST"
                       : p->dirty                ? "YES TO KEEP"
                                                 : "H REC  G CLR";
    dk_fw_text_draw_box(b, font, 126, 57, 2, 0, 0, "%s", hint);
    text(b, font, 0, "MODE",
         p->state == MOTION_ARMED  ? "ARM"
         : p->state == MOTION_TAKE ? "REC"
         : m->enabled              ? "ON"
                                   : "OFF");
    cell(b, font, 1, "LEN", "%d", m->steps);
    text(b, font, 2, "PAGE", d ? sc_title(d->page) : "-");
    text(b, font, 3, "DEST", d ? d->label : "-");
    text(b, font, 4, "CURV", m->slide ? "SLIDE" : "STEP");
    cell(b, font, 5, "DEP", "%d", m->depth);
    cell(b, font, 6, "PNT", "%d", 1 + (p->state == MOTION_TAKE ? p->play : p->edit));
    cell(b, font, 7, "VAL", "%d", p->value);
    unsigned count = motion_count(m->steps);
    for (unsigned i = 0; i < count; i++) {
        int x = i * 128 / count, last = (i + 1) * 128 / count - 1;
        int top = 26 + motion_point(i) * 6 / 127;
        dk_fw_draw_fill_rect(b, x, top < 26 ? top : 26, last, top > 26 ? top : 26, 1);
    }
    if (p->running && (m->enabled || p->state == MOTION_TAKE)) {
        int x = p->play * 128 / count;
        if (x < 128)
            dk_fw_draw_fill_rect(b, x, 20, x, 32, -1);
    }
    if (p->state != MOTION_TAKE)
        dk_fw_draw_fill_rect(b, p->edit * 128 / count, 18, (p->edit + 1) * 128 / count - 1, 19, 1);
}

void mod_draw(uint8_t *b, uint8_t *font)
{
    const ModPanel *p = mod_panel();
    const Follow *r = &p->draft;
    unsigned id = sc_id(p->track, r->key);
    const ScDef *d = sc_def(id);
    dk_fw_draw_fill_rect(b, 0, 0, 127, 63, 0);
    dk_fw_text_draw_box(b, font, 1, 57, 0, 0, 0, "T%02d", 1 + p->track);
    dk_fw_draw_fill_rect(b, 0, 54, 15, 63, -1);
    dk_fw_draw_fill_rect(b, 0, 53, 127, 53, 1);
    if (motion_panel()->lane) {
        draw_motion(b, font, p->track);
        return;
    }
    dk_fw_text_draw_box(b, font, 19, 57, 0, 0, 0, "FOLLOW");
    dk_fw_text_draw_box(b, font, 126, 57, 2, 0, 0, "%s",
                        p->dirty ? "YES KEEP  NO UNDO" : "PAGE MOTION");
    text(b, font, 0, "MODE", r->enabled ? "ON" : "OFF");
    cell(b, font, 1, "FROM", "T%02d", r->source + 1);
    text(b, font, 2, "PAGE", d ? sc_title(d->page) : "-");
    text(b, font, 3, "DEST", d ? d->label : "-");
    cell(b, font, 4, "ATK", "%dms", mod_ms(r->attack));
    cell(b, font, 5, "REL", "%dms", mod_ms(r->release));
    cell(b, font, 6, "GAIN", "%dx", r->gain);
    cell(b, font, 7, "DEP", r->depth > 0 ? "+%d" : "%d", r->depth);
    const char *notice = p->notice         ? p->notice
                         : sc_limited()    ? "CANOPY LIMIT"
                         : sc_read(id) < 0 ? "DEST UNAVAILABLE"
                                           : NULL;
    if (notice)
        dk_fw_text_draw_box(b, font, 64, 25, 1, 0, 0, "%s", notice);
    else {
        dk_fw_draw_rect(b, 2, 24, 125, 30, 1);
        if (p->meter)
            dk_fw_draw_fill_rect(b, 4, 26, 3 + (120 * p->meter + 99) / 100, 28, 1);
    }
}
