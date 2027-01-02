/* dcos - the dc programs under one roof: programs in the whole window, the files in
 * a window over them, and how the machine is doing at the side. SPDX-License-Identifier: MIT */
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
#include <sys/prctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define DCKIT_IMPLEMENTATION
#include "dckit.h"

#include "apps.h"
#include "child.h"
#include "docker.h"
#include "files.h"
#include "find.h"
#include "folio.h"
#include "module.h"
#include "news.h"
#include "git.h"
#include "icons.h"
#include "jobs.h"
#include "load.h"
#include "own.h"
#include "pane.h"
#include "panel.h"
#include "places.h"
#include "preview.h"
#include "rename.h"
#include "screen.h"
#include "search.h"
#include "session.h"
#include "settings.h"
#include "song.h"
#include "tabs.h"
#include "task.h"
#include "sound.h"
#include "status.h"
#include "term.h"
#include "text.h"
#include "timed.h"
#include "zen.h"

#define VERSION "0.66.0"

static const char usage[] =
    "dcos " VERSION " - the dc programs and your files in one Linux terminal\n\n"
    "Usage: dcos [options] [folder | @layout]\n\n"
    "  -t, --theme NAME     color theme; --theme list shows them\n"
    "      --prefix KEY     the key that calls dcos from a program, such as ctrl-space,\n"
    "                       ctrl-a or f12 (default ctrl-space)\n"
    "  -s, --session NAME   another session beside the usual one, which is called default\n"
    "      --sessions       print the sessions that are running, and exit\n"
    "      --temp           a temporary dcos beside the session; it ends with its terminal\n"
    "      --do COMMAND     tell the session to do something, such as say, open, run or\n"
    "                       split; --do help tells more\n"
    "      --status         print how much processor and memory the session and its programs\n"
    "                       use, also when it is detached, and exit; with --json as JSON\n"
    "      --check          show the start-up check even if nothing has changed\n"
    "      --list           print which programs there are, and exit\n"
    "      --config         print the settings file with every setting explained, and exit\n"
    "      --colors N       0, 16, 256 or 24bit; normally detected\n"
    "      --ascii          draw lines with ASCII characters\n"
    "      --experimental-graphics\n"
    "                       real pictures of programs, also with graphics = no in the settings;\n"
    "                       dcos does not start in a terminal that cannot show them\n"
    "  -h, --help           show this help\n"
    "  -V, --version        show the version\n\n"
    "Without --temp, dcos goes back to the session that was left with Ctrl+Space d,\n"
    "and to the folder if one is given. @layout opens a folder and programs that were\n"
    "saved with that name, and @ alone lists the names.\n\n"
    "Settings are in ~/.config/dcos/config and the shared ones in ~/.config/dc/config.\n"
    "Programs of your own are in ~/.config/dcos/apps, actions of your own in\n"
    "~/.config/dcos/actions and modules of the panel in ~/.config/dcos/modules. See man dcos.\n";

static const char do_usage[] =
    "Usage: dcos --do COMMAND, in a tab of the session or anywhere else\n\n"
    "  say TEXT             show the text on the last line\n"
    "  warn TEXT            the same as something that went wrong\n"
    "  open FILE[:LINE]     open a file in its program, or show a folder\n"
    "  run COMMAND          run a program, or a command of the shell, in a new tab\n"
    "  start NAME COMMAND   the same, but stay where you are; prints the number of the tab\n"
    "  split [COMMAND]      the same on this tab, below the program; without a command a shell\n"
    "  beside [COMMAND]     the same at its right side\n"
    "  show TAB             go to a tab by its number or name, or to the files\n"
    "  action NAME          do an action of your own\n"
    "  send TAB TEXT        type the text and Enter to a program\n"
    "  keys TAB KEY...      press keys: a letter, enter, esc, up, f5, ctrl-c, alt-x and so on\n"
    "  read TAB [LINES]     print what is on its screen, or its last lines, or all\n"
    "  wait TAB             wait until the command of a shell or the program has ended; the\n"
    "                       exit code is that of it\n"
    "  wait TAB TEXT        wait until it has written the text; 1 if it ends without that\n"
    "  ask QUESTION         ask the user: the exit code is 0 for yes and 1 for no\n"
    "  ask QUESTION CHOICE...   print what was chosen; 1 if nothing was\n"
    "                       timeout=SECONDS at the end of ask and wait: give up, with code 124\n"
    "  name TAB NAME        give a name to a tab\n"
    "  group TAB [NAME]     put the tab into a group, or without a name take it out of its own\n"
    "  close TAB            close a tab without asking\n"
    "  zoom [TAB], zoom off  give a program the whole window, or take it back\n"
    "  layout NAME          open a layout\n"
    "  copy [TEXT]          copy the text, or what comes through a pipe\n"
    "  session NAME         go to another session in the same terminal; a new one is made\n"
    "  panel KEY=VALUE...   show what this program does on the panel: title, text, name, state,\n"
    "                       position, duration, percent, value, range, row, button, previous,\n"
    "                       pause, next and seek\n"
    "  panel clear          take it away\n"
    "  list                 print the programs: number, name, state, folder, and * for the chosen one\n"
    "  list --json          the same and more as JSON\n"
    "  events               print a line whenever something happens, until it is stopped\n"
    "  chosen               print the marked files, or else the one under the cursor\n"
    "  update               take a new version of dcos into use; the programs go on\n\n"
    "TAB is the number or the name of a tab, . for the chosen one, or me for\n"
    "the program that asks. If there are many programs on a tab, 2.1 is the first one of\n"
    "tab 2. They can have names too.\n";

enum { MAX_TABS = 9, MAX_PANES = MAX_TABS * TAB_PANES, WIDE = 80, MIN_W = 40, MIN_H = 10, UNDOS = 20 };

typedef enum { M_MAIN, M_BOOT, M_NEWS, M_APPS, M_THEMES, M_SESSIONS, M_LAYOUTS, M_SETTINGS, M_HELP, M_PALETTE, M_GLANCE, M_MOVE, M_PANEL, M_PROMPT, M_CONFIRM, M_ASKED } Mode;

static Files files;
/* The programs are on tabs, one to four on each, and panes has all of them in the same order.
 * The keys go to panes[cur], which is on tab_list[cur_tab]. */
static Tab tab_list[MAX_PANES];
static int ntabs, cur_tab;
static Group groups[GROUPS + 1];
static Pane *panes[MAX_PANES];
static int npanes, cur;
static bool in_program;    /* the keys go to the program */
static bool viewing;       /* tab 0, the preview, is in the place of the first half */
static bool follow = true; /* moving in the files chooses it */
static bool diffs = true; /* it shows what git says has changed, when something has */
static bool icons;         /* the font of the terminal has them: see icons.h */
static int tab_ends = ENDS_ROUND; /* with icons */
static bool marks = true;  /* beside the commands of a shell */
static bool follow_shell = true; /* cd in a shell takes the files there */
static uint64_t hint_at;   /* when to show what can follow the prefix, or 0 */
static bool zoom, prefixed, running = true, dirty = true;
/* The files are over the programs when the keys go to them, in all of their room or in
 * a window. Or else they are always at the left side. */
static bool windowed = true;
static bool framed;       /* the window has a border and is smaller, else it is like a tab */
/* The panel: at a side, on two lines below or above the programs, or nowhere. It stays where
 * it is until the user moves it. */
typedef enum { AT_RIGHT, AT_LOW, AT_LEFT, AT_TOP, NOWHERE, PANEL_PLACES } Place;
static const char *const place_name[] = {"right", "low", "left", "top", "none"};
static int panel = AT_RIGHT;
static bool zoom_panel = true; /* it is there also when a program has the whole window */
static int panel_width = 26;
static int split = 40;     /* width of the files, per cent */
static bool split_moved, panel_moved; /* which of the widths is to be saved */
static uint64_t split_save_at; /* it was changed, and is saved then; or 0 */
static Pane *previous;     /* the one that had the keys on another tab before, or NULL */
static Pane *saver;        /* dcsaver over everything, or NULL */
static Pane *film;         /* a video over everything, or NULL. It is one of the panes: see look_after_film */
static int saver_after;    /* minutes without a key, or 0 */
static uint64_t touched;   /* the last key */
static uint64_t gleam_at;  /* when a gleam began to go over the names of dc programs */
static int prefix_key = ' ', prefix_mods = MOD_CTRL;
static char prefix_name[24] = "Ctrl+Space";
static Mode mode, asked_in; /* asked_in: the one a question goes back to */
static int glance;         /* the tab chosen of all of them */
/* In M_MOVE the arrows and numbers move this program and its tab. */
static Pane *moving;       /* or NULL */
static bool move_there;    /* it is done where all are seen at a glance */
/* What the mouse has taken: a program by its name, or its tab. on: it has moved. */
static struct { Pane *p; bool tab, on; int x, y; } carry;
static int W, H;
static char message[600];
static bool message_bad;
static uint64_t notice_until; /* a key to a program does not take the message away before this */

static bool show_load = true;
static Load load = {-1, -1};
static bool visualizer = true, docker_news = true;
static int folio_top = 5;  /* so many of the coins that are owned */
static int rss_top = 3;    /* and of the articles that are not read */
static int docker_top = 3; /* so many of the busiest containers are on the panel */
static bool show_song = true, show_git = true, dimmed = true, shiny = true, ascii_only;
static int quiet_after = 10; /* seconds; 0: silence is not told */
static int notices = 8;      /* seconds that a card is seen; 0: the last line is enough */

static int theme_pick = DK_SHARED, color_bits;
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

/* What is told at the start goes away by itself. Where the files are a window it is in the
 * middle of the last line, in the place of the name, and elsewhere it is a message. */
#define WELCOME_MS 5000
#define ANSWER_MS 2 /* for a program to write all of its answer to a key */
static char welcome[80];     /* empty when it has been seen */
static uint64_t welcome_end; /* 0 until somebody sees it */

/* The setting files. */
/* What is around the programs of a tab that has many of them, and the parts of the panel. */
static const char *const borders_name[] = {"frame", "line", "bar"};
static Borders borders = AS_FRAMES;

enum { FILES_TAB, FILES_WINDOW, FILES_SIDE, FILES_PLACES };
static const char *const files_name[] = {"tab", "window", "side"};
static int files_place(void) { return !windowed ? FILES_SIDE : framed ? FILES_WINDOW : FILES_TAB; }

/* ---- layout ------------------------------------------------------------ */

typedef struct { int x, w; } Span;

/* Is there room for the files or the programs only? */
static bool alone(void) { return !windowed && (W < WIDE || zoom); }
static int left_width(void) { return iclamp(W * split / 100, 24, W - 41); }

/* Are there programs side by side? They need the width. */
static bool wide_pair(void) { return npanes && !zoom && tab_columns(&tab_list[cur_tab]); }
static int side_columns(void) /* of the panel, if there is room for it at the side, or 0 */
{
    int w = iclamp(panel_width, 20, W / 3), beside = windowed || alone() ? 0 : left_width() + 1;
    if (wide_pair()) { /* 81 for the programs and what is around them */
        w = imin(w, W - beside - 82);
        return w >= 20 ? w : 0;
    }
    return (!beside ? W >= 90 : W - beside - w - 1 >= 60) ? w : 0;
}
/* Where it is seen. If there is no room for it there, it is not seen, and does not go elsewhere. */
static Place panel_place(void)
{
    if ((zoom && !zoom_panel) || panel == NOWHERE)
        return NOWHERE;
    return (panel == AT_RIGHT || panel == AT_LEFT ? side_columns() > 0 : W >= 60 && H >= 16) ? (Place)panel : NOWHERE;
}
static bool panel_seen(void) { return panel_place() != NOWHERE; }
static int right_panel(void) { return panel_place() == AT_RIGHT ? side_columns() : 0; } /* its columns, or 0 */
static int left_panel(void) { return panel_place() == AT_LEFT ? side_columns() : 0; }
static int side_panel(void) { return imax(right_panel(), left_panel()); }
static bool top_panel(void) { return panel_place() == AT_TOP; }

/* Bars need colors: without them there are lines. */
static Borders edges(void) { return borders == AS_BARS && !scr_fine() ? AS_LINES : borders; }
/* The first column beside a panel at the left side, and the first line below one at the top. */
static int first_column(void) { return left_panel() ? left_panel() + 1 : 0; }
/* At the top a line ends it, unless many programs have their names there. */
static bool top_closed(void) { return edges() != AS_FRAMES && (!npanes || zoom || tab_panes(&tab_list[cur_tab], NULL) < 2); }
static int top_rows(void) { return top_panel() ? low_rows(edges()) + top_closed() : 0; }
static int first_row(void) { return 1 + top_rows(); }
static int rows(void) { return H - 2 - top_rows() - (panel_place() == AT_LOW ? low_rows(edges()) : 0); }
static int end_row(void) { return first_row() + rows(); }

static Span program_span(void)
{
    int l = first_column() + (windowed || alone() ? 0 : left_width() + 1), p = right_panel();
    return (Span){l, W - l - (p ? p + 1 : 0)};
}
/* The tabs. They go over a panel at the left side, but not over the title of the files. */
static Span tabs_span(void)
{
    Span s = program_span();
    return windowed || top_panel() ? (Span){0, s.x + s.w} : s;
}
static Pane *pane(void) { return npanes ? panes[cur] : NULL; }

/* All of the room of the programs. */
static Area field(void)
{
    Span s = program_span();
    return (Area){s.x, first_row(), s.w, rows()};
}

/* The window of the files, with its border if it has one. */
static Area window_area(void)
{
    if (!framed)
        return field();
    int top = top_panel() ? first_row() : 0, high = end_row() - top, w = W < 100 ? W : iclamp(W * 86 / 100, 98, 170), h = high < 24 ? high : high * 86 / 100;
    return (Area){(W - w) / 2, top + (high - h) / 2, w, h};
}
static Area inside_window(void)
{
    Area a = window_area();
    return framed ? (Area){a.x + 1, a.y + 1, a.w - 2, a.h - 2} : a;
}
/* Are all the programs seen at a glance? Also under a question that was asked there. */
static bool glancing(void)
{
    return mode == M_GLANCE || (mode == M_MOVE && move_there) || ((mode == M_CONFIRM || mode == M_PROMPT) && asked_in == M_GLANCE);
}
static bool window_open(void) { return windowed && !in_program; }
static bool files_alone(void) { return window_open() && !framed; } /* nothing of the programs is seen */

/* The list of the files, the first line of which is its title. In the window the
 * preview is beside it if there is room. */
static Area files_area(void)
{
    if (!windowed)
        return (Area){first_column(), top_panel() ? first_row() : 0, alone() ? W - first_column() : left_width(), rows() + !top_panel()};
    Area a = inside_window();
    if (a.w >= WIDE - 2)
        a.w = iclamp(a.w * split / 100, 24, a.w - 41);
    return a;
}
static int file_rows(void) { return files_area().h - 1; }
/* The preview in the window. No columns if there is no room for it. */
static Area view_area(void)
{
    Area a = inside_window(), l = files_area();
    int x = l.x + l.w + 1;
    return (Area){x, l.y, imax(a.x + a.w - x, 0), l.h};
}

/* The tab that a program is on, or -1. */
static int tab_index(const Pane *p)
{
    for (int i = 0; i < ntabs; i++)
        if (tab_half_of(&tab_list[i], p) >= 0)
            return i;
    return -1;
}

/* Are all the programs of the tab seen? If not, only the one that has the keys is. */
static bool both(void)
{
    return npanes && !zoom && tab_panes(&tab_list[cur_tab], NULL) > 1 && tab_fits(&tab_list[cur_tab], program_span().w, rows());
}

/* Where a program is, or would be if its tab were chosen. */
static Area area(const Pane *p)
{
    if (film && p == film)
        return (Area){0, 0, W, H};
    int was = cur_tab, i = tab_index(p);
    cur_tab = i < 0 ? cur_tab : i; /* the place of the panel depends on it */
    Area a = field();
    if (i >= 0 && both()) {
        int x = a.x;
        a = tab_block(&tab_list[i], p, a);
        a.y++; /* its name is above it */
        a.h--;
        if (edges() == AS_FRAMES)
            a = (Area){a.x + 1, a.y, a.w - 2, a.h - 1};
        else if (edges() == AS_LINES && a.x > x) /* some air beside the line */
            a.x++, a.w--;
    }
    cur_tab = was;
    return a;
}

/* Is the preview in the place of that program? */
static bool behind_view(const Pane *p) { return viewing && (!both() || tab_half_of(&tab_list[cur_tab], p) == 0); }

static int index_of(const Pane *p)
{
    for (int i = 0; i < npanes; i++)
        if (panes[i] == p)
            return i;
    return -1;
}

/* Is it on the screen? */
static bool shown(const Pane *p)
{
    if (!term_attached() || saver || (!in_program && alone()))
        return false;
    return (both() ? tab_index(p) == cur_tab : p == pane()) && !behind_view(p);
}

/* And does somebody look at it? The window of the files covers most of it. */
static bool seen(const Pane *p) { return shown(p) && !window_open(); }

static void fit_panes(void)
{
    if (W < MIN_W || H < MIN_H)
        return;
    for (int i = 0; i < npanes; i++) {
        Area a = area(panes[i]);
        pane_size(panes[i], a.w, a.h);
    }
    if (saver)
        pane_size(saver, W, H);
}

static void ask_git(void);

/* What the user calls a program or its tab, if it is alone there, or else its own name. */
static const char *called(const Pane *p)
{
    int i = p->label[0] ? -1 : tab_index(p);
    return p->label[0] ? p->label : i >= 0 && tab_list[i].label[0] && tab_panes(&tab_list[i], NULL) == 1 ? tab_list[i].label : p->name;
}

/* The one that a tab is named after: something has happened to it, or it had the keys. */
static const Pane *face(const Tab *t)
{
    Pane *all[TAB_PANES];
    for (int i = 0, n = tab_panes(t, all); i < n; i++)
        if (all[i]->note)
            return all[i];
    return t->last;
}
static const char *tab_name(const Tab *t) { return t->label[0] ? t->label : called(face(t)); }

/* The text of a program is being read, searched and copied with a cursor of ours. */
static struct {
    Pane *p; /* or NULL */
    TextSpot at, mark;
    bool marking;
    TextKind kind;
    bool alt;       /* it was on the other screen */
    int cols, rows;
    Needle sought;
    char text[NAME_MAX + 1];
} reading;

static void stop_reading(void)
{
    if (index_of(reading.p) >= 0) {
        reading.p->view = 0;
        reading.p->changed = true;
    }
    reading.p = NULL;
    dirty = true;
}

static void focus(bool program)
{
    static const Pane *had; /* the program that knows it has the keys */
    program = program && npanes;
    const Pane *now = program ? pane() : NULL;
    if (had != now) {
        int i = index_of(had);
        if (i >= 0 && panes[i]->vt->focus_events)
            pane_send(panes[i], "\x1b[O", 3);
        if (now && now->vt->focus_events)
            pane_send(pane(), "\x1b[I", 3);
        had = now;
    }
    if (in_program && !program) /* something may have been committed there */
        ask_git();
    in_program = program;
    if (program)
        viewing = false;
    else if (!windowed)
        zoom = false;
    if (reading.p && now != reading.p)
        stop_reading();
    fit_panes();
    dirty = true;
}

/* ---- the folder -------------------------------------------------------- */

static int notify_fd = -1;
static bool stale;
static uint64_t loaded_at;

static void notified(void *ctx)
{
    char buf[8192] __attribute__((aligned(8)));
    (void)ctx;
    for (ssize_t n; (n = read(notify_fd, buf, sizeof buf)) > 0;)
        for (ssize_t i = 0; i < n;) {
            const struct inotify_event *e = (const void *)(buf + i);
            stale |= e->mask != IN_IGNORED; /* that is the end of a watch of ours */
            i += (ssize_t)(sizeof *e + e->len);
        }
}

/* Watches the folder, and those that are opened in it. */
static void watch_dir(void)
{
    enum { MOST = 200 };
    static int had[MOST], nhad;
    int now[MOST], n = 0;
    char path[PATH_SIZE];
    if (notify_fd < 0)
        return;
    for (int i = -1; i < files.n && n < MOST; i++) {
        const Entry *e = i >= 0 ? &files.all[i] : NULL;
        char *slash;
        if (e && !e->opened && !(files.flat && strchr(e->name, '/')))
            continue;
        if (e && !path_join(path, sizeof path, files.dir, e->name))
            continue;
        if (e && !e->opened && (slash = strrchr(path, '/'))) /* the folder that it is in */
            *slash = 0;
        int w = inotify_add_watch(notify_fd, i < 0 ? files.dir : path,
                                  IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_CLOSE_WRITE | IN_ATTRIB
                                      | IN_DELETE_SELF | IN_MOVE_SELF | IN_ONLYDIR);
        for (int k = 0; k < n && w >= 0; k++)
            w = now[k] == w ? -1 : w;
        if (w >= 0)
            now[n++] = w;
    }
    for (int i = 0; i < nhad; i++) {
        bool still = false;
        for (int k = 0; k < n; k++)
            still |= now[k] == had[i];
        if (!still)
            inotify_rm_watch(notify_fd, had[i]);
    }
    memcpy(had, now, (size_t)n * sizeof *now);
    nhad = n;
}

static void redraw(void) { dirty = true; }

/* What the list of the files has in it: files.flat is set for the others than the first. */
static enum { WHOLE_FOLDER, CHANGED_FILES, FOUND_LINES } listing;
static char sought[NAME_MAX + 1]; /* the text whose lines are listed */

static void list_only(int what, const Row *rows, int n)
{
    static const Row none;
    listing = what;
    if (!files_show_only(&files, rows ? rows : &none, n))
        stale = true; /* the folder is gone */
    watch_dir();
    dirty = true;
}

static void list_changed(void)
{
    Row *rows = NULL;
    const char *name;
    int n = 0;
    for (int i = 0; git_changed(i, &name); i++)
        if (name) {
            if (n % 64 == 0)
                rows = xrealloc(rows, (size_t)(n + 64) * sizeof *rows);
            rows[n++] = (Row){(char *)(uintptr_t)name, 0};
        }
    list_only(CHANGED_FILES, rows, n);
    free(rows);
}

static void git_came(void)
{
    if (files.flat && listing == CHANGED_FILES)
        list_changed();
    dirty = true;
}

/* Puts the cursor on a file, or on the folder in the list that has it. */
static void select_near(const char *file)
{
    char name[PATH_SIZE], *slash;
    snprintf(name, sizeof name, "%s", file);
    while (*name && !files_select(&files, name) && (slash = strrchr(name, '/')))
        *slash = 0;
}

/* The whole folder again, with the cursor on the same file or on the folder that has it. */
static void list_all(void)
{
    if (!files.flat)
        return;
    Entry *e = files_current(&files);
    char *name = xstrdup(e ? e->name : "");
    search_stop();
    listing = WHOLE_FOLDER;
    files.filter[0] = 0;
    if (!files_show_only(&files, NULL, 0))
        stale = true;
    select_near(name);
    free(name);
    watch_dir();
    dirty = true;
}

static void ask_git(void)
{
    if (show_git && files.dir[0])
        git_ask(files.dir, git_came);
}

/* The folders before this one and after it, as in a browser, with the file that the
 * cursor was on. */
typedef struct { char *dir, *name; } Visit;
enum { PLACES = 50 };
static Visit behind[PLACES], ahead[PLACES];
static int nbehind, nahead;
static bool going_back; /* or forward: the places are kept as they are */

static void push_place(Visit *to, int *n, const char *dir, const char *name)
{
    if (*n == PLACES) {
        free(to[0].dir);
        free(to[0].name);
        memmove(to, to + 1, (size_t)--*n * sizeof *to);
    }
    to[(*n)++] = (Visit){xstrdup(dir), xstrdup(name)};
}

static bool go(const char *dir, const char *select)
{
    static uint64_t came;
    char old[PATH_SIZE], was[PATH_SIZE];
    const Entry *e = files_current(&files);
    snprintf(old, sizeof old, "%s", files.dir);
    snprintf(was, sizeof was, "%s", e ? e->name : "");
    if (strcmp(dir, old) == 0)
        list_all();
    if (!files_load(&files, dir)) {
        complain("%s: %s", path_base(dir), strerror(errno));
        return false;
    }
    if (!files.flat)
        search_stop();
    if (select)
        select_near(select);
    watch_dir();
    ask_git();
    loaded_at = now_ms();
    if (strcmp(old, files.dir) != 0) {
        if (came && loaded_at - came >= 10000) /* not only on the way to another */
            place_used(old);
        came = loaded_at;
        if (!going_back) {
            push_place(behind, &nbehind, old, was);
            while (nahead) {
                free(ahead[--nahead].dir);
                free(ahead[nahead].name);
            }
        }
    }
    dirty = true;
    return true;
}

static void go_back(int by)
{
    Visit *from = by < 0 ? behind : ahead, *to = by < 0 ? ahead : behind;
    int *nfrom = by < 0 ? &nbehind : &nahead, *nto = by < 0 ? &nahead : &nbehind;
    if (!*nfrom) {
        say(by < 0 ? "This is the first folder" : "This is the last folder");
        return;
    }
    Visit p = from[--*nfrom];
    char old[PATH_SIZE], was[PATH_SIZE];
    const Entry *e = files_current(&files);
    snprintf(old, sizeof old, "%s", files.dir);
    snprintf(was, sizeof was, "%s", e ? e->name : "");
    going_back = true;
    if (go(p.dir, p.name)) /* or else it is gone, and forgotten */
        push_place(to, nto, old, was);
    going_back = false;
    free(p.dir);
    free(p.name);
}

static bool parent(char *dir)
{
    char *s = strrchr(dir, '/');
    if (!s || strcmp(dir, "/") == 0)
        return false;
    s[s == dir ? 1 : 0] = 0;
    return true;
}

static bool check_settings(void);
static void open_settings(void);
static void draw_settings(void);
static void settings_key(const Event *ev);
static void settings_click(int x, int row);
static void unknown_setting(void);

static void reload(void)
{
    check_settings();
    char dir[PATH_SIZE];
    stale = false;
    loaded_at = now_ms();
    dirty = true;
    if (files_load(&files, files.dir)) {
        watch_dir();
        ask_git();
        return;
    }
    snprintf(dir, sizeof dir, "%s", files.dir);
    while (parent(dir)) /* the folder is gone: the nearest that is left */
        if (files_load(&files, dir)) {
            search_stop();
            watch_dir();
            ask_git();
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

/* The folder where new files go: the one of the file under the cursor, or that
 * folder itself if it is opened. */
static void here(char *out, size_t size)
{
    Entry *e = files_current(&files);
    snprintf(out, size, "%s", files.dir);
    if (e && (e->opened || e->parent >= 0 || files.flat) && path_join(out, size, files.dir, e->name) && !e->opened)
        parent(out);
}

/* Puts the cursor on a file by its whole path. */
static void select_path(const char *path)
{
    size_t n = strcmp(files.dir, "/") ? strlen(files.dir) : 0;
    if (strncmp(path, files.dir, n) == 0 && path[n] == '/')
        files_select(&files, path + n + 1);
}

static void fold(bool open)
{
    Entry *e = files_current(&files);
    if (e && !files_fold(&files, e, open))
        complain("%s: %s", path_base(files.dir), strerror(errno));
    watch_dir();
    dirty = true;
}

/* Right: opens a folder in its place, and then goes into it. */
static bool unfold(void)
{
    Entry *e = files_current(&files);
    if (!e || !e->dir)
        return false;
    if (!e->opened) {
        fold(true);
        e = files_current(&files);
        if (e && !e->opened)
            complain("%s cannot be read", path_base(e->name));
    } else {
        Entry *first = files_at(&files, files.cur + 1);
        if (first && first->parent == (int)(e - files.all))
            files_move(&files, 1);
    }
    return true;
}

/* Left: closes the folder, or goes to the one that the file is in. */
static bool fold_up(void)
{
    Entry *e = files_current(&files);
    if (e && e->opened) {
        fold(false);
        return true;
    }
    if (files.flat && (!e || e->parent < 0)) {
        list_all();
        return true;
    }
    if (!e || e->parent < 0)
        return false;
    char *name = xstrdup(files.all[e->parent].name);
    files_select(&files, name);
    free(name);
    return true;
}

/* ---- programs ---------------------------------------------------------- */

/* The programs in the order of the tabs. now: the one that gets the keys, or NULL. */
static void line_up(const Pane *now)
{
    npanes = 0;
    tabs_gather(tab_list, ntabs);
    for (int g = 1; g <= GROUPS; g++) {
        bool any = false;
        for (int i = 0; i < ntabs; i++)
            any |= tab_list[i].group == g;
        if (!any)
            groups[g] = (Group){0};
    }
    for (int i = 0; i < ntabs; i++)
        npanes += tab_panes(&tab_list[i], panes + npanes);
    cur = imax(index_of(now), 0);
    cur_tab = imax(tab_index(now), 0);
}

static void show_pane(int i)
{
    if (i < 0 || i >= npanes)
        return;
    Pane *p = panes[i], *old = pane();
    int t = tab_index(p);
    if (t != cur_tab)
        previous = old;
    if (p != old || viewing)
        gleam_at = now_ms();
    cur = i;
    cur_tab = t;
    tab_list[t].last = p;
    for (int k = 0; k < npanes; k++)
        panes[k]->changed |= tab_index(panes[k]) == t;
    focus(true);
}

static void show_tab(int i)
{
    if (i >= 0 && i < ntabs)
        show_pane(index_of(tab_list[i].last));
}

/* Takes a program from its tab, which goes if it was the last one there. */
static void take_from_tab(const Pane *p)
{
    int i = tab_index(p);
    if (i < 0)
        return;
    tab_take(&tab_list[i], p);
    if (tab_panes(&tab_list[i], NULL))
        return;
    memmove(&tab_list[i], &tab_list[i + 1], (size_t)(--ntabs - i) * sizeof *tab_list);
    if (glance > i || glance == ntabs)
        glance = imax(glance - 1, 0);
}

/* After a program has gone to another place. The keys go with it, but at a glance they stay
 * where they were. */
static void settle(Pane *p, Pane *now)
{
    if (glancing()) {
        line_up(now);
        if (npanes)
            tab_list[cur_tab].last = pane();
        glance = imax(tab_index(p), 0);
        fit_panes();
        dirty = true;
        return;
    }
    line_up(now);
    zoom = false;
    show_pane(index_of(p));
}

/* Moves a program below another one or to its right side. There must be room. */
static void put_next_to(Pane *p, Pane *old, bool side)
{
    int i = tab_index(p);
    Pane *now = pane();
    if (!p->label[0] && i >= 0 && tab_panes(&tab_list[i], NULL) == 1) /* it had the name of its tab */
        snprintf(p->label, sizeof p->label, "%s", tab_list[i].label);
    take_from_tab(p);
    tab_divide(&tab_list[tab_index(old)], old, p, side);
    settle(p, glancing() ? now : old);
}

/* Tab 0. The keys are for the files, whose preview it is. */
static void show_view(void)
{
    focus(false);
    if (windowed)
        return; /* it is beside them */
    if (alone())
        complain("The window is too narrow for the preview");
    else
        viewing = npanes > 0; /* without programs it is there anyway */
}

/* A program that runs and was started without a file, or -1. The one on this tab comes first. */
static int running_plain(const char *name)
{
    int found_one = -1;
    for (int i = 0; i < npanes; i++)
        if (panes[i]->plain && panes[i]->pid && strcmp(panes[i]->name, name) == 0 && strcmp(name, "shell") != 0
            && (found_one < 0 || (tab_index(panes[found_one]) != cur_tab && tab_index(panes[i]) == cur_tab)))
            found_one = i;
    return found_one;
}

static bool many_tabs; /* they are put together in a moment */

/* A new tab. args: see pane_open. */
static bool start_pane(const char *name, const char *command, const char *file, char *const *args, const char *dir)
{
    if (npanes == MAX_PANES || (ntabs >= MAX_TABS && !many_tabs)) {
        complain("%d %s are open already. Close one first", npanes == MAX_PANES ? npanes : ntabs, npanes == MAX_PANES ? "programs" : "tabs");
        return false;
    }
    Area a = area(pane());
    Pane *p = pane_open(name, command, file, args, dir, a.w, a.h);
    if (!p) {
        complain("%s could not be started: %s", name, strerror(errno));
        return false;
    }
    p->plain = !file && !args;
    p->once = args != NULL;
    int group = ntabs ? tab_list[cur_tab].group : 0; /* it comes to the group that is in use */
    tab_begin(&tab_list[ntabs++], p);
    tab_list[ntabs - 1].group = group;
    line_up(pane());
    message[0] = 0;
    place_used(dir);
    show_pane(index_of(p));
    return true;
}

/* Starts a program, or shows it if it runs already. False if there is none. */
static bool run_in(const char *name, const char *command, const char *file, const char *dir)
{
    if (!file && running_plain(name) >= 0) {
        show_pane(running_plain(name));
        return true;
    }
    return start_pane(name, command, file, NULL, dir);
}

/* A command with its arguments, under a name that may be of any length. */
static bool run_once(const char *name, const char *command, char *const *args, const char *dir)
{
    static char *const none[] = {NULL};
    char t[sizeof panes[0]->name];
    size_t n = 0;
    for (; name[n] && n < sizeof t - 1; n++)
        t[n] = (unsigned char)name[n] < ' ' || name[n] == 0x7f ? ' ' : name[n];
    while (name[n] && n && ((unsigned char)name[n] & 0xc0) == 0x80) /* not a part of a letter */
        n--;
    t[n] = 0;
    return start_pane(t, command, NULL, args ? args : none, dir);
}

static void run(const char *name, const char *command, const char *file) { run_in(name, command, file, files.dir); }

/* Where one more program would come on a tab: beside or below old. */
static bool has_room(int tab, Pane **old, bool *side)
{
    Pane *all[TAB_PANES];
    const Tab *t = &tab_list[tab];
    int n = tab_panes(t, all);
    bool wide = program_span().w >= 100;
    for (int k = 0; k < 2 * (n + 1); k++) { /* first next to the one that had the keys */
        *old = k < 2 ? t->last : all[k / 2 - 1];
        *side = wide == !(k % 2);
        if (tab_can_divide(t, *old, *side) && (*side ? program_span().w >= COLUMNS_MIN : rows() >= ROWS_MIN))
            return true;
    }
    return false;
}

/* Tells why if there is no room. */
static bool room_on(int tab, Pane **old, bool *side)
{
    if (has_room(tab, old, side))
        return true;
    int n = tab_panes(&tab_list[tab], NULL);
    complain(n == TAB_PANES ? "There are %d programs on %s already" : "The window has no room for more than %d programs on %s", n, tab_name(&tab_list[tab]));
    return false;
}

/* A new one on this tab, also when the same program runs elsewhere. */
static void run_here(const char *name, const char *command, const char *file)
{
    Pane *old = NULL;
    bool side = false;
    if (npanes && !room_on(cur_tab, &old, &side))
        return;
    many_tabs = old != NULL;
    bool well = start_pane(name, command, file, NULL, files.dir);
    many_tabs = false;
    if (well && old)
        put_next_to(pane(), old, side);
}

static void drop_pane(int i);
static Pane *replaced; /* a new program comes in the place of this one, or NULL */

/* A new one in the place of another, which is closed. The rest of the tab stays as it is. */
static void run_in_place(const char *name, const char *command, const char *file)
{
    Pane *old = replaced, *before = previous;
    bool zoomed = zoom;
    if (index_of(old) < 0) { /* it has ended meanwhile */
        run(name, command, file);
        return;
    }
    many_tabs = true;
    bool well = start_pane(name, command, file, NULL, files.dir);
    many_tabs = false;
    if (!well)
        return;
    Pane *p = pane();
    Tab *t = &tab_list[tab_index(old)], *own = &tab_list[tab_index(p)];
    for (int i = 0; i < TAB_PANES; i++)
        if (t->cell[i / 2][i % 2] == old)
            t->cell[i / 2][i % 2] = p;
    t->last = p;
    own->cell[0][0] = own->last = old;
    line_up(p);
    drop_pane(index_of(old));
    previous = index_of(before) >= 0 && before != p ? before : NULL;
    zoom = zoomed;
    show_pane(index_of(p));
}

typedef enum { NEW_TAB, THIS_TAB, IN_PLACE } Where; /* a program is started */
static void (*const runs[])(const char *name, const char *command, const char *file) = {run, run_here, run_in_place};

static void ask_root(const App *a, Where to);

static void run_app_at(const App *a, const char *file, Where to)
{
    if (!file && app_needs_root(a) && (to != NEW_TAB || running_plain(a->name) < 0))
        ask_root(a, to);
    else if (a->path[0])
        runs[to](a->name, a->command, file);
    else
        complain("%s is not installed", a->name);
}
static void run_app(const App *a, const char *file) { run_app_at(a, file, NEW_TAB); }

/* The editor when there is no dcedit, or NULL. */
static const char *other_editor(void)
{
    static const char *const fallback[] = {"nano", "vim", "vi", "less"};
    char where[PATH_SIZE];
    const char *e = getenv("VISUAL");
    if (!e || !*e)
        e = getenv("EDITOR");
    for (int i = 0; (!e || !*e) && i < LEN(fallback); i++)
        if (in_path(fallback[i], where, sizeof where))
            e = fallback[i];
    return e && *e && strlen(e) < 500 ? e : NULL;
}

/* The command of an editor that begins at a line, if it is one that can. */
static const char *at_line(const char *command, int line)
{
    static const char *const can[] = {"dcedit", "nano", "vim", "nvim", "vi", "less", "emacs", "micro", "ne", "joe"};
    static char t[600];
    char word[100];
    snprintf(word, sizeof word, "%.*s", (int)strcspn(command, " "), command);
    for (int i = 0; line > 0 && i < LEN(can); i++)
        if (strcmp(path_base(word), can[i]) == 0 && fmt(t, sizeof t, "%s +%d", command, line))
            return t;
    return command;
}

static void edit(const char *path, int line)
{
    App *a = app_named("dcedit");
    if (a && a->path[0])
        run(a->name, at_line(a->command, line), path);
    else if (other_editor())
        run("editor", at_line(other_editor(), line), path);
    else
        complain("There is no text editor. Install dcedit or set $EDITOR");
}

static void ask_run(const char *path);
static void leave_cards_of(const Pane *p);

/* Runs a file in a tab of its own, in the folder where it is. */
static bool run_program(const char *path)
{
    char dir[PATH_SIZE], name[sizeof panes[0]->name];
    snprintf(dir, sizeof dir, "%s", path);
    parent(dir);
    /* With ./ it is not taken for a program of dcos that has the same name. */
    size_t n = (size_t)imin(snprintf(name, sizeof name, "./%s", path_base(path)), (int)sizeof name - 1);
    const char *whole = path_base(path) + n - 2;
    while (n > 2 && ((unsigned char)*whole & 0xc0) == 0x80) { /* not a part of a letter */
        name[--n] = 0;
        whole--;
    }
    for (int i = 0; i < npanes; i++)
        if (panes[i]->told && panes[i]->file && strcmp(panes[i]->file, path) == 0 && strcmp(panes[i]->name, name) == 0)
            drop_pane(i--); /* the last time it was run */
    return run_in(name, "exec", path, dir);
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
    } else if (can_run(path)) {
        if (run_always(path))
            run_program(path);
        else
            ask_run(path);
    } else if (access(path, R_OK) != 0) {
        complain("%s: %s", name, strerror(errno));
    } else {
        App *a = app_for(path);
        if (a)
            run_app(a, path);
        else if (is_text(path))
            edit(path, 0);
        else
            complain("No program opens %s. Press o to choose one", name);
    }
}

static void open_current(void)
{
    char path[PATH_SIZE];
    const Entry *e = files_current(&files);
    if (e && e->gone)
        complain("%s has been removed", path_base(e->name));
    else if (e && e->line && current_path(path, sizeof path))
        edit(path, e->line);
    else if (current_path(path, sizeof path))
        open_path(path);
    else if (files.nv)
        complain("The path is too long");
}

static void list_picks(void);
static bool names_dropped(const Pane *p);
static void tell_waiters(const Pane *p, bool closed);
static void happened(const char *what, const Pane *p, const char *f, ...) __attribute__((format(printf, 3, 4)));

static void drop_pane(int i)
{
    tell_waiters(panes[i], true);
    happened("closed", panes[i], "%s", "");
    leave_cards_of(panes[i]);
    Pane *p = panes[i], *now = pane();
    bool files_next = names_dropped(p);
    int t = tab_index(p);
    bool alone_there = tab_panes(&tab_list[t], NULL) == 1;
    take_from_tab(p);
    if (p == now) /* the one next to it, or else the tab before */
        now = !ntabs ? NULL : tab_list[alone_there ? imax(t - 1, 0) : t].last;
    if (previous == p)
        previous = NULL;
    if (carry.p == p) {
        carry.p = NULL;
        carry.on = false;
    }
    line_up(now);
    pane_close(p);
    prefixed = false;
    focus(in_program && npanes);
    if (npanes)
        now->changed = true;
    dirty = true;
    stale = true; /* it may have changed something, and not every disk tells */
    if (mode == M_MOVE) /* one of those that Esc would put back is not there */
        mode = move_there ? M_GLANCE : M_MAIN;
    if (!npanes) {
        viewing = false;
        mode = mode == M_GLANCE ? M_MAIN : mode;
        asked_in = M_MAIN;
    }
    if (mode == M_PALETTE) /* the tabs have other numbers now */
        list_picks();
    if (files_next && mode == M_MAIN)
        focus(false); /* where it was started from */
}

static void names_edited(bool well);

/* ---- cards -------------------------------------------------------------- */

/* What should not be missed is also on a card over the programs, the newest one on top.
 * A bad one waits for a key after its time, as nobody may be looking. */
typedef struct {
    Pane *p; /* a click goes to it, or NULL */
    int role;
    const char *title, *icon;
    time_t at;
    uint64_t born;
    int times; /* the same has been told */
    char text[600];
    int x, y, w, h; /* where it was drawn; w is 0 if there was no room */
} Card;
enum { CARDS = 4, CARD_LINES = 4, BLINK = 250 };
static Card cards[CARDS];
static int ncards;
static uint64_t cards_at; /* when they change by themselves */

static void drop_card(int i)
{
    memmove(cards + i, cards + i + 1, (size_t)(--ncards - i) * sizeof *cards);
    dirty = true;
}

static void add_card(Pane *p, int role, const char *title, const char *icon, const char *text)
{
    if (!notices)
        return;
    int times = 1;
    for (int i = ncards - 1; i >= 0; i--) {
        bool again = cards[i].role == role && strcmp(cards[i].text, text) == 0;
        if (again)
            times += cards[i].times;
        if (again || (p && cards[i].p == p)) /* the new one tells more */
            drop_card(i);
    }
    if (ncards == CARDS)
        ncards--;
    memmove(cards + 1, cards, (size_t)ncards++ * sizeof *cards);
    cards[0] = (Card){.p = p, .role = role, .title = title, .icon = icon, .at = time(NULL), .born = now_ms(), .times = times};
    snprintf(cards[0].text, sizeof cards[0].text, "%s", text);
    cards_at = 0;
    dirty = true;
}

static bool is_question(const Card *c) { return strcmp(c->title, "Question") == 0; }

/* Its tab was looked at. */
static void drop_cards_of(const Pane *p)
{
    for (int i = ncards - 1; i >= 0; i--)
        if (cards[i].p == p)
            drop_card(i);
}

/* The tab is closed, but what was told is still news. */
static void leave_cards_of(const Pane *p)
{
    for (int i = 0; i < ncards; i++)
        if (cards[i].p == p)
            cards[i].p = NULL;
}

/* Takes away those whose time is over. Milliseconds to the next change, or -1. */
static int cards_wait(uint64_t t, bool key)
{
    int wait = -1;
    for (int i = ncards - 1; i >= 0; i--) {
        uint64_t age = t - cards[i].born, life = (uint64_t)notices * 1000;
        if (age >= life && (key || cards[i].role != DK_BAD)) {
            drop_card(i);
            continue;
        }
        int next = age < 3 * BLINK ? (int)(BLINK - age % BLINK) : age < life ? (int)(life - age) : -1;
        if (next >= 0 && (wait < 0 || next < wait))
            wait = next;
    }
    return wait;
}

/* What has happened while nobody looked, for the one who comes back. */
static struct { time_t at; char text[160]; } news[50];
static int nnews, older_news;

static void tell(Pane *p, Note note, const char *f, ...) __attribute__((format(printf, 3, 4)));
static void tell(Pane *p, Note note, const char *f, ...)
{
    char t[160];
    va_list ap;
    va_start(ap, f);
    vsnprintf(t, sizeof t, f, ap);
    va_end(ap);
    if (p)
        p->note = note;
    dirty = true;
    if (term_attached() && !saver) {
        if (p && !(message[0] && message_bad)) /* a job tells for itself */
            say("%s", t);
        if (p && note == NOTE_BELL)
            add_card(p, DK_WARN, "Bell", I_BELL, t);
        else if (p && note == NOTE_READY && p->job_status <= 0)
            add_card(p, DK_GOOD, "Ready", I_GOOD, t);
        else if (p && (note == NOTE_READY || (note == NOTE_ENDED && p->status)))
            add_card(p, DK_BAD, "Failed", I_BAD, t);
        return;
    }
    if (nnews == LEN(news)) {
        memmove(news, news + 1, (size_t)--nnews * sizeof *news);
        older_news++;
    }
    news[nnews].at = time(NULL);
    snprintf(news[nnews++].text, sizeof news->text, "%s", t);
}

/* What the user should see also when keys are just being pressed, or later if nobody is
 * here. */
static void notice(bool bad_one, const char *f, ...) __attribute__((format(printf, 2, 3)));
static void notice(bool bad_one, const char *f, ...)
{
    char t[sizeof message];
    va_list ap;
    va_start(ap, f);
    vsnprintf(t, sizeof t, f, ap);
    va_end(ap);
    for (char *s = t; *s; s++)
        if ((unsigned char)*s < ' ' || *s == 0x7f)
            *s = ' ';
    if (!term_attached() || saver) {
        tell(NULL, NOTE_NONE, "%s", t);
        return;
    }
    if (bad_one)
        complain("%s", t);
    else
        say("%s", t);
    add_card(NULL, bad_one ? DK_BAD : DK_GOOD, bad_one ? "Warning" : "Message", bad_one ? I_WARN : I_INFO, t);
    notice_until = now_ms() + 4000;
}

static void time_text(char out[32], uint64_t ms)
{
    int sec = (int)(ms / 1000);
    if (sec < 60)
        snprintf(out, 32, "%d s", sec);
    else if (sec < 3600)
        snprintf(out, 32, "%d min %d s", sec / 60, sec % 60);
    else
        snprintf(out, 32, "%d h %d min", sec / 3600, sec / 60 % 60);
}

static bool update_asked;     /* it is to be taken into use now */
static int update_asker = -1; /* a dcos --do that waits for the answer, or -1 */

/* An update puts a new file in the place of the one that this dcos was started from, but the
 * session goes on with the old one. */
#define INSTALLED_MS 3000
static char own_path[PATH_SIZE];
static struct stat own_stat, other_stat; /* what runs, and what was asked last */
static char installed[24];               /* the version in its place, if it is another one */
static uint64_t installed_at;            /* when to look the next time */
static bool installed_told;

static bool same_file(const struct stat *a, const struct stat *b)
{
    return a->st_dev == b->st_dev && a->st_ino == b->st_ino && a->st_size == b->st_size
           && a->st_ctim.tv_sec == b->st_ctim.tv_sec && a->st_ctim.tv_nsec == b->st_ctim.tv_nsec;
}

static void know_own_file(void)
{
    ssize_t n = readlink("/proc/self/exe", own_path, sizeof own_path - 1);
    own_path[n > 0 ? n : 0] = 0;
    if (n <= 0 || stat("/proc/self/exe", &own_stat) != 0)
        own_path[0] = 0;
}

static void look_after_update(uint64_t t)
{
    struct stat st;
    if (!own_path[0] || !term_attached())
        return;
    if (t >= installed_at) {
        installed_at = t + INSTALLED_MS;
        time_t age = 0;
        if (stat(own_path, &st) == 0)
            age = time(NULL) - st.st_ctim.tv_sec;
        else
            st = other_stat; /* it is just being changed, or it was removed */
        char was[sizeof installed];
        snprintf(was, sizeof was, "%s", installed);
        if (st.st_dev == own_stat.st_dev && st.st_ino == own_stat.st_ino) {
            installed[0] = 0;
        } else if (!same_file(&st, &other_stat) && (age < 0 || age >= 2)) { /* it is not being written */
            other_stat = st;
            version_ask(own_path, installed, sizeof installed);
            if (strcmp(installed, VERSION) == 0)
                installed[0] = 0;
        }
        if (strcmp(was, installed) != 0) {
            installed_told = false;
            dirty = true;
        }
    }
    if (installed[0] && !installed_told && mode == M_MAIN && !saver) {
        char text[160];
        snprintf(text, sizeof text, "dcos %s is installed, and this is " VERSION ". %s U takes it into use, and the programs go on",
                 installed, prefix_name);
        add_card(NULL, DK_GOOD, "New version", I_INFO, text);
        installed_told = true;
    }
}

/* When to tell that a program which has written for a while is silent, or 0. A
 * shell that waits for a command is not, and neither is a full-screen program. */
static uint64_t quiet_at(const Pane *p)
{
    uint64_t ms = (uint64_t)quiet_after * 1000;
    if (!ms || !p->writing_since || p->told || p->vt->on_alt || p->wrote - p->writing_since < ms / 2
        || (strcmp(p->name, "shell") == 0 && !p->job))
        return 0;
    return p->wrote + ms;
}

/* When cd has been used in the shell that has the keys, the files go there too. */
static void follow_cd(Pane *p)
{
    char dir[PATH_SIZE], from[PATH_SIZE];
    struct stat a, b;
    if (strcmp(p->name, "shell") != 0 || !p->pid)
        return;
    pane_dir(p, dir, sizeof dir);
    bool moved = p->was_in && strcmp(p->was_in, dir) != 0;
    if (moved || !p->was_in) {
        free(p->was_in);
        p->was_in = xstrdup(dir);
    }
    if (!moved || !follow_shell || p != pane() || viewing || (!in_program && mode != M_MAIN) || files_marked(&files)
        || stat(dir, &a) != 0 || (stat(files.dir, &b) == 0 && a.st_dev == b.st_dev && a.st_ino == b.st_ino))
        return;
    snprintf(from, sizeof from, "%s", files.dir);
    char *name = xstrdup(path_base(from));
    go(dir, parent(from) && strcmp(from, dir) == 0 ? name : NULL); /* after cd .. on the one it came from */
    free(name);
}

static bool naming_in(const Pane *p);

static bool load_own(void);
static bool know_apps(void);

static const char *apps_path(void)
{
    static char path[PATH_SIZE];
    if (!path[0])
        apps_file(path, sizeof path);
    return path;
}

static void look_after_panes(void)
{
    char took[32];
    for (int i = 0; i < npanes; i++) {
        Pane *p = panes[i];
        bool looked = seen(p);
        if (p->later && p->home) { /* it has shown its prompt */
            pane_send(p, p->later, strlen(p->later));
            free(p->later);
            p->later = NULL;
        }
        pane_flush(p);
        if (p->file && strcmp(p->file, own_config) == 0 && check_settings())
            unknown_setting();
        if (p->file && strcmp(p->file, own_file) == 0)
            load_own();
        if (p->file && mode == M_MAIN && strcmp(p->file, apps_path()) == 0)
            know_apps();
        if (looked) {
            p->note = NOTE_NONE;
            drop_cards_of(p);
            if (p->wrote + 1000 < now_ms())
                p->writing_since = 0; /* its silence has been seen */
        }
        if (p->vt->bell) {
            p->vt->bell = false;
            term_write("\a", 1);
            if (!looked && p->note != NOTE_BELL)
                tell(p, NOTE_BELL, "%s rang the bell", called(p));
        }
        bool look = p->look_at && now_ms() >= p->look_at;
        bool keys = p->job && p->takes_keys, ended = pane_job_ended(p);
        if (look && !p->job) {
            stale |= p->entered && strcmp(p->name, "shell") == 0;
            follow_cd(p);
        }
        if (look)
            p->entered = false;
        dirty |= keys != (p->job && p->takes_keys);
        if (ended) {
            stale = dirty = true;
            char code[16] = "-"; /* not every shell tells it */
            if (p->job_status >= 0)
                snprintf(code, sizeof code, "%d", p->job_status);
            happened("done", p, "%s\t%d\t%s", code, (int)(p->job_took / 1000), p->job_name);
            time_text(took, p->job_took);
            if (p->job_status == 128 + SIGINT || p->job_status == 128 + SIGTSTP)
                p->job_took = 0; /* the user stopped it */
            else if (p->job_took < 1000 || (looked && keys))
                p->job_took = 0;
            else if (!looked && p->job_status > 0)
                tell(p, NOTE_READY, "%s failed in %s with code %d, after %s", p->job_name, called(p), p->job_status, took);
            else if (!looked)
                tell(p, NOTE_READY, "%s is ready in %s, after %s", p->job_name, called(p), took);
        }
        if (!looked && quiet_at(p) && now_ms() >= quiet_at(p)) {
            p->writing_since = 0;
            tell(p, NOTE_QUIET, "%s is quiet", p->job ? p->job_name : called(p));
        }
        if (p->told || !pane_ended(p))
            continue;
        happened("ended", p, "%d", WIFSIGNALED(p->status) ? 128 + WTERMSIG(p->status) : WEXITSTATUS(p->status));
        bool well = WIFEXITED(p->status) && WEXITSTATUS(p->status) == 0;
        char how[100];
        if (WIFSIGNALED(p->status))
            snprintf(how, sizeof how, "%s was ended by signal %d", called(p), WTERMSIG(p->status));
        else
            snprintf(how, sizeof how, "%s ended with code %d", called(p), WEXITSTATUS(p->status));
        if (naming_in(p)) {
            names_edited(well);
            drop_pane(i--);
            focus(false);
            continue;
        }
        if (!looked)
            tell(p, NOTE_ENDED, "%s", how);
        if (strcmp(p->name, "shell") == 0 || (well && p->vt->had_alt)) {
            drop_pane(i--);
            continue;
        }
        /* What it wrote may be worth reading. */
        char line[160];
        int n = snprintf(line, sizeof line, "\x1b[0m\r\n[%s. Press Enter.]", how);
        vt_write(p->vt, line, (size_t)n);
        p->vt->show_cursor = false;
        p->vt->mouse = VM_NONE;
        p->told = true;
        p->changed = true;
    }
    panes_reap();
    git_reap();
    child_reap();
    sound_reap();
}

/* Milliseconds until a program has to be looked at, or -1. */
static int panes_wait(uint64_t t)
{
    uint64_t at = 0;
    for (int i = 0; i < npanes; i++) {
        uint64_t a = panes[i]->fd >= 0 ? panes[i]->look_at : 0, b = seen(panes[i]) ? 0 : quiet_at(panes[i]);
        if (a && (!at || a < at))
            at = a;
        if (b && (!at || b < at))
            at = b;
    }
    return !at ? -1 : at <= t ? 0 : (int)(at - t);
}

/* Is a command running that a tab should tell about? */
static bool working(const Pane *p) { return p->job && !p->told && !p->takes_keys && !p->vt->on_alt; }

/* The sign of a running command turns 8 times a second, and once a second when
 * nothing has happened for a while. Milliseconds to the next time, or -1. */
static int turn_wait(uint64_t t)
{
    int least = -1;
    if (!term_attached() || saver || (alone() && !in_program && !glancing()))
        return -1;
    for (int i = 0; i < npanes; i++) {
        const Pane *p = panes[i];
        if (!working(p))
            continue;
        uint64_t age = t - p->job_since;
        int ms = age < 1000 ? (int)(1000 - age) : age < 60000 || t - p->wrote < 10000 ? 125 : (int)(1000 - age % 1000);
        least = least < 0 ? ms : imin(least, ms);
    }
    return least;
}

/* The names of the dc programs are in the colors of the theme, and a gleam goes over
 * them when a program is chosen and then every 10 seconds. It rests when nobody has
 * touched anything for a minute. */
enum { GLEAM = 900, GLEAM_STEP = 60, GLEAM_EVERY = 10000 };

static bool dc_named(const char *name)
{
    const App *a = app_named(name);
    return a && a->ours;
}

/* A dc program of its own, or one that is used in a shell. */
static bool dc_job(const Pane *p) { return p->job && p->takes_keys && !p->told && dc_named(p->job_name); }
static bool shines(const Pane *p) { return !p->note && !p->told && (dc_named(p->name) || dc_job(p)); }

/* Milliseconds until the gleam moves, or -1. */
static int gleam_wait(uint64_t t)
{
    bool any = false;
    if (!shiny || color_bits < 8 || !term_attached() || saver || t - touched > 60000
        || (alone() && !in_program && !glancing()))
        return -1;
    for (int i = 0; i < npanes; i++)
        any |= shines(panes[i]);
    if (!any)
        return -1;
    if (t >= gleam_at + GLEAM_EVERY)
        gleam_at = t;
    return t < gleam_at + GLEAM + GLEAM_STEP ? GLEAM_STEP : (int)(gleam_at + GLEAM_EVERY - t);
}

/* Where it is on a name of w columns, or -1. */
static double gleam_place(int w)
{
    uint64_t age = now_ms() - gleam_at;
    return shiny && age < GLEAM ? (double)age / GLEAM * (w + 3) : -1;
}

/* ---- the screensaver --------------------------------------------------- */

static void open_news(void)
{
    if (nnews && (mode == M_MAIN || mode == M_BOOT))
        mode = M_NEWS;
}

static void close_saver(void)
{
    if (!saver)
        return;
    pane_close(saver);
    saver = NULL;
    touched = now_ms();
    scr_redraw();
    dirty = true;
}

static bool start_saver(void)
{
    App *a = app_named("dcsaver");
    touched = now_ms();
    if (!a || !a->path[0]) {
        complain("dcsaver is not installed");
        return false;
    }
    if (!saver && !(saver = pane_open("dcsaver", a->command, NULL, NULL, "/", W, H)))
        complain("dcsaver could not be started: %s", strerror(errno));
    dirty = true;
    return saver != NULL;
}

static void look_after_saver(void)
{
    if (!saver) {
        if (saver_after && term_attached() && W && now_ms() - touched >= (uint64_t)saver_after * 60000 && !start_saver())
            saver_after = 0; /* it is told once */
        return;
    }
    pane_flush(saver);
    saver->look_at = 0;
    saver->vt->bell = false;
    dirty |= saver->changed;
    if (pane_ended(saver)) {
        int code = WIFEXITED(saver->status) ? WEXITSTATUS(saver->status) : -1;
        close_saver();
        if (code) {
            complain("dcsaver failed");
            saver_after = 0;
        }
        open_news();
    }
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
    tell(NULL, NOTE_NONE, "%s", message);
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
        if (!(m ? e->marked && !files_marked_above(&files, e) : i == files.cur) || !path_join(path, sizeof path, files.dir, e->name))
            continue;
        if (!*n || strcmp(out[*n - 1], path) != 0) /* a file may be there for many of its lines */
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
    place_used(files.dir);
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
    char to[PATH_SIZE];
    here(to, sizeof to);
    if (cut) {
        char from[PATH_SIZE];
        snprintf(from, sizeof from, "%s", clip[0]);
        if (parent(from) && strcmp(from, to) == 0) {
            say("They are in this folder already");
            return;
        }
        start(J_MOVE, to, clip, nclip);
        free(clip);
        clip = NULL;
        nclip = 0;
    } else { /* a copy can be pasted many times */
        char **again = xcalloc((size_t)nclip, sizeof *again);
        for (int i = 0; i < nclip; i++)
            again[i] = xstrdup(clip[i]);
        start(J_COPY, to, again, nclip);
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

/* Columns before a name: lines of the folders above it, and the sign of a folder. */
static int indent(const Entry *e, int w) { return imin(2 * e->depth + 2, imax(w / 2, 2)); }

/* The time of a file: with the hour, or in a narrow list how long ago it was, if the
 * names leave room for it. */
static enum { NO_TIME, AGE, DATE } times;
static int time_width(void) { return times == DATE ? 13 : times == AGE ? 7 : 0; }
static int name_width(int w) { return w - 3 - 7 - time_width(); }

static void fit_times(int w)
{
    times = files.flat && listing == FOUND_LINES ? NO_TIME : w >= 48 ? DATE : w >= 32 ? AGE : NO_TIME;
    int room = name_width(w) - (icons_on() ? 2 : 0) - 1;
    for (int i = 0; i < files.nv && times == AGE; i++) {
        const Entry *e = files_at(&files, i);
        if (2 * e->depth + 2 + scr_width(files_label(&files, e)) > room)
            times = NO_TIME;
    }
}

/* At most 6 columns. */
static void age_text(char out[24], time_t t, time_t now)
{
    struct tm tm;
    int64_t s = (int64_t)now - t;
    if (s < 60)
        snprintf(out, 24, s < -60 ? "future" : "now");
    else if (s < 3600)
        snprintf(out, 24, "%d min", (int)(s / 60));
    else if (s < 86400)
        snprintf(out, 24, "%d h", (int)(s / 3600));
    else if (s < 7 * 86400)
        snprintf(out, 24, "%d d", (int)(s / 86400));
    else
        strftime(out, 24, s < 300 * 86400 ? "%e %b" : "%Y", localtime_r(&t, &tm));
}

/* "main +1 -2", or with icons a sign for a branch and arrows. */
static const char *branch_text(void)
{
    static char t[300];
    const char *s = git_branch();
    size_t n = 0;
    if (!icons_on() || !*s)
        return s;
    n = (size_t)snprintf(t, sizeof t, I_BRANCH " ");
    for (; *s && n + 4 < sizeof t; s++) {
        bool sign = s[0] == ' ' && (s[1] == '+' || s[1] == '-') && s[2] >= '0' && s[2] <= '9';
        n += (size_t)snprintf(t + n, sizeof t - n, "%.1s", s);
        if (sign)
            n += (size_t)snprintf(t + n, sizeof t - n, "%s", *++s == '+' ? "\u2191" : "\u2193");
    }
    return t;
}

static const char *git_sign(char mark)
{
    static char t[2];
    t[0] = mark;
    return icon_or(mark == 'M' ? I_EDIT : mark == 'A' ? I_PLUS : mark == 'U' ? I_WARN : I_UNKNOWN, t);
}

static void draw_files(void)
{
    Area s = files_area();
    int high = s.h - 1;
    bool on = !in_program;
    char path[PATH_SIZE], size[16], when[24];
    scr_fill(s.x, s.y, s.w, 1, scr_style(DK_TEXT, DK_PANEL, 0));
    path_short(path, sizeof path, files.dir);
    Style title = scr_style(on ? DK_ACCENT : DK_DIM, DK_PANEL, on ? VA_BOLD : 0);
    const char *branch = branch_text();
    char only[NAME_MAX + 3];
    if (files.flat) { /* the first thing to know is that the rest is not there */
        snprintf(only, sizeof only, listing == CHANGED_FILES ? "changed" : "\"%s\"", sought);
        branch = only;
    }
    int bw = imin(scr_width(branch), s.w / 3);
    if (bw)
        scr_text(s.x + s.w - bw - 1, s.y, bw, scr_style(files.flat ? DK_WARN : on ? DK_ACCENT2 : DK_DIM, DK_PANEL, files.flat ? VA_BOLD : 0), branch);
    int room = s.w - (bw ? bw + 1 : 0), used = 0;
    if (icons_on()) {
        int hue = DK_ACCENT;
        const char *icon = strcmp(path, "~") == 0 ? I_HOME : icon_for(&(Entry){.name = files.dir, .dir = true, .opened = true}, &hue);
        used = scr_text(s.x + 1, s.y, 1, scr_style(on ? hue : DK_DIM, DK_PANEL, 0), icon) + 1;
    }
    used += scr_tail(s.x + 1 + used, s.y, room - 2 - used, title, path);
    if (files.filter[0]) {
        char f[140];
        snprintf(f, sizeof f, "%s%s", icon_or(I_FILTER " ", "/"), files.filter);
        scr_text(s.x + 2 + used, s.y, room - used - 3, scr_style(DK_WARN, DK_PANEL, 0), f);
    }

    files_scroll(&files, high);
    if (!files.nv)
        scr_text(s.x + 2, s.y + 2, s.w - 3, scr_style(DK_DIM, DK_BG, 0),
                 files.filter[0] ? "Nothing matches" : files.flat && listing == CHANGED_FILES ? "Nothing has changed since the last commit"
                 : files.flat ? search_running() ? "Searching" : "It is not in these files" : files.n ? "Only hidden files. Press ." : "An empty folder");
    fit_times(s.w);
    int name_w = name_width(s.w);
    time_t t = time(NULL);
    for (int i = 0; i < high && files.top + i < files.nv; i++) {
        int row = files.top + i, y = s.y + 1 + i;
        Entry *e = files_at(&files, row);
        int bg = DK_BG, fg = entry_color(e);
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
            scr_text(s.x, y, 1, m, icon_or(I_CHECK, "*"));
        }
        int in = indent(e, name_w), x = s.x + 1 + in, w = name_w - in;
        for (int d = 0; d + 2 <= in; d += 2)
            if (d / 2 < e->depth)
                scr_text(s.x + 1 + d, y, 1, row == files.cur ? side : scr_style(DK_LINE, bg, 0), ascii_only ? "|" : "\u2502");
        if (e->dir)
            scr_text(x - 2, y, 1, side, ascii_only ? e->opened ? "-" : "+" : e->opened ? "\u25be" : "\u25b8");
        if (icons_on() && w > 6) {
            int role;
            const char *icon = icon_for(e, &role);
            scr_text(x, y, 1, row == files.cur && on ? side : scr_style(role, row == files.cur ? DK_PANEL : bg, 0), icon);
            x += 2;
            w -= 2;
        }
        const char *label = files_label(&files, e), *own = path_base(label);
        int k = 0;
        if (own > label && scr_width(label) > w) { /* the end tells the most */
            k = scr_tail(x, y, w, name, label);
        } else if (own > label) {
            char folder[PATH_SIZE];
            snprintf(folder, sizeof folder, "%.*s", (int)(own - label), label);
            k = scr_text(x, y, w, row == files.cur ? name : side, folder);
            k += scr_text(x + k, y, w - k, name, own);
        } else {
            k = scr_text(x, y, w, name, label);
        }
        if (own == label && scr_width(label) > w)
            scr_text(x + w - 1, y, 1, side, "~");
        else if (k < w && (e->dir || e->link))
            scr_text(x + k, y, 1, side, e->dir ? "/" : icon_or(I_LINK, "@"));
        bool staged;
        char mark = git_mark(e->name, &staged);
        if (mark)
            scr_text(s.x + 1 + name_w, y, 1, row == files.cur && on ? side
                     : scr_style(mark == 'U' ? DK_BAD : mark == '?' ? DK_DIM : staged ? DK_GOOD : DK_WARN,
                                 row == files.cur ? DK_PANEL : bg, VA_BOLD), git_sign(mark));
        if (e->dir ? e->counted : !e->gone) {
            if (e->dir && e->counted == COUNTING)
                snprintf(size, sizeof size, "...");
            else if (e->dir)
                size_text(size, e->sum);
            else if (e->line)
                snprintf(size, sizeof size, "%d", e->line);
            else
                size_text(size, e->size);
            scr_text(s.x + 2 + name_w + 6 - (int)strlen(size), y, 6, side, size);
        }
        if (times == AGE && !e->gone) {
            age_text(when, e->mtime, t);
            scr_text(s.x + s.w - 1 - (int)strlen(when), y, 6, side, when);
        }
        if (times == DATE && !e->gone) {
            struct tm tm;
            localtime_r(&e->mtime, &tm);
            bool near = e->mtime <= t + 3600 && e->mtime > t - 300 * 86400;
            strftime(when, sizeof when, near ? "%e %b %H:%M" : "%e %b  %Y", &tm);
            scr_text(s.x + s.w - 13, y, 12, side, when);
        }
    }
}

static void draw_preview(Area s)
{
    char path[PATH_SIZE];
    Entry *e = files_current(&files);
    bool staged;
    if (!e || !current_path(path, sizeof path))
        path[0] = 0;
    char mark = e && !e->dir && !e->line ? git_mark(e->name, &staged) : 0; /* a found line is in the whole file */
    scr_fill(s.x, s.y, s.w, 1, scr_style(DK_TEXT, DK_PANEL, 0));
    preview_load(path, e, files.hidden, diffs && (mark == 'M' || mark == 'U'), redraw);
    preview_draw(s.x + 1, s.y + 1, s.w - 1, s.h - 1);
}

/* What is being moved, with the keys or the mouse. */
static bool moved(const Pane *p) { return p && ((mode == M_MOVE && p == moving) || (carry.on && p == carry.p)); }
static Style moved_style(void) { return scr_plain() ? scr_selected() : scr_style(DK_BG, DK_WARN, VA_BOLD); }

/* The first color of all is that of what is chosen in many themes, so it is the last one. */
static int group_hue(int group) { return DK_S1 + (groups[group].color + 1) % GROUPS; }

static int all_named; /* the columns that a tab has for the names of all its programs, or 0: only one is told */

static bool row_named; /* the same on the first line, where they are closer to each other */

/* dcedit \u00b7 dctop \u00b7 shell, as many as there is room for */
static void names_of(const Tab *t, char *out, size_t size)
{
    Pane *all[TAB_PANES];
    const char *more = ascii_only ? "..." : "\u2026", *between = row_named ? ascii_only ? "," : "\u00b7" : ascii_only ? ", " : " \u00b7 ";
    int most = row_named ? 60 : all_named;
    out[0] = 0;
    if (t->label[0])
        snprintf(out, size, "%s: ", t->label);
    for (int i = 0, n = tab_panes(t, all); i < n; i++) {
        size_t k = strlen(out);
        const char *name = all[i]->job && all[i]->takes_keys && !all[i]->told && !all[i]->label[0] ? all[i]->job_name : called(all[i]);
        if (scr_width(out) + scr_width(name) + 3 + (i + 1 < n ? scr_width(more) : 0) > most) {
            snprintf(out + k, size - k, "%s", more);
            return;
        }
        snprintf(out + k, size - k, "%s%s", i ? between : "", name);
    }
}

static const char *cross(void) { return ascii_only ? "x" : icon_or(I_CLOSE, "\u00d7"); }
static const char *good_sign(void) { return ascii_only ? "ok" : icon_or(I_GOOD, "\u2713"); }
static bool tight; /* there are many tabs: icons without their names */

/* 12 s, 3:05 or 1:03:05 */
static void clock_text(char out[24], uint64_t ms)
{
    int sec = (int)(ms / 1000);
    if (sec < 60)
        snprintf(out, 24, "%d s", sec);
    else if (sec < 3600)
        snprintf(out, 24, "%d:%02d", sec / 60, sec % 60);
    else
        snprintf(out, 24, "%d:%02d:%02d", sec / 3600, sec / 60 % 60, sec % 60);
}

/* What a program is doing, or how it did, such as " \u2713 12 s". Returns the role of
 * its color. */
static int state_text(const Pane *p, char out[48])
{
    static const char *const turning[] = {"\u280b", "\u2819", "\u2839", "\u2838", "\u283c",
                                          "\u2834", "\u2826", "\u2827", "\u2807", "\u280f"};
    static const char *const notes[] = {"", " bell", " ready", " quiet", " ended"};
    static const char *const signs_of[] = {"", " " I_BELL, " " I_GOOD, " " I_QUIET, " " I_ENDED};
    char took[24];
    uint64_t t = now_ms(), age = t - p->job_since;
    out[0] = 0;
    if (p->told) {
        snprintf(out, 48, "%s%s", icon_or(signs_of[NOTE_ENDED], ""), tight ? "" : notes[NOTE_ENDED]);
        return p->status ? DK_BAD : p->note ? DK_WARN : DK_DIM;
    }
    if (p->note == NOTE_BELL || p->note == NOTE_QUIET) {
        snprintf(out, 48, "%s%s", icon_or(signs_of[p->note], ""), tight ? "" : notes[p->note]);
        return DK_WARN;
    }
    if (working(p) && age >= 1000) {
        uint64_t step = age < 60000 || t - p->wrote < 10000 ? t / 125 : t / 1000;
        clock_text(took, age);
        snprintf(out, 48, " %s %s", ascii_only ? (const char *[]){"|", "/", "-", "\\"}[step % 4] : turning[step % LEN(turning)], took);
        return DK_ACCENT;
    }
    if (!p->job && p->job_took && (p->job_status >= 0 || p->note == NOTE_READY)) {
        clock_text(took, p->job_took);
        const char *how = p->job_status < 0 ? "ready" : !p->job_status ? good_sign() : ascii_only ? "failed" : icon_or(I_BAD, "\u2717");
        snprintf(out, 48, " %s %s", how, took);
        return p->job_status < 0 ? DK_WARN : p->job_status ? DK_BAD : DK_GOOD;
    }
    return DK_DIM;
}

static void shape(int x, int y, int w, int outside)
{
    if (icons_on())
        scr_ends(x, y, w, ends_icon[tab_ends][0], ends_icon[tab_ends][1], outside);
}

/* The icon of what a program is: of the command that uses the keys of a shell too. */
static const char *pane_icon(const Pane *p, int *role)
{
    const char *icon = p->job && p->takes_keys && !p->told ? icon_app(p->job_name, role) : NULL;
    if (!icon)
        icon = icon_app(p->name, role);
    return icon ? icon : I_WINDOW;
}

/* The name and state of a program, with a cross to close it if wanted. With its tab the
 * number comes too, and how many others there are.
 * Returns the columns, also when nothing is drawn because w is 0. */
static int draw_name(int x, int y, int w, const Pane *p, const Tab *of, Style st, int bg, bool crossed)
{
    char number[16] = " ", name[200] = "", state[48], more[16] = "";
    const char *title = of ? tab_name(of) : called(p);
    int role = state_text(p, state), hue = DK_ACCENT;
    bool busy_shell = p->job && p->takes_keys && !p->told; /* shell: top */
    if (of)
        snprintf(number, sizeof number, " %d ", (int)(of - tab_list) + 1);
    bool many = of && tab_panes(of, NULL) > 1;
    /* On the first line a name of its own does, and what has happened is told of the one it happened to. */
    bool names = many && (all_named || (row_named && !of->label[0] && !p->note));
    bool alone = many && !names && !tight && of->label[0]; /* it tells enough */
    if (alone)
        busy_shell = false;
    if (many && !names && !alone)
        snprintf(more, sizeof more, " +%d", tab_panes(of, NULL) - 1);
    if (names)
        names_of(of, name, sizeof name);
    else if (!tight)
        snprintf(name, sizeof name, "%s%s%s", title, busy_shell ? ": " : "", busy_shell ? p->job_name : "");
    const char *icon = icons_on() ? pane_icon(p, &hue) : "";
    int at = (int)strlen(number), begin = at + (*icon ? tight ? 1 : 2 : 0); /* of the icon and the name */
    int named = begin + scr_width(name), n = named + scr_width(more), k = scr_width(state), all = n + k + (crossed ? 3 : 1);
    if (w <= 0)
        return all;
    scr_text(x, y, w, of && of->group && bg != DK_SEL_BG ? scr_style(group_hue(of->group), bg, VA_BOLD) : st, number);
    scr_text(x + at, y, w - at, bg == DK_SEL_BG ? st : scr_style(p->note ? DK_WARN : hue, bg, 0), icon);
    if (*icon && !tight)
        scr_text(x + at + 1, y, w - at - 1, st, " ");
    scr_text(x + begin, y, w - begin, st, name);
    scr_text(x + named, y, w - named, st, more);
    if (shiny && shines(p) && !names && !moved(p)) {
        bool own = dc_named(p->name);
        int from = own || tight ? at : named - scr_width(p->job_name);
        int to = own && busy_shell && !tight ? begin + scr_width(title) : named;
        scr_shine(x + from, y, imin(to, w) - from, bg == DK_SEL_BG, gleam_place(to - from));
    }
    /* The colors of states have not been chosen for the selected row. */
    scr_text(x + n, y, w - n, bg == DK_SEL_BG ? st : scr_style(role, bg, p->note || p->told ? VA_BOLD : 0), state);
    if (crossed) {
        char t[8];
        snprintf(t, sizeof t, " %s ", cross());
        scr_text(x + n + k, y, w - n - k, st, t);
    } else {
        scr_text(x + n + k, y, w - n - k, st, " ");
    }
    return all;
}

static int tabs_end;       /* the column after them */
enum { NO_TAB = -1, VIEW_TAB = -2, GROUP_TAB = -10 /* and less, by its number */ };

/* Where they are on the first line. */
static struct {
    char view[32];
    int named;             /* 2: tabs tell all of their programs, 1: only the chosen one does, 0: none */
    bool crowded, chosen;  /* there is no room for all names; the current tab is the one that is seen */
    Span tab[MAX_PANES], head[GROUPS + 1]; /* no columns if it is not there */
    int end;
} tab_row;

/* Its group is folded. The chosen one is always there. */
static bool tab_hidden(int i) { return i != cur_tab && groups[tab_list[i].group].folded; }

/* The name of a group before its tabs, and how many they are when they are folded. */
static int draw_head(int x, int y, int w, int g, int most)
{
    char t[64], n[16] = "";
    int count = 0;
    bool note = false;
    for (int i = 0; i < ntabs; i++)
        if (tab_list[i].group == g) {
            count++;
            note |= tab_hidden(i) && face(&tab_list[i])->note;
        }
    int room = imin(scr_width(groups[g].name), most);
    if (groups[g].folded)
        snprintf(n, sizeof n, " %d%s ", count, note ? "!" : "");
    int all = 1 + room + scr_width(n);
    if (w <= 0)
        return all;
    snprintf(t, sizeof t, "%s", ascii_only ? "|" : "\u258c");
    scr_text(x, y, w, scr_style(group_hue(g), DK_PANEL, VA_BOLD), t);
    scr_text(x + 1, y, imin(w - 1, room), scr_style(note ? DK_WARN : group_hue(g), DK_PANEL, VA_BOLD), groups[g].name);
    scr_text(x + 1 + room, y, w - 1 - room, scr_style(note ? DK_WARN : DK_TEXT, DK_PANEL, note ? VA_BOLD : 0), n);
    return all;
}
enum { HEAD = 14, HEAD_TIGHT = 4 }; /* the most columns of a name there */

/* One of them, drawn or as draw_name only its columns. */
static int tab_name_at(int x, int w, int i, Style st, int bg)
{
    bool chosen = i == cur_tab && tab_row.chosen;
    tight = icons_on() && tab_row.crowded && !chosen;
    row_named = tab_row.named > !chosen;
    int all = draw_name(x, 0, w, face(&tab_list[i]), &tab_list[i], st, bg, chosen);
    tight = row_named = false;
    return all;
}

/* The preview cannot be closed. If there is no room for all, the icons do for the others than
 * the chosen one. */
static void place_tabs(Span s)
{
    bool on_view = windowed ? !in_program : viewing || !npanes;
    tab_row.chosen = !viewing && !files_alone();
    int need = 0;
    tab_row.crowded = false;
    for (tab_row.named = 2;; tab_row.named--) {
        need = 10;
        for (int i = 0; i < ntabs; i++)
            need += tab_hidden(i) ? 0 : tab_name_at(0, 0, i, (Style){0}, 0);
        for (int g = 1; g <= GROUPS; g++)
            need += groups[g].name[0] ? draw_head(0, 0, 0, g, HEAD) : 0;
        if (!tab_row.named || need + 20 <= s.w) /* the folder and the time have some room too */
            break;
    }
    tab_row.crowded = need > s.w;
    bool small = icons_on() && tab_row.crowded && !on_view;
    snprintf(tab_row.view, sizeof tab_row.view, " 0 %s%s%s", !icons_on() ? "" : windowed ? I_FILES " " : I_VIEW " ",
             small ? "" : windowed ? "files" : "view", small ? "" : " ");
    int x = s.x + scr_width(tab_row.view);
    memset(tab_row.head, 0, sizeof tab_row.head);
    for (int i = 0; i < ntabs; i++) {
        int g = tab_list[i].group;
        if (g && !tab_row.head[g].w) {
            tab_row.head[g] = (Span){x, draw_head(0, 0, 0, g, tab_row.crowded ? HEAD_TIGHT : HEAD)};
            x += tab_row.head[g].w;
        }
        tab_row.tab[i] = (Span){x, 0};
        if (tab_hidden(i))
            continue;
        tab_row.tab[i].w = tab_name_at(0, 0, i, (Style){0}, 0);
        x += tab_row.tab[i].w;
    }
    tab_row.end = x;
}

/* What is there on the first line, and is it the cross that closes the tab? */
static int tab_at(Span s, int x, bool *on_cross)
{
    place_tabs(s);
    if (x >= s.x && x < s.x + scr_width(tab_row.view))
        return VIEW_TAB;
    for (int g = 1; g <= GROUPS; g++)
        if (x >= tab_row.head[g].x && x < tab_row.head[g].x + tab_row.head[g].w)
            return GROUP_TAB - g;
    for (int i = 0; i < ntabs; i++)
        if (x >= tab_row.tab[i].x && x < tab_row.tab[i].x + tab_row.tab[i].w) {
            *on_cross = i == cur_tab && tab_row.chosen && x >= tab_row.tab[i].x + tab_row.tab[i].w - 3;
            return i;
        }
    return NO_TAB;
}

/* Where the program that the mouse has would go. */
typedef struct { enum { NOWHERE_THERE, SWAPPED, TO_TAB, OWN_TAB } to; int tab; Pane *with; } Drop;
static Drop drop_at(int x, int y);

static void draw_tabs(Span s)
{
    bool on_view = windowed ? !in_program : viewing || !npanes, taken = carry.on && !carry.tab;
    Drop drop = taken ? drop_at(carry.x, carry.y) : (Drop){0};
    place_tabs(s);
    /* With icons the chosen tab goes on in what is below it. */
    int body = icons_on() ? DK_BG : DK_PANEL, x = s.x + scr_width(tab_row.view);
    scr_text(s.x, 0, s.w, !on_view ? scr_style(DK_DIM, DK_PANEL, 0) : windowed ? scr_selected() : scr_style(DK_BRIGHT, body, VA_BOLD), tab_row.view);
    if (on_view)
        shape(s.x, 0, x - s.x, DK_PANEL);
    for (int g = 1; g <= GROUPS; g++)
        if (tab_row.head[g].w && tab_row.head[g].x < s.x + s.w)
            draw_head(tab_row.head[g].x, 0, s.x + s.w - tab_row.head[g].x, g, tab_row.crowded ? HEAD_TIGHT : HEAD);
    for (int i = 0; i < ntabs; i++) {
        const Tab *t = &tab_list[i];
        const Pane *p = face(t);
        bool chosen = i == cur_tab && tab_row.chosen;
        bool bright = drop.to == TO_TAB ? drop.tab == i : !taken && moved(mode == M_MOVE ? moving : carry.p) && chosen;
        x = tab_row.tab[i].x;
        if (!tab_row.tab[i].w || x >= s.x + s.w)
            continue;
        Style st = bright ? moved_style() : chosen ? in_program ? scr_selected() : scr_style(DK_BRIGHT, body, VA_BOLD)
                   : p->note ? scr_style(DK_WARN, DK_PANEL, VA_BOLD) : scr_style(DK_DIM, DK_PANEL, 0);
        tab_name_at(x, s.x + s.w - x, i, st, bright ? DK_SEL_BG : !chosen ? DK_PANEL : in_program ? DK_SEL_BG : body);
        if (chosen)
            shape(x, 0, tab_row.tab[i].w, DK_PANEL);
    }
    x = tab_row.end;
    if (drop.to == OWN_TAB && x < s.x + s.w)
        x += scr_text(x, 0, s.x + s.w - x, moved_style(), " new tab ");
    tabs_end = x;
    if (!windowed && on_view && files.nv) { /* at the right end, so that it is not like a tab */
        char name[NAME_MAX + 40];
        int room = s.x + s.w - x - 3, hue = DK_DIM, sign = icons_on() ? 2 : 0;
        preview_title(name, sizeof name);
        int w = imin(scr_width(name), room - sign);
        if (room > 4 + sign) {
            scr_text(s.x + s.w - 1 - w, 0, w, scr_style(DK_DIM, DK_PANEL, 0), name);
            if (sign) {
                const char *icon = icon_for(files_current(&files), &hue);
                scr_text(s.x + s.w - 1 - w - sign, 0, 1, scr_style(hue, DK_PANEL, 0), icon);
            }
        }
    }
}

/* The picture of a program moves with its text. */
static void draw_picture(const Pane *p, Area a)
{
    const Vt *v = p->vt;
    Picture *pic = v->picture;
    if (pic && pic->shown && pic->alt == v->on_alt) {
        int64_t y = pic->alt ? pic->line : pic->line - (int64_t)v->pushed + p->view;
        if (y > -2000 && y < a.h)
            scr_picture(pic, a.x + pic->x, a.y + (int)y, a.x, a.y, a.w, a.h);
    }
}

static void draw_cells(const Pane *p, Area a)
{
    static const VCell empty = {' ', VC_DEFAULT, VC_DEFAULT, 0};
    for (int y = 0; y < a.h; y++) {
        const VLine *l = y < p->vt->rows ? vt_line(p->vt, y - p->view) : NULL;
        for (int x = 0; x < a.w; x++)
            scr_cell(a.x + x, a.y + y, l && x < l->n ? &l->c[x] : &empty);
    }
}

/* ---- commands in a shell ------------------------------------------------ */

static struct { const Pane *p; int x, y; uint32_t id; } signs[256]; /* that are drawn, for the mouse */
static int nsigns;

/* How a command ended, such as "\u2713 1.2 s". Returns the role of its color. */
static int sign_text(const VCommand *c, char out[48], bool only_sign)
{
    char took[32] = "", code[16] = "", t[48];
    bool stopped = c->status == 128 + SIGINT || c->status == 128 + SIGTSTP;
    if (c->took >= 100 && c->took < 9950)
        snprintf(took, sizeof took, "%d.%d s", (int)(c->took + 50) / 1000, (int)(c->took + 50) / 100 % 10);
    else if (c->took >= 9950)
        time_text(took, c->took + 500);
    if (c->status > 0 && !stopped)
        snprintf(code, sizeof code, " %d", c->status);
    const char *sign = c->status == 0 ? good_sign() : ascii_only ? "x" : icon_or(I_BAD, "\u2717");
    snprintf(t, sizeof t, "%s%s%s", code, took[0] ? " " : "", took);
    snprintf(out, 48, "%s%.40s", sign, only_sign ? "" : t);
    return c->status == 0 ? DK_GOOD : stopped ? DK_DIM : DK_BAD;
}

/* The lines of a command: from its prompt up to the next one. */
static bool block_lines(const Vt *v, uint32_t id, int *from, int *to)
{
    if (!vt_find(v, id, false, from))
        return false;
    if (!vt_find(v, id + 1, false, to))
        *to = v->y + 1;
    return *to > *from;
}

/* At the right end of the line of each command, if there is room. */
static void draw_signs(const Pane *p, Area a)
{
    const Vt *v = p->vt;
    int from, to;
    uint32_t id = 0; /* of the command whose line has no sign yet */
    if (v->on_alt)
        return;
    if (p->block && block_lines(v, p->block, &from, &to))
        for (int y = imax(from + p->view, 0); y < imin(to + p->view, a.h); y++)
            scr_tint(a.x, a.y + y, a.w, DK_ACCENT);
    for (int y = 0; marks && y < a.h && y < v->rows; y++) {
        const VLine *l = vt_line(v, y - p->view);
        if (l->output)
            id = 0;
        if (l->prompt)
            id = l->prompt;
        const VCommand *c = vt_command(v, id);
        if (!c || c->state != VT_DONE || c->status < 0)
            continue;
        for (int only_sign = 0; only_sign < 2; only_sign++) {
            char t[48];
            int role = sign_text(c, t, only_sign), w = scr_width(t), x = a.w - w - 1;
            bool room = x > 0;
            for (int i = x - 1; i < l->n && room; i++)
                room = l->c[i].ch == ' ' && l->c[i].bg == VC_DEFAULT;
            if (!room)
                continue;
            scr_text(a.x + x, a.y + y, w, id == p->block ? scr_selected() : scr_style(role, DK_BG, 0), t);
            if (nsigns < LEN(signs)) {
                signs[nsigns].p = p;
                signs[nsigns].x = a.x + x;
                signs[nsigns].y = a.y + y;
                signs[nsigns++].id = id;
            }
            id = 0;
            break;
        }
    }
}

/* Chooses a command and brings it to the screen. */
static bool choose_block(Pane *p, uint32_t id)
{
    int from, to;
    const VCommand *c = vt_command(p->vt, id);
    if (!c || c->state != VT_DONE || !block_lines(p->vt, id, &from, &to))
        return false;
    p->block = id;
    if (from + p->view < 0 || to + p->view > p->vt->rows)
        p->view = iclamp(1 - from, 0, vt_history(p->vt));
    p->changed = true;
    return true;
}

static void leave_block(Pane *p)
{
    p->block = 0;
    p->view = 0;
    p->changed = true;
}

/* The command before the chosen one, or after it. True if one is chosen. */
static bool step_block(int by)
{
    Pane *p = pane();
    if (!p || p->vt->on_alt || strcmp(p->name, "shell") != 0) {
        complain("That is for a shell");
        return false;
    }
    if (viewing || !in_program)
        show_pane(cur);
    uint32_t last = p->vt->prompts, id = p->block ? p->block : last + 1;
    while (by < 0 ? id > 1 && last - id + 1 < VT_COMMANDS : id < last) {
        id = by < 0 ? id - 1 : id + 1;
        if (choose_block(p, id))
            return true;
    }
    if (by > 0)
        leave_block(p); /* back to the prompt */
    else if (!p->block)
        complain("The shell has not told about any commands");
    return p->block != 0;
}

static void copy(char *s, size_t n, int lines);
static void ask(const char *label, const char *text, void (*done)(const char *), void (*changed)(void));

/* What the chosen command wrote, or else the last one, to the clipboard. */
static void copy_block(void)
{
    Pane *p = pane();
    int from, to, y;
    if (!p || (!p->block && !step_block(-1)))
        return;
    const Vt *v = p->vt;
    if (!block_lines(v, p->block, &from, &to)) {
        complain("It is not there any more");
        return;
    }
    if (!vt_find(v, p->block, true, &y))
        y = to;
    char *s = NULL;
    size_t n = 0;
    int count = 0;
    for (; y <= to && y < v->rows; y++) {
        const VLine *l = vt_line(v, y);
        int cells = y < to ? l->n : l->prompt == p->block + 1 ? imin(l->at, l->n) : 0; /* the last one may have no line end */
        while (!l->wrapped && cells && l->c[cells - 1].ch == ' ')
            cells--;
        if (y == to && !cells)
            break;
        s = xrealloc(s, n + (size_t)cells * 4 + 2);
        for (int i = 0; i < cells; i++)
            if (!(l->c[i].attr & VA_RIGHT))
                n += (size_t)utf8_encode(l->c[i].ch ? l->c[i].ch : ' ', s + n);
        if (!l->wrapped || y == to) {
            s[n++] = '\n';
            count++;
        }
    }
    if (count) {
        copy(s, n, count);
    } else {
        say("The command wrote nothing");
        free(s);
    }
}

/* ---- reading what has been written -------------------------------------- */

static char *copied; /* the last thing that was copied in dcos */
static size_t ncopied;

/* Takes the text. */
static void copy(char *s, size_t n, int lines)
{
    free(copied);
    copied = s;
    ncopied = n;
    if (n > CLIPBOARD_MAX) {
        complain("That is too long for the clipboard: %d lines. %s P pastes it in dcos", lines, prefix_name);
        return;
    }
    term_set_clipboard(s, n);
    say("Copied %d line%s", lines, lines == 1 ? "" : "s");
}

/* The text may have changed: keeps the spots in it. */
static bool settle_reading(void)
{
    const Vt *v = reading.p->vt;
    if (v->on_alt != reading.alt) {
        stop_reading();
        return false;
    }
    if (v->cols != reading.cols || v->rows != reading.rows)
        reading.marking = false;
    reading.cols = v->cols;
    reading.rows = v->rows;
    for (int i = 0; i < 2; i++) {
        TextSpot *s = i ? &reading.mark : &reading.at;
        int64_t first = text_first(v), last = text_last(v);
        s->y = s->y < first ? first : s->y > last ? last : s->y;
        s->x = iclamp(s->x, 0, v->cols - 1);
    }
    return true;
}

static void start_reading(Pane *p)
{
    const Vt *v = p->vt;
    reading.p = p;
    reading.alt = v->on_alt;
    reading.cols = v->cols;
    reading.rows = v->rows;
    reading.marking = false;
    reading.kind = TEXT_RUN;
    reading.sought.n = 0;
    reading.at = (TextSpot){(int64_t)v->pushed + imin(v->y, v->rows - 1 - p->view), p->view ? 0 : v->x};
    if (p->view)
        reading.at.y = (int64_t)v->pushed + v->rows - 1 - p->view;
    p->block = 0;
    p->seen = v->pushed;
    p->changed = true;
    prefixed = false;
    message[0] = 0;
}

/* The program that has the keys, or gets them now. */
static Pane *to_be_read(void)
{
    if (!npanes) {
        complain("Start a program first");
        return NULL;
    }
    if (viewing || !in_program)
        show_pane(cur);
    return pane();
}

static void read_text(void)
{
    Pane *p = to_be_read();
    if (p && reading.p != p)
        start_reading(p);
}

/* Scrolls so that the cursor is seen. After a search it is not at the very edge. */
static void see_reading(bool far)
{
    Pane *p = reading.p;
    int y = (int)(reading.at.y - (int64_t)p->vt->pushed) + p->view, rows_seen = p->vt->rows, edge = far ? rows_seen / 3 : 0;
    if (y < 0)
        p->view += edge - y;
    else if (y >= rows_seen)
        p->view -= y - rows_seen + 1 + edge;
    p->view = iclamp(p->view, 0, vt_history(p->vt));
    p->changed = true;
}

static void find_next(int by)
{
    if (!reading.sought.n) {
        complain("Look for something first, with /");
        return;
    }
    if (text_find(reading.p->vt, &reading.sought, &reading.at, by))
        see_reading(true);
    else
        complain("There is no %s %s", by < 0 ? "earlier" : "later", reading.text);
}

static void sought_text(const char *text)
{
    Pane *p = text[0] ? to_be_read() : NULL;
    if (!p)
        return;
    bool fresh = reading.p != p;
    if (fresh) {
        start_reading(p);
        reading.at = p->view ? reading.at : (TextSpot){text_last(p->vt), p->vt->cols}; /* the last one is found first */
    }
    snprintf(reading.text, sizeof reading.text, "%s", text);
    needle_set(&reading.sought, text);
    find_next(-1);
    if (fresh && message[0])
        stop_reading();
}

static void ask_text(void)
{
    if (to_be_read())
        ask("Find what was written:", "", sought_text, NULL);
}

static void copy_reading(void)
{
    size_t n;
    int lines;
    char *s = text_copy(reading.p->vt, reading.mark, reading.at, reading.kind, &n, &lines);
    stop_reading();
    if (n) {
        copy(s, n, lines);
    } else {
        free(s);
        say("There was nothing to copy");
    }
}

/* What was copied in dcos the last time, to a program. The clipboard is only in the
 * terminal, and not every terminal lets programs use it. */
static void paste_copied(void)
{
    Pane *p = ncopied ? to_be_read() : NULL;
    size_t n = ncopied, all;
    if (!ncopied)
        complain("Nothing has been copied in dcos");
    if (!p || p->told)
        return;
    while (n && copied[n - 1] == '\n') /* it does not run by itself */
        n--;
    char *s = vt_paste(p->vt, copied, n, &all);
    p->view = 0;
    pane_send(p, s, all);
    free(s);
}

static void reading_key(const Event *ev)
{
    if (!settle_reading())
        return;
    Pane *p = reading.p;
    const Vt *v = p->vt;
    TextSpot *at = &reading.at;
    int page = imax(v->rows - 1, 1);
    message[0] = 0;
    if (ev->mods & MOD_CTRL && ev->key != 'c')
        return;
    switch (ev->key) {
    case K_LEFT: case 'h':
        at->x--;
        if (at->x > 0 && at->x < text_line(v, at->y)->n && text_line(v, at->y)->c[at->x].attr & VA_RIGHT)
            at->x--;
        break;
    case K_RIGHT: case 'l':
        at->x++;
        if (at->x < text_line(v, at->y)->n && text_line(v, at->y)->c[at->x].attr & VA_RIGHT)
            at->x++;
        break;
    case K_UP: case 'k': at->y--; break;
    case K_DOWN: case 'j': at->y++; break;
    case K_PGUP: at->y -= page; p->view += page; break;
    case K_PGDN: at->y += page; p->view -= page; break;
    case K_HOME: case '0': at->x = 0; break;
    case K_END: case '$': {
        const VLine *l = text_line(v, at->y);
        at->x = l->n - 1;
        while (at->x > 0 && l->c[at->x].ch <= ' ' && !(l->c[at->x].attr & VA_RIGHT))
            at->x--;
        break;
    }
    case 'g': *at = (TextSpot){text_first(v), 0}; break;
    case 'G': *at = (TextSpot){(int64_t)v->pushed + v->y, 0}; break;
    case 'w': text_word(v, at, 1); break;
    case 'b': text_word(v, at, -1); break;
    case ' ': case 'v': case 'V': case 'r': {
        TextKind kind = ev->key == 'V' ? TEXT_LINES : ev->key == 'r' ? TEXT_BLOCK : TEXT_RUN;
        if (!reading.marking)
            reading.mark = *at;
        reading.marking = !reading.marking || kind != reading.kind;
        reading.kind = kind;
        break;
    }
    case 'y': case K_ENTER:
        if (!reading.marking) { /* the line of the cursor */
            reading.mark = *at;
            reading.kind = TEXT_LINES;
        }
        copy_reading();
        return;
    case '/': case '?': ask_text(); return;
    case 'n': find_next(-1); return;
    case 'N': find_next(1); return;
    case K_ESC:
        if (reading.marking) {
            reading.marking = false;
            break;
        }
        stop_reading();
        return;
    case 'q': case 'c': stop_reading(); return;
    default: return;
    }
    if (settle_reading())
        see_reading(false);
}

static void draw_reading(const Pane *p, Area a)
{
    if (reading.p != p || !settle_reading())
        return;
    const Vt *v = p->vt;
    int64_t top = (int64_t)v->pushed - p->view;
    int from, to;
    bool *hit = xcalloc((size_t)a.w + 1, sizeof *hit);
    for (int y = 0; y < imin(a.h, v->rows); y++) {
        text_hits(v, &reading.sought, top + y, hit, a.w);
        for (int x = 0; x < a.w; x++)
            if (hit[x])
                scr_mark(a.x + x, a.y + y, 1, false);
        if (reading.marking && text_part(v, reading.mark, reading.at, reading.kind, top + y, &from, &to))
            scr_mark(a.x + from, a.y + y, imin(to + 1, a.w) - from, true);
    }
    free(hit);
    int y = (int)(reading.at.y - top);
    if (mode == M_MAIN && y >= 0 && y < a.h)
        scr_cursor(a.x + imin(reading.at.x, a.w - 1), a.y + y, true);
}

static struct { const Pane *p; int x, y; } crosses[TAB_PANES]; /* the ones on the names of the programs */
static int ncrosses;
static struct { const Pane *p; int x, y, w; } titles[TAB_PANES]; /* and the names, to be taken with the mouse */
static int ntitles;

/* The program that the one in the hand of the mouse would change places with, or NULL. */
static const Pane *swapped(void) { return carry.on && !carry.tab ? drop_at(carry.x, carry.y).with : NULL; }
static int edge_hue(const Pane *p, bool keys) { return moved(p) || (p && p == swapped()) ? DK_WARN : keys ? DK_ACCENT : DK_LINE; }

/* The lines above and between the programs of a tab, which has the room of in. Their names
 * come later on them. */
static void draw_lines(Tab *t, Area in, const Pane *keys, bool view)
{
    Style st = scr_style(DK_LINE, DK_BG, 0), bright = scr_style(edge_hue(keys, true), DK_BG, 0);
    Pane *all[TAB_PANES];
    Line lines[3];
    int n = tab_panes(t, all), k = tab_lines(t, in, lines);
    for (int i = 0; i < n; i++) {
        Area b = tab_block(t, all[i], in);
        if (!view || tab_half_of(t, all[i]))
            scr_hline(b.x, b.y, b.w, scr_style(edge_hue(all[i], all[i] == keys), DK_BG, 0));
    }
    for (int i = 0; i < k; i++) {
        const Line *l = &lines[i];
        if (l->column && !(view && l->half == 0)) {
            scr_vline(l->x, l->y, l->n, st);
            if (!(view && l->half < 0)) /* beside the preview nothing comes from above */
                scr_hline(l->x, l->y, 1, st);
        }
    }
    if (!keys || (view && tab_half_of(t, keys) == 0))
        return;
    /* Also the lines beside the one that has the keys, with a round corner at the top. */
    Area b = tab_block(t, keys, in);
    for (int right = 0; right < 2; right++) {
        int x = right ? b.x + b.w : b.x - 1;
        if (x < in.x || x >= in.x + in.w)
            continue;
        scr_vline(x, b.y, b.h, bright);
        if (b.y == in.y && !view)
            scr_text(x, b.y, 1, bright, ascii_only ? "+" : right ? "\u256e" : "\u256d");
    }
}

/* A frame around each of them, or a bar above each. */
static void draw_edges(Tab *t, Area in, const Pane *keys, bool view)
{
    Pane *all[TAB_PANES];
    for (int i = 0, n = tab_panes(t, all); i < n; i++) {
        Area b = tab_block(t, all[i], in);
        if (view && !tab_half_of(t, all[i]))
            continue;
        if (edges() == AS_FRAMES)
            scr_frame(b.x, b.y, b.w, b.h, scr_style(edge_hue(all[i], all[i] == keys), DK_BG, 0));
        else
            scr_fill(b.x, b.y, b.w, 1, edge_hue(all[i], false) == DK_WARN ? moved_style() : all[i] == keys ? scr_selected() : scr_style(DK_DIM, DK_PANEL, 0));
    }
}

/* What a program is about: its file, or the folder of a shell. */
static const char *subject(const Pane *p, char *dir, size_t size)
{
    if (p->file)
        return path_base(p->file);
    if (strcmp(p->name, "shell") != 0)
        return "";
    path_short(dir, size, p->was_in ? p->was_in : p->dir);
    return strcmp(dir, "/") == 0 ? dir : path_base(dir);
}

/* The name of a program above it, on a line, on a frame or on a bar. */
static void draw_title(const Pane *p)
{
    Area b = tab_block(&tab_list[cur_tab], p, field());
    bool keys = p == pane() && in_program, bar = edges() == AS_BARS;
    char dir[PATH_SIZE], t[8];
    int bg = !bar ? DK_BG : keys ? DK_SEL_BG : DK_PANEL;
    Style st = keys && (bar || scr_plain()) ? scr_selected() : scr_style(p == pane() ? DK_BRIGHT : DK_DIM, bg, p == pane() ? VA_BOLD : 0);
    if (bar && edge_hue(p, false) == DK_WARN)
        st = moved_style(), bg = DK_SEL_BG;
    Style less = bar && bg == DK_SEL_BG ? st : scr_style(DK_DIM, bg, 0);
    int x = b.x + (bar ? 0 : edges() == AS_FRAMES ? 2 : 1), end = b.x + b.w - (bar ? 0 : 2) - (p == pane() ? 3 : 0);
    x += draw_name(x, b.y, end - x, p, NULL, st, bg, false);
    const char *what = p->job && p->takes_keys ? "" : subject(p, dir, sizeof dir);
    if (*what && end - x >= 6) {
        x += scr_text(x, b.y, end - x - 1, less, what);
        x += scr_text(x, b.y, 1, less, " ");
    }
    int from = b.x + (bar ? 0 : edges() == AS_FRAMES ? 2 : 1);
    if (ntitles < TAB_PANES)
        titles[ntitles].p = p, titles[ntitles].x = from, titles[ntitles].y = b.y, titles[ntitles++].w = x - from;
    if (p != pane()) /* the others are closed when they have the keys */
        return;
    x = bar || x > end ? end : x - 1;
    snprintf(t, sizeof t, " %s ", cross());
    scr_text(x, b.y, 3, less, t);
    crosses[ncrosses].p = p;
    crosses[ncrosses].x = x;
    crosses[ncrosses++].y = b.y;
}

/* And where they meet each other and the borders around them. */
static void join_lines(Tab *t, Area in, bool view)
{
    Pane *all[TAB_PANES];
    Line lines[3];
    int n = tab_panes(t, all), k = tab_lines(t, in, lines);
    for (int i = 0; i < n; i++) {
        Area b = tab_block(t, all[i], in);
        if (view && !tab_half_of(t, all[i]))
            continue;
        scr_meet(b.x - 1, b.y, MEET_RIGHT);
        scr_meet(b.x + b.w, b.y, MEET_LEFT);
    }
    for (int i = 0; i < k; i++) {
        const Line *l = &lines[i];
        if (!l->column || (view && l->half == 0))
            continue;
        if (!(view && l->half < 0))
            scr_meet(l->x, l->y, MEET_DOWN);
        scr_meet(l->x, l->y + l->n, MEET_UP);
    }
}

static void draw_program(Pane *p)
{
    Area a = area(p);
    Vt *v = p->vt;
    if ((p->view || reading.p == p) && v->pushed != p->seen) /* stay at the same text */
        p->view += (int)(v->pushed - p->seen);
    p->view = iclamp(p->view, 0, vt_history(v));
    p->seen = v->pushed;
    if (both()) { /* its name is on the line above it */
        draw_title(p);
    }
    draw_cells(p, a);
    draw_picture(p, a);
    draw_signs(p, a);
    if (p->view) {
        char t[32];
        int n = snprintf(t, sizeof t, " %d lines back ", p->view), y = !both() && panel_seen() && !right_panel() ? a.y : a.y - 1; /* not under the panel or the clock */
        scr_text(a.x + a.w - n - 3 * (both() && edges() == AS_BARS), y, n, scr_style(DK_WARN, y ? DK_BG : DK_PANEL, VA_BOLD), t);
    }
    if (p->view)
        scr_bar(a.x + a.w - 1, a.y, a.h, vt_history(v) + v->rows, vt_history(v) - p->view, v->rows, scr_style(DK_WARN, DK_BG, 0));
    if (dimmed && !(p == pane() && in_program))
        scr_dim(a.x, a.y, a.w, a.h);
    p->changed = false;
    draw_reading(p, a);
    if (reading.p != p && p == pane() && in_program && mode == M_MAIN && !p->view && v->show_cursor && !p->told)
        scr_cursor(a.x + imin(v->x, a.w - 1), a.y + imin(v->y, a.h - 1), true);
}

/* A program can be taken by its name to the place of another one, to a tab or, beside the
 * tabs, to one of its own. */
static Drop drop_at(int x, int y)
{
    Pane *all[TAB_PANES];
    bool on_cross = false;
    int own = tab_index(carry.p);
    if (own < 0)
        return (Drop){0};
    if (y == 0) {
        int t = tab_at(tabs_span(), x, &on_cross);
        if (t >= 0 && t != own)
            return (Drop){TO_TAB, t, NULL};
        return (Drop){t == NO_TAB && x >= tab_row.end ? OWN_TAB : NOWHERE_THERE, 0, NULL};
    }
    for (int i = 0, n = both() ? tab_panes(&tab_list[cur_tab], all) : 0; i < n; i++) {
        Area b = tab_block(&tab_list[cur_tab], all[i], field());
        if (all[i] != carry.p && !behind_view(all[i]) && x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h)
            return (Drop){SWAPPED, 0, all[i]};
    }
    return (Drop){0};
}

static void draw_programs(Span s)
{
    nsigns = 0;
    scr_fill(s.x, 0, s.w, 1, scr_style(DK_TEXT, DK_PANEL, 0));
    if (!windowed && (viewing || !npanes))
    {
        Area a = both() ? tab_half(&tab_list[cur_tab], 0, field()) : field();
        draw_preview((Area){a.x, a.y - 1, a.w, a.h + 1}); /* the panel or the tabs are over its title */
    }
    draw_tabs(s); /* with the name of what is in the preview */
    ncrosses = ntitles = 0;
    if (both()) {
        Pane *all[TAB_PANES];
        (edges() == AS_LINES ? draw_lines : draw_edges)(&tab_list[cur_tab], field(), in_program ? pane() : NULL, viewing);
        for (int i = 0, n = tab_panes(&tab_list[cur_tab], all); i < n; i++)
            if (!behind_view(all[i]))
                draw_program(all[i]);
    } else if (npanes && !viewing) {
        draw_program(pane());
    }
}

/* The files in their window, with the preview beside them. */
static const char *titled(const char *icon, const char *title);

static void draw_window(void)
{
    Area a = window_area(), f = files_area(), v = view_area();
    if (framed)
        scr_box(a.x, a.y, a.w, a.h, titled(I_FILES, "Files"));
    if (framed && npanes)
        scr_text(a.x + a.w - 14, a.y + a.h - 1, 12, scr_style(DK_DIM, DK_PANEL, 0), " Esc closes ");
    Area in_it = inside_window();
    scr_fill(in_it.x, in_it.y, in_it.w, in_it.h, scr_style(DK_TEXT, DK_BG, 0));
    draw_files();
    if (v.w) {
        char name[NAME_MAX + 40];
        int hue = DK_DIM, in = 1;
        draw_preview(v);
        if (files.nv) {
            preview_title(name, sizeof name);
            if (icons_on())
                in += 1 + scr_text(v.x + 1, v.y, 1, scr_style(hue, DK_PANEL, 0), icon_for(files_current(&files), &hue));
            scr_text(v.x + in, v.y, v.w - in - 1, scr_style(DK_DIM, DK_PANEL, 0), name);
        }
        scr_vline(f.x + f.w, f.y, f.h, scr_style(DK_LINE, DK_BG, 0));
    }
    int bar_x = v.w ? f.x + f.w : a.x + a.w - 1;
    scr_bar(bar_x, f.y + 1, f.h - 1, files.nv, files.top, f.h - 1, scr_style(v.w || !framed ? DK_DIM : DK_ACCENT, v.w || !framed ? DK_BG : DK_PANEL, 0));
}

/* A list in the middle, for the mouse too. */
static struct { int x, y, w, h, top, n; } box;
static int pick;           /* selected row of the list */
static char typed[64];     /* the filter of the list of programs */
static bool searching;     /* and it is being written */

/* The title of a box with its icon. */
static const char *titled(const char *icon, const char *title)
{
    static char t[80];
    snprintf(t, sizeof t, "%s%s%s", icon_or(icon, ""), icons_on() ? " " : "", title);
    return t;
}

static void open_box(int w, int h, const char *title)
{
    box.w = imin(w, W - 2);
    box.h = imin(h, H - 2);
    box.x = (W - box.w) / 2;
    box.y = imax((H - box.h) / 2, 0);
    scr_box(box.x, box.y, box.w, box.h, title);
}

/* On the right border of the box, beside its n rows from y on. */
static void box_bar(int y, int total, int first, int n)
{
    scr_bar(box.x + box.w - 1, y, n, total, first, n, scr_style(DK_ACCENT, DK_PANEL, VA_BOLD));
}

static int listed[128], nlisted;
static char with_file[PATH_SIZE]; /* "open with" */
static bool own_apps;             /* the user's own programs are listed, not the dc programs */

/* A search finds from both lists, and so does the check at the start. */
static void list_apps(void)
{
    nlisted = 0;
    for (int i = 0; i < napps && nlisted < LEN(listed); i++)
        if (mode != M_BOOT && !searching ? apps[i].family != own_apps
                                         : !typed[0] || strcasestr(apps[i].name, typed) || strcasestr(apps[i].about, typed)
                                               || (!apps[i].family && strcasestr(apps[i].command, typed)))
            listed[nlisted++] = i;
    pick = iclamp(pick, 0, imax(nlisted - 1, 0));
}

/* The names of the dc programs differ in the letter after dc, which starts them. */
static int app_letter(const App *a)
{
    return strncmp(a->name, "dc", 2) == 0 && a->name[2] > ' ' && a->name[2] < 127 ? a->name[2] : 0;
}

static void draw_app(int x, int y, int w, const App *a, bool selected)
{
    static const char *const changes[] = {"", "new", "updated", "gone"};
    bool have = a->path[0];
    Style s = selected ? scr_selected() : scr_style(have ? DK_TEXT : DK_FAINT, DK_PANEL, 0);
    if (selected)
        scr_fill(x, y, w, 1, s);
    if (icons_on()) {
        int hue = DK_ACCENT;
        const char *icon = icon_app(a->name, &hue);
        scr_text(x + 1, y, 1, selected ? s : scr_style(have ? hue : DK_FAINT, DK_PANEL, 0), icon ? icon : I_WINDOW);
        x += 2; /* the rest has the same room as without them */
        w -= 2;
    }
    scr_text(x + 1, y, a->family ? 13 : 23, s, a->name); /* the version of others is not known */
    if (mode == M_APPS && !searching && a->family && have && app_letter(a)) {
        Style k = selected ? s : scr_style(DK_ACCENT, DK_PANEL, 0);
        k.attr |= VA_BOLD | VA_UNDERLINE;
        scr_text(x + 3, y, 1, k, a->name + 2);
    }
    scr_text(x + 15, y, 9, selected ? s : scr_style(DK_DIM, DK_PANEL, 0), a->version);
    scr_text(x + 25, y, 3, selected ? s : scr_style(have ? DK_GOOD : DK_FAINT, DK_PANEL, VA_BOLD), have ? icon_or(I_CHECK, "OK") : "-");
    const char *n = mode == M_BOOT ? changes[a->change] : "";
    int nw = *n ? (int)strlen(n) + 1 : 0;
    scr_text(x + 29, y, w - 30 - nw, s, a->about[0] || a->family ? a->about : a->command);
    if (nw)
        scr_text(x + w - nw, y, nw, selected ? s : scr_style(DK_WARN, DK_PANEL, VA_BOLD), n);
}

/* The names of the two lists, as tabs. Where they are, for the mouse. */
static int apps_tabs[3];

static void draw_apps_tabs(int x, int y, int w)
{
    static const char *const names[] = {" dc programs ", " custom "};
    int at = x;
    for (int i = 0; i < 2; i++) {
        apps_tabs[i] = at;
        at += scr_text(at, y, x + w - at, i == own_apps ? scr_selected() : scr_style(DK_DIM, DK_PANEL, 0), names[i]);
    }
    apps_tabs[2] = at;
    at += 1 + scr_text(at + 1, y, x + w - at - 1, scr_style(DK_ACCENT, DK_PANEL, VA_BOLD), "Tab");
    const char *t = own_apps ? "" : index_of(replaced) >= 0 ? "letter after dc: starts it" : !npanes ? "letter after dc: starts it" : "letter: a new tab, CAPITAL: this tab";
    int n = scr_width(t);
    if (at + 2 + n <= x + w)
        scr_text(x + w - n, y, n, scr_style(DK_DIM, DK_PANEL, 0), t);
}

static void draw_apps(bool boot)
{
    char t[200];
    int most[2] = {0};
    list_apps();
    for (int i = 0; i < napps; i++)
        most[apps[i].family]++;
    /* It stays the same size when the list is changed or searched. */
    open_box(72 + (icons_on() ? 2 : 0), boot ? nlisted + 7 : imin(imax(most[0], most[1]), LEN(listed)) + 6, titled(I_START, boot ? "dcos " VERSION : with_file[0] ? "Open with" : index_of(replaced) >= 0 ? "Replace the program" : "Programs"));
    int x = box.x + 1, w = box.w - 2, y = box.y + 1;
    if (boot)
        snprintf(t, sizeof t, "Looking for the dc programs in $PATH");
    else
        snprintf(t, sizeof t, "/%s", typed);
    if (boot || searching)
        scr_text(x + 1, y, w - 2, scr_style(boot ? DK_DIM : DK_WARN, DK_PANEL, 0), t);
    else
        draw_apps_tabs(x + 1, y, w - 2);
    box.n = imax(box.h - (boot ? 7 : 6), 1);
    box.top = boot ? 0 : iclamp(box.top, pick - box.n + 1, pick);
    box.top = iclamp(box.top, 0, imax(nlisted - box.n, 0));
    for (int i = 0; i < box.n && box.top + i < nlisted; i++)
        draw_app(x, y + 2 + i, w, &apps[listed[box.top + i]], !boot && box.top + i == pick);
    box_bar(y + 2, nlisted, box.top, box.n);
    if (boot) {
        snprintf(t, sizeof t, "%d of %d programs ready", apps_found(), apps_family());
        scr_text(x + 1, box.y + box.h - 3, w - 2, scr_style(DK_BRIGHT, DK_PANEL, VA_BOLD), t);
        scr_text(x + 1, box.y + box.h - 2, w - 2, scr_style(DK_ACCENT, DK_PANEL, 0), "Press any key");
        return;
    }
    if (!nlisted)
        scr_text(x + 1, y + 2, w - 2, scr_style(DK_DIM, DK_PANEL, 0), searching ? "Nothing in either list" : "None yet. n adds one, such as top");
    Hint h[8];
    int n = 0;
    bool in_place = index_of(replaced) >= 0;
    if (!own_apps || searching)
        h[n++] = (Hint){"Up Down", "choose"};
    if (nlisted) {
        h[n++] = (Hint){"Enter", in_place ? "in its place" : npanes ? "new tab" : "start"};
        if (npanes && !in_place)
            h[n++] = (Hint){"Space", "this tab"};
    }
    if (own_apps && !searching) {
        h[n++] = (Hint){"n", "add"};
        if (nlisted)
            h[n++] = (Hint){"Del", "remove"};
        h[n++] = (Hint){"e", "edit"};
    }
    if (!searching)
        h[n++] = (Hint){"/", "search"};
    h[n++] = (Hint){"Esc", "back"};
    draw_hints(x + 1, box.y + box.h - 2, w - 2, h, n);
}

static void draw_news(void)
{
    open_box(72, nnews + 4 + (older_news > 0), titled(I_HISTORY, "While you were away"));
    int x = box.x + 2, w = box.w - 4, y = box.y + 1, n = box.h - 4;
    if (nnews > n || older_news) { /* the last ones are the most useful */
        char t[60];
        n--;
        snprintf(t, sizeof t, "%d earlier", nnews - imin(n, nnews) + older_news);
        scr_text(x, y++, w, scr_style(DK_DIM, DK_PANEL, 0), t);
    }
    for (int i = imax(nnews - n, 0); i < nnews; i++, y++) {
        char when[16];
        struct tm tm;
        strftime(when, sizeof when, "%H:%M", localtime_r(&news[i].at, &tm));
        scr_text(x, y, 5, scr_style(DK_DIM, DK_PANEL, 0), when);
        scr_text(x + 7, y, w - 7, scr_style(DK_TEXT, DK_PANEL, 0), news[i].text);
    }
    scr_text(x, box.y + box.h - 2, w, scr_style(DK_ACCENT, DK_PANEL, 0), "Press any key");
}

/* The sessions to choose from. What they do is asked from them, and told when they answer. */
typedef struct {
    char name[SESSION_NAME];
    int fd; /* it has not answered yet, or -1 */
    char *text;
    size_t n;
} Other;
static Other *offered;
static int noffered;

static void draw_sessions(void)
{
    open_box(48, noffered + 4, titled(I_WINDOW, "Sessions"));
    int x = box.x + 2, w = box.w - 4;
    box.n = imax(box.h - 4, 1);
    box.top = iclamp(iclamp(box.top, pick - box.n + 1, pick), 0, imax(noffered - box.n, 0));
    for (int i = 0; i < box.n && box.top + i < noffered; i++) {
        const Other *o = &offered[box.top + i];
        bool sel = box.top + i == pick, here = !strcmp(o->name, session_name);
        int y = box.y + 1 + i, programs = here ? npanes + 1 : 0;
        Style s = sel ? scr_selected() : scr_style(DK_TEXT, DK_PANEL, 0), dim = sel ? s : scr_style(DK_DIM, DK_PANEL, 0);
        char state[24] = "", t[24];
        for (const char *c = o->text; c && o->fd < 0 && *c; c++)
            programs += *c == '\n';
        if (programs && !here)
            sscanf(o->text, "+%*[^\t]\t%*[^\t]\t%23[^\n]", state);
        if (programs)
            snprintf(t, sizeof t, "%d program%s", programs - 1, programs == 2 ? "" : "s");
        if (sel)
            scr_fill(box.x + 1, y, box.w - 2, 1, s);
        scr_text(x, y, w, s, o->name[0] ? o->name : "default");
        scr_text(x + SESSION_NAME - 5, y, w - SESSION_NAME + 5, dim, here ? "here" : programs ? state : o->fd < 0 ? "older version" : "");
        if (programs)
            scr_text(x + w - (int)strlen(t), y, (int)strlen(t), dim, t);
    }
    box_bar(box.y + 1, noffered, box.top, box.n);
    static const Hint keys[] = {{"Enter", "go"}, {"n", "new session"}, {"Esc", "back"}};
    draw_hints(x, box.y + box.h - 2, w, keys, LEN(keys));
}

typedef struct { char programs[120], dir[120]; } Kept; /* what is told of a layout */
static Kept *kept;

static void draw_layouts(void)
{
    open_box(76, imax(nlayouts, 1) + 4, titled(I_LAYOUT, "Layouts"));
    int x = box.x + 2, w = box.w - 4, side = iclamp(w / 3, 8, 24);
    box.n = imax(box.h - 4, 1);
    box.top = iclamp(iclamp(box.top, pick - box.n + 1, pick), 0, imax(nlayouts - box.n, 0));
    Style dim = scr_style(DK_DIM, DK_PANEL, 0);
    if (!nlayouts)
        scr_text(x, box.y + 1, w, dim, "None yet. s keeps this folder and its programs");
    for (int i = 0; i < box.n && box.top + i < nlayouts; i++) {
        int k = box.top + i, y = box.y + 1 + i;
        Style s = k == pick ? scr_selected() : scr_style(DK_TEXT, DK_PANEL, 0), d = k == pick ? s : dim;
        if (k == pick)
            scr_fill(box.x + 1, y, box.w - 2, 1, s);
        scr_text(x, y, side - 1, s, layouts[k]);
        scr_text(x + side, y, w - 2 * side - 1, d, kept[k].programs);
        int n = imin(scr_width(kept[k].dir), side);
        scr_text(x + w - n, y, n, d, kept[k].dir);
    }
    box_bar(box.y + 1, nlayouts, box.top, box.n);
    static const Hint keys[] = {{"Enter", "open"}, {"s", "save this one"}, {"Del", "remove"}, {"Esc", "back"}};
    draw_hints(x, box.y + box.h - 2, w, nlayouts ? keys : keys + 1, nlayouts ? 4 : 1);
}

static void draw_question(void);

static void draw_themes(void)
{
    int n = dk_theme_count() + 1; /* the first is the shared one */
    int more = H > 12 ? 3 : 0;    /* rows that tell the keys */
    char name[80];
    box.w = 26;
    box.h = imin(n + 2 + more, H - 2);
    box.x = W - box.w - 1; /* at the side: the rest shows what the theme is like */
    box.y = 1;
    scr_box(box.x, box.y, box.w, box.h, titled(I_THEME, "Theme"));
    box.n = box.h - 2 - more;
    box.top = iclamp(iclamp(box.top, pick - box.n + 1, pick), 0, imax(n - box.n, 0));
    for (int i = 0; i < box.n && box.top + i < n; i++) {
        bool sel = box.top + i == pick;
        Style s = sel ? scr_selected() : scr_style(DK_TEXT, DK_PANEL, 0);
        if (sel)
            scr_fill(box.x + 1, box.y + 1 + i, box.w - 2, 1, s);
        scr_text(box.x + 2, box.y + 1 + i, box.w - 4, s, dk_choice_name(box.top + i - 1, name, sizeof name));
    }
    box_bar(box.y + 1, n, box.top, box.n);
    if (more) {
        Style key = scr_style(DK_ACCENT, DK_PANEL, 0), what = scr_style(DK_DIM, DK_PANEL, 0);
        int y = box.y + box.h - 3;
        scr_text(box.x + 2, y, 5, key, "Enter");
        scr_text(box.x + 9, y, box.w - 11, what, pick ? "only for dcos" : "keep");
        if (pick) {
            scr_text(box.x + 2, y + 1, 5, key, "s");
            scr_text(box.x + 9, y + 1, box.w - 11, what, "all programs");
        }
    }
}

static const Hint help[] = {
    {"", "Files"},
    {"Enter", "open the folder, or the file in its program; runs a program"},
    {"Backspace", "the folder above; ~ goes home"},
    {"\u2192  \u2190", "open a folder in its place, close it"},
    {"Space", "mark; * turns the marks around, Esc clears them"},
    {"c  x  v", "copy, cut, paste into this folder"},
    {"d", "move to the trash; u undoes the last change"},
    {"n  N", "new folder, new file"},
    {"R", "rename; many marked ones in the editor, a name on each line"},
    {"z", "count how much there is in the folders of the list"},
    {"e  o", "edit as text, open with another program"},
    {"/  .  s", "filter, hidden files, order"},
    {"F", "find text in the files of this folder and those below it"},
    {"M", "only what git says has changed; + stages it, - unstages"},
    {"i  y", "the name to the command line of a shell, copy the path"},
    {"[  ]", "back to the folder before, forward; also Alt+\u2190 Alt+\u2192"},
    {"$", "a shell in this folder"},
    {"g", "take the shell to this folder"},
    {",", "the settings; also Ctrl+Space ,"},
    {"b", "bookmark this folder, or take the bookmark away"},
    {":", "find an action, a folder, a program or a file; Ctrl+P"},
    {"a  t  q", "programs, theme, quit"},
    {"own keys", "those of your own actions, which : lists too"},
    {"w", "all programs at a glance"},
    {"0", "the preview, in the place of the program"},
    {"J  K", "scroll the preview; Shift+PgDn, Shift+PgUp"},
    {"m", "in the preview: what git says has changed, or the whole file"},
    {"Tab", "to the program"},
    {"", ""},
    {"", "PREFIX, and then"},
    {"f", "the files, and back to the program"},
    {"i", "the panel: at the side, on two lines, or not at all"},
    {"Tab", "to the files, and back"},
    {"w", "all programs at a glance: choose or close one"},
    {"z", "the program in the whole window, and back"},
    {":", "find an action, a program or a file"},
    {"Space", "answer what a script asks"},
    {"a  $", "start another program, a shell; in the list a capital"},
    {" ", "letter or Tab starts it on this tab"},
    {"Enter", "a new shell: on this tab, or on a new one if it is full"},
    {"A", "another program in the place of this one, which is closed"},
    {"1-9 n p", "choose a tab, the next, the previous"},
    {"0", "the preview of the file under the cursor"},
    {"s  v", "divide the tab: a shell below, or at the right side"},
    {"o  arrows", "to the other programs of the tab"},
    {"b", "the program to a tab of its own, or to the tab before"},
    {"m", "move: arrows swap programs, 1-9 takes one to a tab,"},
    {" ", "n to its own, < > move the tab; Esc puts all back"},
    {"M", "turn the tab: side by side, or one above the other"},
    {"g  G", "put the tab in a group of many tabs, fold the group"},
    {"B", "what is around them: frames, lines or bars"},
    {"< > + -", "move the borders and the lines between programs"},
    {"PgUp PgDn", "read what has scrolled away in a shell"},
    {"[ ]", "choose an earlier or a later command of the shell"},
    {"y", "copy what the chosen command wrote, or else the last one"},
    {"/", "find in what the program has written"},
    {"c", "choose text to copy: Space marks, y copies"},
    {"P", "paste what was copied last in dcos"},
    {"r", "give a name to the tab, instead of its programs"},
    {"d", "detach: leave everything running; dcos comes back"},
    {"L", "layouts: open, save or remove a folder and its programs"},
    {"S", "another session: go to one, or make a new one"},
    {"U", "take a new version of dcos into use; the programs go on"},
    {"x  t  q", "close the program, theme, quit"},
};
static int help_top;

static void draw_help(void)
{
    open_box(66, LEN(help) + 2, titled(I_ASK, "Help"));
    int n = box.h - 2;
    help_top = iclamp(help_top, 0, LEN(help) - n);
    box_bar(box.y + 1, LEN(help), help_top, n);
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
typedef enum { P_TAB, P_LAYOUT, P_FOLDER, P_OWN, P_ACTION, P_APP, P_FILE } PickKind;
typedef struct { PickKind kind; int ref, score; } Pick;

enum { OWN_LOAD = 1, OWN_SAVE, OWN_SAVER, OWN_IDLE, OWN_SHELL, OWN_RUN, OWN_ICONS, OWN_WINDOW, OWN_ACTIONS, OWN_MODULES, OWN_PROGRAMS, OWN_SETTINGS, OWN_PLAY, OWN_NEXT, OWN_PREVIOUS, OWN_PLAYER, OWN_GROUP_NAME, OWN_GROUP_COLOR, OWN_FOLD /* and FOLDS of them */ };

static const struct {
    const char *name, *key;
    /* Whose key it is: IN_DCOS and IN_PROGRAM come after the prefix, and the
     * latter needs a program. OWN has none, and press is OWN_*. */
    enum { IN_FILES, IN_DCOS, IN_PROGRAM, OWN } where;
    int press;
    const char *icon;
} actions[] = {
    {"New folder", "n", IN_FILES, 'n', I_FOLDER},
    {"New file", "N", IN_FILES, 'N', I_FILE},
    {"Count how much there is in the folders", "z", IN_FILES, 'z', I_DISK},
    {"Rename", "R", IN_FILES, 'R', I_EDIT},
    {"Copy", "c", IN_FILES, 'c', I_COPY},
    {"Cut", "x", IN_FILES, 'x', I_CUT},
    {"Paste", "v", IN_FILES, 'v', I_PASTE},
    {"Move to the trash", "d", IN_FILES, 'd', I_TRASH},
    {"Undo", "u", IN_FILES, 'u', I_UNDO},
    {"Edit as text", "e", IN_FILES, 'e', I_EDIT},
    {"Open with another program", "o", IN_FILES, 'o', I_START},
    {"Filter the list", "/", IN_FILES, '/', I_FILTER},
    {"Find text in the files", "F", IN_FILES, 'F', I_SEARCH},
    {"Only the files that git says have changed", "M", IN_FILES, 'M', I_CHANGES},
    {"Stage: to the next commit", "+", IN_FILES, '+', I_PLUS},
    {"Unstage: not to the next commit", "-", IN_FILES, '-', I_CLOSE},
    {"Name of the file to the shell", "i", IN_FILES, 'i', I_SHELL},
    {"Copy the path", "y", IN_FILES, 'y', I_COPY},
    {"Back to the folder before this one", "[", IN_FILES, '[', I_LEFT},
    {"Forward to the folder after this one", "]", IN_FILES, ']', I_RIGHT},
    {"Show or hide hidden files", ".", IN_FILES, '.', I_HIDDEN},
    {"Change the order", "s", IN_FILES, 's', I_SORT},
    {"Shell to the folder of the cursor", "g", IN_FILES, 'g', I_SHELL},
    {"Changes or the whole file in the preview", "m", IN_FILES, 'm', I_CHANGES},
    {"Turn the marks around", "*", IN_FILES, '*', I_CHECK},
    {"Read the folder again", "r", IN_FILES, 'r', I_AGAIN},
    {"Go home", "~", IN_FILES, '~', I_HOME},
    {"Go to the folder above", "Backspace", IN_FILES, K_BACKSPACE, I_UP},
    {"Shell in this folder", "$", IN_FILES, '$', I_SHELL},
    {"Theme", "t", IN_FILES, 't', I_THEME},
    {"Settings", ",", IN_FILES, ',', I_SETTINGS},
    {"Settings: edit the file as text", "", OWN, OWN_SETTINGS, I_SETTINGS},
    {"Your own actions: edit the file", "", OWN, OWN_ACTIONS, I_SETTINGS},
    {"Your own modules on the panel: edit the file", "", OWN, OWN_MODULES, I_MODULE},
    {"Custom programs: start, add, remove", "", OWN, OWN_PROGRAMS, I_START},
    {"Bookmark this folder, or not", "b", IN_FILES, 'b', I_BOOKMARK},
    {"Save the layout: this folder and its programs", "", OWN, OWN_SAVE, I_SAVE},
    {"Show or hide the load", "", OWN, OWN_LOAD, I_LOAD},
    {"Files follow cd in the shell, or not", "", OWN, OWN_SHELL, I_SWAP},
    {"Run this file without asking, or ask again", "", OWN, OWN_RUN, I_PLAY},
    {"Icons, or not: they need a Nerd Font", "", OWN, OWN_ICONS, I_PICTURE},
    {"Screensaver now", "", OWN, OWN_SAVER, I_QUIET},
    {"Screensaver after 10 minutes, or never", "", OWN, OWN_IDLE, I_QUIET},
    {"Help", "?", IN_FILES, '?', I_ASK},
    {"Shell on this tab, or on a new one if this is full", "Enter", IN_DCOS, K_ENTER, I_SHELL},
    {"Detach: leave everything running", "d", IN_DCOS, 'd', I_DETACH},
    {"Layouts: list them", "L", IN_DCOS, 'L', I_LAYOUT},
    {"Sessions: go to another one, or make a new one", "S", IN_DCOS, 'S', I_WINDOW},
    {"Update: take the new version of dcos into use, and the programs go on", "U", IN_DCOS, 'U', I_AGAIN},
    {"Quit", "q", IN_DCOS, 'q', I_ENDED},
    {"Preview of the file", "0", IN_FILES, '0', I_VIEW},
    {"Files: open or close them", "f", IN_DCOS, 'f', I_FILES},
    {"Panel: move or hide it", "i", IN_DCOS, 'i', I_LOAD},
    {"Panel: fold or open the system", "", OWN, OWN_FOLD + FOLD_SYSTEM, I_LOAD},
    {"Panel: fold or open dcdocker", "", OWN, OWN_FOLD + FOLD_DOCKER, I_DOCKER},
    {"Panel: fold or open dcboard", "", OWN, OWN_FOLD + FOLD_TASK, I_TASK},
    {"Panel: fold or open dczen", "", OWN, OWN_FOLD + FOLD_ZEN, I_ZEN},
    {"Panel: fold or open dcfolio", "", OWN, OWN_FOLD + FOLD_FOLIO, I_COINS},
    {"Panel: fold or open dcwar", "", OWN, OWN_FOLD + FOLD_WAR, I_WAR},
    {"Panel: fold or open dcrss", "", OWN, OWN_FOLD + FOLD_RSS, I_RSS},
    {"Panel: fold or open the song", "", OWN, OWN_FOLD + FOLD_SONG, I_SONG},
    {"Panel: fold or open the programs", "", OWN, OWN_FOLD + FOLD_PROGRAMS, I_LAYOUT},
    {"Files as a tab, in a window, or always at the left side", "", OWN, OWN_WINDOW, I_WINDOW},
    {"Song: play or pause", "", OWN, OWN_PLAY, I_PLAY},
    {"Song: the next one", "", OWN, OWN_NEXT, I_NEXT},
    {"Song: the previous one", "", OWN, OWN_PREVIOUS, I_PREVIOUS},
    {"Song: that of another player, when several dcamps play", "", OWN, OWN_PLAYER, I_SONG},
    {"All programs at a glance", "w", IN_PROGRAM, 'w', I_LAYOUT},
    {"Zoom the program", "z", IN_PROGRAM, 'z', I_ZOOM},
    {"Divide the tab: a shell below", "s", IN_PROGRAM, 's', I_HEIGHT},
    {"Divide the tab: a shell at the right side", "v", IN_PROGRAM, 'v', I_SPLIT},
    {"Program to a tab of its own, or to the tab before", "b", IN_PROGRAM, 'b', I_DETACH},
    {"Turn the tab: side by side, or one above the other", "M", IN_PROGRAM, 'M', I_SWAP},
    {"Move programs and tabs with the arrows", "m", IN_PROGRAM, 'm', I_MOVE},
    {"Group of the tab", "g", IN_PROGRAM, 'g', I_FOLDER},
    {"Group: fold or open it", "G", IN_PROGRAM, 'G', I_FOLDER},
    {"Group: another name", "", OWN, OWN_GROUP_NAME, I_EDIT},
    {"Group: another color", "", OWN, OWN_GROUP_COLOR, I_THEME},
    {"Borders of the programs: frames, lines or bars", "B", IN_DCOS, 'B', I_WINDOW},
    {"Next program on the tab", "o", IN_PROGRAM, 'o', I_SWAP},
    {"Earlier command of the shell", "[", IN_PROGRAM, '[', I_HISTORY},
    {"Copy what the command wrote", "y", IN_PROGRAM, 'y', I_COPY},
    {"Find in what the program has written", "/", IN_PROGRAM, '/', I_SEARCH},
    {"Choose text to copy", "c", IN_PROGRAM, 'c', I_CHECK},
    {"Paste what was copied last in dcos", "P", IN_PROGRAM, 'P', I_PASTE},
    {"Name the tab", "r", IN_PROGRAM, 'r', I_EDIT},
    {"Replace the program with another one", "A", IN_PROGRAM, 'A', I_SWAP},
    {"Close the program", "x", IN_PROGRAM, 'x', I_CLOSE},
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
static void (*refused)(void); /* or NULL */

/* On the last line, where there is no need for it when the panel tells it. */
static bool load_shown(void) { return show_load && W >= WIDE && !panel_seen() && term_attached(); }
static bool load_read_now(void) { return load_shown() || (panel_seen() && term_attached()); }
static bool song_on_panel(void) { return panel_seen() && panel_has(PART_SONG); }
static bool task_on_panel(void) { return panel_seen() && panel_has(PART_TASK); }
static bool zen_on_panel(void) { return panel_seen() && panel_has(PART_ZEN); }
static bool folio_on_panel(void) { return panel_seen() && panel_has(PART_FOLIO); }
static bool war_on_panel(void) { return panel_seen() && panel_has(PART_WAR); }
static bool rss_on_panel(void) { return panel_seen() && panel_has(PART_RSS); }
static bool docker_on_panel(void) { return panel_seen() && panel_has(PART_DOCKER); }

/* The last two minutes of the load, each step the mean of some readings. */
enum { STEPS = 8, READINGS = 7 };
static struct { int step[STEPS], sum, n; } past[2]; /* step: per cent + 1, or 0 when it is not known */

static void remember_load(void)
{
    for (int i = 0; i < 2; i++) {
        int v = i ? load.mem : load.cpu;
        if (v < 0)
            continue;
        if (past[i].n == READINGS || !past[i].n) {
            memmove(past[i].step, past[i].step + 1, sizeof past[i].step - sizeof past[i].step[0]);
            past[i].sum = past[i].n = 0;
        }
        past[i].sum += v;
        past[i].step[STEPS - 1] = past[i].sum / ++past[i].n + 1;
    }
}

static int load_role(int v, int usual) { return v >= 95 ? DK_BAD : v >= 80 ? DK_WARN : usual; }

static void draw_past(int x, int y, int i)
{
    for (int k = 0; k < STEPS; k++) {
        int v = past[i].step[k] - 1;
        char bar[4] = "\u2581";
        bar[2] = (char)(bar[2] + iclamp(v * 8 / 100, 0, 7));
        scr_text(x + k, y, 1, scr_style(v < 0 ? DK_LINE : load_role(v, i ? DK_ACCENT2 : DK_ACCENT), DK_PANEL, 0), bar);
    }
}

/* How much of a processor each program uses, with what it has started. */
static void read_programs(uint64_t t)
{
    static uint64_t was;
    pid_t of[LEN(panes)];
    double used[LEN(panes)], took = (double)(t - was) / 1000, most = 1000.0 * (double)sysconf(_SC_NPROCESSORS_ONLN);
    if (!side_panel() || !panel_has(PART_PROGRAMS))
        return;
    for (int i = 0; i < npanes; i++)
        of[i] = panes[i]->pid ? panes[i]->pid : -1;
    sessions_read(of, used, NULL, npanes);
    for (int i = 0; i < npanes; i++) {
        Pane *p = panes[i];
        double v = took > 0 ? (used[i] - p->used) * 1000 / took : 0;
        p->cpu = !p->used_known ? -1 : v <= 0 ? 0 : (int)((v < most ? v : most) + 0.5);
        p->used = used[i];
        p->used_known = true;
    }
    was = t;
}

static struct { int battery, disk; bool charging; char clock[8], date[16]; uint64_t at; Net net; } meters = {.battery = -1, .disk = -1, .net = {-1, -1}};

/* What the last line tells with icons besides the load. True if it has changed. */
static bool read_meters(uint64_t t)
{
    static char of[PATH_SIZE];
    char clock[8];
    time_t now = time(NULL);
    struct tm tm;
    strftime(clock, sizeof clock, "%H:%M", localtime_r(&now, &tm));
    strftime(meters.date, sizeof meters.date, "%a %e %b", &tm);
    bool changed = strcmp(clock, meters.clock) != 0;
    memcpy(meters.clock, clock, sizeof clock);
    if (t < meters.at && strcmp(of, files.dir) == 0)
        return changed;
    int battery = meters.battery, disk = meters.disk;
    bool charging = meters.charging;
    meters.at = t + 30000;
    snprintf(of, sizeof of, "%s", files.dir);
    meters.battery = battery_read(&meters.charging);
    meters.disk = disk_read(files.dir);
    return changed || battery != meters.battery || disk != meters.disk || charging != meters.charging;
}

static int draw_meters(int y, bool more)
{
    enum { CLOCK, BATTERY, MEMORY, CPU, DISK, METERS }; /* from the right */
    struct { const char *icon; char text[16]; int hue, role, w; } it[METERS] = {{0}};
    int graph = more && W >= 100 ? STEPS + 1 : 0, all = 0;
    for (int i = MEMORY; i <= CPU; i++) {
        int v = i == CPU ? load.cpu : load.mem;
        it[i].icon = i == CPU ? I_CPU : I_MEMORY;
        it[i].hue = i == CPU ? DK_ACCENT : DK_ACCENT2;
        it[i].role = load_role(v, DK_TEXT);
        snprintf(it[i].text, sizeof it[i].text, v < 0 ? "   -" : "%3d%%", v);
        all += it[i].w = 8 + graph;
    }
    static const int extra[] = {CLOCK, BATTERY, DISK}; /* the most useful first */
    for (int k = 0; more && k < LEN(extra); k++) {
        int i = extra[k];
        if (i == CLOCK) {
            it[i].icon = I_CLOCK;
            it[i].hue = DK_DIM;
            it[i].role = DK_TEXT;
            snprintf(it[i].text, sizeof it[i].text, "%s", meters.clock);
        } else if (i == BATTERY && meters.battery >= 0) {
            bool low = !meters.charging && meters.battery <= 20;
            it[i].icon = meters.charging ? I_BOLT : icon_battery(meters.battery);
            it[i].role = low ? meters.battery <= 10 ? DK_BAD : DK_WARN : DK_TEXT;
            it[i].hue = low ? it[i].role : DK_GOOD;
            snprintf(it[i].text, sizeof it[i].text, "%d%%", meters.battery);
        } else if (i == DISK && meters.disk >= 0) {
            it[i].icon = I_DISK;
            it[i].role = meters.disk >= 95 ? DK_BAD : meters.disk >= 90 ? DK_WARN : DK_TEXT;
            it[i].hue = DK_S8;
            snprintf(it[i].text, sizeof it[i].text, "%d%%", meters.disk);
        }
        int w = (int)strlen(it[i].text) + 4;
        if (!it[i].text[0] || all + w > W - 70)
            continue;
        all += it[i].w = w;
    }
    for (int i = 0, x = W; i < METERS; i++) {
        if (!it[i].w)
            continue;
        x -= it[i].w;
        int at = x + 1;
        scr_text(at, y, 1, scr_style(it[i].hue, DK_PANEL, 0), it[i].icon);
        at += 2;
        if (graph && (i == CPU || i == MEMORY)) {
            draw_past(at, y, i == MEMORY);
            at += graph;
        }
        scr_text(at, y, 7, scr_style(it[i].role, DK_PANEL, 0), it[i].text);
    }
    return all + 1;
}

/* At the right end of the last line. Returns the columns it took. */
static int draw_load(int y, bool graphs)
{
    if (load_shown() && icons_on())
        return draw_meters(y, graphs);
    int graph = graphs && W >= 100 && !ascii_only ? STEPS + 1 : 0;
    char t[16];
    int v[2] = {load.cpu, load.mem}, x = W - 20 - 2 * graph;
    if (!load_shown())
        return 0;
    for (int i = 0; i < 2; i++, x += 10 + graph) {
        if (graph)
            draw_past(x + 4, y, i);
        scr_text(x, y, 3, scr_style(DK_DIM, DK_PANEL, 0), i ? "MEM" : "CPU");
        if (v[i] < 0)
            snprintf(t, sizeof t, "   -");
        else
            snprintf(t, sizeof t, "%3d%%", v[i]);
        scr_text(x + 4 + graph, y, 4, scr_style(load_role(v[i], DK_TEXT), DK_PANEL, 0), t);
    }
    return 21 + 2 * graph;
}

/* To the left of x. Returns the columns it took. */
static int draw_song(int y, int x, int most)
{
    int sign = ascii_only ? 0 : 2, w = imin(scr_width(song_now()), most - sign - 2);
    if (!song_now()[0] || !show_song || song_on_panel() || w < 8 || x < w + 30)
        return 0;
    x -= w + 2;
    if (sign)
        scr_text(x - sign, y, 1, scr_style(DK_ACCENT2, DK_PANEL, 0), icon_or(I_SONG, "\u266a"));
    scr_text(x, y, w, scr_style(DK_DIM, DK_PANEL, 0), song_now());
    return w + sign + 2;
}

static Hint answers[4]; /* to a question */
static int nanswers;
static void (*answered)(int key); /* one of the others than y and n */
static int answers_x;   /* where they are, for the mouse */

static int answer_width(int i) { return scr_width(answers[i].key) + 1 + scr_width(answers[i].text) + 2; }

/* An icon before what the last line says. Returns the column after it. */
static int lead(int y, const char *icon, int role)
{
    return icons_on() ? 2 + scr_text(1, y, 1, scr_style(role, DK_PANEL, 0), icon) : 1;
}

/* What can be done with the files now. */
static int files_hints(Hint *h, int marked)
{
    int n = 0;
    const Entry *e = files_current(&files);
    bool git = git_branch()[0];
    char path[PATH_SIZE];
    if (marked) {
        h[n++] = (Hint){"c", "copy"};
        h[n++] = (Hint){"x", "cut"};
        h[n++] = (Hint){"d", "trash"};
        h[n++] = (Hint){"R", "rename"};
        h[n++] = (Hint){"i", "to the shell"};
        if (git)
            h[n++] = (Hint){"+", "stage"};
        h[n++] = (Hint){"Esc", "unmark"};
        h[n++] = (Hint){"y", "copy the paths"};
        return n;
    }
    h[n++] = (Hint){"Enter", e && !e->dir && !e->line && current_path(path, sizeof path) && can_run(path) ? "run" : "open"};
    if (files.filter[0])
        h[n++] = (Hint){"Esc", "show all"};
    if (nclip)
        h[n++] = (Hint){"v", "paste"};
    if (files.flat && listing == CHANGED_FILES) {
        h[n++] = (Hint){"+", "stage"};
        h[n++] = (Hint){"-", "unstage"};
        h[n++] = (Hint){"m", diffs ? "whole file" : "changes"};
        h[n++] = (Hint){"J K", "scroll"};
        h[n++] = (Hint){"Esc", "all files"};
    } else if (files.flat) {
        h[n++] = (Hint){"J K", "scroll"};
        h[n++] = (Hint){"F", "find again"};
        h[n++] = (Hint){"Esc", "all files"};
    }
    h[n++] = (Hint){"Space", "mark"};
    h[n++] = (Hint){":", "find"};
    h[n++] = (Hint){"?", "help"};
    if (files.flat)
        return n;
    if (nundo)
        h[n++] = (Hint){"u", "undo"};
    if (git)
        h[n++] = (Hint){"M", "changed"};
    h[n++] = (Hint){"F", "text"};
    h[n++] = (Hint){"/", "filter"};
    h[n++] = (Hint){"a", "programs"};
    if (npanes)
        h[n++] = (Hint){"Tab", "program"};
    return n;
}

/* "3 marked, 2.4 M" */
static void marked_text(char *out, size_t size, int marked)
{
    uint64_t sum = 0;
    bool more = false;
    const char *last = "";
    char bytes[16];
    for (int i = 0; i < files.n; i++) {
        const Entry *e = &files.all[i];
        if (!e->marked || e->gone || files_marked_above(&files, e) || (e->line && strcmp(last, e->name) == 0))
            continue;
        last = e->name;
        sum += e->dir ? e->sum : e->size;
        more |= e->dir && e->counted != COUNTED;
    }
    size_text(bytes, sum);
    if (more && !sum)
        snprintf(out, size, "%d marked", marked);
    else
        snprintf(out, size, "%d marked, %s%s", marked, bytes, more ? " and folders" : "");
}

static int tile_at(int x, int y);
static void group_done(const char *text);
static Span told_version; /* on the last line when another one is installed: a click takes it into use */
static Span told_question; /* on the last line when a script asks: a click opens it */
static const char *question_asked(void); /* the one that waits for an answer, or NULL */
static Span told_zoom;    /* on the last line when a program has the whole window: a click gives it back */

/* On the last line: that the program has the whole window, and how many of its tab are not seen.
 * As much is told as there is room for. Returns the columns it took. */
static int draw_zoom(int x, int y, int w)
{
    int hidden = tab_panes(&tab_list[cur_tab], NULL) - 1, badge = 6;
    char text[2][48] = {"", ""};
    if (w < badge)
        return 0;
    if (hidden > 0) {
        snprintf(text[0], sizeof text[0], " %d hidden, z brings %s back", hidden, hidden > 1 ? "them" : "it");
        snprintf(text[1], sizeof text[1], " %d hidden", hidden);
    }
    scr_text(x, y, badge, moved_style(), " ZOOM ");
    for (int i = 0; i < 2; i++)
        if (badge + scr_width(text[i]) <= w) {
            badge += scr_text(x + badge, y, w - badge, scr_style(DK_WARN, DK_PANEL, 0), text[i]);
            break;
        }
    told_zoom = (Span){x, badge};
    return badge;
}

static void draw_status(void)
{
    const Hint after[] = {{"f", "files"}, {"i", "panel"}, {"w", "all"}, {"z", zoom ? "unzoom" : "zoom"}, {"a", "programs"}, {":", "find"}, {"1-9", "choose"},
                                 {"s", "split"}, {"x", "close"}, {"d", "detach"}, {"?", "help"}, {"q", "quit"}, {"o", "other"}, {"/", "text"}, {"c", "copy"}, {"r", "name"}, {"<>+-", "borders"},
                                 {"Esc", "back"}};
    char t[300];
    int y = H - 1;
    told_version.w = told_zoom.w = told_question.w = 0;
    scr_fill(0, y, W, 1, scr_style(DK_TEXT, DK_PANEL, 0));
    /* What there is to say needs the room more than the graphs do. */
    int width = W - draw_load(y, mode != M_PROMPT && mode != M_CONFIRM && !prefixed && !message[0] && !job_running());
    if (mode == M_PROMPT) {
        int x = lead(y, I_EDIT, DK_ACCENT);
        x += scr_text(x, y, width / 2, scr_style(DK_ACCENT, DK_PANEL, VA_BOLD), prompt.label) + 1;
        char before[NAME_MAX + 1];
        snprintf(before, sizeof before, "%.*s", (int)prompt.at, prompt.text);
        int bw = scr_tail(x, y, width - x - 10, scr_style(DK_TEXT, DK_PANEL, 0), before);
        scr_text(x + bw, y, width - x - bw - 1, scr_style(DK_TEXT, DK_PANEL, 0), prompt.text + prompt.at);
        if (prompt.done == group_done) { /* this one is easy to take for the name of the tab */
            char about[100];
            snprintf(about, sizeof about, "A group is for many tabs. %s r names only this one", prefix_name);
            int at = width - scr_width(about) - 1;
            if (at > x + bw + scr_width(prompt.text + prompt.at) + 2)
                scr_text(at, y, width - at, scr_style(DK_DIM, DK_PANEL, 0), about);
        }
        scr_cursor(x + bw, y, true);
        return;
    }
    if (mode == M_CONFIRM) {
        int x = lead(y, I_ASK, DK_WARN), need = x;
        for (int i = 0; i < nanswers; i++)
            need += answer_width(i);
        x += scr_text(x, y, imax(width - need - 2, 1), scr_style(DK_WARN, DK_PANEL, VA_BOLD), prompt.label) + 2;
        answers_x = x;
        draw_hints(x, y, width - x, answers, nanswers);
        return;
    }
    if (carry.on) {
        char to[140];
        if (glancing()) {
            int i = tile_at(carry.x, carry.y);
            if (i < 0 || i == tab_index(carry.p))
                snprintf(to, sizeof to, "Take it to the place of another tab");
            else
                snprintf(to, sizeof to, "Release: to the place of tab %d%s%s", i + 1, tab_list[i].group ? ", in the group " : "", groups[tab_list[i].group].name);
        } else if (carry.tab) {
            snprintf(to, sizeof to, "The tab goes with the mouse. Release it where it is good");
        } else {
            Drop d = drop_at(carry.x, carry.y);
            if (d.to == SWAPPED)
                snprintf(to, sizeof to, "Release: %s and %s change places", called(carry.p), called(d.with));
            else if (d.to == TO_TAB)
                snprintf(to, sizeof to, "Release: to tab %d, %s", d.tab + 1, tab_name(&tab_list[d.tab]));
            else if (d.to == OWN_TAB)
                snprintf(to, sizeof to, "Release: to a tab of its own");
            else
                snprintf(to, sizeof to, "Take %s onto another program, onto a tab, or beside the tabs", called(carry.p));
        }
        scr_text(lead(y, I_MOVE, DK_WARN), y, width - 4, scr_style(DK_WARN, DK_PANEL, VA_BOLD), to);
        return;
    }
    if (mode == M_MOVE) {
        int x = 1 + scr_text(1, y, 6, moved_style(), " MOVE ") + 1;
        if (message[0]) {
            scr_text(x, y, width - x - 1, scr_style(message_bad ? DK_BAD : DK_GOOD, DK_PANEL, 0), message);
            return;
        }
        draw_hints(x, y, width - x - 1, (Hint[]){{"arrows", "swap"}, {"1-9", "to a tab"}, {"n", "own tab"}, {"<>", "the tab"}, {"Enter", "done"}, {"Esc", "undo"},
                                                 {"o", "another"}, {"M", "turn"}, {"{}", "the group"}}, 9);
        return;
    }
    if (mode == M_PANEL) {
        int x = 1 + scr_text(1, y, 7, moved_style(), " PANEL ") + 1;
        if (message[0])
            scr_text(x, y, width - x - 1, scr_style(message_bad ? DK_BAD : DK_GOOD, DK_PANEL, 0), message);
        else
            draw_hints(x, y, width - x - 1, (Hint[]){{"arrows", panel == NOWHERE ? "bring it there" : "where it goes"}, {"the same again", panel == NOWHERE ? "shows it" : "hides it"}, {"Enter", "done"}, {"Esc", "undo"}}, 4);
        return;
    }
    if (mode == M_GLANCE && !message[0]) {
        draw_hints(1, y, width - 2, (Hint[]){{"Arrows", "choose"}, {"Enter", "open"}, {"Esc", "back"}, {"m", "move"}, {"g", "group"}, {"<>", "order"}, {"x", "close"}, {"r", "name"}}, 8);
        return;
    }
    if (prefixed && npanes && !viewing && pane()->block) {
        draw_hints(1, y, width - 2, (Hint[]){{"[", "earlier"}, {"]", "later"}, {"y", "copy what it wrote"}, {"Esc", "back"}}, 4);
        return;
    }
    if (prefixed) {
        draw_hints(1, y, width - 2, after, LEN(after));
        return;
    }
    if (reading.p && !message[0]) {
        if (reading.marking)
            draw_hints(1, y, width - 2, (Hint[]){{"y", "copy"}, {"arrows w b", "move"}, {"V", "whole lines"}, {"r", "block"}, {"Esc", "unmark"}}, 5);
        else
            draw_hints(1, y, width - 2, (Hint[]){{"Space", "mark"}, {"/", "find"}, {"n N", "earlier, later"}, {"y", "copy the line"},
                                                 {"arrows w b g G", "move"}, {"Esc", "back"}}, 6);
        return;
    }
    if (song_on_panel() && !glancing())
        width -= panel_volume(width, y);
    const Job *j = job_running();
    if (j) {
        char size[16];
        size_text(size, j->bytes);
        snprintf(t, sizeof t, "Working: %d of %d, %s copied. Ctrl+C stops", j->done + j->failed, j->n, size);
        int x = lead(y, I_COPY, DK_WARN);
        scr_text(x, y, width - x - 1, scr_style(DK_WARN, DK_PANEL, VA_BOLD), t);
        return;
    }
    if (message[0]) {
        int hue = message_bad ? DK_BAD : DK_GOOD, x = lead(y, message_bad ? I_WARN : I_INFO, hue);
        scr_text(x, y, width - x - 1, scr_style(hue, DK_PANEL, 0), message);
        return;
    }
    if (question_asked()) {
        char how[60];
        int x = lead(y, I_ASK, DK_WARN);
        snprintf(how, sizeof how, "%s Space", prefix_name);
        int need = scr_width(how) + 9, n = imin(scr_width(question_asked()), imax(width - x - need - 3, 0));
        told_question = (Span){0, x + n + 2 + need};
        scr_text(x, y, n, scr_style(DK_WARN, DK_PANEL, VA_BOLD), question_asked());
        x += n + (n ? 2 : 0);
        x += scr_text(x, y, width - x - 1, scr_style(DK_ACCENT, DK_PANEL, VA_BOLD), how) + 1;
        scr_text(x, y, imax(width - x - 1, 0), scr_style(DK_DIM, DK_PANEL, 0), "answers");
        return;
    }
    if (in_program) {
        /* The name is in the middle, or as near to it as what is at the right lets. */
        bool fresh = windowed && welcome[0];
        char other[96];
        int k = snprintf(other, sizeof other, "dcos " VERSION "%s%s", !session_name[0] ? "" : ascii_only ? " - " : " \u00b7 ", session_name);
        if (installed[0])
            snprintf(other + k, sizeof other - (size_t)k, " (%s is installed)", installed);
        const char *name = fresh ? welcome : other;
        int n = scr_width(name), left = 1 + scr_width(prefix_name);
        width -= draw_song(y, width, zoom ? imin(60, width - left - 9) : 60);
        scr_text(1, y, width - 2, scr_style(DK_ACCENT, DK_PANEL, VA_BOLD), prefix_name);
        if (zoom) { /* it matters more than the name, which goes aside or away */
            int room = width - left - 3, with_name = room - n - 2;
            left += 2 + draw_zoom(left + 2, y, with_name >= 6 ? with_name : room) + 1;
        }
        int x = imin(imax((W - n) / 2, zoom ? left + 1 : 0), width - n - 2);
        if (x > left && installed[0] && !fresh)
            told_version = (Span){x, n};
        if (x > left)
            scr_text(x, y, n, scr_style(fresh ? DK_GOOD : installed[0] ? DK_WARN : DK_DIM, DK_PANEL, 0), name);
        return;
    }
    int marked = files_marked(&files);
    if (marked)
        marked_text(t, sizeof t, marked);
    else
        snprintf(t, sizeof t, "%d of %d", files.nv ? files.cur + 1 : 0, files.nv);
    int w = (int)strlen(t);
    width -= draw_song(y, width, W >= 100 ? W / 4 : 0);
    scr_text(width - w - 1, y, w, scr_style(marked ? DK_WARN : DK_DIM, DK_PANEL, 0), t);
    Hint h[20];
    draw_hints(1, y, width - w - 4, h, files_hints(h, marked));
}

/* What can follow the prefix, for one who stops to think. */
enum { GO_TO, ARRANGE, PROGRAMS, TEXT, DCOS, KEY_GROUPS };
static const char *const key_group[KEY_GROUPS] = {"Go to", "Arrange", "Programs", "Text", "dcos"};
static const struct { int group; const char *key, *text; int press; bool program; const char *icon; } after_keys[] = {
    {GO_TO, "Tab", "files or program", K_TAB, true, I_SWAP},
    {GO_TO, "f", "files", 'f', false, I_FILES},
    {GO_TO, "w", "all at a glance", 'w', true, I_LAYOUT},
    {GO_TO, "1-9", "choose a tab", 0, true, I_WINDOW},
    {GO_TO, "n", "the next one", 'n', true, I_RIGHT},
    {GO_TO, "p", "the previous one", 'p', true, I_LEFT},
    {GO_TO, "o", "the next on the tab", 'o', true, I_SWAP},
    {GO_TO, ":", "find anything", ':', false, I_SEARCH},
    {ARRANGE, "s", "divide: one below", 's', true, I_HEIGHT},
    {ARRANGE, "v", "divide: side by side", 'v', true, I_SPLIT},
    {ARRANGE, "z", "whole window", 'z', true, I_ZOOM},
    {ARRANGE, "m", "move programs, tabs", 'm', true, I_MOVE},
    {ARRANGE, "M", "turn: columns, rows", 'M', true, I_SWAP},
    {ARRANGE, "b", "to another tab", 'b', true, I_DETACH},
    {ARRANGE, "< >", "width", 0, true, I_WIDTH},
    {ARRANGE, "+ -", "height", 0, true, I_MOVE},
    {ARRANGE, "r", "name the tab", 'r', true, I_EDIT},
    {ARRANGE, "g", "group of the tab", 'g', true, I_FOLDER},
    {ARRANGE, "G", "fold the group", 'G', true, I_FOLDER},
    {PROGRAMS, "Enter", "new shell", K_ENTER, false, I_SHELL},
    {PROGRAMS, "$", "shell on a new tab", '$', false, I_SHELL},
    {PROGRAMS, "a", "start a program", 'a', false, I_START},
    {PROGRAMS, "A", "replace this one", 'A', true, I_SWAP},
    {PROGRAMS, "x", "close", 'x', true, I_CLOSE},
    {TEXT, "[ ]", "commands of a shell", '[', true, I_HISTORY},
    {TEXT, "y", "copy its output", 'y', true, I_COPY},
    {TEXT, "/", "find in its text", '/', true, I_SEARCH},
    {TEXT, "c", "choose text to copy", 'c', true, I_CHECK},
    {TEXT, "P", "paste the copy", 'P', true, I_PASTE},
    {DCOS, "i", "move the panel", 'i', false, I_LOAD},
    {DCOS, "B", "borders", 'B', false, I_WINDOW},
    {DCOS, "t", "theme", 't', false, I_THEME},
    {DCOS, ",", "settings", ',', false, I_SETTINGS},
    {DCOS, "L", "layouts", 'L', false, I_LAYOUT},
    {DCOS, "S", "sessions", 'S', false, I_WINDOW},
    {DCOS, "U", "update dcos", 'U', false, I_AGAIN},
    {DCOS, "d", "detach", 'd', false, I_DETACH},
    {DCOS, "q", "quit", 'q', false, I_ENDED},
    {DCOS, "?", "help", '?', false, I_ASK},
};
enum { KEY_COLUMNS = 5, KEY_ROWS = LEN(after_keys) + KEY_GROUPS, KEY_NONE = -1, KEY_TITLE = -2 /* and less: of a group */ };
static struct { int x, y, cols, rows, n, of[KEY_COLUMNS][KEY_ROWS]; } keys_box; /* n is 0 when it is not shown */
static int key_width(void) { return icons_on() ? 29 : 27; } /* of a column in it */
static int *line_near(bool column);

static bool thinking(void) { return prefixed && mode == M_MAIN && hint_at && now_ms() >= hint_at; }

/* Would it do something now? The others are dim, but they can be pressed: they tell why not. */
static bool key_works(int i)
{
    const Pane *p = pane();
    if (!p)
        return true;
    const Tab *t = &tab_list[cur_tab];
    int n = tab_panes(t, NULL);
    bool shell = strcmp(p->name, "shell") == 0 && !p->vt->on_alt;
    switch (after_keys[i].key[0]) {
    case 'n': case 'p': return ntabs > 1;
    case 'o': case 'M': return n > 1;
    case 'm': case 'b': return n > 1 || ntabs > 1;
    case 's': return rows() >= ROWS_MIN && tab_can_divide(t, p, false);
    case 'v': return program_span().w >= COLUMNS_MIN && tab_can_divide(t, p, true);
    case '<': return !windowed || !in_program || side_panel() || line_near(true);
    case '+': return line_near(false) != NULL;
    case 'G': return t->group;
    case '[': case 'y': return shell && (p->block || p->vt->prompts > 1);
    case 'P': return ncopied;
    case 'U': return installed[0];
    }
    return true;
}

/* Puts the groups into columns that have so many rows, one below another. Returns how many
 * columns there would be. */
static int key_columns(int high, bool put)
{
    int col = 0, row = 0;
    for (int g = 0; g < KEY_GROUPS; g++) {
        int n = 0;
        for (int i = 0; i < LEN(after_keys); i++)
            n += after_keys[i].group == g && (npanes || !after_keys[i].program);
        if (!n)
            continue;
        if (n + 1 > high)
            return KEY_COLUMNS + 1;
        if (row && row + 1 + n > high)
            col++, row = 0;
        if (put)
            keys_box.of[col][row] = KEY_TITLE - g;
        row++;
        for (int i = 0; i < LEN(after_keys); i++)
            if (after_keys[i].group == g && (npanes || !after_keys[i].program)) {
                if (put)
                    keys_box.of[col][row] = i;
                row++;
            }
    }
    return col + 1;
}

static void draw_after_keys(void)
{
    int n = 0, most = iclamp((W - 2) / key_width(), 1, KEY_COLUMNS), high = 1;
    keys_box.n = 0;
    if (!thinking())
        return;
    for (int i = 0; i < LEN(after_keys); i++)
        n += npanes || !after_keys[i].program;
    for (int c = 0; c < KEY_COLUMNS; c++)
        for (int r = 0; r < KEY_ROWS; r++)
            keys_box.of[c][r] = KEY_NONE;
    while (high < KEY_ROWS && key_columns(high, false) > imin(most, 4))
        high++;
    if (high + 3 <= H) {
        most = key_columns(high, true);
    } else { /* without the groups they need less room */
        high = (n + most - 1) / most;
        if (high + 3 > H)
            return; /* the last line has to do */
        for (int i = 0, k = 0; i < LEN(after_keys); i++)
            if (npanes || !after_keys[i].program) {
                keys_box.of[k / high][k % high] = i;
                k++;
            }
        most = (n + high - 1) / high;
    }
    keys_box.n = n;
    keys_box.cols = most;
    keys_box.rows = high;
    keys_box.x = (W - most * key_width()) / 2;
    keys_box.y = H - 2 - high;
    scr_box(keys_box.x - 1, keys_box.y - 1, most * key_width() + 2, high + 2, titled(I_KEYS, prefix_name));
    for (int c = 0; c < most; c++)
        for (int r = 0; r < high; r++) {
            int x = keys_box.x + c * key_width(), y = keys_box.y + r, i = keys_box.of[c][r], in = icons_on() ? 8 : 6;
            if (i <= KEY_TITLE)
                scr_text(x + in, y, key_width() - in - 1, scr_style(DK_ACCENT2, DK_PANEL, VA_BOLD), key_group[KEY_TITLE - i]);
            if (i < 0)
                continue;
            bool works = key_works(i);
            const char *key = after_keys[i].key;
            scr_text(x + 5 - (int)strlen(key), y, 5, scr_style(works ? DK_ACCENT : DK_DIM, DK_PANEL, works ? VA_BOLD : 0), key);
            if (icons_on())
                scr_text(x + 6, y, 1, scr_style(DK_DIM, DK_PANEL, 0), after_keys[i].icon);
            scr_text(x + in, y, key_width() - in - 1, scr_style(works ? DK_TEXT : DK_DIM, DK_PANEL, 0), after_keys[i].text);
        }
}

/* ---- all programs at a glance ------------------------------------------ */

/* A part of what a program shows, as it is: a picture made smaller could not be
 * read. The cursor is in it, or else it is the beginning. */
static void draw_part(const Pane *p, Area a)
{
    const Vt *v = p->vt;
    int last = v->show_cursor || !v->on_alt ? v->y : 0;
    for (int y = v->y + 1; y < v->rows && !v->on_alt; y++) /* text below it */
        for (int x = 0; x < vt_line(v, y)->n; x++)
            if (vt_line(v, y)->c[x].ch > ' ')
                last = y;
    int first = imax(last - a.h + 1, 0);
    for (int y = 0; y < a.h && first + y < v->rows; y++) {
        const VLine *l = vt_line(v, first + y);
        for (int x = 0; x < a.w && x < l->n; x++)
            scr_cell(a.x + x, a.y + y, &l->c[x]);
    }
}

/* The columns that make the pictures the largest. */
static int glance_cols(void)
{
    int best = 1;
    double most = -1;
    for (int c = 1; c <= ntabs; c++) {
        int r = (ntabs + c - 1) / c;
        double w = (double)(W / c - 2) / W, h = (double)((H - 1) / r - 2) / H, size = w < h ? w : h;
        if (size > most)
            most = size, best = c;
    }
    return best;
}

static Area tile(int i)
{
    int c = glance_cols(), r = (ntabs + c - 1) / c, x = i % c, y = i / c;
    int left = W * x / c, top = (H - 1) * y / r;
    return (Area){left, top, W * (x + 1) / c - left, (H - 1) * (y + 1) / r - top};
}

/* The tab whose picture is there, or -1. */
static int tile_at(int x, int y)
{
    for (int i = 0; i < ntabs; i++) {
        Area a = tile(i);
        if (x >= a.x && x < a.x + a.w && y >= a.y && y < a.y + a.h)
            return i;
    }
    return -1;
}

/* The columns of the names on it: without the number, the state and the cross. */
static int tile_room(int w) { return imax(w - 2 - 3 - 2 - 9 - 3, 1); }

static void draw_glance(void)
{
    int to = carry.on ? tile_at(carry.x, carry.y) : -1;
    tab_close(false); /* here they have lines */
    for (int i = 0; i < ntabs; i++) {
        Tab *t = &tab_list[i];
        Pane *all[TAB_PANES];
        const Pane *p = face(t);
        Area a = tile(i), in = {a.x + 1, a.y + 1, a.w - 2, a.h - 2};
        int n = tab_panes(t, all);
        bool divided = n > 1 && in.w >= 24 && in.h >= 8;
        bool chosen = i == glance;
        bool hot = i == to || (carry.on && t == &tab_list[imax(tab_index(carry.p), 0)]) || (mode == M_MOVE && chosen);
        Style line = scr_style(hot ? DK_WARN : chosen ? DK_ACCENT : t->group ? group_hue(t->group) : DK_LINE, DK_BG, chosen || hot ? VA_BOLD : 0);
        if (divided)
            draw_lines(t, in, mode == M_MOVE && chosen ? moving : NULL, false);
        for (int k = 0; k < n && divided; k++) {
            Area b = tab_block(t, all[k], in);
            draw_name(b.x + 1, b.y, b.w - 1, all[k], NULL, scr_style(all[k]->note ? DK_WARN : DK_DIM, DK_BG, 0), DK_BG, false);
            draw_part(all[k], (Area){b.x, b.y + 1, b.w, b.h - 1});
        }
        if (a.h >= 3 && !divided)
            draw_part(t->last, in);
        if (dimmed && !chosen)
            scr_dim(a.x + 1, a.y + 1, a.w - 2, a.h - 2);
        scr_frame(a.x, a.y, a.w, a.h, line);
        if (divided)
            join_lines(t, in, false);
        Style st = chosen ? scr_selected() : p->note ? scr_style(DK_WARN, DK_BG, VA_BOLD) : scr_style(DK_TEXT, DK_BG, 0);
        if (hot)
            st = moved_style();
        all_named = tile_room(a.w);
        int room = a.w - 2, x = a.x + 1 + draw_name(a.x + 1, a.y, room, p, t, st, chosen || hot ? DK_SEL_BG : DK_BG, true);
        all_named = 0;
        if (chosen && x <= a.x + a.w - 1)
            shape(a.x + 1, a.y, x - a.x - 1, DK_BG);
        /* What it is about: its command, or its file. */
        const char *what = n > 1 ? "" : working(p) ? p->job_name : p->file ? path_base(p->file) : "";
        if (*what && x + 6 < a.x + a.w - 1) {
            scr_text(x, a.y, 1, line, " ");
            x += 1 + scr_text(x + 1, a.y, a.x + a.w - 3 - x, scr_style(DK_DIM, DK_BG, 0), what);
            scr_text(x, a.y, 1, line, " ");
        }
        if (t->group && a.h >= 3 && a.w >= 8) { /* its group on the lower line */
            Style own = scr_style(group_hue(t->group), DK_BG, VA_BOLD);
            int g = a.x + 2, y = a.y + a.h - 1, w = a.w - 5;
            g += scr_text(g, y, 1, own, ascii_only ? "|" : "\u258c");
            g += scr_text(g, y, w, own, groups[t->group].name);
            scr_text(g, y, 1, own, " ");
        }
        for (int k = 0; k < n; k++)
            all[k]->changed = false;
    }
    tab_close(borders == AS_FRAMES);
}

/* ---- the panel --------------------------------------------------------- */

/* Has the tab a name that its programs do not tell? */
static bool named_apart(const Tab *t) { return t->label[0] && tab_panes(t, NULL) > 1; }
static int names_apart(void)
{
    int n = 0;
    for (int i = 0; i < ntabs; i++)
        n += named_apart(&tab_list[i]);
    return n;
}

/* The number and the name of a tab, above its programs. */
static void draw_listed_tab(int i, int x, int y, int w)
{
    const Tab *t = &tab_list[i];
    bool chosen = i == cur_tab;
    char number[16];
    snprintf(number, sizeof number, "%d", i + 1);
    if (t->group)
        scr_text(x, y, 1, scr_style(group_hue(t->group), DK_BG, VA_BOLD), ascii_only ? "|" : "\u258c");
    int at = x + 2 + scr_text(x + 1, y, 2, scr_style(chosen ? DK_ACCENT : DK_DIM, DK_BG, VA_BOLD), number);
    scr_text(at, y, x + w - 1 - at, scr_style(chosen ? DK_BRIGHT : DK_TEXT, DK_BG, chosen ? VA_BOLD : 0), t->label);
}

/* A text with a sign at its end if there is no room for all of it. */
static int text_or_part(int x, int y, int w, Style s, const char *t)
{
    if (scr_width(t) <= w || w < 2)
        return scr_text(x, y, w, s, t);
    int n = scr_text(x, y, w - 1, s, t);
    return n + scr_text(x + n, y, 1, s, ascii_only ? "~" : "\u2026");
}

/* The number, name and what it does, for a list of all. numbered: the first one of a tab has its number. */
static void draw_listed(int i, bool numbered, int x, int y, int w)
{
    const Pane *p = panes[i];
    bool chosen = p == pane(), keys = p->job && p->takes_keys && !p->told;
    char state[48], number[16] = " ", cpu[16], dir[PATH_SIZE];
    int hue = DK_ACCENT, role = state_text(p, state), end = x + w - 1;
    Style st = scr_style(p->note ? DK_WARN : chosen ? DK_BRIGHT : DK_TEXT, chosen ? DK_PANEL : DK_BG, chosen ? VA_BOLD : 0);
    int bg = chosen ? DK_PANEL : DK_BG;
    scr_fill(x, y, w, 1, st);
    int of = tab_index(p);
    if (numbered && (!i || tab_index(panes[i - 1]) != of)) /* the others of a tab are below the first one */
        snprintf(number, sizeof number, "%d", of + 1);
    if (tab_list[of].group) /* the color of its group */
        scr_text(x, y, 1, scr_style(group_hue(tab_list[of].group), bg, VA_BOLD), ascii_only ? "|" : "\u258c");
    int at = x + 1 + scr_text(x + 1, y, 2, scr_style(chosen ? DK_ACCENT : DK_DIM, bg, VA_BOLD), number) + 1;
    if (icons_on())
        at += scr_text(at, y, 1, scr_style(hue, bg, 0), pane_icon(p, &hue)) + 1;
    /* The tab tells the name alone. */
    const char *what = keys || working(p) ? p->job_name : p->file ? path_base(p->file) : "";
    if (!*what && strcmp(p->name, "shell") == 0)
        what = subject(p, dir, sizeof dir);
    /* The names go before a load that is next to nothing. */
    int names = scr_width(called(p)) + (*what ? 1 + scr_width(what) : 0);
    if (p->cpu >= 0 && p->pid && (p->cpu >= 10 || at + names + 5 + scr_width(state) <= end)) {
        int n = p->cpu && p->cpu < 100 ? snprintf(cpu, sizeof cpu, " %d.%d%%", p->cpu / 10, p->cpu % 10)
                                       : snprintf(cpu, sizeof cpu, " %3d%%", (p->cpu + 5) / 10);
        end -= n;
        scr_text(end, y, n, scr_style(p->cpu >= 800 ? DK_WARN : p->cpu ? DK_TEXT : DK_DIM, bg, 0), cpu);
    }
    int room = end;
    end -= imin(scr_width(state), w / 2);
    scr_text(end, y, room - end, scr_style(role, bg, 0), state);
    at += text_or_part(at, y, end - at, st, called(p)) + 1;
    if (end - at >= 3)
        text_or_part(at, y, end - at, scr_style(DK_DIM, bg, 0), what);
}

/* A line of the list. A tab is told as MAX_PANES and more. */
static int draw_line(int line, bool names, int x, int y, int w)
{
    for (int i = 0; i < npanes; i++) {
        int of = tab_index(panes[i]);
        bool apart = names && named_apart(&tab_list[of]);
        if (apart && (!i || tab_index(panes[i - 1]) != of) && !line--) {
            draw_listed_tab(of, x, y, w);
            return MAX_PANES + of;
        }
        if (!line--) {
            draw_listed(i, !apart, x, y, w);
            return i;
        }
    }
    return 0;
}

static int place_x; /* where the folder is told on the first line */

/* The date, the time, the branch and the folder at the right end of the first line, as many of
 * them as there is room for. */
static void draw_place(void)
{
    bool left = !windowed && left_panel(); /* then it is above the panel there */
    int end = left ? left_panel() : W, x = end - 1, from = windowed ? tabs_end + 2 : left ? 1 : W - right_panel(), bg = DK_PANEL;
    char path[PATH_SIZE];
    path_short(path, sizeof path, files.dir);
    const char *branch = windowed ? branch_text() : "";
    int bw = scr_width(branch), pw = imin(scr_width(path), 40);
    place_x = W;
    if (left)
        scr_fill(0, 0, end + 1, 1, scr_style(DK_TEXT, bg, 0));
    else if (right_panel())
        scr_fill(imax(from, W - right_panel() - 1), 0, W, 1, scr_style(DK_TEXT, bg, 0));
    if (panel_seen() && x - 5 >= from) {
        x -= 5;
        scr_text(x, 0, 5, scr_style(DK_TEXT, bg, 0), meters.clock);
        /* The date is left out before the branch and the folder are. */
        int dw = scr_width(meters.date), others = windowed ? (bw ? bw + 2 : 0) + imin(pw, 12) + 2 : 0;
        if (x - dw - 1 - others >= from) {
            x -= dw + 1;
            scr_text(x, 0, dw, scr_style(DK_DIM, bg, 0), meters.date);
        }
        x -= 2;
    }
    if (!windowed || files_alone()) /* the files have it above them */
        return;
    if (bw && x - bw >= from) {
        x -= bw;
        scr_text(x, 0, bw, scr_style(DK_ACCENT2, bg, 0), branch);
        x -= 2;
    }
    if (x - from >= imin(pw, 12)) {
        pw = imin(pw, x - from);
        x -= pw;
        scr_tail(x, 0, pw, scr_style(DK_DIM, bg, 0), path);
        place_x = x;
    }
}

static void draw_panel(void)
{
    int w = side_panel();
    bool left = left_panel() > 0;
    Facts f = {load, meters.net, meters.battery, meters.disk, meters.charging};
    if (!alone() || in_program)
        draw_place();
    panel_forget();
    panel_visualizer(visualizer);
    panel_busiest(docker_top);
    panel_coins(folio_top);
    panel_headlines(rss_top);
    if (w) {
        bool many = both() && !files_alone() && (windowed || !left); /* they are right beside it */
        int border = left ? w : W - w - 1;
        if (edges() == AS_LINES || (edges() == AS_BARS && !many)) /* bars tell where they end */
            scr_vline(border, 1, rows(), scr_style(DK_LINE, DK_BG, 0));
        panel_side(left ? edges() == AS_FRAMES : W - w, 1, w, rows(), &f, &(Programs){npanes, names_apart(), draw_line}, edges(), many);
    } else if (panel_seen()) {
        panel_low(top_panel() ? 1 : end_row(), W, &f, edges(), top_panel() && top_closed());
        if (edges() == AS_LINES && (!windowed ? !alone() : files_alone() && view_area().w) && (!top_panel() || top_closed())) /* the line beside the files */
            scr_meet(files_area().x + files_area().w, top_panel() ? first_row() - 1 : end_row(), top_panel() ? MEET_DOWN : MEET_UP);
    }
}

/* As much of the text as fits on a line of w columns, whole words if it can be.
 * Returns the rest. */
static const char *one_line(const char *s, int w, char *out, size_t size)
{
    size_t n = strlen(s), i = 0, word = 0;
    uint32_t cp;
    for (int used = 0; i < n && i + 5 < size;) {
        size_t k = (size_t)utf8_decode(s + i, n - i, &cp);
        if (s[i] == ' ')
            word = i;
        used += vt_width(cp);
        if (used > w)
            break;
        i += k;
    }
    if (i < n && word)
        i = word;
    snprintf(out, size, "%.*s", (int)i, s);
    return s + i + strspn(s + i, " ");
}

static void draw_cards(void)
{
    Span s = glancing() ? (Span){0, W} : program_span();
    uint64_t t = now_ms();
    int y = glancing() ? 1 : first_row();
    for (int i = 0; i < ncards; i++) {
        Card *c = &cards[i];
        char line[CARD_LINES][400], head[60], when[16];
        const char *rest = c->text;
        struct tm tm;
        int n = 0, w = iclamp(scr_width(c->text) + 4, 34, imin(64, s.w - 4));
        while (*rest && n < CARD_LINES)
            rest = one_line(rest, w - 4, line[n++], sizeof line[0]);
        c->w = 0;
        if (y + n + 2 > H - 1)
            continue;
        c->x = s.x + s.w - w - 2;
        c->y = y;
        c->w = w;
        c->h = n + 2;
        y += c->h;
        /* It blinks twice when it comes. */
        uint64_t age = t - c->born;
        Style edge = scr_style(c->role, DK_PANEL, 0), top = scr_style(c->role, DK_PANEL, VA_BOLD | VA_REVERSE);
        Style in = age < 3 * BLINK && age / BLINK != 1 ? top : scr_style(DK_BRIGHT, DK_PANEL, VA_BOLD);
        scr_fill(c->x, c->y, w, c->h, edge); /* no shadow: beside it are the marks of commands */
        scr_frame(c->x, c->y, w, c->h, edge);
        scr_fill(c->x, c->y, w, 1, top);
        strftime(when, sizeof when, "%H:%M", localtime_r(&c->at, &tm));
        snprintf(head, sizeof head, "%s %s", icon_or(c->icon, c->role == DK_GOOD ? "*" : "!"), c->title);
        int used = scr_text(c->x + 2, c->y, w - 14, top, head);
        if (c->times > 1) {
            snprintf(head, sizeof head, ascii_only ? "x%d" : "\u00d7%d", c->times);
            scr_text(c->x + 3 + used, c->y, w - 15 - used, top, head);
        }
        scr_text(c->x + w - 10, c->y, 5, top, when);
        scr_text(c->x + w - 3, c->y, 1, top, icon_or(I_CLOSE, ascii_only ? "x" : "×"));
        scr_fill(c->x + 1, c->y + 1, w - 2, n, in);
        for (int k = 0; k < n; k++)
            scr_text(c->x + 2, c->y + 1 + k, w - 4, in, line[k]);
        if (*rest)
            scr_text(c->x + w - 3, c->y + n, 1, in, ascii_only ? ">" : "…");
        if (c->p)
            scr_text(c->x + 2, c->y + n + 1, w - 4, edge, " a click goes there ");
        scr_no_cursor(c->x, c->y, w, c->h);
    }
}

static void look_after_film(void);

static void draw(void)
{
    icons_use(icons && !ascii_only);
    scr_size(W, H);
    scr_clear();
    if (W < MIN_W || H < MIN_H) {
        char t[80];
        snprintf(t, sizeof t, "dcos needs %d x %d", MIN_W, MIN_H);
        scr_text(0, 0, W, scr_style(DK_TEXT, DK_BG, 0), t);
        scr_flush();
        return;
    }
    if (saver) {
        draw_cells(saver, (Area){0, 0, W, H});
        saver->changed = false;
        scr_flush();
        return;
    }
    look_after_film();
    if (film) {
        keys_box.n = 0;
        draw_cells(film, area(film));
        draw_picture(film, area(film));
        film->changed = false;
        draw_cards();
        scr_flush();
        return;
    }
    if (glancing()) {
        keys_box.n = 0;
        draw_glance();
        draw_status();
        draw_cards();
        scr_flush();
        return;
    }
    if (!windowed && (!alone() || !in_program))
        draw_files();
    if (!alone() || in_program) {
        draw_programs(tabs_span());
    }
    draw_panel();
    if (!windowed && !alone()) {
        Area l = files_area();
        int x = l.x + l.w;
        scr_vline(x, l.y, l.h, scr_style(DK_LINE, DK_BG, 0));
        scr_bar(x, l.y + 1, l.h - 1, files.nv, files.top, l.h - 1, scr_style(DK_DIM, DK_BG, 0));
        if (in_program) { /* beside the one that has the keys */
            Area a = area(pane());
            if (dimmed)
                scr_dim(l.x, l.y + 1, l.w, l.h - 1);
            if (a.x == x + 1 && !(both() && edges() == AS_BARS))
                scr_vline(x, imax(a.y - 1, l.y), a.y + a.h - imax(a.y - 1, l.y), scr_style(DK_ACCENT, DK_BG, 0));
        }
    }
    if (both() && edges() == AS_LINES && (!alone() || in_program) && !files_alone())
        join_lines(&tab_list[cur_tab], field(), viewing);
    if (window_open())
        draw_window();
    draw_status();
    draw_after_keys();
    switch (mode) {
    case M_BOOT: draw_apps(true); break;
    case M_NEWS: draw_news(); break;
    case M_APPS: draw_apps(false); break;
    case M_THEMES: draw_themes(); break;
    case M_SESSIONS: draw_sessions(); break;
    case M_LAYOUTS: draw_layouts(); break;
    case M_ASKED: draw_question(); break;
    case M_SETTINGS: draw_settings(); break;
    case M_HELP: draw_help(); break;
    case M_PALETTE: draw_palette(); break;
    default: break;
    }
    draw_cards();
    scr_flush();
}

/* The bookmarks, and after them the folders used last. */
static const char *pick_folder(int ref) { return ref < nbookmarks ? bookmarks[ref] : recent[ref - nbookmarks]; }

static const char *pick_name(const Pick *p, char *buf, size_t size)
{
    const App *a;
    switch (p->kind) {
    case P_TAB:
        if (!panes[p->ref]->label[0])
            return panes[p->ref]->name;
        snprintf(buf, size, "%s  %s", panes[p->ref]->label, panes[p->ref]->name);
        return buf;
    case P_ACTION: return actions[p->ref].name;
    case P_OWN: return own_actions[p->ref].name;
    case P_FILE: return found[p->ref];
    case P_LAYOUT: return layouts[p->ref];
    case P_FOLDER: path_short(buf, size, pick_folder(p->ref)); return buf;
    case P_APP: break;
    }
    a = &apps[p->ref];
    snprintf(buf, size, "%s  %s", a->name, a->about);
    return buf;
}

static const char *pick_icon(const Pick *p, const char *name, int *role)
{
    char b[PATH_SIZE];
    const char *icon;
    size_t n;
    switch (p->kind) {
    case P_TAB: return pane_icon(panes[p->ref], role);
    case P_ACTION: *role = DK_DIM; return actions[p->ref].icon;
    case P_OWN: return I_PLAY;
    case P_LAYOUT: return I_LAYOUT;
    case P_FOLDER: return p->ref < nbookmarks ? I_BOOKMARK : I_HISTORY;
    case P_APP: icon = icon_app(apps[p->ref].name, role); return icon ? icon : I_WINDOW;
    case P_FILE: break;
    }
    snprintf(b, sizeof b, "%s", name);
    n = strlen(b);
    bool folder = n && b[n - 1] == '/';
    if (folder)
        b[n - 1] = 0;
    return icon_for(&(Entry){.name = b, .dir = folder}, role);
}

static void draw_palette(void)
{
    char b[PATH_SIZE], t[64];
    open_box(76, 20, titled(I_SEARCH, "Find"));
    int x = box.x + 1, w = box.w - 2, y = box.y + 1;
    scr_text(x + 1, y, 1, scr_style(DK_ACCENT, DK_PANEL, VA_BOLD), icon_or(I_SEARCH, ":"));
    snprintf(b, sizeof b, "%.*s", (int)prompt.at, prompt.text);
    int bw = scr_tail(x + 3, y, w - 24, scr_style(DK_TEXT, DK_PANEL, 0), b);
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
        case P_TAB: snprintf(t, sizeof t, "tab %d", tab_index(panes[p->ref]) + 1); side = t; fg = DK_GOOD; break;
        case P_ACTION:
            snprintf(t, sizeof t, "%s%s%s", after_prefix(p->ref) ? prefix_name : "", after_prefix(p->ref) ? " " : "",
                     actions[p->ref].key);
            side = t;
            break;
        case P_OWN:
            t[own_actions[p->ref].key ? utf8_encode(own_actions[p->ref].key, t) : 0] = 0;
            side = t[0] ? t : "yours";
            fg = DK_ACCENT2;
            break;
        case P_APP: side = "program"; fg = DK_ACCENT2; break;
        case P_LAYOUT: side = "layout"; fg = DK_WARN; break;
        case P_FOLDER: side = p->ref < nbookmarks ? "bookmark" : "used"; fg = DK_ACCENT; break;
        case P_FILE:
            if (name[strlen(name) - 1] == '/')
                side = "folder", fg = DK_ACCENT;
            break;
        }
        int row = y + 2 + i, sw = scr_width(side);
        Style s = sel ? scr_selected() : scr_style(fg, DK_PANEL, 0);
        if (sel)
            scr_fill(x, row, w, 1, s);
        int in = 1;
        if (icons_on()) {
            int hue = fg;
            const char *icon = pick_icon(p, name, &hue);
            scr_text(x + 1, row, 1, sel ? s : scr_style(hue, DK_PANEL, 0), icon);
            in = 3;
        }
        scr_tail(x + in, row, w - sw - 3 - in, s, name);
        scr_text(x + w - sw - 1, row, sw, sel ? s : scr_style(DK_DIM, DK_PANEL, 0), side);
    }
    box_bar(y + 2, npicks, box.top, box.n);
    PickKind k = npicks ? picks[pick].kind : P_ACTION;
    Hint h[] = {{"Enter", "do or open"}, {"Esc", "back"}, {"Tab", "show in the folder"}};
    if (k == P_LAYOUT || (k == P_FOLDER && picks[pick].ref < nbookmarks))
        h[2] = (Hint){"Del", "remove"};
    draw_hints(x + 1, box.y + box.h - 2, w - 2, h, k == P_FILE || h[2].key[0] == 'D' ? 3 : 2);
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
    asked_in = mode == M_GLANCE || mode == M_APPS ? mode : M_MAIN;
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
    answered = NULL;
    refused = NULL;
    answers[0] = (Hint){"y", "yes"};
    answers[1] = (Hint){"n", "no"};
    nanswers = 2;
    asked_in = mode == M_GLANCE || mode == M_APPS ? mode : M_MAIN;
    mode = M_CONFIRM;
}

static char root_name[32]; /* the program that needs the rights of root */
static Where root_to;

/* The password is asked in its tab, by sudo and not by us. */
static void run_as_root(void)
{
    char command[PATH_SIZE + 64];
    const char *with;
    const App *a = app_named(root_name);
    if (a && app_as_root(a, command, sizeof command, &with))
        runs[root_to](a->name, command, NULL);
}

static void ask_root(const App *a, Where to)
{
    char command[PATH_SIZE + 64];
    const char *with;
    if (!app_as_root(a, command, sizeof command, &with)) {
        complain("%s needs root rights, and there is no sudo here", a->name);
        return;
    }
    root_to = to;
    snprintf(root_name, sizeof root_name, "%s", a->name);
    confirm(run_as_root, "%s needs root rights. Log in with %s and start it?", a->name, with);
}

static char to_run[PATH_SIZE];

static void run_asked(void) { run_program(to_run); }

static void run_answered(int k)
{
    if (k == 'e') {
        edit(to_run, 0);
        return;
    }
    int now = run_always(to_run) ? 1 : run_always_toggle(to_run), e = errno;
    if (!run_program(to_run))
        return;
    if (now == 1)
        say("%s is run without asking from now on", path_base(to_run));
    else
        complain("Not saved: %s", strerror(e));
}

static void ask_run(const char *path)
{
    snprintf(to_run, sizeof to_run, "%s", path);
    confirm(run_asked, "Run %.150s?", path_base(path));
    answered = run_answered;
    nanswers = 1;
    answers[nanswers++] = (Hint){"a", "always"};
    if (is_text(path))
        answers[nanswers++] = (Hint){"e", "edit"};
    answers[nanswers++] = (Hint){"n", "no"};
}

/* For the file under the cursor: whether it is run without asking. */
static void toggle_run(void)
{
    char path[PATH_SIZE];
    if (!current_path(path, sizeof path) || !can_run(path)) {
        complain("That is not a file that can be run");
        return;
    }
    int now = run_always_toggle(path);
    if (now < 0)
        complain("Not saved: %s", strerror(errno));
    else
        say(now ? "%s is run without asking from now on" : "%s is not run without asking", path_base(path));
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
        mode = asked_in;
        if (prompt.changed) {
            prompt.text[0] = 0;
            prompt.changed();
        }
        return;
    case K_ENTER: mode = asked_in; prompt.done(prompt.text); return;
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
            mode = asked_in;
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
    char path[PATH_SIZE], in[PATH_SIZE];
    here(in, sizeof in);
    if (!good_name(name) || !path_join(path, sizeof path, in, name))
        return;
    if (mkdir(path, 0777) != 0) {
        complain("%s: %s", name, strerror(errno));
        return;
    }
    remember_one(J_RMDIR, path, NULL);
    reload();
    select_path(path);
}

static char renaming[PATH_SIZE];

static void rename_done(const char *name)
{
    char to[PATH_SIZE], in[PATH_SIZE];
    snprintf(in, sizeof in, "%s", renaming);
    parent(in);
    if (!good_name(name) || strcmp(name, path_base(renaming)) == 0 || !path_join(to, sizeof to, in, name))
        return;
    if (rename_new(renaming, to) != 0) {
        complain("%s: %s", name, errno == EEXIST ? "there is one with that name already" : strerror(errno));
        return;
    }
    remember_one(J_BACK, to, renaming);
    reload();
    select_path(to);
}

static void file_done(const char *name)
{
    char path[PATH_SIZE], in[PATH_SIZE];
    here(in, sizeof in);
    if (!good_name(name) || !path_join(path, sizeof path, in, name))
        return;
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
    if (fd < 0) {
        complain("%s: %s", name, errno == EEXIST ? "there is one with that name already" : strerror(errno));
        return;
    }
    close(fd);
    remember_one(J_TRASH, path, NULL); /* not lost if something has been written to it */
    reload();
    select_path(path);
}

/* The names of many files, which are being edited. */
static struct { Pane *pane; char file[PATH_SIZE]; char **paths; int n; } naming;

static void naming_over(void)
{
    if (naming.file[0])
        unlink(naming.file);
    for (int i = 0; i < naming.n; i++)
        free(naming.paths[i]);
    free(naming.paths);
    naming.pane = NULL;
    naming.file[0] = 0;
    naming.paths = NULL;
    naming.n = 0;
}

static bool naming_in(const Pane *p) { return p && p == naming.pane; }

/* Its tab is closed: the names stay as they are. */
static bool names_dropped(const Pane *p)
{
    bool was = naming_in(p);
    if (was)
        naming_over();
    return was;
}

/* Takes the paths. */
static void name_many(char **paths, int n)
{
    naming.paths = paths;
    naming.n = n;
    for (int i = 0; i < n; i++)
        if (strchr(path_base(paths[i]), '\n')) {
            complain("A name with a line end in it cannot be edited here");
            naming_over();
            return;
        }
    const char *tmp = getenv("TMPDIR");
    int fd = fmt(naming.file, sizeof naming.file, "%s/dcos-names-XXXXXX.txt", tmp && *tmp == '/' ? tmp : "/tmp")
                 ? mkstemps(naming.file, 4) : -1;
    FILE *f = fd >= 0 ? fdopen(fd, "w") : NULL;
    for (int i = 0; f && i < n; i++)
        fprintf(f, "%s\n", path_base(paths[i]));
    if (!f || fclose(f) != 0) {
        complain("The names cannot be edited: %s", strerror(errno));
        naming_over();
        return;
    }
    int had = npanes;
    edit(naming.file, 0);
    if (npanes == had) { /* which has told why */
        naming_over();
        return;
    }
    naming.pane = pane();
    say("Edit the names, save and quit. The lines stay in their order");
}

/* The editor has ended. */
static void names_edited(bool well)
{
    char why[400] = "", **names = NULL, *text = NULL;
    size_t size = 0;
    int n = 0, nback = 0;
    JobItem *back = NULL;
    FILE *f = well ? fopen(naming.file, "r") : NULL;
    ssize_t len = f ? getdelim(&text, &size, 0, f) : -1;
    if (f)
        fclose(f);
    for (char *s = text; len > 0 && *s;) {
        char *end = strchr(s, '\n');
        names = xrealloc(names, (size_t)(n + 1) * sizeof *names);
        names[n++] = s;
        if (!end)
            break;
        *end = 0;
        s = end + 1;
    }
    int done = -1;
    if (!well)
        snprintf(why, sizeof why, "the editor failed");
    else if (n != naming.n)
        snprintf(why, sizeof why, "there were %d names and now there are %d", naming.n, n);
    else
        done = rename_many(naming.paths, names, n, &back, &nback, why, sizeof why);
    push_undo(J_BACK, back, nback);
    naming_over();
    free(names);
    free(text);
    if (done > 0)
        clear_marks();
    reload();
    char count[48];
    plural(count, done);
    if (done < 0)
        complain("Nothing was renamed: %s", why);
    else if (!done)
        say("The names are as they were");
    else
        say("Renamed: %s. u undoes it", count);
}

static void rename_chosen(void)
{
    int n;
    char **paths = chosen(&n);
    if (n > 1 && naming.pane) {
        show_pane(index_of(naming.pane));
        complain("These names are still being edited");
    } else if (n > 1) {
        name_many(paths, n);
        return;
    } else if (n == 1 && fmt(renaming, sizeof renaming, "%s", paths[0])) {
        ask("New name:", path_base(renaming), rename_done, NULL);
    }
    for (int i = 0; i < n; i++)
        free(paths[i]);
    free(paths);
}

/* ---- keys -------------------------------------------------------------- */

static void use_theme(int choice)
{
    theme_pick = choice;
    scr_theme(dk_theme_get(dk_choice_theme(choice)), color_bits, painted);
    fit_panes(); /* bars need colors */
    dirty = true;
}

static int theme_before;
static bool from_settings; /* the list of themes was opened from there */

static void open_themes(void)
{
    theme_before = theme_pick;
    from_settings = mode == M_SETTINGS;
    pick = theme_pick + 1;
    use_theme(theme_pick); /* the shared one may have changed */
    box.top = 0;
    mode = M_THEMES;
}

/* The user's list may have been changed by hand. */
static bool know_apps(void)
{
    if (!apps_again())
        return false;
    if (apps_problem[0])
        complain("%s", apps_problem);
    dirty = true;
    return true;
}

static void open_apps(const char *file)
{
    know_apps();
    own_apps = false;
    replaced = NULL;
    snprintf(with_file, sizeof with_file, "%s", file ? file : "");
    typed[0] = 0;
    searching = false;
    pick = box.top = 0;
    mode = M_APPS;
}

/* The settings in the editor, with every one of them explained. */
static void open_settings_file(const char *path, bool (*make)(const char *))
{
    if (!path[0]) {
        complain("There is no home folder for the settings");
        return;
    }
    if (!make(path)) {
        complain("The settings cannot be opened: %s", strerror(errno));
        return;
    }
    for (int i = 0; i < npanes; i++)
        if (!panes[i]->told && panes[i]->file && strcmp(panes[i]->file, path) == 0) {
            show_pane(i);
            return;
        }
    edit(path, 0);
}

static void edit_settings(void) { open_settings_file(own_config, settings_document); }

static void open_shell(void) { run("shell", login_shell(), NULL); }

static void stop_running(void) { running = false; }

static void quit(void)
{
    int n = 0;
    char names[120] = "";
    for (int i = 0; i < npanes; i++)
        if (!panes[i]->told) {
            size_t k = strlen(names);
            snprintf(names + k, sizeof names - k, "%s%s", k ? ", " : "", called(panes[i]));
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

static const Pane *closing;

static void close_asked(void)
{
    if (index_of(closing) >= 0) /* it may have ended meanwhile */
        drop_pane(index_of(closing));
}

static void ask_close_of(int i)
{
    if (i < 0 || i >= npanes)
        return;
    if (panes[i]->told || strcmp(panes[i]->name, "dcsaver") == 0) { /* it has nothing to lose */
        drop_pane(i);
        return;
    }
    closing = panes[i];
    confirm(close_asked, "Close %s? What is not saved may be lost", called(closing));
}

/* A tab with all that is on it. */
static void close_tab_asked(void)
{
    Pane *all[TAB_PANES];
    int i = tab_index(closing);
    for (int k = 0, n = i < 0 ? 0 : tab_panes(&tab_list[i], all); k < n; k++)
        drop_pane(index_of(all[k]));
}

static void ask_close_tab(int i)
{
    if (i < 0 || i >= ntabs)
        return;
    int n = tab_panes(&tab_list[i], NULL);
    closing = tab_list[i].last;
    if (n == 1)
        ask_close_of(index_of(closing));
    else
        confirm(close_tab_asked, "Close %s and all %d programs there? What is not saved may be lost", tab_name(&tab_list[i]), n);
}

static void ask_close(void)
{
    if (viewing)
        complain("The preview is always there. Choose a program first");
    else
        ask_close_of(cur);
}

static void set_label(char label[32], const char *s)
{
    size_t n = 0;
    while (*s == ' ')
        s++;
    for (; s[n] && n < 31; n++)
        label[n] = (unsigned char)s[n] < ' ' || s[n] == 0x7f ? ' ' : s[n];
    while (s[n] && n && ((unsigned char)s[n] & 0xc0) == 0x80) /* not a part of a letter */
        n--;
    while (n && label[n - 1] == ' ')
        n--;
    label[n] = 0;
    dirty = true;
}

/* Not one that means something else in an order: ., me, files, 2 or 2.1 */
static bool good_label(const char *s)
{
    return strcmp(s, ".") && strcmp(s, "me") && strncmp(s, "me:", 3) && strcmp(s, "files") && !(*s && !s[strspn(s, "0123456789.")]);
}

static const Pane *labelled;
static void ask_label_of(int i);

static void label_done(const char *text)
{
    int i = tab_index(labelled);
    if (i >= 0 && good_label(text)) {
        set_label(tab_list[i].label, text);
        if (tab_panes(&tab_list[i], NULL) == 1) /* it needs only one */
            panes[index_of(labelled)]->label[0] = 0;
    } else if (i >= 0) {
        complain("A tab cannot be called %s", text);
    }
}

static void ask_label_of(int i)
{
    if (!npanes)
        return;
    const Tab *t = &tab_list[i];
    labelled = t->last;
    ask("Name of the tab:", t->label[0] || tab_panes(t, NULL) > 1 ? t->label : t->last->label, label_done, NULL);
}

/* ---- groups of tabs ---------------------------------------------------- */

/* The one with that name, or a new one, or 0 if there are too many. */
static int group_named(const char *name, bool make)
{
    int at = 0, color = 0;
    for (int g = GROUPS; g; g--) {
        if (groups[g].name[0] && strcasecmp(groups[g].name, name) == 0)
            return g;
        if (!groups[g].name[0])
            at = g;
    }
    if (!at || !make)
        return 0;
    for (int g = 1; g <= GROUPS; g++) /* a color that is not in use */
        if (groups[g].name[0] && groups[g].color == color)
            color++, g = 0;
    groups[at] = (Group){.color = color};
    snprintf(groups[at].name, sizeof groups[at].name, "%s", name);
    return at;
}

/* Puts a tab into a group, which is made if it is not there. Without a name it comes out. */
static bool group_tab(int i, const char *text)
{
    char name[32];
    set_label(name, text);
    int g = name[0] ? group_named(name, true) : 0;
    if (name[0] && !g) {
        complain("There are %d groups already, which is the most", GROUPS);
        return false;
    }
    Pane *p = tab_list[i].last, *now = pane();
    if (tab_list[i].group != g)
        tabs_join(tab_list, ntabs, i, g);
    line_up(now);
    glance = tab_index(p);
    dirty = true;
    return true;
}

static const Pane *grouped;

static void group_done(const char *text)
{
    if (tab_index(grouped) >= 0)
        group_tab(tab_index(grouped), text);
}

static void ask_group_of(int i)
{
    char t[sizeof prompt.label], others[120] = "";
    if (!npanes)
        return;
    grouped = tab_list[i].last;
    for (int g = 1; g <= GROUPS; g++) {
        size_t k = strlen(others);
        if (groups[g].name[0] && k + strlen(groups[g].name) + 3 < sizeof others)
            snprintf(others + k, sizeof others - k, "%s%s", k ? ", " : "", groups[g].name);
    }
    snprintf(t, sizeof t, others[0] ? "Group of tabs (%s, or a new one):" : "Name of a new group of tabs:%s", others);
    ask(t, groups[tab_list[i].group].name, group_done, NULL);
}

static void group_renamed(const char *text)
{
    char name[32];
    int i = tab_index(grouped), g = i < 0 ? 0 : tab_list[i].group;
    set_label(name, text);
    if (!g || !name[0])
        return;
    if (group_named(name, false) && group_named(name, false) != g)
        complain("There is a group %s already", name);
    else
        snprintf(groups[g].name, sizeof groups[g].name, "%s", name);
}

/* The group of the chosen tab, or 0 after telling that it has none. */
static int own_group(void)
{
    int g = npanes ? tab_list[cur_tab].group : 0;
    if (!g)
        complain("This tab is in no group. %s g puts it in one", prefix_name);
    return g;
}

static void fold_group(int g)
{
    if (g) {
        groups[g].folded = !groups[g].folded;
        dirty = true;
    }
}

/* Goes to the tab beside this one, over those that are folded away. */
static void next_tab(int by)
{
    if (!ntabs)
        return;
    for (int k = 1; k < ntabs; k++) {
        int i = (cur_tab + by * k + k * ntabs) % ntabs;
        if (!tab_hidden(i)) {
            show_tab(i);
            return;
        }
    }
    show_tab((cur_tab + by + ntabs) % ntabs); /* nothing else is seen */
}

static void toggle_zoom(void)
{
    if (!npanes)
        return;
    bool z = !zoom, was = in_program;
    if (z && was && windowed && tab_panes(&tab_list[cur_tab], NULL) < 2 && (zoom_panel || !panel_seen())) {
        say(panel_seen() ? "It is alone here already. %s i moves the panel or takes it away" : "It is alone here already", prefix_name);
        return;
    }
    focus(true);
    zoom = z;
    fit_panes();
}

static bool can_divide(const Pane *p, bool side)
{
    const Tab *t = &tab_list[tab_index(p)];
    if (!side && rows() < ROWS_MIN)
        complain("The window is too low for one more program");
    else if (side && program_span().w < COLUMNS_MIN)
        complain("The window is too narrow for programs side by side");
    else if (tab_panes(t, NULL) == TAB_PANES)
        complain("There are %d programs on this tab, which is the most", TAB_PANES);
    else if (tab_can_divide(t, p, side))
        return true;
    else if (tab_can_divide(t, p, !side))
        complain("This one can be divided only the other way, with %s", side ? "s" : "v");
    else
        complain("This half has two programs already. The other half can be divided");
    return false;
}

/* A shell in the same tab, in the folder of the shell that is there or of the files. */
static void divide(bool side)
{
    char dir[PATH_SIZE];
    Pane *old = pane();
    if (!old) {
        complain("Start a program first");
        return;
    }
    if (!can_divide(old, side))
        return;
    snprintf(dir, sizeof dir, "%s", files.dir);
    if (strcmp(old->name, "shell") == 0 && !old->told)
        pane_dir(old, dir, sizeof dir);
    many_tabs = true;
    bool well = start_pane("shell", login_shell(), NULL, NULL, dir);
    many_tabs = false;
    if (well)
        put_next_to(pane(), old, side); /* the keys go to the new one */
}

/* A shell on the tab that is seen, if there is room for one more, or else on a new tab. */
static void one_more_shell(void)
{
    char dir[PATH_SIZE];
    Pane *old = pane(), *next = NULL;
    bool side = false, here = old && !window_open() && has_room(cur_tab, &next, &side);
    snprintf(dir, sizeof dir, "%s", files.dir);
    if (old && !window_open() && strcmp(old->name, "shell") == 0 && !old->told)
        pane_dir(old, dir, sizeof dir);
    many_tabs = here;
    bool well = start_pane("shell", login_shell(), NULL, NULL, dir);
    many_tabs = false;
    if (well && here)
        put_next_to(pane(), next, side);
}

/* Gives a program a tab of its own, after the one where it is. */
static bool own_tab(Pane *p)
{
    int i = tab_index(p);
    Pane *now = pane();
    if (tab_panes(&tab_list[i], NULL) < 2) {
        complain("It has a tab of its own already");
        return false;
    }
    if (ntabs >= MAX_TABS) {
        complain("%d tabs are open already. Close one first", ntabs);
        return false;
    }
    take_from_tab(p);
    if (!glancing())
        previous = tab_list[i].last;
    memmove(&tab_list[i + 2], &tab_list[i + 1], (size_t)(ntabs++ - i - 1) * sizeof *tab_list);
    tab_begin(&tab_list[i + 1], p);
    tab_list[i + 1].group = tab_list[i].group;
    settle(p, glancing() ? now : p);
    return true;
}

/* Puts a program on a tab beside those that are there. */
static bool to_tab(Pane *p, int to)
{
    Pane *old;
    bool side;
    if (!room_on(to, &old, &side))
        return false;
    put_next_to(p, old, side);
    return true;
}

/* To a tab of its own, or if it has one, to the tab that was used before. */
static void move_program(void)
{
    Pane *p = pane();
    if (!p) {
        complain("Start a program first");
        return;
    }
    if (tab_panes(&tab_list[cur_tab], NULL) > 1) {
        own_tab(p);
        return;
    }
    int to = index_of(previous) >= 0 ? tab_index(previous) : -1;
    if (to < 0 || to == cur_tab)
        to = cur_tab ? cur_tab - 1 : 1;
    if (to >= ntabs)
        complain("There is no other tab");
    else
        to_tab(p, to);
}

/* What is side by side comes one above the other, and the other way round. */
static void turn_tab(int i)
{
    Tab *t = &tab_list[i];
    if (!npanes || tab_panes(t, NULL) < 2) {
        complain("There is only one program on this tab");
        return;
    }
    t->beside = !t->beside;
    if (!tab_fits(t, program_span().w, rows())) {
        t->beside = !t->beside;
        complain(t->beside ? "The window is too low for that" : "The window is too narrow for programs side by side");
        return;
    }
    settle(glancing() ? moving : pane(), pane());
    fit_panes();
}

/* ---- moving programs and tabs with the keys ---------------------------- */

static struct { Tab tab[MAX_PANES]; int n; Group group[GROUPS + 1]; Pane *keys, *previous; char label[MAX_PANES][32]; Pane *of[MAX_PANES]; int npanes; } before_move;

/* Where the programs of the tab were when the arrows began to move one of them. */
static struct { const Pane *p; Pane *cell[2][2]; } swap_from;

static void start_move(Pane *p, bool there)
{
    if (!p) {
        complain("Start a program first");
        return;
    }
    if (!there)
        focus(true);
    memcpy(before_move.tab, tab_list, sizeof tab_list);
    memcpy(before_move.group, groups, sizeof groups);
    before_move.n = ntabs;
    before_move.npanes = npanes;
    before_move.keys = pane();
    before_move.previous = previous;
    for (int i = 0; i < npanes; i++) {
        before_move.of[i] = panes[i];
        snprintf(before_move.label[i], sizeof before_move.label[i], "%s", panes[i]->label);
    }
    moving = p;
    move_there = there;
    swap_from.p = NULL;
    mode = M_MOVE;
    message[0] = 0;
    if (!there) {
        zoom = false;
        fit_panes();
    }
}

static void end_move(void)
{
    mode = move_there ? M_GLANCE : M_MAIN;
    moving = NULL;
    dirty = true;
}

/* No program has ended meanwhile: that ends the moving. */
static void undo_move(void)
{
    Pane *p = moving;
    memcpy(tab_list, before_move.tab, sizeof tab_list);
    memcpy(groups, before_move.group, sizeof groups);
    ntabs = before_move.n;
    for (int i = 0; i < before_move.npanes; i++)
        snprintf(before_move.of[i]->label, sizeof before_move.of[i]->label, "%s", before_move.label[i]);
    settle(move_there ? p : before_move.keys, before_move.keys);
    previous = before_move.previous;
    end_move();
}

static int cell_of(const Tab *t, const Pane *p)
{
    int i = 0;
    while (i < TAB_PANES - 1 && t->cell[i / 2][i % 2] != p)
        i++;
    return i;
}

/* It changes places with only the one whose place it is in at last: those on the way go back to
 * their own. If something else has been done to the tab, that is the new beginning. */
static void swap_with(Tab *t, Pane *p, const Pane *with)
{
    int at = cell_of(t, p), to = cell_of(t, with);
    Tab was = *t;
    memcpy(was.cell, swap_from.cell, sizeof was.cell);
    tab_swap(&was, p, was.cell[at / 2][at % 2]);
    if (swap_from.p != p || memcmp(was.cell, t->cell, sizeof was.cell) != 0) {
        swap_from.p = p;
        memcpy(swap_from.cell, t->cell, sizeof t->cell);
    }
    memcpy(t->cell, swap_from.cell, sizeof t->cell);
    tab_swap(t, p, t->cell[to / 2][to % 2]);
}

static void swap_to(int dx, int dy)
{
    int i = tab_index(moving);
    Tab *t = &tab_list[i];
    if (tab_panes(t, NULL) < 2) {
        complain("It is alone on its tab. < and > move the tab, and a number takes it to another one");
        return;
    }
    const Pane *with = tab_next_to(t, moving, !move_there && both() ? field() : (Area){0, 0, 200, 60}, dx, dy);
    if (!with) {
        complain("Nothing is there. M turns the tab: columns, rows");
        return;
    }
    swap_with(t, moving, with);
    settle(moving, pane());
}

static void step_tab(int by, bool whole)
{
    int i = tab_index(moving), group = tab_list[i].group;
    if (whole && !group) {
        complain("This tab is in no group");
        return;
    }
    Pane *now = pane();
    if ((whole ? tabs_step_group(tab_list, ntabs, i, by) : tabs_step(tab_list, ntabs, i, by, groups)) < 0)
        complain("It is the %s one already", by < 0 ? "first" : "last");
    settle(moving, now);
}

static void move_key(const Event *ev)
{
    Pane *all[TAB_PANES];
    message[0] = 0;
    if (ev->key == prefix_key && ev->mods == prefix_mods) {
        end_move();
        return;
    }
    if (ev->key >= '1' && ev->key <= '9' && !ev->mods) {
        int to = ev->key - '1';
        if (to >= ntabs)
            complain("There is no tab %d. n gives it one of its own", to + 1);
        else if (to != tab_index(moving))
            to_tab(moving, to);
        return;
    }
    switch (ev->key) {
    case K_LEFT: case 'h': swap_to(-1, 0); break;
    case K_RIGHT: case 'l': swap_to(1, 0); break;
    case K_UP: case 'k': swap_to(0, -1); break;
    case K_DOWN: case 'j': swap_to(0, 1); break;
    case 'n': own_tab(moving); break;
    case '<': step_tab(-1, false); break;
    case '>': step_tab(1, false); break;
    case '{': step_tab(-1, true); break;
    case '}': step_tab(1, true); break;
    case 'M': turn_tab(tab_index(moving)); break;
    case 'o': case K_TAB: {
        int n = tab_panes(&tab_list[tab_index(moving)], all), i = 0;
        while (all[i] != moving)
            i++;
        moving = all[(i + 1) % n];
        settle(moving, pane());
        break;
    }
    case K_ENTER: case 'm': case 'q': end_move(); break;
    case K_ESC: undo_move(); break;
    }
}

/* To the program that is in that direction. */
static void go_to(int dx, int dy)
{
    Pane *p = both() ? tab_next_to(&tab_list[cur_tab], pane(), field(), dx, dy) : NULL;
    if (p)
        show_pane(index_of(p));
}

static void next_in_tab(void)
{
    Pane *all[TAB_PANES];
    int n = npanes ? tab_panes(&tab_list[cur_tab], all) : 0;
    for (int i = 0; i < n; i++)
        if (all[i] == pane()) {
            show_pane(index_of(all[(i + 1) % n]));
            return;
        }
}

/* The line beside the program that has the keys, or the one above or below it. */
static int *line_near(bool column)
{
    Tab *t = &tab_list[cur_tab];
    if (!both())
        return NULL;
    if (t->beside == column)
        return &t->middle;
    int half = tab_half_of(t, pane());
    return t->cell[half][1] ? &t->inner[half] : t->cell[!half][1] ? &t->inner[!half] : NULL;
}

static bool move_line(int *at, int by)
{
    if (!at)
        return false;
    *at = iclamp(*at + by, 10, 90);
    fit_panes();
    return true;
}

/* The width that the user chose is kept. Moving the border changes it many times
 * in a row, so it is saved a moment later. */
static void set_split(int to)
{
    to = iclamp(to, 15, 80);
    if (to != split) {
        split_save_at = now_ms() + 500;
        split_moved = true;
    }
    split = to;
    fit_panes();
}

static void set_panel_width(int to)
{
    to = iclamp(to, 20, 60);
    if (to != panel_width) {
        split_save_at = now_ms() + 500;
        panel_moved = true;
    }
    panel_width = to;
    fit_panes();
}

static void save_split(void)
{
    char v[16];
    if (!split_save_at)
        return;
    split_save_at = 0;
    bool ok = true;
    snprintf(v, sizeof v, "%d", panel_width);
    if (panel_moved)
        ok = dk_set(own_config, "panel_width", v) == 0;
    snprintf(v, sizeof v, "%d", split);
    if (split_moved)
        ok &= dk_set(own_config, "split", v) == 0;
    split_moved = panel_moved = false;
    if (!ok)
        complain("The width was not saved: %s", strerror(errno));
}

/* The one that is seen: between programs, of the files, or of the panel. */
static void move_border(int by)
{
    if (in_program && move_line(line_near(true), by < 0 ? -5 : 5))
        return;
    if (windowed && in_program && side_panel())
        set_panel_width(side_panel() + (left_panel() ? by : -by));
    else
        set_split(split + by);
}

static void scroll_back(int by)
{
    Pane *p = pane();
    if (p && in_program)
        p->view = iclamp(p->view + by, 0, vt_history(p->vt));
}

/* ---- a video over everything ------------------------------------------- */

static void set_film(Pane *p)
{
    film = p;
    fit_panes();
    dirty = true;
}

/* It ends when something else is to be seen, and when the video does. */
static void look_after_film(void)
{
    for (int i = 0; i < npanes; i++) { /* ugtubes asks for it by itself */
        Pane *p = panes[i];
        if (p->vt->full > 0 && p == pane() && p->vt->on_alt && !film)
            set_film(p);
        else if (p->vt->full < 0 && p == film)
            set_film(NULL);
        p->vt->full = 0;
    }
    if (film && !(npanes && film == pane() && in_program && mode == M_MAIN && !prefixed && !reading.p && film->vt->on_alt
                  && pane_cell_w && W >= MIN_W && H >= MIN_H))
        set_film(NULL);
}

/* mpv has f for this, but can do nothing with it in a terminal. It gets the key too: it may be a
 * letter of something that is written there. */
static void film_key(const Event *ev, Pane *p)
{
    if (film ? ev->key == 'f' || ev->key == K_ESC : ev->key == 'f' && pane_cell_w && p->vt->on_alt && p->vt->picture && pane_runs(p, "mpv"))
        set_film(film ? NULL : p);
}

static void send_key(const Event *ev)
{
    char b[32];
    Pane *p = pane();
    if (!ev->mods && !p->told)
        film_key(ev, p);
    if (p->told) {
        if (ev->key == K_ENTER || ev->key == K_ESC || ev->key == 'q')
            close_current();
        return;
    }
    if (ev->mods == MOD_SHIFT && (ev->key == K_PGUP || ev->key == K_PGDN) && !p->vt->on_alt) {
        scroll_back(ev->key == K_PGUP ? area(p).h - 1 : 1 - area(p).h);
        return;
    }
    int n = vt_key(p->vt, ev->key, ev->mods, b);
    p->view = 0;
    p->block = 0;
    p->job_took = 0; /* how it did has been seen */
    pane_send(p, b, (size_t)n);
    /* The terminal does not paste with it. An editor has a use of its own for the key. */
    if (ev->key == 'v' && ev->mods == MOD_CTRL && !p->vt->on_alt && p->vt->mouse == VM_NONE)
        say("Ctrl+V does not paste in this terminal. Try Shift+Insert, or click twice with the right button");
}

static void open_palette(void);
static void detach(void);
static void open_sessions(void);
static void open_layouts(void);
static void tell_name(void);
static void close_sessions(void);
static void sessions_key(const Event *ev);

static void open_glance(void)
{
    if (!npanes) {
        complain("Start a program first");
        return;
    }
    message[0] = 0;
    glance = cur_tab;
    mode = M_GLANCE;
}

static void glance_key(const Event *ev)
{
    int c = glance_cols();
    message[0] = 0;
    if (ev->key >= '1' && ev->key <= '9' && ev->key < '1' + ntabs && !ev->mods) {
        mode = M_MAIN;
        show_tab(ev->key - '1');
        return;
    }
    switch (ev->key) {
    case K_LEFT: case 'h': glance = imax(glance - 1, 0); break;
    case K_RIGHT: case 'l': glance = imin(glance + 1, ntabs - 1); break;
    case K_TAB: glance = (glance + 1) % ntabs; break;
    case K_UP: case 'k': glance -= glance >= c ? c : 0; break;
    case K_DOWN: case 'j':
        if (glance / c < (ntabs - 1) / c)
            glance = imin(glance + c, ntabs - 1);
        break;
    case '0': mode = M_MAIN; show_view(); break;
    case K_HOME: glance = 0; break;
    case K_END: glance = ntabs - 1; break;
    case K_ENTER: mode = M_MAIN; show_tab(glance); break;
    case 'x': case K_DEL: ask_close_tab(glance); break;
    case 'r': ask_label_of(glance); break;
    case 'g': ask_group_of(glance); break;
    case 'M': case 'm': start_move(tab_list[glance].last, true); break;
    case '<': case '>': case '{': case '}': /* one step does not need more */
        start_move(tab_list[glance].last, true);
        move_key(ev);
        end_move();
        break;
    case K_ESC: case 'q': case 'w': mode = M_MAIN; break;
    default:
        if (ev->key == prefix_key && ev->mods == prefix_mods)
            mode = M_MAIN;
    }
}

static void glance_mouse(const Event *ev)
{
    int i = tile_at(ev->x, ev->y);
    if (ev->act == MA_WHEEL)
        glance = iclamp(glance + ev->wheel, 0, ntabs - 1);
    if (carry.p) { /* it opens when the button is let go where it was pressed */
        int from = tab_index(carry.p);
        if (ev->act == MA_MOVE && ev->btn) {
            carry.on |= i != from;
            carry.x = ev->x;
            carry.y = ev->y;
            return;
        }
        if (ev->act == MA_UP && from >= 0 && !carry.on) {
            mode = M_MAIN;
            show_tab(from);
        } else if (ev->act == MA_UP && from >= 0 && i >= 0 && i != from) {
            Pane *p = carry.p, *now = pane();
            tabs_place(tab_list, ntabs, from, i);
            settle(p, now);
        }
        carry.p = NULL;
        carry.on = false;
        return;
    }
    if (ev->act != MA_DOWN || i < 0)
        return;
    message[0] = 0;
    Area a = tile(i);
    all_named = tile_room(a.w);
    int at = a.x + 1 + draw_name(0, 0, 0, face(&tab_list[i]), &tab_list[i], (Style){0}, 0, true) - 3;
    all_named = 0;
    if (ev->btn == 2 || (ev->btn == 1 && ev->y == a.y && ev->x >= at && ev->x < at + 3 && at + 3 < a.x + a.w)) {
        glance = i;
        ask_close_tab(i);
    } else if (ev->btn == 1) {
        glance = i;
        carry.p = tab_list[i].last;
        carry.tab = true;
    }
}

static uint64_t song_at; /* when to ask what dcamp plays */
static uint64_t sound_at; /* and how loud the output is */
static uint64_t folio_at; /* when dcfolio is asked */
static uint64_t war_at, rss_at; /* and dcwar and dcrss */
static uint64_t task_at; /* and the clock of dcboard */
static uint64_t zen_at; /* and that of dczen */
static uint64_t docker_at; /* and how the containers are */

static void tell_dcamp(const char *command)
{
    if (!song_get()->on) {
        complain("dcamp is not playing");
        return;
    }
    song_do(command, redraw);
    song_at = now_ms() + 300; /* another song may take a moment to open */
}

static void next_player(void)
{
    if (!song_select_next(redraw))
        complain("No other dcamp is playing");
}

/* In M_PANEL the arrows show the side of the window where the panel goes. */
static struct { int panel; bool zoom_panel; } before_panel;

static void start_panel(void)
{
    before_panel.panel = panel;
    before_panel.zoom_panel = zoom_panel;
    zoom_panel |= zoom; /* it has to be seen */
    message[0] = 0;
    mode = M_PANEL;
    fit_panes();
}

/* To that side, or away if it is there already. */
static void panel_to(Place to)
{
    int was = panel;
    panel = panel == (int)to && panel_seen() ? NOWHERE : (int)to;
    if (panel != NOWHERE && !panel_seen()) {
        panel = was;
        complain("The window has no room for the panel there");
    }
    fit_panes();
}

static void end_panel(void)
{
    static const char *const told[] = {"The panel is at the right side", "The panel is below", "The panel is at the left side", "The panel is above", "No panel"};
    mode = M_MAIN;
    bool ok = panel == before_panel.panel || dk_set(own_config, "panel", place_name[panel]) == 0;
    if (zoom_panel != before_panel.zoom_panel)
        ok &= dk_set(own_config, "zoom_panel", "yes") == 0;
    if (ok)
        say("%s", told[panel]);
    else
        complain("Not saved: %s", strerror(errno));
}

static void undo_panel(void)
{
    panel = before_panel.panel;
    zoom_panel = before_panel.zoom_panel;
    mode = M_MAIN;
    fit_panes();
}

static void panel_key(const Event *ev)
{
    message[0] = 0;
    if (ev->key == prefix_key && ev->mods == prefix_mods) {
        end_panel();
        return;
    }
    switch (ev->key) {
    case K_LEFT: case 'h': panel_to(AT_LEFT); break;
    case K_RIGHT: case 'l': panel_to(AT_RIGHT); break;
    case K_UP: case 'k': panel_to(AT_TOP); break;
    case K_DOWN: case 'j': panel_to(AT_LOW); break;
    case K_ENTER: case 'i': case 'q': end_panel(); break;
    case K_ESC: undo_panel(); break;
    }
}

static void use_borders(Borders to)
{
    borders = to;
    tab_close(to == AS_FRAMES);
}

static void fold_part(int which)
{
    char names[80];
    panel_fold(which);
    panel_folded(names, sizeof names);
    if (dk_set(own_config, "panel_folded", names) != 0)
        complain("Not saved: %s", strerror(errno));
    dirty = true;
}

static void next_borders(void)
{
    static const char *const told[] = {"Frames around the programs", "Lines between the programs", "Bars above the programs"};
    use_borders((borders + 1) % BORDERS);
    fit_panes();
    if (dk_set(own_config, "borders", borders_name[borders]) != 0)
        complain("Not saved: %s", strerror(errno));
    else if (borders != edges())
        say("%s, but lines here: the terminal has too few colors", told[borders]);
    else
        say("%s%s", told[borders], npanes && tab_panes(&tab_list[cur_tab], NULL) > 1 ? "" : ", when there are many on a tab");
}

static void open_question(void);

static void prefix_command(const Event *ev)
{
    bool keep = false;
    prefixed = false;
    if (ev->key == prefix_key && ev->mods == prefix_mods) { /* twice: it is for the program */
        if (in_program)
            send_key(ev);
        return;
    }
    if (reading.p && ev->key != '/' && ev->key != 'c' && ev->key != K_ESC)
        stop_reading();
    if (ev->key >= '1' && ev->key <= '9') {
        show_tab(ev->key - '1');
        return;
    }
    switch (ev->key) {
    case '/': ask_text(); break;
    case 'c': read_text(); break;
    case 'P': paste_copied(); break;
    case 'r': ask_label_of(cur_tab); break;
    case 'g': ask_group_of(cur_tab); break;
    case 'G': fold_group(own_group()); break;
    case 'm': start_move(pane(), false); break;
    case K_TAB: focus(!in_program); break;
    case 'f': focus(windowed && !in_program); break;
    case 'i': start_panel(); break;
    case '0': show_view(); break;
    case 'w': open_glance(); break;
    case 'z': toggle_zoom(); break;
    case 'a': open_apps(NULL); break;
    case 'A':
        open_apps(NULL);
        replaced = pane(); /* without one it is the list as usual */
        break;
    case ':': open_palette(); break;
    case ' ': open_question(); break;
    case '$': open_shell(); break;
    case K_ENTER: one_more_shell(); break;
    case 'n': next_tab(1); break;
    case 'p': next_tab(-1); break;
    case 'x': ask_close(); break;
    case K_LEFT: case K_RIGHT:
        if (both() && tab_columns(&tab_list[cur_tab])) {
            go_to(ev->key == K_RIGHT ? 1 : -1, 0);
            break;
        }
        move_border(ev->key == K_RIGHT ? 3 : -3);
        keep = true;
        break;
    case '<': move_border(-3); keep = true; break;
    case '>': move_border(3); keep = true; break;
    case K_PGUP: scroll_back(area(pane()).h - 1); keep = true; break;
    case K_PGDN: scroll_back(1 - area(pane()).h); keep = true; break;
    case '[': keep = step_block(-1); break;
    case ']': keep = step_block(1); break;
    case 'y': copy_block(); break;
    case K_ESC:
        if (npanes && pane()->block)
            leave_block(pane());
        break;
    case 's': divide(false); break;
    case 'v': divide(true); break;
    case 'b': move_program(); break;
    case 'M': turn_tab(cur_tab); break;
    case 'B': next_borders(); break;
    case 'L': open_layouts(); break;
    case 'S': open_sessions(); break;
    case 'U': update_asked = true; break; /* when what is going on now is over */
    case 'o': next_in_tab(); break;
    case K_UP: go_to(0, -1); break;
    case K_DOWN: go_to(0, 1); break;
    case '+': case '-':
        if (!move_line(line_near(false), ev->key == '+' ? 5 : -5))
            move_line(line_near(true), ev->key == '+' ? 5 : -5);
        keep = true;
        break;
    case 'd': detach(); break;
    case 't': open_themes(); break;
    case ',': open_settings(); break;
    case '?': help_top = 0; mode = M_HELP; break;
    case 'q': quit(); break;
    }
    prefixed = keep; /* these are pressed many times in a row */
    hint_at = 0;
}

static void toggle_bookmark(void)
{
    int r = bookmark_toggle(files.dir);
    if (r < 0)
        complain("The bookmark was not saved: %s", strerror(errno));
    else
        say(r ? "Bookmarked. : finds it" : "The bookmark is taken away");
}

static void scroll_view(int by)
{
    if (npanes && !viewing)
        show_view();
    preview_scroll(by);
}

/* A shell that waits for a command: the one that is used, or any other, or NULL. */
static Pane *waiting_shell(void)
{
    if (pane() && strcmp(pane()->name, "shell") == 0 && pane_idle(pane()))
        return pane();
    for (int i = 0; i < npanes; i++)
        if (strcmp(panes[i]->name, "shell") == 0 && pane_idle(panes[i]))
            return panes[i];
    return NULL;
}

/* A control character would be a command of its own there. */
static bool can_be_typed(const char *s)
{
    for (; *s; s++)
        if ((unsigned char)*s < ' ' || *s == 0x7f)
            return false;
    return true;
}

/* A word of the command line, in quotes only if it needs them. Returns its length. */
static size_t shell_word(char *out, const char *s)
{
    size_t n = 0;
    bool plain = *s;
    for (const char *c = s; *c; c++)
        plain &= (unsigned char)*c >= 0x80 || (*c >= '0' && *c <= '9') || ((*c | 32) >= 'a' && (*c | 32) <= 'z') || strchr("_./+,:@%-", *c);
    if (!plain)
        out[n++] = '\'';
    for (; *s; s++) {
        if (*s == '\'') {
            memcpy(out + n, "'\\''", 4);
            n += 4;
        } else {
            out[n++] = *s;
        }
    }
    if (!plain)
        out[n++] = '\'';
    return n;
}

/* Writes the names of the chosen files where the user is writing a command. */
static void names_to_shell(void)
{
    int n;
    char dir[PATH_SIZE], **paths, *line = NULL;
    Pane *p = waiting_shell();
    if (!p) {
        complain("No shell waits for a command. $ starts one");
        return;
    }
    paths = chosen(&n);
    pane_dir(p, dir, sizeof dir);
    size_t len = 0, in = strcmp(dir, "/") ? strlen(dir) : 0;
    bool good = n > 0;
    const VLine *l = vt_line(p->vt, p->vt->y);
    int x = p->vt->x;
    line = xmalloc(1);
    if (x > 0 && x <= l->n && l->c[x - 1].ch > ' ') /* not a part of the word before it */
        line[len++] = ' ';
    for (int i = 0; i < n; i++) {
        const char *s = paths[i], *before = "";
        good &= can_be_typed(s);
        if (strncmp(s, dir, in) == 0 && s[in] == '/' && s[in + 1]) {
            s += in + 1;
            before = *s == '-' ? "./" : ""; /* it is not an option */
        }
        char *word = xmalloc(strlen(s) + 3);
        sprintf(word, "%s%s", before, s);
        line = xrealloc(line, len + 4 * strlen(word) + 4);
        len += shell_word(line + len, word);
        line[len++] = ' ';
        free(word);
        free(paths[i]);
    }
    free(paths);
    if (good) {
        size_t all;
        char *s = vt_paste(p->vt, line, len, &all);
        clear_marks();
        leave_block(p);
        pane_send(p, s, all);
        free(s);
        show_pane(index_of(p));
    } else if (n) {
        complain("That name cannot be typed to a shell");
    }
    free(line);
}

static void copy_paths(void)
{
    int n;
    char **paths = chosen(&n), *s = NULL;
    size_t len = 0;
    for (int i = 0; i < n; i++) {
        size_t k = strlen(paths[i]);
        s = xrealloc(s, len + k + 1);
        memcpy(s + len, paths[i], k);
        s[len + k] = '\n';
        len += k + 1;
    }
    if (len > CLIPBOARD_MAX) {
        complain("That is too long for the clipboard");
    } else if (n) {
        term_set_clipboard(s, len - 1); /* nothing is run when it is pasted to a shell */
        if (n == 1)
            say("Copied %s", paths[0]);
        else
            say("Copied %d paths", n);
        clear_marks();
    }
    for (int i = 0; i < n; i++)
        free(paths[i]);
    free(paths);
    free(s);
}

/* ---- the files that have changed, and those with a text ----------------- */

static bool git_here(void)
{
    if (!show_git)
        complain("git is turned off in the settings");
    else if (git_asking())
        complain("git has not answered yet. Try again");
    else if (!git_branch()[0])
        complain("This folder is not in a git repository");
    return show_git && git_branch()[0];
}

static void toggle_changed(void)
{
    if (files.flat && listing == CHANGED_FILES) {
        list_all();
    } else if (git_here()) {
        list_all();
        files.filter[0] = 0;
        list_changed();
    }
}

static int staged_now; /* the files that are on their way, or as a negative number away */

static void stage_done(bool ok, const char *why)
{
    char count[48];
    plural(count, abs(staged_now));
    if (!ok)
        complain("git: %s", *why ? why : "it did not work");
    else
        say("%s %s", staged_now > 0 ? "In the next commit:" : "Not in the next commit:", count);
    ask_git();
}

static void stage(bool in)
{
    if (!git_here())
        return;
    int n, k = 0, already = 0;
    char **paths = chosen(&n);
    size_t skip = strcmp(files.dir, "/") ? strlen(files.dir) + 1 : 1;
    for (int i = 0; i < n; i++) {
        bool staged;
        memmove(paths[i], paths[i] + skip, strlen(paths[i] + skip) + 1);
        char mark = git_mark(paths[i], &staged);
        already += mark && staged && in;
        if (mark && !(staged && in)) /* git does not find one that has been removed and staged */
            paths[k++] = paths[i];
        else
            free(paths[i]);
    }
    if (n && !k) {
        say(already ? "That is in the next commit already" : "git knows of no change there");
    } else if (k) {
        staged_now = in ? k : -k;
        if (git_stage(files.dir, paths, k, in, stage_done))
            clear_marks();
        else
            complain("git could not be started, or it is still at work");
    }
    for (int i = 0; i < k; i++)
        free(paths[i]);
    free(paths);
}

static uint64_t counted_at;

static void counts_came(void)
{
    if (sizes_counting() && now_ms() - counted_at < 200)
        return;
    files_count(&files);
    counted_at = now_ms();
    if (!sizes_counting() && !in_program)
        say("The folders are counted. s changes the order");
    dirty = true;
}

static void count_folders(void)
{
    char path[PATH_SIZE], **paths = xcalloc((size_t)imax(files.nv, 1), sizeof *paths);
    int n = 0;
    for (int i = 0; i < files.nv; i++) {
        const Entry *e = files_at(&files, i);
        if (e->dir && !e->link && path_join(path, sizeof path, files.dir, e->name))
            paths[n++] = xstrdup(path);
    }
    if (!n)
        say("There are no folders here");
    else if (!sizes_ask(paths, n, counts_came))
        complain("The folders cannot be counted: %s", strerror(errno));
    files_count(&files);
    counted_at = now_ms();
    for (int i = 0; i < n; i++)
        free(paths[i]);
    free(paths);
}

static uint64_t listed_at;

static void search_came(void)
{
    if (listing != FOUND_LINES || (search_running() && now_ms() - listed_at < 300))
        return; /* reading the list again and again would take the time */
    list_only(FOUND_LINES, hits, nhits);
    listed_at = now_ms();
    if (search_running())
        return;
    int in = 0;
    for (int i = 0; i < nhits; i++)
        in += !i || strcmp(hits[i].name, hits[i - 1].name) != 0;
    if (nhits == SEARCH_MAX)
        say("Only the first %d lines are shown", nhits);
    else if (nhits)
        say("%d line%s in %d file%s", nhits, nhits == 1 ? "" : "s", in, in == 1 ? "" : "s");
    else
        say("Not found: %s", sought);
}

static void search_done(const char *text)
{
    if (!*text)
        return;
    list_all();
    files.filter[0] = 0;
    snprintf(sought, sizeof sought, "%s", text);
    listed_at = now_ms();
    if (search_start(files.dir, text, show_git && git_branch()[0], files.hidden, search_came))
        list_only(FOUND_LINES, NULL, 0);
    else
        complain("The search could not be started: %s", strerror(errno));
}

/* Takes a shell that waits for a command to the folder of the cursor. */
static void shell_here(void)
{
    char dir[PATH_SIZE], line[2 * PATH_SIZE];
    Pane *p = waiting_shell();
    here(dir, sizeof dir);
    if (!can_be_typed(dir)) {
        complain("The name of that folder cannot be typed to a shell");
        return;
    }
    if (!p) {
        run_in("shell", login_shell(), NULL, dir);
        return;
    }
    size_t n = 0;
    n += (size_t)snprintf(line, sizeof line, "\x15 cd -- '"); /* Ctrl+U: what was typed there is not a part of it */
    for (const char *c = dir; *c && n + 8 < sizeof line; c++) {
        if (*c == '\'') {
            memcpy(line + n, "'\\''", 4);
            n += 4;
        } else {
            line[n++] = *c;
        }
    }
    memcpy(line + n, "'\r", 2);
    pane_send(p, line, n + 2);
    show_pane(index_of(p));
}

/* ---- the user's own actions -------------------------------------------- */

/* The keys of files_key. A test sees to it that none is missing. */
static const char files_keys[] = "JKmgiy[]M+-F,kjlh~ */.srcxvdunNRzeoab:$!w0t?q";

/* In the background. owner: the program that has the button for it on the panel, or 0. */
enum { BEHIND = 8 }; /* of each kind, so that the buttons of others do not take the places of these */
static struct { pid_t pid, owner; int fd; char name[64], said[300]; } behind_us[2 * BEHIND];

/* False if a mistake was found in the file just now: it is told before anything is run. */
static bool load_own(void)
{
    static bool before;
    bool good = true;
    if (own_load(files_keys)) {
        good = !own_problem[0];
        if (!good)
            complain("%s", own_problem);
        else if (before)
            say(nown == 1 ? "%d action of yours is in use" : "%d actions of yours are in use", nown);
    }
    before = true;
    return good;
}

static void edit_own(void) { open_settings_file(own_file, own_document); }

static void load_timed(void)
{
    static bool before;
    if (!timed_load())
        return;
    dirty = true;
    if (timed_problem[0])
        complain("%s", timed_problem);
    else if (before)
        say(timed_count() == 1 ? "%d module of yours is in use" : "%d modules of yours are in use", timed_count());
    before = true;
}

static void edit_timed(void)
{
    load_timed(); /* which knows where the file is */
    open_settings_file(timed_file, timed_document);
}

static void own_said(void *ctx)
{
    int i = (int)(intptr_t)ctx;
    char b[4096];
    size_t have = strlen(behind_us[i].said);
    ssize_t n = read(behind_us[i].fd, b, sizeof b);
    if (n > 0) {
        snprintf(behind_us[i].said + have, sizeof behind_us[i].said - have, "%.*s", (int)n, b);
    } else if (n == 0 || (errno != EAGAIN && errno != EINTR)) {
        term_unwatch(behind_us[i].fd);
        close(behind_us[i].fd);
        behind_us[i].fd = -1;
    }
}

/* The program of a tab, by its process, or NULL. */
static Pane *module_owner(pid_t owner)
{
    for (int i = 0; i < npanes; i++)
        if (panes[i]->pid && panes[i]->pid == owner)
            return panes[i];
    return NULL;
}

/* It is over when the command itself has ended: what it left running may go on. */
static void look_after_own(void)
{
    for (int i = 0; i < LEN(behind_us); i++) {
        int status = 0;
        if (!behind_us[i].pid || waitpid(behind_us[i].pid, &status, WNOHANG) == 0)
            continue;
        if (behind_us[i].fd >= 0) /* the last words */
            own_said((void *)(intptr_t)i);
        if (behind_us[i].fd >= 0) {
            term_unwatch(behind_us[i].fd);
            close(behind_us[i].fd);
        }
        behind_us[i].pid = 0;
        pid_t owner = behind_us[i].owner;
        if (!owner)
            stale = true;
        char *why = behind_us[i].said;
        why[strcspn(why, "\r\n")] = 0; /* the first line tells enough */
        timed_again(owner); /* it may have something else to tell now */
        if (owner && ((!module_owner(owner) && !timed_is(owner)) || (WIFEXITED(status) && !WEXITSTATUS(status))))
            continue; /* its tab was closed, or what it did is seen on the panel */
        if (WIFSIGNALED(status))
            notice(true, "%s was ended by signal %d", behind_us[i].name, WTERMSIG(status));
        else if (WEXITSTATUS(status))
            notice(true, "%s failed with code %d%s%s", behind_us[i].name, WEXITSTATUS(status), *why ? ": " : "", why);
        else
            notice(false, "%s: ready", behind_us[i].name);
    }
}

/* What the one in the place i writes is heard. */
static void listen_behind(int i, const char *name, int fd, pid_t owner)
{
    behind_us[i].owner = owner;
    behind_us[i].said[0] = 0;
    snprintf(behind_us[i].name, sizeof behind_us[i].name, "%s", name);
    behind_us[i].fd = fd;
    if (!term_watch(fd, own_said, (void *)(intptr_t)i)) {
        close(fd);
        behind_us[i].fd = -1;
    }
}

/* A place for one more, or -1. module: for the button of one. */
static int place_behind(bool module)
{
    int at = -1, n = 0;
    for (int i = LEN(behind_us) - 1; i >= 0; i--)
        if (!behind_us[i].pid)
            at = i;
        else
            n += (behind_us[i].owner != 0) == module;
    return n < BEHIND ? at : -1;
}

static void run_behind(const OwnAction *a, char *const *paths, int n)
{
    int i = place_behind(false);
    if (i < 0) {
        complain("%d actions are running already", BEHIND);
        return;
    }
    const char **argv = xcalloc((size_t)n + 5, sizeof *argv);
    argv[0] = "sh";
    argv[1] = "-c";
    argv[2] = a->command;
    argv[3] = "dcos";
    for (int k = 0; k < n; k++)
        argv[4 + k] = paths[k];
    int fd = child_start(files.dir, argv, 2, &behind_us[i].pid);
    free(argv);
    if (fd < 0) {
        behind_us[i].pid = 0;
        complain("%s could not be started: %s", a->name, strerror(errno));
        return;
    }
    listen_behind(i, a->name, fd, 0);
    say("%s: running", a->name);
}

/* A button of a module: its command, for the shell. One at a time. */
static void press_module(pid_t owner, ModuleDo what, int second)
{
    Module *m = module_of(owner);
    Pane *p = module_owner(owner);
    if (!m || (!p && !timed_is(owner)) || !m->command[what][0])
        return;
    for (int i = 0; i < LEN(behind_us); i++)
        if (behind_us[i].pid && behind_us[i].owner == owner) {
            complain("%s is still doing the last one", m->name);
            return;
        }
    int i = place_behind(true);
    if (i < 0) {
        complain("%d buttons are doing something already", BEHIND);
        return;
    }
    char dir[PATH_SIZE], own[40], at[16];
    const char *home = getenv("HOME");
    if (p)
        pane_dir(p, dir, sizeof dir);
    else
        snprintf(dir, sizeof dir, "%s", home && *home ? home : "/");
    snprintf(own, sizeof own, "DCOS_PANE=%d", p ? (int)owner : 0); /* so that "me" means the same in it */
    snprintf(at, sizeof at, "%d", second);
    const char *argv[] = {"env", own, "sh", "-c", m->command[what], "dcos", what == DO_SEEK ? at : NULL, NULL};
    int fd = child_start(dir, argv, 2, &behind_us[i].pid);
    if (fd < 0) {
        behind_us[i].pid = 0;
        complain("%s could not be told: %s", m->name, strerror(errno));
        return;
    }
    listen_behind(i, m->name, fd, owner);
}

/* What is told of a program goes with it, and so does what its button was doing. */
static void look_after_modules(void)
{
    for (int i = modules_count() - 1; i >= 0; i--) {
        pid_t owner = module_get(i)->owner;
        if (module_owner(owner) || timed_is(owner))
            continue;
        module_clear(owner);
        dirty = true;
    }
    for (int i = 0; i < LEN(behind_us); i++)
        if (behind_us[i].pid && behind_us[i].owner && !module_owner(behind_us[i].owner) && !timed_is(behind_us[i].owner))
            kill(behind_us[i].pid, SIGTERM);
}

static void run_own(int i)
{
    int n;
    char **paths = chosen(&n);
    paths = xrealloc(paths, (size_t)(n + 1) * sizeof *paths);
    paths[n] = NULL;
    if (own_actions[i].tab)
        run_once(own_actions[i].name, own_actions[i].command, paths, files.dir);
    else
        run_behind(&own_actions[i], paths, n);
    for (int k = 0; k < n; k++)
        free(paths[k]);
    free(paths);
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
    if (ev->mods & MOD_ALT && ev->key != K_LEFT && ev->key != K_RIGHT)
        return;
    message[0] = 0;
    if (ev->mods & MOD_ALT) {
        go_back(ev->key == K_LEFT ? -1 : 1);
        return;
    }
    if (ev->mods & MOD_SHIFT) {
        int by = ev->key == K_UP ? -1 : ev->key == K_DOWN ? 1 : ev->key == K_PGUP ? 1 - preview_page()
                 : ev->key == K_PGDN ? preview_page() - 1 : ev->key == K_HOME ? -1000000 : ev->key == K_END ? 1000000 : 0;
        if (by) {
            scroll_view(by);
            return;
        }
    }
    switch (ev->key) {
    case 'J': scroll_view(preview_page() / 2); break;
    case 'K': scroll_view(-preview_page() / 2); break;
    case 'm':
        if (e && e->line) {
            say("A line that was found is shown in the whole file");
            break;
        }
        diffs = !diffs;
        show_view();
        if (!message_bad || !message[0])
            say(diffs ? "Changes are shown of files that git marks as changed" : "Files are shown as a whole");
        break;
    case 'g': shell_here(); break;
    case 'i': names_to_shell(); break;
    case 'y': copy_paths(); break;
    case '[': go_back(-1); break;
    case ']': go_back(1); break;
    case 'M': toggle_changed(); break;
    case '+': stage(true); break;
    case '-': stage(false); break;
    case 'F': ask("Find in the files:", "", search_done, NULL); break;
    case ',': open_settings(); break;
    case K_UP: case 'k': files_move(&files, -1); break;
    case K_DOWN: case 'j': files_move(&files, 1); break;
    case K_PGUP: files_move(&files, 1 - file_rows()); break;
    case K_PGDN: files_move(&files, file_rows() - 1); break;
    case K_HOME: files_move(&files, -files.nv); break;
    case K_END: files_move(&files, files.nv); break;
    case K_RIGHT: case 'l':
        if (unfold())
            break;
        open_current();
        break;
    case K_ENTER: open_current(); break;
    case K_LEFT: case 'h':
        if (fold_up())
            break;
        go_up();
        break;
    case K_BACKSPACE:
        if (files.flat)
            list_all();
        else
            go_up();
        break;
    case '~': if (getenv("HOME")) go(getenv("HOME"), NULL); break;
    case K_TAB: focus(true); break;
    case ' ':
        if (e)
            files_mark(&files, e, !e->marked);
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
        } else if (files.flat && !files_marked(&files)) {
            list_all();
        } else if (windowed && npanes && !files_marked(&files)) {
            focus(true); /* closes the window */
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
    case 'r':
        sizes_forget();
        reload();
        break;
    case 'c': take_to_clip(false); break;
    case 'x': take_to_clip(true); break;
    case 'v': paste(); break;
    case 'd': case K_DEL: trash(); break;
    case 'u': undo(); break;
    case 'n': {
        char label[60];
        here(path, sizeof path);
        snprintf(label, sizeof label, strcmp(path, files.dir) ? "New folder in %.30s:" : "New folder:", path_base(path));
        ask(label, "", folder_done, NULL);
        break;
    }
    case 'N': {
        char label[60];
        here(path, sizeof path);
        snprintf(label, sizeof label, strcmp(path, files.dir) ? "New file in %.30s:" : "New file:", path_base(path));
        ask(label, "", file_done, NULL);
        break;
    }
    case 'R': case K_F2: rename_chosen(); break;
    case 'z': count_folders(); break;
    case 'e':
        if (e && S_ISREG(e->mode) && current_path(path, sizeof path))
            edit(path, e->line);
        break;
    case 'o':
        if (e && !e->broken && current_path(path, sizeof path))
            open_apps(path);
        break;
    case 'a': open_apps(NULL); break;
    case 'b': toggle_bookmark(); break;
    case ':': open_palette(); break;
    case '$': case '!': open_shell(); break;
    case 'w': open_glance(); break;
    case '0': show_view(); break;
    case 't': open_themes(); break;
    case '?': case K_F1: help_top = 0; mode = M_HELP; break;
    case 'q':
        if (windowed && npanes)
            focus(true);
        else
            quit();
        break;
    default:
        if (load_own() && ev->key > 0 && own_of_key((uint32_t)ev->key) >= 0)
            run_own(own_of_key((uint32_t)ev->key));
        break;
    }
}

static char put_name[32]; /* the program that comes in the place of another */

static void put_in_place(void)
{
    const App *a = app_named(put_name);
    if (a)
        run_app_at(a, NULL, IN_PLACE);
}

/* From the list, which may be for the place of a program. If that has something to lose, it is asked first. */
static void start_app(const App *a, bool there)
{
    const Pane *p = index_of(replaced) >= 0 ? replaced : NULL;
    mode = M_MAIN;
    if (!p) {
        run_app_at(a, with_file[0] ? with_file : NULL, there ? THIS_TAB : NEW_TAB);
    } else if (!a->path[0] || p->told || (strcmp(p->name, "shell") == 0 && pane_idle(p))) {
        run_app_at(a, NULL, IN_PLACE);
    } else {
        snprintf(put_name, sizeof put_name, "%s", a->name);
        confirm(put_in_place, "Close %s and start %s in its place? What is not saved may be lost", called(p), a->name);
    }
}

static void start_picked(bool there)
{
    list_apps();
    if (!nlisted)
        return;
    mode = M_MAIN;
    start_app(&apps[listed[pick]], there);
}

/* A capital letter starts it on this tab. */
static void start_letter(int key)
{
    bool there = key >= 'A' && key <= 'Z';
    for (int i = 0; i < napps; i++)
        if (app_letter(&apps[i]) && app_letter(&apps[i]) == (there ? key + 32 : key)) {
            start_app(&apps[i], there);
            return;
        }
}

/* ---- the user's own programs ------------------------------------------- */

static char new_command[512], old_app[32];

static void show_own_app(const char *name)
{
    know_apps();
    mode = M_APPS;
    own_apps = true;
    searching = false;
    typed[0] = 0;
    list_apps();
    for (int i = 0; i < nlisted; i++)
        if (strcmp(apps[listed[i]].name, name) == 0)
            pick = i;
}

/* The name of a new one: the program, or the whole command if that is in the list
 * already, as with a second ssh. */
static bool name_app(char *out, size_t size)
{
    char b[sizeof new_command], *next = b;
    snprintf(b, sizeof b, "%s", new_command);
    out[0] = 0;
    for (char *w; !out[0] && (w = strsep(&next, " \t"));) /* "sudo htop -d 5" is htop */
        if (*w && !strchr(w, '=') && strcmp(w, "sudo") && strcmp(w, "doas") && strcmp(w, "env"))
            snprintf(out, size, "%s", path_base(w));
    for (int i = 0; i < 100; i++) {
        if (i)
            snprintf(out, size, i == 1 ? "%.*s" : "%.*s %d", (int)size - (i == 1 ? 1 : 4), new_command, i);
        for (char *c = out; *c; c++)
            if (*c == '[' || *c == ']')
                *c = ' ';
        for (size_t n = strlen(out); n && ((unsigned char)out[n - 1] >= 0x80 || out[n - 1] == ' ') && n + 1 >= size;)
            out[--n] = 0; /* no half of a letter at the end */
        const char *t = trim(out);
        memmove(out, t, strlen(t) + 1);
        if (out[0] && !app_named(out))
            return true;
    }
    return false;
}

static void new_app_told(const char *text)
{
    char b[96], name[31] = "";
    snprintf(b, sizeof b, "%s", text);
    know_apps();
    if (!name_app(name, sizeof name))
        complain("There are too many of them");
    else if (!app_add(name, new_command, trim(b)))
        complain("Not saved: %s", strerror(errno));
    else
        say("%s is in the list", name);
    show_own_app(name);
}

static void new_app(const char *text)
{
    char b[sizeof new_command];
    snprintf(b, sizeof b, "%s", text);
    const char *s = trim(b);
    if (!*s)
        return;
    snprintf(new_command, sizeof new_command, "%s", s);
    for (int i = 0; i < napps; i++)
        if (strcmp(apps[i].command, new_command) == 0) {
            complain("%s is already in the list%s", new_command, apps[i].family ? " of the dc programs" : "");
            return;
        }
    if (!app_there(new_command)) {
        new_command[strcspn(new_command, " \t")] = 0;
        complain("There is no program %s", new_command);
        return;
    }
    ask("What it does, in a few words:", "", new_app_told, NULL);
}

static void remove_app(void)
{
    if (app_remove(old_app))
        say("%s is not in the list any more", old_app);
    else
        complain("Not saved: %s", strerror(errno));
    show_own_app("");
}

/* True if the key was for the list of the user's own programs. */
static bool own_apps_key(const Event *ev)
{
    if (!own_apps || searching || ev->mods & ~MOD_SHIFT)
        return false;
    list_apps();
    switch (ev->key) {
    case 'n': case '+': ask("Command of the program, such as top:", "", new_app, NULL); return true;
    case K_DEL:
        if (nlisted) {
            snprintf(old_app, sizeof old_app, "%s", apps[listed[pick]].name);
            confirm(remove_app, "Take %s out of the list? The program itself stays", old_app);
        }
        return true;
    case 'e':
        mode = M_MAIN;
        open_settings_file(apps_path(), apps_document);
        return true;
    case 'q': mode = M_MAIN; return true;
    case 'k': pick = imax(pick - 1, 0); return true;
    case 'j': pick = imin(pick + 1, imax(nlisted - 1, 0)); return true;
    }
    return ev->key > ' ' && ev->key < 127 && ev->key != '/'; /* the letters start nothing here */
}

static void other_apps(bool own)
{
    own_apps = own;
    searching = false;
    typed[0] = 0;
    pick = box.top = 0;
}

static void apps_key(const Event *ev)
{
    size_t n = strlen(typed);
    if (own_apps_key(ev))
        return;
    switch (ev->key) {
    case K_ESC:
        if (!searching)
            mode = M_MAIN;
        typed[0] = 0;
        searching = false;
        break;
    case K_UP: pick--; break;
    case K_DOWN: pick++; break;
    case K_PGUP: pick -= box.n; break;
    case K_PGDN: pick += box.n; break;
    case K_HOME: pick = 0; break;
    case K_END: pick = napps; break;
    case K_ENTER: start_picked(false); break;
    case ' ': start_picked(true); break;
    case K_TAB: other_apps(!own_apps); break;
    case K_BACKSPACE:
        searching = n > 0;
        if (n)
            typed[n - 1] = 0;
        break;
    default:
        if (ev->mods & MOD_CTRL && ev->key == 'c')
            mode = M_MAIN;
        else if (!searching && ev->key == '/')
            searching = true, pick = 0;
        else if (!searching && !(ev->mods & ~MOD_SHIFT))
            start_letter(ev->key);
        else if (ev->key > ' ' && ev->key < 127 && !ev->mods && n + 1 < sizeof typed) {
            typed[n] = (char)ev->key;
            typed[n + 1] = 0;
            pick = 0;
        }
    }
    if (mode == M_APPS)
        list_apps(); /* the choice stays in it */
}

static void keep_theme(bool for_all)
{
    char how[200], name[80];
    mode = M_MAIN;
    int now = dk_choice_save(own_config, theme_pick, for_all, how, sizeof how);
    if (now != DK_NO_THEME)
        use_theme(now);
    dk_choice_name(theme_pick, name, sizeof name);
    if (now != DK_NO_THEME)
        say("Theme %s, %s", name, how);
    else
        complain("Theme %s, %s", name, how);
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

/* The name that an action or a program is remembered by, or NULL. What ends or removes something
 * is not: it would be the first one in the list the next time, under Enter. */
static const char *used_name(const Pick *p)
{
    if (p->kind == P_APP)
        return apps[p->ref].name;
    if (p->kind == P_OWN)
        return own_actions[p->ref].name;
    if (p->kind != P_ACTION)
        return NULL;
    int key = actions[p->ref].press;
    bool ends = actions[p->ref].where == IN_DCOS ? key == 'q' || key == 'd' : actions[p->ref].where == IN_PROGRAM ? key == 'x' : actions[p->ref].where == IN_FILES && key == 'd';
    return ends ? NULL : actions[p->ref].name;
}

static void add_pick(PickKind kind, int ref, int extra)
{
    char b[PATH_SIZE];
    Pick p = {kind, ref, 0};
    int s = match(prompt.text, pick_name(&p, b, sizeof b));
    if (s < 0)
        return;
    const char *name = used_name(&p);
    if (prompt.text[0]) {
        p.score = s + extra + (name ? imin(used_times(name), 4) * 15 : 0);
    } else { /* what was used last, and then in the order of the kinds */
        int last = name ? used_place(name) : -1;
        p.score = last >= 0 ? 100 - last : -10 * (int)kind;
        if (last < 0 && in_program && kind == P_ACTION) /* what is done to programs first, and to files last */
            p.score -= actions[ref].where == IN_PROGRAM ? 0 : actions[ref].where == IN_DCOS ? 1
                       : actions[ref].where == OWN || actions[ref].press == '$' || actions[ref].press == 't' || actions[ref].press == ',' || actions[ref].press == '?' ? 2 : 3;
    }
    picks[npicks++] = p;
}

static void list_picks(void)
{
    Pick was = npicks && pick ? picks[pick] : (Pick){P_FILE, -1, 0};
    picks = xrealloc(picks, (size_t)(MAX_PANES + LEN(actions) + napps + nfound + nown + nlayouts + nbookmarks + nrecent) * sizeof *picks);
    npicks = 0;
    for (int i = 0; i < npanes; i++)
        add_pick(P_TAB, i, 120);
    for (int i = 0; i < nlayouts; i++)
        add_pick(P_LAYOUT, i, 110);
    /* Without a text only some of the last folders, not to hide the actions. */
    for (int i = 0, some = 0; i < nbookmarks + nrecent && (prompt.text[0] || i < nbookmarks || some < 4); i++) {
        bool again = strcmp(pick_folder(i), files.dir) == 0;
        for (int k = 0; i >= nbookmarks && k < nbookmarks && !again; k++)
            again = strcmp(bookmarks[k], pick_folder(i)) == 0;
        if (again)
            continue;
        add_pick(P_FOLDER, i, i < nbookmarks ? 100 : 60);
        some += i >= nbookmarks;
    }
    for (int i = 0; i < nown; i++)
        add_pick(P_OWN, i, 110);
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
    places_load();
    used_load();
    layouts_load();
    load_own();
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

/* ---- layouts ----------------------------------------------------------- */

static char layout_name[64], wanted_layout[64]; /* wanted: to be opened when there is a window */

/* The command that runs in a shell, as it could be written there, or NULL. */
static char *typed_in(const Pane *p)
{
    size_t size, n = 0;
    char *words = strcmp(p->name, "shell") == 0 && !p->told ? pane_command(p, &size) : NULL;
    if (!words)
        return NULL;
    char *line = xmalloc(4 * size + 4 * size + 1); /* quotes, and spaces between */
    for (const char *w = words; w < words + size; w += strlen(w) + 1) {
        if (n)
            line[n++] = ' ';
        n += shell_word(line + n, w);
    }
    line[n] = 0;
    free(words);
    if (can_be_typed(line))
        return line;
    free(line);
    return NULL;
}

/* A dc program without anything that the shell would understand as more than words. */
static bool may_run_again(const char *line)
{
    char name[32];
    size_t n = strcspn(line, " ");
    if (n >= sizeof name || strpbrk(line, ";&|<>$`\\\"(){}*?[]!#~"))
        return false;
    snprintf(name, sizeof name, "%.*s", (int)n, line);
    const App *a = app_named(name);
    return a && a->path[0];
}

static void save_layout(void)
{
    static Layout l;
    char dir[PATH_SIZE];
    int at[MAX_PANES]; /* of the programs in it, or -1 */
    l = (Layout){.split = split, .in_program = in_program};
    snprintf(l.dir, sizeof l.dir, "%s", files.dir);
    for (int i = 0; i < npanes; i++) {
        Pane *p = panes[i];
        at[i] = -1;
        if (p->told || p->once)
            continue;
        char *command = typed_in(p);
        if (p == pane())
            l.show = l.n;
        snprintf(dir, sizeof dir, "%s", p->dir);
        if (strcmp(p->name, "shell") == 0)
            pane_dir(p, dir, sizeof dir);
        at[i] = l.n;
        l.program[l.n++] = (LayoutProgram){xstrdup(p->name), p->file ? xstrdup(p->file) : NULL, xstrdup(dir), p->label[0] ? xstrdup(p->label) : NULL, command, command && pane_reads_keys(p) && may_run_again(command)};
    }
    for (int i = 0; i < ntabs; i++) {
        const Tab *t = &tab_list[i];
        LayoutTab *to = &l.tab[l.ntabs++];
        *to = (LayoutTab){.beside = t->beside, .sizes = {t->middle, t->inner[0], t->inner[1]}};
        for (int k = 0; k < TAB_PANES; k++) {
            int p = index_of(t->cell[k / 2][k % 2]);
            to->cell[k / 2][k % 2] = p < 0 ? -1 : at[p];
        }
        snprintf(to->label, sizeof to->label, "%s", t->label);
        if (t->group) {
            const Group *g = &groups[t->group];
            snprintf(to->group, sizeof to->group, "%s", g->name);
            to->color = g->color;
            to->folded = g->folded;
        }
    }
    for (int i = 0; i < l.n; i++)
        if (strchr(l.program[i].dir, '\n') || (l.program[i].file && strchr(l.program[i].file, '\n')))
            errno = EINVAL, l.n = -1;
    if (l.n >= 0 && !strchr(l.dir, '\n') && layout_write(layout_name, &l))
        say("Saved. dcos @%s or %s L opens it", layout_name, prefix_name);
    else
        complain("The layout was not saved: %s", strerror(errno));
    layout_free(&l);
}

static void layout_named(const char *name)
{
    if (!name[0])
        return;
    if (!layout_good_name(name)) {
        complain("That cannot be the name of a layout");
        return;
    }
    bool same = strcmp(name, layout_name) == 0;
    snprintf(layout_name, sizeof layout_name, "%s", name);
    if (!same && layout_exists(name))
        confirm(save_layout, "Replace the layout %s?", name);
    else
        save_layout();
}

/* The program of a layout that runs already, and is not in use by it. */
/* With exact a shell has to run the same command too, or none. */
static Pane *running_one(const LayoutProgram *p, Pane *const *used, int n, bool exact)
{
    char dir[PATH_SIZE];
    for (int i = 0; i < npanes; i++) {
        Pane *q = panes[i];
        bool taken = q->told || q->once || strcmp(q->name, p->name) != 0 || !q->file != !p->file
                     || (p->file && strcmp(p->file, q->file) != 0);
        for (int k = 0; k < n && !taken; k++)
            taken = used[k] == q;
        if (!taken && strcmp(p->name, "shell") == 0) {
            pane_dir(q, dir, sizeof dir);
            taken = strcmp(dir, p->dir) != 0;
            char *now = !taken && exact ? typed_in(q) : NULL;
            if (!taken && exact)
                taken = p->typed && now ? strcmp(p->typed, now) != 0 : p->typed || now;
            free(now);
        }
        if (!taken)
            return q;
    }
    return NULL;
}

static void open_layout(const char *name)
{
    static Layout l;
    Pane *got[LAYOUT_MAX] = {0};
    char group[32];
    int missing = 0, waiting = 0;
    if (!layout_read(name, &l)) {
        complain("The layout %s cannot be opened: %s", name, strerror(errno));
        layout_free(&l);
        return;
    }
    if (!go(l.dir, NULL)) { /* which tells why */
        layout_free(&l);
        return;
    }
    snprintf(layout_name, sizeof layout_name, "%s", name);
    save_split(); /* that of the layout is only for now */
    split = l.split;
    zoom = false;
    many_tabs = true;
    for (int i = 0; i < l.n; i++)
        got[i] = running_one(&l.program[i], got, l.n, true);
    for (int i = 0; i < l.n; i++) {
        const LayoutProgram *p = &l.program[i];
        App *a = app_named(p->name);
        const char *command = !strcmp(p->name, "shell") ? login_shell() : !strcmp(p->name, "editor") ? other_editor()
                              : !strncmp(p->name, "./", 2) ? p->file && can_run(p->file) && run_always(p->file) ? "exec" : NULL
                              : a && a->path[0] ? a->command : NULL;
        char root[PATH_SIZE + 64];
        const char *with;
        if (command && a && command == a->command && !p->file && app_needs_root(a) && app_as_root(a, root, sizeof root, &with))
            command = root; /* it asks for the password in its tab */
        if (!got[i])
            got[i] = running_one(p, got, l.n, false);
        if (!got[i] && command && start_pane(p->name, command, p->file, NULL, p->dir)) { /* the same program may be there twice */
            got[i] = pane();
            if (p->typed && p->typed[0] && !strcmp(p->name, "shell") && can_be_typed(p->typed)) {
                bool again = p->runs && may_run_again(p->typed); /* others wait for Enter */
                char *line = xmalloc(strlen(p->typed) + 2);
                sprintf(line, "%s%s", p->typed, again ? "\r" : "");
                got[i]->later = line;
                waiting += !again;
            }
        }
        if (got[i] && p->label && good_label(p->label))
            set_label(got[i]->label, p->label);
        missing += !got[i];
    }
    many_tabs = false;
    Pane *now = l.n && got[l.show] ? got[l.show] : pane();
    for (int i = 0; i < l.ntabs; i++) {
        const LayoutTab *from = &l.tab[i];
        Tab t = {.beside = from->beside, .middle = from->sizes[0], .inner = {from->sizes[1], from->sizes[2]}};
        for (int k = 0; k < TAB_PANES; k++) {
            int p = from->cell[k / 2][k % 2];
            if (p < 0 || !got[p])
                continue;
            take_from_tab(got[p]);
            t.cell[k / 2][k % 2] = got[p];
        }
        tab_tidy(&t);
        set_label(t.label, from->label);
        set_label(group, from->group);
        if (t.last && group[0] && (t.group = group_named(group, true))) {
            groups[t.group].color = iclamp(from->color, 0, GROUPS - 1);
            groups[t.group].folded = from->folded;
        }
        if (t.last)
            tab_list[ntabs++] = t;
    }
    line_up(now);
    show_pane(index_of(now));
    focus(l.in_program);
    if (missing)
        complain("Layout %s: %d of its programs could not be started", name, missing);
    else if (waiting)
        say("Layout %s. Enter starts the command that is written in %s", name, waiting > 1 ? "each shell" : "the shell");
    else
        say("Layout %s", name);
    layout_free(&l);
}

static char removing[64];

static void remove_layout(void)
{
    if (layout_remove(removing))
        say("The layout %s is removed", removing);
    else
        complain("%s: %s", removing, strerror(errno));
}

static void open_layouts(void)
{
    static Layout l;
    layouts_load();
    kept = xrealloc(kept, (size_t)(nlayouts + 1) * sizeof *kept);
    pick = box.top = 0;
    for (int i = 0; i < nlayouts; i++) {
        Kept *k = &kept[i];
        size_t n = 0;
        if (!strcmp(layouts[i], layout_name))
            pick = i;
        k->programs[0] = k->dir[0] = 0;
        if (layout_read(layouts[i], &l)) {
            path_short(k->dir, sizeof k->dir, l.dir);
            for (int p = 0; p < l.n && n < sizeof k->programs; p++)
                n += (size_t)snprintf(k->programs + n, sizeof k->programs - n, "%s%s", p ? ", " : "", l.program[p].label ? l.program[p].label : l.program[p].name);
        } else {
            snprintf(k->programs, sizeof k->programs, "%s", strerror(errno));
        }
        layout_free(&l);
    }
    mode = M_LAYOUTS;
}

static void remove_and_list(void)
{
    remove_layout();
    open_layouts();
}

static void layouts_key(const Event *ev)
{
    char name[64];
    switch (ev->key) {
    case K_ESC: case 'q': mode = M_MAIN; return;
    case 's':
        mode = M_MAIN;
        ask("Name of the layout:", layout_name, layout_named, NULL);
        return;
    }
    if (!nlayouts)
        return;
    switch (ev->key) {
    case K_ENTER:
        mode = M_MAIN;
        snprintf(name, sizeof name, "%s", layouts[pick]);
        open_layout(name);
        return;
    case K_DEL:
        mode = M_MAIN;
        snprintf(removing, sizeof removing, "%s", layouts[pick]);
        confirm(remove_and_list, "Remove the layout %s?", removing);
        return;
    case K_UP: case 'k': pick = (pick + nlayouts - 1) % nlayouts; break;
    case K_DOWN: case 'j': pick = (pick + 1) % nlayouts; break;
    case K_HOME: pick = 0; break;
    case K_END: pick = nlayouts - 1; break;
    }
}

static void use_icons(bool yes)
{
    icons = yes;
    if (dk_set(own_config, "icons", icons ? "yes" : "no") == 0)
        say(icons ? "Icons are shown" : "Icons are not shown");
    else
        complain("Not saved: %s", strerror(errno));
}

static void icons_seen(void) { use_icons(true); }
static void icons_not_seen(void) { complain("The terminal needs a Nerd Font. The README tells how to install one, under Icons"); }

/* A terminal does not tell what its font has: the user has to look. The latter
 * icon is not in the old versions of Nerd Fonts. */
static void toggle_icons(void)
{
    if (icons) {
        use_icons(false);
    } else if (ascii_only) {
        complain("With ASCII characters alone there are no icons");
    } else {
        confirm(icons_seen, "Do you see a folder and a memory chip?  " I_FOLDER "  " I_MEMORY);
        refused = icons_not_seen;
    }
}

static void toggle_follow_shell(void)
{
    follow_shell = !follow_shell;
    if (dk_set(own_config, "follow_shell", follow_shell ? "yes" : "no") == 0)
        say(follow_shell ? "The files follow cd in the shell" : "The files stay where they are");
    else
        complain("Not saved: %s", strerror(errno));
}

static void set_idle(void)
{
    char v[16];
    saver_after = saver_after ? 0 : 10;
    snprintf(v, sizeof v, "%d", saver_after);
    if (dk_set(own_config, "saver", v) != 0)
        complain("Not saved: %s", strerror(errno));
    else if (saver_after)
        say("The screensaver starts after %d minutes without a key", saver_after);
    else
        say("The screensaver does not start by itself");
}

static void next_files_place(void)
{
    static const char *const told[] = {"The files are a tab", "The files are in a window", "The files are at the left side"};
    int to = (files_place() + 1) % FILES_PLACES;
    windowed = to != FILES_SIDE;
    framed = to == FILES_WINDOW;
    viewing = false;
    focus(in_program);
    if (dk_set(own_config, "files", files_name[to]) == 0)
        say(windowed ? "%s. %s f opens them" : "%s", told[to], prefix_name);
    else
        complain("Not saved: %s", strerror(errno));
}

static void files_key(const Event *ev);

static void do_own(int what)
{
    switch (what) {
    case OWN_LOAD: toggle_load(); break;
    case OWN_SAVE: ask("Name of the layout:", layout_name, layout_named, NULL); break;
    case OWN_SAVER: start_saver(); break;
    case OWN_IDLE: set_idle(); break;
    case OWN_SHELL: toggle_follow_shell(); break;
    case OWN_RUN: toggle_run(); break;
    case OWN_ICONS: toggle_icons(); break;
    case OWN_WINDOW: next_files_place(); break;
    case OWN_ACTIONS: edit_own(); break;
    case OWN_MODULES: edit_timed(); break;
    case OWN_PROGRAMS: open_apps(NULL); own_apps = true; break;
    case OWN_SETTINGS: edit_settings(); break;
    case OWN_PLAY: tell_dcamp("toggle"); break;
    case OWN_NEXT: tell_dcamp("next"); break;
    case OWN_PREVIOUS: tell_dcamp("previous"); break;
    case OWN_PLAYER: next_player(); break;
    case OWN_GROUP_NAME:
        if (own_group()) {
            grouped = pane();
            ask("New name of the group:", groups[own_group()].name, group_renamed, NULL);
        }
        break;
    case OWN_GROUP_COLOR: {
        int g = own_group();
        groups[g].color = g ? (groups[g].color + 1) % GROUPS : 0;
        break;
    }
    default:
        fold_part(what - OWN_FOLD);
        if (!side_panel())
            say("The parts fold when the panel is at the side");
        break;
    }
}

/* Del on a layout or a bookmark. */
static void remove_pick(void)
{
    Pick p = npicks ? picks[pick] : (Pick){P_ACTION, 0, 0};
    if (p.kind == P_LAYOUT) {
        snprintf(removing, sizeof removing, "%s", layouts[p.ref]);
        close_palette();
        confirm(remove_layout, "Remove the layout %s?", removing);
    } else if (p.kind == P_FOLDER && p.ref < nbookmarks) {
        char dir[PATH_SIZE];
        snprintf(dir, sizeof dir, "%s", bookmarks[p.ref]);
        if (bookmark_toggle(dir) < 0)
            complain("Not saved: %s", strerror(errno));
        list_picks();
    }
}

static void do_pick(bool show)
{
    char path[PATH_SIZE], dir[PATH_SIZE];
    if (!npicks)
        return;
    Pick p = picks[pick];
    if (show && p.kind != P_FILE && p.kind != P_APP)
        return;
    bool ok = p.kind == P_FILE ? path_join(path, sizeof path, files.dir, found[p.ref])
              : p.kind == P_FOLDER ? fmt(path, sizeof path, "%s", pick_folder(p.ref))
              : p.kind == P_LAYOUT ? fmt(path, sizeof path, "%s", layouts[p.ref]) : true;
    if (used_name(&p))
        used_add(used_name(&p));
    close_palette();
    if (!ok) {
        complain("The path is too long");
        return;
    }
    switch (p.kind) {
    case P_TAB: show_pane(p.ref); break;
    case P_APP: run_app_at(&apps[p.ref], NULL, show ? THIS_TAB : NEW_TAB); break;
    case P_OWN: run_own(p.ref); break;
    case P_LAYOUT: open_layout(path); break;
    case P_FOLDER:
        focus(false);
        if (go(path, NULL))
            place_used(path);
        break;
    case P_ACTION: {
        Event ev = {.type = EV_KEY, .key = actions[p.ref].press};
        if (actions[p.ref].where == OWN) {
            do_own(actions[p.ref].press);
        } else if (after_prefix(p.ref) || (windowed && strchr("$t,?w", ev.key))) { /* these do not need the files */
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
    case K_DEL:
        if (prompt.text[prompt.at])
            prompt_key(ev);
        else
            remove_pick();
        return;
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
    int n = dk_theme_count() + 1, to = pick;
    switch (ev->key) {
    case K_ENTER: case 's': case K_ESC: case 'q':
        if (ev->key == K_ENTER || ev->key == 's')
            keep_theme(ev->key == 's');
        else
            use_theme(theme_before);
        mode = M_MAIN;
        if (from_settings)
            open_settings();
        return;
    case K_UP: case 'k': case 'T': to = (pick + n - 1) % n; break;
    case K_DOWN: case 'j': case 't': to = (pick + 1) % n; break;
    case K_HOME: to = 0; break;
    case K_END: to = n - 1; break;
    case K_PGUP: to = imax(pick - box.n, 0); break;
    case K_PGDN: to = imin(pick + box.n, n - 1); break;
    }
    if (to != pick)
        use_theme((pick = to) - 1);
}

static void close_news(void)
{
    nnews = older_news = 0;
    mode = M_MAIN;
}

/* Moving in the files, with the keys or the mouse, brings their preview. */
static void follow_files(bool before)
{
    static char dir[PATH_SIZE];
    static int at;
    if (before) {
        snprintf(dir, sizeof dir, "%s", files.dir);
        at = files.cur;
    } else if (follow && npanes && !in_program && !windowed && !alone() && (at != files.cur || strcmp(dir, files.dir) != 0)) {
        viewing = true;
        dirty = true;
    }
}

static void take_key(const Event *ev);

static void question_key(const Event *ev);
static void question_click(int x, int y);

static void key(const Event *ev)
{
    bool in_files = !saver && (mode == M_MAIN || mode == M_PROMPT || (mode == M_PALETTE && ev->key == K_TAB));
    if (in_files)
        follow_files(true);
    take_key(ev);
    if (in_files)
        follow_files(false);
}

static void take_key(const Event *ev)
{
    if (saver) { /* which may be locked: nothing else gets the key */
        char b[32];
        pane_send(saver, b, (size_t)vt_key(saver->vt, ev->key, ev->mods, b));
        return;
    }
    cards_wait(now_ms(), true);
    if (carry.p) { /* a key lets go of what the mouse has */
        carry.p = NULL;
        carry.on = false;
        if (ev->key == K_ESC)
            return;
    }
    switch (mode) {
    case M_BOOT: mode = M_MAIN; open_news(); return;
    case M_NEWS: close_news(); return;
    case M_APPS: apps_key(ev); return;
    case M_THEMES: themes_key(ev); return;
    case M_SESSIONS: sessions_key(ev); return;
    case M_LAYOUTS: layouts_key(ev); return;
    case M_ASKED: question_key(ev); return;
    case M_SETTINGS: settings_key(ev); return;
    case M_PALETTE: palette_key(ev); return;
    case M_GLANCE: glance_key(ev); return;
    case M_MOVE: move_key(ev); return;
    case M_PANEL: panel_key(ev); return;
    case M_PROMPT: prompt_key(ev); return;
    case M_CONFIRM:
        if (ev->key == 'y' || ev->key == 'Y') {
            mode = asked_in;
            confirmed();
        } else if (ev->key == 'n' || ev->key == 'N' || ev->key == K_ESC || ev->mods & MOD_CTRL) {
            mode = asked_in;
            if (refused)
                refused();
        } else if (answered) {
            for (int i = 0; i < nanswers; i++)
                if (ev->key == answers[i].key[0]) {
                    mode = asked_in;
                    answered(ev->key);
                    break;
                }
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
        hint_at = now_ms() + 500;
        message[0] = 0;
    } else if (reading.p) {
        reading_key(ev);
    } else if (in_program) {
        if (now_ms() >= notice_until)
            message[0] = 0;
        send_key(ev);
    } else {
        files_key(ev);
    }
}

/* ---- mouse ------------------------------------------------------------- */

static void box_mouse(const Event *ev)
{
    if (mode == M_ASKED && ev->act == MA_DOWN) {
        question_click(ev->x, ev->y);
        return;
    }
    if (ev->act == MA_WHEEL && mode == M_HELP) {
        help_top += ev->wheel * 3;
    } else if (ev->act == MA_WHEEL) {
        Event k = {.type = EV_KEY, .key = ev->wheel < 0 ? K_UP : K_DOWN};
        key(&k);
    } else if (ev->act == MA_DOWN) {
        bool in = ev->x >= box.x && ev->x < box.x + box.w && ev->y >= box.y && ev->y < box.y + box.h;
        int row = ev->y - box.y - (mode == M_THEMES || mode == M_SESSIONS || mode == M_LAYOUTS ? 1 : 3);
        if (mode == M_SESSIONS) {
            if (!in) {
                close_sessions();
            } else if (row >= 0 && row < box.n && box.top + row < noffered) {
                pick = box.top + row;
                sessions_key(&(Event){.type = EV_KEY, .key = K_ENTER});
            }
            return;
        }
        if (mode == M_SETTINGS) {
            settings_click(ev->x, in ? ev->y - box.y - 1 : -1);
            return;
        }
        if (mode == M_LAYOUTS) {
            if (!in) {
                mode = M_MAIN;
            } else if (row >= 0 && row < box.n && box.top + row < nlayouts) {
                pick = box.top + row;
                layouts_key(&(Event){.type = EV_KEY, .key = K_ENTER});
            }
            return;
        }
        if (mode == M_PALETTE) {
            if (!in) {
                close_palette();
            } else if (row >= 0 && row < box.n && box.top + row < npicks) {
                pick = box.top + row;
                do_pick(false);
            }
            return;
        }
        if (mode == M_NEWS) {
            close_news();
        } else if (mode == M_BOOT || mode == M_HELP || (!in && mode == M_APPS)) {
            mode = M_MAIN;
        } else if (mode == M_APPS && row == -2) {
            if (!searching && ev->x >= apps_tabs[0] && ev->x < apps_tabs[2])
                other_apps(ev->x >= apps_tabs[1]);
        } else if (!in) {
            use_theme(theme_before);
            mode = M_MAIN;
        } else if (row >= 0 && row < box.n && box.top + row < (mode == M_APPS ? nlisted : dk_theme_count() + 1)) {
            bool again = pick == box.top + row;
            pick = box.top + row;
            if (mode == M_APPS)
                start_picked(ev->btn == 2);
            else if (again)
                keep_theme(false);
            else
                use_theme(pick - 1);
        }
    }
}

/* A click ends dcsaver as a key does. Esc does not open it when it is locked. */
static void end_dcsaver(Pane *p) { pane_send(p, "\x1b", 1); }

/* On the list of the files. */
static void files_mouse(const Event *ev)
{
    Area a = files_area();
    int y = ev->y - a.y, row = files.top + y - 1;
    follow_files(true);
    if (ev->act == MA_WHEEL) {
        files_move(&files, ev->wheel * 3);
    } else if (ev->act == MA_DOWN) {
        focus(false);
        prefixed = false;
        if (y == 0) {
            if (ev->clicks == 2)
                go_up();
        } else if (y < a.h && row < files.nv) {
            message[0] = 0;
            files.cur = row;
            Entry *e = files_at(&files, row);
            int sign = a.x + 1 + indent(e, name_width(a.w)) - 2;
            if (ev->btn == 1 && e->dir && (ev->x == sign || ev->x == sign + 1))
                fold(!e->opened);
            else if (ev->btn == 1 && ev->clicks == 2)
                open_current();
            else if (ev->btn == 3)
                files_mark(&files, e, !e->marked);
        }
    }
    follow_files(false);
}

/* Shows a program that runs in a tab, or as the command of a shell. False if it does not. */
static bool show_running(const char *name)
{
    for (int i = 0; i < npanes; i++)
        if ((panes[i]->pid && strcmp(panes[i]->name, name) == 0) || (panes[i]->job && strcmp(panes[i]->job_name, name) == 0)) {
            show_pane(i);
            return true;
        }
    return false;
}

/* The dcamp with this name, which it tells in its title. */
static bool show_player(const char *name)
{
    char title[80];
    snprintf(title, sizeof title, "dcamp%s%s", name[0] ? ": " : "", name);
    for (int i = 0; i < npanes; i++)
        if (panes[i]->vt && strcmp(panes[i]->vt->title, title) == 0
            && ((panes[i]->pid && strcmp(panes[i]->name, "dcamp") == 0) || (panes[i]->job && strcmp(panes[i]->job_name, "dcamp") == 0))) {
            show_pane(i);
            return true;
        }
    return !name[0] && !song_others() && show_running("dcamp");
}

/* name: the container to go to, or NULL. dcdocker takes it as its file since version 0.4,
 * and one that runs cannot be told to go to another. */
static void show_containers(const char *name)
{
    App *a = app_named("dcdocker");
    int major = 0, minor = 0;
    if (!a)
        return;
    if (name && a->path[0] && sscanf(a->version, "%d.%d", &major, &minor) == 2 && (major || minor >= 4)) {
        for (int i = 0; i < npanes; i++)
            if (panes[i]->pid && panes[i]->file && strcmp(panes[i]->name, a->name) == 0 && strcmp(panes[i]->file, name) == 0) {
                show_pane(i);
                return;
            }
        run_app(a, name);
    } else if (!show_running(a->name)) {
        run_app(a, NULL);
    }
}

static void container_news(const char *text)
{
    if (!docker_news)
        return;
    notice(true, "%s", text);
}

static void panel_mouse(const Event *ev)
{
    char t[32];
    int ref = 0;
    Spot on = panel_at(ev->x, ev->y, &ref);
    prefixed = false;
    if (ev->act == MA_WHEEL) {
        if ((on >= ON_SONG && on <= ON_VOLUME) || (on == ON_FOLD && ref == FOLD_SONG)) {
            int step = ev->wheel < 0 ? 5 : -5;
            snprintf(t, sizeof t, "volume %+d", step);
            if (!song_get()->output[0] && sound_change(step, redraw))
                sound_at = now_ms() + 1000; /* the wheel may still turn */
            else
                tell_dcamp(t);
        } else if ((on == ON_PLAYER || on == ON_PLAYER_TOGGLE) && ref >= 0) {
            snprintf(t, sizeof t, "volume %+d", ev->wheel < 0 ? 5 : -5);
            song_tell(ref, t, redraw);
        }
        return;
    }
    if (on == ON_PROGRAM && ref >= MAX_PANES) { /* the name of a tab */
        if (ref - MAX_PANES >= ntabs || ev->btn > 2)
            return;
        message[0] = 0;
        show_tab(ref - MAX_PANES);
        if (ev->btn == 2)
            ask_close_tab(ref - MAX_PANES);
        return;
    }
    if (on == ON_PROGRAM && ev->btn == 2) {
        ask_close_of(ref);
        return;
    }
    if (ev->btn != 1)
        return;
    message[0] = 0;
    App *a = app_named("dcmon");
    switch (on) {
    case ON_LOAD:
        if (a)
            run_app(a, NULL);
        break;
    case ON_DOCKER: show_containers(panel_container(ref)); break;
    case ON_TASK: /* it opens with the task that the clock runs for */
        if (!show_running("dcboard") && (a = app_named("dcboard")))
            run_app(a, NULL);
        break;
    case ON_ZEN:
        if (!show_running("dczen") && (a = app_named("dczen")))
            run_app(a, NULL);
        break;
    case ON_FOLIO:
        if (!show_running("dcfolio") && (a = app_named("dcfolio")))
            run_app(a, NULL);
        break;
    case ON_WAR:
        if (!show_running("dcwar") && (a = app_named("dcwar")))
            run_app(a, NULL);
        break;
    case ON_RSS:
        if (!show_running("dcrss") && (a = app_named("dcrss")))
            run_app(a, NULL);
        break;
    case ON_SONG:
        if (!show_player(song_get()->player))
            say("dcamp runs outside this dcos");
        break;
    case ON_PLAYER:
        if (ref < 0)
            next_player();
        else
            song_select(ref, redraw);
        break;
    case ON_PLAYER_TOGGLE: song_tell(ref, "toggle", redraw); break;
    case ON_TOGGLE: tell_dcamp("toggle"); break;
    case ON_PREVIOUS: tell_dcamp("previous"); break;
    case ON_NEXT: tell_dcamp("next"); break;
    case ON_TIME:
        snprintf(t, sizeof t, "seek %d", ref);
        tell_dcamp(t);
        break;
    case ON_PROGRAM: show_pane(ref); break;
    case ON_FOLD: fold_part(ref); break;
    case ON_MODULE:
        if (module_owner(ref))
            show_pane(index_of(module_owner(ref)));
        timed_again(ref);
        break;
    case ON_MODULE_FOLD: /* only as long as it is there: the settings do not know its name */
        if (module_of(ref))
            module_of(ref)->folded = !module_of(ref)->folded;
        dirty = true;
        break;
    case ON_MODULE_PREVIOUS: press_module(ref, DO_PREVIOUS, 0); break;
    case ON_MODULE_PAUSE: press_module(ref, DO_PAUSE, 0); break;
    case ON_MODULE_NEXT: press_module(ref, DO_NEXT, 0); break;
    case ON_MODULE_TIME: press_module(ref, DO_SEEK, panel_second()); break;
    case ON_MODULE_BUTTON: case ON_MODULE_BUTTON_2: case ON_MODULE_BUTTON_3:
        press_module(ref, DO_BUTTON + (ModuleDo)(on - ON_MODULE_BUTTON), 0);
        break;
    case ON_VOLUME: case ON_NOTHING: break;
    }
}

/* Only the terminal can read the clipboard, and many paste with the right button:
 * after one click the terminal has the mouse for a while, so the next one pastes. */
static uint64_t mouse_back; /* when dcos takes the mouse again, or 0 */
static const char click_again[] = "Click again to paste. Shift+Insert does it at once in most terminals";

static void lend_mouse(void)
{
    term_mouse(false);
    mouse_back = now_ms() + 5000;
    say("%s", click_again);
}

static void take_mouse(void)
{
    if (!mouse_back)
        return;
    mouse_back = 0;
    term_mouse(true);
    if (strcmp(message, click_again) == 0) {
        message[0] = 0;
        dirty = true;
    }
}

static void welcome_user(void)
{
    if (windowed) {
        snprintf(welcome, sizeof welcome, "%d of %d dc programs ready", apps_found(), apps_family());
    } else if (mode != M_BOOT) {
        snprintf(welcome, sizeof welcome, "%d of %d dc programs ready. Press ? for help", apps_found(), apps_family());
        say("%s", welcome);
    }
}

static void look_after_welcome(uint64_t t)
{
    if (!welcome[0] || mode == M_BOOT || !term_attached())
        return;
    if (!welcome_end)
        welcome_end = t + WELCOME_MS;
    if (t < welcome_end)
        return;
    if (strcmp(message, welcome) == 0)
        message[0] = 0;
    dirty = true;
    welcome[0] = 0;
    welcome_end = 0;
}

/* A click on a card goes to the tab that it tells of, and one on the cross does not. */
static bool cards_mouse(const Event *ev)
{
    static bool pressed; /* the button that goes up is not for the program below */
    bool mine = pressed && ev->act != MA_WHEEL;
    if (ev->act == MA_UP)
        pressed = false;
    if (ev->act != MA_DOWN)
        return mine;
    pressed = false;
    for (int i = 0; i < ncards; i++) {
        const Card *c = &cards[i];
        if (ev->x < c->x || ev->x >= c->x + c->w || ev->y < c->y || ev->y >= c->y + c->h)
            continue;
        int to = c->p && mode == M_MAIN && !(ev->y == c->y && ev->x >= c->x + c->w - 4) ? index_of(c->p) : -1;
        bool question = is_question(c) && mode == M_MAIN && !(ev->y == c->y && ev->x >= c->x + c->w - 4);
        drop_card(i);
        if (question)
            open_question();
        if (to >= 0)
            show_pane(to);
        return pressed = true;
    }
    return false;
}

/* The program at that place, or whose name is, or NULL. */
static Pane *under(int x, int y)
{
    Pane *all[TAB_PANES];
    for (int i = 0, n = npanes ? tab_panes(&tab_list[cur_tab], all) : 0; i < n; i++) {
        Area b = tab_block(&tab_list[cur_tab], all[i], field());
        if (x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h)
            return all[i];
    }
    return NULL;
}

/* A tab goes along at once. It takes a step when the mouse would be on it, or beyond it, after that. */
static void carry_tab(int x)
{
    static Tab was[MAX_PANES];
    for (int k = 0; k < 3 * MAX_TABS; k++) {
        int i = tab_index(carry.p);
        place_tabs(tabs_span());
        Span own = tab_row.tab[i];
        int by = x < own.x ? -1 : x >= own.x + own.w ? 1 : 0;
        if (!by)
            return;
        memcpy(was, tab_list, sizeof was);
        int now = tabs_step(tab_list, ntabs, i, by, groups);
        if (now < 0)
            return;
        cur_tab = now;
        place_tabs(tabs_span());
        own = tab_row.tab[now];
        if (by < 0 ? x >= own.x + own.w : x < own.x) {
            memcpy(tab_list, was, sizeof was);
            cur_tab = i;
            return;
        }
        settle(carry.p, carry.p);
    }
}

static void carry_mouse(const Event *ev)
{
    Pane *p = carry.p;
    if (index_of(p) < 0 || ev->act == MA_WHEEL || (ev->act == MA_MOVE && !ev->btn)) {
        carry.p = NULL;
        carry.on = false;
        return;
    }
    if (ev->act == MA_MOVE) {
        carry.on |= ev->x != carry.x || ev->y != carry.y;
        carry.x = ev->x;
        carry.y = ev->y;
        if (carry.on && carry.tab)
            carry_tab(ev->x);
        return;
    }
    Drop d = ev->act == MA_UP && carry.on && !carry.tab ? drop_at(ev->x, ev->y) : (Drop){0};
    carry.p = NULL;
    carry.on = false;
    switch (d.to) {
    case SWAPPED:
        tab_swap(&tab_list[cur_tab], p, d.with);
        settle(p, p);
        break;
    case TO_TAB: to_tab(p, d.tab); break;
    case OWN_TAB: own_tab(p); break;
    case NOWHERE_THERE: break;
    }
}

static void mouse(const Event *ev)
{
    static enum { NOT, SIDE, MIDDLE, PANEL } dragging;
    static int dragged; /* which one of the lines between the programs */
    static const Pane *held; /* a button was pressed on it */
    static const Pane *pressed; /* the same, if the mouse chooses text there */
    static TextSpot press;
    if (saver) {
        if (ev->act == MA_DOWN)
            end_dcsaver(saver);
        return;
    }
    if (W < MIN_W || H < MIN_H || cards_mouse(ev) || mode == M_PROMPT)
        return;
    look_after_film();
    if (film) {
        char b[32];
        int n = vt_mouse(film->vt, ev->act, ev->btn, ev->wheel, ev->mods, iclamp(ev->x, 0, W - 1), iclamp(ev->y, 0, H - 1), b);
        pane_send(film, b, (size_t)n);
        return;
    }
    if (mode == M_CONFIRM) {
        int x = ev->x - answers_x;
        for (int i = 0; ev->act == MA_DOWN && ev->y == H - 1 && x >= 0 && i < nanswers; x -= answer_width(i++))
            if (x < answer_width(i) - 2) {
                key(&(Event){.type = EV_KEY, .key = answers[i].key[0]});
                break;
            }
        return;
    }
    if (mode == M_MOVE && ev->act == MA_DOWN)
        end_move();
    if (mode == M_PANEL && ev->act == MA_DOWN)
        end_panel();
    if (mode == M_GLANCE) {
        glance_mouse(ev);
        return;
    }
    if (mode == M_MOVE || mode == M_PANEL)
        return;
    if (carry.p) {
        carry_mouse(ev);
        return;
    }
    if (mode != M_MAIN) {
        box_mouse(ev);
        return;
    }
    if (ev->act == MA_DOWN && prefixed && keys_box.n) {
        int x = ev->x - keys_box.x, y = ev->y - keys_box.y;
        int i = x >= 0 && x < keys_box.cols * key_width() && y >= 0 && y < keys_box.rows ? keys_box.of[x / key_width()][y] : KEY_NONE;
        if (i >= 0) {
            Event k = {.type = EV_KEY, .key = after_keys[i].press};
            if (k.key)
                prefix_command(&k);
            return;
        }
        prefixed = false;
    }
    if (ev->act == MA_UP)
        dragging = NOT;
    if (window_open() ? view_area().w && ev->act == MA_DOWN && ev->x == view_area().x - 1 && ev->y >= view_area().y
                            && ev->y < view_area().y + view_area().h
                      : !windowed && !alone() && ev->act == MA_DOWN && ev->x == files_area().x + files_area().w
                            && ev->y >= files_area().y && ev->y < end_row()) {
        dragging = SIDE;
        return;
    }
    if (dragging == MIDDLE) {
        if (ev->act == MA_MOVE) {
            Line lines[3];
            if (both() && dragged < tab_lines(&tab_list[cur_tab], field(), lines)) {
                const Line *l = &lines[dragged];
                *l->at = iclamp((((l->column ? ev->x : ev->y) - l->from) * 100 + l->whole - 1) / l->whole, 10, 90);
                fit_panes();
            }
        }
        return;
    }
    if (dragging) {
        if (ev->act == MA_MOVE) {
            Area a = inside_window();
            if (dragging == PANEL)
                set_panel_width(left_panel() ? ev->x : W - 1 - ev->x);
            else if (windowed)
                set_split(((ev->x - a.x) * 100 + a.w - 1) / a.w);
            else
                set_split(((ev->x - first_column()) * 100 + W - 1) / W);
        }
        return;
    }
    Area l = files_area(), v = view_area(), win = window_area();
    if (window_open()) {
        bool in = ev->x >= win.x && ev->x < win.x + win.w && ev->y >= win.y && ev->y < win.y + win.h;
        if (in && v.w && ev->x >= v.x) {
            if (ev->act == MA_WHEEL)
                preview_scroll(ev->wheel * 3);
            return;
        }
        if (in) {
            if (ev->y >= l.y && ev->y < l.y + l.h && ev->x >= l.x && ev->x < l.x + l.w)
                files_mouse(ev);
            return;
        }
        if (ev->act != MA_DOWN && framed)
            return;
        if (framed && ev->y > 0 && !(panel_seen() && panel_at(ev->x, ev->y, &(int){0}))) {
            focus(true); /* a click beside it closes it */
            return;
        }
    } else if (!windowed && (!alone() || !in_program) && ev->x >= l.x && ev->x < l.x + l.w && ev->y >= l.y && ev->y < end_row()) {
        files_mouse(ev);
        return;
    }
    bool beside = ev->y > 0 && ev->y < end_row(); /* a panel at a side has these lines */
    if (side_panel() && ev->act == MA_DOWN && ev->x == (left_panel() ? left_panel() : W - right_panel() - 1) && beside) {
        dragging = PANEL;
        return;
    }
    if (ev->act == MA_DOWN || ev->act == MA_WHEEL) {
        if ((right_panel() && ev->x > W - right_panel() - 1 && beside) || (ev->x < left_panel() && beside)
            || (ev->y > 0 && ev->y < first_row()) || (ev->y >= end_row() && ev->y < H - 1)
            || (ev->y == H - 1 && panel_seen() && panel_at(ev->x, ev->y, &(int){0}) == ON_VOLUME)) {
            panel_mouse(ev);
            return;
        }
        if (ev->act == MA_DOWN && ev->btn == 1 && ev->y == H - 1 && ev->x >= told_version.x && ev->x < told_version.x + told_version.w) {
            update_asked = true;
            return;
        }
        if (ev->act == MA_DOWN && ev->btn == 1 && ev->y == H - 1 && ev->x >= told_question.x && ev->x < told_question.x + told_question.w) {
            open_question();
            return;
        }
        if (ev->act == MA_DOWN && ev->btn == 1 && ev->y == H - 1 && ev->x >= told_zoom.x && ev->x < told_zoom.x + told_zoom.w) {
            toggle_zoom();
            return;
        }
        if (windowed && ev->act == MA_DOWN && ev->y == 0 && ev->x >= place_x) {
            focus(!in_program);
            return;
        }
    }
    Pane *p = pane();
    if (!windowed && ev->act == MA_WHEEL && ev->y > 0 && (!p || (viewing && !(both() && under(ev->x, ev->y) && !behind_view(under(ev->x, ev->y)))))) {
        preview_scroll(ev->wheel * 3);
        return;
    }
    if (!p || ((ev->y >= end_row() || (ev->y > 0 && ev->y < first_row())) && !held))
        return;
    if (ev->y == 0) {
        bool on_cross = false;
        int t = ev->act == MA_DOWN ? tab_at(tabs_span(), ev->x, &on_cross) : NO_TAB;
        if (t == VIEW_TAB && window_open())
            focus(true);
        else if (t == VIEW_TAB)
            show_view();
        if (t >= 0 && (ev->btn == 2 || (ev->btn == 1 && on_cross))) {
            show_tab(t);
            ask_close_tab(t);
        } else if (t >= 0) {
            show_tab(t);
            if (ev->btn == 1) {
                carry.p = pane();
                carry.tab = true;
                carry.x = ev->x;
                carry.y = ev->y;
            }
        } else if (t < GROUP_TAB && ev->btn == 1) {
            fold_group(GROUP_TAB - t);
        }
        return;
    }
    if (both()) {
        Line lines[3];
        int n = tab_lines(&tab_list[cur_tab], field(), lines);
        Pane *there = under(ev->x, ev->y);
        bool name = there && !behind_view(there) && ev->y == area(there).y - 1;
        for (int i = 0; i < n && ev->act == MA_DOWN && ev->btn == 1; i++) {
            const Line *k = &lines[i];
            if (viewing && k->half == 0) /* the preview is over it */
                continue;
            int on = !k->column || edges() != AS_FRAMES ? 0 : ev->x == k->x + 1; /* two frames are side by side there */
            if (k->column ? ev->x == k->x + on && ev->y >= k->y && ev->y < k->y + k->n : ev->y == k->y && ev->x >= k->x && ev->x < k->x + k->n) {
                dragging = MIDDLE;
                dragged = i;
            }
        }
        if (ev->act == MA_DOWN && name) {
            bool on_cross = false;
            for (int i = 0; i < ncrosses; i++)
                on_cross |= crosses[i].p == there && ev->btn == 1 && ev->x >= crosses[i].x && ev->x < crosses[i].x + 3;
            show_pane(index_of(there));
            if (on_cross || ev->btn == 2) {
                dragging = NOT;
                ask_close();
                return;
            }
            for (int i = 0; i < ntitles && ev->btn == 1; i++)
                if (titles[i].p == there && ev->x >= titles[i].x && ev->x < titles[i].x + titles[i].w) {
                    dragging = NOT; /* the rest of the line moves the line */
                    carry.p = there;
                    carry.tab = false;
                    carry.x = ev->x;
                    carry.y = ev->y;
                }
            return;
        }
        if (dragging == MIDDLE || (!there && !held))
            return;
        if (ev->act == MA_DOWN && there && !behind_view(there)) { /* on its frame, or beside it */
            Area a = area(there);
            if (ev->x < a.x || ev->x >= a.x + a.w || ev->y >= a.y + a.h) {
                show_pane(index_of(there));
                return;
            }
        }
        p = there ? there : p;
    }
    if (viewing && !seen(p) && ev->act != MA_UP)
        return; /* the preview does not use the mouse */
    /* What began in one program goes on there. */
    if (ev->act == MA_DOWN)
        held = p;
    else if (index_of(held) >= 0 && (ev->act == MA_UP || (ev->act == MA_MOVE && ev->btn)) && seen(held))
        p = panes[index_of(held)];
    if (ev->act == MA_UP)
        held = NULL;
    for (int i = 0; i < nsigns && ev->act == MA_DOWN && ev->btn == 1 && p->vt->mouse == VM_NONE; i++)
        if (signs[i].p == p && signs[i].y == ev->y && ev->x >= signs[i].x) {
            bool again = p->block == signs[i].id;
            show_pane(index_of(p));
            message[0] = 0;
            prefixed = choose_block(p, signs[i].id); /* its keys are at hand */
            hint_at = 0;
            if (again) {
                copy_block();
                prefixed = false;
            }
            return;
        }
    if (ev->act == MA_DOWN && (!in_program || p != pane()))
        show_pane(index_of(p));
    else if (ev->act == MA_DOWN && strcmp(p->name, "dcsaver") == 0 && !p->told) {
        end_dcsaver(p);
        return;
    }
    char b[32];
    Area a = area(p);
    int n = vt_mouse(p->vt, ev->act, ev->btn, ev->wheel, ev->mods, iclamp(ev->x - a.x, 0, a.w - 1),
                     iclamp(ev->y - a.y, 0, a.h - 1), b);
    if (n) {
        pane_send(p, b, (size_t)n);
    } else if (ev->btn == 1 && ev->act == MA_DOWN) {
        pressed = p;
        press = (TextSpot){(int64_t)p->vt->pushed - p->view + iclamp(ev->y - a.y, 0, a.h - 1), iclamp(ev->x - a.x, 0, a.w - 1)};
        if (reading.p == p) {
            reading.at = press;
            reading.marking = false;
        }
    } else if (ev->act == MA_MOVE && ev->btn && pressed == p && p == pane() && in_program) {
        TextSpot to = {(int64_t)p->vt->pushed - p->view + iclamp(ev->y - a.y, 0, a.h - 1), iclamp(ev->x - a.x, 0, a.w - 1)};
        if (reading.p != p && to.y == press.y && to.x == press.x)
            return;
        if (reading.p != p)
            start_reading(p);
        p->view = iclamp(p->view + (ev->y < a.y) - (ev->y >= a.y + a.h), 0, vt_history(p->vt)); /* it goes on beyond the edge */
        reading.mark = press;
        reading.at = to;
        reading.marking = true;
        reading.kind = ev->mods & MOD_ALT ? TEXT_BLOCK : TEXT_RUN;
        p->changed = true;
    } else if (ev->act == MA_UP && pressed == p) {
        pressed = NULL;
        if (reading.p == p && reading.marking && settle_reading())
            copy_reading();
    } else if (ev->act == MA_WHEEL && p->vt->on_alt && p->vt->mouse == VM_NONE) {
        n = vt_key(p->vt, ev->wheel < 0 ? K_UP : K_DOWN, 0, b); /* as terminals do for pagers */
        for (int i = 0; i < 3; i++)
            pane_send(p, b, (size_t)n);
    } else if (ev->act == MA_WHEEL) {
        p->view = iclamp(p->view - ev->wheel * 3, 0, vt_history(p->vt));
        p->changed = true;
    } else if (ev->act == MA_DOWN && ev->btn == 3) {
        lend_mouse();
    }
}

static void pasted(const Event *ev)
{
    if (saver)
        return;
    if (mode == M_PROMPT || mode == M_PALETTE) {
        prompt_insert(ev->text, strcspn(ev->text, "\r\n"));
        if (prompt.changed)
            prompt.changed();
    } else if (mode == M_MAIN && in_program && !pane()->told) {
        if (reading.p)
            stop_reading();
        size_t n;
        char *s = vt_paste(pane()->vt, ev->text, ev->len, &n);
        pane_send(pane(), s, n);
        free(s);
    } else if (mode == M_MAIN) {
        complain("Nothing here takes a paste. Go to a shell or another program first");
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
    close_sessions();
    close_saver(); /* it would draw for nobody */
    term_unwatch(client);
    scr_no_pictures();
    term_detach();
    session_say(client, what);
    close(client);
    client = -1;
}

static bool client_switches; /* it knows how to go to another session */

static void close_sessions(void)
{
    for (int i = 0; i < noffered; i++) {
        if (offered[i].fd >= 0) {
            term_unwatch(offered[i].fd);
            close(offered[i].fd);
        }
        free(offered[i].text);
    }
    free(offered);
    offered = NULL;
    noffered = 0;
    if (mode == M_SESSIONS)
        mode = M_MAIN;
}

static void other_told(void *ctx)
{
    Other *o = &offered[(intptr_t)ctx];
    char b[4096];
    ssize_t n = recv(o->fd, b, sizeof b, MSG_DONTWAIT);
    if (n < 0 && (errno == EAGAIN || errno == EINTR))
        return;
    if (n > 0 && o->n < 100000) {
        o->text = xrealloc(o->text, o->n + (size_t)n + 1);
        memcpy(o->text + o->n, b, (size_t)n);
        o->text[o->n += (size_t)n] = 0;
        return;
    }
    term_unwatch(o->fd);
    close(o->fd);
    o->fd = -1;
    dirty = true;
}

static void open_sessions(void)
{
    char (*names)[SESSION_NAME];
    if (listener < 0) {
        complain("There are no other sessions here: %s", no_session);
        return;
    }
    close_sessions();
    noffered = session_list(&names);
    offered = xcalloc((size_t)noffered + 1, sizeof *offered);
    pick = box.top = 0;
    for (int i = 0; i < noffered; i++) {
        Other *o = &offered[i];
        snprintf(o->name, sizeof o->name, "%s", names[i]);
        o->fd = -1;
        if (!strcmp(o->name, session_name)) {
            pick = i;
            continue;
        }
        o->fd = session_ask(o->name, "pids");
        if (o->fd >= 0 && !term_watch(o->fd, other_told, (void *)(intptr_t)i)) {
            close(o->fd);
            o->fd = -1;
        }
    }
    free(names);
    mode = M_SESSIONS;
}

/* The terminal goes to another session, and everything here goes on. */
static void go_to_session(const char *name)
{
    char to[SESSION_NAME];
    snprintf(to, sizeof to, "%s", name);
    close_sessions();
    if (listener < 0) {
        complain("There are no other sessions here: %s", no_session);
    } else if (client < 0) {
        complain("dcos is not shown in any terminal");
    } else if (!client_switches) {
        complain("dcos was started here with an older version. Detach, and start it with dcos -s %s", to);
    } else if (strcmp(to, session_called()) != 0) {
        close_saver();
        term_unwatch(client);
        scr_no_pictures();
        term_detach();
        session_switch(client, to);
        close(client);
        client = -1;
    }
}

static bool good_session(const char *name)
{
    char was[SESSION_NAME];
    snprintf(was, sizeof was, "%s", session_name);
    bool good = session_choose(name);
    snprintf(session_name, sizeof session_name, "%s", was);
    return good;
}

static void new_session_done(const char *text)
{
    if (good_session(text))
        go_to_session(text);
    else if (*text)
        complain("Names of sessions have letters a-z, numbers, - and _, at most %d of them", SESSION_NAME - 1);
}

static void sessions_key(const Event *ev)
{
    switch (ev->key) {
    case K_ENTER: go_to_session(offered[pick].name[0] ? offered[pick].name : "default"); return;
    case 'n':
        close_sessions();
        ask("Name of the new session:", "", new_session_done, NULL);
        return;
    case K_ESC: case 'q': close_sessions(); return;
    case K_UP: case 'k': pick = (pick + noffered - 1) % noffered; break;
    case K_DOWN: case 'j': pick = (pick + 1) % noffered; break;
    case K_HOME: pick = 0; break;
    case K_END: pick = noffered - 1; break;
    }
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

/* ---- orders ------------------------------------------------------------ */

static void order_open(const char *cwd, const char *what)
{
    char path[PATH_SIZE];
    struct stat st;
    long line = 0;
    if (!(what[0] == '/' ? fmt(path, sizeof path, "%s", what) : path_join(path, sizeof path, cwd, what))) {
        complain("The path is too long");
        return;
    }
    bool there = stat(path, &st) == 0;
    for (int i = 0; i < 2 && !there; i++) { /* FILE:LINE or FILE:LINE:COLUMN, as compilers write */
        char *c = strrchr(path, ':');
        if (!c || !c[1] || c[1 + strspn(c + 1, "0123456789")])
            break;
        line = strtol(c + 1, NULL, 10);
        *c = 0;
        there = stat(path, &st) == 0;
    }
    char *real = there ? realpath(path, NULL) : NULL;
    if (!real) {
        complain("%s: %s", what, strerror(there ? errno : ENOENT));
        return;
    }
    if (S_ISDIR(st.st_mode)) {
        focus(false);
        go(real, NULL);
    } else if (S_ISREG(st.st_mode) && (line > 0 || can_run(real))) {
        if (is_text(real)) /* nothing is run by opening it */
            edit(real, (int)(line < 100000000 ? line : 100000000));
        else
            complain("%s is not text", what);
    } else {
        open_path(real);
    }
    free(real);
}

static bool order_run(const char *cwd, char **arg, int n)
{
    if (!n || (n == 1 && strcmp(arg[0], "shell") == 0))
        return start_pane("shell", login_shell(), NULL, NULL, cwd);
    App *a = n == 1 ? app_named(arg[0]) : NULL;
    if (a && a->path[0] && app_needs_root(a)) {
        run_app(a, NULL);
        return true;
    }
    if (a && a->path[0])
        return run_in(a->name, a->command, NULL, cwd);
    char name[64];
    const char *word = arg[0] + strspn(arg[0], " \t");
    snprintf(name, sizeof name, "%.*s", n == 1 ? (int)strcspn(word, " \t\n;&|<>()") : 60, word);
    return run_once(*path_base(name) ? path_base(name) : "command", n == 1 ? arg[0] : "\"$@\"", n == 1 ? NULL : arg, cwd);
}

/* A program that runs already is moved from its tab. */
static void order_split(const char *cwd, char **arg, int n, bool side)
{
    Pane *old = pane();
    if (old && !can_divide(old, side))
        return;
    many_tabs = old != NULL;
    bool well = order_run(cwd, arg, n);
    many_tabs = false;
    if (well && old && tab_index(pane()) != tab_index(old))
        put_next_to(pane(), old, side);
}

/* A program by the number or name of it or of its tab, or . for the chosen one; or -1. Of
 * many on a tab it is the one that had the keys, and 2.1 is the first one of tab 2. */
static int tab_named(const char *what)
{
    int tab = 0, nth = 0, end = 0;
    if (strncmp(what, "me:", 3) == 0) { /* the one that asks: see order_give */
        Pane *p = module_owner(atoi(what + 3));
        return p ? index_of(p) : -1;
    }
    if (strcmp(what, ".") == 0)
        return npanes ? cur : -1;
    if (*what && !what[strspn(what, "0123456789.")] && strlen(what) < 8) {
        Pane *all[TAB_PANES];
        bool one = sscanf(what, "%d.%d%n", &tab, &nth, &end) == 2 && !what[end];
        if (!one)
            nth = sscanf(what, "%d%n", &tab, &end) == 1 && !what[end] ? 0 : -1;
        if (tab < 1 || tab > ntabs || nth < 0 || (one && (nth < 1 || nth > tab_panes(&tab_list[tab - 1], all))))
            return -1;
        return index_of(one ? all[nth - 1] : tab_list[tab - 1].last);
    }
    for (int i = 0; i < npanes; i++)
        if (panes[i]->label[0] && strcmp(panes[i]->label, what) == 0)
            return i;
    for (int i = 0; i < ntabs; i++)
        if (tab_list[i].label[0] && strcmp(tab_list[i].label, what) == 0)
            return index_of(tab_list[i].last);
    for (int i = 0; i < npanes; i++)
        if (strcmp(panes[i]->name, what) == 0)
            return i;
    return -1;
}

static bool is_shell(const Pane *p) { return strcmp(p->name, "shell") == 0 && !p->once; }

static char order_send(FILE *f, Pane *p, char **arg, int n)
{
    size_t size = 2;
    for (int i = 0; i < n; i++)
        size += strlen(arg[i]) + 1;
    char *s = xcalloc(size, 1), *to = s;
    for (int i = 0; i < n; i++) {
        to = stpcpy(to, i ? " " : "");
        to = stpcpy(to, arg[i]);
    }
    for (char *c = s; *c; c++)
        if (*c == '\n')
            *c = '\r';
    strcpy(to, "\r");
    if (is_shell(p) && !p->home) { /* before its prompt it could not be told from what it runs */
        if (p->later) {
            fprintf(f, "%s is just starting", called(p));
            free(s);
            return ORDER_FAILED;
        }
        p->later = s;
        return ORDER_DONE;
    }
    p->view = 0;
    pane_send(p, s, strlen(s));
    free(s);
    return ORDER_DONE;
}

/* A key by its name, such as ctrl-c, f5 or x. */
static bool key_named(const char *s, int *k, int *mods)
{
    static const struct { const char *name; int key; } names[] = {
        {"enter", K_ENTER}, {"tab", K_TAB}, {"backspace", K_BACKSPACE}, {"esc", K_ESC}, {"escape", K_ESC}, {"space", ' '}, {"up", K_UP},
        {"down", K_DOWN}, {"left", K_LEFT}, {"right", K_RIGHT}, {"home", K_HOME}, {"end", K_END}, {"pgup", K_PGUP}, {"pgdn", K_PGDN}, {"del", K_DEL},
    };
    *mods = 0;
    for (;; s = strchr(s, '-') + 1)
        if (strncasecmp(s, "ctrl-", 5) == 0)
            *mods |= MOD_CTRL;
        else if (strncasecmp(s, "alt-", 4) == 0)
            *mods |= MOD_ALT;
        else if (strncasecmp(s, "shift-", 6) == 0)
            *mods |= MOD_SHIFT;
        else
            break;
    uint32_t c;
    size_t n = strlen(s);
    if (n && (size_t)utf8_decode(s, n, &c) == n && c >= ' ') {
        *k = (int)c;
        if (*mods & MOD_CTRL && c >= 'A' && c <= 'Z')
            *k += 32;
        return true;
    }
    for (int i = 0; i < LEN(names); i++)
        if (strcasecmp(names[i].name, s) == 0) {
            *k = names[i].key;
            return true;
        }
    int f = (*s | 32) == 'f' && s[1] && !s[1 + strspn(s + 1, "0123456789")] ? atoi(s + 1) : 0;
    *k = K_F1 + f - 1;
    return f >= 1 && f <= 12;
}

static char order_keys(FILE *f, Pane *p, char **arg, int n)
{
    int k, mods;
    char b[32];
    for (int i = 0; i < n; i++)
        if (!key_named(arg[i], &k, &mods)) {
            fprintf(f, "there is no key %s", arg[i]);
            return ORDER_WRONG;
        }
    p->view = 0;
    for (int i = 0; i < n; i++) {
        key_named(arg[i], &k, &mods);
        pane_send(p, b, (size_t)vt_key(p->vt, k, mods, b));
    }
    return ORDER_DONE;
}

static char order_read(FILE *f, const Pane *p, const char *lines)
{
    const Vt *v = p->vt;
    int64_t last = text_last(v), first = (int64_t)v->pushed;
    /* The empty end of the screen is not what the program has written. */
    for (; last > text_first(v); last--) {
        const VLine *l = text_line(v, last);
        int i = 0;
        while (i < l->n && l->c[i].ch <= ' ')
            i++;
        if (i < l->n)
            break;
    }
    if (lines && strcmp(lines, "all") == 0) {
        first = text_first(v);
    } else if (lines) {
        long n = strtol(lines, NULL, 10);
        if (!*lines || lines[strspn(lines, "0123456789")] || n < 1) {
            fputs("read wants a number of lines, or all", f);
            return ORDER_WRONG;
        }
        first = n > last - text_first(v) ? text_first(v) : last - n + 1;
    }
    size_t n;
    int count;
    char *s = text_copy(v, (TextSpot){first, 0}, (TextSpot){imax((int)(last - first), 0) + first, v->cols - 1}, TEXT_LINES, &n, &count);
    fwrite(s, 1, n, f);
    free(s);
    return ORDER_DONE;
}

static int ended_code(const Pane *p) { return WIFSIGNALED(p->status) ? 128 + WTERMSIG(p->status) : WEXITSTATUS(p->status); }

/* Has the program ended, or the command of a shell? */
static bool is_over(const Pane *p, int *code)
{
    if (!p->pid) {
        *code = ended_code(p);
        return true;
    }
    const VCommand *c = vt_command(p->vt, p->vt->prompts);
    if (!is_shell(p) || p->later || p->entered || p->job || !pane_idle(p) || (c && c->state == VT_RUNS))
        return false;
    *code = p->tells || p->vt->prompt_told ? imax(p->vt->prompt_status, 0) : 0;
    return true;
}

/* Those who wait; p NULL: not in use. text: what the program has to write, or NULL for its end. */
enum { LOOK_AGAIN = 50 }; /* milliseconds */
static struct { int fd; const Pane *p; char *text; uint64_t end, looked; int64_t from; } waiters[16];

static void forget_waiter(int i)
{
    term_unwatch(waiters[i].fd);
    free(waiters[i].text);
    waiters[i].text = NULL;
    waiters[i].p = NULL;
}

/* Has the one who waits gone? It has nothing more to tell. */
static bool has_gone(int fd)
{
    char b[16];
    ssize_t n = recv(fd, b, sizeof b, MSG_DONTWAIT);
    return n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR);
}

static void waiter_gone(void *ctx)
{
    int i = (int)(intptr_t)ctx;
    if (!has_gone(waiters[i].fd))
        return;
    forget_waiter(i);
    close(waiters[i].fd);
}

static void answer_waiter(int i, char how, const char *text)
{
    forget_waiter(i);
    order_answer(waiters[i].fd, &(Order){0}, how, text);
}

/* Is the text there? In a shell that tells its commands, only what the last one wrote counts, and
 * not the command itself. Elsewhere it is what was seen when the waiting began, and after it. */
static bool text_came(int i)
{
    const Pane *p = waiters[i].p;
    const Vt *v = p->vt;
    int64_t from = waiters[i].from, last = text_last(v);
    if (is_shell(p) && v->prompts && !v->on_alt) {
        const VCommand *c = vt_command(v, v->prompts);
        int y, end;
        bool running_now = c && c->state == VT_RUNS;
        uint32_t id = running_now ? v->prompts : v->prompts - 1;
        if (!id || !vt_find(v, id, true, &y))
            return false;
        from = from > (int64_t)v->pushed + y ? from : (int64_t)v->pushed + y;
        if (!running_now && vt_find(v, v->prompts, false, &end))
            last = (int64_t)v->pushed + end - 1;
    } else if (is_shell(p) && !v->on_alt) {
        from = from > p->entered_at ? from : p->entered_at;
    }
    from = from > text_first(v) ? from : text_first(v);
    if (from > last)
        return false;
    size_t n;
    int count;
    char *s = text_copy(v, (TextSpot){from, 0}, (TextSpot){last, v->cols - 1}, TEXT_LINES, &n, &count);
    bool there = memmem(s, n, waiters[i].text, strlen(waiters[i].text)) != NULL;
    free(s);
    /* What is above the screen does not change any more. A long line may go on. */
    if (!v->on_alt && (int64_t)v->pushed - 20 > waiters[i].from)
        waiters[i].from = (int64_t)v->pushed - 20;
    return there;
}

/* p: only those who wait for it, or NULL for all. */
static void tell_waiters(const Pane *p, bool closed)
{
    uint64_t t = now_ms();
    for (int i = 0; i < LEN(waiters); i++) {
        int code = 0;
        const Pane *q = waiters[i].p;
        if (!q || (p && q != p))
            continue;
        bool over = closed ? !q->pid : is_over(q, &code);
        if (closed && over)
            code = ended_code(q);
        char s[200];
        if (waiters[i].text && !q->later && !q->entered
            && (over || closed || !waiters[i].looked || (q->wrote >= waiters[i].looked && t - waiters[i].looked >= LOOK_AGAIN))) {
            waiters[i].looked = t;
            if (text_came(i)) {
                answer_waiter(i, ORDER_DONE, "");
                continue;
            }
        }
        if (waiters[i].text && (over || closed)) {
            snprintf(s, sizeof s, "%s ended and did not write %.100s", called(q), waiters[i].text);
            answer_waiter(i, ORDER_FAILED, s);
        } else if (over) {
            snprintf(s, sizeof s, "%d", code);
            answer_waiter(i, ORDER_CODE, s);
        } else if (closed) {
            answer_waiter(i, ORDER_FAILED, "the tab was closed");
        } else if (waiters[i].end && t >= waiters[i].end) {
            answer_waiter(i, ORDER_CODE, "124"); /* as timeout(1) */
        }
    }
}

/* The answer comes later. end: when to give up, or 0. */
static bool order_wait(int fd, const Pane *p, const char *text, uint64_t end)
{
    for (int i = 0; i < LEN(waiters); i++)
        if (!waiters[i].p) {
            if (!term_watch(fd, waiter_gone, (void *)(intptr_t)i))
                return false;
            waiters[i].fd = fd;
            waiters[i].p = p;
            waiters[i].text = text ? xstrdup(text) : NULL;
            waiters[i].end = end;
            waiters[i].looked = 0;
            waiters[i].from = (int64_t)p->vt->pushed;
            return true;
        }
    return false;
}

static void pane_number(char out[24], int i);

/* ---- questions of scripts ---------------------------------------------- */

/* They wait in a line, and the first one is told on the last line of the window. It takes the
 * keys only when the user goes to it, as what is being typed to a program would answer it. Only
 * when the one who asks is the program that has the keys, it opens by itself. */
enum { QUESTIONS = 8, CHOICES = 20 };
typedef struct {
    int fd;
    char *text, *choice[CHOICES];
    int n;          /* choices, or 0: yes or no */
    uint64_t end;   /* when it gives up, or 0 */
    bool told, here; /* here: it may open by itself */
} Question;
static Question questions[QUESTIONS];
static int nquestions;
static int question_top; /* the first choice that is seen */

static const char *question_asked(void) { return nquestions ? questions[0].text : NULL; }

static void forget_question(int i)
{
    Question *q = &questions[i];
    term_unwatch(q->fd);
    for (int k = ncards - 1; k >= 0; k--)
        if (is_question(&cards[k]) && strncmp(cards[k].text, q->text, sizeof cards[k].text - 1) == 0)
            drop_card(k);
    free(q->text);
    for (int k = 0; k < q->n; k++)
        free(q->choice[k]);
    memmove(q, q + 1, (size_t)(--nquestions - i) * sizeof *q);
    if (!i && mode == M_ASKED)
        mode = M_MAIN;
    dirty = true;
}

static void asker_gone(void *ctx)
{
    int fd = (int)(intptr_t)ctx;
    for (int i = 0; i < nquestions; i++)
        if (questions[i].fd == fd && has_gone(fd)) {
            forget_question(i);
            close(fd);
            return;
        }
}

/* at: the choice, or below 0 for none. */
static void answer_question(int at)
{
    Question *q = &questions[0];
    int fd = q->fd, n = q->n;
    const char *said = at >= 0 && at < n ? q->choice[at] : "";
    char *line = xmalloc(strlen(said) + 2);
    sprintf(line, "%s\n", said);
    forget_question(0);
    if (n && at >= 0)
        order_answer(fd, &(Order){0}, ORDER_DONE, line);
    else
        order_answer(fd, &(Order){0}, ORDER_CODE, !n && at == 0 ? "0" : "1");
    free(line);
}

static void open_question(void)
{
    if (!nquestions) {
        say("Nobody asks anything");
        return;
    }
    message[0] = 0;
    pick = question_top = 0;
    questions[0].here = false; /* after Esc it does not come again by itself */
    mode = M_ASKED;
}

static int question_choices(void) { return questions[0].n ? questions[0].n : 2; }

static void question_key(const Event *ev)
{
    int n = question_choices();
    if (ev->key == prefix_key && ev->mods == prefix_mods) { /* later */
        mode = M_MAIN;
        return;
    }
    if (ev->mods & MOD_CTRL)
        return;
    if (!questions[0].n && (ev->key == 'y' || ev->key == 'Y' || ev->key == 'n' || ev->key == 'N')) {
        answer_question((ev->key | 32) == 'n');
        return;
    }
    if (ev->key >= '1' && ev->key <= '9') {
        if (ev->key - '1' < n)
            answer_question(ev->key - '1');
        return;
    }
    switch (ev->key) {
    case K_ENTER: answer_question(pick); break;
    case K_ESC: answer_question(-1); break;
    case K_UP: case 'k': pick = (pick + n - 1) % n; break;
    case K_DOWN: case 'j': pick = (pick + 1) % n; break;
    case K_HOME: pick = 0; break;
    case K_END: pick = n - 1; break;
    }
}

static int question_lines; /* of the question, above the choices */

static void question_click(int x, int y)
{
    int row = y - box.y - 2 - question_lines;
    if (x < box.x || x >= box.x + box.w || y < box.y || y >= box.y + box.h)
        mode = M_MAIN; /* it goes on waiting */
    else if (row >= 0 && row < box.n && question_top + row < question_choices())
        answer_question(question_top + row);
}

/* A part of a text that fits on a line: cut at a space if there is one. Returns its bytes. */
static size_t line_of(const char *s, int w)
{
    size_t n = strlen(s), at = 0, space = 0;
    char t[1200];
    while (at < n) {
        uint32_t cp;
        size_t k = (size_t)utf8_decode(s + at, n - at, &cp);
        snprintf(t, sizeof t, "%.*s", (int)(at + k), s);
        if (scr_width(t) > w)
            return space ? space : at ? at : k;
        at += k;
        if (cp == ' ')
            space = at;
    }
    return n;
}

static void draw_question(void)
{
    static const char *const yes_no[] = {"Yes", "No"};
    const Question *q = &questions[0];
    int n = question_choices(), w = scr_width(q->text);
    for (int i = 0; i < n; i++)
        w = imax(w, 4 + scr_width(q->n ? q->choice[i] : yes_no[i]));
    w = imin(imax(w, 44), imin(W - 6, 76));
    question_lines = 0;
    for (const char *s = q->text; *s && question_lines < 5; s += line_of(s, w))
        question_lines++;
    question_lines = imin(question_lines, imax(H - 2 - 7, 1));
    open_box(w + 4, n + question_lines + 5, titled(I_ASK, "Question"));
    const char *s = q->text;
    for (int i = 0; i < question_lines; i++) {
        size_t k = line_of(s, w);
        char t[1200];
        snprintf(t, sizeof t, "%.*s", (int)k, s);
        scr_text(box.x + 2, box.y + 1 + i, w, scr_style(DK_BRIGHT, DK_PANEL, VA_BOLD), t);
        s += k;
    }
    box.n = imax(imin(n, box.h - question_lines - 5), 1);
    question_top = iclamp(iclamp(question_top, pick - box.n + 1, pick), 0, imax(n - box.n, 0));
    int from = box.y + 2 + question_lines;
    for (int i = 0; i < box.n && question_top + i < n; i++) {
        int k = question_top + i;
        Style st = k == pick ? scr_selected() : scr_style(DK_TEXT, DK_PANEL, 0);
        char number[16] = "";
        if (k == pick)
            scr_fill(box.x + 1, from + i, box.w - 2, 1, st);
        if (k < 9)
            snprintf(number, sizeof number, "%d", k + 1);
        scr_text(box.x + 2, from + i, 2, k == pick ? st : scr_style(DK_ACCENT, DK_PANEL, 0), q->n ? number : k ? "n" : "y");
        scr_text(box.x + 5, from + i, box.w - 7, st, q->n ? q->choice[k] : yes_no[k]);
    }
    box_bar(from, n, question_top, box.n);
    draw_hints(box.x + 2, box.y + box.h - 2, box.w - 4, (Hint[]){{"Enter", "answer"}, {"Esc", q->n ? "none" : "no"}, {prefix_name, "later"}}, 3);
}

/* who: the program that asks, or 0. */
static bool order_question(int fd, pid_t who, char **arg, int n, uint64_t end)
{
    if (nquestions == QUESTIONS || !term_watch(fd, asker_gone, (void *)(intptr_t)fd))
        return false;
    Pane *p = module_owner(who);
    Question *q = &questions[nquestions++];
    *q = (Question){.fd = fd, .text = xstrdup(arg[0]), .n = n - 1, .end = end, .here = p && p == pane() && in_program};
    for (int i = 1; i < n; i++)
        q->choice[i - 1] = xstrdup(arg[i]);
    return true;
}

static void look_after_questions(void)
{
    uint64_t t = now_ms();
    for (int i = nquestions - 1; i >= 0; i--)
        if (questions[i].end && t >= questions[i].end) {
            int fd = questions[i].fd;
            forget_question(i);
            order_answer(fd, &(Order){0}, ORDER_CODE, "124");
        }
    if (!nquestions || !W)
        return;
    Question *q = &questions[0];
    bool free_now = term_attached() && !saver && !film && mode == M_MAIN && !prefixed && !reading.p && !carry.p;
    if (q->here && free_now && in_program) {
        q->told = true;
        open_question();
        dirty = true;
    } else if (!q->told) {
        q->told = true;
        message[0] = 0; /* it would be over the question */
        if (term_attached() && !saver) {
            add_card(NULL, DK_WARN, "Question", I_ASK, q->text);
            term_write("\a", 1);
        } else {
            tell(NULL, NOTE_NONE, "A question: %s", q->text);
        }
        dirty = true;
    }
}

/* ---- events ------------------------------------------------------------- */

static int listeners[8]; /* those who are told what happens */
static int nlisteners;
static pid_t was_chosen;  /* what the last one of them was */

static void listener_gone(void *ctx)
{
    int fd = (int)(intptr_t)ctx;
    for (int i = 0; i < nlisteners; i++)
        if (listeners[i] == fd && has_gone(fd)) {
            term_unwatch(fd);
            close(fd);
            listeners[i] = listeners[--nlisteners];
            return;
        }
}

/* WHAT, the tab, its name and the rest, with tabs between them. One that does not read is let go. */
static void happened(const char *what, const Pane *p, const char *f, ...)
{
    char more[120], number[24], line[260];
    if (!nlisteners || index_of(p) < 0 || !p->heard)
        return;
    va_list ap;
    va_start(ap, f);
    vsnprintf(more, sizeof more, f, ap);
    va_end(ap);
    pane_number(number, index_of(p));
    int n = snprintf(line, sizeof line, "%s\t%s\t%s%s%s", what, number, called(p), more[0] ? "\t" : "", more);
    n = imin(n, (int)sizeof line - 2);
    for (int i = 0; i < n; i++)
        if (line[i] == '\n')
            line[i] = ' ';
    line[n++] = '\n';
    for (int i = nlisteners - 1; i >= 0; i--)
        if (send(listeners[i], line, (size_t)n, MSG_NOSIGNAL | MSG_DONTWAIT) != n) {
            term_unwatch(listeners[i]);
            close(listeners[i]);
            listeners[i] = listeners[--nlisteners];
        }
}

/* What is new, and which one is used now. */
static void tell_news_of_tabs(void)
{
    if (!nlisteners)
        return;
    for (int i = 0; i < npanes; i++)
        if (!panes[i]->heard) {
            panes[i]->heard = true;
            happened("opened", panes[i], "%s", "");
        }
    pid_t now = in_program && pane() ? pane()->pid : 0;
    if (now != was_chosen && now)
        happened("chosen", pane(), "%s", "");
    was_chosen = now;
}

static bool order_events(int fd)
{
    char how = ORDER_DONE;
    if (nlisteners == LEN(listeners) || !term_watch(fd, listener_gone, (void *)(intptr_t)fd))
        return false;
    if (!nlisteners) {
        for (int i = 0; i < npanes; i++)
            panes[i]->heard = true;
        was_chosen = in_program && pane() ? pane()->pid : 0;
    }
    listeners[nlisteners++] = fd;
    send(fd, &how, 1, MSG_NOSIGNAL | MSG_DONTWAIT); /* and then it is open */
    return true;
}

/* Milliseconds until somebody who waits has to be looked at, or -1. */
static int orders_wait(uint64_t t)
{
    uint64_t at = 0;
    for (int i = 0; i < LEN(waiters); i++) {
        if (!waiters[i].p)
            continue;
        uint64_t a = waiters[i].end, b = waiters[i].text && waiters[i].p->wrote >= waiters[i].looked ? waiters[i].looked + LOOK_AGAIN : 0;
        at = a && (!at || a < at) ? a : at;
        at = b && (!at || b < at) ? b : at;
    }
    for (int i = 0; i < nquestions; i++)
        at = questions[i].end && (!at || questions[i].end < at) ? questions[i].end : at;
    return !at ? -1 : at <= t ? 0 : (int)(at - t);
}

static void order_show(const char *what)
{
    if (strcmp(what, "files") == 0)
        focus(false);
    else if (tab_named(what) >= 0)
        show_pane(tab_named(what));
    else
        complain("There is no tab %s", what);
}

/* 2, or 2.1 if there are many programs on the tab. */
static void pane_number(char out[24], int i)
{
    int tab = tab_index(panes[i]), nth = i;
    while (nth && tab_index(panes[nth - 1]) == tab)
        nth--;
    if (tab_panes(&tab_list[tab], NULL) > 1)
        snprintf(out, 24, "%d.%d", tab + 1, i - nth + 1);
    else
        snprintf(out, 24, "%d", tab + 1);
}

static bool shell_waits(const Pane *p) { return strcmp(p->name, "shell") == 0 && pane_idle(p); }

/* What was started, in the words of the one who started it, or "". */
static void command_of(const Pane *p, char *out, size_t size)
{
    size_t n = 0;
    char *words = NULL, path[64];
    out[0] = 0;
    if (p->told || shell_waits(p))
        return;
    if (p->home) {
        words = pane_command(p, &n);
        if (!words) { /* many, such as a pipe */
            snprintf(out, size, "%s", p->job ? p->job_name : "");
            return;
        }
    } else {
        snprintf(path, sizeof path, "/proc/%d/cmdline", (int)p->pid);
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        words = xmalloc(4096);
        ssize_t r = fd < 0 ? 0 : read(fd, words, 4095);
        if (fd >= 0)
            close(fd);
        n = r > 0 ? (size_t)r : 0;
        words[n] = 0;
    }
    n = imin((int)n, (int)size - 1);
    memcpy(out, words, n);
    while (n && !out[n - 1])
        n--;
    out[n] = 0;
    for (size_t i = 0; i < n; i++)
        out[i] = out[i] ? out[i] : ' ';
    free(words);
}

static void order_list_json(FILE *f)
{
    char number[24], dir[PATH_SIZE], command[4096];
    fputs("[", f);
    for (int i = 0; i < npanes; i++) {
        const Pane *p = panes[i];
        const Group *g = &groups[tab_list[tab_index(p)].group];
        int code = p->told || !p->pid ? ended_code(p) : is_shell(p) && shell_waits(p) && p->vt->prompts > 1 && p->vt->prompt_told ? p->vt->prompt_status : -1;
        pane_number(number, i);
        pane_dir(p, dir, sizeof dir);
        command_of(p, command, sizeof command);
        fprintf(f, "%s\n  {\"tab\": \"%s\", \"name\": ", i ? "," : "", number);
        json_string(f, called(p));
        fputs(", \"program\": ", f);
        json_string(f, p->name);
        fputs(", \"group\": ", f);
        if (g->name[0])
            json_string(f, g->name);
        else
            fputs("null", f);
        fprintf(f, ", \"state\": \"%s\", \"chosen\": %s, \"folder\": ", p->told ? "ended" : shell_waits(p) ? "idle" : "busy", in_program && p == pane() ? "true" : "false");
        json_string(f, dir);
        fputs(", \"command\": ", f);
        if (command[0])
            json_string(f, command);
        else
            fputs("null", f);
        if (code >= 0)
            fprintf(f, ", \"exit_code\": %d", code);
        else
            fputs(", \"exit_code\": null", f);
        if (p->pid)
            fprintf(f, ", \"pid\": %d}", (int)p->pid);
        else
            fputs(", \"pid\": null}", f);
    }
    fputs(npanes ? "\n]\n" : "]\n", f);
}

static void order_list(FILE *f)
{
    char dir[PATH_SIZE];
    for (int i = 0; i < npanes; i++) {
        Pane *p = panes[i];
        pane_dir(p, dir, sizeof dir);
        for (char *s = dir; *s; s++)
            if ((unsigned char)*s < ' ' || *s == 0x7f)
                *s = '?';
        char number[24];
        pane_number(number, i);
        fprintf(f, "%s\t%s\t%s\t%s\t%s\n", number, called(p),
                p->told ? "ended" : shell_waits(p) ? "idle" : "busy", dir,
                in_program && p == pane() ? "*" : "");
    }
}

/* A new tab with a name, and everything else stays as it was. */
static bool order_start(FILE *f, const char *cwd, char **arg, int n)
{
    Pane *old = pane(), *before = previous;
    bool in = in_program, view = viewing, zoomed = zoom;
    App *a = n == 2 ? app_named(arg[1]) : NULL;
    if (a && a->path[0] && app_needs_root(a)) {
        complain("%s needs the rights of root. run asks for them", a->name);
        return false;
    }
    bool well = a && a->path[0] ? start_pane(a->name, a->command, NULL, NULL, cwd) : order_run(cwd, arg + 1, n - 1);
    Pane *p = pane();
    if (!well || !p)
        return false;
    set_label(p->label, arg[0]);
    if (old) {
        show_pane(index_of(old));
        previous = before;
        focus(in);
        viewing = view;
        zoom = zoomed;
        fit_panes();
    } else {
        focus(windowed);
    }
    char number[24];
    pane_number(number, index_of(p));
    fprintf(f, "%s\n", number);
    return true;
}

static void order_zoom(const char *what)
{
    if (what && strcmp(what, "off") == 0) {
        if (zoom)
            toggle_zoom();
        return;
    }
    int i = what ? tab_named(what) : npanes ? cur : -1;
    if (i < 0) {
        complain(what ? "There is no tab %s" : "There is no program", what);
        return;
    }
    show_pane(i);
    if (!zoom)
        toggle_zoom();
}

/* timeout=SECONDS at the end is taken away. False if it is not understood. */
static bool take_timeout(char **arg, int *n, uint64_t *end)
{
    const char *s = *n > 1 && strncmp(arg[*n - 1], "timeout=", 8) == 0 ? arg[*n - 1] + 8 : NULL;
    *end = 0;
    if (!s)
        return true;
    if (!*s || s[strspn(s, "0123456789")] || strlen(s) > 7)
        return false;
    *end = now_ms() + (uint64_t)atoi(s) * 1000 + 1; /* 0 is not never */
    (*n)--;
    return true;
}

/* Does an order. What it prints goes to f, and what goes wrong to the message, as when the
 * user does it. */
/* drawn: is there something new to draw? */
static char obey(int fd, FILE *f, const Order *o, bool *drawn)
{
    enum { SAY, WARN, OPEN, RUN, SPLIT, BESIDE, SHOW, ACTION, LIST, CHOSEN, UPDATE, PIDS, SESSION, PANEL, ASK, EVENTS, START, LAYOUT, ZOOM, COPY, SEND, KEYS, READ, WAIT, NAME, GROUP, CLOSE };
    static const struct { const char *name; int least, most; } orders[] = {
        {"say", 1, 9999}, {"warn", 1, 9999}, {"open", 1, 1}, {"run", 1, 9999}, {"split", 0, 9999}, {"beside", 0, 9999},
        {"show", 1, 1}, {"action", 1, 1}, {"list", 0, 1}, {"chosen", 0, 0}, {"update", 0, 0}, {"pids", 0, 0}, {"session", 1, 1}, {"panel", 2, 60}, {"ask", 2, CHOICES + 3}, {"events", 0, 0},
        {"start", 2, 9999}, {"layout", 1, 1}, {"zoom", 0, 1}, {"copy", 1, 1}, {"send", 2, 9999}, {"keys", 2, 9999},
        {"read", 1, 2}, {"wait", 1, 3}, {"name", 2, 2}, {"group", 1, 2}, {"close", 1, 1},
    };
    const char *cwd = o->arg[0], *name = o->n > 1 ? o->arg[1] : "";
    char **arg = o->arg + 2;
    int what = 0, n = o->n - 2;
    while (what < LEN(orders) && strcmp(orders[what].name, name) != 0)
        what++;
    if (what == LEN(orders) || n < orders[what].least || n > orders[what].most) {
        *drawn = false;
        fprintf(f, what == LEN(orders) ? "there is no command %s. Try dcos --do help" : "%s is not used like that. Try dcos --do help", name);
        return ORDER_WRONG;
    }
    uint64_t end = 0;
    if ((what == WAIT || what == ASK) && !take_timeout(arg, &n, &end)) {
        fputs("timeout is a number of seconds", f);
        return ORDER_WRONG;
    }
    if ((what == WAIT && n > 2) || (what == ASK && (n < 2 || n > CHOICES + 2)) || (what == LIST && n && strcmp(arg[0], "--json") != 0)) {
        *drawn = false;
        fprintf(f, "%s is not used like that. Try dcos --do help", name);
        return ORDER_WRONG;
    }
    if (what == LIST) {
        (n ? order_list_json : order_list)(f);
        return ORDER_DONE;
    }
    if (what == PIDS) { /* only for dcos --status, which reads it: see status.c */
        fprintf(f, "%d\t%s\t%s\n", (int)getpid(), VERSION, term_attached() ? "in a terminal" : "detached");
        for (int i = 0; i < npanes; i++) {
            char number[24];
            pane_number(number, i);
            fprintf(f, "%d\t%s\t%s\n", (int)panes[i]->pid, number, called(panes[i]));
        }
        return ORDER_DONE;
    }
    if (what == SESSION && !good_session(arg[0])) {
        fprintf(f, "a session cannot be called %s", arg[0]);
        return ORDER_WRONG;
    }
    if (what == CHOSEN) {
        char **paths = chosen(&n);
        for (int i = 0; i < n; i++) {
            fprintf(f, "%s\n", paths[i]);
            free(paths[i]);
        }
        free(paths);
        return ORDER_DONE;
    }
    if (what == PANEL) { /* arg[0]: which program tells, or 0 */
        pid_t owner = atoi(arg[0]);
        Pane *p = module_owner(owner);
        char why[200];
        *drawn = false;
        if (!p) {
            fputs("only a program on a tab of this session has a place on the panel", f);
            return ORDER_FAILED;
        }
        if (n == 2 && strcmp(arg[1], "clear") == 0) {
            *drawn = module_clear(owner);
            return ORDER_DONE;
        }
        if (module_set(owner, p->name, arg + 1, n - 1, drawn, why, sizeof why))
            return ORDER_DONE;
        fputs(why, f);
        return ORDER_WRONG;
    }
    if (what == ASK) {
        for (int i = 1; i < n; i++)
            if (!arg[i][strspn(arg[i], " ")]) {
                fputs("the question and the choices cannot be empty", f);
                return ORDER_WRONG;
            }
        if (order_question(fd, atoi(arg[0]), arg + 1, n - 1, end))
            return 0;
        fputs("too many questions are waiting already", f);
        return ORDER_FAILED;
    }
    if (what == EVENTS) {
        if (order_events(fd))
            return 0;
        fputs("too many are listening already", f);
        return ORDER_FAILED;
    }
    if (what == COPY) {
        size_t size = strlen(arg[0]);
        int lines = size && arg[0][size - 1] != '\n';
        for (const char *s = arg[0]; *s; s++)
            lines += *s == '\n';
        if (!size) {
            fputs("there is nothing to copy", f);
            return ORDER_FAILED;
        }
        copy(xstrdup(arg[0]), size, lines);
        return ORDER_DONE;
    }
    if (what == SAY || what == WARN) {
        char t[sizeof message] = "";
        for (int i = 0; i < n; i++) {
            size_t k = strlen(t);
            snprintf(t + k, sizeof t - k, "%s%s", i ? " " : "", arg[i]);
        }
        notice(what == WARN, "%s", t);
        return ORDER_DONE;
    }
    if (what == UPDATE) {
        if (update_asker >= 0 || mode != M_MAIN || reading.p || !W) {
            fputs("something else is going on in dcos", f);
            return ORDER_FAILED;
        }
        update_asker = fd; /* the new version answers */
        update_asked = true;
        return 0;
    }
    Pane *p = NULL;
    if (what == START && !good_label(arg[0])) {
        fprintf(f, "a tab cannot be called %s", arg[0]);
        return ORDER_WRONG;
    }
    if (what >= SEND) {
        int i = tab_named(arg[0]);
        if (i < 0) {
            fprintf(f, "there is no tab %s", arg[0]);
            return ORDER_FAILED;
        }
        p = panes[i];
        if ((what == SEND || what == KEYS) && !p->pid) {
            fprintf(f, "%s has ended", called(p));
            return ORDER_FAILED;
        }
    }
    switch (what) {
    case SEND: return order_send(f, p, arg + 1, n - 1);
    case KEYS: return order_keys(f, p, arg + 1, n - 1);
    case READ: return order_read(f, p, n > 1 ? arg[1] : NULL);
    case WAIT:
        if (order_wait(fd, p, n > 1 ? arg[1] : NULL, end))
            return 0;
        fputs("too many are waiting already", f);
        return ORDER_FAILED;
    case NAME:
        if (!good_label(arg[1])) {
            fprintf(f, "a tab cannot be called %s", arg[1]);
            return ORDER_WRONG;
        }
        set_label(p->label, arg[1]);
        if (tab_panes(&tab_list[tab_index(p)], NULL) == 1)
            tab_list[tab_index(p)].label[0] = 0;
        return ORDER_DONE;
    }
    if (mode != M_MAIN || reading.p || !W) { /* it would be done under what the user is answering to */
        fprintf(f, W ? reading.p ? "text is being chosen in dcos" : "a question or a list is open in dcos" : "the session is just starting");
        return ORDER_FAILED;
    }
    char was[sizeof message];
    bool was_bad = message_bad;
    snprintf(was, sizeof was, "%s", message);
    message[0] = 0;
    message_bad = false;
    switch (what) {
    case GROUP: group_tab(tab_index(p), n > 1 ? arg[1] : ""); break;
    case OPEN: order_open(cwd, arg[0]); break;
    case RUN: order_run(cwd, arg, n); break;
    case START: order_start(f, cwd, arg, n); break;
    case ZOOM: order_zoom(n ? arg[0] : NULL); break;
    case LAYOUT:
        if (layout_exists(arg[0]))
            open_layout(arg[0]);
        else
            complain("There is no layout %s", arg[0]);
        break;
    case SPLIT: case BESIDE: order_split(cwd, arg, n, what == BESIDE); break;
    case SHOW: order_show(arg[0]); break;
    case SESSION: go_to_session(arg[0]); break;
    case CLOSE: drop_pane(index_of(p)); break;
    case ACTION:
        if (!load_own())
            break;
        if (own_named(arg[0]) >= 0)
            run_own(own_named(arg[0]));
        else
            complain("There is no action %s", arg[0]);
        break;
    }
    if (!message[0] || !message_bad)
        return ORDER_DONE;
    fputs(message, f); /* the one who asked hears it, and the user is not bothered */
    snprintf(message, sizeof message, "%s", was);
    message_bad = was_bad;
    return ORDER_FAILED;
}

static void take_order(int fd, Order *o)
{
    char *text = NULL;
    size_t size;
    FILE *f = open_memstream(&text, &size);
    if (!f) {
        order_answer(fd, o, ORDER_FAILED, strerror(errno));
        return;
    }
    bool drawn = true;
    char how = obey(fd, f, o, &drawn);
    fclose(f);
    if (!how) { /* answered later */
        order_free(o);
        free(text);
        return;
    }
    order_answer(fd, o, how, text);
    free(text);
    dirty |= drawn;
}

/* The pixels of a cell in a terminal that shows pictures, or 0. */
static bool graphics = true;  /* auto; false: never */
static int can_w, can_h;      /* those of this terminal, also when the setting is no; or 0 */

static void use_pictures(int cell_w, int cell_h)
{
    if (cell_w) {
        can_w = cell_w;
        can_h = cell_h;
    }
    pane_cell_w = cell_w;
    pane_cell_h = cell_w ? cell_h : 0;
    scr_picture_cell(pane_cell_w, pane_cell_h);
}

/* mpv 0.40 uses freed memory when its window changes: it crashes, in any terminal. 0.41 does not.
 * It is asked behind the scenes, because mpv takes a while to start, and only when there is a video. */
static int mpv_fd = -1;
static pid_t mpv_pid;
static char mpv_said[1024];

static void mpv_told(void *ctx)
{
    size_t have = strlen(mpv_said);
    char rest[512];
    bool room = have < sizeof mpv_said - 1;
    ssize_t n = read(mpv_fd, room ? mpv_said + have : rest, room ? sizeof mpv_said - 1 - have : sizeof rest);
    (void)ctx;
    if (n > 0 && room)
        mpv_said[have + (size_t)n] = 0;
    if (n > 0 || (n < 0 && (errno == EAGAIN || errno == EINTR)))
        return;
    term_unwatch(mpv_fd);
    close(mpv_fd);
    mpv_fd = -1;
    child_left(mpv_pid);
    const char *s = strstr(mpv_said, "mpv v0.40.");
    if (!s)
        s = strstr(mpv_said, "mpv 0.40.");
    if (s && !strchr("-+", s[strcspn(s + 4, " \n-+") + 4])) /* what was made after it may be good */
        notice(true, "mpv 0.40 crashes when its window changes size. Get mpv 0.41 or newer for videos");
}

static void check_mpv(void)
{
    static bool asked;
    static uint64_t at;
    const char *argv[] = {"mpv", "--no-config", "--version", NULL};
    bool video = false;
    if (!pane_cell_w || asked || now_ms() < at)
        return;
    for (int i = 0; i < npanes && !video; i++)
        if (panes[i]->vt->picture && panes[i]->vt->on_alt) {
            video = pane_runs(panes[i], "mpv") || pane_runs(panes[i], "ugtubes");
            at = now_ms() + 1000;
        }
    if (!video)
        return;
    asked = true;
    mpv_fd = child_start("/", argv, 1, &mpv_pid);
    if (mpv_fd >= 0 && !term_watch(mpv_fd, mpv_told, NULL)) {
        close(mpv_fd);
        mpv_fd = -1;
        child_left(mpv_pid);
    }
}

static void new_client(void *ctx)
{
    static Hello h;
    Order order;
    int tty[2];
    (void)ctx;
    int fd = session_accept(listener, &h, tty, &order);
    if (fd < 0)
        return;
    if (order.n) {
        take_order(fd, &order);
        return;
    }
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
    client_switches = h.switches == 1;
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
    can_w = can_h = 0; /* another terminal */
    use_pictures(h.cell_w, h.cell_h);
    scr_ascii(ascii_only = h.ascii);
    if (h.prefix[0])
        set_prefix(h.prefix);
    use_theme(h.theme[0] ? imax(dk_choice_find(h.theme), DK_SHARED) : theme_pick);
    term_size(&W, &H);
    fit_panes();
    scr_redraw();
    prefixed = false;
    touched = now_ms();
    installed_at = 0; /* the one who comes back hears it again */
    installed_told = false;
    if (h.layout[0])
        snprintf(wanted_layout, sizeof wanted_layout, "%s", h.layout);
    if (again && mode == M_MAIN) {
        message[0] = 0;
        if (apps_load() || h.check)
            mode = M_BOOT; /* programs have come or gone meanwhile */
        if (h.dir[0] && go(h.dir, NULL))
            focus(false);
        stale = true;
        if (mode == M_MAIN)
            open_news(); /* or else after the check */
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

/* ---- settings ---------------------------------------------------------- */

static struct {
    const char *key;
    bool *yes;               /* a setting that is yes or no, */
    int *number;             /* or a number */
    int usual, least, most;
    char was[96];            /* what the file said the last time */
} settings[] = {
    {.key = "theme"}, {.key = "prefix"}, {.key = "tabs"}, {.key = "files"}, {.key = "panel"}, {.key = "panel_parts"}, {.key = "borders"}, {.key = "panel_folded"}, {.key = "graphics"},
    {"panel_width", NULL, &panel_width, 26, 20, 60, ""}, {"zoom_panel", &zoom_panel, NULL, 1, 0, 1, ""}, {"split", NULL, &split, 40, 15, 80, ""},
    {"hidden", &files.hidden, NULL, 0, 0, 1, ""}, {"load", &show_load, NULL, 1, 0, 1, ""},
    {"song", &show_song, NULL, 1, 0, 1, ""}, {"visualizer", &visualizer, NULL, 1, 0, 1, ""},
    {"docker_top", NULL, &docker_top, 3, 0, 9, ""}, {"folio_top", NULL, &folio_top, 5, 1, 9, ""}, {"rss_top", NULL, &rss_top, 3, 1, 9, ""}, {"docker_news", &docker_news, NULL, 1, 0, 1, ""}, {"git", &show_git, NULL, 1, 0, 1, ""},
    {"follow", &follow, NULL, 1, 0, 1, ""}, {"follow_shell", &follow_shell, NULL, 1, 0, 1, ""},
    {"shine", &shiny, NULL, 1, 0, 1, ""}, {"dim", &dimmed, NULL, 1, 0, 1, ""},
    {"quiet", NULL, &quiet_after, 10, 0, 86400, ""}, {"icons", &icons, NULL, 0, 0, 1, ""}, {"marks", &marks, NULL, 1, 0, 1, ""},
    {"history", NULL, &pane_history, 3000, 100, 50000, ""}, {"notices", NULL, &notices, 8, 0, 3600, ""},
    {"saver", NULL, &saver_after, 0, 0, 1440, ""},
};
static int applied; /* how many settings got another value */

/* Until 0.52 the right side was the only one. */
static const char *new_word(const char *v) { return strcasecmp(v, "side") == 0 ? "right" : v; }

/* Takes into use what has changed in the file, and nothing else: the user may have
 * changed the others meanwhile. Returns a setting that is not understood, or NULL. */
static const char *read_settings(bool first)
{
    const char *bad_one = NULL;
    char v[sizeof settings[0].was];
    applied = 0;
    for (int i = 0; i < LEN(settings); i++) {
        dk_get(own_config, settings[i].key, v, sizeof v);
        if (!first && strcmp(v, settings[i].was) == 0)
            continue;
        snprintf(settings[i].was, sizeof settings[i].was, "%s", v);
        bool good = true;
        int to = settings[i].usual, old = 0;
        if (i == 0) {
            old = theme_pick;
            to = v[0] ? dk_choice_find(v) : DK_SHARED;
            good = to != DK_NO_THEME;
            theme_pick = to = good ? to : DK_SHARED;
        } else if (i == 1) {
            old = prefix_key << 8 | prefix_mods;
            good = !v[0] || set_prefix(v);
            if (!v[0])
                set_prefix("ctrl-space");
            to = prefix_key << 8 | prefix_mods;
        } else if (i == 2) {
            old = tab_ends;
            to = 0;
            while (v[0] && to < ENDS && strcasecmp(v, ends_name[to]) != 0)
                to++;
            good = to < ENDS;
            tab_ends = to = good ? to : ENDS_ROUND;
        } else if (i == 3) {
            old = files_place();
            to = 0;
            while (v[0] && to < FILES_PLACES && strcasecmp(v, files_name[to]) != 0)
                to++;
            good = to < FILES_PLACES;
            to = good ? to : FILES_TAB;
            windowed = to != FILES_SIDE;
            framed = to == FILES_WINDOW;
        } else if (i == 4) {
            old = panel;
            to = 0;
            while (v[0] && to < PANEL_PLACES && strcasecmp(new_word(v), place_name[to]) != 0)
                to++;
            good = to < PANEL_PLACES;
            panel = to = good ? to : AT_RIGHT;
        } else if (i == 6) {
            old = (int)borders;
            to = 0;
            while (v[0] && to < BORDERS && strcasecmp(v, borders_name[to]) != 0)
                to++;
            good = to < BORDERS;
            use_borders((Borders)(to = good ? to : AS_FRAMES));
        } else if (i == 7) {
            char before[80], after[80];
            panel_folded(before, sizeof before);
            good = panel_fold_choose(v);
            if (!good)
                panel_fold_choose("");
            panel_folded(after, sizeof after);
            old = to + (strcmp(before, after) != 0);
        } else if (i == 8) {
            old = graphics;
            good = !v[0] || strcasecmp(v, "auto") == 0 || strcasecmp(v, "no") == 0;
            to = graphics = strcasecmp(v, "no") != 0;
        } else if (i == 5) {
            good = panel_choose(v);
            if (!good)
                panel_choose("");
            old = !first; /* it is shown at once */
        } else if (settings[i].yes) {
            int is = v[0] ? dk_switch(v) : to;
            good = is >= 0;
            old = *settings[i].yes;
            to = good ? is : to;
            *settings[i].yes = to != 0;
        } else {
            char *end;
            long is = v[0] ? strtol(v, &end, 10) : to;
            good = !v[0] || (!*end && is >= settings[i].least && is <= settings[i].most);
            old = *settings[i].number;
            to = good ? (int)is : to;
            *settings[i].number = to;
        }
        applied += to != old;
        if (!good)
            bad_one = settings[i].key;
    }
    return bad_one;
}

static void take_settings(void)
{
    bool git = show_git, hidden = files.hidden, pictures = graphics;
    const char *problem = read_settings(false);
    if (pictures != graphics) {
        scr_no_pictures();
        use_pictures(graphics ? can_w : 0, can_h);
        if (pane_cell_w) /* the letters may be of another size now */
            term_ask_cell();
        fit_panes();
        scr_redraw();
    }
    if (applied) {
        use_theme(theme_pick);
        if (windowed)
            viewing = false;
        focus(in_program);
        if (!show_git)
            git_forget();
        stale |= git != show_git || hidden != files.hidden;
        say("The new settings are in use");
    }
    if (problem)
        complain("%s has a value that is not understood", problem);
    dirty = true;
}

/* True if the file has changed. Then its new values are in use. */
static bool check_settings(void)
{
    static struct stat was;
    static bool known;
    struct stat st = {0};
    if (stat(own_config, &st) != 0)
        st = (struct stat){0};
    bool same = st.st_ino == was.st_ino && st.st_size == was.st_size && st.st_mtim.tv_sec == was.st_mtim.tv_sec
                && st.st_mtim.tv_nsec == was.st_mtim.tv_nsec;
    was = st;
    if (!known || same) {
        known = true;
        return false;
    }
    take_settings();
    return true;
}

static char parts_added[96]; /* to be told when somebody can see it */

/* A panel_parts in the settings would hide what a new version has on the panel. So a new part
 * is added to it, but only once: the user may take it out. */
static void add_new_parts(void)
{
    char known[256], fresh[96], names[96];
    parts_known(known, sizeof known);
    if (!known[0]) /* 0.56 and older did not keep them */
        snprintf(known, sizeof known, "cpu memory disk network battery programs docker task folio war rss song");
    panel_add_new(known, fresh, sizeof fresh, parts_added, sizeof parts_added);
    if (!fresh[0])
        return;
    size_t n = strlen(known);
    snprintf(known + n, sizeof known - n, " %s", fresh);
    if (!parts_keep(known)) /* it would be added again and again */
        parts_added[0] = 0;
    if (!parts_added[0]) {
        panel_choose(settings[5].was);
        return;
    }
    panel_names(names, sizeof names);
    if (dk_set(own_config, "panel_parts", names) != 0)
        complain("%s is not in panel_parts: %s", parts_added, strerror(errno));
    else if (check_settings() && !message_bad)
        message[0] = 0; /* the card tells it */
}

static void tell_new_parts(void)
{
    if (!parts_added[0] || mode == M_BOOT)
        return;
    if (panel != NOWHERE)
        notice(false, "New on the panel: %s. %s , and Parts takes it off", strcmp(parts_added, "zen") == 0 ? "zen, the clock of dczen when it runs" : parts_added, prefix_name);
    parts_added[0] = 0;
}

/* ---- settings to choose from -------------------------------------------- */

/* As they are in the list. What can be chosen is all that the file may have, so
 * nothing wrong gets there. */
#define PARTS_ALL "cpu memory disk network battery programs docker task zen folio war rss song modules"
#define FOLDS_ALL "system docker task zen folio war rss song programs"
typedef enum { S_ONE, S_YES, S_NUMBER, S_THEME, S_KEY, S_ORDER, S_SOME } SettingKind;
static const struct {
    const char *section, *key, *label;
    SettingKind kind;
    const char *values; /* the words to choose from, or the unit of a number */
    const char *usual;  /* or that of settings[] */
    const char *zero;   /* what 0 means */
    int step;
    const char *help[2];
} set_rows[] = {
    {"Looks", "theme", "Theme", S_THEME, NULL, "shared", NULL, 0, {"The colors. shared is the theme of all dc programs, and another one is", "only for dcos. Enter shows them all."}},
    {"Looks", "borders", "Between programs", S_ONE, "frame line bar", "frame", NULL, 0, {"A tab with many programs has a frame around each, thin lines between", "them, or bars with their names. The panel looks the same way."}},
    {"Looks", "dim", "Darken the others", S_YES, NULL, NULL, NULL, 0, {"The programs that do not have the keys are a little darker.", ""}},
    {"Looks", "shine", "Colorful names", S_YES, NULL, NULL, NULL, 0, {"The dc programs have the colors of the theme in their names on the tabs.", ""}},
    {"Looks", "icons", "Icons", S_YES, NULL, NULL, NULL, 0, {"They need a Nerd Font, 3.2 or newer, in your terminal. If you see empty", "boxes, it has another font: choose no."}},
    {"Looks", "tabs", "Ends of the tab", S_ONE, "round slant arrow plain", "round", NULL, 0, {"The shape of the chosen tab, when there are icons.", ""}},
    {"Keys", "prefix", "Key that calls dcos", S_KEY, "ctrl-space ctrl-a ctrl-b ctrl-c ctrl-d ctrl-e ctrl-f ctrl-g ctrl-k ctrl-l ctrl-n ctrl-o ctrl-p ctrl-q ctrl-r ctrl-s ctrl-t ctrl-u ctrl-v ctrl-w ctrl-x ctrl-y ctrl-z f1 f2 f3 f4 f5 f6 f7 f8 f9 f10 f11 f12", "ctrl-space", NULL, 0, {"The commands of dcos come after it. Pressed twice, it goes to the", "program. Enter, and then press the key that you want."}},
    {"Files", "files", "Place of the files", S_ONE, "tab window side", "tab", NULL, 0, {"On a tab of their own, in a window over the program, or always at the", "left side of the programs."}},
    {"Files", "split", "Width of the files", S_NUMBER, "%", NULL, NULL, 5, {"The rest of the window is for the preview or the programs. Moving the", "border with the mouse changes this too."}},
    {"Files", "hidden", "Hidden files", S_YES, NULL, NULL, NULL, 0, {"Shows the files whose names begin with a dot. The key . in the files", "changes it until dcos is closed."}},
    {"Files", "git", "Changes in git", S_YES, NULL, NULL, NULL, 0, {"Tells which files have changed, and the branch.", ""}},
    {"Files", "follow", "Preview when moving", S_YES, NULL, NULL, NULL, 0, {"With the files at the side: moving in them shows the preview. With no", "the program stays there."}},
    {"Files", "follow_shell", "Follow cd", S_YES, NULL, NULL, NULL, 0, {"The files go to the same folder when you use cd in a shell.", ""}},
    {"Panel", "panel", "Place of the panel", S_ONE, "right low left top none", "right", NULL, 0, {"At a side, in a window of 90 columns or more, two lines below or above", "the programs, or not at all."}},
    {"Panel", "zoom_panel", "With a whole window", S_YES, NULL, NULL, NULL, 0, {"The panel stays where it is when a program has the whole window.", ""}},
    {"Panel", "panel_parts", "Parts", S_ORDER, PARTS_ALL, PARTS_ALL, NULL, 0, {"What is on the panel, and in which order. task is from dcboard, zen from dczen,", "folio from dcfolio, war from dcwar, rss from dcrss, song from dcamp, modules from others."}},
    {"Panel", "panel_folded", "Folded parts", S_SOME, FOLDS_ALL, "none", NULL, 0, {"These are only a line at the side. A click on the name of a part folds", "it too."}},
    {"Panel", "panel_width", "Width at the side", S_NUMBER, "columns", NULL, NULL, 1, {"At most a third of the window. Moving the border with the mouse", "changes this too."}},
    {"Panel", "visualizer", "Visualizer", S_YES, NULL, NULL, NULL, 0, {"Bars that move with the song of dcamp.", ""}},
    {"Panel", "docker_top", "Containers", S_NUMBER, "busiest", NULL, "only trouble", 1, {"So many are told by name, if there is room. Those in trouble always are.", ""}},
    {"Panel", "folio_top", "Coins", S_NUMBER, "most valuable", NULL, NULL, 1, {"So many of those that you own in dcfolio.", ""}},
    {"Panel", "rss_top", "Articles", S_NUMBER, "newest", NULL, NULL, 1, {"So many of those that are not read in dcrss.", ""}},
    {"Panel", "docker_news", "Trouble in Docker", S_YES, NULL, NULL, NULL, 0, {"Tells when a container ends with an error, starts again and again or gets", "unhealthy."}},
    {"Last line", "load", "Load", S_YES, NULL, NULL, NULL, 0, {"The processor and the memory, when the panel does not tell them.", ""}},
    {"Last line", "song", "Song", S_YES, NULL, NULL, NULL, 0, {"What dcamp plays, when the panel does not tell it.", ""}},
    {"Programs", "graphics", "Videos and pictures", S_ONE, "auto no", "auto", NULL, 0, {"Real pictures in kitty and Ghostty on this computer. If they do not come", "with auto, leave dcos with its key and d, and start it again."}},
    {"Programs", "quiet", "Tell of silence after", S_NUMBER, "seconds", NULL, "never", 5, {"The tab of a program that you do not see says quiet, when it has written", "something and then stopped."}},
    {"Programs", "saver", "Screensaver after", S_NUMBER, "minutes", NULL, "never", 5, {"dcsaver starts when no key has been pressed for so long.", ""}},
    {"Programs", "notices", "Cards stay for", S_NUMBER, "seconds", NULL, "no cards", 1, {"Messages, and commands that got ready in another tab. Without cards they", "are on the last line only."}},
    {"Programs", "marks", "How commands ended", S_YES, NULL, NULL, NULL, 0, {"Beside each command in a shell, with the time it took.", ""}},
    {"Programs", "history", "Lines kept", S_NUMBER, "lines", NULL, NULL, 1000, {"What has scrolled away can be read, searched and copied. It is for the", "programs that are started after this."}},
};

enum { SET_FOOT = 5, SET_WORDS = 40, SET_VALUE = 29 };
static int set_pick, sub_pick = -1; /* the row, and the one in the list of its words, or -1 */
static char set_typed[8], set_note[120];
static bool set_waits; /* for a key that will call dcos */
static struct { char name[12]; bool on; } words[SET_WORDS];
static int nwords;

static int setting_of(int row)
{
    int i = 0;
    while (strcmp(settings[i].key, set_rows[row].key) != 0)
        i++;
    return i;
}

static void usual_value(int row, char *v, size_t size)
{
    int usual = settings[setting_of(row)].usual;
    if (set_rows[row].kind == S_YES)
        snprintf(v, size, "%s", usual ? "yes" : "no");
    else if (set_rows[row].kind == S_NUMBER)
        snprintf(v, size, "%d", usual);
    else
        snprintf(v, size, "%s", set_rows[row].usual);
}

/* The number of a word among many, or -1. */
static int word_in(const char *all, const char *word, size_t len)
{
    int n = 0;
    for (const char *s = all; *s; n++) {
        size_t l = strcspn(s, " ");
        if (l == len && strncasecmp(s, word, len) == 0)
            return n;
        s += l;
        s += strspn(s, " ");
    }
    return -1;
}

static void word_at(const char *all, int n, char *v, size_t size)
{
    const char *s = all;
    while (n-- > 0) {
        s += strcspn(s, " ");
        s += strspn(s, " ");
    }
    snprintf(v, size, "%.*s", (int)strcspn(s, " "), s);
}

/* What is in the file, or the usual value: also when that is not understood, and then
 * this returns false. */
static bool value_of(int row, char *v, size_t size)
{
    int i = setting_of(row);
    const char *was = settings[i].was;
    char *end;
    bool good = true;
    size_t n = 0;
    usual_value(row, v, size);
    if (!*was)
        return true;
    switch (set_rows[row].kind) {
    case S_YES:
        good = dk_switch(was) >= 0;
        if (good)
            snprintf(v, size, "%s", dk_switch(was) ? "yes" : "no");
        break;
    case S_NUMBER: {
        long is = strtol(was, &end, 10);
        good = !*end && is >= settings[i].least && is <= settings[i].most;
        if (good)
            snprintf(v, size, "%ld", is);
        break;
    }
    case S_THEME:
        good = dk_choice_find(was) != DK_NO_THEME;
        if (good)
            snprintf(v, size, "%s", was);
        break;
    case S_ONE: case S_KEY:
        if (strcmp(set_rows[row].key, "panel") == 0)
            was = new_word(was);
        good = word_in(set_rows[row].values, was, strlen(was)) >= 0;
        if (good)
            word_at(set_rows[row].values, word_in(set_rows[row].values, was, strlen(was)), v, size);
        break;
    case S_ORDER: case S_SOME: {
        char t[sizeof settings[0].was] = "";
        for (const char *s = was; *(s += strspn(s, " ,\t"));) {
            size_t len = strcspn(s, " ,\t");
            if (word_in(set_rows[row].values, s, len) >= 0)
                n += (size_t)snprintf(t + n, sizeof t - n, "%s%.*s", n ? " " : "", (int)len, s);
            else if (len != 4 || strncmp(s, "none", 4) != 0 || set_rows[row].kind != S_SOME)
                good = false;
            s += len;
        }
        if (good && n)
            snprintf(v, size, "%s", t);
        break;
    }
    }
    return good;
}

static bool is_usual(int row)
{
    char v[96], usual[96];
    bool good = value_of(row, v, sizeof v);
    usual_value(row, usual, sizeof usual);
    return good && strcmp(v, usual) == 0;
}

/* Into the file, and into use. */
static void set_value(int row, const char *v)
{
    char usual[96];
    usual_value(row, usual, sizeof usual);
    set_note[0] = 0;
    bool none = set_rows[row].kind == S_THEME && strcmp(v, usual) == 0;
    if (!settings_document(own_config) || (none ? dk_unset(own_config, "theme") : dk_set(own_config, set_rows[row].key, v)) != 0) {
        snprintf(set_note, sizeof set_note, "Not saved: %s", strerror(errno));
        return;
    }
    take_settings();
    if (!message_bad)
        message[0] = 0; /* it is seen here */
    mode = M_SETTINGS;
}

static void open_settings(void)
{
    if (!own_config[0]) {
        complain("There is no home folder for the settings");
        return;
    }
    take_settings(); /* what is in the file now */
    if (!message_bad)
        message[0] = 0;
    sub_pick = -1;
    set_typed[0] = set_note[0] = 0;
    set_waits = false;
    box.top = 0;
    mode = M_SETTINGS;
}

/* Up or down from what it is. */
static void step_value(int row, int by)
{
    char v[96];
    value_of(row, v, sizeof v);
    int i = setting_of(row), n = 0, now;
    set_note[0] = 0;
    switch (set_rows[row].kind) {
    case S_YES: set_value(row, strcmp(v, "yes") ? "yes" : "no"); return;
    case S_THEME: {
        int to = dk_choice_next(dk_choice_find(v), by);
        set_value(row, to < 0 ? "shared" : dk_theme_get(to)->name);
        return;
    }
    case S_NUMBER: {
        int step = set_rows[row].step;
        now = atoi(v);
        n = iclamp(by > 0 ? (now / step + 1) * step : (now - 1) / step * step, settings[i].least, settings[i].most);
        if (n == now || (by < 0 && !now))
            return;
        snprintf(v, sizeof v, "%d", n);
        set_value(row, v);
        return;
    }
    case S_ONE: case S_KEY:
        for (const char *s = set_rows[row].values; *s; s += strcspn(s, " "), s += strspn(s, " "))
            n++;
        now = word_in(set_rows[row].values, v, strlen(v));
        word_at(set_rows[row].values, (now + by + n) % n, v, sizeof v);
        set_value(row, v);
        return;
    case S_ORDER: case S_SOME: return;
    }
}

/* The words of a setting that can have many: those that it has come first, in their order. */
static void open_words(int row)
{
    char v[96];
    value_of(row, v, sizeof v);
    const char *all = set_rows[row].values;
    nwords = 0;
    for (const char *s = set_rows[row].kind == S_ORDER ? v : ""; *s; s += strspn(s, " ")) {
        size_t len = strcspn(s, " ");
        snprintf(words[nwords].name, sizeof words[0].name, "%.*s", (int)len, s);
        words[nwords++].on = true;
        s += len;
    }
    for (const char *s = all; *s; s += strspn(s, " ")) {
        size_t len = strcspn(s, " ");
        bool on = word_in(v, s, len) >= 0;
        if (set_rows[row].kind == S_SOME || !on) {
            snprintf(words[nwords].name, sizeof words[0].name, "%.*s", (int)len, s);
            words[nwords++].on = on;
        }
        s += len;
    }
    sub_pick = 0;
    set_note[0] = 0;
    box.top = 0;
}

static void save_words(void)
{
    char v[96] = "";
    size_t n = 0;
    for (int i = 0; i < nwords; i++)
        if (words[i].on)
            n += (size_t)snprintf(v + n, sizeof v - n, "%s%s", n ? " " : "", words[i].name);
    set_value(set_pick, n ? v : "none");
}

static void switch_word(void)
{
    int on = 0;
    for (int i = 0; i < nwords; i++)
        on += words[i].on;
    if (set_rows[set_pick].kind == S_ORDER && on == 1 && words[sub_pick].on) {
        snprintf(set_note, sizeof set_note, "One has to stay. The place of the panel can be none");
        return;
    }
    words[sub_pick].on = !words[sub_pick].on;
    save_words();
}

static void words_key(const Event *ev)
{
    int to = sub_pick;
    switch (ev->key) {
    case K_ESC: case 'q': case K_LEFT: sub_pick = -1; set_note[0] = 0; box.top = 0; return;
    case K_ENTER: case ' ': switch_word(); return;
    case K_UP: case 'k': to = (sub_pick + nwords - 1) % nwords; break;
    case K_DOWN: case 'j': to = (sub_pick + 1) % nwords; break;
    case K_HOME: to = 0; break;
    case K_END: to = nwords - 1; break;
    case '<': case '>':
        to = sub_pick + (ev->key == '<' ? -1 : 1);
        if (set_rows[set_pick].kind != S_ORDER || to < 0 || to >= nwords)
            return;
        words[SET_WORDS - 1] = words[to];
        words[to] = words[sub_pick];
        words[sub_pick] = words[SET_WORDS - 1];
        sub_pick = to;
        save_words();
        return;
    default: return;
    }
    sub_pick = to;
    set_note[0] = 0;
}

static void change_row(void)
{
    set_note[0] = 0;
    switch (set_rows[set_pick].kind) {
    case S_THEME: open_themes(); return;
    case S_KEY: set_waits = true; return;
    case S_ORDER: case S_SOME: open_words(set_pick); return;
    case S_NUMBER: snprintf(set_typed, sizeof set_typed, " "); return; /* empty, but being written */
    case S_ONE: case S_YES: step_value(set_pick, 1); return;
    }
}

static void number_key(const Event *ev)
{
    size_t n = strlen(set_typed);
    int i = setting_of(set_pick), v = atoi(set_typed);
    set_note[0] = 0;
    if (ev->key >= '0' && ev->key <= '9' && !ev->mods && n + 1 < sizeof set_typed) {
        n = set_typed[0] == ' ' ? 0 : n;
        set_typed[n] = (char)ev->key;
        set_typed[n + 1] = 0;
    } else if (ev->key == K_BACKSPACE && n > 1) {
        set_typed[n - 1] = 0;
    } else if (ev->key == K_BACKSPACE || (ev->mods & MOD_CTRL && ev->key == 'u')) {
        snprintf(set_typed, sizeof set_typed, " ");
    } else if (ev->key == K_ESC || (ev->key == K_ENTER && !strcmp(set_typed, " "))) {
        set_typed[0] = 0;
    } else if (ev->key == K_ENTER) {
        if (v < settings[i].least || v > settings[i].most) {
            snprintf(set_note, sizeof set_note, "It has to be a number from %d to %d", settings[i].least, settings[i].most);
            return;
        }
        char t[12];
        snprintf(t, sizeof t, "%d", v);
        set_typed[0] = 0;
        set_value(set_pick, t);
    }
}

static void prefix_chosen(const Event *ev)
{
    char v[16] = "";
    if (ev->mods == MOD_CTRL && ev->key == ' ')
        snprintf(v, sizeof v, "ctrl-space");
    else if (ev->mods == MOD_CTRL && ev->key >= 'a' && ev->key <= 'z')
        snprintf(v, sizeof v, "ctrl-%c", (char)ev->key);
    else if (!ev->mods && ev->key >= K_F1 && ev->key < K_F1 + 12)
        snprintf(v, sizeof v, "f%d", ev->key - K_F1 + 1);
    if (ev->key == K_ESC) {
        set_waits = false;
    } else if (word_in(set_rows[set_pick].values, v, strlen(v)) >= 0) {
        set_waits = false;
        set_value(set_pick, v);
    } else {
        snprintf(set_note, sizeof set_note, "Not that one: Ctrl with a letter but not H, I, J or M, or F1 to F12");
    }
}

static void settings_key(const Event *ev)
{
    int to = set_pick;
    char v[96];
    if (sub_pick >= 0) {
        words_key(ev);
        return;
    }
    if (set_waits) {
        prefix_chosen(ev);
        return;
    }
    if (set_typed[0]) {
        number_key(ev);
        return;
    }
    switch (ev->key) {
    case K_ESC: case 'q': case ',': mode = M_MAIN; return;
    case 'e': mode = M_MAIN; edit_settings(); return;
    case K_LEFT: case 'h': step_value(set_pick, -1); return;
    case K_RIGHT: case 'l': step_value(set_pick, 1); return;
    case K_ENTER: case ' ': change_row(); return;
    case K_DEL:
        if (!is_usual(set_pick)) {
            usual_value(set_pick, v, sizeof v);
            set_value(set_pick, v);
        }
        return;
    case K_UP: case 'k': to = (set_pick + LEN(set_rows) - 1) % LEN(set_rows); break;
    case K_DOWN: case 'j': to = (set_pick + 1) % LEN(set_rows); break;
    case K_HOME: to = 0; break;
    case K_END: to = LEN(set_rows) - 1; break;
    case K_PGUP: to = imax(set_pick - 10, 0); break;
    case K_PGDN: to = imin(set_pick + 10, LEN(set_rows) - 1); break;
    case K_TAB: /* the next section */
        while (to < LEN(set_rows) && set_rows[to].section == set_rows[set_pick].section)
            to++;
        to %= LEN(set_rows);
        break;
    default:
        if (ev->key >= '0' && ev->key <= '9' && !ev->mods && set_rows[set_pick].kind == S_NUMBER)
            snprintf(set_typed, sizeof set_typed, "%c", (char)ev->key);
        set_note[0] = 0;
        return;
    }
    set_pick = to;
    set_note[0] = 0;
}

/* The row on a line of the list, or -1 if a name of a section or nothing is there. */
static int row_on(int line)
{
    for (int i = 0, at = 0; i < LEN(set_rows); i++, at++) {
        at += !i || set_rows[i].section != set_rows[i - 1].section;
        if (at == line)
            return i;
    }
    return -1;
}

static void settings_click(int x, int row)
{
    if (row < 0 || row >= box.n) {
        if (row < 0 && sub_pick >= 0)
            words_key(&(Event){.type = EV_KEY, .key = K_ESC});
        else if (row < 0)
            mode = M_MAIN;
        return;
    }
    if (sub_pick >= 0) {
        if (box.top + row < nwords) {
            sub_pick = box.top + row;
            switch_word();
        }
        return;
    }
    int to = row_on(box.top + row);
    set_typed[0] = set_note[0] = 0;
    set_waits = false;
    if (to < 0)
        return;
    if (to != set_pick)
        set_pick = to; /* only the next click changes it */
    else if (x >= box.x + SET_VALUE && x < box.x + SET_VALUE + 2)
        step_value(to, -1);
    else if (x >= box.x + SET_VALUE)
        change_row();
}

static void draw_words(int x, int w)
{
    box.top = iclamp(iclamp(box.top, sub_pick - box.n + 1, sub_pick), 0, imax(nwords - box.n, 0));
    for (int i = 0; i < box.n && box.top + i < nwords; i++) {
        int k = box.top + i, y = box.y + 1 + i;
        Style s = k == sub_pick ? scr_selected() : scr_style(words[k].on ? DK_TEXT : DK_DIM, DK_PANEL, 0);
        char t[24];
        if (k == sub_pick)
            scr_fill(box.x + 1, y, box.w - 2, 1, s);
        snprintf(t, sizeof t, "[%c] %s", words[k].on ? 'x' : ' ', words[k].name);
        scr_text(x, y, w, s, t);
    }
    box_bar(box.y + 1, nwords, box.top, box.n);
}

static void draw_rows(int x, int w)
{
    int lines = 0, at = 0;
    for (int i = 0; i < LEN(set_rows); i++) {
        lines += 1 + (!i || set_rows[i].section != set_rows[i - 1].section);
        if (i == set_pick)
            at = lines - 1;
    }
    bool first = !set_pick || set_rows[set_pick].section != set_rows[set_pick - 1].section;
    box.top = iclamp(iclamp(box.top, at - box.n + 1, box.n > 1 ? at - first : at), 0, imax(lines - box.n, 0));
    for (int i = 0, line = -box.top; i < LEN(set_rows); i++, line++) {
        if (!i || set_rows[i].section != set_rows[i - 1].section) {
            if (line >= 0 && line < box.n)
                scr_text(x, box.y + 1 + line, w, scr_style(DK_ACCENT2, DK_PANEL, VA_BOLD), set_rows[i].section);
            line++;
        }
        if (line < 0 || line >= box.n)
            continue;
        char v[96], t[140];
        value_of(i, v, sizeof v);
        bool sel = i == set_pick, many = set_rows[i].kind == S_ORDER || set_rows[i].kind == S_SOME;
        int y = box.y + 1 + line, room = box.x + box.w - 2 - (box.x + SET_VALUE + 2);
        Style s = sel ? scr_selected() : scr_style(DK_TEXT, DK_PANEL, 0);
        if (sel)
            scr_fill(box.x + 1, y, box.w - 2, 1, s);
        scr_text(x + 2, y, SET_VALUE - 5, s, set_rows[i].label);
        if (sel && set_waits)
            snprintf(t, sizeof t, "press the key");
        else if (sel && set_typed[0])
            snprintf(t, sizeof t, "%s_", set_typed[0] == ' ' ? "" : set_typed);
        else if (set_rows[i].kind == S_NUMBER)
            snprintf(t, sizeof t, "%s%s%s", set_rows[i].zero && !strcmp(v, "0") ? set_rows[i].zero : v, set_rows[i].zero && !strcmp(v, "0") ? "" : " ",
                     set_rows[i].zero && !strcmp(v, "0") ? "" : set_rows[i].values);
        else
            snprintf(t, sizeof t, "%s", set_rows[i].kind == S_ORDER && is_usual(i) ? "all" : v);
        if (!sel)
            s = is_usual(i) ? scr_style(DK_DIM, DK_PANEL, 0) : scr_style(DK_ACCENT, DK_PANEL, VA_BOLD);
        bool arrows = sel && !many && !set_waits && !set_typed[0];
        if (arrows)
            scr_text(box.x + SET_VALUE, y, 1, s, ascii_only ? "<" : "\u25c2");
        int used = scr_text(box.x + SET_VALUE + 2, y, room - 2, s, t);
        if (arrows)
            scr_text(box.x + SET_VALUE + 3 + used, y, 1, s, ascii_only ? ">" : "\u25b8");
    }
    box_bar(box.y + 1, lines, box.top, box.n);
}

static void draw_settings(void)
{
    char t[200], title[60], usual[96];
    int foot = H >= 18 ? SET_FOOT : 1, sections = 0;
    for (int i = 0; i < LEN(set_rows); i++)
        sections += !i || set_rows[i].section != set_rows[i - 1].section;
    snprintf(title, sizeof title, sub_pick < 0 ? "Settings" : "Settings: %s", set_rows[set_pick].label);
    open_box(80, (sub_pick < 0 ? LEN(set_rows) + sections : nwords) + 2 + foot, titled(I_SETTINGS, title));
    int x = box.x + 2, w = box.w - 4, y = box.y + box.h - 1 - foot;
    box.n = imax(box.h - 2 - foot, 1);
    if (sub_pick < 0)
        draw_rows(x, w);
    else
        draw_words(x, w);
    if (foot > 1) {
        Style s = scr_style(DK_DIM, DK_PANEL, 0);
        scr_hline(box.x + 1, y, box.w - 2, scr_style(DK_LINE, DK_PANEL, 0));
        scr_text(x, y + 1, w, scr_style(DK_TEXT, DK_PANEL, 0), set_rows[set_pick].help[0]);
        scr_text(x, y + 2, w, scr_style(DK_TEXT, DK_PANEL, 0), set_rows[set_pick].help[1]);
        const int i = setting_of(set_pick);
        usual_value(set_pick, usual, sizeof usual);
        if (!value_of(set_pick, t, sizeof t))
            snprintf(t, sizeof t, "The file has \"%s\" here, which is not understood. Now it is as usual", settings[i].was);
        else if (set_rows[set_pick].kind == S_NUMBER)
            snprintf(t, sizeof t, "%s in the file. From %d to %d, usually %s", set_rows[set_pick].key, settings[i].least, settings[i].most, usual);
        else
            snprintf(t, sizeof t, "%s in the file. Usually %s", set_rows[set_pick].key, set_rows[set_pick].kind == S_ORDER ? "all" : usual);
        scr_text(x, y + 3, w, set_note[0] ? scr_style(DK_BAD, DK_PANEL, VA_BOLD) : s, set_note[0] ? set_note : t);
    } else if (set_note[0]) {
        scr_text(x, y, w, scr_style(DK_BAD, DK_PANEL, VA_BOLD), set_note);
        return;
    }
    const Hint pick_keys[] = {{"Left Right", "change"}, {"Enter", "choose"}, is_usual(set_pick) ? (Hint){"Tab", "next part"} : (Hint){"Del", "as usual"}, {"e", "edit the file"}, {"Esc", "close"}};
    static const Hint word_keys[] = {{"Space", "on or off"}, {"Esc", "back"}, {"< >", "move it"}}, type_keys[] = {{"Enter", "keep"}, {"Esc", "back"}};
    if (sub_pick >= 0)
        draw_hints(x, y + foot - 1, w, word_keys, set_rows[set_pick].kind == S_ORDER ? 3 : 2);
    else if (set_waits || set_typed[0])
        draw_hints(x, y + foot - 1, w, set_waits ? type_keys + 1 : type_keys, set_waits ? 1 : 2);
    else
        draw_hints(x, y + foot - 1, w, pick_keys, LEN(pick_keys));
}

/* Tells about a name in the file that is not one of a setting, as it may be a slip. */
static void unknown_setting(void)
{
    const char *k, *v;
    size_t len, klen, vlen;
    char *text = dk_read(own_config, &len, NULL);
    for (const char *s = text; s;) {
        s += dk_line(s, &k, &klen, &v, &vlen);
        bool known = !klen;
        for (int i = 0; i < LEN(settings) && !known; i++)
            known = strlen(settings[i].key) == klen && memcmp(settings[i].key, k, klen) == 0;
        if (!known && !(message_bad && message[0]))
            complain("There is no setting %.*s", imin((int)klen, 40), k);
        s = known && *s ? s + 1 : NULL;
    }
    free(text);
}

static bool song_moves(void)
{
    return song_get()->playing && song_on_panel() && term_attached() && !saver && !glancing();
}

/* The clock of the song goes on, and its name may move. Milliseconds to that, or -1. */
static int second_wait(uint64_t t)
{
    int second = (int)(1000 - (t - song_get()->at) % 1000), name = panel_wait(t);
    return !song_moves() ? -1 : name >= 0 ? imin(second, name) : second;
}

/* The same for the modules that are seen: the next second of any of them. */
static int modules_wait(uint64_t t)
{
    int wait = -1;
    if (!panel_module_runs() || !panel_seen() || !term_attached() || saver || glancing())
        return -1;
    for (int i = 0; i < imin(modules_count(), MODULES_SEEN); i++) {
        const Module *m = module_get(i);
        int second = (int)(1000 - ((int64_t)t - m->at) % 1000);
        if (module_runs(m))
            wait = wait < 0 ? second : imin(wait, second);
    }
    return wait;
}

/* With the files in a window there would be nothing to look at: a shell is the first
 * program. What there is to say stays on the last line. */
static void first_shell(void)
{
    char was[sizeof message];
    bool was_bad = message_bad;
    snprintf(was, sizeof was, "%s", message);
    run("shell", login_shell(), NULL);
    if (message[0])
        return;
    snprintf(message, sizeof message, "%s", was);
    message_bad = was_bad;
}

/* ---- another version of dcos in the place of this one ------------------ */

/* The programs are children of this process and the open files are its own, and both stay when
 * the process runs another program file. What they are is told through a file in memory. First
 * the new version has to read all of it and draw a picture in a process of its own: if that
 * does not go well, nothing is changed here. */

enum { CHECK_MS = 10000, CHECK_GOOD = 45 /* the exit code: any other program could give a 0 */ };

#define KEPT_TAB(kind, m) MEMBER("tab.", Tab, kind, m)
static const Member tab_kept[] = {
    KEPT_TAB(M_YES, beside), KEPT_TAB(M_INT, middle), KEPT_TAB(M_INT, inner[0]), KEPT_TAB(M_INT, inner[1]),
    KEPT_TAB(M_CHARS, label), KEPT_TAB(M_INT, group),
};
static const Member group_kept[] = {
    MEMBER("group.", Group, M_CHARS, name), MEMBER("group.", Group, M_INT, color), MEMBER("group.", Group, M_YES, folded),
};

static void save_visits(State *s, const char *dir, const char *name, const Visit *v, int n)
{
    for (int i = 0; i < n; i++) {
        state_str(s, dir, v[i].dir);
        state_str(s, name, v[i].name);
    }
}

static void save_session(State *s, int old)
{
    const Entry *e = files_current(&files);
    state_str(s, "version", VERSION);
    state_str(s, "own_path", own_path);
    state_num(s, "old", old); /* the file of this version */
    state_num(s, "listener", listener);
    state_num(s, "client", client);
    state_num(s, "client_switches", client_switches);
    state_str(s, "session", session_name);
    state_num(s, "asker", update_asker);
    state_str(s, "no_session", no_session);
    term_save(s);
    state_num(s, "W", W);
    state_num(s, "H", H);
    state_num(s, "color_bits", color_bits);
    state_num(s, "cell_w", pane_cell_w);
    state_num(s, "cell_h", pane_cell_h);
    state_num(s, "can_w", can_w);
    state_num(s, "can_h", can_h);
    state_num(s, "ascii", ascii_only);
    state_num(s, "painted", painted);
    state_str(s, "theme", theme_pick < 0 ? "shared" : dk_theme_get(theme_pick)->name);
    state_num(s, "prefix_key", prefix_key);
    state_num(s, "prefix_mods", prefix_mods);
    state_str(s, "prefix_name", prefix_name);
    state_str(s, "layout_name", layout_name);
    state_num(s, "touched", (int64_t)touched);

    state_str(s, "dir", files.dir);
    state_num(s, "hidden", files.hidden);
    state_num(s, "sort", files.sort);
    state_str(s, "file", e ? e->name : NULL);
    for (int i = 0; i < files.n && !files.flat; i++)
        if (files.all[i].marked)
            state_str(s, "marked", files.all[i].name);
    save_visits(s, "behind.dir", "behind.name", behind, nbehind);
    save_visits(s, "ahead.dir", "ahead.name", ahead, nahead);
    state_num(s, "cut", cut);
    for (int i = 0; i < nclip; i++)
        state_str(s, "clip", clip[i]);
    if (copied)
        state_data(s, "copied", copied, ncopied);
    for (int i = 0; i < nundo; i++) {
        state_num(s, "undo", undos[i].kind);
        for (int k = 0; k < undos[i].n; k++) {
            state_str(s, "undo.from", undos[i].items[k].from);
            state_str(s, "undo.to", undos[i].items[k].to);
        }
    }
    state_num(s, "older_news", older_news);
    for (int i = 0; i < nnews; i++) {
        state_num(s, "news.at", news[i].at);
        state_str(s, "news.text", news[i].text);
    }

    for (int i = 0; i < npanes; i++)
        pane_save(panes[i], s);
    for (int i = 1; i <= GROUPS; i++) {
        state_num(s, "group", i);
        state_members(s, &groups[i], group_kept, LEN(group_kept));
    }
    for (int i = 0; i < ntabs; i++) {
        const Tab *t = &tab_list[i];
        state_num(s, "tab", i);
        state_members(s, t, tab_kept, LEN(tab_kept));
        for (int k = 0; k < TAB_PANES; k++)
            state_num(s, "tab.cell", index_of(t->cell[k / 2][k % 2]));
        state_num(s, "tab.last", index_of(t->last));
    }
    modules_save(s);
    state_num(s, "cur", cur);
    state_num(s, "previous", index_of(previous));
    state_num(s, "in_program", in_program);
    state_num(s, "viewing", viewing);
    state_num(s, "zoom", zoom);
    state_num(s, "diffs", diffs);

    for (int i = 0; i < LEN(behind_us); i++) {
        if (!behind_us[i].pid)
            continue;
        state_num(s, "own.pid", behind_us[i].pid);
        state_num(s, "own.fd", behind_us[i].fd);
        state_num(s, "own.owner", behind_us[i].owner);
        state_str(s, "own.name", behind_us[i].name);
        state_str(s, "own.said", behind_us[i].said);
    }
    for (int i = 0; i < LEN(waiters); i++) {
        if (!waiters[i].p)
            continue;
        state_num(s, "waiter.fd", waiters[i].fd);
        state_num(s, "waiter.pane", index_of(waiters[i].p));
        state_str(s, "waiter.text", waiters[i].text);
        state_num(s, "waiter.end", (int64_t)waiters[i].end);
        state_num(s, "waiter.from", waiters[i].from);
    }
    for (int i = 0; i < nquestions; i++) {
        state_num(s, "question.fd", questions[i].fd);
        state_str(s, "question.text", questions[i].text);
        for (int k = 0; k < questions[i].n; k++)
            state_str(s, "question.choice", questions[i].choice[k]);
        state_num(s, "question.end", (int64_t)questions[i].end);
    }
    for (int i = 0; i < nlisteners; i++)
        state_num(s, "events.fd", listeners[i]);
}

typedef struct {
    char version[24], path[PATH_SIZE], dir[PATH_SIZE], file[PATH_SIZE], theme[24];
    char **marked;
    int nmarked, sort, old;
    bool hidden;
} Taken;

static Pane *pane_or_null(int64_t i) { return i >= 0 && i < npanes ? panes[i] : NULL; }

/* Is every program on one tab, and are the tabs whole? */
static bool tabs_are_whole(void)
{
    int on[MAX_PANES] = {0};
    for (int i = 0; i < ntabs; i++) {
        Tab *t = &tab_list[i];
        Pane *all[TAB_PANES];
        int n = tab_panes(t, all);
        bool has = false;
        for (int k = 0; k < n; k++) {
            on[index_of(all[k])]++;
            has |= all[k] == t->last;
        }
        if (!n || !t->cell[0][0] || (t->cell[1][1] && !t->cell[1][0]))
            return false;
        if (!has)
            t->last = all[0];
        t->middle = iclamp(t->middle, 1, 99);
        t->inner[0] = iclamp(t->inner[0], 1, 99);
        t->inner[1] = iclamp(t->inner[1], 1, 99);
        t->group = t->group >= 0 && t->group <= GROUPS && groups[t->group].name[0] ? t->group : 0;
    }
    for (int i = 0; i < npanes; i++)
        if (on[i] != 1)
            return false;
    return true;
}

static bool load_session(State *s, Taken *to)
{
    static VtLoad vts[MAX_PANES];
    Field f;
    int cell = 0, group = 0, own = -1, waiter = -1;
    int64_t last = -1;
    *to = (Taken){.old = -1};
    while (state_next(s, &f)) {
        const char *k = f.key;
        Tab *t = ntabs ? &tab_list[ntabs - 1] : NULL;
        if (!strcmp(k, "pane.new")) {
            if (npanes == MAX_PANES)
                return false;
            panes[npanes++] = pane_empty();
        } else if (!strncmp(k, "pane.", 5) || !strncmp(k, "vt.", 3)) {
            if (!npanes || !pane_load(panes[npanes - 1], &vts[npanes - 1], &f))
                return false;
        } else if (term_load(&f) || modules_load(&f)) {
            ;
        } else if (!strcmp(k, "group")) {
            group = iclamp((int)f.num, 1, GROUPS);
        } else if (field_member(&f, &groups[group], group_kept, LEN(group_kept))) {
            groups[group].color = iclamp(groups[group].color, 0, GROUPS - 1);
        } else if (!strcmp(k, "tab")) {
            if (ntabs == MAX_PANES)
                return false;
            tab_list[ntabs++] = (Tab){.middle = 50, .inner = {50, 50}};
            cell = 0;
        } else if (t && field_member(&f, t, tab_kept, LEN(tab_kept))) {
            ;
        } else if (t && !strcmp(k, "tab.cell")) {
            if (cell < TAB_PANES)
                t->cell[cell / 2][cell % 2] = pane_or_null(f.num);
            cell++;
        } else if (t && !strcmp(k, "tab.last")) {
            t->last = pane_or_null(f.num);
        } else if (!strcmp(k, "version")) {
            field_copy(&f, to->version, sizeof to->version);
        } else if (!strcmp(k, "own_path")) {
            field_copy(&f, to->path, sizeof to->path);
        } else if (!strcmp(k, "old")) {
            to->old = (int)f.num;
        } else if (!strcmp(k, "listener")) {
            listener = (int)f.num;
        } else if (!strcmp(k, "client_switches")) {
            client_switches = f.num != 0;
        } else if (!strcmp(k, "session")) {
            field_copy(&f, session_name, sizeof session_name);
        } else if (!strcmp(k, "client")) {
            client = (int)f.num;
        } else if (!strcmp(k, "asker")) {
            update_asker = (int)f.num;
        } else if (!strcmp(k, "no_session")) {
            field_copy(&f, no_session, sizeof no_session);
        } else if (!strcmp(k, "W")) {
            W = iclamp((int)f.num, 0, 20000);
        } else if (!strcmp(k, "H")) {
            H = iclamp((int)f.num, 0, 20000);
        } else if (!strcmp(k, "color_bits")) {
            color_bits = (int)f.num;
        } else if (!strcmp(k, "cell_w")) {
            pane_cell_w = iclamp((int)f.num, 0, 1000);
        } else if (!strcmp(k, "cell_h")) {
            use_pictures(pane_cell_w, iclamp((int)f.num, 0, 1000));
        } else if (!strcmp(k, "can_w")) {
            can_w = iclamp((int)f.num, 0, 1000);
        } else if (!strcmp(k, "can_h")) {
            can_h = iclamp((int)f.num, 0, 1000);
        } else if (!strcmp(k, "ascii")) {
            ascii_only = f.num != 0;
        } else if (!strcmp(k, "painted")) {
            painted = f.num != 0;
        } else if (!strcmp(k, "theme")) {
            field_copy(&f, to->theme, sizeof to->theme);
        } else if (!strcmp(k, "prefix_key")) {
            prefix_key = (int)f.num;
        } else if (!strcmp(k, "prefix_mods")) {
            prefix_mods = (int)f.num;
        } else if (!strcmp(k, "prefix_name")) {
            field_copy(&f, prefix_name, sizeof prefix_name);
        } else if (!strcmp(k, "layout_name")) {
            field_copy(&f, layout_name, sizeof layout_name);
        } else if (!strcmp(k, "touched")) {
            touched = (uint64_t)f.num;
        } else if (!strcmp(k, "dir")) {
            field_copy(&f, to->dir, sizeof to->dir);
        } else if (!strcmp(k, "hidden")) {
            to->hidden = f.num != 0;
        } else if (!strcmp(k, "sort")) {
            to->sort = f.num >= 0 && f.num < SORTS ? (int)f.num : 0;
        } else if (!strcmp(k, "file")) {
            field_copy(&f, to->file, sizeof to->file);
        } else if (!strcmp(k, "marked")) {
            to->marked = xrealloc(to->marked, (size_t)(to->nmarked + 1) * sizeof *to->marked);
            to->marked[to->nmarked++] = xstrdup(f.data);
        } else if (!strcmp(k, "behind.dir")) {
            push_place(behind, &nbehind, f.data, "");
        } else if (!strcmp(k, "ahead.dir")) {
            push_place(ahead, &nahead, f.data, "");
        } else if (!strcmp(k, "behind.name") || !strcmp(k, "ahead.name")) {
            Visit *v = *k == 'b' ? nbehind ? &behind[nbehind - 1] : NULL : nahead ? &ahead[nahead - 1] : NULL;
            if (v) {
                free(v->name);
                v->name = xstrdup(f.data);
            }
        } else if (!strcmp(k, "cut")) {
            cut = f.num != 0;
        } else if (!strcmp(k, "clip")) {
            clip = xrealloc(clip, (size_t)(nclip + 1) * sizeof *clip);
            clip[nclip++] = xstrdup(f.data);
        } else if (!strcmp(k, "copied")) {
            free(copied);
            copied = xmalloc(f.n + 1);
            memcpy(copied, f.data, f.n + 1);
            ncopied = f.n;
        } else if (!strcmp(k, "undo")) {
            if (nundo == UNDOS || f.num < J_COPY || f.num > J_RMDIR)
                return false;
            undos[nundo++] = (Undo){(JobKind)f.num, NULL, 0};
        } else if (nundo && !strcmp(k, "undo.from")) {
            Undo *u = &undos[nundo - 1];
            u->items = xrealloc(u->items, (size_t)(u->n + 1) * sizeof *u->items);
            u->items[u->n++] = (JobItem){xstrdup(f.data), NULL, false};
        } else if (nundo && undos[nundo - 1].n && !strcmp(k, "undo.to")) {
            Undo *u = &undos[nundo - 1];
            free(u->items[u->n - 1].to);
            u->items[u->n - 1].to = xstrdup(f.data);
        } else if (!strcmp(k, "older_news")) {
            older_news = (int)f.num;
        } else if (!strcmp(k, "news.at")) {
            if (nnews < LEN(news))
                news[nnews++].at = (time_t)f.num;
        } else if (nnews && !strcmp(k, "news.text")) {
            field_copy(&f, news[nnews - 1].text, sizeof news->text);
        } else if (!strcmp(k, "cur")) {
            cur = (int)f.num;
        } else if (!strcmp(k, "previous")) {
            last = f.num;
        } else if (!strcmp(k, "in_program")) {
            in_program = f.num != 0;
        } else if (!strcmp(k, "viewing")) {
            viewing = f.num != 0;
        } else if (!strcmp(k, "zoom")) {
            zoom = f.num != 0;
        } else if (!strcmp(k, "diffs")) {
            diffs = f.num != 0;
        } else if (!strcmp(k, "own.pid")) {
            if (++own < LEN(behind_us)) {
                behind_us[own].pid = (pid_t)f.num;
                behind_us[own].fd = -1;
            }
        } else if (own >= 0 && own < LEN(behind_us) && !strncmp(k, "own.", 4)) {
            if (!strcmp(k, "own.fd"))
                behind_us[own].fd = (int)f.num;
            else if (!strcmp(k, "own.owner"))
                behind_us[own].owner = (pid_t)f.num;
            else if (!strcmp(k, "own.name"))
                field_copy(&f, behind_us[own].name, sizeof behind_us[own].name);
            else if (!strcmp(k, "own.said"))
                field_copy(&f, behind_us[own].said, sizeof behind_us[own].said);
        } else if (!strcmp(k, "waiter.fd")) {
            if (++waiter < LEN(waiters))
                waiters[waiter].fd = (int)f.num;
        } else if (waiter >= 0 && waiter < LEN(waiters) && !strcmp(k, "waiter.pane")) {
            waiters[waiter].p = pane_or_null(f.num);
        } else if (waiter >= 0 && waiter < LEN(waiters) && !strcmp(k, "waiter.text")) {
            free(waiters[waiter].text);
            waiters[waiter].text = xstrdup(f.data);
        } else if (waiter >= 0 && waiter < LEN(waiters) && !strcmp(k, "waiter.end")) {
            waiters[waiter].end = (uint64_t)f.num;
        } else if (waiter >= 0 && waiter < LEN(waiters) && !strcmp(k, "waiter.from")) {
            waiters[waiter].from = f.num;
        } else if (!strcmp(k, "question.fd") && nquestions < QUESTIONS) {
            questions[nquestions++] = (Question){.fd = (int)f.num, .text = xstrdup(""), .told = true};
        } else if (nquestions && !strcmp(k, "question.text")) {
            free(questions[nquestions - 1].text);
            questions[nquestions - 1].text = xstrdup(f.data);
        } else if (nquestions && !strcmp(k, "question.choice") && questions[nquestions - 1].n < CHOICES) {
            questions[nquestions - 1].choice[questions[nquestions - 1].n++] = xstrdup(f.data);
        } else if (nquestions && !strcmp(k, "question.end")) {
            questions[nquestions - 1].end = (uint64_t)f.num;
        } else if (!strcmp(k, "events.fd") && nlisteners < LEN(listeners)) {
            listeners[nlisteners++] = (int)f.num;
        }
    }
    for (int i = 0; i < npanes; i++)
        if (!pane_loaded(panes[i], &vts[i]))
            return false;
    if (!to->dir[0] || !tabs_are_whole())
        return false;
    cur = iclamp(cur, 0, imax(npanes - 1, 0));
    cur_tab = npanes ? tab_index(panes[cur]) : 0;
    in_program &= npanes > 0;
    previous = pane_or_null(last);
    return true;
}

static void inherit(int fd, bool yes)
{
    if (fd >= 0)
        fcntl(fd, F_SETFD, yes ? 0 : FD_CLOEXEC);
}

/* What the program in the place of this one may use. */
static void inherit_all(bool yes)
{
    inherit(listener, yes);
    inherit(client, yes);
    inherit(update_asker, yes);
    term_inherit(yes);
    for (int i = 0; i < npanes; i++)
        inherit(panes[i]->fd, yes);
    for (int i = 0; i < LEN(behind_us); i++)
        if (behind_us[i].pid)
            inherit(behind_us[i].fd, yes);
    for (int i = 0; i < LEN(waiters); i++)
        if (waiters[i].p)
            inherit(waiters[i].fd, yes);
    for (int i = 0; i < nquestions; i++)
        inherit(questions[i].fd, yes);
    for (int i = 0; i < nlisteners; i++)
        inherit(listeners[i], yes);
}

/* Can the new version go on from here? It tries, without touching anything. */
static bool update_would_work(int state)
{
    char number[16];
    snprintf(number, sizeof number, "%d", state);
    pid_t pid = fork();
    if (pid == 0) {
        int null = open("/dev/null", O_RDWR);
        for (int i = 0; i < 3; i++)
            dup2(null, i);
        inherit(state, true);
        execl(own_path, "dcos", "--take-over-check", number, (char *)NULL);
        _exit(127);
    }
    if (pid < 0)
        return false;
    int status = 0;
    uint64_t end = now_ms() + CHECK_MS;
    pid_t r;
    while ((r = waitpid(pid, &status, WNOHANG)) == 0 && now_ms() < end)
        usleep(3000);
    if (r == 0) {
        kill(pid, SIGKILL);
        waitpid(pid, &status, 0);
        return false;
    }
    return r == pid && WIFEXITED(status) && WEXITSTATUS(status) == CHECK_GOOD;
}

/* The reason why it cannot be done now, or NULL. */
static const char *no_update(void)
{
    struct stat st;
    static char t[100];
    if (!own_path[0] || stat(own_path, &st) != 0)
        return "The file of dcos is not found";
    if (st.st_dev == own_stat.st_dev && st.st_ino == own_stat.st_ino) {
        snprintf(t, sizeof t, "dcos " VERSION " is what is installed: there is nothing newer");
        return t;
    }
    char version[24] = "";
    int major, minor;
    if (session_name[0])
        version_ask(own_path, version, sizeof version);
    if (sscanf(version, "%d.%d", &major, &minor) == 2 && !major && minor < 47) {
        snprintf(t, sizeof t, "dcos %s does not know sessions with a name", version);
        return t;
    }
    if (job_running())
        return "Files are being copied or moved. Update when that is ready";
    if (naming.pane)
        return "Files are being renamed in the editor. Close it first";
    return NULL;
}

/* Comes back only if nothing was changed. */
static void update(void)
{
    char why[200];
    State s = {0};
    update_asked = false;
    const char *no = no_update();
    if (no) {
        snprintf(why, sizeof why, "%s", no);
    } else {
        save_split();
        close_saver();
        scr_no_pictures();
        scr_redraw(); /* if this one goes on after all */
        if (reading.p)
            stop_reading();
        if (mouse_back)
            take_mouse();
        int old = open("/proc/self/exe", O_RDONLY | O_CLOEXEC);
        save_session(&s, old);
        int fd = state_file(&s);
        state_free(&s);
        char name[40] = "the new version", number[16];
        if (installed[0])
            snprintf(name, sizeof name, "dcos %s", installed);
        snprintf(number, sizeof number, "%d", fd);
        if (fd < 0) {
            snprintf(why, sizeof why, "The state of dcos cannot be told: %s", strerror(errno));
        } else if (!update_would_work(fd)) {
            snprintf(why, sizeof why, "Not updated: %s cannot go on from here. Quit with %s q and start dcos again", name, prefix_name);
        } else {
            sizes_stop();
            search_stop();
            sound_stop();
            git_forget();
            inherit_all(true);
            inherit(fd, true);
            inherit(old, true);
            execl(own_path, "dcos", "--take-over", number, (char *)NULL);
            snprintf(why, sizeof why, "Not updated: %s", strerror(errno));
            inherit_all(false);
            ask_git();
        }
        if (fd >= 0)
            close(fd);
        if (old >= 0)
            close(old);
    }
    if (update_asker >= 0) {
        order_answer(update_asker, &(Order){0}, ORDER_FAILED, why);
        update_asker = -1;
    } else {
        complain("%s", why);
        add_card(NULL, DK_BAD, "Not updated", I_WARN, why);
    }
    dirty = true;
}

/* In the new version. Returns -1 to go on, or an exit code. If what it was told is not good
 * after all, the old one goes on. */
static int take_over(const char *number, bool check, bool back)
{
    static Taken t;
    State s;
    int fd = atoi(number);
    bool good = state_read(&s, fd) && load_session(&s, &t);
    state_free(&s);
    if (!good && !check && !back && t.old >= 0) {
        char old[40];
        snprintf(old, sizeof old, "/proc/self/fd/%d", t.old);
        execl(old, "dcos", "--take-over", number, "back", (char *)NULL);
    }
    if (!good) {
        fputs("dcos: what the session was could not be read\n", stderr);
        return 1;
    }
    scr_ascii(ascii_only);
    files.hidden = t.hidden;
    files.sort = (Sort)t.sort;
    if (!files_load(&files, t.dir) && !files_load(&files, "/"))
        return 1;
    if (t.file[0] && strcmp(files.dir, t.dir) == 0)
        files_select(&files, t.file);
    for (int i = 0; i < t.nmarked; i++) {
        for (int k = 0; k < files.n; k++)
            if (strcmp(files.all[k].name, t.marked[i]) == 0)
                files_mark(&files, &files.all[k], true);
        free(t.marked[i]);
    }
    free(t.marked);
    int theme = dk_choice_find(t.theme);
    theme_pick = theme == DK_NO_THEME ? DK_SHARED : theme;
    if (check) { /* the files are not open here */
        for (int i = 0; i < npanes; i++)
            panes[i]->fd = -1;
        use_theme(theme_pick);
        if (W)
            draw();
        _exit(CHECK_GOOD);
    }
    close(fd);
    if (t.old >= 0)
        close(t.old);
    prctl(PR_SET_NAME, "dcos");
    if (!term_init(listener >= 0)) {
        perror("dcos");
        return 1;
    }
    term_go_on();
    inherit_all(false);
    pid_t others[LEN(behind_us)];
    for (int i = 0; i < LEN(behind_us); i++) {
        others[i] = behind_us[i].pid;
        if (behind_us[i].pid && behind_us[i].fd >= 0)
            term_watch(behind_us[i].fd, own_said, (void *)(intptr_t)i);
    }
    panes_adopt(panes, npanes, others, LEN(others));
    for (int i = 0; i < npanes; i++)
        pane_go_on(panes[i]);
    for (int i = 0; i < LEN(waiters); i++)
        if (waiters[i].p)
            term_watch(waiters[i].fd, waiter_gone, (void *)(intptr_t)i);
    for (int i = 0; i < nquestions; i++)
        term_watch(questions[i].fd, asker_gone, (void *)(intptr_t)questions[i].fd);
    for (int i = 0; i < nlisteners; i++)
        term_watch(listeners[i], listener_gone, (void *)(intptr_t)listeners[i]);
    for (int i = 0; i < npanes; i++)
        panes[i]->heard = true;
    was_chosen = in_program && pane() ? pane()->pid : 0;
    tell_name();
    if (listener >= 0) {
        session_go_on();
        term_watch(listener, new_client, NULL);
    }
    if (client >= 0)
        term_watch(client, client_ready, NULL);
    know_own_file();
    snprintf(own_path, sizeof own_path, "%s", t.path); /* that of an old one tells that it is deleted */
    char text[160];
    if (back)
        snprintf(text, sizeof text, "The new version did not start, so dcos " VERSION " goes on");
    else if (strcmp(t.version, VERSION) == 0)
        snprintf(text, sizeof text, "dcos " VERSION " was started again, and the programs went on");
    else
        snprintf(text, sizeof text, "dcos %s is now " VERSION ", and the programs went on", t.version);
    if (update_asker >= 0) {
        order_answer(update_asker, &(Order){0}, back ? ORDER_FAILED : ORDER_DONE, back ? text : "");
        update_asker = -1;
    }
    if (term_attached())
        add_card(NULL, back ? DK_BAD : DK_GOOD, back ? "Not updated" : "Updated", back ? I_WARN : I_GOOD, text);
    else
        tell(NULL, NOTE_NONE, "%s", text);
    installed_told = back;
    return -1;
}

/* What the command line asks for. */
typedef struct { const char *folder, *layout, *theme, *prefix; bool mouse, check, only_list, temporary, named, guessed, pictures; } Start;

/* Goes to the session, or begins one. Returns -1 to go on in it, or an exit code. */
/* The programs know where they are, so that dcos --do in them finds this session. */
static void tell_name(void)
{
    if (listener >= 0)
        setenv("DCOS_SESSION", session_called(), 1);
    else
        unsetenv("DCOS_SESSION");
}

static const char *kept_args[10]; /* of how it looks: they are for the next session too */
static int nkept_args;

/* Shows the session until the user leaves it. When another one was chosen, dcos starts
 * again for that: the installed one, which may be newer than this. */
static int be_client(int fd, const Hello *hello)
{
    const char *args[LEN(kept_args) + 4] = {"dcos", "-s"};
    int n = 3, code = client_run(fd, hello);
    if (code != CLIENT_SWITCH)
        return code;
    args[2] = session_called();
    for (int i = 0; i < nkept_args; i++)
        args[n++] = kept_args[i];
    execv(own_path, (char *const *)(uintptr_t)args);
    execv("/proc/self/exe", (char *const *)(uintptr_t)args);
    fprintf(stderr, "dcos: %s\n", strerror(errno));
    return 1;
}

static int begin(const Start *how, bool *changed)
{
    if (how->only_list || !isatty(STDOUT_FILENO)) {
        apps_load();
        list();
        return 0;
    }
    if (!isatty(STDIN_FILENO)) {
        fputs("dcos: needs an interactive terminal\n", stderr);
        return 1;
    }
    if (how->named && getenv("DCOS")) {
        fprintf(stderr, "dcos: this is inside dcos. %s S or dcos --do session %s goes there\n", prefix_name, session_called());
        return 1;
    }
    if (color_bits == 8 && how->guessed && term_all_colors())
        color_bits = 24;
    know_own_file();
    char *start_dir = realpath(how->folder ? how->folder : ".", NULL);
    static Hello hello;
    hello_init(&hello);
    hello.bits = color_bits;
    hello.mouse = how->mouse;
    hello.check = how->check;
    hello.ascii = ascii_only;
    if (how->pictures || (graphics && term_may_show_pictures())) { /* the terminal itself is asked */
        int w = 0, h = 0;
        if (!term_pictures(&w, &h) && how->pictures) {
            fputs("dcos: --experimental-graphics: this terminal cannot show pictures.\n"
                  "It has to know the graphics protocol of kitty and be on this computer, not behind ssh:\n"
                  "kitty and Ghostty do. Start dcos in one of them, or without the option.\n", stderr);
            free(start_dir);
            return 1;
        }
        hello.cell_w = (uint16_t)imin(w, 1000);
        hello.cell_h = (uint16_t)imin(h, 1000);
    }
    if (how->layout)
        snprintf(hello.layout, sizeof hello.layout, "%s", how->layout);
    if (how->theme)
        snprintf(hello.theme, sizeof hello.theme, "%s", theme_pick < 0 ? "shared" : dk_theme_get(theme_pick)->name);
    if (how->prefix)
        snprintf(hello.prefix, sizeof hello.prefix, "%s", how->prefix);
    if (getenv("DCOS")) {
        /* A session shown inside itself would draw itself for ever. */
        snprintf(no_session, sizeof no_session, "this dcos runs inside another");
    } else {
        if (how->folder && !start_dir) {
            fprintf(stderr, "dcos: %s: %s\n", how->folder, strerror(errno));
            return 1;
        }
        if (how->folder)
            fmt(hello.dir, sizeof hello.dir, "%s", start_dir);
        if (how->temporary)
            fmt(no_session, sizeof no_session, "this dcos is temporary (--temp)");
        int fd;
        for (int tries = 0; !how->temporary && (fd = session_find(&listener, no_session, sizeof no_session)) >= 0; tries++) {
            int code = be_client(fd, &hello); /* -1: it was just ending */
            if (code < 0 && tries < 50) {
                usleep(20000);
                continue;
            }
            if (code < 0)
                fputs("dcos: the session does not answer\n", stderr);
            free(start_dir);
            return code < 0 ? 1 : code;
        }
    }
    *changed = apps_load();
    if (!start_dir || !files_load(&files, start_dir)) {
        fprintf(stderr, "dcos: %s: %s\n", how->folder ? how->folder : ".", strerror(errno));
        if (listener >= 0)
            session_remove();
        return 1;
    }
    free(start_dir);
    if (listener >= 0) {
        pid_t pid = fork();
        if (pid > 0) {
            close(listener);
            int code = be_client(session_connect(), &hello);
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
    tell_name();
    if (!term_init(listener >= 0) || (listener < 0 && !term_attach(0, 1, hello.mouse))) {
        perror("dcos");
        return 1;
    }
    if (listener < 0)
        use_pictures(hello.cell_w, hello.cell_h);
    if (listener >= 0)
        term_watch(listener, new_client, NULL);
    else if (how->layout)
        snprintf(wanted_layout, sizeof wanted_layout, "%s", how->layout);
    return -1;
}

static void keep_arg(const char *a)
{
    if (nkept_args < LEN(kept_args))
        kept_args[nkept_args++] = a;
}

/* An order goes to the session it is given in. */
static void session_of_this(void)
{
    const char *name = getenv("DCOS_SESSION");
    if (name)
        session_choose(name);
}

int main(int argc, char **argv)
{
    struct dk_config shared;
    const char *folder = NULL, *layout = NULL, *theme = NULL, *prefix = NULL, *settings_problem = NULL;
    bool check = false, only_list = false, temporary = false;
    const char *take = NULL; /* from another version: see take_over */
    bool take_check = false, take_back = false, named = false, status = false, json = false, pictures = false;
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
        } else if (!strcmp(a, "-s") || !strcmp(a, "--session")) {
            if (!v)
                return bad("a value is missing", a);
            if (!session_choose(v))
                return bad("not a name for a session", v);
            named = true;
            i++;
        } else if (!strcmp(a, "--sessions")) {
            return status_sessions();
        } else if (!strcmp(a, "--do")) {
            if (!named)
                session_of_this();
            if (!v || !strcmp(v, "help"))
                fputs(do_usage, v ? stdout : stderr);
            return !v ? 2 : !strcmp(v, "help") ? 0 : order_give(argc - i - 1, argv + i + 1);
        } else if (!strcmp(a, "--take-over") || !strcmp(a, "--take-over-check")) {
            if (!v)
                return bad("a value is missing", a);
            take = v;
            take_check = strcmp(a, "--take-over") != 0;
            take_back = i + 2 < argc && !strcmp(argv[i + 2], "back");
            break;
        } else if (!strcmp(a, "--status")) {
            status = true;
        } else if (!strcmp(a, "--json")) {
            json = true;
        } else if (!strcmp(a, "--check")) {
            check = true;
        } else if (!strcmp(a, "--temp")) {
            temporary = true;
        } else if (!strcmp(a, "--list")) {
            only_list = true;
        } else if (!strcmp(a, "--config")) {
            settings_print(stdout);
            return 0;
        } else if (!strcmp(a, "--ascii")) {
            ascii = 1;
            keep_arg(a);
        } else if (!strcmp(a, "--experimental-graphics")) {
            pictures = true;
            keep_arg(a);
        } else if (!strcmp(a, "-t") || !strcmp(a, "--theme") || !strcmp(a, "--prefix") || !strcmp(a, "--colors")) {
            if (!v)
                return bad("a value is missing", a);
            i++;
            keep_arg(a);
            keep_arg(v);
            if (!strcmp(a, "--prefix"))
                prefix = v;
            else if (strcmp(a, "--colors") != 0)
                theme = v;
            else if ((bits = bits_named(v)) < 0)
                return bad("not 0, 16, 256 or 24bit", v);
        } else if (a[0] == '-' && a[1]) {
            return bad("unknown option", a);
        } else if (a[0] == '@') {
            layout = a + 1;
        } else {
            folder = a;
        }
    }
    if (json && !status)
        return bad("only for --status", "--json");
    if (named && temporary)
        return bad("not with -s", "--temp");
    if (status && !named)
        session_of_this();
    if (status)
        return status_print(json, ascii == 1 || shared.ascii == 1);
    if (layout && !*layout) {
        layouts_load();
        for (int i = 0; i < nlayouts; i++)
            puts(layouts[i]);
        return 0;
    }
    if (layout && !layout_exists(layout))
        return bad("no such layout", layout);
    if (theme && !strcmp(theme, "list")) {
        puts("shared");
        for (int i = 0; i < dk_theme_count(); i++)
            puts(dk_theme_get(i)->name);
        return 0;
    }

    /* The command line, our own settings, the shared ones, the default. */
    settings_problem = read_settings(true);
    check_settings(); /* from now on, changes to it */
    if (theme && (theme_pick = dk_choice_find(theme)) == DK_NO_THEME)
        return bad("no such theme", theme);
    if (prefix && !set_prefix(prefix))
        return bad("not a key for --prefix", prefix);
    color_bits = bits >= 0 ? bits : shared.color >= 0 ? shared.color : dk_color_bits();
    painted = shared.background != 0;
    scr_ascii(ascii_only = ascii == 1 || shared.ascii == 1);

    bool changed = false;
    int code = take ? take_over(take, take_check, take_back) : begin(&(Start){folder, layout, theme, prefix, shared.mouse != 0, check, only_list, temporary, named, bits < 0 && shared.color < 0, pictures}, &changed);
    if (code >= 0)
        return code;
    notify_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (notify_fd >= 0)
        term_watch(notify_fd, notified, NULL);
    watch_dir();
    ask_git();
    places_load();
    use_theme(theme_pick);
    if (take) {
        apps_load();
        focus(in_program);
    } else {
        if (changed || check)
            mode = M_BOOT;
        welcome_user();
        know_own_file();
    }
    add_new_parts();
    load_own();
    load_timed();
    if (apps_problem[0])
        complain("%s", apps_problem);
    else if (settings_problem)
        complain("~/.config/dcos/config: %s has a value that is not understood", settings_problem);

    uint64_t drawn = 0, load_at = 0, timed_at = 0, turn_at = 0, levels_at = 0, theme_at = 0; /* when to read them next */
    uint64_t born = now_ms(), answer_at = 0; /* when a program began to answer a key, or 0 */
    uint64_t picture_at = 0;                 /* when to try again to give one to the terminal */
    bool begun = false, asked = false;      /* a key has gone, and its answer has not been drawn */
    if (take)
        begun = true;
    else
        touched = born;
    if (term_attached()) {
        term_size(&W, &H);
        fit_panes();
    }
    while (running) {
        look_after_panes();
        look_after_own();
        look_after_modules();
        tell_waiters(NULL, false);
        look_after_questions();
        tell_news_of_tabs();
        look_after_saver();
        look_after_film();
        check_mpv();
        tell_new_parts();
        if (update_asked)
            update();
        look_after_update(now_ms()); /* before t: a card is not born after it */
        if (W && !begun) {
            begun = true;
            if (windowed && !wanted_layout[0])
                first_shell();
        }
        if (wanted_layout[0] && W) {
            char name[64];
            snprintf(name, sizeof name, "%s", wanted_layout);
            wanted_layout[0] = 0;
            open_layout(name);
        }
        uint64_t t = now_ms();
        if (stale && t - loaded_at >= 200)
            reload();
        bool wrote = false;
        int soon = -1; /* pictures of all programs are drawn 10 times a second */
        for (int i = 0; i < npanes; i++)
            if (glancing() && panes[i]->changed && t - drawn < 100)
                soon = (int)(100 - (t - drawn));
            else if (panes[i]->changed && (glancing() || shown(panes[i])))
                dirty = wrote = true;
        if (asked && wrote && !answer_at)
            answer_at = t;
        if (turn_at && t >= turn_at) {
            dirty = true;
            turn_at = 0;
        }
        if (picture_at && t >= picture_at) {
            dirty = true;
            picture_at = 0;
        }
        int turn = turn_wait(t), gleam = gleam_wait(t), second = second_wait(t), clocks = modules_wait(t);
        if (clocks >= 0)
            second = second < 0 ? clocks : imin(second, clocks);
        if (gleam >= 0 && (turn < 0 || gleam < turn))
            turn = gleam;
        if (second >= 0 && (turn < 0 || second < turn))
            turn = second;
        if (turn < 0)
            turn_at = 0;
        else if (!turn_at || t + (uint64_t)turn < turn_at)
            turn_at = t + (uint64_t)turn;
        if (prefixed && hint_at && !keys_box.n && t >= hint_at && t < hint_at + 200)
            dirty = true;
        if (load_read_now() && t >= load_at) {
            Load l = load_read();
            load_at = t + (l.cpu < 0 ? 500 : 2000);
            dirty |= l.cpu != load.cpu || l.mem != load.mem;
            if (icons_on() || panel_seen())
                dirty |= read_meters(t);
            load = l;
            read_programs(t);
            remember_load();
            meters.net = net_read(t);
            if (l.cpu >= 0)
                panel_remember(&(Facts){.load = l, .net = meters.net});
            if (docker_top && side_panel() && panel_has(PART_DOCKER))
                docker_measure();
            dirty |= panel_seen(); /* its graphs move */
        }
        bool songs = term_attached() && (song_on_panel() || (show_song && W >= WIDE));
        if (songs && t >= song_at) {
            song_ask(redraw);
            song_at = t + 4000;
        }
        bool tasks = term_attached() && task_on_panel();
        if (tasks && t >= task_at) {
            task_ask(redraw);
            task_at = t + 1000;
        }
        bool zens = term_attached() && zen_on_panel();
        if (zens && t >= zen_at) {
            zen_ask(redraw);
            zen_at = t + 1000;
        }
        App *folio = app_named("dcfolio");
        bool coins = term_attached() && folio_on_panel() && folio && folio->path[0];
        if (coins && t >= folio_at) {
            folio_ask(folio->path, redraw);
            folio_at = t + FOLIO_EVERY;
        }
        App *app_war = app_named("dcwar"), *app_rss = app_named("dcrss");
        bool wars = term_attached() && war_on_panel() && app_war && app_war->path[0];
        if (wars && t >= war_at) {
            war_ask(app_war->path, redraw);
            war_at = t + NEWS_EVERY;
        }
        bool articles = term_attached() && rss_on_panel() && app_rss && app_rss->path[0];
        if (articles && t >= rss_at) {
            rss_ask(app_rss->path, redraw);
            rss_at = t + NEWS_EVERY;
        }
        bool timed = term_attached() && panel_seen() && panel_has(PART_MODULES) && !saver && !film;
        if (timed && mode == M_MAIN && t >= timed_at) {
            load_timed();
            timed_at = t + 1000;
        }
        int next_timed = timed_run(t, timed, redraw);
        /* Another dc program, such as one in a tab, may save a theme for all. */
        bool follows = theme_pick == DK_SHARED && mode != M_THEMES && term_attached();
        if (follows && t >= theme_at) {
            if (dk_changed())
                use_theme(theme_pick);
            theme_at = t + 500;
        }
        /* The keys of the keyboard change it too, and so do headphones. */
        bool sound = term_attached() && song_on_panel() && song_get()->on;
        if (sound && t >= sound_at) {
            sound_ask(redraw);
            sound_at = t + (sound_volume(&(bool){0}) == SOUND_UNKNOWN ? 10000 : 1000);
        }
        /* Trouble is told also when the panel is not seen, and when nobody is here. */
        bool on_panel = term_attached() && docker_on_panel(), containers = on_panel || docker_news;
        if (on_panel && docker_at > t + 5000)
            docker_at = t;
        if (containers && t >= docker_at) {
            docker_ask(redraw, container_news);
            docker_at = t + (on_panel ? 5000 : 10000);
        }
        bool levels = panel_levels() && song_moves();
        if (levels && t >= levels_at) {
            song_ask_levels(panel_levels(), redraw);
            levels_at = t + 100;
        }
        if (mode == M_PALETTE && finding)
            palette_work();
        if (mouse_back && t >= mouse_back)
            take_mouse();
        look_after_welcome(t);
        if (ncards && t >= cards_at) {
            int next = cards_wait(t, false);
            cards_at = next < 0 ? t + 60000 : t + (uint64_t)next;
            dirty = true;
        }
        int wait = -1;
        /* Programs that write much are drawn 60 times a second. A key is drawn at once, and so is
         * the first answer to it, when the program has had a moment to write all of it. */
        int left = t - drawn >= 16 ? 0 : (int)(16 - (t - drawn));
        if (answer_at)
            left = t - answer_at >= ANSWER_MS ? 0 : imin(left, (int)(ANSWER_MS - (t - answer_at)));
        if (!term_attached() || term_pending()) {
            /* The picture is drawn when there is somebody to take it. */
        } else if (dirty && !left) {
            draw();
            dirty = false;
            drawn = t;
            picture_at = scr_picture_wait() < 0 ? 0 : t + (uint64_t)scr_picture_wait();
            if (answer_at)
                asked = false, answer_at = 0;
        } else if (dirty) {
            wait = left;
        }
        if (stale && (wait < 0 || wait > 200))
            wait = 200;
        for (int i = 0; i < npanes; i++)
            if (panes[i]->on && (wait < 0 || wait > 20))
                wait = 20;
        if (saver && saver->on && (wait < 0 || wait > 20))
            wait = 20;
        if (load_read_now() && (wait < 0 || t + (uint64_t)wait > load_at))
            wait = (int)(load_at - t);
        if (songs && (wait < 0 || t + (uint64_t)wait > song_at))
            wait = (int)(song_at - t);
        if (tasks && (wait < 0 || t + (uint64_t)wait > task_at))
            wait = (int)(task_at - t);
        if (zens && (wait < 0 || t + (uint64_t)wait > zen_at))
            wait = (int)(zen_at - t);
        if (coins && (wait < 0 || t + (uint64_t)wait > folio_at))
            wait = (int)(folio_at - t);
        if (wars && (wait < 0 || t + (uint64_t)wait > war_at))
            wait = (int)(war_at - t);
        if (articles && (wait < 0 || t + (uint64_t)wait > rss_at))
            wait = (int)(rss_at - t);
        if (follows && (wait < 0 || t + (uint64_t)wait > theme_at))
            wait = (int)(theme_at - t);
        if (sound && (wait < 0 || t + (uint64_t)wait > sound_at))
            wait = (int)(sound_at - t);
        if (containers && (wait < 0 || t + (uint64_t)wait > docker_at))
            wait = (int)(docker_at - t);
        if (levels && !song_no_levels() && (wait < 0 || t + (uint64_t)wait > levels_at))
            wait = (int)(levels_at - t);
        if (next_timed >= 0 && (wait < 0 || wait > next_timed))
            wait = next_timed;
        int asked_for = orders_wait(t);
        if (asked_for >= 0 && (wait < 0 || wait > asked_for))
            wait = asked_for;
        if (split_save_at && t >= split_save_at)
            save_split();
        if (split_save_at && (wait < 0 || t + (uint64_t)wait > split_save_at))
            wait = (int)(split_save_at - t);
        if (soon >= 0 && (wait < 0 || wait > soon))
            wait = soon;
        if (picture_at && (wait < 0 || t + (uint64_t)wait > picture_at))
            wait = (int)(picture_at - t);
        if (ncards && term_attached() && (wait < 0 || t + (uint64_t)wait > cards_at))
            wait = (int)(cards_at - t);
        if (turn_at && (wait < 0 || t + (uint64_t)wait > turn_at))
            wait = (int)(turn_at - t);
        if (mouse_back && (wait < 0 || t + (uint64_t)wait > mouse_back))
            wait = (int)(mouse_back - t);
        if (own_path[0] && term_attached() && (wait < 0 || t + (uint64_t)wait > installed_at))
            wait = installed_at > t ? (int)(installed_at - t) : 0;
        if (welcome_end && (wait < 0 || t + (uint64_t)wait > welcome_end))
            wait = (int)(welcome_end - t);
        if (prefixed && hint_at > t && (wait < 0 || t + (uint64_t)wait > hint_at))
            wait = (int)(hint_at - t);
        int look = panes_wait(t);
        if (look >= 0 && (wait < 0 || wait > look))
            wait = look;
        if (saver_after && !saver && term_attached()) {
            uint64_t at = touched + (uint64_t)saver_after * 60000;
            look = at > t ? (int)(at - t) : 0;
            wait = wait < 0 ? look : imin(wait, look);
        }
        if (mode == M_PALETTE && finding)
            wait = 0;
        if (!W) { /* the first client is on its way */
            wait = 1000;
            running = t - born < 5000;
        }
        Event ev;
        if (!term_poll(&ev, wait))
            continue;
        if (ev.type == EV_KEY || ev.type == EV_MOUSE || ev.type == EV_PASTE)
            touched = now_ms();
        if (ev.type == EV_KEY || ev.type == EV_PASTE)
            take_mouse();
        switch (ev.type) {
        case EV_KEY: key(&ev); dirty = asked = true; break;
        case EV_MOUSE:
            mouse(&ev);
            dirty |= ev.act != MA_MOVE || ev.btn;
            break;
        case EV_PASTE: pasted(&ev); dirty = asked = true; break;
        case EV_RESIZE:
            term_size(&W, &H);
            if (pane_cell_w) /* the letters may be of another size too */
                term_ask_cell();
            fit_panes();
            scr_redraw();
            dirty = true;
            break;
        case EV_CELL:
            if (pane_cell_w && (ev.x != pane_cell_w || ev.y != pane_cell_h)) {
                use_pictures(imin(ev.x, 1000), imin(ev.y, 1000));
                fit_panes();
                scr_redraw();
                dirty = true;
            }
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
    save_split();
    job_stop();
    job_wait();
    while (npanes)
        drop_pane(npanes - 1);
    close_saver();
    git_forget();
    sizes_stop();
    search_stop();
    sound_stop();
    leave_client(SAY_ENDED);
    scr_no_pictures();
    term_detach();
    return 0;
}
