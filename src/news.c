#include "news.h"

#include <errno.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "child.h"
#include "term.h"

enum { PATIENCE = 20000 }; /* milliseconds */

static War war;
static Rss rss;

const War *war_get(void) { return &war; }
const Rss *rss_get(void) { return &rss; }

/* A question to a program. Only the beginning of a long answer is kept, but its lines are counted. */
typedef struct {
    bool asked;
    int fd, lines;
    pid_t pid;
    uint64_t since;
    size_t len;
    char text[16384];
    void (*done)(const char *text, int lines);
    void (*tell)(void);
} Question;

static void hang_up(Question *q)
{
    term_unwatch(q->fd);
    close(q->fd);
    q->asked = false;
    child_left(q->pid);
}

static void readable(void *ctx)
{
    Question *q = ctx;
    char part[8192];
    ssize_t n = read(q->fd, part, sizeof part);
    if (n < 0 && (errno == EAGAIN || errno == EINTR))
        return;
    if (n > 0) {
        size_t room = sizeof q->text - 1 - q->len, take = (size_t)n < room ? (size_t)n : room;
        memcpy(q->text + q->len, part, take);
        q->len += take;
        for (ssize_t i = 0; i < n; i++)
            q->lines += part[i] == '\n';
        return;
    }
    hang_up(q);
    q->text[q->len] = 0;
    q->done(q->text, q->lines);
    q->tell();
}

static void ask(Question *q, const char *const argv[])
{
    if (q->asked) {
        if (now_ms() - q->since < PATIENCE)
            return;
        kill(q->pid, SIGTERM); /* it has not been waited for, so the number is still its own */
        hang_up(q);
    }
    q->len = 0;
    q->lines = 0;
    q->since = now_ms();
    q->fd = child_start("/", argv, 1, &q->pid);
    q->asked = q->fd >= 0;
    if (q->asked && !term_watch(q->fd, readable, q)) {
        close(q->fd);
        q->asked = false;
        child_left(q->pid);
    }
}

/* Is there a file of the program? Without it there is nothing to ask. */
static bool there(const char *var, const char *sub, const char *file)
{
    char path[PATH_SIZE];
    const char *x = getenv(var), *home = getenv("HOME");
    return (x && *x == '/' ? fmt(path, sizeof path, "%s/%s", x, file) : home && *home && fmt(path, sizeof path, "%s/%s/%s", home, sub, file)) &&
           access(path, R_OK) == 0;
}

/* ---- dcwar --------------------------------------------------------------- */

/* The number after a key that is somewhere after another one, or less if there is none. */
static double number(const char *text, const char *after, const char *key, double less)
{
    char *end;
    const char *s = strstr(text, after);
    s = s ? strstr(s, key) : NULL;
    if (!s)
        return less;
    s += strlen(key);
    double v = strtod(s, &end); /* null is not a number */
    return end != s && isfinite(v) && v >= 0 && v < 1e9 ? v : less;
}

static void war_done(const char *text, int lines)
{
    (void)lines;
    War to = {.on = true};
    const char *s = strstr(text, "\"date\": \"");
    if (!s || !strstr(text, "\"losses\"")) /* it could not tell, or was stopped */
        return;
    snprintf(to.date, sizeof to.date, "%.10s", s + 9);
    to.day = (int)number(text, "\"personnel\"", "\"day\":", -1);
    to.average = (int)(number(text, "\"personnel\"", "\"average_30_days\":", -1.5) + 0.5);
    to.km2 = number(text, "\"front\"", "\"occupied_km2\":", 0);
    to.part = number(text, "\"front\"", "\"occupied_percent\":", 0);
    to.alerts = (int)number(text, "\"losses\"", "\"regions_under_air_alert\":", -1);
    war = to;
}

void war_ask(const char *path, void (*changed)(void))
{
    static Question q = {.done = war_done};
    const char *const argv[] = {path, "--offline", "--json", "summary", NULL};
    const char *own = getenv("DCWAR_CACHE");
    q.tell = changed;
    if (own && *own == '/' ? there("DCWAR_CACHE", "", "personnel.json") : there("XDG_CACHE_HOME", ".cache", "dcwar/personnel.json"))
        ask(&q, argv);
    else
        war.on = false;
}

/* ---- dcrss --------------------------------------------------------------- */

/* A part of a line that ends with a tab or the line. Returns what comes after it. */
static const char *field(const char *s, char *out, size_t size)
{
    size_t n = strcspn(s, "\t\n"), keep = n < size - 1 ? n : size - 1;
    while (keep < n && keep && ((unsigned char)s[keep] & 0xC0) == 0x80) /* not in the middle of a letter */
        keep--;
    memcpy(out, s, keep);
    out[keep] = 0;
    return s + n + (s[n] == '\t');
}

/* 2026-12-29 21:04, the feed, the title and the link, the newest one first. */
static void rss_done(const char *text, int lines)
{
    char date[24];
    rss = (Rss){.unread = lines};
    for (const char *end; rss.n < HEADLINES && (end = strchr(text, '\n')); text = end + 1) {
        text = field(text, date, sizeof date);
        text = field(text, rss.of[rss.n].feed, sizeof rss.of->feed);
        field(text, rss.of[rss.n].title, sizeof rss.of->title);
        rss.n++;
    }
}

void rss_ask(const char *path, void (*changed)(void))
{
    static Question q = {.done = rss_done};
    const char *const argv[] = {path, "--list", NULL};
    q.tell = changed;
    if (there("XDG_CONFIG_HOME", ".config", "dcrss/feeds"))
        ask(&q, argv);
    else
        rss = (Rss){0};
}
