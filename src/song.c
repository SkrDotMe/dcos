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

const char *song_now(void) { return now; }

static void set(const char *text)
{
    if (strcmp(now, text) == 0)
        return;
    snprintf(now, sizeof now, "%s", text);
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
    char state[16] = "", title[140] = "", artist[140] = "", other[140] = "", text[300] = "";
    answer[len] = 0;
    for (char *s = strtok(answer[0] == '0' ? answer + 1 : answer + len, "\n"); s; s = strtok(NULL, "\n")) {
        if (!strncmp(s, "state=", 6))
            snprintf(state, sizeof state, "%s", s + 6);
        else if (!strncmp(s, "title=", 6))
            snprintf(title, sizeof title, "%.130s", s + 6);
        else if (!strncmp(s, "artist=", 7))
            snprintf(artist, sizeof artist, "%.130s", s + 7);
        else if (!strncmp(s, "station=", 8))
            snprintf(other, sizeof other, "%.130s", s + 8);
        else if (!strncmp(s, "file=", 5) && !other[0]) {
            const char *name = path_base(s + 5), *ext = path_ext(name);
            snprintf(other, sizeof other, "%.*s", imin((int)(*ext ? ext - 1 - name : (ptrdiff_t)strlen(name)), 130), name);
        }
    }
    if (!title[0]) /* a file without tags, or a station that does not tell */
        snprintf(title, sizeof title, "%s", other);
    if (!strcmp(state, "playing"))
        snprintf(text, sizeof text, "%s%s%s", artist, artist[0] && title[0] ? " - " : "", title);
    set(text);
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

void song_ask(void (*changed)(void))
{
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    char path[PATH_SIZE];
    struct stat st;
    const char *run = getenv("XDG_RUNTIME_DIR"), *state = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
    tell = changed;
    hang_up(); /* it did not answer the last time */
    len = 0;
    /* The same places as in dcamp. */
    bool ok = run && *run == '/' && stat(run, &st) == 0 && S_ISDIR(st.st_mode) ? fmt(path, sizeof path, "%s/dcamp.sock", run)
              : state && *state == '/' ? fmt(path, sizeof path, "%s/dcamp/socket", state)
              : home && fmt(path, sizeof path, "%s/.local/state/dcamp/socket", home);
    if (!ok || strlen(path) >= sizeof a.sun_path || stat(path, &st) != 0 || st.st_uid != getuid()) {
        set("");
        return;
    }
    memcpy(a.sun_path, path, strlen(path) + 1);
    fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0)
        return;
    if (connect(fd, (struct sockaddr *)&a, sizeof a) != 0 || send(fd, "status", 7, MSG_NOSIGNAL) != 7
        || shutdown(fd, SHUT_WR) != 0 || !term_watch(fd, readable, NULL)) {
        close(fd);
        fd = -1;
        set("");
    }
}
