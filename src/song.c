#include "song.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include "term.h"

static int fd = -1;
static char answer[8192], now[300];
static size_t len;
static void (*tell)(void);
static Song song;

enum { LEVELS = 64, FALL = 14 }; /* FALL: how much a bar comes down at a time */
static int level[LEVELS], nlevels, levels_fd = -1;
static char levels_answer[512];
static size_t levels_len;
static uint64_t levels_at;
static bool no_levels; /* it does not know them */
static void (*levels_tell)(void);

const char *song_now(void) { return now; }

const Song *song_get(void) { return &song; }

int song_position(void)
{
    int at = song.position + (song.playing ? (int)((now_ms() - song.at) / 1000) : 0);
    return song.duration ? imin(at, song.duration) : at;
}

static void set(const Song *to)
{
    int off = to->position - song_position(); /* somebody has moved in the song */
    bool same = to->on == song.on && to->playing == song.playing && strcmp(to->title, song.title) == 0
                && strcmp(to->artist, song.artist) == 0 && to->duration == song.duration && to->volume == song.volume
                && to->index == song.index && to->queue == song.queue;
    if (same && (!song.on || (off >= -1 && off <= 1)))
        return; /* the clock goes on evenly */
    song = *to;
    no_levels = false; /* it may be another dcamp */
    if (!song.playing)
        memset(level, 0, sizeof level);
    if (!song.on)
        nlevels = 0;
    song.at = now_ms();
    now[0] = 0;
    if (song.playing)
        snprintf(now, sizeof now, "%s%s%s", song.artist, song.artist[0] && song.title[0] ? " - " : "", song.title);
    tell();
}

static void hang_up(int *f)
{
    if (*f >= 0) {
        term_unwatch(*f);
        close(*f);
        *f = -1;
    }
}

/* "0" and then key=value lines, as dcamp --status prints them. */
static void read_answer(void)
{
    char state[16] = "", other[140] = "";
    Song to = {0};
    answer[len] = 0;
    if (answer[0] != '0' && len) /* a command that it did not take: nothing is known from this */
        return;
    for (char *s = strtok(answer[0] == '0' ? answer + 1 : answer + len, "\n"); s; s = strtok(NULL, "\n")) {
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
            to.volume = iclamp(atoi(s + 7), 0, 100);
        else if (!strncmp(s, "queue=", 6))
            to.queue = imax(atoi(s + 6), 0);
        else if (!strncmp(s, "index=", 6))
            to.index = imax(atoi(s + 6), 0);
        else if (!strncmp(s, "station=", 8))
            snprintf(other, sizeof other, "%.130s", s + 8);
        else if (!strncmp(s, "file=", 5) && !other[0]) {
            const char *name = path_base(s + 5), *ext = path_ext(name);
            snprintf(other, sizeof other, "%.*s", imin((int)(*ext ? ext - 1 - name : (ptrdiff_t)strlen(name)), 130), name);
        }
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
    set(to.on ? &to : &(Song){0});
}

static void readable(void *ctx)
{
    (void)ctx;
    ssize_t n = recv(fd, answer + len, sizeof answer - 1 - len, MSG_DONTWAIT);
    if (n < 0 && (errno == EAGAIN || errno == EINTR))
        return;
    if (n > 0 && (len += (size_t)n) < sizeof answer - 1)
        return;
    hang_up(&fd);
    read_answer();
}

void song_ask(void (*changed)(void)) { song_do("", changed); }

/* Sends commands, each of which ends with a zero. The socket, or -1. */
static int call(const char *say, size_t n, void (*answered)(void *))
{
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    char path[PATH_SIZE];
    struct stat st;
    const char *run = getenv("XDG_RUNTIME_DIR"), *state = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
    /* The same places as in dcamp. */
    bool ok = run && *run == '/' && stat(run, &st) == 0 && S_ISDIR(st.st_mode) ? fmt(path, sizeof path, "%s/dcamp.sock", run)
              : state && *state == '/' ? fmt(path, sizeof path, "%s/dcamp/socket", state)
              : home && fmt(path, sizeof path, "%s/.local/state/dcamp/socket", home);
    if (!ok || strlen(path) >= sizeof a.sun_path || stat(path, &st) != 0 || st.st_uid != getuid())
        return -1;
    memcpy(a.sun_path, path, strlen(path) + 1);
    int f = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (f >= 0 && (connect(f, (struct sockaddr *)&a, sizeof a) != 0 || send(f, say, n, MSG_NOSIGNAL) != (ssize_t)n
                   || shutdown(f, SHUT_WR) != 0 || !term_watch(f, answered, NULL))) {
        close(f);
        f = -1;
    }
    return f;
}

void song_do(const char *command, void (*changed)(void))
{
    char say[80];
    /* The last one is "status". */
    int k = snprintf(say, sizeof say - 8, "%.60s", command);
    size_t n = k ? (size_t)k + 1 : 0;
    memcpy(say + n, "status", 7);
    tell = changed;
    hang_up(&fd); /* it did not answer the last time */
    len = 0;
    fd = call(say, n + 7, readable);
    if (fd < 0)
        set(&(Song){0});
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
    if (!levels_len || !song.playing)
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
    if (no_levels || (levels_fd >= 0 && t - levels_at < 1000)) /* it is still on its way */
        return;
    hang_up(&levels_fd);
    levels_len = 0;
    levels_at = t;
    levels_tell = changed;
    int k = snprintf(say, sizeof say, "levels %d", iclamp(n, 1, LEVELS));
    levels_fd = call(say, (size_t)k + 1, levels_readable);
}
