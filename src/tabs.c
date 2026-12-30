#include "tabs.h"

#include "util.h"

void tab_begin(Tab *t, Pane *p)
{
    *t = (Tab){.cell = {{p}}, .middle = 50, .inner = {50, 50}, .last = p};
}

int tab_panes(const Tab *t, Pane *out[TAB_PANES])
{
    int n = 0;
    for (int i = 0; i < TAB_PANES; i++) {
        Pane *p = t->cell[i / 2][i % 2];
        if (p && out)
            out[n] = p;
        n += p != NULL;
    }
    return n;
}

int tab_half_of(const Tab *t, const Pane *p)
{
    for (int i = 0; i < TAB_PANES; i++)
        if (p && t->cell[i / 2][i % 2] == p)
            return i / 2;
    return -1;
}

bool tab_columns(const Tab *t)
{
    return t->cell[1][0] && (t->beside || t->cell[0][1] || t->cell[1][1]);
}

static bool has_rows(const Tab *t)
{
    return t->cell[1][0] && (!t->beside || t->cell[0][1] || t->cell[1][1]);
}

bool tab_fits(const Tab *t, int w, int h)
{
    return (!tab_columns(t) || w >= COLUMNS_MIN) && (!has_rows(t) || h >= ROWS_MIN) && h >= 4;
}

bool tab_can_divide(const Tab *t, const Pane *old, bool side)
{
    int half = tab_half_of(t, old);
    return half >= 0 && (!t->cell[1][0] || (!t->cell[half][1] && side != t->beside));
}

void tab_divide(Tab *t, const Pane *old, Pane *p, bool side)
{
    if (!t->cell[1][0]) {
        t->cell[1][0] = p;
        t->beside = side;
        t->middle = 50;
        return;
    }
    int half = tab_half_of(t, old);
    t->cell[half][1] = p;
    t->inner[half] = 50;
}

void tab_tidy(Tab *t)
{
    for (int i = 0; i < 2; i++)
        if (!t->cell[i][0]) {
            t->cell[i][0] = t->cell[i][1];
            t->cell[i][1] = NULL;
        }
    if (!t->cell[0][0])
        for (int i = 0; i < 2; i++) {
            t->cell[0][i] = t->cell[1][i];
            t->cell[1][i] = NULL;
            t->inner[0] = t->inner[1];
        }
    if (!t->cell[1][0] && t->cell[0][1]) { /* what divided the half divides the tab now */
        t->cell[1][0] = t->cell[0][1];
        t->cell[0][1] = NULL;
        t->beside = !t->beside;
        t->middle = t->inner[0];
    }
    if (tab_half_of(t, t->last) < 0)
        t->last = t->cell[0][0];
}

void tab_take(Tab *t, const Pane *p)
{
    int half = tab_half_of(t, p);
    if (half < 0)
        return;
    int i = t->cell[half][1] == p;
    Pane *next = t->cell[half][!i] ? t->cell[half][!i] : t->cell[!half][0];
    t->cell[half][i] = NULL;
    if (t->last == p)
        t->last = next;
    tab_tidy(t);
}

void tab_swap(Tab *t, const Pane *a, const Pane *b)
{
    Pane **x = NULL, **y = NULL;
    for (int i = 0; i < TAB_PANES; i++) {
        Pane **c = &t->cell[i / 2][i % 2];
        x = *c && *c == a ? c : x;
        y = *c && *c == b ? c : y;
    }
    if (x && y) {
        Pane *p = *x;
        *x = *y;
        *y = p;
    }
}

/* Takes one from its place and puts it to another. The ones between them move by one. */
static void carry(Tab *t, int from, int to)
{
    Tab one = t[from];
    for (int by = to < from ? -1 : 1; from != to; from += by)
        t[from] = t[from + by];
    t[to] = one;
}

void tabs_gather(Tab *t, int n)
{
    for (int i = 0; i < n; i++)
        for (int k = i + 1, end = i + 1; t[i].group && k < n; k++)
            if (t[k].group == t[i].group)
                carry(t, k, end++);
}

static bool in_group(const Tab *t, int n, int i, int group) { return i >= 0 && i < n && t[i].group == group; }

int tabs_step(Tab *t, int n, int i, int by, const Group *groups)
{
    int own = t[i].group, to = i + by;
    if (own && in_group(t, n, to, own)) {
        carry(t, i, to);
        return to;
    }
    if (own && in_group(t, n, i - by, own)) { /* it is at the edge */
        t[i].group = 0;
        return i;
    }
    if (to < 0 || to >= n)
        return -1;
    int other = t[to].group;
    if (other && !own && !groups[other].folded) {
        t[i].group = other;
        return i;
    }
    while (other && in_group(t, n, to + by, other))
        to += by;
    carry(t, i, to);
    return to;
}

int tabs_step_group(Tab *t, int n, int i, int by)
{
    int own = t[i].group, first = i, last = i;
    while (own && in_group(t, n, first - 1, own))
        first--;
    while (own && in_group(t, n, last + 1, own))
        last++;
    int to = by < 0 ? first - 1 : last + 1, size = 1;
    if (to < 0 || to >= n)
        return -1;
    for (int other = t[to].group; other && in_group(t, n, to + by * size, other);)
        size++;
    for (int k = 0; k < size; k++) /* what is beside it goes to its other side */
        carry(t, by < 0 ? first - 1 - k : last + 1 + k, by < 0 ? last - k : first + k);
    return i + by * size;
}

int tabs_place(Tab *t, int n, int i, int to)
{
    int group = t[to].group;
    if (i == to)
        return i;
    t[i].group = group;
    carry(t, i, to);
    const Pane *p = t[to].cell[0][0];
    tabs_gather(t, n);
    for (int k = 0; k < n; k++)
        if (t[k].cell[0][0] == p)
            return k;
    return to;
}

int tabs_join(Tab *t, int n, int i, int group)
{
    int beside = group ? group : t[i].group, last = -1;
    for (int k = 0; k < n; k++)
        if (k != i && beside && t[k].group == beside)
            last = k;
    t[i].group = group;
    if (last < 0)
        return i;
    int to = last < i ? last + 1 : last;
    carry(t, i, to);
    return to;
}

static int gap = 1; /* columns between two side by side */

void tab_close(bool yes) { gap = !yes; }

/* The size of the first one of two. */
static int first(int whole, int per_cent, bool column)
{
    int room = column ? whole - gap : whole, least = imin(column ? 20 : 4, room / 2);
    return iclamp(whole * per_cent / 100, least, room - least);
}

static Area divided(Area a, int per_cent, bool column, bool second)
{
    int n = first(column ? a.w : a.h, per_cent, column);
    if (column)
        return second ? (Area){a.x + n + gap, a.y, a.w - n - gap, a.h} : (Area){a.x, a.y, n, a.h};
    return second ? (Area){a.x, a.y + n, a.w, a.h - n} : (Area){a.x, a.y, a.w, n};
}

Area tab_half(const Tab *t, int half, Area in)
{
    return t->cell[1][0] ? divided(in, t->middle, t->beside, half) : in;
}

Area tab_block(const Tab *t, const Pane *p, Area in)
{
    int half = tab_half_of(t, p);
    if (half < 0)
        return in;
    Area a = tab_half(t, half, in);
    return t->cell[half][1] ? divided(a, t->inner[half], !t->beside, t->cell[half][1] == p) : a;
}

static Line line_of(Area a, int *at, bool column, int half)
{
    Area b = divided(a, *at, column, true);
    return column ? (Line){true, half, b.x - 1, a.y, a.h, at, a.x - !gap, a.w} : (Line){false, half, a.x, b.y, a.w, at, a.y, a.h};
}

int tab_lines(Tab *t, Area in, Line out[3])
{
    int n = 0;
    if (!t->cell[1][0])
        return 0;
    out[n++] = line_of(in, &t->middle, t->beside, -1);
    for (int i = 0; i < 2; i++)
        if (t->cell[i][1])
            out[n++] = line_of(tab_half(t, i, in), &t->inner[i], !t->beside, i);
    return n;
}

Pane *tab_next_to(const Tab *t, const Pane *p, Area in, int dx, int dy)
{
    Pane *all[TAB_PANES], *found = NULL;
    Area a = tab_block(t, p, in);
    int n = tab_panes(t, all), x = a.x + a.w / 2, y = a.y + a.h / 2;
    for (int i = 0; i < n; i++) {
        Area b = tab_block(t, all[i], in);
        bool there = dx ? (dx < 0 ? b.x + b.w <= a.x : b.x >= a.x + a.w) : dy < 0 ? b.y + b.h <= a.y : b.y >= a.y + a.h;
        if (there && (!found || (dx ? y >= b.y && y < b.y + b.h : x >= b.x && x < b.x + b.w)))
            found = all[i];
    }
    return found;
}

Pane *tab_swap_with(const Tab *t, const Pane *p, Area in, int dx, int dy)
{
    Pane *with = tab_next_to(t, p, in, dx, dy);
    int half = tab_half_of(t, p);
    return with && !t->cell[half][1] ? t->cell[!half][0] : with;
}
