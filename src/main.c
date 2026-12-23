/* dcos - the dc programs under one roof: files on the left, programs on the
 * right. SPDX-License-Identifier: MIT */
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/inotify.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define DCKIT_IMPLEMENTATION
#include "dckit.h"

#include "apps.h"
#include "files.h"
#include "find.h"
#include "jobs.h"
#include "load.h"
#include "pane.h"
#include "screen.h"
#include "session.h"
#include "term.h"

#define VERSION "0.3.0"

static const char usage[] =
    "dcos " VERSION " - files and the dc programs side by side in a Linux terminal\n\n"
    "Usage: dcos [options] [folder]\n\n"
    "  -t, --theme NAME     color theme; --theme list shows them\n"
    "      --prefix KEY     the key that calls dcos from a program, such as ctrl-space,\n"
    "                       ctrl-a or f12 (default ctrl-space)\n"
    "      --new            do not go back to the session that is running\n"
    "      --check          show the start-up check even if nothing has changed\n"
    "      --list           print which programs there are, and exit\n"
    "      --colors N       0, 16, 256 or 24bit; normally detected\n"
    "      --ascii          draw lines with ASCII characters\n"
    "  -h, --help           show this help\n"
    "  -V, --version        show the version\n\n"
    "Without --new, dcos goes back to the session that was left with Ctrl+Space d,\n"
    "and to the folder if one is given.\n\n"
    "Settings are in ~/.config/dcos/config and the shared ones in ~/.config/dc/config.\n"
    "Programs of your own are in ~/.config/dcos/apps. See man dcos.\n";

enum { MAX_PANES = 9, WIDE = 80, MIN_W = 40, MIN_H = 10, UNDOS = 20 };

typedef enum { M_MAIN, M_BOOT, M_APPS, M_THEMES, M_HELP, M_PALETTE, M_PROMPT, M_CONFIRM } Mode;

static Files files;
static Pane *panes[MAX_PANES];
static int npanes, cur;
static bool in_program;    /* the keys go to the program */
static bool zoom, prefixed, running = true, dirty = true;
static int split = 40;     /* width of the files, per cent */
static int prefix_key = ' ', prefix_mods = MOD_CTRL;
static char prefix_name[24] = "Ctrl+Space";
static Mode mode;
static int W, H;
static char message[600];
static bool message_bad;

static bool show_load = true;
static Load load = {-1, -1};

static int theme_no, color_bits;
static bool painted = true;
static char own_config[PATH_SIZE];

/* ---- messages ---------------------------------------------------------- */

static void say(const char *f, ...) __attribute__((format(printf, 1, 2)));
static void complain(const char *f, ...) __attribute__((format(printf, 1, 2)));

#define FORMAT_MESSAGE(bad) \
    do { \
        va_list ap; \
        va_start(ap, f); \
        vsnprintf(message, sizeof message, f, ap); \
        va_end(ap); \
        message_bad = bad; \
        dirty = true; \
    } while (0)

static void say(const char *f, ...) { FORMAT_MESSAGE(false); }
static void complain(const char *f, ...) { FORMAT_MESSAGE(true); }

/* ---- layout ------------------------------------------------------------ */

typedef struct { int x, w; } Span;

static bool alone(void) { return W < WIDE || zoom; }
static int left_width(void) { return iclamp(W * split / 100, 24, W - 41); }
static Span files_span(void) { return alone() ? (Span){0, W} : (Span){0, left_width()}; }
static Span program_span(void)
{
    int l = left_width() + 1;
    return alone() ? (Span){0, W} : (Span){l, W - l};
}
static int rows(void) { return H - 2; }
static Pane *pane(void) { return npanes ? panes[cur] : NULL; }

static void fit_panes(void)
{
    if (W < MIN_W || H < MIN_H)
        return;
    for (int i = 0; i < npanes; i++)
        pane_size(panes[i], program_span().w, rows());
}

static void focus(bool program)
{
    program = program && npanes;
    if (program != in_program && pane() && pane()->vt->focus_events)
        pane_send(pane(), program ? "\x1b[I" : "\x1b[O", 3);
    in_program = program;
    if (!program)
        zoom = false;
    fit_panes();
    dirty = true;
}

/* ---- the folder -------------------------------------------------------- */

static int notify_fd = -1, notify_dir = -1;
static bool stale;
static uint64_t loaded_at;

static void notified(void *ctx)
{
    char buf[8192] __attribute__((aligned(8)));
    (void)ctx;
    while (read(notify_fd, buf, sizeof buf) > 0)
        stale = true;
}

static void watch_dir(void)
{
    if (notify_fd < 0)
        return;
    if (notify_dir >= 0)
        inotify_rm_watch(notify_fd, notify_dir);
    notify_dir = inotify_add_watch(notify_fd, files.dir,
                                   IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_CLOSE_WRITE | IN_ATTRIB
                                       | IN_DELETE_SELF | IN_MOVE_SELF | IN_ONLYDIR);
}

static bool go(const char *dir, const char *select)
{
    if (!files_load(&files, dir)) {
        complain("%s: %s", path_base(dir), strerror(errno));
        return false;
    }
    if (select)
        files_select(&files, select);
    watch_dir();
    loaded_at = now_ms();
    dirty = true;
    return true;
}

static bool parent(char *dir)
{
    char *s = strrchr(dir, '/');
    if (!s || strcmp(dir, "/") == 0)
        return false;
    s[s == dir ? 1 : 0] = 0;
    return true;
}

static void reload(void)
{
    char dir[PATH_SIZE];
    stale = false;
    loaded_at = now_ms();
    dirty = true;
    if (files_load(&files, files.dir))
        return;
    snprintf(dir, sizeof dir, "%s", files.dir);
    while (parent(dir)) /* the folder is gone: the nearest that is left */
        if (files_load(&files, dir)) {
            watch_dir();
            complain("That folder is not there any more");
            return;
        }
}

static void go_up(void)
{
    char dir[PATH_SIZE], name[NAME_MAX + 1];
    snprintf(dir, sizeof dir, "%s", files.dir);
    snprintf(name, sizeof name, "%s", path_base(dir));
    if (parent(dir))
        go(dir, name);
}

static bool current_path(char *out, size_t size)
{
    Entry *e = files_current(&files);
    return e && path_join(out, size, files.dir, e->name);
}

/* ---- programs ---------------------------------------------------------- */

static void show_pane(int i)
{
    if (i >= 0 && i < npanes) {
        cur = i;
        panes[i]->changed = true;
        focus(true);
    }
}

static void run(const char *name, const char *command, const char *file)
{
    if (!file)
        for (int i = 0; i < npanes; i++)
            if (panes[i]->plain && panes[i]->pid && strcmp(panes[i]->name, name) == 0 && strcmp(name, "shell") != 0) {
                show_pane(i);
                return;
            }
    if (npanes == MAX_PANES) {
        complain("%d programs are open already. Close one first", MAX_PANES);
        return;
    }
    Pane *p = pane_open(name, command, file, files.dir, program_span().w, rows());
    if (!p) {
        complain("%s could not be started: %s", name, strerror(errno));
        return;
    }
    p->plain = !file;
    panes[npanes++] = p;
    message[0] = 0;
    show_pane(npanes - 1);
}

static void run_app(const App *a, const char *file)
{
    if (a->path[0])
        run(a->name, a->command, file);
    else
        complain("%s is not installed", a->name);
}

static void edit(const char *path)
{
    static const char *const fallback[] = {"nano", "vim", "vi", "less"};
    char where[PATH_SIZE];
    App *a = app_named("dcedit");
    if (a && a->path[0]) {
        run_app(a, path);
        return;
    }
    const char *e = getenv("VISUAL");
    if (!e || !*e)
        e = getenv("EDITOR");
    for (int i = 0; (!e || !*e) && i < LEN(fallback); i++)
        if (in_path(fallback[i], where, sizeof where))
            e = fallback[i];
    if (e && *e && strlen(e) < 500)
        run("editor", e, path);
    else
        complain("There is no text editor. Install dcedit or set $EDITOR");
}

static void open_path(const char *path)
{
    const char *name = path_base(path);
    struct stat st;
    if (stat(path, &st) != 0) {
        int e = errno;
        if (lstat(path, &st) == 0 && S_ISLNK(st.st_mode))
            complain("%s is a link to something that is not there", name);
        else
            complain("%s: %s", name, strerror(e));
    } else if (S_ISDIR(st.st_mode)) {
        go(path, NULL);
    } else if (!S_ISREG(st.st_mode)) {
        complain("%s is not a regular file", name);
    } else if (access(path, R_OK) != 0) {
        complain("%s: %s", name, strerror(errno));
    } else {
        App *a = app_for(path);
        if (a)
            run_app(a, path);
        else if (is_text(path))
            edit(path);
        else
            complain("No program opens %s. Press o to choose one", name);
    }
}

static void open_current(void)
{
    char path[PATH_SIZE];
    if (current_path(path, sizeof path))
        open_path(path);
    else if (files.nv)
        complain("The path is too long");
}

static void list_picks(void);

static void drop_pane(int i)
{
    pane_close(panes[i]);
    memmove(&panes[i], &panes[i + 1], (size_t)(--npanes - i) * sizeof *panes);
    if (cur > i || cur == npanes)
        cur = imax(cur - 1, 0);
    prefixed = false;
    if (!npanes)
        focus(false);
    else
        panes[cur]->changed = true;
    fit_panes();
    dirty = true;
    stale = true; /* it may have changed something, and not every disk tells */
    if (mode == M_PALETTE) /* the tabs have other numbers now */
        list_picks();
}

static void look_after_panes(void)
{
    for (int i = 0; i < npanes; i++) {
        Pane *p = panes[i];
        pane_flush(p);
        if (p->vt->bell) {
            p->vt->bell = false;
            term_write("\a", 1);
        }
        if (p->told || !pane_ended(p))
            continue;
        bool well = WIFEXITED(p->status) && WEXITSTATUS(p->status) == 0;
        if (strcmp(p->name, "shell") == 0 || (well && p->vt->had_alt)) {
            drop_pane(i--);
            continue;
        }
        /* What it wrote may be worth reading. */
        char line[160];
        int n = WIFSIGNALED(p->status)
                    ? snprintf(line, sizeof line, "\x1b[0m\r\n[%s was ended by signal %d. Press Enter.]", p->name,
                               WTERMSIG(p->status))
                    : snprintf(line, sizeof line, "\x1b[0m\r\n[%s ended with code %d. Press Enter.]", p->name,
                               WEXITSTATUS(p->status));
        vt_write(p->vt, line, (size_t)n);
        p->vt->show_cursor = false;
        p->vt->mouse = VM_NONE;
        p->told = true;
        p->changed = true;
    }
    panes_reap();
}

/* ---- working on files -------------------------------------------------- */

typedef struct {
    JobKind kind;
    JobItem *items;
    int n;
} Undo;

static Undo undos[UNDOS];
static int nundo;
static bool undoing;
static char **clip; /* paths waiting to be pasted */
static int nclip;
static bool cut;

static void free_items(JobItem *it, int n)
{
    for (int i = 0; i < n; i++) {
        free(it[i].from);
        free(it[i].to);
    }
    free(it);
}

static void push_undo(JobKind kind, JobItem *items, int n)
{
    if (!n) {
        free(items);
        return;
    }
    if (nundo == UNDOS) {
        free_items(undos[0].items, undos[0].n);
        memmove(undos, undos + 1, (size_t)--nundo * sizeof *undos);
    }
    undos[nundo++] = (Undo){kind, items, n};
}

static void plural(char out[48], int n) { snprintf(out, 48, n == 1 ? "%d item" : "%d items", n); }

static void job_finished(Job *j)
{
    static const char *const did[] = {"Copied", "Moved", "Moved to the trash:", "Undone:", "Undone:", "Undone:"};
    JobItem *back = xcalloc((size_t)imax(j->n, 1), sizeof *back);
    int n = 0;
    char count[48];
    for (int i = 0; i < j->n; i++) {
        JobItem *it = &j->items[i];
        if (undoing && !it->done) { /* can be tried again */
            back[n++] = (JobItem){it->from, it->to, false};
            it->from = it->to = NULL;
        } else if (!undoing && it->done) {
            if (j->kind == J_COPY) {
                back[n++] = (JobItem){it->to, NULL, false};
                it->to = NULL;
            } else {
                back[n++] = (JobItem){it->to, it->from, false};
                it->from = it->to = NULL;
            }
        }
    }
    push_undo(undoing ? j->kind : j->kind == J_COPY ? J_TRASH : j->kind == J_MOVE ? J_BACK : J_UNTRASH, back, n);
    plural(count, j->done);
    const char *verb = undoing ? "Undone:" : did[j->kind];
    if (j->failed || (j->stopped && j->done < j->n))
        complain("%s %s, %d not done%s%s", verb, count, j->n - j->done, j->error[0] ? ". " : "", j->error);
    else
        say("%s %s%s", verb, count, undoing ? "" : ". u undoes it");
    undoing = false;
    job_free(j);
    reload();
}

static bool busy(void)
{
    if (job_running())
        complain("Wait until the files are ready, or stop with Ctrl+C");
    return job_running() != NULL;
}

/* The marked files, or the one under the cursor. */
static char **chosen(int *n)
{
    int m = files_marked(&files);
    char path[PATH_SIZE], **out = xcalloc((size_t)imax(m, 1), sizeof *out);
    *n = 0;
    for (int i = 0; i < files.nv; i++) {
        Entry *e = files_at(&files, i);
        if ((m ? e->marked : i == files.cur) && path_join(path, sizeof path, files.dir, e->name))
            out[(*n)++] = xstrdup(path);
    }
    return out;
}

static void clear_marks(void)
{
    for (int i = 0; i < files.n; i++)
        files.all[i].marked = false;
}

static void clear_clip(void)
{
    for (int i = 0; i < nclip; i++)
        free(clip[i]);
    free(clip);
    clip = NULL;
    nclip = 0;
}

static void start(JobKind kind, const char *dest, char **paths, int n)
{
    JobItem *it = xcalloc((size_t)imax(n, 1), sizeof *it);
    for (int i = 0; i < n; i++)
        it[i].from = paths[i];
    undoing = false;
    message[0] = 0;
    if (!job_start(kind, dest, it, n, job_finished))
        complain("The work could not be started: %s", strerror(errno));
}

static void take_to_clip(bool cutting)
{
    int n;
    char count[48], **paths = chosen(&n);
    if (!n) {
        free(paths);
        return;
    }
    clear_clip();
    clip = paths;
    nclip = n;
    cut = cutting;
    clear_marks();
    plural(count, n);
    say("%s to %s. Go to a folder and press v", count, cut ? "move" : "copy");
}

static void paste(void)
{
    if (!nclip) {
        say("Nothing to paste. Take files with c or x first");
        return;
    }
    if (busy())
        return;
    if (cut) {
        char from[PATH_SIZE];
        snprintf(from, sizeof from, "%s", clip[0]);
        if (parent(from) && strcmp(from, files.dir) == 0) {
            say("They are in this folder already");
            return;
        }
        start(J_MOVE, files.dir, clip, nclip);
        free(clip);
        clip = NULL;
        nclip = 0;
    } else { /* a copy can be pasted many times */
        char **again = xcalloc((size_t)nclip, sizeof *again);
        for (int i = 0; i < nclip; i++)
            again[i] = xstrdup(clip[i]);
        start(J_COPY, files.dir, again, nclip);
        free(again);
    }
}

static void trash(void)
{
    if (busy())
        return;
    int n;
    char **paths = chosen(&n);
    if (n)
        start(J_TRASH, NULL, paths, n);
    free(paths);
}

static void undo(void)
{
    if (busy())
        return;
    if (!nundo) {
        say("Nothing to undo");
        return;
    }
    Undo u = undos[--nundo];
    message[0] = 0;
    undoing = true;
    if (!job_start(u.kind, NULL, u.items, u.n, job_finished)) {
        undoing = false;
        complain("The work could not be started: %s", strerror(errno));
    }
}

/* ---- the preview ------------------------------------------------------- */

static struct {
    char path[PATH_SIZE];
    uint64_t size;
    time_t mtime;
    char **line;
    int n;
    bool dim;
} preview;

static void preview_add(const char *s, size_t n)
{
    char *out = xmalloc(n * 4 + 1);
    size_t k = 0, col = 0;
    for (size_t i = 0; i < n && col < 400; i++) {
        if (s[i] == '\t') {
            do
                out[k++] = ' ';
            while (++col % 4);
        } else {
            out[k++] = s[i];
            col++;
        }
    }
    out[k] = 0;
    preview.line = xrealloc(preview.line, (size_t)(preview.n + 1) * sizeof *preview.line);
    preview.line[preview.n++] = out;
}

static void preview_addf(const char *f, ...) __attribute__((format(printf, 1, 2)));
static void preview_addf(const char *f, ...)
{
    char b[PATH_SIZE];
    va_list ap;
    va_start(ap, f);
    vsnprintf(b, sizeof b, f, ap);
    va_end(ap);
    preview_add(b, strlen(b));
}

static void preview_load(void)
{
    char path[PATH_SIZE], size[16], when[40];
    Entry *e = files_current(&files);
    if (!e || !current_path(path, sizeof path))
        path[0] = 0;
    if (strcmp(path, preview.path) == 0 && (!e || (e->size == preview.size && e->mtime == preview.mtime)))
        return;
    for (int i = 0; i < preview.n; i++)
        free(preview.line[i]);
    preview.n = 0;
    snprintf(preview.path, sizeof preview.path, "%s", path);
    preview.dim = false;
    if (!path[0])
        return;
    preview.size = e->size;
    preview.mtime = e->mtime;
    if (e->dir) {
        Files in = {.hidden = files.hidden};
        if (!files_load(&in, path))
            preview_addf("%s", strerror(errno));
        else if (!in.nv)
            preview_addf("(empty)");
        for (int i = 0; i < imin(in.nv, 300); i++)
            preview_addf("%s%s", files_at(&in, i)->name, files_at(&in, i)->dir ? "/" : "");
        files_free(&in);
        return;
    }
    int fd = S_ISREG(e->mode) && !e->broken ? open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC) : -1;
    static char buf[65536];
    ssize_t n = fd >= 0 ? read(fd, buf, sizeof buf) : -1;
    if (fd >= 0)
        close(fd);
    if (n > 0 && !memchr(buf, 0, (size_t)n)) {
        for (ssize_t at = 0; at < n && preview.n < 300;) {
            char *end = memchr(buf + at, '\n', (size_t)(n - at));
            size_t len = end ? (size_t)(end - buf - at) : (size_t)(n - at);
            preview_add(buf + at, len && buf[at + (ssize_t)len - 1] == '\r' ? len - 1 : len);
            at += (ssize_t)len + 1;
        }
        return;
    }
    preview.dim = true;
    App *a = e->broken ? NULL : app_for(path);
    struct tm tm;
    strftime(when, sizeof when, "%e %b %Y %H:%M", localtime_r(&e->mtime, &tm));
    size_text(size, e->size);
    preview_addf("%s", e->name);
    preview_addf(" ");
    preview_addf("Size      %s", size);
    preview_addf("Changed   %s", when);
    preview_addf("Mode      %03o", (unsigned)(e->mode & 0777));
    if (e->broken)
        preview_addf("A link to something that is not there");
    else if (a)
        preview_addf("Opens in  %s", a->name);
}

/* ---- drawing ----------------------------------------------------------- */

typedef struct { const char *key, *text; } Hint;

static int draw_hints(int x, int y, int w, const Hint *h, int n)
{
    int at = x;
    for (int i = 0; i < n; i++) {
        int need = scr_width(h[i].key) + 1 + scr_width(h[i].text) + 2;
        if (at + need > x + w)
            break;
        at += scr_text(at, y, w, scr_style(DK_ACCENT, DK_PANEL, VA_BOLD), h[i].key) + 1;
        at += scr_text(at, y, w, scr_style(DK_DIM, DK_PANEL, 0), h[i].text) + 2;
    }
    return at - x;
}

static void draw_files(void)
{
    Span s = files_span();
    bool on = !in_program;
    char path[PATH_SIZE], size[16], when[24];
    scr_fill(s.x, 0, s.w, 1, scr_style(DK_TEXT, DK_PANEL, 0));
    path_short(path, sizeof path, files.dir);
    Style title = scr_style(on ? DK_ACCENT : DK_DIM, DK_PANEL, on ? VA_BOLD : 0);
    int used = scr_tail(s.x + 1, 0, s.w - 2, title, path);
    if (files.filter[0]) {
        char f[140];
        snprintf(f, sizeof f, "/%s", files.filter);
        scr_text(s.x + 2 + used, 0, s.w - used - 3, scr_style(DK_WARN, DK_PANEL, 0), f);
    }

    files_scroll(&files, rows());
    if (!files.nv)
        scr_text(s.x + 2, 2, s.w - 3, scr_style(DK_DIM, DK_BG, 0),
                 files.filter[0] ? "Nothing matches" : files.n ? "Only hidden files. Press ." : "An empty folder");
    bool dates = s.w >= 48;
    int name_w = s.w - 3 - 7 - (dates ? 13 : 0);
    time_t t = time(NULL);
    for (int i = 0; i < rows() && files.top + i < files.nv; i++) {
        int row = files.top + i, y = 1 + i;
        Entry *e = files_at(&files, row);
        int bg = DK_BG, fg = e->broken ? DK_BAD : e->dir ? DK_ACCENT : e->link ? DK_S8
                 : S_ISREG(e->mode) && e->mode & 0111 ? DK_GOOD : e->name[0] == '.' ? DK_DIM : DK_TEXT;
        Style name = scr_style(fg, bg, e->dir ? VA_BOLD : 0), side = scr_style(DK_DIM, bg, 0);
        if (row == files.cur) {
            name = side = on ? scr_selected() : scr_style(fg, DK_PANEL, VA_BOLD);
            if (color_bits == 0 && !on)
                name.attr = side.attr = VA_UNDERLINE;
            scr_fill(s.x, y, s.w, 1, name);
        }
        if (e->marked) {
            Style m = name;
            if (row != files.cur)
                m = name = scr_style(DK_WARN, bg, VA_BOLD);
            scr_text(s.x, y, 1, m, "*");
        }
        int k = scr_text(s.x + 1, y, name_w, name, e->name);
        if (scr_width(e->name) > name_w)
            scr_text(s.x + name_w, y, 1, side, "~");
        else if (k < name_w && (e->dir || e->link))
            scr_text(s.x + 1 + k, y, 1, side, e->dir ? "/" : "@");
        if (!e->dir) {
            size_text(size, e->size);
            scr_text(s.x + 2 + name_w + 6 - (int)strlen(size), y, 6, side, size);
        }
        if (dates) {
            struct tm tm;
            localtime_r(&e->mtime, &tm);
            bool near = e->mtime <= t + 3600 && e->mtime > t - 300 * 86400;
            strftime(when, sizeof when, near ? "%e %b %H:%M" : "%e %b  %Y", &tm);
            scr_text(s.x + s.w - 13, y, 12, side, when);
        }
    }
}

static void draw_preview(Span s)
{
    scr_fill(s.x, 0, s.w, 1, scr_style(DK_TEXT, DK_PANEL, 0));
    preview_load();
    if (preview.path[0])
        scr_text(s.x + 1, 0, s.w - 2, scr_style(DK_DIM, DK_PANEL, 0), path_base(preview.path));
    for (int i = 0; i < imin(preview.n, rows()); i++)
        scr_text(s.x + 1, 1 + i, s.w - 1, scr_style(preview.dim ? DK_DIM : DK_TEXT, DK_BG, 0), preview.line[i]);
}

/* Draws the tabs, or with find_x >= 0 tells which of them is there. */
static int tabs(Span s, int find_x)
{
    int x = s.x;
    for (int i = 0; i < npanes; i++) {
        char t[64];
        snprintf(t, sizeof t, " %d %s%s ", i + 1, panes[i]->name, panes[i]->told ? " ended" : "");
        int w = (int)strlen(t);
        if (find_x >= x && find_x < x + w)
            return i;
        if (find_x < 0) {
            Style st = i == cur ? in_program ? scr_selected() : scr_style(DK_BRIGHT, DK_PANEL, VA_BOLD)
                                : scr_style(DK_DIM, DK_PANEL, 0);
            scr_text(x, 0, s.x + s.w - x, st, t);
        }
        x += w;
    }
    return -1;
}

static void draw_program(Span s)
{
    Pane *p = pane();
    Vt *v = p->vt;
    scr_fill(s.x, 0, s.w, 1, scr_style(DK_TEXT, DK_PANEL, 0));
    tabs(s, -1);
    if (p->view && v->pushed != p->seen) /* stay at the same text */
        p->view += (int)(v->pushed - p->seen);
    p->view = iclamp(p->view, 0, vt_history(v));
    p->seen = v->pushed;
    if (p->view) {
        char t[32];
        int n = snprintf(t, sizeof t, " %d lines back ", p->view);
        scr_text(s.x + s.w - n, 0, n, scr_style(DK_WARN, DK_PANEL, VA_BOLD), t);
    }
    VCell empty = {' ', VC_DEFAULT, VC_DEFAULT, 0};
    for (int y = 0; y < rows(); y++) {
        const VLine *l = y < v->rows ? vt_line(v, y - p->view) : NULL;
        for (int x = 0; x < s.w; x++)
            scr_cell(s.x + x, 1 + y, l && x < l->n ? &l->c[x] : &empty);
    }
    p->changed = false;
    if (in_program && mode == M_MAIN && !p->view && v->show_cursor && !p->told)
        scr_cursor(s.x + imin(v->x, s.w - 1), 1 + v->y, true);
}

/* A list in the middle, for the mouse too. */
static struct { int x, y, w, h, top, n; } box;
static int pick;           /* selected row of the list */
static char typed[64];     /* the filter of the list of programs */

static void open_box(int w, int h, const char *title)
{
    box.w = imin(w, W - 2);
    box.h = imin(h, H - 2);
    box.x = (W - box.w) / 2;
    box.y = imax((H - box.h) / 2, 0);
    scr_box(box.x, box.y, box.w, box.h, title);
}

static int listed[128], nlisted;
static char with_file[PATH_SIZE]; /* "open with" */

static void list_apps(void)
{
    nlisted = 0;
    for (int i = 0; i < napps && nlisted < LEN(listed); i++)
        if (!typed[0] || strcasestr(apps[i].name, typed) || strcasestr(apps[i].about, typed))
            listed[nlisted++] = i;
    pick = iclamp(pick, 0, imax(nlisted - 1, 0));
}

static void draw_app(int x, int y, int w, const App *a, bool selected)
{
    static const char *const news[] = {"", "new", "updated", "gone"};
    bool have = a->path[0];
    Style s = selected ? scr_selected() : scr_style(have ? DK_TEXT : DK_FAINT, DK_PANEL, 0);
    if (selected)
        scr_fill(x, y, w, 1, s);
    scr_text(x + 1, y, 13, s, a->name);
    scr_text(x + 15, y, 9, selected ? s : scr_style(DK_DIM, DK_PANEL, 0), a->version);
    scr_text(x + 25, y, 3, selected ? s : scr_style(have ? DK_GOOD : DK_FAINT, DK_PANEL, VA_BOLD), have ? "OK" : "-");
    const char *n = mode == M_BOOT ? news[a->change] : "";
    int nw = *n ? (int)strlen(n) + 1 : 0;
    scr_text(x + 29, y, w - 30 - nw, s, a->about);
    if (nw)
        scr_text(x + w - nw, y, nw, selected ? s : scr_style(DK_WARN, DK_PANEL, VA_BOLD), n);
}

static void draw_apps(bool boot)
{
    char t[200];
    list_apps();
    open_box(72, nlisted + (boot ? 7 : 5), boot ? "dcos " VERSION : with_file[0] ? "Open with" : "Programs");
    int x = box.x + 1, w = box.w - 2, y = box.y + 1;
    if (boot)
        snprintf(t, sizeof t, "Looking for the dc programs in $PATH");
    else if (typed[0])
        snprintf(t, sizeof t, "/%s", typed);
    else
        snprintf(t, sizeof t, "Type to search, Enter starts");
    scr_text(x + 1, y, w - 2, scr_style(!boot && typed[0] ? DK_WARN : DK_DIM, DK_PANEL, 0), t);
    box.n = imax(box.h - (boot ? 7 : 5), 1);
    box.top = boot ? 0 : iclamp(box.top, pick - box.n + 1, pick);
    box.top = iclamp(box.top, 0, imax(nlisted - box.n, 0));
    for (int i = 0; i < box.n && box.top + i < nlisted; i++)
        draw_app(x, y + 2 + i, w, &apps[listed[box.top + i]], !boot && box.top + i == pick);
    if (boot) {
        snprintf(t, sizeof t, "%d of %d programs ready", apps_found(), apps_family());
        scr_text(x + 1, box.y + box.h - 3, w - 2, scr_style(DK_BRIGHT, DK_PANEL, VA_BOLD), t);
        scr_text(x + 1, box.y + box.h - 2, w - 2, scr_style(DK_ACCENT, DK_PANEL, 0), "Press any key");
    }
}

static void draw_themes(void)
{
    int n = dk_theme_count();
    box.w = 24;
    box.h = imin(n + 2, H - 2);
    box.x = W - box.w - 1; /* at the side: the rest shows what the theme is like */
    box.y = 1;
    scr_box(box.x, box.y, box.w, box.h, "Theme");
    box.n = box.h - 2;
    box.top = iclamp(iclamp(box.top, pick - box.n + 1, pick), 0, imax(n - box.n, 0));
    for (int i = 0; i < box.n && box.top + i < n; i++) {
        bool sel = box.top + i == pick;
        Style s = sel ? scr_selected() : scr_style(DK_TEXT, DK_PANEL, 0);
        if (sel)
            scr_fill(box.x + 1, box.y + 1 + i, box.w - 2, 1, s);
        scr_text(box.x + 2, box.y + 1 + i, box.w - 4, s, dk_theme_get(box.top + i)->name);
    }
}

static const Hint help[] = {
    {"", "Files"},
    {"Enter", "open the folder, or the file in its program"},
    {"Backspace", "the folder above; ~ goes home"},
    {"Space", "mark; * turns the marks around, Esc clears them"},
    {"c  x  v", "copy, cut, paste into this folder"},
    {"d", "move to the trash; u undoes the last change"},
    {"n  R", "new folder, rename"},
    {"e  o", "edit as text, open with another program"},
    {"/  .  s", "filter, hidden files, order"},
    {"$", "a shell in this folder"},
    {":", "find an action, a program or a file; also Ctrl+P"},
    {"a  t  q", "programs, theme, quit"},
    {"Tab", "to the program"},
    {"", ""},
    {"", "PREFIX, and then"},
    {"Tab", "to the files, and back"},
    {"z", "the program in the whole window, and back"},
    {":", "find an action, a program or a file"},
    {"a  $", "start another program, a shell"},
    {"1-9 n p", "choose a program, the next, the previous"},
    {"< >", "move the border"},
    {"PgUp PgDn", "read what has scrolled away in a shell"},
    {"d", "detach: leave everything running; dcos comes back"},
    {"x  t  q", "close the program, theme, quit"},
};
static int help_top;

static void draw_help(void)
{
    open_box(66, LEN(help) + 2, "Help");
    int n = box.h - 2;
    help_top = iclamp(help_top, 0, LEN(help) - n);
    for (int i = 0; i < n; i++) {
        const Hint *h = &help[help_top + i];
        int y = box.y + 1 + i, x = box.x + 2, w = box.w - 4;
        if (!*h->key) {
            char t[80];
            bool p = strncmp(h->text, "PREFIX", 6) == 0;
            snprintf(t, sizeof t, "%s%s", p ? prefix_name : h->text, p ? h->text + 6 : "");
            scr_text(x, y, w, scr_style(DK_ACCENT2, DK_PANEL, VA_BOLD), t);
            continue;
        }
        scr_text(x + 1, y, 11, scr_style(DK_ACCENT, DK_PANEL, VA_BOLD), h->key);
        scr_text(x + 13, y, w - 13, scr_style(DK_TEXT, DK_PANEL, 0), h->text);
    }
}

/* The palette: one search for everything. */
typedef enum { P_TAB, P_ACTION, P_APP, P_FILE } PickKind;
typedef struct { PickKind kind; int ref, score; } Pick;

static const struct {
    const char *name, *key;
    /* Whose key it is: IN_DCOS and IN_PROGRAM come after the prefix, and the
     * latter needs a program. OWN has none. */
    enum { IN_FILES, IN_DCOS, IN_PROGRAM, OWN } where;
    int press;
} actions[] = {
    {"New folder", "n", IN_FILES, 'n'},
    {"Rename", "R", IN_FILES, 'R'},
    {"Copy", "c", IN_FILES, 'c'},
    {"Cut", "x", IN_FILES, 'x'},
    {"Paste", "v", IN_FILES, 'v'},
    {"Move to the trash", "d", IN_FILES, 'd'},
    {"Undo", "u", IN_FILES, 'u'},
    {"Edit as text", "e", IN_FILES, 'e'},
    {"Open with another program", "o", IN_FILES, 'o'},
    {"Filter the list", "/", IN_FILES, '/'},
    {"Show or hide hidden files", ".", IN_FILES, '.'},
    {"Change the order", "s", IN_FILES, 's'},
    {"Turn the marks around", "*", IN_FILES, '*'},
    {"Read the folder again", "r", IN_FILES, 'r'},
    {"Go home", "~", IN_FILES, '~'},
    {"Go to the folder above", "Backspace", IN_FILES, K_BACKSPACE},
    {"Shell in this folder", "$", IN_FILES, '$'},
    {"Theme", "t", IN_FILES, 't'},
    {"Show or hide the load", "", OWN, 0},
    {"Help", "?", IN_FILES, '?'},
    {"Detach: leave everything running", "d", IN_DCOS, 'd'},
    {"Quit", "q", IN_FILES, 'q'},
    {"Zoom the program", "z", IN_PROGRAM, 'z'},
    {"Close the program", "x", IN_PROGRAM, 'x'},
};

static bool after_prefix(int i) { return actions[i].where == IN_DCOS || actions[i].where == IN_PROGRAM; }

static Pick *picks;
static int npicks;
static uint64_t picked_at;  /* when the list was made */
static bool finding;        /* folders are still being read */

static void draw_palette(void);

/* A question on the last line: a text, or yes and no. */
static struct {
    char label[200], text[NAME_MAX + 1];
    size_t at;
    void (*done)(const char *text);
    void (*changed)(void);
} prompt;
static void (*confirmed)(void);

static bool load_shown(void) { return show_load && W >= WIDE && term_attached(); }

/* At the right end of the last line. Returns the columns it took. */
static int draw_load(int y)
{
    char t[16];
    int v[2] = {load.cpu, load.mem}, x = W - 20;
    if (!load_shown())
        return 0;
    for (int i = 0; i < 2; i++, x += 10) {
        scr_text(x, y, 3, scr_style(DK_DIM, DK_PANEL, 0), i ? "MEM" : "CPU");
        if (v[i] < 0)
            snprintf(t, sizeof t, "   -");
        else
            snprintf(t, sizeof t, "%3d%%", v[i]);
        scr_text(x + 4, y, 4, scr_style(v[i] >= 95 ? DK_BAD : v[i] >= 80 ? DK_WARN : DK_TEXT, DK_PANEL, 0), t);
    }
    return 21;
}

static void draw_status(void)
{
    static const Hint in_files[] = {{"Enter", "open"}, {"Space", "mark"}, {"c", "copy"}, {"x", "cut"}, {"v", "paste"},
                                    {"d", "trash"}, {"u", "undo"}, {":", "find"}, {"?", "help"}, {"a", "programs"}, {"Tab", "program"}};
    static const Hint after[] = {{"Tab", "files"}, {"z", "zoom"}, {"a", "programs"}, {":", "find"}, {"1-9", "choose"}, {"x", "close"},
                                 {"d", "detach"}, {"<>", "border"}, {"?", "help"}, {"q", "quit"}, {"Esc", "back"}};
    char t[300];
    int y = H - 1;
    scr_fill(0, y, W, 1, scr_style(DK_TEXT, DK_PANEL, 0));
    int width = W - draw_load(y);
    if (mode == M_PROMPT) {
        int x = 1 + scr_text(1, y, width / 2, scr_style(DK_ACCENT, DK_PANEL, VA_BOLD), prompt.label) + 1;
        char before[NAME_MAX + 1];
        snprintf(before, sizeof before, "%.*s", (int)prompt.at, prompt.text);
        int bw = scr_tail(x, y, width - x - 10, scr_style(DK_TEXT, DK_PANEL, 0), before);
        scr_text(x + bw, y, width - x - bw - 1, scr_style(DK_TEXT, DK_PANEL, 0), prompt.text + prompt.at);
        scr_cursor(x + bw, y, true);
        return;
    }
    if (mode == M_CONFIRM) {
        int x = 1 + scr_text(1, y, width - 14, scr_style(DK_WARN, DK_PANEL, VA_BOLD), prompt.label) + 2;
        draw_hints(x, y, width - x, (Hint[]){{"y", "yes"}, {"n", "no"}}, 2);
        return;
    }
    if (prefixed) {
        draw_hints(1, y, width - 2, after, LEN(after));
        return;
    }
    const Job *j = job_running();
    if (j) {
        char size[16];
        size_text(size, j->bytes);
        snprintf(t, sizeof t, "Working: %d of %d, %s copied. Ctrl+C stops", j->done + j->failed, j->n, size);
        scr_text(1, y, width - 2, scr_style(DK_WARN, DK_PANEL, VA_BOLD), t);
        return;
    }
    if (message[0]) {
        scr_text(1, y, width - 2, scr_style(message_bad ? DK_BAD : DK_GOOD, DK_PANEL, 0), message);
        return;
    }
    if (in_program) {
        draw_hints(1, y, width - 2, (Hint[]){{prefix_name, "dcos"}}, 1);
        return;
    }
    int marked = files_marked(&files);
    if (marked)
        snprintf(t, sizeof t, "%d marked", marked);
    else
        snprintf(t, sizeof t, "%d of %d", files.nv ? files.cur + 1 : 0, files.nv);
    int w = (int)strlen(t);
    scr_text(width - w - 1, y, w, scr_style(marked ? DK_WARN : DK_DIM, DK_PANEL, 0), t);
    draw_hints(1, y, width - w - 4, in_files, LEN(in_files) - !npanes);
}

static void draw(void)
{
    scr_size(W, H);
    scr_clear();
    if (W < MIN_W || H < MIN_H) {
        char t[80];
        snprintf(t, sizeof t, "dcos needs %d x %d", MIN_W, MIN_H);
        scr_text(0, 0, W, scr_style(DK_TEXT, DK_BG, 0), t);
        scr_flush();
        return;
    }
    if (!alone() || !in_program)
        draw_files();
    if (!alone() || in_program) {
        Span s = program_span();
        if (pane())
            draw_program(s);
        else
            draw_preview(s);
    }
    if (!alone())
        scr_vline(left_width(), 0, H - 1, scr_style(DK_LINE, DK_BG, 0));
    draw_status();
    switch (mode) {
    case M_BOOT: draw_apps(true); break;
    case M_APPS: draw_apps(false); break;
    case M_THEMES: draw_themes(); break;
    case M_HELP: draw_help(); break;
    case M_PALETTE: draw_palette(); break;
    default: break;
    }
    scr_flush();
}

static const char *pick_name(const Pick *p, char *buf, size_t size)
{
    const App *a;
    switch (p->kind) {
    case P_TAB: return panes[p->ref]->name;
    case P_ACTION: return actions[p->ref].name;
    case P_FILE: return found[p->ref];
    case P_APP: break;
    }
    a = &apps[p->ref];
    snprintf(buf, size, "%s  %s", a->name, a->about);
    return buf;
}

static void draw_palette(void)
{
    char b[160], t[64];
    open_box(76, 20, "Find");
    int x = box.x + 1, w = box.w - 2, y = box.y + 1;
    scr_text(x + 1, y, 1, scr_style(DK_ACCENT, DK_PANEL, VA_BOLD), ":");
    snprintf(b, sizeof b, "%.*s", (int)imin((int)prompt.at, 150), prompt.text);
    int bw = scr_tail(x + 3, y, w - 24, scr_style(DK_TEXT, DK_PANEL, 0), prompt.at < 150 ? b : prompt.text);
    scr_text(x + 3 + bw, y, w - 24 - bw, scr_style(DK_TEXT, DK_PANEL, 0), prompt.text + prompt.at);
    scr_cursor(x + 3 + bw, y, true);
    snprintf(t, sizeof t, "%d files%s", nfound, finding ? " ..." : nfound >= FIND_MAX ? ", not all" : "");
    int tw = (int)strlen(t);
    scr_text(x + w - tw - 1, y, tw, scr_style(DK_DIM, DK_PANEL, 0), t);

    box.n = box.h - 6;
    box.top = iclamp(iclamp(box.top, pick - box.n + 1, pick), 0, imax(npicks - box.n, 0));
    if (!npicks)
        scr_text(x + 1, y + 2, w - 2, scr_style(DK_DIM, DK_PANEL, 0), finding ? "Looking ..." : "Nothing matches");
    for (int i = 0; i < box.n && box.top + i < npicks; i++) {
        const Pick *p = &picks[box.top + i];
        bool sel = box.top + i == pick;
        const char *name = pick_name(p, b, sizeof b), *side = "file";
        int fg = DK_TEXT;
        switch (p->kind) {
        case P_TAB: snprintf(t, sizeof t, "tab %d", p->ref + 1); side = t; fg = DK_GOOD; break;
        case P_ACTION:
            snprintf(t, sizeof t, "%s%s%s", after_prefix(p->ref) ? prefix_name : "", after_prefix(p->ref) ? " " : "",
                     actions[p->ref].key);
            side = t;
            break;
        case P_APP: side = "program"; fg = DK_ACCENT2; break;
        case P_FILE:
            if (name[strlen(name) - 1] == '/')
                side = "folder", fg = DK_ACCENT;
            break;
        }
        int row = y + 2 + i, sw = (int)strlen(side);
        Style s = sel ? scr_selected() : scr_style(fg, DK_PANEL, 0);
        if (sel)
            scr_fill(x, row, w, 1, s);
        scr_tail(x + 1, row, w - sw - 4, s, name);
        scr_text(x + w - sw - 1, row, sw, sel ? s : scr_style(DK_DIM, DK_PANEL, 0), side);
    }
    draw_hints(x + 1, box.y + box.h - 2, w - 2, (Hint[]){{"Enter", "do or open"}, {"Tab", "show in the folder"},
                                                         {"Esc", "back"}}, 3);
}

/* ---- questions --------------------------------------------------------- */

static void ask(const char *label, const char *text, void (*done)(const char *), void (*changed)(void))
{
    snprintf(prompt.label, sizeof prompt.label, "%s", label);
    snprintf(prompt.text, sizeof prompt.text, "%s", text);
    prompt.at = strlen(prompt.text);
    prompt.done = done;
    prompt.changed = changed;
    message[0] = 0;
    mode = M_PROMPT;
}

static void confirm(void (*yes)(void), const char *f, ...) __attribute__((format(printf, 2, 3)));
static void confirm(void (*yes)(void), const char *f, ...)
{
    va_list ap;
    va_start(ap, f);
    vsnprintf(prompt.label, sizeof prompt.label, f, ap);
    va_end(ap);
    confirmed = yes;
    mode = M_CONFIRM;
}

static void prompt_insert(const char *s, size_t n)
{
    size_t len = strlen(prompt.text);
    if (len + n >= sizeof prompt.text)
        return;
    memmove(prompt.text + prompt.at + n, prompt.text + prompt.at, len - prompt.at + 1);
    memcpy(prompt.text + prompt.at, s, n);
    prompt.at += n;
}

static size_t before(size_t at)
{
    while (at > 0 && ((unsigned char)prompt.text[--at] & 0xC0) == 0x80)
        ;
    return at;
}

static size_t next(size_t at)
{
    if (prompt.text[at])
        at++;
    while (((unsigned char)prompt.text[at] & 0xC0) == 0x80)
        at++;
    return at;
}

static void prompt_key(const Event *ev)
{
    size_t len = strlen(prompt.text);
    switch (ev->key) {
    case K_ESC:
        mode = M_MAIN;
        if (prompt.changed) {
            prompt.text[0] = 0;
            prompt.changed();
        }
        return;
    case K_ENTER: mode = M_MAIN; prompt.done(prompt.text); return;
    case K_LEFT: prompt.at = before(prompt.at); return;
    case K_RIGHT: prompt.at = next(prompt.at); return;
    case K_HOME: prompt.at = 0; return;
    case K_END: prompt.at = len; return;
    case K_BACKSPACE:
    case K_DEL: {
        size_t a = ev->key == K_DEL ? prompt.at : before(prompt.at), b = ev->key == K_DEL ? next(prompt.at) : prompt.at;
        memmove(prompt.text + a, prompt.text + b, len - b + 1);
        prompt.at = a;
        break;
    }
    default:
        if (ev->mods & MOD_CTRL && ev->key == 'u') {
            prompt.text[0] = 0;
            prompt.at = 0;
        } else if (ev->mods & MOD_CTRL && ev->key == 'c') {
            mode = M_MAIN;
            return;
        } else if (ev->key >= ' ' && ev->key < 0x110000 && !(ev->mods & (MOD_CTRL | MOD_ALT))) {
            char u[4];
            prompt_insert(u, (size_t)utf8_encode((uint32_t)ev->key, u));
        } else {
            return;
        }
    }
    if (prompt.changed)
        prompt.changed();
}

static void filter_changed(void)
{
    if (!fmt(files.filter, sizeof files.filter, "%s", prompt.text))
        complain("That is too long");
    files_arrange(&files);
}

static void filter_done(const char *text) { (void)text; }

static bool good_name(const char *name)
{
    bool ok = name[0] && !strchr(name, '/') && strcmp(name, ".") != 0 && strcmp(name, "..") != 0;
    if (!ok && name[0])
        complain("A name cannot have a / in it, or be . or ..");
    return ok;
}

static void remember_one(JobKind kind, const char *from, const char *to)
{
    JobItem *it = xcalloc(1, sizeof *it);
    it->from = xstrdup(from);
    it->to = to ? xstrdup(to) : NULL;
    push_undo(kind, it, 1);
}

static void folder_done(const char *name)
{
    char path[PATH_SIZE];
    if (!good_name(name) || !path_join(path, sizeof path, files.dir, name))
        return;
    if (mkdir(path, 0777) != 0) {
        complain("%s: %s", name, strerror(errno));
        return;
    }
    remember_one(J_RMDIR, path, NULL);
    reload();
    files_select(&files, name);
}

static char renaming[PATH_SIZE];

static void rename_done(const char *name)
{
    char to[PATH_SIZE];
    if (!good_name(name) || strcmp(name, path_base(renaming)) == 0 || !path_join(to, sizeof to, files.dir, name))
        return;
    if (rename_new(renaming, to) != 0) {
        complain("%s: %s", name, errno == EEXIST ? "there is one with that name already" : strerror(errno));
        return;
    }
    remember_one(J_BACK, to, renaming);
    reload();
    files_select(&files, name);
}

/* ---- keys -------------------------------------------------------------- */

static void use_theme(int i)
{
    theme_no = i < 0 || i >= dk_theme_count() ? 0 : i;
    scr_theme(dk_theme_get(theme_no), color_bits, painted);
    dirty = true;
}

static int theme_before;

static void open_themes(void)
{
    theme_before = pick = theme_no;
    box.top = 0;
    mode = M_THEMES;
}

static void open_apps(const char *file)
{
    snprintf(with_file, sizeof with_file, "%s", file ? file : "");
    typed[0] = 0;
    pick = box.top = 0;
    mode = M_APPS;
}

static void open_shell(void) { run("shell", login_shell(), NULL); }

static void stop_running(void) { running = false; }

static void quit(void)
{
    int n = 0;
    char names[120] = "";
    for (int i = 0; i < npanes; i++)
        if (!panes[i]->told) {
            size_t k = strlen(names);
            snprintf(names + k, sizeof names - k, "%s%s", k ? ", " : "", panes[i]->name);
            n++;
        }
    if (job_running())
        confirm(stop_running, "Files are being copied. Stop that and quit?");
    else if (n)
        confirm(stop_running, "Quit, and close %s?", names);
    else
        running = false;
}

static void close_current(void)
{
    if (pane())
        drop_pane(cur);
}

static void ask_close(void)
{
    if (!pane())
        return;
    if (pane()->told)
        close_current();
    else
        confirm(close_current, "Close %s? What is not saved may be lost", pane()->name);
}

static void toggle_zoom(void)
{
    if (!npanes)
        return;
    bool z = !zoom;
    focus(true);
    zoom = z;
    fit_panes();
}

static void move_border(int by)
{
    split = iclamp(split + by, 15, 80);
    fit_panes();
}

static void scroll_back(int by)
{
    Pane *p = pane();
    if (p && in_program)
        p->view = iclamp(p->view + by, 0, vt_history(p->vt));
}

static void send_key(const Event *ev)
{
    char b[32];
    Pane *p = pane();
    if (p->told) {
        if (ev->key == K_ENTER || ev->key == K_ESC || ev->key == 'q')
            close_current();
        return;
    }
    if (ev->mods == MOD_SHIFT && (ev->key == K_PGUP || ev->key == K_PGDN) && !p->vt->on_alt) {
        scroll_back(ev->key == K_PGUP ? rows() - 1 : 1 - rows());
        return;
    }
    int n = vt_key(p->vt, ev->key, ev->mods, b);
    p->view = 0;
    pane_send(p, b, (size_t)n);
}

static void open_palette(void);
static void detach(void);

static void prefix_command(const Event *ev)
{
    bool keep = false;
    prefixed = false;
    if (ev->key == prefix_key && ev->mods == prefix_mods) { /* twice: it is for the program */
        if (in_program)
            send_key(ev);
        return;
    }
    if (ev->key >= '1' && ev->key <= '9') {
        show_pane(ev->key - '1');
        return;
    }
    switch (ev->key) {
    case K_TAB: focus(!in_program); break;
    case 'z': toggle_zoom(); break;
    case 'a': open_apps(NULL); break;
    case ':': open_palette(); break;
    case '$': open_shell(); break;
    case 'n': if (npanes) show_pane((cur + 1) % npanes); break;
    case 'p': if (npanes) show_pane((cur + npanes - 1) % npanes); break;
    case 'x': ask_close(); break;
    case '<': case K_LEFT: move_border(-3); keep = true; break;
    case '>': case K_RIGHT: move_border(3); keep = true; break;
    case K_PGUP: scroll_back(rows() - 1); keep = true; break;
    case K_PGDN: scroll_back(1 - rows()); keep = true; break;
    case 'd': detach(); break;
    case 't': open_themes(); break;
    case '?': help_top = 0; mode = M_HELP; break;
    case 'q': quit(); break;
    }
    prefixed = keep; /* these are pressed many times in a row */
}

static void files_key(const Event *ev)
{
    static const char *const order[] = {"name", "size", "time", "kind"};
    char path[PATH_SIZE];
    Entry *e = files_current(&files);
    if (ev->mods & MOD_CTRL) {
        if (ev->key == 'c') {
            if (job_running())
                job_stop();
            else
                quit();
        } else if (ev->key == 'p') {
            open_palette();
        }
        return;
    }
    if (ev->mods & MOD_ALT)
        return;
    message[0] = 0;
    switch (ev->key) {
    case K_UP: case 'k': files_move(&files, -1); break;
    case K_DOWN: case 'j': files_move(&files, 1); break;
    case K_PGUP: files_move(&files, 1 - rows()); break;
    case K_PGDN: files_move(&files, rows() - 1); break;
    case K_HOME: files_move(&files, -files.nv); break;
    case K_END: files_move(&files, files.nv); break;
    case K_ENTER: case K_RIGHT: case 'l': open_current(); break;
    case K_BACKSPACE: case K_LEFT: case 'h': go_up(); break;
    case '~': if (getenv("HOME")) go(getenv("HOME"), NULL); break;
    case K_TAB: focus(true); break;
    case ' ':
        if (e)
            e->marked = !e->marked;
        files_move(&files, 1);
        break;
    case '*':
        for (int i = 0; i < files.nv; i++)
            files_at(&files, i)->marked ^= true;
        break;
    case K_ESC:
        if (files.filter[0]) {
            files.filter[0] = 0;
            files_arrange(&files);
        } else {
            clear_marks();
        }
        break;
    case '/': ask("Filter:", files.filter, filter_done, filter_changed); break;
    case '.': files.hidden = !files.hidden; files_arrange(&files); break;
    case 's':
        files.sort = (files.sort + 1) % SORTS;
        files_arrange(&files);
        say("Sorted by %s", order[files.sort]);
        break;
    case 'r': reload(); break;
    case 'c': take_to_clip(false); break;
    case 'x': take_to_clip(true); break;
    case 'v': paste(); break;
    case 'd': case K_DEL: trash(); break;
    case 'u': undo(); break;
    case 'n': ask("New folder:", "", folder_done, NULL); break;
    case 'R': case K_F2:
        if (e && current_path(renaming, sizeof renaming))
            ask("New name:", e->name, rename_done, NULL);
        break;
    case 'e':
        if (e && S_ISREG(e->mode) && current_path(path, sizeof path))
            edit(path);
        break;
    case 'o':
        if (e && !e->broken && current_path(path, sizeof path))
            open_apps(path);
        break;
    case 'a': open_apps(NULL); break;
    case ':': open_palette(); break;
    case '$': case '!': open_shell(); break;
    case 't': open_themes(); break;
    case '?': case K_F1: help_top = 0; mode = M_HELP; break;
    case 'q': quit(); break;
    }
}

static void start_picked(void)
{
    list_apps();
    mode = M_MAIN;
    if (nlisted)
        run_app(&apps[listed[pick]], with_file[0] ? with_file : NULL);
}

static void apps_key(const Event *ev)
{
    size_t n = strlen(typed);
    switch (ev->key) {
    case K_ESC:
        if (n)
            typed[0] = 0;
        else
            mode = M_MAIN;
        break;
    case K_UP: pick--; break;
    case K_DOWN: case K_TAB: pick++; break;
    case K_PGUP: pick -= box.n; break;
    case K_PGDN: pick += box.n; break;
    case K_HOME: pick = 0; break;
    case K_END: pick = napps; break;
    case K_ENTER: start_picked(); break;
    case K_BACKSPACE: if (n) typed[n - 1] = 0; break;
    default:
        if (ev->mods & MOD_CTRL && ev->key == 'c')
            mode = M_MAIN;
        else if (ev->key > ' ' && ev->key < 127 && !ev->mods && n + 1 < sizeof typed) {
            typed[n] = (char)ev->key;
            typed[n + 1] = 0;
            pick = 0;
        }
    }
    pick = iclamp(pick, 0, imax(napps - 1, 0));
}

static void keep_theme(void)
{
    char how[200];
    mode = M_MAIN;
    if (dk_save_theme(own_config, dk_theme_get(theme_no)->name, how, sizeof how) == 0)
        say("Theme %s, %s", dk_theme_get(theme_no)->name, how);
    else
        complain("Theme %s, %s", dk_theme_get(theme_no)->name, how);
}

static int by_score(const void *a, const void *b)
{
    const Pick *x = a, *y = b;
    return x->score != y->score ? y->score - x->score : x->kind != y->kind ? (int)x->kind - (int)y->kind
                                                                          : x->ref - y->ref;
}

static bool runs_plain(const char *name)
{
    for (int i = 0; i < npanes; i++)
        if (panes[i]->plain && !panes[i]->told && strcmp(panes[i]->name, name) == 0)
            return true;
    return false;
}

static void add_pick(PickKind kind, int ref, int extra)
{
    char b[160];
    Pick p = {kind, ref, 0};
    int s = match(prompt.text, pick_name(&p, b, sizeof b));
    if (s < 0)
        return;
    p.score = prompt.text[0] ? s + extra : 0; /* without a text the order is that of the kinds */
    picks[npicks++] = p;
}

static void list_picks(void)
{
    Pick was = npicks && pick ? picks[pick] : (Pick){P_FILE, -1, 0};
    picks = xrealloc(picks, (size_t)(MAX_PANES + LEN(actions) + napps + nfound) * sizeof *picks);
    npicks = 0;
    for (int i = 0; i < npanes; i++)
        add_pick(P_TAB, i, 120);
    for (int i = 0; i < LEN(actions); i++)
        if (actions[i].where != IN_PROGRAM || npanes)
            add_pick(P_ACTION, i, 90);
    for (int i = 0; i < napps; i++)
        if (apps[i].path[0] && !runs_plain(apps[i].name))
            add_pick(P_APP, i, 100);
    for (int i = 0; i < nfound; i++)
        add_pick(P_FILE, i, 0);
    qsort(picks, (size_t)npicks, sizeof *picks, by_score);
    /* The list grows while folders are read: stay on what was chosen. */
    pick = 0;
    for (int i = 0; was.ref >= 0 && i < npicks; i++)
        if (picks[i].kind == was.kind && picks[i].ref == was.ref)
            pick = i;
    picked_at = now_ms();
    dirty = true;
}

static void palette_changed(void)
{
    pick = box.top = 0;
    list_picks();
}

static void open_palette(void)
{
    ask("", "", NULL, palette_changed);
    mode = M_PALETTE;
    find_start(files.dir, files.hidden);
    finding = find_step(15);
    npicks = 0;
    palette_changed();
}

static void close_palette(void)
{
    mode = M_MAIN;
    finding = false;
    npicks = 0;
    find_end();
}

/* Reads more folders, a little at a time. */
static void palette_work(void)
{
    finding = find_step(8);
    if (!finding || now_ms() - picked_at > 150)
        list_picks();
}

static void toggle_load(void)
{
    show_load = !show_load;
    if (dk_set(own_config, "load", show_load ? "yes" : "no") == 0)
        say("The load is %s", show_load ? "shown" : "hidden");
    else
        complain("Not saved: %s", strerror(errno));
}

static void files_key(const Event *ev);

static void do_pick(bool show)
{
    char path[PATH_SIZE], dir[PATH_SIZE];
    if (!npicks)
        return;
    Pick p = picks[pick];
    if (show && p.kind != P_FILE)
        return;
    bool ok = p.kind != P_FILE || path_join(path, sizeof path, files.dir, found[p.ref]);
    close_palette();
    if (!ok) {
        complain("The path is too long");
        return;
    }
    switch (p.kind) {
    case P_TAB: show_pane(p.ref); break;
    case P_APP: run_app(&apps[p.ref], NULL); break;
    case P_ACTION: {
        Event ev = {.type = EV_KEY, .key = actions[p.ref].press};
        if (actions[p.ref].where == OWN) {
            toggle_load();
        } else if (after_prefix(p.ref)) {
            prefix_command(&ev);
        } else {
            focus(false); /* where its question or result is seen */
            files_key(&ev);
        }
        break;
    }
    case P_FILE: {
        size_t n = strlen(path);
        bool folder = path[n - 1] == '/';
        if (folder)
            path[n - 1] = 0;
        if (show || folder)
            focus(false);
        if (!show) {
            open_path(path);
        } else {
            snprintf(dir, sizeof dir, "%s", path);
            if (parent(dir) && go(dir, NULL) && !files_select(&files, path_base(path))) {
                files.filter[0] = 0; /* it was the same folder, with a filter */
                files_arrange(&files);
                files_select(&files, path_base(path));
            }
        }
        break;
    }
    }
}

static void palette_key(const Event *ev)
{
    switch (ev->key) {
    case K_ESC: close_palette(); return;
    case K_ENTER: do_pick(false); return;
    case K_TAB: do_pick(true); return;
    case K_UP: pick--; break;
    case K_DOWN: pick++; break;
    case K_PGUP: pick -= box.n; break;
    case K_PGDN: pick += box.n; break;
    default:
        if (ev->mods & MOD_CTRL && (ev->key == 'c' || ev->key == 'p'))
            close_palette();
        else
            prompt_key(ev);
        return;
    }
    pick = iclamp(pick, 0, imax(npicks - 1, 0));
}

static void themes_key(const Event *ev)
{
    int n = dk_theme_count(), to = pick;
    switch (ev->key) {
    case K_ENTER: keep_theme(); return;
    case K_ESC: case 'q': use_theme(theme_before); mode = M_MAIN; return;
    case K_UP: case 'k': case 'T': to = (pick + n - 1) % n; break;
    case K_DOWN: case 'j': case 't': to = (pick + 1) % n; break;
    case K_HOME: to = 0; break;
    case K_END: to = n - 1; break;
    case K_PGUP: to = imax(pick - box.n, 0); break;
    case K_PGDN: to = imin(pick + box.n, n - 1); break;
    }
    if (to != pick)
        use_theme(pick = to);
}

static void key(const Event *ev)
{
    switch (mode) {
    case M_BOOT: mode = M_MAIN; return;
    case M_APPS: apps_key(ev); return;
    case M_THEMES: themes_key(ev); return;
    case M_PALETTE: palette_key(ev); return;
    case M_PROMPT: prompt_key(ev); return;
    case M_CONFIRM:
        if (ev->key == 'y' || ev->key == 'Y') {
            mode = M_MAIN;
            confirmed();
        } else if (ev->key == 'n' || ev->key == 'N' || ev->key == K_ESC || ev->mods & MOD_CTRL) {
            mode = M_MAIN;
        }
        return;
    case M_HELP:
        if (ev->key == K_DOWN || ev->key == 'j')
            help_top++;
        else if (ev->key == K_UP || ev->key == 'k')
            help_top--;
        else
            mode = M_MAIN;
        return;
    case M_MAIN: break;
    }
    if (prefixed) {
        prefix_command(ev);
    } else if (ev->key == prefix_key && ev->mods == prefix_mods) {
        prefixed = true;
        message[0] = 0;
    } else if (in_program) {
        message[0] = 0;
        send_key(ev);
    } else {
        files_key(ev);
    }
}

/* ---- mouse ------------------------------------------------------------- */

static void box_mouse(const Event *ev)
{
    if (ev->act == MA_WHEEL && mode == M_HELP) {
        help_top += ev->wheel * 3;
    } else if (ev->act == MA_WHEEL) {
        Event k = {.type = EV_KEY, .key = ev->wheel < 0 ? K_UP : K_DOWN};
        key(&k);
    } else if (ev->act == MA_DOWN) {
        bool in = ev->x >= box.x && ev->x < box.x + box.w && ev->y >= box.y && ev->y < box.y + box.h;
        int row = ev->y - box.y - (mode == M_THEMES ? 1 : 3);
        if (mode == M_PALETTE) {
            if (!in) {
                close_palette();
            } else if (row >= 0 && row < box.n && box.top + row < npicks) {
                pick = box.top + row;
                do_pick(false);
            }
            return;
        }
        if (mode == M_BOOT || mode == M_HELP || (!in && mode == M_APPS)) {
            mode = M_MAIN;
        } else if (!in) {
            use_theme(theme_before);
            mode = M_MAIN;
        } else if (row >= 0 && row < box.n && box.top + row < (mode == M_APPS ? nlisted : dk_theme_count())) {
            bool again = pick == box.top + row;
            pick = box.top + row;
            if (mode == M_APPS)
                start_picked();
            else if (again)
                keep_theme();
            else
                use_theme(pick);
        }
    }
}

static void mouse(const Event *ev)
{
    static bool dragging;
    if (W < MIN_W || H < MIN_H || mode == M_PROMPT || mode == M_CONFIRM)
        return;
    if (mode != M_MAIN) {
        box_mouse(ev);
        return;
    }
    if (ev->act == MA_UP)
        dragging = false;
    if (!alone() && ev->act == MA_DOWN && ev->x == left_width()) {
        dragging = true;
        return;
    }
    if (dragging) {
        if (ev->act == MA_MOVE) {
            split = iclamp((ev->x * 100 + W - 1) / W, 15, 80);
            fit_panes();
        }
        return;
    }
    bool on_files = alone() ? !in_program : ev->x < left_width();
    if (on_files) {
        int row = files.top + ev->y - 1;
        if (ev->act == MA_WHEEL) {
            files_move(&files, ev->wheel * 3);
        } else if (ev->act == MA_DOWN) {
            focus(false);
            prefixed = false;
            if (ev->y == 0) {
                if (ev->clicks == 2)
                    go_up();
            } else if (ev->y <= rows() && row < files.nv) {
                message[0] = 0;
                files.cur = row;
                if (ev->btn == 1 && ev->clicks == 2)
                    open_current();
                else if (ev->btn == 3)
                    files_at(&files, row)->marked ^= true;
            }
        }
        return;
    }
    Span s = program_span();
    Pane *p = pane();
    if (!p || ev->y > rows())
        return;
    if (ev->y == 0) {
        int t = ev->act == MA_DOWN ? tabs(s, ev->x) : -1;
        if (t >= 0 && ev->btn == 2) {
            show_pane(t);
            ask_close();
        } else if (t >= 0) {
            show_pane(t);
        }
        return;
    }
    if (ev->act == MA_DOWN && !in_program)
        focus(true);
    char b[32];
    int n = vt_mouse(p->vt, ev->act, ev->btn, ev->wheel, ev->mods, ev->x - s.x, ev->y - 1, b);
    if (n) {
        pane_send(p, b, (size_t)n);
    } else if (ev->act == MA_WHEEL && p->vt->on_alt && p->vt->mouse == VM_NONE) {
        n = vt_key(p->vt, ev->wheel < 0 ? K_UP : K_DOWN, 0, b); /* as terminals do for pagers */
        for (int i = 0; i < 3; i++)
            pane_send(p, b, (size_t)n);
    } else if (ev->act == MA_WHEEL) {
        p->view = iclamp(p->view - ev->wheel * 3, 0, vt_history(p->vt));
    }
}

static void pasted(const Event *ev)
{
    if (mode == M_PROMPT || mode == M_PALETTE) {
        prompt_insert(ev->text, strcspn(ev->text, "\r\n"));
        if (prompt.changed)
            prompt.changed();
    } else if (mode == M_MAIN && in_program && !pane()->told) {
        size_t n;
        char *s = vt_paste(pane()->vt, ev->text, ev->len, &n);
        pane_send(pane(), s, n);
        free(s);
    }
}

/* ---- the session ------------------------------------------------------- */

static int listener = -1, client = -1; /* sockets; no listener: it ends with its terminal */
static char no_session[300];           /* why there is no listener */

static bool set_prefix(const char *s);

/* The client says where its terminal is, and then only that something happened. */
static void leave_client(char what)
{
    if (client < 0)
        return;
    term_unwatch(client);
    term_detach();
    session_say(client, what);
    close(client);
    client = -1;
}

static void detach(void)
{
    if (listener < 0)
        complain("Cannot detach: %s", no_session);
    else
        leave_client(SAY_DETACHED);
}

/* The window was closed or the connection was lost. */
static void lost_client(void)
{
    leave_client(SAY_DETACHED);
    bool any = job_running() != NULL;
    for (int i = 0; i < npanes; i++)
        any |= !panes[i]->told;
    if (!any)
        running = false; /* there is nothing to come back to */
}

static void client_ready(void *ctx)
{
    char b[16];
    (void)ctx;
    ssize_t n = recv(client, b, sizeof b, MSG_DONTWAIT);
    if (n < 0 && (errno == EAGAIN || errno == EINTR))
        return;
    if (n <= 0 || memchr(b, SAY_LOST, (size_t)n))
        lost_client();
    else
        term_resized();
}

static void new_client(void *ctx)
{
    static Hello h;
    int tty[2];
    (void)ctx;
    int fd = session_accept(listener, &h, tty);
    if (fd < 0)
        return;
    bool again = W > 0;
    leave_client(SAY_MOVED);
    bool ok = term_attach(tty[0], tty[1], h.mouse);
    close(tty[0]);
    close(tty[1]);
    if (!ok || !term_watch(fd, client_ready, NULL)) {
        term_detach();
        session_say(fd, SAY_REFUSED);
        close(fd);
        return;
    }
    client = fd;
    session_say(fd, SAY_TAKEN);
    for (int i = 0; i < ENV_KEPT; i++) { /* for the programs that are started from now on */
        char *eq = strchr(h.env[i], '=');
        if (eq) {
            *eq = 0;
            setenv(h.env[i], eq + 1, 1);
        } else if (h.env[i][0]) {
            unsetenv(h.env[i]);
        }
    }
    color_bits = h.bits;
    scr_ascii(h.ascii);
    if (h.prefix[0])
        set_prefix(h.prefix);
    use_theme(h.theme[0] ? dk_theme_find(h.theme) : theme_no);
    term_size(&W, &H);
    fit_panes();
    scr_redraw();
    prefixed = false;
    if (again && mode == M_MAIN) {
        message[0] = 0;
        if (apps_load() || h.check)
            mode = M_BOOT; /* programs have come or gone meanwhile */
        if (h.dir[0] && go(h.dir, NULL))
            focus(false);
        stale = true;
    }
    dirty = true;
}

/* ---- start ------------------------------------------------------------- */

static bool set_prefix(const char *s)
{
    if (strcasecmp(s, "ctrl-space") == 0) {
        prefix_key = ' ';
        prefix_mods = MOD_CTRL;
        snprintf(prefix_name, sizeof prefix_name, "Ctrl+Space");
    } else if (strncasecmp(s, "ctrl-", 5) == 0 && strlen(s) == 6 && strchr("abcdefghijklmnopqrstuvwxyz", s[5] | 32)
               && !strchr("hijm", s[5] | 32)) { /* those are Backspace, Tab and Enter */
        prefix_key = s[5] | 32;
        prefix_mods = MOD_CTRL;
        snprintf(prefix_name, sizeof prefix_name, "Ctrl+%c", prefix_key - 32);
    } else if ((*s == 'f' || *s == 'F') && atoi(s + 1) >= 1 && atoi(s + 1) <= 12) {
        prefix_key = K_F1 + atoi(s + 1) - 1;
        prefix_mods = 0;
        snprintf(prefix_name, sizeof prefix_name, "F%d", atoi(s + 1));
    } else {
        return false;
    }
    return true;
}

static int bits_named(const char *s)
{
    return !strcmp(s, "0") || !strcmp(s, "none") ? 0 : !strcmp(s, "16") ? 4 : !strcmp(s, "256") ? 8
         : !strcmp(s, "24bit") || !strcmp(s, "true") ? 24 : -1;
}

static int bad(const char *what, const char *arg)
{
    fprintf(stderr, "dcos: %s: %s\nTry dcos --help\n", what, arg);
    return 2;
}

static void list(void)
{
    for (int i = 0; i < napps; i++) {
        const App *a = &apps[i];
        printf("%-10s %-10s %-4s %s\n", a->name, a->version, a->path[0] ? "OK" : "-", a->about);
    }
    printf("%d of %d programs ready\n", apps_found(), apps_family());
    if (apps_problem[0])
        fprintf(stderr, "dcos: %s\n", apps_problem);
}

int main(int argc, char **argv)
{
    struct dk_config shared;
    const char *folder = NULL, *theme = NULL, *prefix = NULL, *settings_problem = NULL;
    char value[200];
    bool check = false, only_list = false, fresh = false;
    int bits = -1, ascii = -1;

    dk_load(&shared);
    dk_own_path(own_config, sizeof own_config, "dcos");
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
            fputs(usage, stdout);
            return 0;
        } else if (!strcmp(a, "-V") || !strcmp(a, "--version")) {
            puts("dcos " VERSION);
            return 0;
        } else if (!strcmp(a, "--check")) {
            check = true;
        } else if (!strcmp(a, "--new")) {
            fresh = true;
        } else if (!strcmp(a, "--list")) {
            only_list = true;
        } else if (!strcmp(a, "--ascii")) {
            ascii = 1;
        } else if (!strcmp(a, "-t") || !strcmp(a, "--theme") || !strcmp(a, "--prefix") || !strcmp(a, "--colors")) {
            if (!v)
                return bad("a value is missing", a);
            i++;
            if (!strcmp(a, "--prefix"))
                prefix = v;
            else if (strcmp(a, "--colors") != 0)
                theme = v;
            else if ((bits = bits_named(v)) < 0)
                return bad("not 0, 16, 256 or 24bit", v);
        } else if (a[0] == '-' && a[1]) {
            return bad("unknown option", a);
        } else {
            folder = a;
        }
    }
    if (theme && !strcmp(theme, "list")) {
        for (int i = 0; i < dk_theme_count(); i++)
            puts(dk_theme_get(i)->name);
        return 0;
    }

    /* The command line, our own settings, the shared ones, the default. */
    if (theme && (theme_no = dk_theme_find(theme)) < 0)
        return bad("no such theme", theme);
    if (!theme) {
        theme_no = dk_get(own_config, "theme", value, sizeof value) ? dk_theme_find(value) : -1;
        if (theme_no < 0)
            theme_no = shared.theme;
    }
    if (prefix && !set_prefix(prefix))
        return bad("not a key for --prefix", prefix);
    if (!prefix && dk_get(own_config, "prefix", value, sizeof value) && !set_prefix(value))
        settings_problem = "prefix";
    if (dk_get(own_config, "split", value, sizeof value)) {
        int n = atoi(value);
        if (n >= 15 && n <= 80)
            split = n;
        else
            settings_problem = "split";
    }
    if (dk_get(own_config, "hidden", value, sizeof value))
        files.hidden = !strcasecmp(value, "yes");
    if (dk_get(own_config, "load", value, sizeof value))
        show_load = strcasecmp(value, "no") != 0;
    color_bits = bits >= 0 ? bits : shared.color >= 0 ? shared.color : dk_color_bits();
    painted = shared.background != 0;
    scr_ascii(ascii == 1 || shared.ascii == 1);

    if (only_list || !isatty(STDOUT_FILENO)) {
        apps_load();
        list();
        return 0;
    }
    if (!isatty(STDIN_FILENO)) {
        fputs("dcos: needs an interactive terminal\n", stderr);
        return 1;
    }
    char *start_dir = realpath(folder ? folder : ".", NULL);
    static Hello hello;
    hello_init(&hello);
    hello.bits = color_bits;
    hello.mouse = shared.mouse != 0;
    hello.check = check;
    hello.ascii = ascii == 1 || shared.ascii == 1;
    if (theme)
        snprintf(hello.theme, sizeof hello.theme, "%s", dk_theme_get(theme_no)->name);
    if (prefix)
        snprintf(hello.prefix, sizeof hello.prefix, "%s", prefix);
    if (getenv("DCOS")) {
        /* A session shown inside itself would draw itself for ever. */
        snprintf(no_session, sizeof no_session, "this dcos runs inside another");
    } else {
        if (folder && !start_dir) {
            fprintf(stderr, "dcos: %s: %s\n", folder, strerror(errno));
            return 1;
        }
        if (folder)
            fmt(hello.dir, sizeof hello.dir, "%s", start_dir);
        int fd;
        for (int tries = 0; (fd = session_find(&listener, no_session, sizeof no_session)) >= 0 && !fresh; tries++) {
            int code = client_run(fd, &hello); /* -1: it was just ending */
            if (code < 0 && tries < 50) {
                usleep(20000);
                continue;
            }
            if (code < 0)
                fputs("dcos: the session does not answer\n", stderr);
            free(start_dir);
            return code < 0 ? 1 : code;
        }
        if (fd >= 0) {
            close(fd);
            snprintf(no_session, sizeof no_session, "another session is running, and there can be one");
        }
    }
    bool changed = apps_load();
    if (!start_dir || !files_load(&files, start_dir)) {
        fprintf(stderr, "dcos: %s: %s\n", folder ? folder : ".", strerror(errno));
        if (listener >= 0)
            session_remove();
        return 1;
    }
    free(start_dir);
    if (listener >= 0) {
        pid_t pid = fork();
        if (pid > 0) {
            close(listener);
            int code = client_run(session_connect(), &hello);
            if (code < 0)
                fputs("dcos: the session did not start\n", stderr);
            return code < 0 ? 1 : code;
        }
        if (pid < 0) {
            snprintf(no_session, sizeof no_session, "%s", strerror(errno));
            session_remove();
            close(listener);
            listener = -1;
        } else {
            struct stat st;
            int null = open("/dev/null", O_RDWR);
            setsid();
            dup2(null, 0);
            dup2(null, 1);
            if (fstat(2, &st) != 0 || !S_ISREG(st.st_mode)) /* a log is kept */
                dup2(null, 2);
            if (null > 2)
                close(null);
            if (chdir("/") != 0) /* no disk is held in use */
                return 1;
        }
    }
    if (!term_init(listener >= 0) || (listener < 0 && !term_attach(0, 1, hello.mouse))) {
        perror("dcos");
        return 1;
    }
    if (listener >= 0)
        term_watch(listener, new_client, NULL);
    notify_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (notify_fd >= 0)
        term_watch(notify_fd, notified, NULL);
    watch_dir();
    use_theme(theme_no);
    if (changed || check)
        mode = M_BOOT;
    else
        say("%d of %d dc programs ready. Press ? for help", apps_found(), apps_family());
    if (apps_problem[0])
        complain("%s", apps_problem);
    else if (settings_problem)
        complain("~/.config/dcos/config: %s has a value that is not understood", settings_problem);

    uint64_t drawn = 0, load_at = 0; /* when to read it next */
    uint64_t born = now_ms();
    if (term_attached())
        term_size(&W, &H);
    while (running) {
        look_after_panes();
        uint64_t t = now_ms();
        if (stale && t - loaded_at >= 200)
            reload();
        if (pane() && pane()->changed && (in_program || !alone()))
            dirty = true;
        if (load_shown() && t >= load_at) {
            Load l = load_read();
            load_at = t + (l.cpu < 0 ? 500 : 2000);
            dirty |= l.cpu != load.cpu || l.mem != load.mem;
            load = l;
        }
        if (mode == M_PALETTE && finding)
            palette_work();
        int wait = -1;
        /* Programs that write much are drawn 60 times a second, keys at once. */
        if (!term_attached() || term_pending()) {
            /* The picture is drawn when there is somebody to take it. */
        } else if (dirty && t - drawn >= 16) {
            draw();
            dirty = false;
            drawn = t;
        } else if (dirty) {
            wait = (int)(16 - (t - drawn));
        }
        if (stale && (wait < 0 || wait > 200))
            wait = 200;
        for (int i = 0; i < npanes; i++)
            if (panes[i]->on && (wait < 0 || wait > 20))
                wait = 20;
        if (load_shown() && (wait < 0 || t + (uint64_t)wait > load_at))
            wait = (int)(load_at - t);
        if (mode == M_PALETTE && finding)
            wait = 0;
        if (!W) { /* the first client is on its way */
            wait = 1000;
            running = t - born < 5000;
        }
        Event ev;
        if (!term_poll(&ev, wait))
            continue;
        switch (ev.type) {
        case EV_KEY: key(&ev); dirty = true; break;
        case EV_MOUSE:
            mouse(&ev);
            dirty |= ev.act != MA_MOVE || ev.btn;
            break;
        case EV_PASTE: pasted(&ev); dirty = true; break;
        case EV_RESIZE:
            term_size(&W, &H);
            fit_panes();
            scr_redraw();
            dirty = true;
            break;
        case EV_GONE:
            if (listener >= 0)
                lost_client();
            else
                running = false;
            break;
        case EV_QUIT: running = false; break;
        case EV_NONE: dirty |= job_running() != NULL; break;
        }
    }
    if (listener >= 0) { /* first: from now on a new dcos is a new session */
        term_unwatch(listener);
        session_remove();
        close(listener);
    }
    job_stop();
    job_wait();
    while (npanes)
        drop_pane(npanes - 1);
    leave_client(SAY_ENDED);
    term_detach();
    return 0;
}
