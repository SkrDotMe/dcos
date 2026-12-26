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
    song.at = now_ms();
    now[0] = 0;
    if (song.playing)
        snprintf(now, sizeof now, "%s%s%s", song.artist, song.artist[0] && song.title[0] ? " - " : "", song.title);
    tell();
}

static void hang_up(void)
{
    if (fd >= 0) {
        term_unwatch(fd);
        close(fd);
        fd = -1;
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
    hang_up();
    read_answer();
}

void song_ask(void (*changed)(void)) { song_do("", changed); }

void song_do(const char *command, void (*changed)(void))
{
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    char path[PATH_SIZE];
    char say[80];
    struct stat st;
    /* Each ends with a zero, and the last one is "status". */
    int k = snprintf(say, sizeof say - 8, "%.60s", command);
    size_t n = k ? (size_t)k + 1 : 0;
    memcpy(say + n, "status", 7);
    n += 7;
    const char *run = getenv("XDG_RUNTIME_DIR"), *state = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
    tell = changed;
    hang_up(); /* it did not answer the last time */
    len = 0;
    /* The same places as in dcamp. */
    bool ok = run && *run == '/' && stat(run, &st) == 0 && S_ISDIR(st.st_mode) ? fmt(path, sizeof path, "%s/dcamp.sock", run)
              : state && *state == '/' ? fmt(path, sizeof path, "%s/dcamp/socket", state)
              : home && fmt(path, sizeof path, "%s/.local/state/dcamp/socket", home);
    if (!ok || strlen(path) >= sizeof a.sun_path || stat(path, &st) != 0 || st.st_uid != getuid()) {
        set(&(Song){0});
        return;
    }
    memcpy(a.sun_path, path, strlen(path) + 1);
    fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0)
        return;
    if (connect(fd, (struct sockaddr *)&a, sizeof a) != 0 || send(fd, say, n, MSG_NOSIGNAL) != (ssize_t)n
        || shutdown(fd, SHUT_WR) != 0 || !term_watch(fd, readable, NULL)) {
        close(fd);
        fd = -1;
        set(&(Song){0});
    }
}
