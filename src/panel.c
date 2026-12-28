#include "panel.h"

#include <stdio.h>
#include <string.h>

#include "docker.h"
#include "icons.h"
#include "screen.h"
#include "song.h"
#include "sound.h"
#include "task.h"
#include "term.h"

/* ---- what is shown ----------------------------------------------------- */

static const char *const part_name[PARTS] = {"cpu", "memory", "disk", "network", "battery", "docker", "task", "song", "programs"};
static Part parts[PARTS] = {PART_CPU, PART_MEMORY, PART_DISK, PART_NETWORK, PART_BATTERY, PART_DOCKER, PART_TASK, PART_SONG, PART_PROGRAMS};
static int nparts = PARTS;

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
    for (int p = 0; !n && p < PARTS; p++)
        parts[p] = (Part)p;
    if (n)
        memcpy(parts, to, (size_t)n * sizeof *to);
    nparts = n ? n : PARTS;
    return true;
}

bool panel_has(Part p)
{
    for (int i = 0; i < nparts; i++)
        if (parts[i] == p)
            return true;
    return false;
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

static struct { Spot what; int ref, x, y, w, h; } spots[64];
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
}

void panel_forget(void) { start(); }

Spot panel_at(int x, int y, int *ref)
{
    for (int i = 0; i < nspots; i++)
        if (x >= spots[i].x && x < spots[i].x + spots[i].w && y >= spots[i].y && y < spots[i].y + spots[i].h) {
            *ref = spots[i].what == ON_TIME ? (int)((int64_t)song_get()->duration * (x - spots[i].x) / imax(spots[i].w - 1, 1))
                                            : spots[i].ref;
            return spots[i].what;
        }
    return ON_NOTHING;
}

/* ---- pictures ---------------------------------------------------------- */

static bool plain; /* ASCII alone */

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

/* "down 1.2M  up 80K" with arrows, at the right end. Returns the columns. */
static int net_text(int x, int y, int w, const Net *n)
{
    char down[16], up[16], t[48];
    rate(down, n->down);
    rate(up, n->up);
    snprintf(t, sizeof t, plain ? "in %s out %s" : "\u2193 %s  \u2191 %s", down, up);
    at_right(x, y, w, scr_style(DK_TEXT, DK_BG, 0), t);
    return scr_width(t);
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
static void docker_title(int x, int y, int w)
{
    const Containers *c = docker_get();
    char t[32];
    int n = label(x, y, w, I_DOCKER, DK_S3, "DOCKER");
    snprintf(t, sizeof t, "%d/%d", c->running, c->n);
    at_right(x + n, y, w - n, scr_style(c->bad ? trouble_role(c->of) : DK_TEXT, DK_BG, VA_BOLD), t);
}

static void side_docker(int x, int y, int w, int rows)
{
    const Containers *c = docker_get();
    const Container *busy[BUSIEST];
    char t[32];
    int all = y;
    docker_title(x, y++, w);
    for (int i = 0; rows > 1 && i < imin(c->bad, WORST); i++)
        trouble(x, y++, w, &c->of[i]);
    if (rows > 1 && c->bad > WORST) {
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
    spot(ON_DOCKER, 0, x, all, w, rows); /* after those on its lines: the first one counts */
}

/* ---- the task ---------------------------------------------------------- */

/* Its key and how long the clock has run, and on another line its title. */
static void draw_task(int x, int y, int w, int rows)
{
    const Task *k = task_get();
    int hue = k->unsure ? DK_WARN : DK_GOOD;
    char t[32];
    snprintf(t, sizeof t, "%d:%02d%s", k->minutes / 60, k->minutes % 60, k->unsure ? "?" : "");
    int in = 2, room = w - scr_width(t) - 1;
    scr_text(x, y, 1, scr_style(hue, DK_BG, VA_BOLD), plain ? "*" : icon_or(I_TASK, "\u25cf"));
    scr_text(x + in, y, room - in, scr_style(DK_S1 + k->color - 1, DK_BG, VA_BOLD), k->key);
    at_right(x, y, w, scr_style(hue, DK_BG, VA_BOLD), t);
    if (rows > 1) {
        bool cut = scr_width(k->title) > w;
        int n = scr_text(x, y + 1, cut ? w - 1 : w, scr_style(DK_TEXT, DK_BG, 0), k->title);
        if (cut)
            scr_text(x + n, y + 1, 1, scr_style(DK_DIM, DK_BG, 0), plain ? "~" : "\u2026");
    }
    spot(ON_TASK, 0, x, y, w, rows);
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

/* ---- at the side ------------------------------------------------------- */

/* From the roomy one to the one that needs the fewest lines. */
enum { ROOMY, CLOSE, TIGHT };

static int rows_of(Part p, const Facts *f, int level, int programs)
{
    const Song *s = song_get();
    Meter m;
    switch (p) {
    case PART_NETWORK: return f->net.down < 0 && npast > 2 ? 0 : level == ROOMY ? 2 : 1;
    case PART_SONG: return !s->on ? 0 : (s->duration > 0) + (level == ROOMY ? 3 + (s->artist[0] != 0) + (level_room && song_levels(&(int){0})) : 2);
    case PART_PROGRAMS: return programs ? programs + 1 : 0;
    case PART_DOCKER: return !docker_get()->n ? 0 : level == TIGHT ? 1 : 1 + imin(docker_get()->bad, WORST + 1) + (level == ROOMY) * busy_rows;
    case PART_TASK: return !task_get()->on ? 0 : level == TIGHT || !task_get()->title[0] ? 1 : 2;
    default: return !meter(p, f, &m) ? 0 : level == TIGHT ? 1 : 2;
    }
}

static bool grouped(Part p) { return p == PART_DOCKER || p == PART_TASK || p == PART_SONG || p == PART_PROGRAMS; }

/* Is there a line between two parts? */
static bool apart(Part a, Part b, int level) { return level != TIGHT && (grouped(a) || grouped(b)); }

static int rows_all(const Facts *f, int level, int programs)
{
    int n = 0, last = -1;
    for (int i = 0; i < nparts; i++) {
        int r = rows_of(parts[i], f, level, programs);
        if (!r)
            continue;
        n += r + (last >= 0 && apart((Part)last, parts[i], level));
        last = (int)parts[i];
    }
    return n;
}

static void side_song(int x, int y, int w, int level)
{
    const Song *s = song_get();
    int n;
    if (level == ROOMY) {
        char place[32] = "";
        label(x, y, w, I_SONG, DK_ACCENT2, s->playing ? "PLAYING" : "PAUSED");
        if (s->index && s->queue > 1)
            snprintf(place, sizeof place, "%d/%d", s->index, s->queue);
        at_right(x + 11, y, w - 11, scr_style(DK_DIM, DK_BG, 0), place);
        spot(ON_SONG, 0, x, y, w, 2 + (s->artist[0] != 0));
        y++;
    } else {
        spot(ON_SONG, 0, x, y, w, 1);
    }
    int in = level == ROOMY ? 0 : scr_text(x, y, 2, scr_style(DK_ACCENT2, DK_BG, 0), plain ? "" : icon_or(I_SONG " ", "\u266a "));
    slide(x + in, y++, w - in, scr_style(s->playing ? DK_BRIGHT : DK_TEXT, DK_BG, VA_BOLD), s->title);
    if (level == ROOMY && s->artist[0])
        slide(x, y++, w, scr_style(DK_DIM, DK_BG, 0), s->artist);
    y += song_bar(x, y, w);
    controls(x, y, w);
    if (level == ROOMY && level_room && song_levels(&n))
        draw_levels(x, y + 1, w);
}

/* It goes from the border to the edge of the window, and so is not taken for a bar. */
static void separator(int x, int y, int w)
{
    Style s = scr_style(DK_LINE, DK_BG, 0);
    scr_text(x - 1, y, 1, s, plain ? "+" : "\u251c");
    for (int i = 0; i < w; i++)
        scr_text(x + i, y, 1, s, plain ? "-" : "\u2500");
}

void panel_side(int x, int y, int w, int h, const Facts *f, const Programs *p)
{
    int level = ROOMY, last = -1, end = y + h;
    start();
    plain = scr_ascii_only();
    scr_fill(x, y, w, h, scr_style(DK_TEXT, DK_BG, 0));
    x++;
    w -= 2;
    while (level < TIGHT && rows_all(f, level, p->programs) > h)
        level++;
    /* The other parts do not get smaller for the visualizer, nor for the busiest containers. */
    if (visualizer && song_get()->on && panel_has(PART_SONG) && level == ROOMY && rows_all(f, level, p->programs) < h)
        level_room = w;
    if (panel_has(PART_DOCKER) && level == ROOMY)
        busy_rows = iclamp(h - rows_all(f, level, p->programs), 0, docker_busiest((const Container *[BUSIEST]){0}, busiest));
    y += level == ROOMY && rows_all(f, level, p->programs) < h;
    for (int i = 0; i < nparts; i++) {
        Part part = parts[i];
        int r = rows_of(part, f, level, p->programs);
        if (!r)
            continue;
        bool line = last >= 0 && apart((Part)last, part, level);
        y += line;
        if (part == PART_PROGRAMS)
            r = imin(r, end - y);
        if (y + r > end || r <= 0)
            continue; /* a smaller one may have room */
        last = (int)part;
        if (line)
            separator(x - 1, y - 1, w + 2);
        if (part == PART_PROGRAMS && i == nparts - 1)
            y = end - r; /* the last ones are at the bottom */
        Meter m;
        if (part == PART_SONG) {
            side_song(x, y, w, level);
        } else if (part == PART_DOCKER) {
            side_docker(x, y, w, r);
        } else if (part == PART_TASK) {
            draw_task(x, y, w, r);
        } else if (part == PART_PROGRAMS) {
            label(x, y, w, I_LAYOUT, DK_ACCENT, "PROGRAMS");
            for (int k = 0; k < r - 1; k++) {
                p->program(k, x - 1, y + 1 + k, w + 2);
                spot(ON_PROGRAM, k, x - 1, y + 1 + k, w + 2, 1);
            }
        } else if (part == PART_NETWORK) {
            label(x, y, w, I_NETWORK, DK_S5, "NET");
            net_text(x + 5, y, w - 5, &f->net);
            if (r > 1)
                graph(x, y + 1, w, 1, true, most_net(w), DK_S5);
        } else if (meter(part, f, &m)) {
            int n = label(x, y, w, m.icon, m.hue, m.name);
            at_right(x + n, y, w - n, scr_style(m.role, DK_BG, VA_BOLD), m.text);
            int in = icons_on() ? 7 : 5, bw = w - in - 5; /* on the same line */
            if (part == PART_CPU)
                graph(r > 1 ? x : x + in, y + r - 1, r > 1 ? w : bw, 1, false, 1, m.hue);
            else
                bar(r > 1 ? x : x + in, y + r - 1, r > 1 ? w : bw, m.value / 100.0, m.hue);
        }
        if (!grouped(part))
            spot(ON_LOAD, 0, x, y, w, r);
        y += r;
    }
}

/* ---- on two lines ------------------------------------------------------ */

static bool low_has(Part p, const Facts *f)
{
    Meter m;
    return p == PART_NETWORK ? f->net.down >= 0 || npast <= 2 : p == PART_DOCKER ? docker_get()->n > 0
           : p == PART_TASK ? task_get()->on : meter(p, f, &m);
}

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

void panel_low(int y, int w, const Facts *f)
{
    const Song *s = song_get();
    bool song = s->on && panel_has(PART_SONG);
    int room = song ? w - iclamp(w * 38 / 100, 30, 64) : w, n = 0;
    Part show[PARTS];
    Meter m;
    start();
    plain = scr_ascii_only();
    scr_fill(0, y, w, LOW_ROWS, scr_style(DK_TEXT, DK_BG, 0));
    for (int i = 0; i < w; i++)
        scr_text(i, y, 1, scr_style(DK_LINE, DK_BG, 0), plain ? "-" : "\u2500");
    y++;
    for (int i = 0; i < nparts && room / (n + 1) >= 16; i++) /* the first ones are the most useful */
        if (low_has(parts[i], f))
            show[n++] = parts[i];
    /* But a clock that runs and trouble are more useful than the last of them. */
    int last = n - 1;
    if (task_get()->on && panel_has(PART_TASK))
        last -= make_room(show, n, last, PART_TASK);
    if (docker_get()->bad && panel_has(PART_DOCKER))
        make_room(show, n, imax(last, 0), PART_DOCKER);
    for (int i = 0; i < n; i++) {
        int x = room * i / n + 1, cw = room * (i + 1) / n - x - 1;
        if (i)
            scr_vline(x - 1, y, 2, scr_style(DK_LINE, DK_BG, 0));
        if (i)
            x++, cw--;
        if (show[i] == PART_DOCKER) {
            const Containers *c = docker_get();
            docker_title(x, y, cw);
            spot(ON_DOCKER, 0, x, y, cw, 1);
            if (c->bad)
                trouble(x, y + 1, cw, c->of);
            else
                scr_text(x, y + 1, cw, scr_style(DK_DIM, DK_BG, 0), c->running == c->n ? "all are running" : "all is well");
            spot(ON_DOCKER, 0, x, y + 1, cw, 1);
            continue;
        }
        if (show[i] == PART_TASK) {
            draw_task(x, y, cw, 2);
            continue;
        }
        spot(ON_LOAD, 0, x, y, cw, 2);
        if (show[i] == PART_NETWORK) {
            if (net_text(x, y, cw, &f->net) + 4 + 2 * icons_on() <= cw)
                label(x, y, cw, I_NETWORK, DK_S5, "NET");
            graph(x, y + 1, cw, 1, true, most_net(cw), DK_S5);
            continue;
        }
        meter(show[i], f, &m);
        label(x, y, cw, m.icon, m.hue, m.name);
        at_right(x + 5, y, cw - 5, scr_style(m.role, DK_BG, VA_BOLD), m.text);
        if (show[i] == PART_CPU)
            graph(x, y + 1, cw, 1, false, 1, m.hue);
        else
            bar(x, y + 1, cw, m.value / 100.0, m.hue);
    }
    if (!song)
        return;
    int x = n ? room + 1 : 1, sw = w - x - 1, at = x;
    if (n)
        scr_vline(room - 1, y, 2, scr_style(DK_LINE, DK_BG, 0));
    if (!plain)
        at += scr_text(x, y, 2, scr_style(DK_ACCENT2, DK_BG, 0), icon_or(I_SONG " ", "\u266a "));
    int tw = x + sw - at;
    spot(ON_SONG, 0, at, y, tw, 1);
    int used = scr_width(s->title);
    slide(at, y, tw, scr_style(s->playing ? DK_BRIGHT : DK_TEXT, DK_BG, VA_BOLD), s->title);
    if (s->artist[0] && tw - used > 5)
        scr_text(at + used + 2, y, tw - used - 2, scr_style(DK_DIM, DK_BG, 0), s->artist);
    char t[40];
    times(t, sw);
    int k = scr_width(t);
    buttons(x, y + 1, 4);
    at_right(x, y + 1, sw, scr_style(DK_DIM, DK_BG, 0), t);
    /* Between the buttons and the time: the visualizer and the time line, if there is one. */
    int left = x + BUTTONS + 2, mid = sw - BUTTONS - k - 4, levels;
    int vw = !visualizer ? 0 : !s->duration ? mid : mid >= 18 ? (mid - 2) / 2 : 0;
    level_room = vw >= 8 ? vw : 0;
    if (level_room && song_levels(&levels)) {
        draw_levels(left, y + 1, vw);
        left += vw + 2;
        mid -= vw + 2;
    }
    song_bar(left, y + 1, mid);
}
