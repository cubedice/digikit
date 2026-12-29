/* SCENES owns the full opaque view. Firmware coordinates count up from the bottom.
 * Use only the latched control values. Looking at the sounding voice here would
 * make every step lock or LFO repaint the panel. */
#include "scenes-catalog.h"

#include "dk_fw_draw.h"
#include "dk_fw_text.h"

#ifdef __m68k__
#pragma GCC optimize("no-jump-tables")
#endif

static const char *parameter(unsigned id)
{
    const ScDef *d = sc_def(id);
    return d ? d->label : "-";
}

static void label(uint8_t *b, uint8_t *font, int x, int y, unsigned id)
{
    const ScDef *item = sc_def(id);
    if (item && item->page >= SC_MOD1 && item->page <= SC_MOD3) {
        const char *param = item->knob == 2 ? "FAD" : parameter(id);
        dk_fw_text_draw_box(b, font, x, y, 0, 0, 0, "T%02d %d%s", 1 + (int)sc_owner(id),
                            item->page - SC_MOD1 + 1, param);
    } else if (sc_owner(id) < 16)
        dk_fw_text_draw_box(b, font, x, y, 0, 0, 0, "T%02d %s", 1 + (int)sc_owner(id),
                            parameter(id));
    else {
        const ScDef *d = sc_def(id);
        const char *prefix = !d                                          ? "FX"
                             : d->page == SC_CHORUS                      ? "CHR"
                             : d->page == SC_DELAY                       ? "DEL"
                             : d->page == SC_REVERB                      ? "REV"
                             : d->page == SC_MASTER                      ? "MST"
                             : d->page == SC_INPUT || d->page == SC_SEND ? "IN "
                             : d->page == SC_MIX                         ? "MIX"
                             : d->page == SC_OVERLOOP                    ? "OVL"
                                                                         : "FX ";
        dk_fw_text_draw_box(b, font, x, y, 0, 0, 0, "%s %s", prefix, parameter(id));
    }
}

static void hint(uint8_t *b, uint8_t *font, const char *s)
{
    dk_fw_text_draw_box(b, font, 64, 2, 1, 0, 0, "%s", s);
    dk_fw_draw_fill_rect(b, 0, 0, 127, 8, -1);
}

static void endpoint(uint8_t *b, uint8_t *font, unsigned side, int slot, const char *name)
{
    int x = side ? 123 : 4;
    dk_fw_text_draw_box(b, font, x, 45, 1, 0, 0, side ? "B" : "A");
    dk_fw_draw_fill_rect(b, x - 4, 43, x + 4, 51, -1);
    x = side ? 116 : 12;
    if (!slot)
        dk_fw_text_draw_box(b, font, x, 45, side * 2, 0, 0, "LIVE");
    else
        dk_fw_text_draw_box(b, font, x, 45, side * 2, 0, 0, "%02d %s", slot, name);
}

static void performance(const ScenePanel *p, uint8_t *b, uint8_t *font)
{
    if (p->punch)
        dk_fw_text_draw_box(b, font, 21, 57, 0, 0, 0, "PUNCH %02d %s", p->punch, p->name);
    else if (p->bypass)
        dk_fw_text_draw_box(b, font, 21, 57, 0, 0, 0, "LIVE DOWN RESUME");
    else
        dk_fw_text_draw_box(b, font, 21, 57, 0, 0, 0, "SCENES");
    if (!p->punch)
        dk_fw_text_draw_box(b, font, 126, 57, 2, 0, 0, "%d%% B", p->mix);
    endpoint(b, font, 0, p->a, p->left);
    endpoint(b, font, 1, p->b, p->right);

    /* The hollow thumb is where release (or resume) will land. */
    dk_fw_draw_fill_rect(b, 4, 34, 123, 35, 1);
    for (int i = 0; i <= 8; ++i) {
        int x = 4 + (119 * i + 4) / 8;
        dk_fw_draw_fill_rect(b, x, i % 4 ? 34 : 31, x, 38, 1);
    }
    int x = 4 + (119 * p->mix + 50) / 100;
    dk_fw_draw_fill_rect(b, x - 4, 30, x + 4, 40, 0);
    dk_fw_draw_fill_rect(b, x - 3, 30, x + 3, 40, 1);
    int half = p->punch || p->bypass ? 2 : 0;
    dk_fw_draw_fill_rect(b, x - half, 31, x + half, 39, 0);

    if (!p->count) {
        dk_fw_text_draw_box(b, font, 64, 17, 1, 0, 0, "LIVE PATTERN");
        hint(b, font, "YES EDIT SCENE");
        return;
    }
    for (unsigned i = 0; i < 3 && i < p->count; ++i) {
        const SceneRow *r = &p->rows[i];
        int y = 22 - (int)i * 10;
        label(b, font, 1, y, r->id);
        if (r->value == SC_NONE) {
            dk_fw_text_draw_box(b, font, 126, y, 2, 0, 0, "MISSING");
            continue;
        }
        dk_fw_draw_fill_rect(b, 43, y + 2, 106, y + 2, 1);
        if (r->value)
            dk_fw_draw_fill_rect(b, 43, y, 43 + (r->value - 1) / 2, y + 4, 1);
        dk_fw_text_draw_box(b, font, 126, y, 2, 0, 0, "%d", r->value);
    }
    if (p->count < 3)
        hint(b, font, "< A  B >   UP LOCKS   YES EDIT");
    else if (p->count > 3 && !p->punch && !p->bypass)
        dk_fw_text_draw_box(b, font, 72, 57, 1, 0, 0, "UP ALL %d", p->count);
}

static void picker(const ScenePanel *p, uint8_t *b, uint8_t *font)
{
    bool edit = p->mode == SC_PICK_EDIT;
    unsigned side = p->mode == SC_PICK_B;
    int selected = edit ? 0 : side ? p->b : p->a;
    dk_fw_text_draw_box(b, font, 21, 57, 0, 0, 0, "%s",
                        edit   ? "EDIT SCENE"
                        : side ? "SET B"
                               : "SET A");
    dk_fw_text_draw_box(b, font, 126, 57, 2, 0, 0, "TRIG 1-16");
    for (int i = 0; i < SC_SLOTS; ++i) {
        int x = 8 + (i % 8) * 16, y = i < 8 ? 39 : 21;
        bool full = p->stored & (1u << i);
        dk_fw_text_draw_box(b, font, x, y, 1, 0, 0, full ? "%02d" : "-", i + 1);
        if (full)
            dk_fw_draw_fill_rect(b, x - 7, y - 3, x + 7, y + 7, -1);
        else
            dk_fw_draw_rect(b, x - 7, y - 3, x + 7, y + 7, 1);
        if (selected == i + 1)
            dk_fw_draw_fill_rect(b, x - 6, y - 6, x + 6, y - 5, 1);
    }
    hint(b, font, edit ? "SELECT A PAD" : "YES LIVE     NO BACK");
}

static void list(const ScenePanel *p, uint8_t *b, uint8_t *font)
{
    bool edit = p->mode == SC_EDIT;
    if (edit) {
        dk_fw_text_draw_box(b, font, 21, 57, 0, 0, 0, "EDIT %02d", p->edit);
        dk_fw_text_draw_box(b, font, 126, 57, 2, 0, 0, "%s", p->compare ? "LIVE" : p->name);
        if (p->cursor == SC_NONE)
            dk_fw_draw_fill_rect(b, 88, 55, 127, 62, -1);
    } else {
        dk_fw_text_draw_box(b, font, 21, 57, 0, 0, 0, "LOCKS %d/%d", p->count ? p->cursor + 1 : 0,
                            p->count);
        if (p->missing)
            dk_fw_text_draw_box(b, font, 126, 57, 2, 0, 0, "%d MISSING", p->missing);
    }
    dk_fw_text_draw_box(b, font, 9, 45, 0, 0, 0, "TARGET");
    dk_fw_text_draw_box(b, font, 74, 45, 2, 0, 0, edit ? "LIVE" : "A");
    if (!edit)
        dk_fw_text_draw_box(b, font, 99, 45, 2, 0, 0, "MIX");
    dk_fw_text_draw_box(b, font, 125, 45, 2, 0, 0, edit ? "SCENE" : "B");

    if (!p->count) {
        dk_fw_text_draw_box(b, font, 64, 24, 1, 0, 0, edit ? "NO TARGETS" : "NO LOCKS");
        hint(b, font, "NO BACK");
        return;
    }
    bool locked = false;
    for (unsigned i = 0; i < 3 && p->top + i < p->count; ++i) {
        int y = 34 - 10 * (int)i;
        const SceneRow *r = &p->rows[i];
        label(b, font, 9, y, r->id);
        if (edit && r->locked) {
            dk_fw_draw_fill_rect(b, 3, y, 3, y + 4, 1);
            dk_fw_draw_fill_rect(b, 2, y + 1, 4, y + 3, 1);
            dk_fw_draw_fill_rect(b, 1, y + 2, 5, y + 2, 1);
        }
        if (r->base == SC_NONE)
            dk_fw_text_draw_box(b, font, 125, y, 2, 0, 0, "MISSING");
        else {
            dk_fw_text_draw_box(b, font, 74, y, 2, 0, 0, "%d", edit ? r->base : r->a);
            if (!edit)
                dk_fw_text_draw_box(b, font, 99, y, 2, 0, 0, "%d", r->value);
            dk_fw_text_draw_box(b, font, 125, y, 2, 0, 0, edit && !r->locked ? "--" : "%d",
                                edit ? r->value : r->b);
        }
        if (p->top + i == p->cursor) {
            locked = r->locked;
            dk_fw_draw_fill_rect(b, 0, y - 1, 127, y + 5, -1);
        }
    }
    if (!edit)
        hint(b, font, "UP/DOWN SCROLL    NO BACK");
    else if (p->compare)
        hint(b, font, "> HEAR DRAFT");
    else if (p->cursor == SC_NONE)
        hint(b, font, "> RENAME   YES KEEP");
    else if (!locked)
        hint(b, font, "LEVEL ADD   > LIVE   YES KEEP");
    else
        hint(b, font, "< CLEAR   > LIVE   YES KEEP");
}

static void page(const ScenePanel *p, uint8_t *b, uint8_t *font)
{
    if (sc_page_key(p->page) == SC_SEND_KEY || p->page >= SC_INPUT)
        dk_fw_text_draw_box(b, font, 21, 57, 0, 0, 0, "%s", sc_title(p->page));
    else
        dk_fw_text_draw_box(b, font, 21, 57, 0, 0, 0, "T%02d %s", p->track + 1, sc_title(p->page));
    /* The 4 x 2 grid uses the stock knob centres. Each rail compares the
     * scene (thumb) to LIVE (tick). Unsupported cells cannot change the kit. */
    bool available = false;
    for (unsigned i = 0; i < 8; ++i) {
        const SceneRow *r = &p->knobs[i];
        int x = 33 + 26 * (int)(i % 4), y = i < 4 ? 28 : 1;
        if (r->id == SC_NONE || r->base == SC_NONE || r->value == SC_NONE) {
            dk_fw_text_draw_box(b, font, x, y + 12, 1, 0, 0, "-");
            continue;
        }
        available = true;
        dk_fw_text_draw_box(b, font, x, y + 17, 1, 0, 0, "%c", 'A' + i);
        dk_fw_draw_fill_rect(b, x - 9, y + 11, x + 9, y + 11, 1);
        int tick = x - 9 + (r->base * 18 + 63) / 127;
        int thumb = x - 9 + (r->value * 18 + 63) / 127;
        dk_fw_draw_fill_rect(b, tick, y + 7, tick, y + 9, 1);
        dk_fw_draw_fill_rect(b, thumb - 1, y + 9, thumb + 1, y + 14, 1);
        if (p->focus == i) {
            int delta = r->value - r->base;
            dk_fw_text_draw_box(b, font, 126, 57, 2, 0, 0, delta > 0 ? "%s +%d" : "%s %d",
                                parameter(r->id), delta);
        }
        if (p->focus == i || p->values)
            dk_fw_text_draw_box(b, font, x, y, 1, 0, 0, "%d", r->value);
        else
            dk_fw_text_draw_box(b, font, x, y, 1, 0, 0, "%s", parameter(r->id));
        if (r->locked)
            dk_fw_draw_fill_rect(b, x - 10, y - 1, x + 10, y + 5, -1);
    }
    if (!available)
        dk_fw_text_draw_box(b, font, 126, 57, 2, 0, 0, "NO TARGETS");
}

void tk_scenes_draw(const ScenePanel *p, uint8_t *b, uint8_t *font)
{
    dk_fw_draw_fill_rect(b, 0, 0, 127, 63, 0);
    if (p->mode == SC_PAGE)
        dk_fw_text_draw_box(b, font, 1, 57, 0, 0, 0, "E%02d", p->edit);
    else
        dk_fw_text_draw_box(b, font, 1, 57, 0, 0, 0, "%c%02d", 'A' + p->pattern / 16,
                            1 + p->pattern % 16);
    dk_fw_draw_fill_rect(b, 0, 54, 15, 63, -1);
    dk_fw_draw_fill_rect(b, 0, 53, 127, 53, 1);
    switch (p->mode) {
    case SC_PLAY:
        performance(p, b, font);
        break;
    case SC_PICK_A:
    case SC_PICK_B:
    case SC_PICK_EDIT:
        picker(p, b, font);
        break;
    case SC_EDIT:
    case SC_INSPECT:
        list(p, b, font);
        break;
    case SC_PAGE:
        page(p, b, font);
        break;
    case SC_NAME:
        dk_fw_text_draw_box(b, font, 21, 57, 0, 0, 0, "NAME %02d", p->edit);
        for (int i = 0; i < 6; ++i) {
            int x = 24 + i * 16;
            dk_fw_text_draw_box(b, font, x, 29, 1, 0, 0, "%c", p->name[i]);
            if (p->cursor == i)
                dk_fw_draw_fill_rect(b, x - 6, 26, x + 6, 36, -1);
        }
        hint(b, font, "LEVEL LETTER   < >   YES SET");
        break;
    case SC_CLEAR:
        dk_fw_text_draw_box(b, font, 64, 30, 1, 0, 0, "CLEAR SCENE %02d?", p->edit);
        hint(b, font, "YES CLEAR    NO BACK");
        break;
    }
    if (p->notice && *p->notice) {
        dk_fw_draw_fill_rect(b, 16, 54, 127, 63, 0);
        dk_fw_text_draw_box(b, font, 20, 57, 0, 0, 0, "%s", p->notice);
    }
}
