#include "preview.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "apps.h"
#include "archive.h"
#include "git.h"
#include "icons.h"
#include "reader.h"
#include "screen.h"
#include "syntax.h"

enum { FIRST = 65536, MOST = 4 << 20, NAMES = 5000 };

typedef struct {
    char *text;
    uint8_t *color; /* a role for every byte */
    int tint;       /* a role for the background, or 0 */
} Line;

static Line *line;
static int n, room, top, page = 1;
static char shown[PATH_SIZE];
static uint64_t size;
static time_t mtime;
static bool with_icons, hidden_too, diff, cut; /* cut: there is more than has been read */
static uint32_t state;
static size_t want;                /* bytes to read */
static int target;                 /* the line that was looked for, or 0 */
static bool go_there;
/* What a command says is shown when it comes. */
static enum { NOTHING, DIFF, TAR } waiting;
static bool news;
static void (*tell)(void);

static void came(void)
{
    news = true;
    tell();
}

/* ---- lines ------------------------------------------------------------- */

static void clear(void)
{
    for (int i = 0; i < n; i++) {
        free(line[i].text);
        free(line[i].color);
    }
    n = 0;
    cut = false;
}

/* A line whose bytes have the colors in roles, or all the same one if it is NULL. */
static void add(const char *s, size_t len, const uint8_t *roles, int role)
{
    char *out = xmalloc(len * 4 + 1);
    uint8_t *color = xmalloc(len * 4 + 1);
    size_t k = 0, col = 0;
    color[0] = (uint8_t)role;
    for (size_t i = 0; i < len && col < 400; i++) {
        size_t from = k;
        if (s[i] == '\t') {
            do
                out[k++] = ' ';
            while (++col % 4);
        } else {
            out[k++] = s[i] ? s[i] : ' ';
            col++;
        }
        memset(color + from, roles ? roles[i] : role, k - from);
    }
    out[k] = 0;
    if (n == room)
        line = xrealloc(line, (size_t)(room = room ? room * 2 : 256) * sizeof *line);
    line[n++] = (Line){out, color, 0};
}

static void addf(int role, const char *f, ...) __attribute__((format(printf, 2, 3)));
static void addf(int role, const char *f, ...)
{
    char b[PATH_SIZE];
    va_list ap;
    va_start(ap, f);
    vsnprintf(b, sizeof b, f, ap);
    va_end(ap);
    add(b, strlen(b), NULL, role);
}

/* "Size      31 M", with the name of the thing in another color. */
static void fact(const char *what, const char *value)
{
    char b[200];
    uint8_t roles[200];
    int len = snprintf(b, sizeof b, "%-10s%.150s", what, value);
    memset(roles, DK_TEXT, sizeof roles);
    memset(roles, DK_DIM, 10);
    add(b, (size_t)len, roles, 0);
}

int entry_color(const Entry *e)
{
    return e->broken ? DK_BAD : e->dir ? DK_ACCENT : e->link ? DK_S8 : S_ISREG(e->mode) && e->mode & 0111 ? DK_GOOD
           : path_base(e->name)[0] == '.' ? DK_DIM : DK_TEXT;
}

/* An icon and the name of a file or a folder, after the first bytes of a line. */
static void add_name(const char *before, const Entry *e, const char *name)
{
    char b[PATH_SIZE];
    uint8_t roles[PATH_SIZE];
    int hue, at = snprintf(b, sizeof b, "%.40s", before), k = 0;
    const char *icon = icon_for(e, &hue);
    memset(roles, DK_DIM, (size_t)at);
    if (icons_on()) {
        k = snprintf(b + at, sizeof b - (size_t)at, "%s ", icon);
        memset(roles + at, hue, (size_t)k);
    }
    int end = imin(at + k + snprintf(b + at + k, sizeof b - (size_t)(at + k), "%s", name), (int)sizeof b - 1);
    memset(roles + at + k, entry_color(e), (size_t)(end - at - k));
    add(b, (size_t)end, roles, 0);
}

/* ---- packages ---------------------------------------------------------- */

typedef struct { int files, names; uint64_t bytes; } Count;

static bool add_packed(void *ctx, const Packed *p)
{
    Count *c = ctx;
    char name[PATH_SIZE], bytes[16], before[24];
    c->files += !p->dir;
    c->bytes += p->size;
    if (c->names++ >= NAMES)
        return true; /* only counted */
    size_text(bytes, p->size);
    snprintf(before, sizeof before, "%6s  ", p->dir ? "" : bytes);
    int len = snprintf(name, sizeof name, "%.*s", imin((int)p->len, 4000), p->name);
    char *whole = xstrdup(name);
    if (len && whole[len - 1] == '/')
        whole[len - 1] = 0;
    add_name(before, &(Entry){.name = whole, .dir = p->dir}, name);
    free(whole);
    return true;
}

/* The first line tells how much there is, when that is known. */
static void add_sum(const Count *c, bool more)
{
    char bytes[16], b[100];
    size_text(bytes, c->bytes);
    int len = snprintf(b, sizeof b, "%d file%s, %s%s", c->files, c->files == 1 ? "" : "s", bytes, more ? " so far" : "");
    free(line[0].text);
    free(line[0].color);
    line[0].text = xstrdup(b);
    line[0].color = xmalloc((size_t)len + 1);
    memset(line[0].color, DK_DIM, (size_t)len + 1);
    if (c->names > NAMES)
        addf(DK_DIM, "and %d more", c->names - NAMES);
}

static void show_tar(void)
{
    size_t len;
    const char *s = reader_text(&len);
    Count c = {0};
    Packed p;
    if (!len && reader_done()) {
        clear();
        addf(DK_DIM, "tar cannot read it");
        return;
    }
    clear();
    add("", 0, NULL, DK_DIM);
    add("", 0, NULL, DK_DIM);
    for (const char *end; (end = memchr(s, '\n', len)); s = end + 1) {
        if (archive_tar_line(s, (size_t)(end - s), &p))
            add_packed(&c, &p);
        len -= (size_t)(end + 1 - s);
    }
    add_sum(&c, !reader_done());
}

/* ---- changes ----------------------------------------------------------- */

/* False if there is nothing to show, such as of a file that is not text. */
static bool show_diff(void)
{
    static uint8_t roles[8 + 20000];
    static char b[8 + 20000];
    size_t len;
    const char *s = reader_text(&len);
    const Lang *lang = NULL;
    int was = 0, now = 0, first = 0; /* lines; first: of the first change */
    int st = 0;
    bool any = false;
    int keep = top;
    for (const char *end; len; s = end) {
        end = memchr(s, '\n', len);
        size_t l = end ? (size_t)(end - s) : len;
        end = end ? end + 1 : s + len;
        len -= (size_t)(end - s);
        if (l > 2 && s[0] == '@' && s[1] == '@') {
            if (!any) {
                clear();
                lang = syntax_of(shown, "", 0);
            } else {
                add("", 0, NULL, DK_DIM);
            }
            any = true;
            st = 0;
            if (sscanf(s, "@@ -%d%*[0-9,] +%d", &was, &now) != 2 && sscanf(s, "@@ -%d +%d", &was, &now) != 2)
                was = now = 1;
            const char *where = memmem(s + 2, l - 2, "@@", 2);
            int k = where ? (int)(l - (size_t)(where + 2 - s)) : 0;
            addf(DK_S6, "Line %d%.*s", now, imin(k, 200), k ? where + 2 : "");
            continue;
        }
        if (!any || !l)
            continue;
        if (l && s[l - 1] == '\r')
            l--;
        char sign = s[0];
        if (sign == '\\') {
            addf(DK_DIM, "       (no line end)");
            continue;
        }
        size_t text = l ? (size_t)imin((int)l - 1, 20000 - 1) : 0;
        int head = snprintf(b, 9, "%5d %c ", (sign == '-' ? was : now) % 100000, sign);
        memcpy(b + head, s + 1, text);
        memset(roles, DK_DIM, (size_t)head);
        memset(roles + head, DK_TEXT, text);
        if (lang) {
            int after = syntax_line(lang, s + 1, (int)text, st, roles + head);
            if (sign != '-')
                st = after;
        }
        if (sign != ' ') {
            roles[6] = sign == '+' ? DK_GOOD : DK_BAD;
            if (!first)
                first = n;
        }
        add(b, (size_t)head + text, roles, 0);
        line[n - 1].tint = sign == '+' ? DK_GOOD : sign == '-' ? DK_BAD : 0;
        was += sign != '+';
        now += sign != '-';
    }
    top = keep;
    return any;
}

/* ---- reading ----------------------------------------------------------- */

static void show_folder(const char *path)
{
    Files in = {.hidden = hidden_too};
    if (!files_load(&in, path))
        addf(DK_BAD, "%s", strerror(errno));
    else if (!in.nv)
        addf(DK_DIM, "(empty)");
    for (int i = 0; i < imin(in.nv, NAMES); i++) {
        const Entry *e = files_at(&in, i);
        char name[NAME_MAX + 2];
        snprintf(name, sizeof name, "%s%s", e->name, e->dir ? "/" : "");
        add_name("", e, name);
    }
    files_free(&in);
}

static void show_facts(const char *path, const Entry *e)
{
    char bytes[16], when[40];
    App *a = e->broken ? NULL : app_for(path);
    struct tm tm;
    strftime(when, sizeof when, "%e %b %Y %H:%M", localtime_r(&e->mtime, &tm));
    size_text(bytes, e->size);
    add_name("", e, path_base(e->name));
    addf(DK_TEXT, " ");
    fact("Size", bytes);
    fact("Changed", when);
    snprintf(when, sizeof when, "%03o", (unsigned)(e->mode & 0777));
    fact("Mode", when);
    if (e->gone)
        addf(DK_BAD, "It has been removed");
    else if (e->broken)
        addf(DK_BAD, "A link to something that is not there");
    else if (a)
        fact("Opens in", a->name);
}

static void show_text(const char *path, const char *buf, size_t len)
{
    const Lang *lang = syntax_of(path, buf, len);
    uint8_t *roles = lang ? xmalloc(len) : NULL;
    int st = 0;
    if (cut) { /* not a part of a line, if there is a whole one */
        const char *last = memrchr(buf, '\n', len);
        len = last ? (size_t)(last - buf) + 1 : len;
    }
    for (size_t at = 0; at < len;) {
        const char *end = memchr(buf + at, '\n', len - at);
        size_t l = end ? (size_t)(end - buf) - at : len - at;
        size_t text = l && buf[at + l - 1] == '\r' ? l - 1 : l;
        if (lang)
            st = syntax_line(lang, buf + at, (int)text, st, roles);
        add(buf + at, text, roles, DK_TEXT);
        at += l + 1;
    }
    free(roles);
}

static void show_file(const char *path, const Entry *e)
{
    int fd = S_ISREG(e->mode) && !e->broken ? open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC) : -1;
    char *buf = fd >= 0 ? xmalloc(want) : NULL;
    size_t len = 0;
    for (ssize_t k; fd >= 0 && len < want && (k = read(fd, buf + len, want - len)) > 0;)
        len += (size_t)k;
    cut = len == want && want < MOST;
    Count c = {0};
    if (len > 4 && buf[0] == 'P' && buf[1] == 'K') {
        add("", 0, NULL, DK_DIM);
        add("", 0, NULL, DK_DIM);
        if (archive_zip(fd, add_packed, &c)) {
            add_sum(&c, false);
            cut = false;
            goto out;
        }
        clear();
    }
    if (len && archive_is_tar(path, buf, len)) {
        char file[PATH_SIZE + 2], dir[PATH_SIZE];
        snprintf(dir, sizeof dir, "%s", path);
        *strrchr(dir, '/') = 0;
        snprintf(file, sizeof file, "./%s", path_base(path));
        /* With a colon in the name tar would look for another machine. */
        const char *const argv[] = {"tar", "-tvf", file, strchr(file, ':') ? "--force-local" : NULL, NULL};
        if (reader_start(dir[0] ? dir : "/", argv, 2 << 20, came)) {
            waiting = TAR;
            addf(DK_DIM, "Reading the package");
            cut = false;
            goto out;
        }
    }
    if (len && !memchr(buf, 0, len))
        show_text(path, buf, len);
    else
        show_facts(path, e);
out:
    if (fd >= 0)
        close(fd);
    free(buf);
}

void preview_load(const char *path, const Entry *e, bool hidden, bool changes, void (*changed)(void))
{
    bool same = strcmp(path, shown) == 0;
    int to = e ? e->line : 0;
    tell = changed;
    if (to != target || !same)
        go_there = to > 0;
    target = to;
    if (same && !(to > n && cut && want < MOST) && (!e || (e->size == size && e->mtime == mtime)) && hidden == hidden_too && with_icons == icons_on() && changes == diff
        && (!changes || state == git_state())) {
        if (news && waiting == TAR) {
            show_tar();
        } else if (news && waiting == DIFF && reader_done() && !show_diff()) {
            clear();
            waiting = NOTHING;
            show_file(path, e);
        }
        if (news && reader_done())
            waiting = waiting == DIFF ? NOTHING : waiting;
        news = false;
        return;
    }
    reader_stop();
    waiting = NOTHING;
    news = false;
    if (!same || changes != diff) {
        top = 0;
        want = FIRST;
    }
    snprintf(shown, sizeof shown, "%s", path);
    hidden_too = hidden;
    with_icons = icons_on();
    diff = changes;
    state = git_state();
    if (!path[0] || !e) {
        clear();
        return;
    }
    size = e->size;
    mtime = e->mtime;
    if (changes) {
        char dir[PATH_SIZE], file[PATH_SIZE + 2];
        snprintf(dir, sizeof dir, "%s", path);
        *strrchr(dir, '/') = 0;
        snprintf(file, sizeof file, "./%s", path_base(path));
        /* It must not start a program that the repository names. */
        const char *const argv[] = {"git", "--no-optional-locks", "-c", "core.fsmonitor=false", "diff", "--no-color",
                                    "--no-ext-diff", "--no-textconv", "HEAD", "--", file, NULL};
        if (reader_start(dir[0] ? dir : "/", argv, 1 << 20, came)) {
            waiting = DIFF;
            if (!same) /* or else the old ones stay until the new ones are here */
                clear();
            return;
        }
    }
    clear();
    if (e->dir)
        show_folder(path);
    else
        show_file(path, e);
    while (target > n && cut && want < MOST) {
        want *= 8;
        clear();
        show_file(path, e);
    }
}

/* ---- showing ----------------------------------------------------------- */

void preview_scroll(int by)
{
    top += by;
    if (top + page > n && cut && want < MOST) { /* more of it, the next time */
        want *= 8;
        mtime = -1;
    } else {
        top = iclamp(top, 0, imax(n - page, 0));
    }
    top = imax(top, 0);
}

int preview_page(void) { return page; }

void preview_title(char *out, size_t bytes)
{
    char part[24] = "";
    if (n > page)
        snprintf(part, sizeof part, "  %d%%", (int)((int64_t)imin(top + page, n) * 100 / n));
    snprintf(out, bytes, "%s%s%s", path_base(shown), diff && n && line[0].color[0] == DK_S6 ? "  changes" : "", part);
}

static void draw_line(int x, int y, int w, const Line *l, bool found)
{
    char part[1700];
    int from = x, all = w;
    for (size_t i = 0, k; l->text[i] && w > 0; i += k) {
        for (k = 1; l->text[i + k] && l->color[i + k] == l->color[i] && k < sizeof part - 1; k++)
            ;
        memcpy(part, l->text + i, k);
        part[k] = 0;
        /* Without colors the words of the language are told apart by weight. */
        int used = scr_text(x, y, w, scr_style(l->color[i], DK_BG, found || (scr_plain() && l->color[i] == DK_S3) ? VA_BOLD : 0), part);
        x += used;
        w -= used;
    }
    if (l->tint)
        scr_tint(from, y, all, l->tint);
}

void preview_draw(int x, int y, int w, int h)
{
    page = imax(h, 1);
    if (go_there)
        top = target - 1 - page / 2;
    go_there = false;
    top = iclamp(top, 0, imax(n - page, 0));
    if (n > page) {
        w -= 2;
        scr_bar(x + w + 1, y, h, n, top, page, scr_style(DK_DIM, DK_BG, 0));
    }
    for (int i = 0; i < h && top + i < n; i++) {
        bool found = top + i == target - 1;
        draw_line(x, y + i, w, &line[top + i], found);
        if (found)
            scr_tint(x, y + i, w, DK_WARN);
    }
}
