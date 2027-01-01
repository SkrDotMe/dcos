/* vt.c - xterm-like terminal emulation: the parser, the screens and the history.
 *
 * Enough of xterm for shells, editors, pagers and full-screen programs such
 * as vim, less, htop, mc and nano. The program is told TERM=xterm-256color. */
#include "vt.h"
#include "dckit.h"
#include "picture.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "term.h"

enum { S_GROUND, S_ESC, S_ESC_INT, S_CSI, S_OSC, S_STR, S_OSC_ESC, S_STR_ESC };
enum { OSC_MAX = 1 << 20 };

/* ---- widths ------------------------------------------------------------ */

static bool in(uint32_t cp, const uint32_t (*r)[2], int n)
{
    int lo = 0, hi = n - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (cp < r[m][0])
            hi = m - 1;
        else if (cp > r[m][1])
            lo = m + 1;
        else
            return true;
    }
    return false;
}

/* Close to what the C library's wcwidth() says, which is what programs use. */
int vt_width(uint32_t cp)
{
    static const uint32_t zero[][2] = {
        {0x0300, 0x036F}, {0x0483, 0x0489}, {0x0591, 0x05BD}, {0x05BF, 0x05BF}, {0x05C1, 0x05C2},
        {0x05C4, 0x05C5}, {0x05C7, 0x05C7}, {0x0610, 0x061A}, {0x064B, 0x065F}, {0x0670, 0x0670},
        {0x06D6, 0x06DC}, {0x06DF, 0x06E4}, {0x06E7, 0x06E8}, {0x06EA, 0x06ED}, {0x0711, 0x0711},
        {0x0730, 0x074A}, {0x0900, 0x0902}, {0x093A, 0x093A}, {0x093C, 0x093C}, {0x0941, 0x0948},
        {0x094D, 0x094D}, {0x0951, 0x0957}, {0x0E31, 0x0E31}, {0x0E34, 0x0E3A}, {0x0E47, 0x0E4E},
        {0x1AB0, 0x1AFF}, {0x1DC0, 0x1DFF}, {0x200B, 0x200F}, {0x202A, 0x202E}, {0x2060, 0x2064},
        {0x20D0, 0x20F0}, {0xFE00, 0xFE0F}, {0xFE20, 0xFE2F}, {0xFEFF, 0xFEFF}, {0xE0100, 0xE01EF}};
    static const uint32_t wide[][2] = {
        {0x1100, 0x115F}, {0x231A, 0x231B}, {0x2329, 0x232A}, {0x23E9, 0x23EC}, {0x23F0, 0x23F0},
        {0x23F3, 0x23F3}, {0x25FD, 0x25FE}, {0x2614, 0x2615}, {0x2648, 0x2653}, {0x267F, 0x267F},
        {0x2693, 0x2693}, {0x26A1, 0x26A1}, {0x26AA, 0x26AB}, {0x26BD, 0x26BE}, {0x26C4, 0x26C5},
        {0x26CE, 0x26CE}, {0x26D4, 0x26D4}, {0x26EA, 0x26EA}, {0x26F2, 0x26F3}, {0x26F5, 0x26F5},
        {0x26FA, 0x26FA}, {0x26FD, 0x26FD}, {0x2705, 0x2705}, {0x270A, 0x270B}, {0x2728, 0x2728},
        {0x274C, 0x274C}, {0x274E, 0x274E}, {0x2753, 0x2755}, {0x2757, 0x2757}, {0x2795, 0x2797},
        {0x27B0, 0x27B0}, {0x27BF, 0x27BF}, {0x2B1B, 0x2B1C}, {0x2B50, 0x2B50}, {0x2B55, 0x2B55},
        {0x2E80, 0x303E}, {0x3041, 0x33FF}, {0x3400, 0x4DBF}, {0x4E00, 0x9FFF}, {0xA000, 0xA4CF},
        {0xA960, 0xA97F}, {0xAC00, 0xD7A3}, {0xF900, 0xFAFF}, {0xFE10, 0xFE19}, {0xFE30, 0xFE6F},
        {0xFF00, 0xFF60}, {0xFFE0, 0xFFE6}, {0x16FE0, 0x16FE4}, {0x17000, 0x18CFF}, {0x1B000, 0x1B2FF},
        {0x1F004, 0x1F004}, {0x1F0CF, 0x1F0CF}, {0x1F18E, 0x1F18E}, {0x1F191, 0x1F19A},
        {0x1F200, 0x1F251}, {0x1F300, 0x1F320}, {0x1F32D, 0x1F335}, {0x1F337, 0x1F37C},
        {0x1F37E, 0x1F393}, {0x1F3A0, 0x1F3CA}, {0x1F3CF, 0x1F3D3}, {0x1F3E0, 0x1F3F0},
        {0x1F3F4, 0x1F3F4}, {0x1F3F8, 0x1F43E}, {0x1F440, 0x1F440}, {0x1F442, 0x1F4FC},
        {0x1F4FF, 0x1F53D}, {0x1F54B, 0x1F54E}, {0x1F550, 0x1F567}, {0x1F57A, 0x1F57A},
        {0x1F595, 0x1F596}, {0x1F5A4, 0x1F5A4}, {0x1F5FB, 0x1F64F}, {0x1F680, 0x1F6C5},
        {0x1F6CC, 0x1F6CC}, {0x1F6D0, 0x1F6D2}, {0x1F6D5, 0x1F6D7}, {0x1F6EB, 0x1F6EC},
        {0x1F6F4, 0x1F6FC}, {0x1F7E0, 0x1F7EB}, {0x1F90C, 0x1F93A}, {0x1F93C, 0x1F945},
        {0x1F947, 0x1F9FF}, {0x1FA70, 0x1FAFF}, {0x20000, 0x2FFFD}, {0x30000, 0x3FFFD}};
    if (cp < 0x300)
        return cp < 0x20 || (cp >= 0x7F && cp < 0xA0) ? 0 : 1;
    if (in(cp, zero, LEN(zero)))
        return 0;
    return in(cp, wide, LEN(wide)) ? 2 : 1;
}

/* ---- colours ----------------------------------------------------------- */

static bool defaults_known;
static uint32_t default_fg, default_bg;

void vt_defaults(bool known, uint32_t fg, uint32_t bg)
{
    defaults_known = known;
    default_fg = fg;
    default_bg = bg;
}

static int color_bits = 24;

void vt_colors(int bits) { color_bits = bits; }

uint32_t vt_palette(int i)
{
    /* The VGA colours of a DOS box: light grey on black. */
    static const uint32_t base[16] = {
        0x000000, 0xAA0000, 0x00AA00, 0xAA5500, 0x0000AA, 0xAA00AA, 0x00AAAA, 0xAAAAAA,
        0x555555, 0xFF5555, 0x55FF55, 0xFFFF55, 0x5555FF, 0xFF55FF, 0x55FFFF, 0xFFFFFF};
    if (i < 16)
        return base[i];
    if (i < 232) {
        static const int lv[6] = {0, 95, 135, 175, 215, 255};
        i -= 16;
        return (uint32_t)(lv[i / 36] << 16 | lv[i / 6 % 6] << 8 | lv[i % 6]);
    }
    int g = 8 + (i - 232) * 10;
    return (uint32_t)(g << 16 | g << 8 | g);
}

/* ---- lines ------------------------------------------------------------- */

static VCell blank(const Vt *v)
{
    return (VCell){' ', VC_DEFAULT, v->pen.bg, 0};
}

static void line_fill(VLine *l, int from, int to, VCell c)
{
    for (int i = imax(from, 0); i < to && i < l->n; i++)
        l->c[i] = c;
}

static void line_size(VLine *l, int n, VCell fill)
{
    if (l->n == n)
        return;
    l->c = xrealloc(l->c, (size_t)imax(n, 1) * sizeof *l->c);
    for (int i = l->n; i < n; i++)
        l->c[i] = fill;
    l->n = n;
}

static void line_clear(const Vt *v, VLine *l)
{
    line_size(l, v->cols, blank(v));
    line_fill(l, 0, l->n, blank(v));
    l->wrapped = false;
    l->prompt = l->output = l->at = 0;
}

/* The ring buffer of old lines. */
static VLine *hist_at(const Vt *v, int i) { return &v->hist[(v->hfirst + i) % v->hmax]; }

/* Moves screen line l into the history and gives back an empty line for it. */
static void hist_push(Vt *v, VLine *l)
{
    if (!v->hmax) {
        if (v->picture && !v->picture->alt)
            v->picture->line--;
        line_clear(v, l);
        return;
    }
    VLine *slot;
    if (v->hn < v->hmax) {
        slot = hist_at(v, v->hn++);
    } else {
        slot = hist_at(v, 0);
        v->hfirst = (v->hfirst + 1) % v->hmax;
    }
    int keep = l->n; /* trailing blanks are not kept */
    while (keep > 0 && l->c[keep - 1].ch == ' ' && l->c[keep - 1].bg == VC_DEFAULT && !l->c[keep - 1].attr)
        keep--;
    VLine old = *slot;
    *slot = *l;
    slot->n = keep;
    free(old.c);
    l->c = NULL;
    l->n = 0;
    line_clear(v, l);
    v->pushed++;
}

void vt_push_history(Vt *v, const VCell *c, int n, bool wrapped)
{
    VLine l = {.c = xmalloc((size_t)imax(n, 1) * sizeof *c), .n = n, .wrapped = wrapped};
    memcpy(l.c, c, (size_t)n * sizeof *c);
    hist_push(v, &l);
    free(l.c);
}

void vt_clear_history(Vt *v)
{
    for (int i = 0; i < v->hn; i++)
        free(hist_at(v, i)->c), *hist_at(v, i) = (VLine){0};
    v->hn = v->hfirst = 0;
    v->cleared = true;
}

int vt_history(const Vt *v) { return v->on_alt ? 0 : v->hn; }

const VLine *vt_line(const Vt *v, int y)
{
    if (y >= 0)
        return &v->lines[imin(y, v->rows - 1)];
    return hist_at(v, v->hn + imax(y, -v->hn));
}

/* ---- scrolling --------------------------------------------------------- */

/* n lines up inside rows top..bot; what leaves the top of the main screen goes
 * into the history. */
static void scroll_up(Vt *v, int top, int bot, int n)
{
    n = imin(n, bot - top + 1);
    if (v->picture && v->on_alt && v->picture->alt && top == 0 && bot == v->rows - 1)
        v->picture->line -= n;
    for (int k = 0; k < n; k++) {
        VLine first = v->lines[top];
        if (!v->on_alt && top == 0)
            hist_push(v, &first);
        else
            line_clear(v, &first);
        memmove(&v->lines[top], &v->lines[top + 1], (size_t)(bot - top) * sizeof *v->lines);
        v->lines[bot] = first;
        line_clear(v, &v->lines[bot]);
    }
}

static void scroll_down(Vt *v, int top, int bot, int n)
{
    n = imin(n, bot - top + 1);
    for (int k = 0; k < n; k++) {
        VLine last = v->lines[bot];
        memmove(&v->lines[top + 1], &v->lines[top], (size_t)(bot - top) * sizeof *v->lines);
        v->lines[top] = last;
        line_clear(v, &v->lines[top]);
    }
}

static void index_down(Vt *v)
{
    if (v->y == v->bot)
        scroll_up(v, v->top, v->bot, 1);
    else if (v->y < v->rows - 1)
        v->y++;
}

static void index_up(Vt *v)
{
    if (v->y == v->top)
        scroll_down(v, v->top, v->bot, 1);
    else if (v->y > 0)
        v->y--;
}

/* ---- cursor ------------------------------------------------------------ */

static void move_to(Vt *v, int x, int y)
{
    int lo = v->origin ? v->top : 0, hi = v->origin ? v->bot : v->rows - 1;
    v->x = iclamp(x, 0, v->cols - 1);
    v->y = iclamp(y, lo, hi);
    v->wrapnext = false;
}

static void save_cursor(Vt *v)
{
    int i = v->on_alt;
    v->saved[i].x = v->x;
    v->saved[i].y = v->y;
    v->saved[i].pen = v->pen;
    v->saved[i].origin = v->origin;
    v->saved[i].wrapnext = v->wrapnext;
    memcpy(v->saved[i].charset, v->charset, sizeof v->charset);
    v->saved[i].gl = v->gl;
}

static void restore_cursor(Vt *v)
{
    int i = v->on_alt;
    v->pen = v->saved[i].pen;
    v->origin = v->saved[i].origin;
    memcpy(v->charset, v->saved[i].charset, sizeof v->charset);
    v->gl = v->saved[i].gl;
    v->x = iclamp(v->saved[i].x, 0, v->cols - 1);
    v->y = iclamp(v->saved[i].y, 0, v->rows - 1);
    v->wrapnext = v->saved[i].wrapnext && v->x == v->cols - 1;
}

static void set_alt(Vt *v, bool on, bool clear)
{
    v->had_alt |= on;
    if (on == v->on_alt)
        return;
    if (v->picture && v->picture->alt)
        pic_drop(v);
    v->on_alt = on;
    v->lines = on ? v->alt : v->main;
    if (on && clear)
        for (int i = 0; i < v->rows; i++)
            line_clear(v, &v->alt[i]);
    v->top = 0;
    v->bot = v->rows - 1;
}

/* ---- writing letters --------------------------------------------------- */

/* Breaks a wide character that is half overwritten. */
static void unwide(Vt *v, VLine *l, int x)
{
    if (x < 0 || x >= l->n)
        return;
    if (l->c[x].attr & VA_RIGHT) {
        if (x > 0)
            l->c[x - 1] = blank(v);
        l->c[x] = blank(v);
    } else if (x + 1 < l->n && (l->c[x + 1].attr & VA_RIGHT)) {
        l->c[x + 1] = blank(v);
    }
}

static uint32_t line_drawing(uint32_t c)
{
    static const uint16_t map[] = {
        0x25C6, 0x2592, 0x2409, 0x240C, 0x240D, 0x240A, 0x00B0, 0x00B1, 0x2424, 0x240B, 0x2518,
        0x2510, 0x250C, 0x2514, 0x253C, 0x23BA, 0x23BB, 0x2500, 0x23BC, 0x23BD, 0x251C, 0x2524,
        0x2534, 0x252C, 0x2502, 0x2264, 0x2265, 0x03C0, 0x2260, 0x00A3, 0x00B7};
    if (c == '_')
        return ' ';
    return c >= '`' && c <= '~' ? map[c - '`'] : c;
}

static void print(Vt *v, uint32_t cp)
{
    if (v->charset[v->gl] == '0')
        cp = line_drawing(cp);
    int w = vt_width(cp);
    if (w == 0)
        return; /* combining marks: the letter before keeps its look */
    if (v->wrapnext && v->autowrap) {
        v->lines[v->y].wrapped = true;
        index_down(v);
        v->x = 0;
    }
    v->wrapnext = false;
    if (w == 2 && v->x == v->cols - 1) {
        if (v->cols < 2)
            return;
        if (v->autowrap) {
            line_fill(&v->lines[v->y], v->x, v->cols, blank(v));
            v->lines[v->y].wrapped = true;
            index_down(v);
            v->x = 0;
        } else {
            v->x--;
        }
    }
    VLine *l = &v->lines[v->y];
    if (v->insert) {
        int x = v->x;
        memmove(&l->c[x + w], &l->c[x], (size_t)imax(v->cols - x - w, 0) * sizeof *l->c);
    }
    unwide(v, l, v->x);
    if (w == 2)
        unwide(v, l, v->x + 1);
    VCell c = v->pen;
    c.ch = cp;
    l->c[v->x] = c;
    if (w == 2) {
        c.ch = 0;
        c.attr |= VA_RIGHT;
        l->c[v->x + 1] = c;
    }
    v->last = cp;
    v->x += w;
    if (v->x >= v->cols) {
        v->x = v->cols - 1;
        v->wrapnext = v->autowrap;
    }
}

/* ---- control characters ------------------------------------------------ */

static void tab(Vt *v, int n)
{
    while (n-- > 0) {
        int x = v->x + 1;
        while (x < v->cols - 1 && !v->tabs[x])
            x++;
        v->x = imin(x, v->cols - 1);
    }
}

static void control(Vt *v, unsigned char c)
{
    switch (c) {
    case 7: v->bell = true; break;
    case 8:
        if (v->x > 0)
            v->x--;
        v->wrapnext = false;
        break;
    case 9: tab(v, 1); break;
    case 10: case 11: case 12:
        index_down(v);
        if (v->newline_mode)
            v->x = 0;
        v->wrapnext = false;
        break;
    case 13: v->x = 0; v->wrapnext = false; break;
    case 14: v->gl = 1; break;
    case 15: v->gl = 0; break;
    }
}

/* ---- erasing ----------------------------------------------------------- */

static void erase_display(Vt *v, int how)
{
    VCell b = blank(v);
    if (v->picture && v->picture->alt == v->on_alt && (how == 2 || (how == 0 && !v->x && !v->y)))
        pic_drop(v);
    if (how == 0) {
        unwide(v, &v->lines[v->y], v->x);
        line_fill(&v->lines[v->y], v->x, v->cols, b);
        for (int y = v->y + 1; y < v->rows; y++)
            line_clear(v, &v->lines[y]);
    } else if (how == 1) {
        unwide(v, &v->lines[v->y], v->x);
        line_fill(&v->lines[v->y], 0, v->x + 1, b);
        for (int y = 0; y < v->y; y++)
            line_clear(v, &v->lines[y]);
    } else if (how == 2) {
        /* Like xterm's "clear": what was on the screen stays in the history. */
        int last = v->rows - 1;
        while (!v->on_alt && last >= 0) {
            const VLine *l = &v->lines[last];
            bool empty = true;
            for (int i = 0; i < l->n && empty; i++)
                empty = l->c[i].ch == ' ' && l->c[i].bg == VC_DEFAULT;
            if (!empty)
                break;
            last--;
        }
        for (int y = 0; y <= last && !v->on_alt; y++) {
            VLine copy = v->lines[y];
            copy.c = xmalloc((size_t)copy.n * sizeof(VCell));
            memcpy(copy.c, v->lines[y].c, (size_t)copy.n * sizeof(VCell));
            hist_push(v, &copy);
            free(copy.c);
        }
        for (int y = 0; y < v->rows; y++)
            line_clear(v, &v->lines[y]);
    } else if (how == 3) {
        vt_clear_history(v);
    }
}

static void erase_line(Vt *v, int how)
{
    VLine *l = &v->lines[v->y];
    unwide(v, l, v->x);
    if (how == 0)
        line_fill(l, v->x, v->cols, blank(v));
    else if (how == 1)
        line_fill(l, 0, v->x + 1, blank(v));
    else
        line_fill(l, 0, v->cols, blank(v));
    if (how != 1)
        l->wrapped = false;
}

/* ---- CSI --------------------------------------------------------------- */

static int arg(const Vt *v, int i, int def)
{
    return i < v->np && v->p[i] > 0 ? v->p[i] : def;
}

static void reply(Vt *v, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void reply(Vt *v, const char *fmt, ...)
{
    char buf[128];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (v->reply && n > 0)
        v->reply(v->ctx, buf, (size_t)imin(n, (int)sizeof buf - 1));
}

static uint32_t sgr_color(Vt *v, int *i)
{
    int k = *i;
    bool colon = k + 1 < v->np && (v->colon >> (k + 1) & 1);
    if (k + 1 >= v->np)
        return VC_DEFAULT;
    if (v->p[k + 1] == 5 && k + 2 < v->np) {
        *i = k + 2;
        return VC_INDEX | (uint32_t)(v->p[k + 2] & 0xFF);
    }
    if (v->p[k + 1] == 2) {
        int n = 0; /* colon form may carry a colour space before r:g:b */
        while (colon && k + 2 + n < v->np && (v->colon >> (k + 2 + n) & 1))
            n++;
        int r = k + 2 + (colon && n >= 4 ? 1 : 0);
        if (r + 2 >= v->np)
            return *i = v->np, VC_DEFAULT;
        *i = r + 2;
        return (uint32_t)((v->p[r] & 0xFF) << 16 | (v->p[r + 1] & 0xFF) << 8 | (v->p[r + 2] & 0xFF));
    }
    *i = k + 1;
    return VC_DEFAULT;
}

static void sgr(Vt *v)
{
    if (v->np == 0)
        v->np = 1, v->p[0] = 0;
    for (int i = 0; i < v->np; i++) {
        int c = v->p[i];
        VCell *p = &v->pen;
        switch (c) {
        case 0: p->fg = p->bg = VC_DEFAULT; p->attr = 0; break;
        case 1: p->attr |= VA_BOLD; break;
        case 2: p->attr |= VA_DIM; break;
        case 3: p->attr |= VA_ITALIC; break;
        case 4: p->attr |= VA_UNDERLINE; break;
        case 7: p->attr |= VA_REVERSE; break;
        case 8: p->attr |= VA_HIDDEN; break;
        case 9: p->attr |= VA_STRIKE; break;
        case 21: p->attr |= VA_UNDERLINE; break;
        case 22: p->attr &= (uint8_t)~(VA_BOLD | VA_DIM); break;
        case 23: p->attr &= (uint8_t)~VA_ITALIC; break;
        case 24: p->attr &= (uint8_t)~VA_UNDERLINE; break;
        case 27: p->attr &= (uint8_t)~VA_REVERSE; break;
        case 28: p->attr &= (uint8_t)~VA_HIDDEN; break;
        case 29: p->attr &= (uint8_t)~VA_STRIKE; break;
        case 38: p->fg = sgr_color(v, &i); break;
        case 39: p->fg = VC_DEFAULT; break;
        case 48: p->bg = sgr_color(v, &i); break;
        case 49: p->bg = VC_DEFAULT; break;
        case 58: sgr_color(v, &i); break; /* underline colour */
        default:
            if (c >= 30 && c <= 37)
                p->fg = VC_INDEX | (uint32_t)(c - 30);
            else if (c >= 40 && c <= 47)
                p->bg = VC_INDEX | (uint32_t)(c - 40);
            else if (c >= 90 && c <= 97)
                p->fg = VC_INDEX | (uint32_t)(c - 90 + 8);
            else if (c >= 100 && c <= 107)
                p->bg = VC_INDEX | (uint32_t)(c - 100 + 8);
        }
        /* Within one parameter, sub-parameters after ':' belong to it. */
        while (i + 1 < v->np && (v->colon >> (i + 1) & 1) && c != 38 && c != 48 && c != 58)
            i++;
    }
}

static void mode(Vt *v, bool on)
{
    for (int i = 0; i < v->np; i++) {
        int m = v->p[i];
        if (v->priv != '?') {
            if (m == 4)
                v->insert = on;
            else if (m == 20)
                v->newline_mode = on;
            continue;
        }
        switch (m) {
        case 1: v->app_cursor = on; break;
        case 6: v->origin = on; move_to(v, 0, on ? v->top : 0); break;
        case 7: v->autowrap = on; if (!on) v->wrapnext = false; break;
        case 25: v->show_cursor = on; break;
        case 47: case 1047: set_alt(v, on, on); break;
        case 1048: if (on) save_cursor(v); else restore_cursor(v); break;
        case 1049:
            if (on) {
                save_cursor(v);
                set_alt(v, true, true);
                v->saved[1] = v->saved[0];
            } else {
                set_alt(v, false, false);
                restore_cursor(v);
            }
            break;
        case 1000: case 1002: case 1003: v->mouse = on ? m : VM_NONE; break;
        case 1006: v->mouse_sgr = on; break;
        case 1004: v->focus_events = on; break;
        case 2004: v->paste_mode = on; break;
        }
    }
}

static void csi(Vt *v, char f)
{
    int n = arg(v, 0, 1);
    if (v->inter == '!' && f == 'p') { /* soft reset */
        v->pen = (VCell){' ', VC_DEFAULT, VC_DEFAULT, 0};
        v->insert = v->origin = v->app_cursor = false;
        v->autowrap = v->show_cursor = true;
        v->top = 0, v->bot = v->rows - 1;
        return;
    }
    if (v->inter)
        return;
    if (v->priv == '>') {
        if (f == 'c')
            reply(v, "\x1b[>0;276;0c");
        return;
    }
    if (v->priv && v->priv != '?')
        return;
    if (v->priv == '?' && f != 'h' && f != 'l' && f != 'J' && f != 'K')
        return;
    switch (f) {
    case '@': {
        VLine *l = &v->lines[v->y];
        n = imin(n, v->cols - v->x);
        unwide(v, l, v->x);
        memmove(&l->c[v->x + n], &l->c[v->x], (size_t)(v->cols - v->x - n) * sizeof *l->c);
        line_fill(l, v->x, v->x + n, blank(v));
        v->wrapnext = false;
        break;
    }
    case 'A': move_to(v, v->x, imax(v->y - n, v->y >= v->top ? v->top : 0)); break;
    case 'B': case 'e': move_to(v, v->x, imin(v->y + n, v->y <= v->bot ? v->bot : v->rows - 1)); break;
    case 'C': case 'a': move_to(v, v->x + n, v->y); break;
    case 'D': move_to(v, v->x - n, v->y); break;
    case 'E': move_to(v, 0, imin(v->y + n, v->y <= v->bot ? v->bot : v->rows - 1)); break;
    case 'F': move_to(v, 0, imax(v->y - n, v->y >= v->top ? v->top : 0)); break;
    case 'G': case '`': move_to(v, n - 1, v->y); break;
    case 'H': case 'f': move_to(v, arg(v, 1, 1) - 1, n - 1 + (v->origin ? v->top : 0)); break;
    case 'I': tab(v, n); break;
    case 'J': erase_display(v, arg(v, 0, 0)); break;
    case 'K': erase_line(v, arg(v, 0, 0)); break;
    case 'L':
        if (v->y >= v->top && v->y <= v->bot)
            scroll_down(v, v->y, v->bot, n), v->x = 0;
        break;
    case 'M':
        if (v->y >= v->top && v->y <= v->bot) {
            bool alt = v->on_alt;
            v->on_alt = true; /* deleted lines do not go into the history */
            scroll_up(v, v->y, v->bot, n);
            v->on_alt = alt;
            v->x = 0;
        }
        break;
    case 'P': {
        VLine *l = &v->lines[v->y];
        n = imin(n, v->cols - v->x);
        unwide(v, l, v->x);
        unwide(v, l, v->x + n);
        memmove(&l->c[v->x], &l->c[v->x + n], (size_t)(v->cols - v->x - n) * sizeof *l->c);
        line_fill(l, v->cols - n, v->cols, blank(v));
        v->wrapnext = false;
        break;
    }
    case 'S': scroll_up(v, v->top, v->bot, n); break;
    case 'T': if (v->np <= 1) scroll_down(v, v->top, v->bot, n); break;
    case 'X':
        unwide(v, &v->lines[v->y], v->x);
        unwide(v, &v->lines[v->y], v->x + n - 1);
        line_fill(&v->lines[v->y], v->x, v->x + n, blank(v));
        v->wrapnext = false;
        break;
    case 'Z':
        while (n-- > 0 && v->x > 0)
            do
                v->x--;
            while (v->x > 0 && !v->tabs[v->x]);
        break;
    case 'b':
        if (v->last)
            for (int i = 0; i < imin(n, 65535); i++)
                print(v, v->last);
        break;
    case 'c': if (arg(v, 0, 0) == 0) reply(v, "\x1b[?62;22c"); break;
    case 'd': move_to(v, v->x, n - 1 + (v->origin ? v->top : 0)); break;
    case 'g':
        if (arg(v, 0, 0) == 0)
            v->tabs[v->x] = 0;
        else if (arg(v, 0, 0) == 3)
            memset(v->tabs, 0, (size_t)v->cols);
        break;
    case 'h': mode(v, true); break;
    case 'l': mode(v, false); break;
    case 'm': sgr(v); break;
    case 'n':
        if (arg(v, 0, 0) == 5)
            reply(v, "\x1b[0n");
        else if (arg(v, 0, 0) == 6)
            reply(v, "\x1b[%d;%dR", v->y + 1 - (v->origin ? v->top : 0), v->x + 1);
        break;
    case 'r': {
        int t = arg(v, 0, 1) - 1, b = arg(v, 1, v->rows) - 1;
        b = imin(b, v->rows - 1);
        if (t < b) {
            v->top = t;
            v->bot = b;
            move_to(v, 0, v->origin ? t : 0);
        }
        break;
    }
    case 's': save_cursor(v); break;
    case 'u': restore_cursor(v); break;
    case 't':
        if (arg(v, 0, 0) == 18)
            reply(v, "\x1b[8;%d;%dt", v->rows, v->cols);
        else if (arg(v, 0, 0) == 16 && v->cell_w)
            reply(v, "\x1b[6;%d;%dt", v->cell_h, v->cell_w);
        else if (arg(v, 0, 0) == 14 && v->cell_w)
            reply(v, "\x1b[4;%d;%dt", v->rows * v->cell_h, v->cols * v->cell_w);
        else if (arg(v, 0, 0) == 10 && v->cell_w && arg(v, 1, 0) < 2)
            v->full = arg(v, 1, 0) ? 1 : -1;
        break;
    }
}

/* ---- ESC and OSC ------------------------------------------------------- */

void vt_reset(Vt *v)
{
    pic_drop(v);
    set_alt(v, false, false);
    v->pen = (VCell){' ', VC_DEFAULT, VC_DEFAULT, 0};
    for (int y = 0; y < v->rows; y++) {
        line_clear(v, &v->main[y]);
        line_clear(v, &v->alt[y]);
    }
    v->x = v->y = 0;
    v->wrapnext = v->origin = v->insert = v->newline_mode = v->app_cursor = v->paste_mode = false;
    v->autowrap = v->show_cursor = true;
    v->mouse = VM_NONE;
    v->mouse_sgr = v->focus_events = false;
    v->top = 0;
    v->bot = v->rows - 1;
    v->charset[0] = v->charset[1] = 'B';
    v->gl = 0;
    for (int i = 0; i < v->cols; i++)
        v->tabs[i] = i % 8 == 0;
    save_cursor(v);
    v->saved[1] = v->saved[0];
}

static void esc(Vt *v, char f)
{
    if (v->inter == '(' || v->inter == ')') {
        v->charset[v->inter == ')'] = f == '0' ? '0' : 'B';
        return;
    }
    if (v->inter == '#') {
        if (f == '8')
            for (int y = 0; y < v->rows; y++)
                line_fill(&v->lines[y], 0, v->cols, (VCell){'E', VC_DEFAULT, VC_DEFAULT, 0});
        return;
    }
    if (v->inter)
        return;
    switch (f) {
    case '7': save_cursor(v); break;
    case '8': restore_cursor(v); break;
    case 'D': index_down(v); v->wrapnext = false; break;
    case 'E': index_down(v); v->x = 0; v->wrapnext = false; break;
    case 'M': index_up(v); v->wrapnext = false; break;
    case 'H': v->tabs[v->x] = 1; break;
    case 'c': vt_reset(v); v->title[0] = 0; v->title_changed = true; break;
    }
}

static int unbase64(const char *s, char *out)
{
    int n = 0, bits = 0;
    uint32_t acc = 0;
    for (; *s; s++) {
        const char *k = strchr("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/", *s);
        if (*s == '=' || !k)
            break;
        acc = acc << 6 | (uint32_t)(k - "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/");
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out[n++] = (char)(acc >> bits & 0xFF);
        }
    }
    return n;
}

/* ---- commands of the shell --------------------------------------------- */

const VCommand *vt_command(const Vt *v, uint32_t id)
{
    return id && id <= v->prompts && v->prompts - id < VT_COMMANDS ? &v->commands[id % VT_COMMANDS] : NULL;
}

bool vt_find(const Vt *v, uint32_t id, bool output, int *y)
{
    for (int i = v->rows - 1; id && !v->on_alt && i >= -v->hn; i--) {
        const VLine *l = vt_line(v, i);
        if ((output ? l->output : l->prompt) == id) {
            *y = i;
            return true;
        }
    }
    return false;
}

static void prompt_here(Vt *v)
{
    VLine *l = &v->lines[v->y];
    if (l->prompt && l->prompt == v->prompts && vt_command(v, l->prompt)->state == VT_ASKED)
        return; /* told twice */
    l->prompt = ++v->prompts;
    l->at = (uint16_t)imin(v->x, UINT16_MAX);
    v->commands[v->prompts % VT_COMMANDS] = (VCommand){.status = -1};
}

static void command_begins(Vt *v)
{
    int y;
    if (!v->prompts)
        prompt_here(v);
    VCommand *c = &v->commands[v->prompts % VT_COMMANDS];
    if (c->state != VT_ASKED)
        return;
    /* After Ctrl+L the prompt is drawn on a new line, and the shell does not tell. */
    bool there = vt_find(v, v->prompts, false, &y);
    if (!there || y < 0) {
        if (there)
            hist_at(v, v->hn + y)->prompt = 0;
        VLine *l = &v->lines[imax(v->y - 1, 0)];
        l->prompt = v->prompts;
        l->at = 0;
    }
    v->lines[v->y].output = v->prompts;
    c->state = VT_RUNS;
    c->began = now_ms();
}

static void command_ends(Vt *v, int status)
{
    VCommand *c = &v->commands[v->prompts % VT_COMMANDS];
    if (!v->prompts || c->state != VT_RUNS)
        return;
    c->state = VT_DONE;
    c->status = status;
    c->took = now_ms() - c->began;
}

static void osc(Vt *v)
{
    char *s = v->str ? v->str : "";
    if (v->str)
        v->str[v->slen] = 0;
    int code = 0;
    while (*s >= '0' && *s <= '9')
        code = code * 10 + *s++ - '0';
    if (*s == ';')
        s++;
    if (code == 0 || code == 2) {
        snprintf(v->title, sizeof v->title, "%s", s);
        v->title_changed = true;
    } else if (code == 7) {
        /* file://host/path, with %XX for odd bytes */
        const char *p = strncmp(s, "file://", 7) == 0 ? strchr(s + 7, '/') : NULL;
        if (p) {
            size_t n = 0;
            for (; *p && n + 1 < sizeof v->cwd; p++) {
                unsigned hi, lo;
                if (*p == '%' && sscanf(p + 1, "%1x%1x", &hi, &lo) == 2) {
                    v->cwd[n++] = (char)(hi * 16 + lo);
                    p += 2;
                } else {
                    v->cwd[n++] = *p;
                }
            }
            v->cwd[n] = 0;
        }
    } else if (code == 10 || code == 11) {
        if (strcmp(s, "?") == 0 && defaults_known) {
            uint32_t c = code == 10 ? default_fg : default_bg;
            reply(v, "\x1b]%d;rgb:%02x%02x/%02x%02x/%02x%02x\x1b\\", code, c >> 16, c >> 16, c >> 8 & 0xFF,
                  c >> 8 & 0xFF, c & 0xFF, c & 0xFF);
        }
    } else if (code == 133 && s[0] == 'D' && s[1] == ';') {
        v->prompt_told = true;
        v->prompt_status = atoi(s + 2);
    }
    if (code == 133 && !v->on_alt) {
        if (s[0] == 'D') {
            command_ends(v, s[1] == ';' ? atoi(s + 2) : -1);
            if (!v->tells_prompt)
                prompt_here(v);
        } else if (s[0] == 'A' && !strstr(s, "k=s")) { /* not of a second line */
            v->tells_prompt = true;
            prompt_here(v);
        } else if (s[0] == 'C') {
            command_begins(v);
        }
    } else if (code == 52 && v->clipboard) {
        const char *data = strchr(s, ';');
        if (data && strcmp(data + 1, "?") != 0) {
            char *out = xmalloc(strlen(data) + 1);
            int n = unbase64(data + 1, out);
            v->clipboard(v->ctx, out, (size_t)n);
            free(out);
        }
    }
}

/* DECRQSS with "m": which colors are in use now. A program sets one and asks, and knows then
 * whether it was taken as such. The variable COLORTERM says "truecolor" in any terminal. */
static void question(Vt *v)
{
    char b[64];
    int n = 0;
    if (v->slen != 3 || memcmp(v->str, "$qm", 3) != 0)
        return;
    b[0] = 0;
    for (int bg = 0; bg < 2; bg++) {
        uint32_t c = bg ? v->pen.bg : v->pen.fg;
        if (c == VC_DEFAULT || !color_bits)
            continue;
        if (!(c & VC_INDEX) && color_bits == 24)
            n += snprintf(b + n, sizeof b - (size_t)n, ";%d;2;%u;%u;%u", bg ? 48 : 38, c >> 16 & 255, c >> 8 & 255, c & 255);
        else
            n += snprintf(b + n, sizeof b - (size_t)n, ";%d;5;%d", bg ? 48 : 38, c & VC_INDEX ? (int)(c & 255) : dk_256(c));
    }
    reply(v, "\x1bP1$r0%sm\x1b\\", b);
}

static void picture(Vt *v)
{
    int cols = 0, rows = 0;
    if (!pic_order(v, &cols, &rows))
        return;
    for (int i = 1; i < rows; i++)
        index_down(v);
    v->x = imin(v->x + cols, v->cols - 1);
    v->wrapnext = false;
}

static void str_add(Vt *v, char c)
{
    if (v->slen + 2 > v->scap) {
        if (v->scap >= OSC_MAX)
            return;
        v->str = xrealloc(v->str, v->scap = v->scap ? v->scap * 2 : 256);
    }
    v->str[v->slen++] = c;
}

static void str_add_all(Vt *v, const char *s, size_t n)
{
    if (v->slen + n + 2 > v->scap) {
        if (v->slen + n + 2 > OSC_MAX)
            return;
        v->str = xrealloc(v->str, v->scap = (v->slen + n + 2) * 2);
    }
    memcpy(v->str + v->slen, s, n);
    v->slen += n;
}

/* ---- the parser -------------------------------------------------------- */

static void param_start(Vt *v)
{
    v->np = 0;
    v->colon = 0;
    v->priv = v->inter = 0;
    memset(v->p, 0, sizeof v->p);
}

static void byte(Vt *v, unsigned char c)
{
    switch (v->state) {
    case S_OSC: case S_STR:
        if (c == 0x1b) {
            v->state = v->state == S_OSC ? S_OSC_ESC : S_STR_ESC;
        } else if (c == 7 || c == 0x18 || c == 0x1a) {
            if (v->state == S_OSC && c == 7)
                osc(v);
            v->state = S_GROUND;
        } else if (v->state == S_OSC || v->order || (v->asks && v->slen < 8)) {
            str_add(v, (char)c);
        }
        return;
    case S_OSC_ESC: case S_STR_ESC:
        if (v->state == S_OSC_ESC)
            osc(v);
        else if (v->asks && c == '\\')
            question(v);
        else if (v->order) /* mpv leaves out the end of its last one */
            picture(v);
        v->state = S_GROUND;
        if (c != '\\') { /* it had no end, and the Esc began another one */
            byte(v, 0x1b);
            byte(v, c);
        }
        return;
    }

    if (c == 0x1b) {
        v->state = S_ESC;
        param_start(v);
        v->need = 0;
        return;
    }
    if (c == 0x18 || c == 0x1a) {
        v->state = S_GROUND;
        return;
    }
    if (c < 0x20) {
        control(v, c);
        return;
    }

    switch (v->state) {
    case S_GROUND:
        if (c < 0x80) {
            v->need = 0;
            if (c != 0x7f)
                print(v, c);
        } else if (v->need && (c & 0xC0) == 0x80) {
            v->cp = v->cp << 6 | (c & 0x3F);
            if (--v->need == 0)
                print(v, v->cp >= 0xD800 && v->cp <= 0xDFFF ? 0xFFFD : v->cp);
        } else {
            if (v->need)
                print(v, 0xFFFD);
            v->need = c >= 0xF0 && c < 0xF8 ? 3 : c >= 0xE0 ? 2 : c >= 0xC2 && c < 0xE0 ? 1 : 0;
            v->cp = c & (c >= 0xF0 ? 0x07 : c >= 0xE0 ? 0x0F : 0x1F);
            if (!v->need)
                print(v, 0xFFFD);
        }
        return;
    case S_ESC:
        if (c == '[') {
            v->state = S_CSI;
        } else if (c == ']') {
            v->state = S_OSC;
            v->slen = 0;
        } else if (c == 'P' || c == 'X' || c == '^' || c == '_') {
            v->state = S_STR;
            v->asks = c == 'P';
            v->order = c == '_' && v->cell_w;
            v->slen = 0;
        } else if (c >= 0x20 && c <= 0x2F) {
            v->inter = (char)c;
            v->state = S_ESC_INT;
        } else {
            esc(v, (char)c);
            v->state = S_GROUND;
        }
        return;
    case S_ESC_INT:
        if (c >= 0x30) {
            esc(v, (char)c);
            v->state = S_GROUND;
        }
        return;
    case S_CSI:
        if (c >= '0' && c <= '9') {
            if (v->np == 0)
                v->np = 1;
            int *p = &v->p[v->np - 1];
            if (*p < 100000)
                *p = *p * 10 + c - '0';
        } else if (c == ';' || c == ':') {
            if (v->np == 0)
                v->np = 1;
            if (v->np < LEN(v->p)) {
                if (c == ':')
                    v->colon |= 1u << v->np;
                v->np++;
            }
        } else if (c >= '<' && c <= '?') {
            v->priv = (char)c;
        } else if (c >= 0x20 && c <= 0x2F) {
            v->inter = (char)c;
        } else if (c >= 0x40 && c <= 0x7E) {
            csi(v, (char)c);
            v->state = S_GROUND;
        }
        return;
    }
}

void vt_write(Vt *v, const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        /* The common case, plain text, without the state machine. */
        if (v->state == S_GROUND && !v->need && c >= 0x20 && c < 0x7f) {
            print(v, c);
            continue;
        }
        if (v->state == S_STR && v->order && c >= 0x20) { /* the data of a picture is long */
            size_t k = i + 1;
            while (k < n && (unsigned char)s[k] >= 0x20)
                k++;
            str_add_all(v, s + i, k - i);
            i = k - 1;
            continue;
        }
        byte(v, c);
    }
}

/* ---- size -------------------------------------------------------------- */

Vt *vt_new(int cols, int rows, int history)
{
    Vt *v = xcalloc(1, sizeof *v);
    v->cols = imax(cols, 2);
    v->rows = imax(rows, 1);
    v->main = xcalloc((size_t)v->rows, sizeof *v->main);
    v->alt = xcalloc((size_t)v->rows, sizeof *v->alt);
    v->lines = v->main;
    v->tabs = xcalloc((size_t)v->cols, 1);
    v->hmax = imax(history, 0);
    v->hist = xcalloc((size_t)imax(v->hmax, 1), sizeof *v->hist);
    vt_reset(v);
    return v;
}

void vt_free(Vt *v)
{
    if (!v)
        return;
    for (int i = 0; i < v->rows; i++) {
        free(v->main[i].c);
        free(v->alt[i].c);
    }
    vt_clear_history(v);
    pic_drop(v);
    free(v->hist);
    free(v->main);
    free(v->alt);
    free(v->tabs);
    free(v->str);
    free(v);
}

static bool line_empty(const VLine *l)
{
    for (int i = 0; i < l->n; i++)
        if (l->c[i].ch != ' ' || l->c[i].bg != VC_DEFAULT)
            return false;
    return true;
}

void vt_resize(Vt *v, int cols, int rows)
{
    cols = imax(cols, 2);
    rows = imax(rows, 1);
    if (cols == v->cols && rows == v->rows)
        return;
    VCell b = {' ', VC_DEFAULT, VC_DEFAULT, 0};

    /* Main screen: fewer rows push lines into the history, from the top, so the
     * cursor line stays; more rows bring lines back from the history. */
    VLine *m = xcalloc((size_t)rows, sizeof *m);
    int cy = v->on_alt ? v->saved[0].y : v->y;
    int used = v->rows;
    while (used > cy + 1 && line_empty(&v->main[used - 1]))
        used--;
    int drop = imax(used - rows, 0);
    for (int i = 0; i < drop; i++)
        hist_push(v, &v->main[i]);
    int back = rows > used - drop ? imin(rows - (used - drop), v->hn) : 0;
    if (v->on_alt)
        back = 0;
    for (int i = 0; i < back; i++) { /* the newest history lines, in order */
        VLine *h = hist_at(v, v->hn - back + i);
        m[i] = *h;
        *h = (VLine){0};
    }
    v->hn -= back;
    if (v->picture && !v->picture->alt)
        v->picture->line += back;
    for (int i = 0; i < v->rows; i++) {
        int to = i - drop + back;
        if (to >= 0 && to < rows && i < used)
            m[to] = v->main[i];
        else
            free(v->main[i].c);
    }
    for (int i = 0; i < rows; i++)
        line_size(&m[i], cols, b);
    int shift = back - drop;

    VLine *a = xcalloc((size_t)rows, sizeof *a);
    for (int i = 0; i < imax(rows, v->rows); i++) {
        if (i < rows && i < v->rows)
            a[i] = v->alt[i];
        else if (i < v->rows)
            free(v->alt[i].c);
        if (i < rows)
            line_size(&a[i], cols, b);
    }
    free(v->main);
    free(v->alt);
    v->main = m;
    v->alt = a;
    v->lines = v->on_alt ? a : m;

    v->tabs = xrealloc(v->tabs, (size_t)cols);
    for (int i = v->cols; i < cols; i++)
        v->tabs[i] = i % 8 == 0;
    v->cols = cols;
    v->rows = rows;
    v->top = 0;
    v->bot = rows - 1;
    if (v->on_alt) {
        v->saved[0].y = iclamp(v->saved[0].y + shift, 0, rows - 1);
        v->y = imin(v->y, rows - 1);
    } else {
        v->y = iclamp(v->y + shift, 0, rows - 1);
    }
    v->x = imin(v->x, cols - 1);
    v->wrapnext = false;
    for (int i = 0; i < 2; i++) {
        v->saved[i].x = imin(v->saved[i].x, cols - 1);
        v->saved[i].y = imin(v->saved[i].y, rows - 1);
    }
}

/* ---- input to the program ---------------------------------------------- */

int vt_key(const Vt *v, int key, int mods, char out[32])
{
    int m = 1 + (mods & MOD_SHIFT ? 1 : 0) + (mods & MOD_ALT ? 2 : 0) + (mods & MOD_CTRL ? 4 : 0);
    const char *alt = mods & MOD_ALT ? "\x1b" : "";
    char letter = 0;
    int tilde = 0;
    switch (key) {
    case K_ENTER: return snprintf(out, 32, "%s%s", alt, v->newline_mode ? "\r\n" : "\r");
    case K_TAB: return mods & MOD_SHIFT ? snprintf(out, 32, "\x1b[Z") : snprintf(out, 32, "%s\t", alt);
    case K_BACKSPACE: return snprintf(out, 32, "%s%c", alt, mods & MOD_CTRL ? 8 : 0x7f);
    case K_ESC: return snprintf(out, 32, "%s\x1b", alt);
    case K_UP: letter = 'A'; break;
    case K_DOWN: letter = 'B'; break;
    case K_RIGHT: letter = 'C'; break;
    case K_LEFT: letter = 'D'; break;
    case K_HOME: letter = 'H'; break;
    case K_END: letter = 'F'; break;
    case K_INS: tilde = 2; break;
    case K_DEL: tilde = 3; break;
    case K_PGUP: tilde = 5; break;
    case K_PGDN: tilde = 6; break;
    case K_F1: case K_F2: case K_F3: case K_F4:
        if (m > 1)
            return snprintf(out, 32, "\x1b[1;%d%c", m, 'P' + key - K_F1);
        return snprintf(out, 32, "\x1bO%c", 'P' + key - K_F1);
    default:
        if (key >= K_F5 && key <= K_F12) {
            static const int code[] = {15, 17, 18, 19, 20, 21, 23, 24};
            tilde = code[key - K_F5];
            break;
        }
        if (key >= 0x110000)
            return 0;
        if (mods & MOD_CTRL) {
            int c = key;
            if (c >= 'a' && c <= 'z')
                c -= 96;
            else if (c >= 'A' && c <= 'Z')
                c -= 64;
            else if (c == ' ' || c == '@' || c == '2')
                c = 0;
            else if (c >= '[' && c <= '_')
                c -= 64;
            else if (c >= '3' && c <= '7')
                c = c - '3' + 27;
            else if (c == '8' || c == '?')
                c = 127;
            else
                goto plain;
            int a = (int)strlen(alt);
            memcpy(out, alt, (size_t)a);
            out[a] = (char)c;
            return a + 1;
        }
    plain: {
        char u[4];
        int n = utf8_encode((uint32_t)key, u);
        int a = (int)strlen(alt);
        memcpy(out, alt, (size_t)a);
        memcpy(out + a, u, (size_t)n);
        return a + n;
    }
    }
    if (letter) {
        if (m > 1)
            return snprintf(out, 32, "\x1b[1;%d%c", m, letter);
        return snprintf(out, 32, "\x1b%c%c", v->app_cursor ? 'O' : '[', letter);
    }
    if (m > 1)
        return snprintf(out, 32, "\x1b[%d;%d~", tilde, m);
    return snprintf(out, 32, "\x1b[%d~", tilde);
}

int vt_mouse(const Vt *v, int act, int btn, int wheel, int mods, int x, int y, char out[32])
{
    if (v->mouse == VM_NONE)
        return 0;
    int code;
    bool release = act == MA_UP;
    if (act == MA_WHEEL) {
        code = wheel < 0 ? 64 : 65;
    } else if (act == MA_MOVE) {
        if (v->mouse == VM_CLICK || (v->mouse == VM_DRAG && !btn))
            return 0;
        code = 32 + (btn == 1 ? 0 : btn == 2 ? 1 : btn == 3 ? 2 : 3);
    } else {
        if (btn < 1 || btn > 3)
            return 0;
        code = btn == 1 ? 0 : btn == 2 ? 1 : 2;
    }
    code |= (mods & MOD_SHIFT ? 4 : 0) | (mods & MOD_ALT ? 8 : 0) | (mods & MOD_CTRL ? 16 : 0);
    if (v->mouse_sgr)
        return snprintf(out, 32, "\x1b[<%d;%d;%d%c", code, x + 1, y + 1, release ? 'm' : 'M');
    if (x > 222 || y > 222)
        return 0;
    if (release)
        code = (code & ~3) | 3;
    return snprintf(out, 32, "\x1b[M%c%c%c", 32 + code, 33 + x, 33 + y);
}

char *vt_paste(const Vt *v, const char *s, size_t n, size_t *len)
{
    char *out = xmalloc(n + 16), *o = out;
    if (v->paste_mode)
        o += sprintf(o, "\x1b[200~");
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '\n')
            *o++ = '\r';
        else if (s[i] == '\r' && i + 1 < n && s[i + 1] == '\n')
            continue;
        else if (s[i] != 0x1b || !v->paste_mode) /* an Esc could end the brackets early */
            *o++ = s[i];
    }
    if (v->paste_mode)
        o += sprintf(o, "\x1b[201~");
    *len = (size_t)(o - out);
    return out;
}

/* ---- to another version of dcos ---------------------------------------- */

#define KEPT(kind, m) MEMBER("vt.", Vt, kind, m)
static const Member kept[] = {
    KEPT(M_YES, had_alt), KEPT(M_INT, x), KEPT(M_INT, y), KEPT(M_YES, wrapnext),
    KEPT(M_UINT, pen.ch), KEPT(M_UINT, pen.fg), KEPT(M_UINT, pen.bg), KEPT(M_INT, top), KEPT(M_INT, bot),
    KEPT(M_YES, origin), KEPT(M_YES, autowrap), KEPT(M_YES, insert), KEPT(M_YES, newline_mode), KEPT(M_YES, app_cursor),
    KEPT(M_YES, show_cursor), KEPT(M_YES, paste_mode), KEPT(M_INT, mouse), KEPT(M_YES, mouse_sgr), KEPT(M_YES, focus_events),
    KEPT(M_INT, charset[0]), KEPT(M_INT, charset[1]), KEPT(M_INT, gl),
    KEPT(M_INT, saved[0].x), KEPT(M_INT, saved[0].y), KEPT(M_INT, saved[0].charset[0]), KEPT(M_INT, saved[0].charset[1]),
    KEPT(M_INT, saved[0].gl), KEPT(M_UINT, saved[0].pen.fg), KEPT(M_UINT, saved[0].pen.bg), KEPT(M_YES, saved[0].origin), KEPT(M_YES, saved[0].wrapnext),
    KEPT(M_INT, saved[1].x), KEPT(M_INT, saved[1].y), KEPT(M_INT, saved[1].charset[0]), KEPT(M_INT, saved[1].charset[1]),
    KEPT(M_INT, saved[1].gl), KEPT(M_UINT, saved[1].pen.fg), KEPT(M_UINT, saved[1].pen.bg), KEPT(M_YES, saved[1].origin), KEPT(M_YES, saved[1].wrapnext),
    KEPT(M_UINT, last), KEPT(M_LONG, pushed),
    KEPT(M_INT, state), KEPT(M_INT, np), KEPT(M_UINT, colon), KEPT(M_UINT, cp), KEPT(M_INT, need),
    KEPT(M_CHARS, title), KEPT(M_YES, title_changed), KEPT(M_YES, bell), KEPT(M_YES, cleared), KEPT(M_YES, prompt_told),
    KEPT(M_INT, prompt_status), KEPT(M_UINT, prompts), KEPT(M_YES, tells_prompt), KEPT(M_CHARS, cwd),
};

/* A line is n, wrapped, at, prompt and output, and then its cells as runs of the same look: how
 * many there are, the colors, and the attributes with SAME if the letter is the same too. */
enum { LINE_HEAD = 5, RUN_HEAD = 4, SAME_LETTER = 0x100 };

static bool same_look(const VCell *a, const VCell *b) { return a->fg == b->fg && a->bg == b->bg && a->attr == b->attr; }

static void save_line(State *s, const char *key, const VLine *l)
{
    static uint32_t *b;
    static size_t cap;
    size_t most = LINE_HEAD + (size_t)l->n * (RUN_HEAD + 1), n = 0;
    if (most > cap)
        b = xrealloc(b, (cap = most * 2) * sizeof *b);
    b[n++] = (uint32_t)l->n;
    b[n++] = l->wrapped;
    b[n++] = l->at;
    b[n++] = l->prompt;
    b[n++] = l->output;
    for (int i = 0, end; i < l->n; i = end) {
        const VCell *c = &l->c[i];
        for (end = i + 1; end < l->n && same_look(c, &l->c[end]) && l->c[end].ch == c->ch; end++)
            ;
        bool same = end - i > RUN_HEAD || end == l->n;
        if (!same)
            for (end = i + 1; end < l->n && same_look(c, &l->c[end])
                 && !(end + 4 < l->n && l->c[end].ch == l->c[end + 1].ch && l->c[end].ch == l->c[end + 2].ch
                      && l->c[end].ch == l->c[end + 3].ch && l->c[end].ch == l->c[end + 4].ch); end++)
                ;
        b[n++] = (uint32_t)(end - i);
        b[n++] = c->fg;
        b[n++] = c->bg;
        b[n++] = c->attr | (same ? SAME_LETTER : 0);
        for (int k = i; k < (same ? i + 1 : end); k++)
            b[n++] = l->c[k].ch;
    }
    state_data(s, key, b, n * sizeof *b);
}

static bool load_line(const Field *f, VLine *l)
{
    size_t words = f->n / sizeof(uint32_t), at = LINE_HEAD;
    if (words < LINE_HEAD)
        return false;
    uint32_t *b = xmalloc(f->n); /* where it is, it may begin at any byte */
    memcpy(b, f->data, words * sizeof *b);
    uint32_t n = b[0], have = 0;
    bool good = n <= 100000;
    VLine to = {.n = (int)n, .wrapped = b[1] != 0, .at = (uint16_t)b[2], .prompt = b[3], .output = b[4]};
    to.c = xcalloc(good ? n : 1, sizeof *to.c);
    while (good && have < n) {
        good = words - at >= RUN_HEAD;
        if (!good)
            break;
        uint32_t count = b[at], letters = b[at + 3] & SAME_LETTER ? 1 : count;
        VCell c = {0, b[at + 1], b[at + 2], (uint8_t)b[at + 3]};
        at += RUN_HEAD;
        good = count && count <= n - have && letters <= words - at;
        for (uint32_t i = 0; good && i < count; i++) {
            c.ch = b[at + (letters == 1 ? 0 : i)];
            to.c[have++] = c;
        }
        at += good ? letters : 0;
    }
    free(b);
    if (!good) {
        free(to.c);
        return false;
    }
    free(l->c);
    *l = to;
    return true;
}

void vt_save(const Vt *v, State *s)
{
    state_num(s, "vt.cols", v->cols);
    state_num(s, "vt.rows", v->rows);
    state_num(s, "vt.new", v->hmax); /* the rest is about this */
    state_members(s, v, kept, LEN(kept));
    state_num(s, "vt.on_alt", v->on_alt);
    state_num(s, "vt.pen.attr", v->pen.attr);
    state_num(s, "vt.saved[0].pen.attr", v->saved[0].pen.attr);
    state_num(s, "vt.saved[1].pen.attr", v->saved[1].pen.attr);
    state_num(s, "vt.priv", v->priv);
    state_num(s, "vt.inter", v->inter);
    for (int i = 0; i < LEN(v->p); i++)
        state_num(s, "vt.p", v->p[i]);
    state_data(s, "vt.str", v->str, v->slen);
    state_data(s, "vt.tabs", v->tabs, (size_t)v->cols);
    for (int i = 0; i < v->rows; i++) {
        save_line(s, "vt.main", &v->main[i]);
        save_line(s, "vt.alt", &v->alt[i]);
    }
    for (int i = 0; i < v->hn; i++)
        save_line(s, "vt.hist", hist_at(v, i));
    for (int i = 0; i < VT_COMMANDS; i++) {
        const VCommand *c = &v->commands[i];
        state_num(s, "vt.command", i);
        state_num(s, "vt.command.began", (int64_t)c->began);
        state_num(s, "vt.command.took", (int64_t)c->took);
        state_num(s, "vt.command.status", c->status);
        state_num(s, "vt.command.state", c->state);
    }
}

bool vt_load(VtLoad *to, const Field *f)
{
    Vt *v = to->vt;
    if (field_is(f, "vt.cols")) {
        to->cols = (int)f->num;
    } else if (field_is(f, "vt.rows")) {
        to->rows = (int)f->num;
    } else if (field_is(f, "vt.new")) {
        if (v || to->cols < 2 || to->cols > 20000 || to->rows < 1 || to->rows > 20000 || f->num < 0 || f->num > 1000000)
            return false;
        to->vt = vt_new(to->cols, to->rows, (int)f->num);
    } else if (!v) {
        return false;
    } else if (field_member(f, v, kept, LEN(kept))) {
        ;
    } else if (field_is(f, "vt.on_alt")) {
        v->on_alt = f->num != 0;
        v->lines = v->on_alt ? v->alt : v->main;
    } else if (field_is(f, "vt.pen.attr")) {
        v->pen.attr = (uint8_t)f->num;
    } else if (field_is(f, "vt.saved[0].pen.attr")) {
        v->saved[0].pen.attr = (uint8_t)f->num;
    } else if (field_is(f, "vt.saved[1].pen.attr")) {
        v->saved[1].pen.attr = (uint8_t)f->num;
    } else if (field_is(f, "vt.priv")) {
        v->priv = (char)f->num;
    } else if (field_is(f, "vt.inter")) {
        v->inter = (char)f->num;
    } else if (field_is(f, "vt.p")) {
        if (to->p < LEN(v->p))
            v->p[to->p++] = (int)f->num;
    } else if (field_is(f, "vt.str")) {
        if (f->n > OSC_MAX)
            return false;
        v->str = xrealloc(v->str, v->scap = f->n + 256);
        memcpy(v->str, f->data, v->slen = f->n);
    } else if (field_is(f, "vt.tabs")) {
        if (f->n == (size_t)v->cols)
            memcpy(v->tabs, f->data, f->n);
    } else if (field_is(f, "vt.main") || field_is(f, "vt.alt")) {
        bool alt = field_is(f, "vt.alt");
        int *at = alt ? &to->alt : &to->main;
        if (*at >= v->rows)
            return false;
        VLine *l = &(alt ? v->alt : v->main)[(*at)++];
        if (!load_line(f, l))
            return false;
        line_size(l, v->cols, (VCell){' ', VC_DEFAULT, VC_DEFAULT, 0});
    } else if (field_is(f, "vt.hist")) {
        if (v->hn >= v->hmax || !load_line(f, &v->hist[v->hn]))
            return false;
        v->hn++;
    } else if (field_is(f, "vt.command")) {
        to->command = iclamp((int)f->num, 0, VT_COMMANDS - 1);
    } else if (field_is(f, "vt.command.began")) {
        v->commands[to->command].began = (uint64_t)f->num;
    } else if (field_is(f, "vt.command.took")) {
        v->commands[to->command].took = (uint64_t)f->num;
    } else if (field_is(f, "vt.command.status")) {
        v->commands[to->command].status = (int)f->num;
    } else if (field_is(f, "vt.command.state")) {
        v->commands[to->command].state = f->num == VT_RUNS ? VT_RUNS : f->num == VT_DONE ? VT_DONE : VT_ASKED;
    }
    return true;
}

bool vt_loaded(VtLoad *to)
{
    Vt *v = to->vt;
    if (!v || to->main != v->rows || to->alt != v->rows)
        return false;
    v->x = iclamp(v->x, 0, v->cols - 1);
    v->y = iclamp(v->y, 0, v->rows - 1);
    v->bot = iclamp(v->bot, 0, v->rows - 1);
    v->top = iclamp(v->top, 0, v->bot);
    v->gl = v->gl == 1;
    v->saved[0].gl = v->saved[0].gl == 1;
    v->saved[1].gl = v->saved[1].gl == 1;
    if (v->state < S_GROUND || v->state > S_STR_ESC || v->np < 0 || v->np > LEN(v->p) || v->need < 0 || v->need > 3) {
        v->state = S_GROUND; /* the rest of the sequence is seen as text */
        v->np = v->need = 0;
    }
    return true;
}
