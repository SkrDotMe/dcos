#include "text.h"

#include <stdlib.h>
#include <string.h>

int64_t text_first(const Vt *v) { return (int64_t)v->pushed - vt_history(v); }
int64_t text_last(const Vt *v) { return (int64_t)v->pushed + v->rows - 1; }
const VLine *text_line(const Vt *v, int64_t y) { return vt_line(v, (int)(y - (int64_t)v->pushed)); }

/* ---- finding ----------------------------------------------------------- */

/* Small letters of ASCII and Latin-1, Greek and Cyrillic without their rarer ones. */
static uint32_t small(uint32_t c)
{
    if ((c >= 'A' && c <= 'Z') || (c >= 0xc0 && c <= 0xde && c != 0xd7) || (c >= 0x391 && c <= 0x3a9) || (c >= 0x410 && c <= 0x42f))
        return c + 32;
    return c;
}

void needle_set(Needle *n, const char *text)
{
    size_t left = strlen(text);
    n->n = 0;
    n->any_case = true;
    while (left && n->n < LEN(n->c)) {
        uint32_t c;
        int used = utf8_decode(text, left, &c);
        text += used;
        left -= (size_t)used;
        n->c[n->n++] = c;
        n->any_case &= small(c) == c;
    }
}

/* Lines that go on in the next one, as one. */
typedef struct {
    uint32_t *c;
    TextSpot *at;
    int n;
    int64_t from, to; /* its lines */
} Whole;

enum { WHOLE_MAX = 1000 }; /* lines before and after: something may write without any line ends */

static void whole_line(const Vt *v, int64_t y, Whole *w)
{
    int64_t first = text_first(v), last = text_last(v);
    w->from = w->to = y;
    while (w->from > first && y - w->from < WHOLE_MAX && text_line(v, w->from - 1)->wrapped)
        w->from--;
    while (w->to < last && w->to - y < WHOLE_MAX && text_line(v, w->to)->wrapped)
        w->to++;
    size_t cells = 0;
    for (int64_t i = w->from; i <= w->to; i++)
        cells += (size_t)text_line(v, i)->n;
    w->c = xrealloc(w->c, (cells + 1) * sizeof *w->c);
    w->at = xrealloc(w->at, (cells + 1) * sizeof *w->at);
    w->n = 0;
    for (int64_t i = w->from; i <= w->to; i++) {
        const VLine *l = text_line(v, i);
        for (int x = 0; x < l->n; x++)
            if (!(l->c[x].attr & VA_RIGHT)) {
                w->c[w->n] = l->c[x].ch ? l->c[x].ch : ' ';
                w->at[w->n++] = (TextSpot){i, x};
            }
    }
}

static bool here(const Whole *w, const Needle *n, int i)
{
    if (i + n->n > w->n)
        return false;
    for (int k = 0; k < n->n; k++)
        if ((n->any_case ? small(w->c[i + k]) : w->c[i + k]) != n->c[k])
            return false;
    return true;
}

static int compare(TextSpot a, TextSpot b) { return a.y != b.y ? a.y < b.y ? -1 : 1 : a.x < b.x ? -1 : a.x > b.x; }

bool text_find(const Vt *v, const Needle *n, TextSpot *at, int by)
{
    Whole w = {0};
    bool found = false;
    int64_t first = text_first(v), last = text_last(v);
    int64_t y = at->y < first ? first : at->y > last ? last : at->y;
    while (n->n && !found && y >= first && y <= last) {
        whole_line(v, y, &w);
        for (int k = 0; k < w.n && !found; k++) {
            int i = by < 0 ? w.n - 1 - k : k;
            if (compare(w.at[i], *at) * by > 0 && here(&w, n, i)) {
                *at = w.at[i];
                found = true;
            }
        }
        y = by < 0 ? w.from - 1 : w.to + 1;
    }
    free(w.c);
    free(w.at);
    return found;
}

void text_hits(const Vt *v, const Needle *n, int64_t y, bool *hit, int cols)
{
    Whole w = {0};
    memset(hit, 0, (size_t)cols * sizeof *hit);
    if (!n->n || y < text_first(v) || y > text_last(v))
        return;
    whole_line(v, y, &w);
    for (int i = 0; i < w.n; i++) {
        if (w.at[i].y > y)
            break;
        /* One that began on the line before may go on here. */
        if (w.at[i].y < y - (n->n - 1) / imax(v->cols / 2, 1) - 1 || !here(&w, n, i))
            continue;
        for (int k = i; k < i + n->n; k++)
            if (w.at[k].y == y && w.at[k].x < cols) {
                hit[w.at[k].x] = true;
                if (w.at[k].x + 1 < cols && w.at[k].x + 1 < text_line(v, y)->n && text_line(v, y)->c[w.at[k].x + 1].attr & VA_RIGHT)
                    hit[w.at[k].x + 1] = true;
            }
    }
    free(w.c);
    free(w.at);
}

/* ---- moving ------------------------------------------------------------ */

static bool blank_at(const Vt *v, TextSpot s)
{
    const VLine *l = text_line(v, s.y);
    return s.x >= l->n || (l->c[s.x].ch <= ' ' && !(l->c[s.x].attr & VA_RIGHT));
}

static bool step(const Vt *v, TextSpot *s, int by)
{
    if (by > 0 && s->x + 1 < v->cols) {
        s->x++;
    } else if (by < 0 && s->x > 0) {
        s->x--;
    } else if (by > 0 ? s->y < text_last(v) : s->y > text_first(v)) {
        s->y += by;
        s->x = by > 0 ? 0 : v->cols - 1;
    } else {
        return false;
    }
    return true;
}

static bool begins(const Vt *v, TextSpot s) { return !blank_at(v, s) && (!s.x || blank_at(v, (TextSpot){s.y, s.x - 1})); }

void text_word(const Vt *v, TextSpot *at, int by)
{
    TextSpot s = *at;
    while (step(v, &s, by))
        if (begins(v, s)) {
            *at = s;
            return;
        }
}

/* ---- copying ----------------------------------------------------------- */

bool text_part(const Vt *v, TextSpot a, TextSpot b, TextKind kind, int64_t y, int *from, int *to)
{
    if (compare(a, b) > 0) {
        TextSpot t = a;
        a = b;
        b = t;
    }
    if (y < a.y || y > b.y)
        return false;
    *from = kind == TEXT_BLOCK ? imin(a.x, b.x) : kind == TEXT_RUN && y == a.y ? a.x : 0;
    *to = kind == TEXT_BLOCK ? imax(a.x, b.x) : kind == TEXT_RUN && y == b.y ? b.x : v->cols - 1;
    const VLine *l = text_line(v, y);
    if (*from > 0 && *from < l->n && l->c[*from].attr & VA_RIGHT) /* the whole of a wide letter */
        (*from)--;
    if (*to + 1 < l->n && l->c[*to + 1].attr & VA_RIGHT)
        (*to)++;
    return true;
}

char *text_copy(const Vt *v, TextSpot a, TextSpot b, TextKind kind, size_t *n, int *lines)
{
    char *s = xmalloc(1);
    int64_t first = text_first(v), last = text_last(v), top = a.y < b.y ? a.y : b.y, end = a.y < b.y ? b.y : a.y;
    *n = 0;
    *lines = 0;
    for (int64_t y = top < first ? first : top; y <= end && y <= last; y++) {
        const VLine *l = text_line(v, y);
        int from, to;
        if (!text_part(v, a, b, kind, y, &from, &to))
            continue;
        to = imin(to + 1, l->n);
        bool on = l->wrapped && kind != TEXT_BLOCK && to == l->n && y < end; /* it goes on in the next line */
        while (!on && to > from && l->c[to - 1].ch <= ' ' && !(l->c[to - 1].attr & VA_RIGHT))
            to--;
        s = xrealloc(s, *n + (size_t)imax(to - from, 0) * 4 + 2);
        for (int i = from; i < to; i++)
            if (!(l->c[i].attr & VA_RIGHT))
                *n += (size_t)utf8_encode(l->c[i].ch ? l->c[i].ch : ' ', s + *n);
        if (on)
            continue;
        ++*lines;
        if (y < end || kind == TEXT_LINES)
            s[(*n)++] = '\n';
    }
    s[*n] = 0;
    return s;
}
