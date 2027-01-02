#include "panel.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "docker.h"
#include "folio.h"
#include "icons.h"
#include "module.h"
#include "news.h"
#include "screen.h"
#include "song.h"
#include "sound.h"
#include "task.h"
#include "term.h"
#include "zen.h"

/* ---- what is shown ----------------------------------------------------- */

static const char *const part_name[PARTS] = {"cpu", "memory", "disk", "network", "battery", "docker", "task", "zen", "folio", "war", "rss", "song", "programs", "modules"};
static const Part usual_parts[PARTS] = {PART_CPU, PART_MEMORY, PART_DISK, PART_NETWORK, PART_BATTERY, PART_PROGRAMS, PART_DOCKER, PART_TASK, PART_ZEN, PART_FOLIO, PART_WAR, PART_RSS, PART_SONG, PART_MODULES};
/* The usual order until 0.36. It is in the settings of those who have edited them, but was not chosen. */
static const Part usual_before[] = {PART_CPU, PART_MEMORY, PART_DISK, PART_NETWORK, PART_BATTERY, PART_DOCKER, PART_TASK, PART_SONG, PART_PROGRAMS};
static Part parts[PARTS];
static int nparts;
/* Those of the dc programs by the names that are seen: DCAMP, DCBOARD, DCDOCKER and so on. */
static const Part by_name[] = {PART_SONG, PART_TASK, PART_DOCKER, PART_FOLIO, PART_RSS, PART_WAR, PART_ZEN};
/* The parts, where those that follow each other are in this order. In the place of the modules
 * is each of them: PART_MODULE and those after it. */
enum { PART_MODULE = PARTS };
static Part at_side[PARTS + MODULES_SEEN];
static int nside, nmodules; /* nmodules: that there is room for */

static Module *module_in(Part p) { return (int)p >= PART_MODULE ? module_get((int)p - PART_MODULE) : NULL; }

static int name_order(Part p)
{
    for (int i = 0; i < LEN(by_name); i++)
        if (by_name[i] == p)
            return i;
    return -1;
}

static void order_side(void)
{
    nside = 0;
    for (int i = 0; i < nparts; i++) {
        if (parts[i] == PART_MODULES) {
            for (int k = 0; k < MODULES_SEEN; k++)
                at_side[nside++] = (Part)(PART_MODULE + k);
            continue;
        }
        int k = nside++, own = name_order(parts[i]);
        for (; own >= 0 && k && name_order(at_side[k - 1]) > own; k--)
            at_side[k] = at_side[k - 1];
        at_side[k] = parts[i];
    }
}

bool panel_choose(const char *names)
{
    Part to[PARTS];
    int n = 0;
    for (const char *s = names; *(s += strspn(s, " ,\t"));) {
        size_t len = strcspn(s, " ,\t");
        int p = 0;
        while (p < PARTS && (strlen(part_name[p]) != len || strncmp(part_name[p], s, len) != 0))
            p++;
        bool twice = false;
        for (int i = 0; i < n; i++)
            twice |= (int)to[i] == p;
        if (p == PARTS)
            return false;
        if (!twice)
            to[n++] = (Part)p;
        s += len;
    }
    if (!n || (n == LEN(usual_before) && memcmp(to, usual_before, sizeof usual_before) == 0))
        memcpy(to, usual_parts, sizeof to), n = PARTS;
    memcpy(parts, to, (size_t)n * sizeof *to);
    nparts = n;
    order_side();
    return true;
}

static void put_name(char *out, size_t size, Part p)
{
    size_t n = strlen(out);
    snprintf(out + n, size - n, "%s%s", n ? " " : "", part_name[p]);
}

static bool among(const char *names, const char *name)
{
    size_t n = strlen(name);
    for (const char *s = names; *(s += strspn(s, " \n"));) {
        size_t len = strcspn(s, " \n");
        if (len == n && memcmp(s, name, n) == 0)
            return true;
        s += len;
    }
    return false;
}

void panel_add_new(const char *known, char *fresh, size_t nfresh, char *added, size_t nadded)
{
    fresh[0] = added[0] = 0;
    for (int i = 0; i < PARTS; i++) {
        Part p = usual_parts[i];
        if (among(known, part_name[p]))
            continue;
        put_name(fresh, nfresh, p);
        if (panel_has(p))
            continue;
        int at = 0;
        for (int k = i; k-- > 0 && !at;)
            for (int j = 0; j < nparts; j++)
                if (parts[j] == usual_parts[k])
                    at = j + 1;
        memmove(parts + at + 1, parts + at, (size_t)(nparts++ - at) * sizeof *parts);
        parts[at] = p;
        put_name(added, nadded, p);
    }
    order_side();
}

void panel_names(char *out, size_t size)
{
    out[0] = 0;
    for (int i = 0; i < nparts; i++)
        put_name(out, size, parts[i]);
}

bool panel_has(Part p)
{
    for (int i = 0; i < nparts; i++)
        if (parts[i] == p)
            return true;
    return false;
}

static const char *const fold_name[FOLDS] = {"system", "docker", "task", "zen", "folio", "war", "rss", "song", "programs"};
static bool folded[FOLDS];

bool panel_fold_choose(const char *names)
{
    bool to[FOLDS] = {false};
    for (const char *s = names; *(s += strspn(s, " ,\t"));) {
        size_t len = strcspn(s, " ,\t");
        int f = 0;
        while (f < FOLDS && (strlen(fold_name[f]) != len || strncmp(fold_name[f], s, len) != 0))
            f++;
        if (f < FOLDS)
            to[f] = true;
        else if (len != 4 || strncmp(s, "none", 4) != 0)
            return false;
        s += len;
    }
    memcpy(folded, to, sizeof folded);
    return true;
}

void panel_fold(int which) { folded[which] = !folded[which]; }

void panel_folded(char *names, size_t size)
{
    size_t n = 0;
    names[0] = 0;
    for (int f = 0; f < FOLDS && n < size; f++)
        if (folded[f])
            n += (size_t)snprintf(names + n, size - n, "%s%s", n ? " " : "", fold_name[f]);
    if (!n)
        snprintf(names, size, "none");
}

/* The last readings, the newest at the end. Below 0: there was none. */
enum { PAST = 128 };
static struct { double cpu, net; } past[PAST];
static int npast;

void panel_remember(const Facts *f)
{
    if (npast == PAST)
        memmove(past, past + 1, sizeof past - sizeof *past);
    else
        npast++;
    past[npast - 1].cpu = f->load.cpu < 0 ? -1 : f->load.cpu / 100.0;
    past[npast - 1].net = f->net.down < 0 ? -1 : f->net.down + f->net.up;
}

/* ---- the mouse --------------------------------------------------------- */

static struct { Spot what; int ref, x, y, w, h; } spots[96];
static int nspots;

static void spot(Spot what, int ref, int x, int y, int w, int h)
{
    if (nspots < LEN(spots) && w > 0 && h > 0) {
        spots[nspots].what = what;
        spots[nspots].ref = ref;
        spots[nspots].x = x;
        spots[nspots].y = y;
        spots[nspots].w = w;
        spots[nspots++].h = h;
    }
}

static bool runs; /* the clock of a module that is seen */
static uint64_t slide_at; /* when a long name moves, or 0 */
static int level_room;    /* columns of the visualizer, or 0 */
static bool visualizer = true;
static int nnamed, busy_rows; /* see the containers */

int panel_wait(uint64_t now) { return !slide_at ? -1 : slide_at > now + 16 ? (int)(slide_at - now) : 16; }
int panel_levels(void) { return level_room; }
void panel_visualizer(bool on) { visualizer = on; }

static void start(void)
{
    nspots = 0;
    slide_at = 0;
    level_room = 0;
    nnamed = busy_rows = 0;
    runs = false;
}

void panel_forget(void) { start(); }

static int second;
int panel_second(void) { return second; }

bool panel_module_runs(void) { return runs; }

Spot panel_at(int x, int y, int *ref)
{
    for (int i = 0; i < nspots; i++)
        if (x >= spots[i].x && x < spots[i].x + spots[i].w && y >= spots[i].y && y < spots[i].y + spots[i].h) {
            *ref = spots[i].what == ON_TIME ? (int)((int64_t)song_get()->duration * (x - spots[i].x) / imax(spots[i].w - 1, 1))
                                            : spots[i].ref;
            const Module *m = spots[i].what == ON_MODULE_TIME ? module_of(spots[i].ref) : NULL;
            second = m ? (int)((int64_t)m->duration * (x - spots[i].x) / imax(spots[i].w - 1, 1)) : 0;
            return spots[i].what;
        }
    return ON_NOTHING;
}

/* ---- pictures ---------------------------------------------------------- */

/* From the roomy one to the one that needs the fewest lines, which has no lines between its parts. */
enum { SPACED, ROOMY, CLOSE, TIGHT }; /* SPACED: with an empty line after each part */

static bool plain; /* ASCII alone */
static Borders look;

static int hot(int v, int usual) { return v >= 95 ? DK_BAD : v >= 80 ? DK_WARN : usual; }

/* A thin line, the first part of which is bright. f: 0-1, below 0 when not known. */
static void bar(int x, int y, int w, double f, int role)
{
    int half = f < 0 ? 0 : iclamp((int)(f * 2 * w + 0.5), f > 0, 2 * w);
    for (int i = 0; i < w; i++) {
        bool full = 2 * i + 1 < half, part = 2 * i + 1 == half;
        const char *c = full ? plain ? "=" : "\u2501" : part ? plain ? "=" : "\u2578" : plain ? "-" : "\u2500";
        scr_text(x + i, y, 1, scr_style(full || part ? role : DK_LINE, DK_BG, 0), c);
    }
}

/* The newest reading is at the right end. most: the value of the whole height. */
static void graph(int x, int y, int w, int h, bool net, double most, int role)
{
    for (int i = 0; i < w; i++) {
        int k = npast - w + i;
        double v = k < 0 ? -1 : net ? past[k].net : past[k].cpu;
        int level = v < 0 ? 0 : iclamp((int)(v / most * h * 8 + 0.5), 1, h * 8);
        int color = net ? role : hot((int)(v * 100), role);
        for (int r = 0; r < h; r++) {
            int n = level - (h - 1 - r) * 8;
            char c[4] = "\u2581";
            if (n <= 0 && !(v < 0 && r == h - 1))
                continue;
            c[2] = (char)(c[2] + iclamp(n - 1, 0, 7));
            scr_text(x + i, y + r, 1, scr_style(v < 0 ? DK_LINE : color, DK_BG, 0),
                     !plain ? c : v < 0 ? "_" : n < 3 ? "." : n < 6 ? ":" : "#");
        }
    }
}

/* The same of one line, for the values that a module has told, when it had told any. */
static void value_graph(int x, int y, int w, const Module *m, int role)
{
    double low = m->low, high = m->high;
    if (!m->ranged) {
        low = high = 0;
        for (int i = 0; i < m->npast; i++) {
            low = m->past[i] < low ? m->past[i] : low;
            high = m->past[i] > high ? m->past[i] : high;
        }
    }
    for (int i = 0; i < w; i++) {
        int k = m->npast - w + i;
        double part = k < 0 || high <= low ? 0 : (m->past[k] - low) / (high - low);
        int n = iclamp((int)((part < 0 ? 0 : part > 1 ? 1 : part) * 8 + 0.5), 1, 8);
        char c[4] = "\u2581";
        c[2] = (char)(c[2] + n - 1);
        scr_text(x + i, y, 1, scr_style(k < 0 ? DK_LINE : role, DK_BG, 0), !plain ? c : k < 0 ? "_" : n < 3 ? "." : n < 6 ? ":" : "#");
    }
}

static double most_net(int w)
{
    double most = 10240; /* less than that is not made to look like much */
    for (int i = imax(npast - w, 0); i < npast; i++)
        if (past[i].net > most)
            most = past[i].net;
    return most;
}

static void rate(char out[16], double v)
{
    char t[16];
    int n = 0;
    size_text(t, v < 0 ? 0 : (uint64_t)v);
    for (const char *s = t; *s; s++) /* 1.2M */
        if (*s != ' ' && !(*s == 'B' && t[0] != '0'))
            out[n++] = *s;
    out[n] = 0;
    if (strcmp(out, "0B") == 0 || v < 0)
        snprintf(out, 16, "%s", v < 0 ? "-" : "0");
}

static void clock_of(char out[16], int s)
{
    if (s >= 3600)
        snprintf(out, 16, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
    else
        snprintf(out, 16, "%d:%02d", s / 60, s % 60);
}

static void at_right(int x, int y, int w, Style s, const char *t)
{
    int n = imin(scr_width(t), w);
    scr_text(x + w - n, y, n, s, t);
}

/* ---- the lines between the parts ---------------------------------------- */

static const char docker_name[] = "DCDOCKER", task_name[] = "DCBOARD", zen_name[] = "DCZEN", folio_name[] = "DCFOLIO", war_name[] = "DCWAR", rss_name[] = "DCRSS", song_name[] = "DCAMP"; /* the programs that they are from */

static bool is_ours(const char *name)
{
    static const char *const of[] = {docker_name, task_name, zen_name, folio_name, war_name, rss_name, song_name};
    for (int i = 0; i < LEN(of); i++)
        if (strcmp(name, of[i]) == 0)
            return true;
    return false;
}

/* A title is so far from the end of its line. */
static int title_in(void) { return look == AS_BARS ? 1 : 2; }
static int title_back(void) { return look == AS_BARS ? DK_PANEL : DK_BG; }

/* The line, or the bar, that a part begins with. It goes from edge to edge. */
static void rule(int x, int y, int w)
{
    if (look == AS_BARS) {
        scr_fill(x, y, w, 1, scr_style(DK_DIM, DK_PANEL, 0));
        return;
    }
    scr_hline(x, y, w, scr_style(DK_LINE, DK_BG, 0));
    scr_meet(x - 1, y, MEET_RIGHT);
    scr_meet(x + w, y, MEET_LEFT);
}

/* What is told on it: a name at the left end, and something at the right end. arrow: before
 * the name, or NULL. */
static void title(int x, int y, int w, const char *arrow, const char *icon, int hue, const char *name, int role, const char *right, int right_role)
{
    int bg = title_back(), rn = scr_width(right), n = scr_width(name), before = arrow ? 2 : title_in();
    if (arrow)
        scr_text(x, y, 1, scr_style(DK_DIM, bg, 0), arrow);
    x += before;
    w -= before + title_in();
    int room = w - (rn ? rn + (look == AS_BARS ? 1 : 3) : 0), in = icon && room >= n + 2 ? 2 : 0;
    if (n > room && (n <= 4 || room < 3))
        n = 0; /* a part of a short name tells nothing */
    n = imin(n, room - in);
    if (n > 0) {
        scr_fill(x - 1, y, in + n + 2, 1, scr_style(DK_TEXT, bg, 0));
        if (in)
            scr_text(x, y, 1, scr_style(hue, bg, 0), icon);
        scr_text(x + in, y, n, scr_style(role, bg, VA_BOLD), name);
        if (is_ours(name))
            scr_text(x + in, y, imin(n, 2), scr_style(DK_ACCENT, bg, VA_BOLD), "DC");
    }
    if (rn) {
        rn = imin(rn, w);
        scr_fill(x + w - rn - 1, y, rn + 2, 1, scr_style(DK_TEXT, bg, 0));
        scr_text(x + w - rn, y, rn, scr_style(right_role, bg, look == AS_BARS || right_role != DK_DIM ? VA_BOLD : 0), right);
    }
}

/* ---- the machine ------------------------------------------------------- */

typedef struct { const char *name, *icon; int value, hue, role; char text[16]; } Meter;

/* False if there is nothing to tell. */
static bool meter(Part p, const Facts *f, Meter *m)
{
    int v = p == PART_CPU ? f->load.cpu : p == PART_MEMORY ? f->load.mem : p == PART_DISK ? f->disk : f->battery;
    switch (p) {
    case PART_CPU: *m = (Meter){"CPU", I_CPU, v, DK_ACCENT, 0, ""}; break;
    case PART_MEMORY: *m = (Meter){"MEM", I_MEMORY, v, DK_ACCENT2, 0, ""}; break;
    case PART_DISK: *m = (Meter){"DISK", I_DISK, v, DK_S8, 0, ""}; break;
    case PART_BATTERY: *m = (Meter){"BAT", f->charging ? I_BOLT : icon_battery(imax(v, 0)), v, DK_GOOD, 0, ""}; break;
    default: return false;
    }
    if (v < 0 && (p == PART_DISK || p == PART_BATTERY))
        return false;
    m->role = p == PART_BATTERY ? f->charging || v > 20 ? DK_TEXT : v > 10 ? DK_WARN : DK_BAD
              : p == PART_DISK ? v >= 95 ? DK_BAD : v >= 90 ? DK_WARN : DK_TEXT : hot(v, DK_TEXT);
    if (m->role != DK_TEXT)
        m->hue = m->role;
    if (v < 0)
        snprintf(m->text, sizeof m->text, "-");
    else
        snprintf(m->text, sizeof m->text, "%s%d%%", p == PART_BATTERY && f->charging && !icons_on() ? "+" : "", v);
    return true;
}

/* A name with its icon. Returns the columns. */
static int label(int x, int y, int w, const char *icon, int hue, const char *name)
{
    int in = 0;
    if (icons_on()) {
        scr_text(x, y, 1, scr_style(hue, DK_BG, 0), icon);
        in = 2;
    }
    return in + scr_text(x + in, y, w - in, scr_style(DK_DIM, DK_BG, VA_BOLD), name);
}

/* "down 1.2M  up 80K" with arrows. */
static void net_text(char out[48], const Net *n, bool narrow)
{
    char down[16], up[16];
    rate(down, n->down);
    rate(up, n->up);
    snprintf(out, 48, plain ? "in %s out %s" : narrow ? "\u2193%s \u2191%s" : "\u2193 %s  \u2191 %s", down, up);
}

/* ---- the containers ---------------------------------------------------- */

enum { WORST = 3, BUSIEST = 9 }; /* so many of those in trouble are told by name */
static char named[WORST + BUSIEST][sizeof ((Container *)0)->name]; /* the ones that the mouse finds */
static int busiest = 3;

void panel_busiest(int n) { busiest = imin(n, BUSIEST); }
const char *panel_container(int ref) { return ref > 0 && ref <= nnamed ? named[ref - 1] : NULL; }

static void spot_container(int x, int y, int w, const Container *c)
{
    if (nnamed == LEN(named))
        return;
    memcpy(named[nnamed++], c->name, sizeof *named);
    spot(ON_DOCKER, nnamed, x, y, w, 1);
}

static int trouble_role(const Container *c) { return c->trouble == C_FAILED ? DK_BAD : c->trouble ? DK_WARN : DK_TEXT; }

/* The name, and what is wrong if there is room for it too. */
static void trouble(int x, int y, int w, const Container *c)
{
    const char *sign = c->trouble == C_FAILED ? plain ? "x" : icon_or(I_BAD, "\u2717")
                       : c->trouble == C_RESTARTING ? plain ? "~" : icon_or(I_AGAIN, "\u21bb") : plain ? "!" : icon_or(I_WARN, "!");
    spot_container(x, y, w, c);
    scr_text(x, y, 1, scr_style(trouble_role(c), DK_BG, VA_BOLD), sign);
    int n = 2 + scr_text(x + 2, y, w - 2, scr_style(DK_TEXT, DK_BG, 0), c->name);
    if (n + 1 + scr_width(c->what) <= w)
        at_right(x + n, y, w - n, scr_style(trouble_role(c), DK_BG, 0), c->what);
}

/* How many of all of them run. */
static int docker_count(char out[32])
{
    const Containers *c = docker_get();
    snprintf(out, 32, "%d/%d", c->running, c->n);
    return c->bad ? trouble_role(c->of) : DK_TEXT;
}

/* When there is nothing else to tell. */
static const char *docker_well(void) { return docker_get()->running == docker_get()->n ? "all are running" : "all is well"; }

/* Those in trouble and the busiest ones. */
static void side_docker(int x, int y, int w)
{
    const Containers *c = docker_get();
    const Container *busy[BUSIEST];
    char t[32];
    if (!c->bad && !busy_rows)
        scr_text(x, y, w, scr_style(DK_DIM, DK_BG, 0), docker_well());
    for (int i = 0; i < imin(c->bad, WORST); i++)
        trouble(x, y++, w, &c->of[i]);
    if (c->bad > WORST) {
        snprintf(t, sizeof t, "+%d more", c->bad - WORST);
        scr_text(x + 2, y++, w - 2, scr_style(DK_DIM, DK_BG, 0), t);
    }
    for (int i = 0, n = docker_busiest(busy, busy_rows); i < n; i++, y++) {
        int cpu = busy[i]->cpu;
        if (cpu && cpu < 100)
            snprintf(t, sizeof t, "%d.%d%%", cpu / 10, cpu % 10);
        else
            snprintf(t, sizeof t, "%d%%", (cpu + 5) / 10);
        spot_container(x, y, w, busy[i]);
        scr_text(x + 2, y, w - 3 - scr_width(t), scr_style(DK_DIM, DK_BG, 0), busy[i]->name);
        at_right(x, y, w, scr_style(cpu >= 800 ? DK_WARN : cpu ? DK_TEXT : DK_DIM, DK_BG, 0), t);
    }
}

/* ---- the task ---------------------------------------------------------- */

/* How long its clock has run. */
static int task_time(char out[32])
{
    const Task *k = task_get();
    snprintf(out, 32, "%d:%02d%s", k->minutes / 60, k->minutes % 60, k->unsure ? "?" : "");
    return k->unsure ? DK_WARN : DK_GOOD;
}

/* A text with a sign at its end if there is no room for all of it. */
static void shortened(int x, int y, int w, int role, const char *t)
{
    bool cut = scr_width(t) > w;
    int n = scr_text(x, y, cut ? w - 1 : w, scr_style(role, DK_BG, 0), t);
    if (cut)
        scr_text(x + n, y, 1, scr_style(DK_DIM, DK_BG, 0), plain ? "~" : "\u2026");
}

static void task_title(int x, int y, int w) { shortened(x, y, w, DK_TEXT, task_get()->title); }

static bool task_on_a_line(int w) { return scr_width(task_get()->key) + 1 + scr_width(task_get()->title) <= w; }

/* Its key and title, on two lines if there are rows for that and one is too short. */
static void task_text(int x, int y, int w, int rows)
{
    int n = scr_text(x, y, w, scr_style(DK_S1 + task_get()->color - 1, DK_BG, VA_BOLD), task_get()->key) + 1;
    if (rows > 1)
        task_title(x, y + 1, w);
    else if (w - n >= 3)
        task_title(x + n, y, w - n);
}

/* ---- the clock of dczen ------------------------------------------------- */

/* What is left of it. */
static int zen_time(char out[32])
{
    const Zen *z = zen_get();
    if (z->over)
        snprintf(out, 32, "over");
    else if (z->left < 60)
        snprintf(out, 32, "%d s", z->left);
    else
        snprintf(out, 32, "%d min", z->left / 60);
    return z->over ? DK_WARN : z->paused ? DK_DIM : z->work ? DK_ACCENT : DK_GOOD;
}

/* What it is and when it ends, and how far it is if there is a line for that. */
static void zen_text(int x, int y, int w, int rows)
{
    const Zen *z = zen_get();
    char t[48] = "";
    const char *name = z->work ? "Work" : "Break";
    int n = scr_text(x, y, w, scr_style(DK_TEXT, DK_BG, 0), name) + 1;
    if (z->paused) {
        snprintf(t, sizeof t, "paused");
    } else if (z->over) {
        snprintf(t, sizeof t, "has ended");
    } else {
        time_t at = (time_t)z->until;
        struct tm tm;
        strftime(t, sizeof t, "until %H:%M", localtime_r(&at, &tm));
    }
    if (n + scr_width(t) <= w)
        at_right(x + n, y, w - n, scr_style(DK_DIM, DK_BG, 0), t);
    if (rows > 1)
        bar(x, y + 1, w, 1 - (double)z->left / z->length, z->paused ? DK_DIM : z->work ? DK_ACCENT : DK_GOOD);
}

/* ---- the coins ---------------------------------------------------------- */

static int coins = 5;

void panel_coins(int n) { coins = n; }

static int change_role(double change, bool known)
{
    return !known || folio_old() ? DK_DIM : change >= 0.005 ? DK_GOOD : change <= -0.005 ? DK_BAD : DK_DIM;
}

/* As +3.61%. The sign and the color tell the direction. */
static void change_text(char out[32], double change, bool known)
{
    if (!known)
        snprintf(out, 32, "-");
    else if (change < 0.005 && change > -0.005)
        snprintf(out, 32, "0.00%%");
    else
        snprintf(out, 32, "%+.2f%%", change);
}

/* Of all of them together. */
static int folio_change(char out[48])
{
    char t[32];
    change_text(t, folio_get()->change, folio_get()->known);
    snprintf(out, 48, "%s", folio_get()->known ? t : "");
    return change_role(folio_get()->change, folio_get()->known);
}

/* As many decimals as in dcfolio: 43339.61, 1.0312 and 0.04013. */
static void price_text(char out[32], double v)
{
    int d = v >= 100 || v <= 0 ? 2 : 4;
    for (double s = v; s > 0 && s < 0.1 && d < 14; s *= 10)
        d++;
    snprintf(out, 32, "%.*f", d, v);
}

/* The most valuable ones, one on a line: $NIGHT/USDT 0.04013 +3.61%. What they are quoted in
 * is left out of all if there is no room for it in one. */
static void coin_lines(int x, int y, int w, int rows)
{
    const Folio *f = folio_get();
    int n = imin(imin(rows, coins), f->n), names = 0, pairs = 0, prices = 0, changes = 0;
    char t[48];
    for (int i = 0; i < n; i++) {
        const Coin *c = &f->of[i];
        int name = 1 + scr_width(c->symbol);
        names = imax(names, name);
        pairs = imax(pairs, name + 1 + scr_width(c->currency));
        price_text(t, c->price);
        prices = imax(prices, scr_width(t));
        change_text(t, c->change, c->known);
        changes = imax(changes, scr_width(t));
    }
    int room = w - prices - changes - 2;
    bool pair = pairs <= room, price = room >= imin(names, 5);
    if (!price)
        room = w - changes - 1;
    for (int i = 0; i < n; i++, y++) {
        const Coin *c = &f->of[i];
        snprintf(t, sizeof t, "$%s", c->symbol);
        int k = scr_text(x, y, room, scr_style(DK_TEXT, DK_BG, 0), t);
        if (pair && c->currency[0]) {
            snprintf(t, sizeof t, "/%s", c->currency);
            scr_text(x + k, y, room - k, scr_style(DK_DIM, DK_BG, 0), t);
        }
        if (price) {
            price_text(t, c->price);
            at_right(x, y, w - changes - 1, scr_style(folio_old() ? DK_DIM : DK_BRIGHT, DK_BG, 0), t);
        }
        change_text(t, c->change, c->known);
        at_right(x, y, w, scr_style(change_role(c->change, c->known), DK_BG, 0), t);
    }
    if (rows > n && f->n > n) {
        snprintf(t, sizeof t, "+%d more", f->n - n);
        scr_text(x, y, w, scr_style(DK_DIM, DK_BG, 0), t);
    }
}

/* ---- the war ----------------------------------------------------------- */

/* 1234567 as 1,234,567. */
static void thousands(char out[24], int v)
{
    char t[16];
    int n = snprintf(t, sizeof t, "%d", v), k = 0;
    for (int i = 0; i < n; i++) {
        if (i && (n - i) % 3 == 0)
            out[k++] = ',';
        out[k++] = t[i];
    }
    out[k] = 0;
}

static int alert_text(char out[32])
{
    int n = war_get()->alerts;
    if (n < 0) /* dcwar has fetched nothing for ten minutes */
        snprintf(out, 32, "no new data");
    else if (n)
        snprintf(out, 32, "%d region%s", n, n > 1 ? "s" : "");
    else
        snprintf(out, 32, "none");
    return n < 0 ? DK_DIM : n ? DK_BAD : DK_GOOD;
}

/* The day of the losses, as 29 Dec. It turns yellow when a report or two have not come. */
static int war_day(char out[48])
{
    static const char month[12][4] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    struct tm t = {.tm_isdst = -1, .tm_hour = 12};
    if (sscanf(war_get()->date, "%4d-%2d-%2d", &t.tm_year, &t.tm_mon, &t.tm_mday) != 3 || t.tm_mon < 1 || t.tm_mon > 12) {
        out[0] = 0;
        return DK_DIM;
    }
    t.tm_year -= 1900;
    t.tm_mon--;
    snprintf(out, 48, "%d %s", t.tm_mday, month[t.tm_mon]);
    return time(NULL) - mktime(&t) > 3 * 86400 ? DK_WARN : DK_DIM;
}

/* What is told of it all on one line. */
static int war_short(char out[48])
{
    char t[32];
    if (war_get()->alerts <= 0)
        return war_day(out);
    int role = alert_text(t);
    snprintf(out, 48, "%s", t);
    return role;
}

static int war_rows(void) { return 1 + (war_get()->day >= 0) + (war_get()->km2 > 0); }

static void war_lines(int x, int y, int w, int rows)
{
    const War *k = war_get();
    char t[64], v[24], more[40] = "";
    Style dim = scr_style(DK_DIM, DK_BG, 0);
    int role = alert_text(t);
    scr_text(x, y, w, scr_style(DK_TEXT, DK_BG, 0), "Air alert");
    at_right(x, y++, w, scr_style(role, DK_BG, role == DK_BAD ? VA_BOLD : 0), t);
    if (k->day >= 0 && --rows > 0) {
        thousands(v, k->day);
        snprintf(t, sizeof t, "+%s", v);
        if (k->average >= 0) {
            thousands(v, k->average);
            snprintf(more, sizeof more, " avg %s", v);
        }
        int n = scr_width(t), m = scr_width(more);
        const char *name = 10 + n + m <= w ? "Personnel" : "Losses";
        if (scr_width(name) + 1 + n + m > w)
            more[0] = 0, m = 0;
        scr_text(x, y, w - n - 1, scr_style(DK_TEXT, DK_BG, 0), name);
        at_right(x, y, w, dim, more);
        at_right(x, y++, w - m, scr_style(DK_BRIGHT, DK_BG, 0), t);
    }
    if (k->km2 > 0 && --rows > 0) {
        thousands(v, (int)(k->km2 + 0.5));
        snprintf(more, sizeof more, k->part > 0 ? " %.1f%%" : "", k->part);
        snprintf(t, sizeof t, "%s km%s", v, plain ? "2" : "\u00b2");
        if (9 + scr_width(t) + scr_width(more) <= w)
            strcat(t, more);
        scr_text(x, y, w - scr_width(t) - 1, dim, "Occupied");
        at_right(x, y, w, dim, t);
    }
}

/* ---- what is not read --------------------------------------------------- */

static int headlines = 3;

void panel_headlines(int n) { headlines = n; }

static int rss_rows(void) { return imin(rss_get()->n, headlines); }

static int rss_count(char out[48])
{
    snprintf(out, 48, "%d unread", rss_get()->unread);
    return DK_ACCENT;
}

/* A feed has always the same color. */
static int feed_role(const char *name)
{
    unsigned h = 5381;
    for (; *name; name++)
        h = h * 33 + (unsigned char)*name;
    return DK_S1 + (int)(h % 8);
}

/* The name of the feed, and the title. A long name leaves the most of the line to the title. */
static void rss_lines(int x, int y, int w, int rows)
{
    const Rss *r = rss_get();
    int n = imin(rows, rss_rows()), names = 0;
    for (int i = 0; i < n; i++)
        names = imax(names, scr_width(r->of[i].feed));
    names = imin(names, imax(w / 3, 5));
    for (int i = 0; i < n; i++, y++) {
        shortened(x, y, names, feed_role(r->of[i].feed), r->of[i].feed);
        shortened(x + names + 1, y, w - names - 1, DK_TEXT, r->of[i].title);
    }
}

/* ---- the song ---------------------------------------------------------- */

/* A text that is too long goes slowly to its end and back while the song plays. */
static void slide(int x, int y, int w, Style st, const char *text)
{
    enum { REST = 2500, STEP = 350 }; /* at both ends, and for each column */
    static char title[sizeof song_get()->title];
    static uint64_t since;
    const Song *s = song_get();
    uint64_t t = now_ms();
    int over = scr_width(text) - w;
    if (strcmp(title, s->title) != 0) {
        memcpy(title, s->title, sizeof title);
        since = t;
    }
    if (over <= 0 || w < 1 || !s->playing) {
        scr_text(x, y, w, st, text);
        return;
    }
    int way = REST + over * STEP, at = (int)((t - since) % (uint64_t)(2 * way)), k = at % way;
    int gone = k < REST ? 0 : (k - REST) / STEP + 1;
    uint64_t next = t + (uint64_t)(k < REST ? REST - k : STEP - (k - REST) % STEP);
    slide_at = slide_at && slide_at < next ? slide_at : next;
    scr_from(x, y, w, st, text, at < way ? gone : over - gone);
}

/* The sound from the low to the high, a bar in each column. */
static void draw_levels(int x, int y, int w)
{
    int n;
    const int *v = song_levels(&n);
    for (int i = 0; i < w; i++) {
        int k = v[i * n / w] * 8 / 100;
        char c[4] = "\u2581";
        c[2] = (char)(c[2] + iclamp(k - 1, 0, 7));
        scr_text(x + i, y, 1, scr_style(!k ? DK_LINE : k > 5 ? DK_ACCENT : DK_ACCENT2, DK_BG, 0),
                 !plain ? c : !k ? "_" : k < 3 ? "." : k < 6 ? ":" : "#");
    }
}

enum { BUTTONS = 10 };

/* Previous, pause or play, and next, all of the same size. */
static void buttons(int x, int y, int step)
{
    bool on = song_get()->playing;
    const char *t[3] = {plain ? "<<" : icon_or(I_PREVIOUS, "\u25c2\u25c2"),
                        plain ? on ? "||" : "> " : on ? icon_or(I_PAUSE, "\u25aa\u25aa") : icon_or(I_PLAY, "\u25b8 "),
                        plain ? ">>" : icon_or(I_NEXT, "\u25b8\u25b8")};
    static const Spot of[3] = {ON_PREVIOUS, ON_TOGGLE, ON_NEXT};
    for (int i = 0; i < 3; i++) {
        scr_text(x + i * step, y, 2, scr_style(i == 1 ? DK_ACCENT : DK_TEXT, DK_BG, i == 1 ? VA_BOLD : 0), t[i]);
        spot(of[i], 0, x + i * step - 1, y, step, 1);
    }
}

/* The time that has gone, and the length if there is one and room for it. */
static void times(char out[40], int room)
{
    char now[16], of[16];
    clock_of(now, song_position());
    clock_of(of, song_get()->duration);
    int n = snprintf(out, 40, "%s / %s", now, of);
    if (n > room)
        n = snprintf(out, 40, "%s/%s", now, of);
    if (n > room || !song_get()->duration)
        snprintf(out, 40, "%s", now);
}

/* The buttons, and the time at the right end. */
static void controls(int x, int y, int w)
{
    char t[40];
    times(t, w - BUTTONS - 1);
    int step = !strchr(t, '/') && song_get()->duration ? 3 : 4; /* closer, to make room */
    if (step == 3)
        times(t, w - (BUTTONS - 2) - 1);
    buttons(x, y, step);
    at_right(x + BUTTONS - 2, y, w - BUTTONS + 2, scr_style(DK_DIM, DK_BG, 0), t);
}

/* Not for a radio station, which has no end. Returns the lines it took. */
static int song_bar(int x, int y, int w)
{
    const Song *s = song_get();
    if (!s->duration)
        return 0;
    bar(x, y, w, (double)song_position() / s->duration, s->playing ? DK_ACCENT2 : DK_DIM);
    spot(ON_TIME, 0, x, y, w, 1);
    return 1;
}

int panel_volume(int right, int y)
{
    char t[24];
    bool muted;
    int v = sound_volume(&muted);
    if (song_get()->output[0]) /* that is not the output that the system tells about */
        v = song_get()->volume, muted = song_get()->muted;
    if (v == SOUND_ASKED)
        return 0;
    if (muted)
        snprintf(t, sizeof t, "%s", icons_on() ? I_MUTED " muted" : "muted");
    else /* what dcamp has itself, if the system does not tell */
        snprintf(t, sizeof t, icons_on() ? I_VOLUME " %d%%" : "vol %d%%", v < 0 ? song_get()->volume : v);
    int n = scr_width(t);
    if (!song_get()->on)
        return 0;
    scr_text(right - n - 1, y, n, scr_style(DK_DIM, DK_PANEL, 0), t);
    spot(ON_VOLUME, 0, right - n - 1, y, n, 1);
    return n + 2;
}

/* ---- what other programs tell of themselves ----------------------------- */

static int module_hue(const Module *m)
{
    static const int of[MODULE_STATES] = {DK_ACCENT, DK_ACCENT2, DK_DIM, DK_ACCENT, DK_GOOD, DK_WARN, DK_BAD};
    return of[m->state];
}

/* What is at the right end of its first line. alone: there is nothing else of it to be seen. */
static int module_short(char out[48], const Module *m, bool alone)
{
    static const char *const word[MODULE_STATES] = {"", "", "paused", "busy", "ok", "warning", "failed"};
    char t[16];
    if (m->percent >= 0 && m->state != MODULE_WARN && m->state != MODULE_BAD) {
        snprintf(out, 48, "%d%%", m->percent);
    } else if (alone && m->duration && m->state == MODULE_PLAYING) {
        clock_of(t, module_position(m));
        snprintf(out, 48, "%s", t);
        runs |= module_runs(m);
    } else if (alone && m->value[0] && m->state != MODULE_WARN && m->state != MODULE_BAD) {
        snprintf(out, 48, "%s", m->value);
    } else {
        snprintf(out, 48, "%s", word[m->state]);
    }
    return module_hue(m);
}

/* As it is told, but like the names of the other parts. */
static void module_name(char out[32], const Module *m)
{
    snprintf(out, 32, "%s", m->name[0] ? m->name : "module");
    for (char *c = out; *c; c++)
        if (*c >= 'a' && *c <= 'z')
            *c = (char)(*c - 'a' + 'A');
}

static bool module_buttons(const Module *m) { return m->command[DO_PREVIOUS][0] || m->command[DO_PAUSE][0] || m->command[DO_NEXT][0]; }

static int module_rows(const Module *m, int level)
{
    return 1 + (level <= ROOMY ? (m->text[0] != 0) + m->rows + (m->value[0] != 0) : 0) + (m->buttons > 0) + (m->duration || m->percent >= 0) + (m->duration || module_buttons(m));
}

/* The buttons that it has, and the time at the right end. */
static void module_controls(int x, int y, int w, const Module *m)
{
    bool on = m->state == MODULE_PLAYING || m->state == MODULE_BUSY;
    const char *t[3] = {plain ? "<<" : icon_or(I_PREVIOUS, "\u25c2\u25c2"),
                        plain ? on ? "||" : "> " : on ? icon_or(I_PAUSE, "\u25aa\u25aa") : icon_or(I_PLAY, "\u25b8 "),
                        plain ? ">>" : icon_or(I_NEXT, "\u25b8\u25b8")};
    static const Spot of[3] = {ON_MODULE_PREVIOUS, ON_MODULE_PAUSE, ON_MODULE_NEXT};
    static const ModuleDo does[3] = {DO_PREVIOUS, DO_PAUSE, DO_NEXT};
    int used = module_buttons(m) ? BUTTONS - 2 : 0;
    for (int i = 0; i < 3; i++) {
        if (!m->command[does[i]][0])
            continue;
        scr_text(x + i * 3, y, 2, scr_style(i == 1 ? DK_ACCENT : DK_TEXT, DK_BG, i == 1 ? VA_BOLD : 0), t[i]);
        spot(of[i], (int)m->owner, x + i * 3 - 1, y, 3, 1);
    }
    if (!m->duration)
        return;
    char now[16], all[16], both[40];
    clock_of(now, module_position(m));
    clock_of(all, m->duration);
    if (snprintf(both, sizeof both, "%s / %s", now, all) > w - used - 1 && snprintf(both, sizeof both, "%s/%s", now, all) > w - used - 1)
        snprintf(both, sizeof both, "%s", now);
    at_right(x + used, y, w - used, scr_style(DK_DIM, DK_BG, 0), both);
}

static void side_module(int x, int y, int w, int level, const Module *m)
{
    int owner = (int)m->owner;
    shortened(x, y++, w, m->state == MODULE_BAD ? DK_BAD : m->state == MODULE_WARN ? DK_WARN : DK_BRIGHT, m->title);
    if (level <= ROOMY && m->text[0])
        shortened(x, y++, w, DK_DIM, m->text);
    for (int i = 0; level <= ROOMY && i < m->rows; i++, y++) {
        int n = imin(scr_width(m->row[i].right), w);
        shortened(x, y, w - n - (n > 0), DK_TEXT, m->row[i].left);
        at_right(x, y, w, scr_style(DK_BRIGHT, DK_BG, 0), m->row[i].right);
    }
    if (level <= ROOMY && m->value[0]) {
        int n = scr_width(m->value);
        value_graph(x, y, w - n - 1, m, module_hue(m));
        at_right(x, y++, w, scr_style(DK_BRIGHT, DK_BG, 0), m->value);
    }
    if (m->duration) {
        bar(x, y, w, (double)module_position(m) / m->duration, module_hue(m));
        if (m->command[DO_SEEK][0])
            spot(ON_MODULE_TIME, owner, x, y, w, 1);
        y++;
    } else if (m->percent >= 0) {
        bar(x, y++, w, m->percent / 100.0, module_hue(m));
    }
    if (m->duration || module_buttons(m))
        module_controls(x, y++, w, m);
    for (int i = 0, at = 0; i < m->buttons; i++) {
        char t[24];
        int n = scr_width(m->label[i]) + 2;
        if (at + n > w)
            break;
        snprintf(t, sizeof t, "[%s]", m->label[i]);
        scr_text(x + at, y, n, scr_style(DK_ACCENT, DK_BG, 0), t);
        spot(ON_MODULE_BUTTON + (Spot)i, owner, x + at, y, n, 1);
        at += n + 1;
    }
    runs |= module_runs(m);
}

/* ---- the first line of a part ------------------------------------------- */

static bool grouped(Part p) { return (int)p >= PART_MODULE || p == PART_DOCKER || p == PART_TASK || p == PART_ZEN || p == PART_FOLIO || p == PART_WAR || p == PART_RSS || p == PART_SONG || p == PART_PROGRAMS; }
static Spot spot_of(Part p) { return (int)p >= PART_MODULE || p == PART_MODULES ? ON_MODULE : p == PART_DOCKER ? ON_DOCKER : p == PART_TASK ? ON_TASK : p == PART_ZEN ? ON_ZEN : p == PART_FOLIO ? ON_FOLIO : p == PART_WAR ? ON_WAR : p == PART_RSS ? ON_RSS : p == PART_SONG ? ON_SONG : p == PART_PROGRAMS ? ON_NOTHING : ON_LOAD; }

static Fold fold_of(Part p) { return p == PART_DOCKER ? FOLD_DOCKER : p == PART_TASK ? FOLD_TASK : p == PART_ZEN ? FOLD_ZEN : p == PART_FOLIO ? FOLD_FOLIO : p == PART_WAR ? FOLD_WAR : p == PART_RSS ? FOLD_RSS : p == PART_SONG ? FOLD_SONG : p == PART_PROGRAMS ? FOLD_PROGRAMS : FOLD_SYSTEM; }

static bool is_closed(Part p)
{
    const Module *m = module_in(p);
    return m ? m->folded : folded[fold_of(p)];
}

/* What a click on it is told of. */
static int ref_of(Part p)
{
    const Module *m = module_in(p);
    return m ? (int)m->owner : 0;
}

static bool here(Part p, const Facts *f, int programs)
{
    Meter m;
    if ((int)p >= PART_MODULE)
        return (int)p - PART_MODULE < nmodules;
    switch (p) {
    case PART_NETWORK: return f->net.down >= 0 || npast <= 2;
    case PART_SONG: return song_get()->on;
    case PART_PROGRAMS: return programs > 0;
    case PART_DOCKER: return docker_get()->n > 0;
    case PART_TASK: return task_get()->on;
    case PART_ZEN: return zen_get()->on;
    case PART_FOLIO: return folio_get()->n > 0;
    case PART_WAR: return war_get()->on;
    case PART_RSS: return rss_get()->unread > 0;
    case PART_MODULES: return modules_count() > 0;
    default: return meter(p, f, &m);
    }
}

/* The name and the most important number, on the line x..x+w, or without a line for one that
 * needs the room. A click folds or unfolds it, unless it is not foldable. */
static void head(Part p, int x, int y, int w, bool line, bool foldable, const Facts *f, int programs)
{
    const Song *s = song_get();
    const char *icon = NULL, *name = "SYSTEM", *arrow = NULL;
    char t[48] = "";
    int hue = DK_ACCENT, role = DK_DIM, right = DK_DIM;
    bool closed = is_closed(p);
    char upper[32];
    const Module *m = module_in(p);
    if (m) {
        module_name(upper, m);
        icon = I_MODULE, name = upper;
        hue = right = module_short(t, m, closed || !line);
    } else if (p == PART_DOCKER) {
        icon = I_DOCKER, hue = DK_S3, name = docker_name;
        right = docker_count(t);
    } else if (p == PART_TASK) {
        icon = plain ? "*" : icon_or(I_TASK, "\u25cf"), name = task_name;
        hue = right = task_time(t);
    } else if (p == PART_ZEN) {
        icon = I_ZEN, name = zen_name;
        hue = right = zen_time(t);
    } else if (p == PART_FOLIO) {
        icon = I_COINS, hue = DK_GOOD, name = folio_name;
        right = folio_change(t);
    } else if (p == PART_WAR) {
        icon = I_WAR, hue = DK_BAD, name = war_name;
        right = closed || !line ? war_short(t) : war_day(t);
    } else if (p == PART_RSS) {
        icon = I_RSS, hue = DK_S6, name = rss_name;
        right = rss_count(t);
    } else if (p == PART_SONG) {
        icon = I_SONG, hue = DK_ACCENT2, name = song_name;
        if (s->waiting)
            snprintf(t, sizeof t, "no output"), right = DK_WARN;
        else if (!s->playing)
            snprintf(t, sizeof t, "paused");
        else if (s->index && s->queue > 1)
            snprintf(t, sizeof t, "%d/%d", s->index, s->queue);
    } else if (p == PART_PROGRAMS) {
        icon = I_LAYOUT, name = "PROGRAMS";
        if (closed)
            snprintf(t, sizeof t, "%d", programs);
    } else {
        icon = I_LOAD;
        if (closed && f->load.cpu >= 0) {
            snprintf(t, sizeof t, "CPU %d%%", f->load.cpu);
            right = hot(f->load.cpu, DK_DIM);
        }
    }
    if (p != PART_TASK && !icons_on())
        icon = NULL;
    if (foldable)
        arrow = plain ? closed ? "+" : "-" : closed ? "\u25b8" : "\u25be";
    spot(!foldable ? spot_of(p) : m ? ON_MODULE_FOLD : ON_FOLD, foldable && !m ? (int)fold_of(p) : ref_of(p), x, y, w, 1);
    if (line) {
        title(x, y, w, arrow, icon, hue, name, role, t, right);
        return;
    }
    int in = icon ? 2 : 0, room = w - 2 - scr_width(t) - 1;
    if (arrow) {
        scr_text(x, y, 1, scr_style(DK_DIM, DK_BG, 0), arrow);
        in++, room--; /* some air after it */
    }
    if (icon)
        scr_text(x - 1 + in, y, 1, scr_style(hue, DK_BG, 0), icon);
    scr_text(x + 1 + in, y, room - in, scr_style(role, DK_BG, VA_BOLD), name);
    if (is_ours(name))
        scr_text(x + 1 + in, y, imin(room - in, 2), scr_style(DK_ACCENT, DK_BG, VA_BOLD), "DC");
    at_right(x + 1, y, w - 2, scr_style(right, DK_BG, VA_BOLD), t);
}

/* ---- at the side ------------------------------------------------------- */

static int text_w; /* the columns of the text */

enum { OTHERS = 4 }; /* so many other players have a line */

/* When there is no room for the others, their number is after the name, before the song. */
static int player_rows(int level) { return !song_others() || level == TIGHT ? 0 : 1 + imin(song_others(), OTHERS) + (song_others() > OTHERS); }
static const char *player_of(const Song *s) { return s->player[0] ? s->player : "dcamp"; }
static int player_and_others_w(const Song *s, int most) { return imin(scr_width(player_of(s)) + 2 + (song_others() > 9 ? 2 : 1), most); }

static void player_and_others(int x, int y, int w, int bg, const Song *s)
{
    char t[16];
    snprintf(t, sizeof t, " +%d", song_others());
    Style st = scr_style(s->waiting ? DK_WARN : DK_ACCENT2, bg, VA_BOLD);
    int room = imax(w - scr_width(t), 0);
    scr_text(x, y, room, st, player_of(s));
    scr_text(x + room, y, w - room, st, t);
}

/* The one whose song is shown: its name, where it plays and how loud. */
static void player_line(int x, int y, int w, const Song *s)
{
    char v[16];
    snprintf(v, sizeof v, s->muted ? "muted" : "%d%%", s->volume);
    int room = w - scr_width(v) - 1, n = imin(scr_width(player_of(s)), room);
    scr_text(x, y, n, scr_style(DK_ACCENT2, DK_BG, VA_BOLD), player_of(s));
    if (s->output[0] && strcmp(s->output, s->player) != 0 && room - n > 4)
        scr_text(x + n + 1, y, room - n - 1, scr_style(s->waiting ? DK_WARN : DK_DIM, DK_BG, 0), s->output);
    at_right(x + room, y, w - room, scr_style(DK_DIM, DK_BG, 0), v);
}

/* The others, each on a line: whether it plays, its name, the song and how loud it is. */
static void other_players(int x, int y, int w)
{
    int n = song_others();
    for (int i = 0; i < imin(n, OTHERS); i++, y++) {
        const Song *s = song_other(i);
        char v[16];
        snprintf(v, sizeof v, s->muted ? "muted" : "%d%%", s->volume);
        int room = w - scr_width(v) - 1, used = 2 + imin(scr_width(player_of(s)), imax((room - 2) * 2 / 3, 6));
        scr_text(x, y, 1, scr_style(s->waiting ? DK_WARN : s->playing ? DK_ACCENT2 : DK_DIM, DK_BG, 0),
                 s->waiting ? "!" : s->playing ? plain ? ">" : icon_or(I_PLAY, "\u25b8") : plain ? "=" : icon_or(I_PAUSE, "\u2016"));
        scr_text(x + 2, y, used - 2, scr_style(DK_TEXT, DK_BG, 0), player_of(s));
        if (room - used > 3)
            scr_text(x + used + 1, y, room - used - 1, scr_style(DK_DIM, DK_BG, 0), s->waiting ? "no output" : s->title);
        at_right(x + room, y, w - room, scr_style(DK_DIM, DK_BG, 0), v);
        spot(ON_PLAYER_TOGGLE, i, x - 1, y, 3, 1);
        spot(ON_PLAYER, i, x + 2, y, w - 2, 1);
    }
    if (n > OTHERS) {
        char t[24];
        snprintf(t, sizeof t, "+%d more", n - OTHERS);
        scr_text(x + 2, y, w - 2, scr_style(DK_DIM, DK_BG, 0), t);
    }
}

/* Below the line that it begins with, if there is one. */
static int rows_of(Part p, int level, int programs)
{
    const Song *s = song_get();
    bool first = level == TIGHT; /* its name needs a line */
    if ((int)p >= PART_MODULE)
        return first ? 1 : module_rows(module_in(p), level);
    switch (p) {
    case PART_SONG: return player_rows(level) + 2 + (s->duration > 0) + (level <= ROOMY) * ((s->artist[0] != 0) + (level_room && song_levels(&(int){0})));
    case PART_PROGRAMS: return programs + first;
    case PART_DOCKER: return first ? 1 : imax(imin(docker_get()->bad, WORST + 1) + (level <= ROOMY) * busy_rows, 1);
    case PART_TASK: return level <= ROOMY && task_get()->title[0] && !task_on_a_line(text_w) ? 2 : 1;
    case PART_ZEN: return level <= ROOMY && !zen_get()->over ? 2 : 1;
    case PART_FOLIO: return level <= ROOMY ? imin(folio_get()->n, coins) + (folio_get()->n > coins) : 1;
    case PART_WAR: return level <= ROOMY ? war_rows() : 1;
    case PART_RSS: return level <= ROOMY ? rss_rows() : 1;
    default: return 1;
    }
}

/* Does the part begin with a line? last: the one above it, or -1. */
static bool lined(int last, Part p, int level) { return level != TIGHT && (last < 0 || grouped((Part)last) || grouped(p)); }

/* The part and what is above it. rows: below its first line. */
typedef struct { bool gap, line, closed; int rows; } Room;

/* last: the part above it, or -1, and full: that has something below its first line. False if
 * the part is not seen. */
static bool room_of(Part p, const Facts *f, int level, int programs, int last, bool full, Room *r)
{
    if (!here(p, f, programs))
        return false;
    r->closed = is_closed(p);
    if (r->closed && last >= 0 && !grouped(p) && !grouped((Part)last))
        return false; /* the first of the system tells for all */
    r->line = lined(last, p, level);
    r->gap = level == SPACED && r->line && last >= 0 && full;
    r->rows = !r->closed ? rows_of(p, level, programs) : level == TIGHT; /* its first line, if that is not on a line */
    return true;
}

static int rows_all(const Facts *f, int level, int programs)
{
    int n = 0, last = -1;
    bool full = false;
    Room r;
    for (int i = 0; i < nside; i++) {
        if (!room_of(at_side[i], f, level, programs, last, full, &r))
            continue;
        n += r.gap + r.line + r.rows;
        full = r.rows > 0;
        last = (int)at_side[i];
    }
    return n;
}

static void side_song(int x, int y, int w, int level)
{
    const Song *s = song_get();
    int n, in = level != TIGHT ? 0 : scr_text(x, y, 2, scr_style(DK_ACCENT2, DK_BG, 0), plain ? "" : icon_or(I_SONG " ", "\u266a "));
    bool artist = level <= ROOMY && s->artist[0], others = player_rows(level) > 0;
    if (others) {
        player_line(x, y, w, s);
    } else if (song_others()) {
        int nw = player_and_others_w(s, w / 2);
        spot(ON_PLAYER, -1, x, y, in + nw, 1);
        player_and_others(x + in, y, nw, DK_BG, s);
        in += nw + 1;
    }
    spot(ON_SONG, 0, x, y, w, 1 + artist + others);
    y += others;
    slide(x + in, y++, w - in, scr_style(s->playing ? DK_BRIGHT : DK_TEXT, DK_BG, VA_BOLD), s->title);
    if (artist)
        slide(x, y++, w, scr_style(DK_DIM, DK_BG, 0), s->artist);
    y += song_bar(x, y, w);
    controls(x, y, w);
    if (level <= ROOMY && level_room && song_levels(&n))
        draw_levels(x, ++y, w);
    if (others)
        other_players(x, y + 1, w);
}

/* A graph and the rates after it, or the rates alone if there is no room. */
static void net_line(int x, int y, int w, const Net *n)
{
    char t[48];
    net_text(t, n, true);
    int room = w - imax(scr_width(t), 10) - 1; /* it does not move with each number */
    at_right(x, y, w, scr_style(DK_TEXT, DK_BG, 0), t);
    if (room >= 3)
        graph(x, y, room, 1, true, most_net(room), DK_S5);
}

/* A name, a picture and a number on a line. */
static void side_meter(Part p, int x, int y, int w, const Facts *f)
{
    int in = icons_on() ? 7 : 5, bw = w - in - 5;
    if (p == PART_NETWORK) {
        label(x, y, w, I_NETWORK, DK_S5, "NET");
        net_line(x + in, y, w - in, &f->net);
        return;
    }
    Meter m;
    if (!meter(p, f, &m))
        return;
    label(x, y, w, m.icon, m.hue, m.name);
    at_right(x + 5, y, w - 5, scr_style(m.role, DK_BG, VA_BOLD), m.text);
    if (p == PART_CPU)
        graph(x + in, y, bw, 1, false, 1, m.hue);
    else
        bar(x + in, y, bw, m.value / 100.0, m.hue);
}

void panel_side(int x, int y, int w, int h, const Facts *f, const Programs *p, Borders how, bool joined)
{
    int level = SPACED, last = -1, top = y;
    bool full = false;
    Room room;
    start();
    plain = scr_ascii_only();
    look = how;
    scr_fill(x, y, w, h, scr_style(DK_TEXT, DK_BG, 0));
    if (look == AS_FRAMES) {
        scr_frame(x - 1, y, w + 1, h, scr_style(DK_LINE, DK_BG, 0));
        w--;
        h--;
    }
    int end = y + h, cw = w - 2; /* the text has a column of air at both sides */
    text_w = cw;
    /* The other parts do not get smaller for the visualizer, nor for the busiest containers. */
    int busy = panel_has(PART_DOCKER) && !folded[FOLD_DOCKER] ? docker_busiest((const Container *[BUSIEST]){0}, busiest) : 0;
    int levels = visualizer && song_get()->on && panel_has(PART_SONG) && !folded[FOLD_SONG] ? cw : 0;
    level_room = busy_rows = 0;
    int lines = p->programs + p->names;
    /* The parts of dcos go before those of others. */
    nmodules = imin(modules_count(), MODULES_SEEN);
    while (nmodules > 3 && rows_all(f, CLOSE, imin(p->programs, 4)) > h) /* rather fewer than names alone */
        nmodules--;
    while (nmodules && rows_all(f, TIGHT, imin(p->programs, 4)) > h)
        nmodules--;
    if (rows_all(f, ROOMY, lines) > h) /* the other parts do not get smaller for the names either */
        lines = p->programs;
    level_room = levels;
    busy_rows = busy;
    if (rows_all(f, SPACED, lines) > h) {
        level_room = busy_rows = 0;
        level = ROOMY;
        while (level < TIGHT && rows_all(f, level, lines) > h)
            level++;
        if (level == ROOMY && rows_all(f, level, lines) < h)
            level_room = levels;
        if (level == ROOMY)
            busy_rows = iclamp(h - rows_all(f, level, lines), 0, busy);
    }
    if (level == TIGHT)
        y += look == AS_FRAMES;
    int all = rows_all(f, level, lines), room_h = end - y, used = 0;
    bool after = false; /* the programs have been */
    for (int i = 0; i < nside; i++) {
        Part part = at_side[i];
        if (!room_of(part, f, level, lines, last, full, &room)) {
            after |= part == PART_PROGRAMS;
            continue;
        }
        bool first = level == TIGHT;
        int r = room.rows, above = room.gap + room.line;
        if (part == PART_PROGRAMS)
            r = imin(r, imax(r - imax(all - room_h, 0), 1 + first)); /* the others have their room */
        if (part == PART_PROGRAMS)
            r = imin(r, end - y - above);
        if ((after && grouped(part)) || (part == PART_PROGRAMS && i == nside - 1)) {
            y = imax(y, end - (all - used)); /* this and the rest are at the bottom */
            after = false;
        }
        after |= part == PART_PROGRAMS;
        used += above + room.rows;
        if (y + above + r > end || r < 0 || (r < 1 && part == PART_PROGRAMS && !room.closed))
            continue; /* a smaller one may have room */
        last = (int)part;
        full = r > 0;
        y += room.gap;
        if (room.line) {
            if (look != AS_FRAMES || y > top)
                rule(x, y, w);
            if (look == AS_LINES && y == top)
                scr_text(x ? x - 1 : w, y, 1, scr_style(DK_LINE, DK_BG, 0), plain ? "+" : joined ? "\u252c" : x ? "\u256d" : "\u256e");
            head(part, x, y++, w, true, true, f, p->programs);
        }
        if (room.closed) {
            if (first)
                head(part, x, y, w, false, true, f, p->programs);
        } else if (part == PART_SONG) {
            side_song(x + 1, y, cw, level);
        } else if (part == PART_DOCKER || part == PART_TASK || part == PART_ZEN || part == PART_FOLIO || part == PART_WAR || part == PART_RSS || module_in(part)) {
            if (first)
                head(part, x, y, w, false, false, f, p->programs);
            else if (module_in(part))
                side_module(x + 1, y, cw, level, module_in(part));
            else if (part == PART_DOCKER)
                side_docker(x + 1, y, cw);
            else if (part == PART_FOLIO)
                coin_lines(x + 1, y, cw, r);
            else if (part == PART_ZEN)
                zen_text(x + 1, y, cw, r);
            else if (part == PART_WAR)
                war_lines(x + 1, y, cw, r);
            else if (part == PART_RSS)
                rss_lines(x + 1, y, cw, r);
            else
                task_text(x + 1, y, cw, r);
        } else if (part == PART_PROGRAMS) {
            if (first)
                head(part, x, y, w, false, true, f, p->programs);
            for (int k = 0; k < r - first; k++) {
                int ref = p->line(k, lines > p->programs, x, y + first + k, w);
                spot(ON_PROGRAM, ref, x, y + first + k, w, 1);
            }
        } else {
            side_meter(part, x + 1, y, cw, f);
        }
        spot(spot_of(part), ref_of(part), x, y, w, r); /* after those on its lines: the first one counts */
        y += r;
    }
}

/* ---- low --------------------------------------------------------------- */

/* In the place of another one, if it is not there. Says whether it is now in that place. */
static bool make_room(Part *show, int n, int at, Part p)
{
    for (int i = 0; i < n; i++)
        if (show[i] == p)
            return i == at;
    if (n)
        show[at] = p;
    return true;
}

/* A part between two columns: its name on the line y, and the rest below that. */
static void low_part(Part p, int x, int y, int w, const Facts *f)
{
    int in = x + 1, cw = w - 2;
    Meter m;
    char t[48];
    if (p == PART_MODULES) { /* the first one */
        const Module *of = module_get(0);
        char name[32];
        module_name(name, of);
        int role = module_short(t, of, of->value[0] != 0);
        title(x, y, w, NULL, icons_on() ? I_MODULE : NULL, role, name, DK_DIM, t, role);
        shortened(in, y + 1, cw, DK_TEXT, of->title);
        spot(ON_MODULE, (int)of->owner, x, y, w, 2);
        return;
    }
    if (p == PART_DOCKER) {
        const Containers *c = docker_get();
        int role = docker_count(t);
        bool fits = scr_width(docker_name) + scr_width(t) + 3 <= w - 2 * title_in();
        title(x, y, w, NULL, icons_on() ? I_DOCKER : NULL, DK_S3, fits ? docker_name : "DOCKER", DK_DIM, t, role);
        if (c->bad)
            trouble(in, y + 1, cw, c->of);
        else
            scr_text(in, y + 1, cw, scr_style(DK_DIM, DK_BG, 0), docker_well());
    } else if (p == PART_TASK) {
        int hue = task_time(t), n = scr_width(t);
        int room = w - 2 * title_in(), role = DK_S1 + task_get()->color - 1;
        const char *icon = plain ? "*" : icon_or(I_TASK, "\u25cf"), *key = task_get()->key;
        if (task_on_a_line(cw) && scr_width(task_name) + n + 3 <= room) {
            title(x, y, w, NULL, icon, hue, task_name, DK_DIM, t, hue);
            task_text(in, y + 1, cw, 1);
        } else if (scr_width(key) + n + 3 <= room) {
            title(x, y, w, NULL, icon, hue, key, role, t, hue);
            task_title(in, y + 1, cw);
        } else { /* the key is not cut for the time */
            title(x, y, w, NULL, NULL, 0, key, role, "", 0);
            at_right(in, y + 1, cw, scr_style(hue, DK_BG, VA_BOLD), t);
            task_title(in, y + 1, cw - n - 1);
        }
    } else if (p == PART_ZEN) {
        int role = zen_time(t);
        bool fits = scr_width(zen_name) + scr_width(t) + (icons_on() ? 5 : 3) <= w - 2 * title_in();
        title(x, y, w, NULL, icons_on() ? I_ZEN : NULL, role, fits ? zen_name : "ZEN", DK_DIM, t, role);
        zen_text(in, y + 1, cw, 1);
    } else if (p == PART_FOLIO) {
        int role = folio_change(t);
        title(x, y, w, NULL, icons_on() ? I_COINS : NULL, DK_GOOD, folio_name, DK_DIM, t, role);
        coin_lines(in, y + 1, cw, 1);
    } else if (p == PART_WAR) {
        int role = war_day(t);
        title(x, y, w, NULL, icons_on() ? I_WAR : NULL, DK_BAD, war_name, DK_DIM, t, role);
        war_lines(in, y + 1, cw, 1);
    } else if (p == PART_RSS) {
        int role = rss_count(t);
        title(x, y, w, NULL, icons_on() ? I_RSS : NULL, DK_S6, rss_name, DK_DIM, t, role);
        rss_lines(in, y + 1, cw, 1);
    } else if (p == PART_NETWORK) {
        net_text(t, &f->net, false);
        bool fits = scr_width(t) + (look == AS_BARS ? 4 : 6) <= w - 2 * title_in();
        title(x, y, w, NULL, icons_on() ? I_NETWORK : NULL, DK_S5, "NET", DK_DIM, fits ? t : "", DK_TEXT);
        if (fits)
            graph(in, y + 1, cw, 1, true, most_net(cw), DK_S5);
        else
            net_line(in, y + 1, cw, &f->net);
    } else if (meter(p, f, &m)) {
        title(x, y, w, NULL, icons_on() ? m.icon : NULL, m.hue, m.name, DK_DIM, m.text, m.role);
        if (p == PART_CPU)
            graph(in, y + 1, cw, 1, false, 1, m.hue);
        else
            bar(in, y + 1, cw, m.value / 100.0, m.hue);
    }
    spot(spot_of(p), 0, x, y, w, 2);
}

static void low_song(int x, int y, int w)
{
    const Song *s = song_get();
    int bg = title_back(), at = x + title_in(), tw = w - 2 * title_in(), used = scr_width(s->title), in = plain ? 0 : 2;
    /* Of several players the name of this one, and a click on it goes to the next. */
    int name = song_others() ? player_and_others_w(s, tw / 3) + 1 : 0;
    in += name;
    int artist = s->artist[0] && tw - in - used > 5 ? scr_width(s->artist) + 2 : 0;
    if (name)
        spot(ON_PLAYER, -1, x, y, title_in() + in, 1);
    spot(ON_SONG, 0, x, y, w, 1);
    scr_fill(at - 1, y, imin(in + used + artist, tw) + 2, 1, scr_style(DK_TEXT, bg, 0));
    if (!plain)
        scr_text(at, y, 2, scr_style(DK_ACCENT2, bg, 0), icon_or(I_SONG " ", "\u266a "));
    if (name)
        player_and_others(at + in - name, y, name - 1, bg, s);
    slide(at + in, y, tw - in, scr_style(s->playing ? DK_BRIGHT : DK_TEXT, bg, VA_BOLD), s->title);
    if (artist)
        scr_text(at + in + used + 2, y, tw - in - used - 2, scr_style(DK_DIM, bg, 0), s->artist);
    x++;
    w -= 2;
    y++;
    char t[40];
    times(t, w);
    int k = scr_width(t);
    buttons(x, y, 4);
    at_right(x, y, w, scr_style(DK_DIM, DK_BG, 0), t);
    /* Between the buttons and the time: the visualizer and the time line, if there is one. */
    int left = x + BUTTONS + 2, mid = w - BUTTONS - k - 4, levels;
    int vw = !visualizer ? 0 : !s->duration ? mid : mid >= 18 ? (mid - 2) / 2 : 0;
    level_room = vw >= 8 ? vw : 0;
    if (level_room && song_levels(&levels)) {
        draw_levels(left, y, vw);
        left += vw + 2;
        mid -= vw + 2;
    }
    song_bar(left, y, mid);
}

void panel_low(int y, int w, const Facts *f, Borders how, bool closed)
{
    bool song = song_get()->on && panel_has(PART_SONG);
    int n = 0;
    Part show[PARTS];
    start();
    plain = scr_ascii_only();
    look = how;
    /* The columns between the parts. The first and the last one are seen only in a frame. */
    int from = look == AS_FRAMES ? 0 : -1, to = look == AS_FRAMES ? w - 1 : w;
    int room = song ? to - iclamp(w * 38 / 100 + (look == AS_FRAMES), 30, 64) : to;
    Style line = scr_style(DK_LINE, DK_BG, 0);
    scr_fill(0, y, w, low_rows(look) + closed, scr_style(DK_TEXT, DK_BG, 0));
    if (closed)
        scr_hline(0, y + 2, w, line);
    if (look == AS_FRAMES)
        scr_frame(0, y, w, 3, line);
    else if (look == AS_LINES)
        scr_hline(0, y, w, line);
    for (int i = 0; i < nparts && (room - from) / (n + 1) >= 16; i++) /* the first ones are the most useful */
        if (!(parts[i] == PART_SONG || parts[i] == PART_PROGRAMS) && here(parts[i], f, 0))
            show[n++] = parts[i];
    /* But clocks that run and trouble are more useful than the last of them. */
    int last = n - 1;
    if (task_get()->on && panel_has(PART_TASK))
        last -= make_room(show, n, last, PART_TASK);
    if (zen_get()->on && panel_has(PART_ZEN) && (last >= 0 || !n))
        last -= make_room(show, n, last, PART_ZEN);
    if (docker_get()->bad && panel_has(PART_DOCKER))
        last -= make_room(show, n, imax(last, 0), PART_DOCKER);
    if (modules_count() && panel_has(PART_MODULES) && (last >= 0 || !n))
        make_room(show, n, last, PART_MODULES);
    if (!n)
        room = from;
    for (int i = 0; i < n + song; i++) {
        int a = i == n ? room : from + (room - from) * i / n, b = i == n ? to : from + (room - from) * (i + 1) / n;
        if (look == AS_BARS) {
            rule(a + 1, y, b - a - 1);
        } else if (i) {
            scr_vline(a, y + 1, 1, line);
            scr_meet(a, y, MEET_DOWN);
            scr_meet(a, y + 2, MEET_UP); /* in a frame */
        }
        if (i == n)
            low_song(a + 1, y, b - a - 1);
        else
            low_part(show[i], a + 1, y, b - a - 1, f);
    }
}
