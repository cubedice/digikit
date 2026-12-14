/* A local Tonnetz. Horizontal neighbours are a fifth apart. The upper
 * and lower tips exchange places when the central triad changes quality. */
#include "progression-draw.h"
#include "trig-view.h"

#include "dk_fw_draw.h"
#include "dk_fw_text.h"

enum { CX = 52, CY = 29, HALF = 12, RISE = 13 };

static void vertex(uint8_t *bitmap, uint8_t *font, int x, int y, unsigned note, bool selected)
{
    char name[4];
    *tk_trig_pitch_class_name(name, note % 12) = 0;
    dk_fw_text_draw_box(bitmap, font, x, y - 2, 1, 0, 0, "%s", name);
    if (selected) {
        int half = name[1] ? 5 : 3;
        dk_fw_draw_fill_rect(bitmap, x - half, y - 3, x + half, y + 3, -1);
    }
}

/* Only five columns wide inside the sloping edges. The full-size TRIG
 * numbers and chord names are in the key to the right. */
static void face(uint8_t *bitmap, int x, int y, unsigned move)
{
    static const uint8_t units[][5] = {
        [TK_NET_P] = {7, 1, 7, 1, 7},
        [TK_NET_L] = {5, 5, 7, 1, 1},
        [TK_NET_R] = {7, 4, 7, 1, 7},
    };
    dk_fw_draw_fill_rect(bitmap, x - 2, y - 2, x - 2, y + 2, 1);
    for (int i = 0; i < 5; ++i) {
        unsigned row = units[move][i];
        int line = y + 2 - i;
        if (row == 5) {
            dk_fw_draw_fill_rect(bitmap, x, line, x, line, 1);
            row = 1;
        }
        int left = x + (row == 1 ? 2 : 0);
        dk_fw_draw_fill_rect(bitmap, left, line, x + (row == 4 ? 0 : 2), line, 1);
    }
}

static bool has_triad(const TkRecipe *notes, bool minor)
{
    unsigned base = 1u | (1u << 7);
    unsigned thirds = (1u << 3) | (1u << 4);
    return (tk_recipe_classes(notes) & (base | thirds)) == (base | (1u << (minor ? 3 : 4)));
}

bool tk_prog_has_triangle(const TkProgPage *page)
{
    /* FUNC is transposition. A learned voicing can also lack a third or
     * fifth on either side of a move. Never draw notes the pads won't play. */
    if (page->alternate)
        return false;
    TkRecipe notes = tk_memory_recipe(&page->chord.voicing);
    TkRecipe other = tk_memory_recipe(&page->pads.other);
    return has_triad(&notes, page->pads.minor) && has_triad(&other, !page->pads.minor);
}

typedef struct {
    int x, y;
    unsigned note;
} Corner;

/* Integer lines in the small moving diamond. Draw the labels last so the
 * shared notes remain clear as the two sides pass over their common edge. */
static void stroke(uint8_t *bitmap, Corner a, Corner b, bool dotted)
{
    int sx = a.x < b.x ? 1 : -1, sy = a.y < b.y ? 1 : -1;
    int dx = (b.x - a.x) * sx, dy = (b.y - a.y) * sy;
    int error = dx - dy;
    for (int i = 0;; ++i) {
        if (!dotted || !(i % 3))
            dk_fw_draw_fill_rect(bitmap, a.x, a.y, a.x, a.y, 1);
        if (a.x == b.x && a.y == b.y)
            return;
        int twice = 2 * error;
        if (twice > -dy) {
            error -= dy;
            a.x += sx;
        }
        if (twice < dx) {
            error += dx;
            a.y += sy;
        }
    }
}

static void corner(uint8_t *bitmap, uint8_t *font, Corner p, bool selected)
{
    dk_fw_draw_fill_rect(bitmap, p.x - 5, p.y - 3, p.x + 5, p.y + 3, 0);
    vertex(bitmap, font, p.x, p.y, p.note, selected);
}

static int between(int from, int to, int t)
{
    return (from * (16 - t) + to * t + 8) / 16;
}

/* P, L and R are their own inverses. In the new chord's coordinates the
 * old tip is just across the edge named by the pressed pad. Slide the
 * two common notes together while the tip pivots from old to new. */
static void fold(uint8_t *bitmap, uint8_t *font, const TkProgPage *page)
{
    static const uint8_t ease[TK_FOLD_FRAMES] = {0, 1, 3, 6, 10, 13, 15, 16};
    int t = ease[page->fold - 1];
    int dir = page->pads.minor ? -1 : 1;
    int move = page->move - 1;
    int side = move == TK_NET_P ? 0 : move == TK_NET_L ? dir : -dir;
    int x = between(CX - side * HALF, CX, t);
    int y = between(side ? CY - dir * RISE : CY, CY, t);
    unsigned root = page->chord.root, third = root + (page->pads.minor ? 3 : 4);
    Corner left = {x - HALF, y, root}, right = {x + HALF, y, root + 7};
    Corner a = left, b = right, to = {x, y + dir * RISE, third};
    Corner from = {x, y - dir * RISE, root + (page->pads.minor ? 4 : 3)};
    if (side) {
        a = side < 0 ? left : right;
        b = to;
        to = side < 0 ? right : left;
        from = (Corner){x + side * 2 * HALF, b.y, third + (side < 0 ? 5 : 7)};
    }
    Corner tip = {between(from.x, to.x, t), between(from.y, to.y, t), 0};
    stroke(bitmap, a, from, true);
    stroke(bitmap, b, from, true);
    stroke(bitmap, a, to, true);
    stroke(bitmap, b, to, true);
    stroke(bitmap, a, b, false);
    stroke(bitmap, a, tip, false);
    stroke(bitmap, b, tip, false);
    dk_fw_draw_fill_rect(bitmap, tip.x - 1, tip.y - 1, tip.x + 1, tip.y + 1, 1);
    corner(bitmap, font, a, true);
    corner(bitmap, font, b, true);
    corner(bitmap, font, from, t <= 1);
    corner(bitmap, font, to, t >= 15);
}

void tk_prog_triangle(const TkProgPage *page, uint8_t *bitmap, uint8_t *font)
{
    if (page->fold) {
        fold(bitmap, font, page);
        return;
    }
    bool minor = page->pads.minor;
    int dir = minor ? -1 : 1;
    int row = CY + dir * RISE;
    unsigned root = page->chord.root, third = root + (minor ? 3 : 4);
    for (int side = -1; side <= 1; side += 2) {
        int x = CX + side * HALF;
        dk_fw_draw_fill_rect(bitmap, x - 6, row, x + 6, row, 1);
        /* The two strokes around the selected triangle are heavier than
         * the lattice outside it. End them at the inverted note boxes. */
        for (int d = 4; d <= 9; ++d) {
            int y = CY + dir * d;
            int inner = x - side * d;
            dk_fw_draw_fill_rect(bitmap, inner, y, inner + side, y, 1);
            dk_fw_draw_fill_rect(bitmap, inner, CY - dir * d, inner, CY - dir * d, 1);
            dk_fw_draw_fill_rect(bitmap, x + side * d, y, x + side * d, y, 1);
        }
        vertex(bitmap, font, x, CY, root + (side < 0 ? 0 : 7), true);
        vertex(bitmap, font, CX + side * 2 * HALF, row, third + (side < 0 ? 5 : 7), false);
        face(bitmap, x, CY + dir * 7, side == dir ? TK_NET_L : TK_NET_R);
    }
    dk_fw_draw_fill_rect(bitmap, CX - 6, CY, CX + 6, CY + dir, 1);
    vertex(bitmap, font, CX, row, third, true);
    vertex(bitmap, font, CX, CY - dir * RISE, root + (minor ? 4 : 3), false);
    face(bitmap, CX, CY - dir * 6, TK_NET_P);
}
