#include "screen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "term.h"

static const struct dk_theme *theme;
static int depth;
static int most; /* what the terminal can show, also when the theme uses only its 16 colours */
static bool painted, ascii;

static VCell *now, *old;
static int W, H;
static bool all = true;
static int cur_x, cur_y;
static bool cur_on;

static char *out;
static size_t out_len, out_cap;

/* ---- colours ----------------------------------------------------------- */

void scr_theme(const struct dk_theme *t, int bits, bool paint)
{
    theme = t;
    depth = t->kind == DK_TERMINAL && bits ? 4 : bits;
    most = bits;
    painted = paint && depth >= 8;
    vt_colors(bits);
    vt_defaults(painted, t->c[DK_TEXT], t->c[DK_BG]);
    all = true;
}

void scr_ascii(bool on) { ascii = on; }
bool scr_ascii_only(void) { return ascii; }

static uint32_t role(int r)
{
    /* The 16 colours of the terminal; -1 is its own text or background. */
    static const signed char ansi[DK_COLORS] = {
        [DK_BG] = -1, [DK_PANEL] = -1, [DK_LINE] = 8, [DK_FAINT] = 8, [DK_DIM] = 8, [DK_TEXT] = -1,
        [DK_BRIGHT] = -1, [DK_ACCENT] = 6, [DK_ACCENT2] = 5, [DK_SEL_BG] = 4, [DK_SEL_FG] = 15,
        [DK_COOL] = 4, [DK_GOOD] = 2, [DK_WARN] = 3, [DK_BAD] = 1, [DK_S1] = 6, [DK_S2] = 2, [DK_S3] = 4,
        [DK_S4] = 5, [DK_S5] = 3, [DK_S6] = 3, [DK_S7] = 4, [DK_S8] = 6};
    if (depth == 0)
        return VC_DEFAULT;
    if (depth == 4)
        return ansi[r] < 0 ? VC_DEFAULT : VC_INDEX | (uint32_t)ansi[r];
    return r == DK_BG && !painted ? VC_DEFAULT : theme->c[r];
}

Style scr_style(int fg, int bg, int attr)
{
    return (Style){role(fg), role(bg), (uint8_t)attr};
}

Style scr_selected(void)
{
    return scr_style(DK_SEL_FG, DK_SEL_BG, depth == 0 ? VA_REVERSE : 0);
}

/* Colours 0-15 of a program in those of the theme. */
static uint32_t program_color(uint32_t c, bool bg)
{
    static const uint8_t roles[8] = {DK_DIM, DK_BAD, DK_GOOD, DK_WARN, DK_S3, DK_S4, DK_S1, DK_TEXT};
    if (c == VC_DEFAULT)
        return role(bg ? DK_BG : DK_TEXT);
    if (depth < 8 || !(c & VC_INDEX) || (c & 0xFF) > 15)
        return c;
    int n = (int)(c & 0xFF);
    if (n == 15)
        return theme->c[DK_BRIGHT];
    if (bg && n % 8 == 0)
        return theme->c[n ? DK_LINE : DK_PANEL];
    return theme->c[roles[n % 8]];
}

/* ---- drawing ----------------------------------------------------------- */

void scr_size(int w, int h)
{
    if (w == W && h == H)
        return;
    W = w;
    H = h;
    size_t n = (size_t)w * (size_t)h;
    now = xrealloc(now, n * sizeof *now);
    old = xrealloc(old, n * sizeof *old);
    all = true;
}

void scr_redraw(void) { all = true; }

static void put(int x, int y, VCell c)
{
    if (x >= 0 && x < W && y >= 0 && y < H)
        now[y * W + x] = c;
}

void scr_fill(int x, int y, int w, int h, Style s)
{
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++)
            put(i, j, (VCell){' ', s.fg, s.bg, s.attr});
}

void scr_clear(void)
{
    scr_fill(0, 0, W, H, scr_style(DK_TEXT, DK_BG, 0));
    cur_on = false;
}

static uint32_t visible(uint32_t cp)
{
    if (cp < 0x20 || (cp >= 0x7F && cp < 0xA0))
        return ascii ? '.' : 0xB7;
    if (cp >= 0xD800 && cp <= 0xDFFF) /* a byte that is not UTF-8 */
        return ascii ? '?' : 0xFFFD;
    return cp;
}

int scr_width(const char *text)
{
    size_t n = strlen(text);
    int w = 0;
    uint32_t cp;
    for (size_t i = 0; i < n;) {
        i += (size_t)utf8_decode(text + i, n - i, &cp);
        w += vt_width(visible(cp));
    }
    return w;
}

int scr_text(int x, int y, int w, Style s, const char *text)
{
    size_t n = strlen(text);
    int used = 0;
    uint32_t cp;
    for (size_t i = 0; i < n;) {
        i += (size_t)utf8_decode(text + i, n - i, &cp);
        cp = visible(cp);
        int cw = vt_width(cp);
        if (cw == 0) /* marks on top of a letter are left out */
            continue;
        if (used + cw > w)
            break;
        put(x + used, y, (VCell){cp, s.fg, s.bg, s.attr});
        if (cw == 2)
            put(x + used + 1, y, (VCell){0, s.fg, s.bg, (uint8_t)(s.attr | VA_RIGHT)});
        used += cw;
    }
    return used;
}

int scr_tail(int x, int y, int w, Style s, const char *text)
{
    int over = scr_width(text) - w;
    if (over <= 0 || w < 1)
        return scr_text(x, y, w, s, text);
    size_t n = strlen(text), i = 0;
    uint32_t cp;
    for (over++; over > 0 && i < n;) {
        i += (size_t)utf8_decode(text + i, n - i, &cp);
        over -= vt_width(visible(cp));
    }
    scr_text(x, y, 1, s, ascii ? "<" : "…");
    return 1 + scr_text(x + 1, y, w - 1, s, text + i);
}

int scr_from(int x, int y, int w, Style s, const char *text, int skip)
{
    size_t n = strlen(text), i = 0;
    uint32_t cp;
    while (skip > 0 && i < n) {
        i += (size_t)utf8_decode(text + i, n - i, &cp);
        skip -= vt_width(visible(cp));
    }
    int in = skip < 0; /* half of a wide character is left out */
    return in + scr_text(x + in, y, w - in, s, text + i);
}

void scr_vline(int x, int y, int h, Style s)
{
    for (int j = 0; j < h; j++)
        put(x, y + j, (VCell){ascii ? '|' : 0x2502, s.fg, s.bg, s.attr});
}

void scr_hline(int x, int y, int w, Style s)
{
    for (int i = 0; i < w; i++)
        put(x + i, y, (VCell){ascii ? '-' : 0x2500, s.fg, s.bg, s.attr});
}

void scr_meet(int x, int y, int from)
{
    /* By the directions where the line goes. */
    static const uint16_t line[16] = {0, 0, 0, 0x2502, 0, 0x2518, 0x2510, 0x2524, 0, 0x2514, 0x250C, 0x251C, 0x2500, 0x2534, 0x252C, 0x253C};
    if (x < 0 || x >= W || y < 0 || y >= H)
        return;
    VCell c = now[y * W + x];
    if (ascii && (c.ch == '|' || c.ch == '-')) {
        c.ch = '+';
    } else {
        int is = 0;
        while (is < 16 && (!line[is] || line[is] != c.ch))
            is++;
        if (is == 16)
            return;
        c.ch = line[is | from];
    }
    put(x, y, c);
}

void scr_frame(int x, int y, int w, int h, Style s)
{
    for (int i = x + 1; i < x + w - 1; i++) {
        put(i, y, (VCell){ascii ? '-' : 0x2500, s.fg, s.bg, 0});
        put(i, y + h - 1, (VCell){ascii ? '-' : 0x2500, s.fg, s.bg, 0});
    }
    scr_vline(x, y + 1, h - 2, s);
    scr_vline(x + w - 1, y + 1, h - 2, s);
    put(x, y, (VCell){ascii ? '+' : 0x256D, s.fg, s.bg, 0});
    put(x + w - 1, y, (VCell){ascii ? '+' : 0x256E, s.fg, s.bg, 0});
    put(x, y + h - 1, (VCell){ascii ? '+' : 0x2570, s.fg, s.bg, 0});
    put(x + w - 1, y + h - 1, (VCell){ascii ? '+' : 0x256F, s.fg, s.bg, 0});
}

static uint32_t rgb(uint32_t c, bool bg)
{
    return c == VC_DEFAULT ? theme->c[bg ? DK_BG : DK_TEXT] : c & VC_INDEX ? vt_palette((int)(c & 0xFF)) : c;
}

void scr_bar(int x, int y, int h, int total, int first, int page, Style s)
{
    if (total <= page || h < 2)
        return;
    int len = iclamp((int)((int64_t)h * page / total), 1, h - 1);
    int at = (int)(((int64_t)(h - len) * first + (total - page) / 2) / (total - page));
    at = iclamp(at, first > 0, h - len - (first < total - page)); /* the ends only at the ends */
    for (int i = 0; i < len; i++)
        put(x, y + imax(at, 0) + i, (VCell){ascii ? '#' : 0x2503, s.fg, s.bg, s.attr});
}

/* Darkens what is to the right of a window and below it, but not the last line. */
static void shadow(int x, int y, int w, int h)
{
    for (int j = y + 1; depth >= 8 && j <= y + h && j < H - 1; j++)
        for (int i = j == y + h ? x + 2 : x + w; i < x + w + 2; i++)
            if (i >= 0 && i < W && j >= 0) {
                VCell *c = &now[j * W + i];
                c->fg = dk_mix(rgb(c->fg, false), 0, 0.5);
                c->bg = dk_mix(rgb(c->bg, true), 0, 0.5);
                c->attr &= (uint8_t)~VA_RIGHT;
                if (!c->ch)
                    c->ch = ' ';
            }
}

void scr_box(int x, int y, int w, int h, const char *title)
{
    shadow(x, y, w, h);
    scr_fill(x, y, w, h, scr_style(DK_TEXT, DK_PANEL, 0));
    scr_frame(x, y, w, h, scr_style(DK_ACCENT, DK_PANEL, 0));
    char t[160];
    snprintf(t, sizeof t, " %s ", title);
    scr_text(x + 2, y, w - 4, scr_style(DK_BRIGHT, DK_PANEL, VA_BOLD), t);
}

void scr_cell(int x, int y, const VCell *c)
{
    put(x, y, (VCell){c->ch, program_color(c->fg, false), program_color(c->bg, true), c->attr});
}

void scr_ends(int x, int y, int w, uint32_t left, uint32_t right, int outside)
{
    if (!left || w < 2 || x < 0 || x + w > W || y < 0 || y >= H)
        return;
    uint32_t body = now[y * W + x].bg;
    if (depth == 0 || body == VC_DEFAULT) /* it cannot be the color of a letter */
        return;
    put(x, y, (VCell){left, body, role(outside), 0});
    put(x + w - 1, y, (VCell){right, body, role(outside), 0});
}

void scr_dim(int x, int y, int w, int h)
{
    if (depth < 8)
        return;
    for (int j = imax(y, 0); j < imin(y + h, H); j++)
        for (int i = imax(x, 0); i < imin(x + w, W); i++) {
            VCell *c = &now[j * W + i];
            c->fg = dk_mix(rgb(c->fg, false), rgb(c->bg, true), 0.3);
        }
}

bool scr_plain(void) { return depth == 0; }
bool scr_fine(void) { return depth >= 8; }

void scr_tint(int x, int y, int w, int to)
{
    for (int i = imax(x, 0); depth >= 8 && y >= 0 && y < H && i < imin(x + w, W); i++) {
        VCell *c = &now[y * W + i];
        c->bg = dk_mix(rgb(c->bg, true), theme->c[to], 0.16);
    }
}

void scr_mark(int x, int y, int w, bool chosen)
{
    for (int i = imax(x, 0); y >= 0 && y < H && i < imin(x + w, W); i++) {
        VCell *c = &now[y * W + i];
        if (chosen)
            c->attr ^= VA_REVERSE;
        else if (depth >= 8)
            c->bg = dk_mix(rgb(c->bg, true), theme->c[DK_WARN], 0.45);
        else
            c->attr |= VA_UNDERLINE;
    }
}

void scr_shine(int x, int y, int w, bool selected, double at)
{
    for (int i = 0; i < w; i++) {
        if (x + i < 0 || x + i >= W || y < 0 || y >= H)
            continue;
        VCell *c = &now[y * W + x + i];
        if (depth < 8) { /* no shades: one color, where it can be read */
            if (!selected)
                c->fg = role(DK_ACCENT);
            continue;
        }
        uint32_t own = rgb(c->fg, false), hue = dk_mix(theme->c[DK_ACCENT], theme->c[DK_ACCENT2], w > 1 ? (double)i / (w - 1) : 0);
        double far = at < 0 ? 9 : i + 1 > at ? i + 1 - at : at - i - 1, light = far < 2 ? 1 - far / 2 : 0;
        /* On the selected row the letters are bright, so there the gleam has more color. */
        c->fg = selected ? dk_mix(own, hue, 0.5 + 0.4 * light)
                         : dk_mix(dk_mix(own, hue, 0.65), theme->c[DK_BRIGHT], 0.85 * light);
    }
}

void scr_cursor(int x, int y, bool on)
{
    cur_x = x;
    cur_y = y;
    cur_on = on;
}

void scr_no_cursor(int x, int y, int w, int h)
{
    if (cur_x >= x && cur_x < x + w && cur_y >= y && cur_y < y + h)
        cur_on = false;
}

/* ---- pictures ---------------------------------------------------------- */

/* The cells of a picture have this and its number in the place of a letter, until they are sent. */
enum { PICTURE_CELL = 0x120000, PICTURES = 4, PARTS = 24, FIRST_ID = 0x64636f00 };

typedef struct { int x, y, w, h, from_x, from_y, from_w, from_h, cols, rows; } Part; /* cells; pixels */
typedef struct {
    uint64_t serial; /* 0: none */
    const void *owner;
    uint32_t id;     /* in the terminal */
    Part part[PARTS];
    int n;
} Shown;

static struct { Picture *p; int x, y; } pictures[PICTURES]; /* that are drawn now */
static int npictures;
static Shown on_terminal[PICTURES];
static int cell_w, cell_h;
static bool picture_waits;

void scr_picture_cell(int w, int h) { cell_w = w, cell_h = h; }
int scr_picture_wait(void) { return picture_waits ? 8 : -1; }

void scr_picture(Picture *p, int x, int y, int left, int top, int w, int h)
{
    int cols, rows;
    if (npictures == PICTURES || !cell_w)
        return;
    pic_cells(p, cell_w, cell_h, &cols, &rows);
    for (int j = imax(y, top); j < imin(y + rows, top + h); j++)
        for (int i = imax(x, left); i < imin(x + cols, left + w); i++)
            put(i, j, (VCell){PICTURE_CELL + (uint32_t)npictures, role(DK_TEXT), role(DK_BG), 0});
    pictures[npictures].p = p;
    pictures[npictures].x = x;
    pictures[npictures++].y = y;
}

/* The cells of a picture that are seen, as rectangles. They become spaces. */
static int picture_parts(int k, Part part[PARTS])
{
    const Picture *p = pictures[k].p;
    uint32_t is = PICTURE_CELL + (uint32_t)k;
    int n = 0, cols, rows;
    pic_cells(p, cell_w, cell_h, &cols, &rows);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            if (now[y * W + x].ch != is)
                continue;
            int w = 1, h = 1;
            while (x + w < W && now[y * W + x + w].ch == is)
                w++;
            for (bool full = true; full && y + h < H;) {
                for (int i = 0; i < w && full; i++)
                    full = now[(y + h) * W + x + i].ch == is;
                h += full;
            }
            for (int j = 0; j < h; j++)
                for (int i = 0; i < w; i++)
                    now[(y + j) * W + x + i].ch = ' ';
            if (n == PARTS)
                continue;
            int cx = x - pictures[k].x, cy = y - pictures[k].y;
            Part a = {.x = x, .y = y, .w = w, .h = h};
            if (p->cols) { /* made to fill its cells */
                a.from_x = (int)((int64_t)cx * p->from_w / cols);
                a.from_y = (int)((int64_t)cy * p->from_h / rows);
                a.from_w = imax((int)((int64_t)(cx + w) * p->from_w / cols) - a.from_x, 1);
                a.from_h = imax((int)((int64_t)(cy + h) * p->from_h / rows) - a.from_y, 1);
                a.cols = w;
                a.rows = h;
            } else {
                a.from_x = cx * cell_w;
                a.from_y = cy * cell_h;
                a.from_w = imin(w * cell_w, p->from_w - a.from_x);
                a.from_h = imin(h * cell_h, p->from_h - a.from_y);
            }
            a.from_x += p->from_x;
            a.from_y += p->from_y;
            part[n++] = a;
        }
    return n;
}

static void add(const char *s, size_t n);
static void adds(const char *s);

static void remove_picture(Shown *s)
{
    char b[64];
    snprintf(b, sizeof b, "\x1b_Ga=d,d=I,i=%u,q=2\x1b\\", s->id);
    if (s->serial)
        adds(b);
    s->serial = 0;
}

static void add_parts(Shown *s, const Part *part, int n)
{
    char b[240];
    for (int i = 0; i < n; i++) {
        const Part *a = &part[i];
        snprintf(b, sizeof b, "\x1b[%d;%dH\x1b_Ga=p,i=%u,p=%d,x=%d,y=%d,w=%d,h=%d,", a->y + 1, a->x + 1, s->id, i + 1,
                 a->from_x, a->from_y, a->from_w, a->from_h);
        adds(b);
        if (a->cols) {
            snprintf(b, sizeof b, "c=%d,r=%d,", a->cols, a->rows);
            adds(b);
        }
        adds("C=1,q=2\x1b\\");
    }
    for (int i = n; i < s->n; i++) {
        snprintf(b, sizeof b, "\x1b_Ga=d,d=i,i=%u,p=%d,q=2\x1b\\", s->id, i + 1);
        adds(b);
    }
    memcpy(s->part, part, (size_t)n * sizeof *part);
    s->n = n;
}

static bool give_picture(Picture *p, Shown *to)
{
    static uint32_t ids;
    char name[PIC_NAME], b[240];
    if (!pic_give(p, name))
        return false;
    char *text = base64(name, strlen(name));
    *to = (Shown){.serial = p->serial, .owner = p->owner, .id = FIRST_ID + ids++ % 128};
    snprintf(b, sizeof b, "\x1b_Ga=t,t=s,f=%d,s=%d,v=%d,S=%zu,i=%u,q=2%s;%s\x1b\\", p->format, p->w, p->h, p->size, to->id,
             p->packed ? ",o=z" : "", text);
    adds(b);
    free(text);
    return true;
}

/* What is on the terminal becomes what was drawn. The new one comes before the old one goes. */
static void add_pictures(void)
{
    Shown next[PICTURES] = {{0}};
    picture_waits = false;
    for (int i = 0; i < PICTURES && all; i++) /* the screen was emptied */
        remove_picture(&on_terminal[i]);
    for (int k = 0; k < npictures; k++) {
        const Picture *p = pictures[k].p;
        Part part[PARTS];
        memset(part, 0, sizeof part);
        int n = picture_parts(k, part), has = 0;
        while (has < PICTURES && !(on_terminal[has].serial && on_terminal[has].owner == p->owner))
            has++;
        Shown *was = has < PICTURES ? &on_terminal[has] : NULL;
        if (!n)
            continue;
        if (was && was->serial == p->serial) {
            if (was->n != n || memcmp(was->part, part, (size_t)n * sizeof *part) != 0)
                add_parts(was, part, n);
            next[k] = *was;
            was->serial = 0;
        } else if (pic_busy()) { /* the terminal is behind: this one is left out, if another comes */
            picture_waits = true;
            if (was && was->n == n && memcmp(was->part, part, (size_t)n * sizeof *part) == 0) {
                next[k] = *was;
                was->serial = 0;
            }
        } else if (give_picture(pictures[k].p, &next[k])) {
            add_parts(&next[k], part, n);
        }
    }
    for (int i = 0; i < PICTURES; i++)
        remove_picture(&on_terminal[i]);
    memcpy(on_terminal, next, sizeof next);
    npictures = 0;
}

void scr_no_pictures(void)
{
    out_len = 0;
    for (int i = 0; i < PICTURES; i++)
        remove_picture(&on_terminal[i]);
    if (out_len)
        term_write(out, out_len);
    pic_forget();
    npictures = 0;
    picture_waits = false;
}

/* ---- sending ----------------------------------------------------------- */

static void add(const char *s, size_t n)
{
    if (out_len + n > out_cap)
        out = xrealloc(out, out_cap = (out_len + n) * 2);
    memcpy(out + out_len, s, n);
    out_len += n;
}

static void adds(const char *s) { add(s, strlen(s)); }

static int nearest16(uint32_t c)
{
    int best = 0;
    long least = -1;
    for (int i = 0; i < 16; i++) {
        long d = 0;
        for (int s = 0; s < 24; s += 8) {
            long k = (long)(c >> s & 255) - (long)(vt_palette(i) >> s & 255);
            d += k * k;
        }
        if (least < 0 || d < least)
            least = d, best = i;
    }
    return best;
}

static void add_color(uint32_t c, bool bg)
{
    char b[40], v[32];
    if (depth == 0)
        return;
    if (c == VC_DEFAULT) {
        adds(bg ? ";49" : ";39");
        return;
    }
    int n = c & VC_INDEX ? (int)(c & 0xFF) : -1;
    if (depth == 4 && (most == 4 || (n >= 0 && n < 16))) { /* others are those of a program */
        if (n < 0 || n > 15)
            n = nearest16(n < 0 ? c : vt_palette(n));
        snprintf(b, sizeof b, ";%d", (n < 8 ? 30 + n : 82 + n) + (bg ? 10 : 0));
    } else if (n >= 0) {
        snprintf(b, sizeof b, ";%d;5;%d", bg ? 48 : 38, n);
    } else {
        /* The search for the nearest of 256 colours is slow: remember the results. */
        static struct { uint32_t c; int n; } memo[512];
        if (most == 8) {
            uint32_t k = (c * 2654435761u) >> 23;
            if (memo[k].c != c || !memo[k].n)
                memo[k].c = c, memo[k].n = dk_256(c);
            snprintf(b, sizeof b, ";%d;5;%d", bg ? 48 : 38, memo[k].n);
        } else {
            snprintf(b, sizeof b, ";%s", dk_sgr(v, sizeof v, c, bg, most));
        }
    }
    adds(b);
}

static void add_pen(const VCell *c)
{
    static const struct { uint8_t bit; const char *code; } at[] = {
        {VA_BOLD, ";1"}, {VA_DIM, ";2"}, {VA_ITALIC, ";3"}, {VA_UNDERLINE, ";4"},
        {VA_REVERSE, ";7"}, {VA_HIDDEN, ";8"}, {VA_STRIKE, ";9"}};
    /* Some terminals do not reverse other colours than their own 16, so it is done here. */
    bool swap = c->attr & VA_REVERSE && depth >= 8;
    adds("\x1b[0");
    for (int i = 0; i < LEN(at); i++)
        if (c->attr & at[i].bit && !(swap && at[i].bit == VA_REVERSE))
            adds(at[i].code);
    add_color(swap ? rgb(c->bg, true) : c->fg, false);
    add_color(swap ? rgb(c->fg, false) : c->bg, true);
    adds("m");
}

static bool same(const VCell *a, const VCell *b)
{
    return a->ch == b->ch && a->fg == b->fg && a->bg == b->bg && a->attr == b->attr;
}

static bool same_pen(const VCell *a, const VCell *b)
{
    return a->fg == b->fg && a->bg == b->bg && (a->attr & ~VA_RIGHT) == (b->attr & ~VA_RIGHT);
}

void scr_flush(void)
{
    char b[48];
    out_len = 0;
    adds("\x1b[?2026h\x1b[?25l"); /* shown at once by terminals that know how */
    size_t start = out_len;
    if (all)
        adds("\x1b[0m\x1b[2J");
    add_pictures();
    VCell pen = {0};
    bool have_pen = false;
    for (int y = 0; y < H; y++) {
        VCell *n = now + y * W, *o = old + y * W;
        int at = -1; /* column where the cursor of the terminal is, if it is known */
        for (int x = 0; x < W; x++) { /* halves of wide characters cut by a window */
            bool right = n[x].attr & VA_RIGHT;
            if (right && (x == 0 || n[x - 1].attr & VA_RIGHT || vt_width(n[x - 1].ch) != 2))
                n[x].attr &= (uint8_t)~VA_RIGHT, n[x].ch = ' ';
            else if (!right && vt_width(n[x].ch) == 2 && (x + 1 == W || !(n[x + 1].attr & VA_RIGHT)))
                n[x].ch = ' ';
        }
        for (int x = 0; x < W; x++) {
            bool wide = x + 1 < W && n[x + 1].attr & VA_RIGHT;
            if (n[x].attr & VA_RIGHT)
                continue;
            if (!all && same(&n[x], &o[x]) && (!wide || same(&n[x + 1], &o[x + 1])))
                continue;
            if (at != x) {
                snprintf(b, sizeof b, "\x1b[%d;%dH", y + 1, x + 1);
                adds(b);
            }
            if (!have_pen || !same_pen(&pen, &n[x])) {
                add_pen(&n[x]);
                pen = n[x];
                have_pen = true;
            }
            char u[4];
            uint32_t cp = n[x].ch < 0x20 ? ' ' : n[x].ch;
            add(u, (size_t)utf8_encode(cp, u));
            at = wide ? -1 : x + 1; /* terminals differ about wide characters */
        }
    }
    bool changed = out_len != start;
    static int px = -1, py = -1;
    static bool pon;
    if (cur_on) {
        snprintf(b, sizeof b, "\x1b[%d;%dH\x1b[?25h", cur_y + 1, cur_x + 1);
        adds(b);
    }
    adds("\x1b[?2026l");
    if (changed || cur_on != pon || (cur_on && (px != cur_x || py != cur_y)))
        term_write(out, out_len);
    px = cur_x, py = cur_y, pon = cur_on;
    memcpy(old, now, (size_t)W * (size_t)H * sizeof *old);
    all = false;
}
