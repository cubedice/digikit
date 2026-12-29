#include "scenes-catalog.h"
#include "track-memory.h"
#include <dk/shared/keys.h>

#ifdef __m68k__
#pragma GCC optimize("no-jump-tables")
#endif

static const char letters[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-";

static int letter(char c)
{
    for (int i = 0; letters[i]; ++i)
        if (letters[i] == c)
            return i;
    return -1;
}

/* SCN2 followed by occupied slots only. Each slot has a 1-based number,
 * six padded ASCII bytes, count and tuples of (big-endian parameter, signed amount).
 * Decode into an unpublished bank. Refuse unfamiliar or damaged data. */
bool sc_decode(SceneBank *out, const uint8_t *data, int size)
{
    memset(out, 0, sizeof(*out));
    if (!size)
        return true;
    if (size < 4 || size > SC_BYTES || !tk_bytes_equal(data, "SCN", 3) ||
        (data[3] != '1' && data[3] != '2'))
        return false;
    bool legacy = data[3] == '1';
    for (int i = 4; i < size;) {
        if (size - i < 8)
            return false;
        unsigned index = data[i++] - 1u;
        if (index >= SC_SLOTS || out->slots[index].n)
            return false;
        Scene *q = &out->slots[index];
        for (int j = 0; j < 6; ++j) {
            q->name[j] = (char)data[i++];
            if (letter(q->name[j]) < 0)
                return false;
        }
        q->n = data[i++];
        if (!q->n || q->n > SC_LOCKS || size - i < (legacy ? 2 : 3) * q->n)
            return false;
        for (unsigned j = 0; j < q->n; ++j) {
            unsigned id = data[i++];
            if (!legacy)
                id = (id << 8) | data[i++];
            int8_t amount = (int8_t)data[i++];
            if ((legacy && id >= SC_LEGACY) || !sc_def(id) || !amount || amount == INT8_MIN ||
                (j && id <= q->locks[j - 1].id))
                return false;
            q->locks[j].id = id;
            q->locks[j].offset = amount;
        }
        for (int j = 5; j >= 0 && q->name[j] == ' '; --j)
            q->name[j] = 0;
    }
    return true;
}

unsigned sc_encode(const SceneBank *bank, uint8_t *data)
{
    memcpy(data, "SCN2", 4);
    unsigned n = 4;
    for (unsigned k = 0; k < SC_SLOTS; ++k) {
        const Scene *q = &bank->slots[k];
        if (!q->n)
            continue;
        data[n++] = k + 1;
        for (int i = 0; i < 6; ++i)
            data[n++] = q->name[i] ? (uint8_t)q->name[i] : ' ';
        data[n++] = q->n;
        for (unsigned i = 0; i < q->n; ++i) {
            data[n++] = q->locks[i].id >> 8;
            data[n++] = q->locks[i].id;
            data[n++] = (uint8_t)q->locks[i].offset;
        }
    }
    return n;
}

static int offset(const Scene *q, unsigned id)
{
    if (q)
        for (unsigned i = 0; i < q->n; ++i)
            if (q->locks[i].id == id)
                return q->locks[i].offset;
    return 0;
}

static void set(Scenes *s, unsigned id, int amount)
{
    Scene *q = &s->draft;
    unsigned i = 0;
    while (i < q->n && q->locks[i].id < id)
        ++i;
    if (i < q->n && q->locks[i].id == id) {
        if (amount) {
            q->locks[i].offset = (int8_t)amount;
        } else {
            --q->n;
            for (; i < q->n; ++i)
                q->locks[i] = q->locks[i + 1];
        }
    } else if (amount) {
        if (q->n == SC_LOCKS) {
            s->panel.notice = "16 LOCKS FULL";
            return;
        }
        for (unsigned j = q->n++; j > i; --j)
            q->locks[j] = q->locks[j - 1];
        q->locks[i].id = id;
        q->locks[i].offset = (int8_t)amount;
    }
}

static uint8_t absolute(unsigned id, uint8_t base, int amount)
{
    if (base == SC_NONE)
        return SC_NONE;
    unsigned key = sc_def(id)->key;
    int low = key == 25 ? 4 : 0;
    int high = sc_high(key) >> 8;
    int value = base + amount;
    return value < low ? low : value > high ? high : value;
}

static const Scene *slot(const Scenes *s, unsigned n)
{
    return n ? &s->bank.slots[n - 1] : NULL;
}

static ScEntry *lookup(Scenes *s, unsigned id)
{
    for (unsigned i = 0; i < s->panel.count; i++)
        if (s->list[i].id == id)
            return &s->list[i];
    return NULL;
}

static int amount(const Scenes *s, const ScEntry *e)
{
    const ScenePanel *p = &s->panel;
    if (p->edit)
        return offset(&s->draft, e->id);
    if (p->punch)
        return offset(slot(s, p->punch), e->id);
    if (p->bypass)
        return 0;
    int mix = e->pair[0] * (100 - p->mix) + e->pair[1] * p->mix;
    return (mix + (mix < 0 ? -50 : 50)) / 100;
}

static SceneRow row(Scenes *s, unsigned id)
{
    const ScEntry *e = lookup(s, id);
    if (!e)
        return (SceneRow){.id = SC_NONE};
    int delta = amount(s, e);
    return (SceneRow){.id = id,
                      .base = e->base,
                      .a = absolute(id, e->base, e->pair[0]),
                      .b = absolute(id, e->base, e->pair[1]),
                      .value = absolute(id, e->base, delta),
                      .locked = s->panel.edit && delta};
}

/* The edit list can show a whole track. The audio side only sees nonzero
 * changes, bounded by the union of the two scenes. */
static void sc_refresh(Scenes *s)
{
    ScenePanel *p = &s->panel;
    const Scene *a = slot(s, p->a), *b = slot(s, p->b), *held = slot(s, p->punch);
    p->left = a ? a->name : "LIVE";
    p->right = b ? b->name : "LIVE";
    p->name = held ? held->name : p->mode == SC_NAME ? s->name : s->draft.name;
    s->target.n = 0;
    if (!p->compare) {
        for (unsigned i = 0; i < p->count; i++) {
            const ScEntry *e = &s->list[i];
            if (e->base == SC_NONE)
                continue;
            int delta = amount(s, e);
            if (delta)
                s->target.locks[s->target.n++] = (ScLock){e->id, delta};
        }
    }
    p->top = p->cursor == SC_NONE || p->cursor < 2 || p->count < 4 ? 0
             : p->cursor + 2 >= p->count                           ? p->count - 3
                                                                   : p->cursor - 1;
    for (unsigned i = 0; i < 3 && i + p->top < p->count; ++i)
        p->rows[i] = row(s, s->list[i + p->top].id);
    if (p->mode == SC_PAGE)
        for (unsigned i = 0; i < 8; ++i)
            p->knobs[i] = row(s, sc_cell(s, i));
}

/* List order is stable across knob turns. Only rebuild on navigation,
 * compatibility changes and a different pair, never while painting. */
static void sc_rebuild(Scenes *s)
{
    ScenePanel *p = &s->panel;
    p->stored = 0;
    for (unsigned i = 0; i < SC_SLOTS; ++i)
        if (s->bank.slots[i].n)
            p->stored |= 1u << i;
    const Scene *solo = p->edit ? &s->draft : slot(s, p->punch);
    const Scene *ends[] = {solo ? solo : slot(s, p->a), solo ? NULL : slot(s, p->b)};
    p->count = p->missing = 0;
    for (unsigned side = 0; side < 2; side++) {
        const Scene *q = ends[side];
        if (!q)
            continue;
        for (unsigned j = 0; j < q->n; j++) {
            unsigned id = q->locks[j].id;
            ScEntry *e = lookup(s, id);
            if (e)
                continue;
            unsigned i = p->count++;
            while (i && s->list[i - 1].id > id) {
                s->list[i] = s->list[i - 1];
                i--;
            }
            int base = sc_read(id);
            if (base < 0 || base > 127) {
                base = SC_NONE;
                ++p->missing;
            }
            s->list[i] =
                (ScEntry){id, base, {offset(slot(s, p->a), id), offset(slot(s, p->b), id)}};
        }
    }
    if (p->edit)
        sc_candidates(s);
    if (p->mode != SC_NAME && p->cursor != SC_NONE && p->cursor >= p->count)
        p->cursor = p->count ? p->count - 1 : 0;
    sc_refresh(s);
}

/* A newly admitted or removed voice can reorder the candidates. Stay on
 * the same parameter if it still exists, even when the list moves. */
void sc_rescan(Scenes *s)
{
    ScenePanel *p = &s->panel;
    unsigned id = p->mode == SC_EDIT && p->cursor < p->count ? s->list[p->cursor].id : SC_NONE;
    sc_rebuild(s);
    if (id == SC_NONE)
        return;
    for (unsigned i = 0; i < p->count; ++i) {
        if (s->list[i].id == id) {
            p->cursor = i;
            sc_refresh(s);
            break;
        }
    }
}

static void navigate(Scenes *s, unsigned mode)
{
    ScenePanel *p = &s->panel;
    p->mode = mode;
    p->focus = SC_NONE;
    p->cursor = p->punch = s->held_count = 0;
    p->values = p->compare = false;
    p->notice = NULL;
    if (mode == SC_PLAY)
        p->edit = 0;
    sc_rebuild(s);
}

void sc_start(Scenes *s)
{
    navigate(s, SC_PLAY);
}

void sc_track(Scenes *s, uint8_t track)
{
    ScenePanel *p = &s->panel;
    if (track >= SC_SLOTS)
        return;
    p->track = track;
    if (p->edit)
        sc_rebuild(s);
    if (p->mode == SC_PAGE) {
        bool available = false;
        for (unsigned i = 0; i < 8; i++)
            available |= sc_cell(s, i) != SC_NONE;
        if (!available) {
            unsigned page = sc_next_page(s, sc_page_key(p->page));
            if (page != SC_NONE)
                p->page = page;
        }
    }
    p->focus = SC_NONE;
    if (p->mode == SC_EDIT)
        for (unsigned i = 0; i < p->count; ++i)
            if (sc_owner(s->list[i].id) == track) {
                p->cursor = i;
                break;
            }
    sc_refresh(s);
}

void sc_pattern(Scenes *s, uint8_t pattern)
{
    bool cancel = s->panel.edit;
    s->panel.pattern = pattern;
    sc_start(s);
    if (cancel)
        s->panel.notice = "EDIT CANCELED";
}

static void default_name(Scene *q, unsigned n)
{
    q->name[0] = 'S';
    q->name[1] = '0' + n / 10;
    q->name[2] = '0' + n % 10;
    q->name[3] = 0;
}

void sc_drop_punch(Scenes *s)
{
    if (s->held_count) {
        s->panel.punch = s->held_count = 0;
        sc_rebuild(s);
    }
}

void sc_pad(Scenes *s, uint8_t n, bool down)
{
    if (!n || n > SC_SLOTS)
        return;
    ScenePanel *p = &s->panel;
    if (!down) {
        for (unsigned i = 0; i < s->held_count; ++i)
            if (s->held[i] == n) {
                --s->held_count;
                for (; i < s->held_count; ++i)
                    s->held[i] = s->held[i + 1];
                p->punch = s->held_count ? s->held[s->held_count - 1] : 0;
                sc_rebuild(s);
                return;
            }
        return;
    }
    p->notice = NULL;
    if (p->mode == SC_PICK_EDIT) {
        p->edit = n;
        s->draft = *slot(s, n);
        if (!s->draft.n)
            default_name(&s->draft, n);
        navigate(s, SC_EDIT);
    } else if (p->mode == SC_PLAY || p->mode == SC_PICK_A || p->mode == SC_PICK_B) {
        if (!slot(s, n)->n) {
            p->notice = p->mode == SC_PLAY ? "EMPTY  YES EDIT" : "EMPTY SCENE";
            return;
        }
        if (p->mode == SC_PLAY) {
            for (unsigned i = 0; i < s->held_count; ++i)
                if (s->held[i] == n)
                    return;
            s->held[s->held_count++] = p->punch = n;
            sc_rebuild(s);
        } else {
            if (p->mode == SC_PICK_A)
                p->a = n;
            else
                p->b = n;
            sc_start(s);
        }
    }
}

static void accept(Scenes *s)
{
    ScenePanel *p = &s->panel;
    Scene *q = &s->bank.slots[p->edit - 1];
    if (!s->draft.n) {
        if (!q->n) {
            sc_start(s);
            return;
        }
        if (p->mode != SC_CLEAR) {
            navigate(s, SC_CLEAR);
            return;
        }
    }
    Scene old = *q;
    *q = s->draft;
    if (!sc_stage(&s->bank)) {
        *q = old;
        p->notice = "SAVE FAILED";
        return;
    }
    if (!q->n) {
        if (p->a == p->edit)
            p->a = 0;
        if (p->b == p->edit)
            p->b = 0;
    } else if (!p->stored) {
        p->a = p->mix = 0;
        p->b = p->edit;
        p->bypass = false;
    }
    sc_start(s);
}

static void name_turn(Scenes *s, int delta)
{
    int n = sizeof letters - 1, i = s->panel.cursor;
    s->name[i] = letters[((letter(s->name[i]) + delta) % n + n) % n];
}

bool sc_key(Scenes *s, unsigned key)
{
    ScenePanel *p = &s->panel;
    p->notice = NULL;
    if (key == DK_KEY_NO) {
        if (p->mode == SC_PLAY)
            return false;
        navigate(s, p->mode == SC_NAME || p->mode == SC_CLEAR || p->mode == SC_PAGE ? SC_EDIT
                                                                                    : SC_PLAY);
        return true;
    }
    if (p->mode == SC_NAME) {
        if (key == DK_KEY_YES) {
            memcpy(s->draft.name, s->name, 7);
            for (int i = 5; i >= 0 && s->draft.name[i] == ' '; --i)
                s->draft.name[i] = 0;
            if (!s->draft.name[0])
                default_name(&s->draft, p->edit);
            navigate(s, SC_EDIT);
        } else if (key == DK_KEY_LEFT && p->cursor)
            --p->cursor;
        else if (key == DK_KEY_RIGHT && p->cursor < 5)
            ++p->cursor;
        else if (key == DK_KEY_UP || key == DK_KEY_DOWN)
            name_turn(s, key == DK_KEY_UP ? 1 : -1);
        return true;
    }
    if (p->mode == SC_EDIT || p->mode == SC_PAGE) {
        if ((key >= DK_KEY_SRC && key <= DK_KEY_MOD) || key == SC_SEND_KEY || key == SC_MIX_KEY) {
            // A machine or effect may just have finished loading.
            sc_rescan(s);
            unsigned page = sc_next_page(s, key);
            if (page == SC_NONE) {
                p->notice = "NO TARGETS";
                return true;
            }
            navigate(s, SC_PAGE);
            p->page = page;
            p->values = true;
            sc_refresh(s);
            return true;
        }
    }
    if (key == DK_KEY_YES) {
        if (p->edit)
            accept(s);
        else if (p->mode == SC_PLAY)
            navigate(s, SC_PICK_EDIT);
        else if (p->mode == SC_PICK_A || p->mode == SC_PICK_B) {
            if (p->mode == SC_PICK_A)
                p->a = 0;
            else
                p->b = 0;
            sc_start(s);
        }
        return true;
    }
    if (p->mode == SC_EDIT || p->mode == SC_INSPECT) {
        if (key == DK_KEY_UP && p->cursor != SC_NONE && (p->cursor || p->edit))
            --p->cursor;
        else if (key == DK_KEY_DOWN && p->cursor == SC_NONE && p->count)
            p->cursor = 0;
        else if (key == DK_KEY_DOWN && p->cursor + 1 < p->count)
            ++p->cursor;
        else if (key == DK_KEY_LEFT && p->edit && !p->compare && p->cursor < p->count)
            set(s, s->list[p->cursor].id, 0);
        else if (key == DK_KEY_RIGHT && p->edit) {
            if (p->cursor == SC_NONE && !p->compare) {
                for (int i = 0; i < 6; ++i)
                    s->name[i] = s->draft.name[i] ? s->draft.name[i] : ' ';
                s->name[6] = 0;
                navigate(s, SC_NAME);
            } else
                p->compare = !p->compare;
        }
        sc_refresh(s);
    } else if (p->mode == SC_PLAY || p->mode == SC_PICK_A || p->mode == SC_PICK_B) {
        if (key == DK_KEY_LEFT || key == DK_KEY_RIGHT)
            navigate(s, key == DK_KEY_LEFT ? SC_PICK_A : SC_PICK_B);
        else if (p->mode == SC_PLAY && key == DK_KEY_UP)
            navigate(s, SC_INSPECT);
        else if (p->mode == SC_PLAY && key == DK_KEY_DOWN) {
            p->bypass = !p->bypass;
            sc_start(s);
        }
    }
    return true;
}

void sc_click(Scenes *s, unsigned encoder)
{
    ScenePanel *p = &s->panel;
    if (p->mode != SC_PAGE || encoder >= 8 || p->knobs[encoder].id == SC_NONE)
        return;
    set(s, p->knobs[encoder].id, 0);
    p->focus = encoder;
    sc_refresh(s);
}

void sc_turn(Scenes *s, unsigned encoder, int delta)
{
    ScenePanel *p = &s->panel;
    if (!delta)
        return;
    p->notice = NULL;
    if (encoder == 8 && p->mode == SC_PLAY) {
        int value = p->mix + delta;
        p->mix = value > 100 ? 100 : value < 0 ? 0 : value;
    } else if (encoder == 8 && p->mode == SC_NAME)
        name_turn(s, delta);
    else {
        unsigned id;
        if (p->mode == SC_EDIT && !p->compare && encoder == 8 && p->cursor < p->count)
            id = s->list[p->cursor].id;
        else if (p->mode == SC_PAGE && encoder < 8) {
            id = p->knobs[encoder].id;
            p->focus = encoder;
        } else
            return;
        const ScEntry *entry = lookup(s, id);
        if (!entry || entry->base == SC_NONE) {
            p->notice = "UNAVAILABLE";
            return;
        }
        int base = entry->base, current = absolute(id, base, offset(&s->draft, id));
        set(s, id, absolute(id, current, delta) - base);
    }
    sc_refresh(s);
}
