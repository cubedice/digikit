/* A local Tonnetz. Horizontal neighbours are a fifth apart. The upper
 * and lower tips exchange places when the central triad changes quality. */
#include "progression-draw.h"
#include "pattern-page.h"
#include "trig-view.h"

#include "dk_fw_draw.h"
#include "dk_fw_text.h"

enum { CX = 52, CY = 29, HALF = 12, RISE = 13 };
/* The wider audition pane leaves the title and ruler in fixed rows. */
enum { LEFT = 23, RIGHT = 122, BOTTOM = 14, TOP = 43, MID = 73, ROW = 11 };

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

bool tk_prog_has_triangle(const TkProgPage *page)
{
    /* FUNC is transposition. A learned voicing can also lack a third or
     * fifth on either side of a move. Never draw notes the pads won't play. */
    if (page->alternate)
        return false;
    int dir = page->pads.minor ? -1 : 1;
    return tk_net_triangle(0, &page->chord.voicing).dir == dir &&
           tk_net_triangle(0, &page->pads.other).dir == -dir;
}

typedef struct {
    int x, y;
    unsigned note;
} Corner;

/* Integer lines in the small moving diamond. Draw the labels last so the
 * shared notes remain clear as the two sides pass over their common edge. */
static void stroke(uint8_t *bitmap, Corner a, Corner b, bool dotted, bool clip)
{
    int sx = a.x < b.x ? 1 : -1, sy = a.y < b.y ? 1 : -1;
    int dx = (b.x - a.x) * sx, dy = (b.y - a.y) * sy;
    int error = dx - dy;
    for (int i = 0;; ++i) {
        if ((!dotted || !(i % 3)) &&
            (!clip || (a.x >= LEFT && a.x <= RIGHT && a.y >= BOTTOM && a.y <= TOP)))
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
static void fold(uint8_t *bitmap, uint8_t *font, unsigned root, int dir, int side, int x, int y,
                 int half, int rise, int t)
{
    unsigned third = root + (dir < 0 ? 3 : 4);
    Corner left = {x - half, y, root}, right = {x + half, y, root + 7};
    Corner a = left, b = right, to = {x, y + dir * rise, third};
    Corner from = {x, y - dir * rise, root + (dir < 0 ? 4 : 3)};
    if (side) {
        a = side < 0 ? left : right;
        b = to;
        to = side < 0 ? right : left;
        from = (Corner){x + side * 2 * half, b.y, third + (side < 0 ? 5 : 7)};
    }
    Corner tip = {between(from.x, to.x, t), between(from.y, to.y, t), 0};
    /* In a fold the two faces fit in the panel, including both end points. */
    stroke(bitmap, a, from, true, false);
    stroke(bitmap, b, from, true, false);
    stroke(bitmap, a, to, true, false);
    stroke(bitmap, b, to, true, false);
    stroke(bitmap, a, b, false, false);
    stroke(bitmap, a, tip, false, false);
    stroke(bitmap, b, tip, false, false);
    dk_fw_draw_fill_rect(bitmap, tip.x - 1, tip.y - 1, tip.x + 1, tip.y + 1, 1);
    corner(bitmap, font, a, true);
    corner(bitmap, font, b, true);
    corner(bitmap, font, from, t <= 1);
    corner(bitmap, font, to, t >= 15);
}

/* Without a triad there is no single face to fill. Three staggered rows of
 * fourths/fifths give each pitch class one place. The root and fifth still
 * straddle the centre and both possible thirds sit above/below the midpoint.
 * Draw only the short edges between labels, including room for sharps. */
static void pitch_map(uint8_t *bitmap, uint8_t *font, unsigned root, uint16_t pitches, int cx,
                      int cy, int half, int rise)
{
    for (int row = -1; row <= 1; ++row) {
        int y = cy + row * rise;
        for (int col = -1; col <= 2; ++col) {
            int x = cx + (2 * col + row - 1) * half;
            unsigned pc = (root + (unsigned)(12 + 7 * col + 4 * row)) % 12u;
            if (col < 2)
                dk_fw_draw_fill_rect(bitmap, x + 6, y, x + 2 * half - 6, y, 1);
            if (row < 1) {
                for (int side = -1; side <= 1; side += 2) {
                    if (side < 0 && col == -1)
                        continue;
                    Corner a = {x + side * 2, y + 4, 0};
                    Corner b = {x + side * (half - 2), y + rise - 4, 0};
                    stroke(bitmap, a, b, false, false);
                }
            }
            vertex(bitmap, font, x, y, pc, pitches & (1u << pc));
        }
    }
}

void tk_prog_map(const TkProgPage *page, uint8_t *bitmap, uint8_t *font, uint16_t pitches)
{
    /* PTN has the full left panel. Keep the same selected nodes, faces and
     * easing when moving between the small TRIG pane and this larger map. */
    bool full = page->page == TK_PATTERN_PAGE;
    int cx = full ? 34 : CX, cy = full ? 22 : CY;
    bool faces = tk_prog_has_triangle(page);
    if (!faces && !tk_net_triangle(0, &page->chord.voicing).dir) {
        pitch_map(bitmap, font, page->chord.root, pitches, cx, cy, full ? 7 : 6, full ? 14 : 10);
        return;
    }
    int half = full ? 14 : HALF, rise = full ? 16 : RISE;
    if (faces && page->fold) {
        static const uint8_t ease[TK_FOLD_FRAMES] = {0, 1, 3, 6, 10, 13, 15, 16};
        int t = ease[page->fold - 1];
        int dir = page->pads.minor ? -1 : 1;
        int move = page->move - 1;
        int side = move == TK_NET_P ? 0 : move == TK_NET_L ? dir : -dir;
        int x = between(cx - side * half, cx, t);
        int y = between(side ? cy - dir * rise : cy, cy, t);
        fold(bitmap, font, page->chord.root, dir, side, x, y, half, rise, t);
        return;
    }
    bool minor = page->pads.minor;
    int dir = minor ? -1 : 1;
    int row = cy + dir * rise;
    unsigned root = page->chord.root, third = root + (minor ? 3 : 4);
    for (int side = -1; side <= 1; side += 2) {
        int x = cx + side * half;
        dk_fw_draw_fill_rect(bitmap, x - half + 6, row, x + half - 6, row, 1);
        /* The two strokes around the selected triangle are heavier than
         * the lattice outside it. End them at the inverted note boxes. */
        for (int d = 4; d <= rise - 4; ++d) {
            int y = cy + dir * d;
            int dx = full ? (d * 14 + 8) / 16 : d;
            int inner = x - side * dx;
            dk_fw_draw_fill_rect(bitmap, inner, y, inner + side, y, 1);
            dk_fw_draw_fill_rect(bitmap, inner, cy - dir * d, inner, cy - dir * d, 1);
            dk_fw_draw_fill_rect(bitmap, x + side * dx, y, x + side * dx, y, 1);
        }
        vertex(bitmap, font, x, cy, root + (side < 0 ? 0 : 7), true);
        vertex(bitmap, font, cx + side * 2 * half, row, third + (side < 0 ? 5 : 7), false);
        if (faces)
            face(bitmap, x, cy + dir * ((rise + 1) / 2), side == dir ? TK_NET_L : TK_NET_R);
    }
    dk_fw_draw_fill_rect(bitmap, cx - half + 6, cy, cx + half - 6, cy + dir, 1);
    vertex(bitmap, font, cx, row, third, true);
    vertex(bitmap, font, cx, cy - dir * rise, root + (minor ? 4 : 3), false);
    if (faces)
        face(bitmap, cx, cy - dir * (rise / 2), TK_NET_P);
}

/* Pan the whole lattice as one object. Each point is a fifth from its
 * right neighbour and a major third from the next point up and right. */
typedef struct {
    int x, y, half, rise;
} Grid;

/* Centres are inside the map. Clip each part of a marker separately so
 * a ring sliding out of view keeps its shape right up to the edge. */
static void node_rect(uint8_t *bitmap, int x, int y, int w, int h, int color)
{
    dk_fw_draw_fill_rect(bitmap, tk_clamp(x - w, LEFT, RIGHT), tk_clamp(y - h, BOTTOM, TOP),
                         tk_clamp(x + w, LEFT, RIGHT), tk_clamp(y + h, BOTTOM, TOP), color);
}

/* The seven-pixel note boxes shrink to five and then three pixels.
 * The destination stays hollow until the chord sounds. */
static void chord_node(uint8_t *bitmap, Corner p, int half, bool active)
{
    int r = 3 - (HALF - half) / 2;
    if (r > 1) {
        node_rect(bitmap, p.x, p.y, r, r - 1, 1);
        node_rect(bitmap, p.x, p.y, r - 1, r, 1);
    } else {
        node_rect(bitmap, p.x, p.y, r, r, 1);
    }
    /* A heavier rim for the sounding notes becomes solid at the widest view. */
    int inner = r - (active ? 2 : 1);
    if (inner >= 0)
        node_rect(bitmap, p.x, p.y, inner, inner, 0);
}

static void background_node(uint8_t *bitmap, int x, int y, int half)
{
    if (half == HALF - 1) {
        node_rect(bitmap, x, y, 1, 1, 1);
    } else if (half >= HALF - 3) {
        node_rect(bitmap, x, y, 1, 0, 1);
        node_rect(bitmap, x, y, 0, 1, 1);
    } else {
        dk_fw_draw_fill_rect(bitmap, x, y, x, y, 1);
    }
}

static void lattice(uint8_t *bitmap, uint8_t *font, Grid grid, unsigned root)
{
    int half = grid.half, rise = grid.rise;
    for (int row = -5; row <= 5; ++row) {
        int y = grid.y + row * rise;
        if (y < BOTTOM - rise || y > TOP)
            continue;
        int first = grid.x + (row - 1) * half;
        int column = (LEFT - first) / (2 * half) - 1;
        for (int x = first + column * 2 * half; x <= RIGHT + half; x += 2 * half, ++column) {
            /* At a distance the vertices alone describe the grid. Three
             * dotted edges at every point would drown out the two faces. */
            if (half != HALF) {
                if (x >= LEFT && x <= RIGHT && y >= BOTTOM)
                    background_node(bitmap, x, y, half);
                continue;
            }
            Corner a = {x, y, 0};
            stroke(bitmap, a, (Corner){x + 2 * half, y, 0}, true, true);
            stroke(bitmap, a, (Corner){x + half, y + rise, 0}, true, true);
            stroke(bitmap, a, (Corner){x - half, y + rise, 0}, true, true);
        }
    }
    if (half != HALF)
        return;
    /* Only complete labels fit. Dots take their place at the edges and
     * at smaller scales. Paint after the lines so letters stay legible. */
    for (int row = -3; row <= 3; ++row) {
        int y = grid.y + row * rise;
        if (y < BOTTOM + 3 || y > TOP - 3)
            continue;
        for (int col = -4; col <= 4; ++col) {
            int x = grid.x + (2 * col + row - 1) * half;
            if (x >= LEFT + 5 && x <= RIGHT - 5)
                corner(bitmap, font, (Corner){x, y, (unsigned)(root + 60 + 7 * col + 4 * row)},
                       false);
        }
    }
}

static void highlight(uint8_t *bitmap, uint8_t *font, Grid grid, TkNetTriangle chord, bool active)
{
    bool distant = grid.half != HALF;
    if (distant) {
        int tip = grid.y + grid.rise * chord.dir;
        if (grid.y < BOTTOM || grid.y > TOP || tip < BOTTOM || tip > TOP ||
            grid.x - grid.half < LEFT || grid.x + grid.half > RIGHT)
            return;
        /* A filled face sounds now. The outlined one is the landing spot. */
        if (active) {
            for (int i = 0; i <= grid.rise; ++i) {
                int width = i == grid.rise ? 0 : grid.half - i;
                int y = grid.y + i * chord.dir;
                dk_fw_draw_fill_rect(bitmap, grid.x - width, y, grid.x + width, y, 1);
            }
        }
    }
    Corner points[] = {
        {grid.x - grid.half, grid.y, chord.root},
        {grid.x + grid.half, grid.y, chord.root + 7},
        {grid.x, grid.y + grid.rise * chord.dir, chord.root + (chord.dir > 0 ? 4 : 3)}};
    if (!distant || !active)
        for (int i = 0; i < 3; ++i)
            stroke(bitmap, points[i], points[(i + 1) % 3], false, true);
    for (int i = 0; i < 3; ++i) {
        Corner p = points[i];
        if (distant) {
            chord_node(bitmap, p, grid.half, active);
        } else if (p.x >= LEFT + 5 && p.x <= RIGHT - 5 && p.y >= BOTTOM + 3 && p.y <= TOP - 3) {
            corner(bitmap, font, p, active);
        }
    }
}

void tk_prog_camera_draw(const TkNetCamera *camera, uint8_t *bitmap, uint8_t *font,
                         uint16_t pitches)
{
    if (!camera->from.dir) {
        pitch_map(bitmap, font, camera->from.root, pitches, MID, CY, 10, ROW);
        return;
    }
    /* Zoom out first, cross the map at its widest, then restore the labels.
     * A short pan keeps the same scale throughout. */
    static const uint8_t travel[] = {0, 0, 0, 0, 1, 2, 4, 6, 8, 10, 12, 14, 15, 16, 16, 16, 16};
    static const uint8_t zoom[] = {0, 1, 2, 3, 4, 5, 5, 5, 5, 5, 5, 5, 4, 3, 2, 1, 0};
    int frame = camera->frame;
    int t = camera->motion == TK_NET_ZOOM ? travel[frame] : frame;
    int shrink = camera->motion == TK_NET_ZOOM ? zoom[frame] : 0;
    int half = HALF - shrink, rise = ROW - shrink;
    int dx = camera->dx * half, dy = camera->dy * rise;
    Grid from = {between(MID, MID - dx, t), between(CY, CY - dy, t), half, rise};
    Grid to = {from.x + dx, from.y + dy, half, rise};
    lattice(bitmap, font, from, camera->from.root);
    if (frame && camera->motion == TK_NET_FOLD) {
        fold(bitmap, font, camera->to.root, camera->to.dir, -camera->dx, to.x, to.y, half, rise, t);
    } else {
        if (frame)
            highlight(bitmap, font, to, camera->to, false);
        highlight(bitmap, font, from, camera->from, true);
    }
}
