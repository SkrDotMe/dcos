#include "song.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include "term.h"

enum { PLAYERS = 8 };
typedef struct {
    Song song;
    bool selected, seen;
    int fd; /* a question on its way, or -1 */
    char path[PATH_SIZE], answer[8192];
    size_t len;
} Player;

static Player *of[PLAYERS]; /* the one without a name first, then by name */
static int nof;
static Player *cur;         /* whose song is shown, or NULL */
static const Song none;
static char now[300];
static void (*tell)(void);

enum { LEVELS = 64, FALL = 14 }; /* FALL: how much a bar comes down at a time */
static int level[LEVELS], nlevels, levels_fd = -1;
static char levels_answer[512];
static size_t levels_len;
static uint64_t levels_at;
static bool no_levels; /* it does not know them */
static void (*levels_tell)(void);

const char *song_now(void) { return now; }

const Song *song_get(void) { return cur ? &cur->song : &none; }

static int position_of(const Song *s)
{
    int at = s->position + (s->playing ? (int)((now_ms() - s->at) / 1000) : 0);
    return s->duration ? imin(at, s->duration) : at;
}

int song_position(void) { return position_of(song_get()); }

static void hang_up(int *f)
{
    if (*f >= 0) {
        term_unwatch(*f);
        close(*f);
        *f = -1;
    }
}

/* After every change: whose song is shown, and what it is in short. */
static void look_again(void)
{
    Player *was = cur;
    cur = NULL;
    for (int i = 0; i < nof; i++) { /* the selected one, or else one that plays */
        const Song *s = &of[i]->song;
        int worth = s->on ? 1 + s->playing + 2 * of[i]->selected : 0;
        int best = !cur ? 0 : 1 + cur->song.playing + 2 * cur->selected;
        if (worth > best)
            cur = of[i];
    }
    const Song *s = song_get();
    if (cur != was || !s->playing)
        memset(level, 0, sizeof level);
    if (cur != was || !s->on)
        nlevels = 0;
    if (cur != was)
        hang_up(&levels_fd); /* the answer would be that of the other one */
    now[0] = 0;
    if (s->playing)
        snprintf(now, sizeof now, "%s%s%s", s->artist, s->artist[0] && s->title[0] ? " - " : "", s->title);
}

static void set(Player *p, const Song *to, bool selected)
{
    Song *s = &p->song;
    int off = to->position - position_of(s); /* somebody has moved in the song */
    bool same = to->on == s->on && to->playing == s->playing && strcmp(to->title, s->title) == 0
                && strcmp(to->artist, s->artist) == 0 && to->duration == s->duration && to->volume == s->volume
                && to->index == s->index && to->queue == s->queue && to->muted == s->muted && to->waiting == s->waiting
                && strcmp(to->output, s->output) == 0 && selected == p->selected;
    if (same && (!s->on || (off >= -1 && off <= 1)))
        return; /* the clock goes on evenly */
    char name[sizeof s->player];
    memcpy(name, s->player, sizeof name); /* that of its socket */
    *s = *to;
    memcpy(s->player, name, sizeof name);
    s->at = now_ms();
    p->selected = selected;
    no_levels = false; /* it may be another dcamp */
    look_again();
    tell();
}

/* "0" and then key=value lines, as dcamp --status prints them. */
static void read_answer(Player *p)
{
    char state[16] = "", other[140] = "", *answer = p->answer;
    Song to = {0};
    bool selected = false;
    answer[p->len] = 0;
    if (answer[0] != '0' && p->len) /* a command that it did not take: nothing is known from this */
        return;
    for (char *s = strtok(answer[0] == '0' ? answer + 1 : answer + p->len, "\n"); s; s = strtok(NULL, "\n")) {
        if (!strncmp(s, "state=", 6))
            snprintf(state, sizeof state, "%s", s + 6);
        else if (!strncmp(s, "title=", 6))
            snprintf(to.title, sizeof to.title, "%.130s", s + 6);
        else if (!strncmp(s, "artist=", 7))
            snprintf(to.artist, sizeof to.artist, "%.130s", s + 7);
        else if (!strncmp(s, "duration=", 9))
            to.duration = iclamp(atoi(s + 9), 0, 1000000);
        else if (!strncmp(s, "position=", 9))
            to.position = iclamp(atoi(s + 9), 0, 1000000);
        else if (!strncmp(s, "volume=", 7))
            to.volume = iclamp(atoi(s + 7), 0, 999);
        else if (!strncmp(s, "queue=", 6))
            to.queue = imax(atoi(s + 6), 0);
        else if (!strncmp(s, "index=", 6))
            to.index = imax(atoi(s + 6), 0);
        else if (!strncmp(s, "output=", 7) && strcmp(s + 7, "default"))
            snprintf(to.output, sizeof to.output, "%.90s", s + 7);
        else if (!strncmp(s, "station=", 8))
            snprintf(other, sizeof other, "%.130s", s + 8);
        else if (!strncmp(s, "file=", 5) && !other[0]) {
            const char *name = path_base(s + 5), *ext = path_ext(name);
            snprintf(other, sizeof other, "%.*s", imin((int)(*ext ? ext - 1 - name : (ptrdiff_t)strlen(name)), 130), name);
        }
        selected |= !strcmp(s, "selected=yes");
        to.muted |= !strcmp(s, "muted=yes");
        to.waiting |= !strcmp(s, "waiting=yes");
    }
    if (!to.title[0]) /* a file without tags, or a station that does not tell */
        snprintf(to.title, sizeof to.title, "%s", other);
    char *dash = to.artist[0] ? NULL : strstr(to.title, " - "); /* "Artist - Title" */
    if (dash && dash != to.title && dash[3]) {
        snprintf(to.artist, sizeof to.artist, "%.*s", (int)(dash - to.title), to.title);
        memmove(to.title, dash + 3, strlen(dash + 3) + 1);
    }
    to.playing = !strcmp(state, "playing");
    to.on = to.title[0] && (to.playing || !strcmp(state, "paused"));
    set(p, to.on ? &to : &none, selected);
}

static void readable(void *ctx)
{
    Player *p = ctx;
    ssize_t n = recv(p->fd, p->answer + p->len, sizeof p->answer - 1 - p->len, MSG_DONTWAIT);
    if (n < 0 && (errno == EAGAIN || errno == EINTR))
        return;
    if (n > 0 && (p->len += (size_t)n) < sizeof p->answer - 1)
        return;
    hang_up(&p->fd);
    read_answer(p);
}

/* Sends commands, each of which ends with a zero. The socket, or -1. */
static int call(const Player *p, const char *say, size_t n, void (*answered)(void *), void *ctx)
{
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    struct stat st;
    if (strlen(p->path) >= sizeof a.sun_path || stat(p->path, &st) != 0 || st.st_uid != getuid())
        return -1;
    memcpy(a.sun_path, p->path, strlen(p->path) + 1);
    int f = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (f >= 0 && (connect(f, (struct sockaddr *)&a, sizeof a) != 0 || send(f, say, n, MSG_NOSIGNAL) != (ssize_t)n
                   || shutdown(f, SHUT_WR) != 0 || !term_watch(f, answered, ctx))) {
        close(f);
        f = -1;
    }
    return f;
}

static void drop(int i)
{
    Player *p = of[i];
    bool shown = p->song.on;
    hang_up(&p->fd);
    memmove(of + i, of + i + 1, (size_t)(--nof - i) * sizeof *of);
    if (p == cur) {
        cur = NULL;
        hang_up(&levels_fd);
    }
    free(p);
    look_again();
    if (shown)
        tell();
}

static void send_to(Player *p, const char *command)
{
    char say[80];
    /* The last one is "status". */
    int k = snprintf(say, sizeof say - 8, "%.60s", command);
    size_t n = k ? (size_t)k + 1 : 0;
    memcpy(say + n, "status", 7);
    hang_up(&p->fd); /* it did not answer the last time */
    p->len = 0;
    p->fd = call(p, say, n + 7, readable, p);
    for (int i = 0; p->fd < 0 && i < nof; i++)
        if (of[i] == p) {
            drop(i);
            break;
        }
}

/* One that has a socket, which may be left from one that crashed. */
static void found(const char *name, const char *path)
{
    int i = 0;
    struct stat st;
    if (strlen(name) >= sizeof of[0]->song.player || stat(path, &st) != 0 || !S_ISSOCK(st.st_mode))
        return;
    while (i < nof && (strcasecmp(of[i]->song.player, name) < 0 || (strcasecmp(of[i]->song.player, name) == 0 && strcmp(of[i]->song.player, name) < 0)))
        i++;
    if (i == nof || strcmp(of[i]->song.player, name) != 0) {
        Player *p = nof < PLAYERS ? calloc(1, sizeof *p) : NULL;
        if (!p)
            return;
        memcpy(p->song.player, name, strlen(name) + 1);
        p->fd = -1;
        memmove(of + i + 1, of + i, (size_t)(nof++ - i) * sizeof *of);
        of[i] = p;
    }
    snprintf(of[i]->path, sizeof of[i]->path, "%s", path);
    of[i]->seen = true;
}

/* The same places as in dcamp: dcamp.sock and dcamp-NAME.sock where the sockets of the
 * session are, or else beside the state of each player. */
static void find_players(void)
{
    static const char before[] = "dcamp-", after[] = ".sock";
    char dir[PATH_SIZE], path[PATH_SIZE], name[64];
    struct stat st;
    const char *run = getenv("XDG_RUNTIME_DIR"), *state = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
    bool flat = run && *run == '/' && stat(run, &st) == 0 && S_ISDIR(st.st_mode);
    if (flat ? !fmt(dir, sizeof dir, "%s", run) : state && *state == '/' ? !fmt(dir, sizeof dir, "%s/dcamp", state)
                                                : !home || !fmt(dir, sizeof dir, "%s/.local/state/dcamp", home))
        return;
    if (fmt(path, sizeof path, flat ? "%s/dcamp.sock" : "%s/socket", dir))
        found("", path);
    if (!flat && strlen(dir) + 9 < sizeof dir)
        strcat(dir, "/players");
    DIR *d = opendir(dir);
    for (struct dirent *e; d && (e = readdir(d));) {
        size_t len = strlen(e->d_name), cut = flat ? sizeof before - 1 + sizeof after - 1 : 0;
        if (e->d_name[0] == '.' || len <= cut || len - cut >= sizeof name
            || (flat && (strncmp(e->d_name, before, sizeof before - 1) || strcmp(e->d_name + len - (sizeof after - 1), after))))
            continue;
        snprintf(name, sizeof name, "%.*s", (int)(len - cut), e->d_name + (flat ? sizeof before - 1 : 0));
        if (fmt(path, sizeof path, flat ? "%s/%s" : "%s/%s/socket", dir, e->d_name))
            found(name, path);
    }
    if (d)
        closedir(d);
}

void song_ask(void (*changed)(void))
{
    tell = changed;
    for (int i = 0; i < nof; i++)
        of[i]->seen = false;
    find_players();
    for (int i = nof - 1; i >= 0; i--) /* backwards, as one that is gone is taken out */
        if (of[i]->seen)
            send_to(of[i], "");
        else
            drop(i);
}

void song_do(const char *command, void (*changed)(void))
{
    tell = changed;
    if (cur)
        send_to(cur, command);
}

/* ---- the other players --------------------------------------------------- */

static Player *other(int k)
{
    for (int i = 0; i < nof; i++)
        if (of[i] != cur && of[i]->song.on && k-- == 0)
            return of[i];
    return NULL;
}

int song_others(void)
{
    int n = 0;
    while (other(n))
        n++;
    return n;
}

const Song *song_other(int i) { return other(i) ? &other(i)->song : &none; }

void song_tell(int i, const char *command, void (*changed)(void))
{
    tell = changed;
    if (other(i))
        send_to(other(i), command);
}

static void choose(Player *p)
{
    for (int i = 0; i < nof; i++) /* seen at once, before they are asked the next time */
        of[i]->selected = of[i] == p;
    look_again();
    tell();
    send_to(p, "select");
}

void song_select(int i, void (*changed)(void))
{
    tell = changed;
    if (other(i))
        choose(other(i));
}

bool song_select_next(void (*changed)(void))
{
    int at = 0;
    while (at < nof && of[at] != cur)
        at++;
    for (int k = 1; cur && k < nof; k++) {
        Player *p = of[(at + k) % nof];
        if (!p->song.on)
            continue;
        tell = changed;
        choose(p);
        return true;
    }
    return false;
}

/* ---- the levels of the sound ------------------------------------------- */

const int *song_levels(int *n)
{
    *n = nlevels;
    return nlevels ? level : NULL;
}

bool song_no_levels(void) { return no_levels; }

static void levels_readable(void *ctx)
{
    (void)ctx;
    ssize_t r = recv(levels_fd, levels_answer + levels_len, sizeof levels_answer - 1 - levels_len, MSG_DONTWAIT);
    if (r < 0 && (errno == EAGAIN || errno == EINTR))
        return;
    if (r > 0 && (levels_len += (size_t)r) < sizeof levels_answer - 1)
        return;
    hang_up(&levels_fd);
    levels_answer[levels_len] = 0;
    if (!levels_len || !song_get()->playing)
        return;
    no_levels = strncmp(levels_answer, "0levels=", 8) != 0;
    int n = 0;
    char *s = levels_answer + 8, *end;
    for (; !no_levels && n < LEVELS; n++, s = end) {
        long v = strtol(s, &end, 10);
        if (end == s)
            break;
        level[n] = imax(iclamp((int)v, 0, 100), n < nlevels ? level[n] - FALL : 0);
    }
    nlevels = n;
    levels_tell();
}

void song_ask_levels(int n, void (*changed)(void))
{
    char say[24];
    uint64_t t = now_ms();
    if (!cur || no_levels || (levels_fd >= 0 && t - levels_at < 1000)) /* it is still on its way */
        return;
    hang_up(&levels_fd);
    levels_len = 0;
    levels_at = t;
    levels_tell = changed;
    int k = snprintf(say, sizeof say, "levels %d", iclamp(n, 1, LEVELS));
    levels_fd = call(cur, say, (size_t)k + 1, levels_readable, NULL);
}
