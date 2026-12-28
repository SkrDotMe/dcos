#include "search.h"

#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "child.h"
#include "term.h"

Row *hits;
int nhits;
static int fd = -1;
static pid_t pid;
static char *text;
static size_t len, cap;
static void (*tell)(void);

bool search_running(void) { return fd >= 0; }

void search_stop(void)
{
    if (fd < 0)
        return;
    term_unwatch(fd);
    close(fd);
    fd = -1;
    kill(pid, SIGTERM);
    child_left(pid);
}

/* Takes the lines that have come whole: the name, a zero byte, the number of the
 * line, a zero byte or a colon, and the line itself. */
static void take_lines(void)
{
    size_t at = 0;
    while (nhits < SEARCH_MAX) {
        char *name = text + at, *zero = memchr(name, 0, len - at);
        char *end = zero ? memchr(zero + 1, '\n', len - (size_t)(zero + 1 - text)) : NULL;
        if (!end)
            break;
        *end = 0;
        int line = atoi(zero + 1);
        if (strncmp(name, "./", 2) == 0)
            name += 2;
        if (line > 0 && *name) {
            if (nhits % 64 == 0)
                hits = xrealloc(hits, (size_t)(nhits + 64) * sizeof *hits);
            hits[nhits++] = (Row){xstrdup(name), line};
        }
        at = (size_t)(end + 1 - text);
    }
    len -= at;
    memmove(text, text + at, len);
}

static void readable(void *ctx)
{
    (void)ctx;
    for (int round = 0; round < 4; round++) {
        if (len + 65536 > cap)
            text = xrealloc(text, cap = (len + 65536) * 2);
        ssize_t n = read(fd, text + len, 65536);
        if (n < 0 && (errno == EAGAIN || errno == EINTR))
            break;
        if (n > 0) {
            len += (size_t)n;
            take_lines();
        }
        /* A line without an end, such as that of a packed script, is too much. */
        if (n <= 0 || nhits == SEARCH_MAX || len > 32 << 20) {
            search_stop();
            break;
        }
    }
    tell();
}

bool search_start(const char *dir, const char *what, bool git, bool hidden, void (*changed)(void))
{
    bool capital = false;
    search_stop();
    for (int i = 0; i < nhits; i++)
        free(hits[i].name);
    nhits = 0;
    len = 0;
    tell = changed;
    for (const char *s = what; *s; s++)
        capital |= *s >= 'A' && *s <= 'Z';
    const char *argv[24];
    int n = 0;
    if (git) {
        /* It must not start a program that the repository names. */
        static const char *const with[] = {"git", "--no-optional-locks", "-c", "core.fsmonitor=false", "-c", "grep.column=false",
                                           "-c", "grep.fullName=false", "grep", "--untracked", "--no-color", "--no-textconv"};
        for (; n < LEN(with); n++)
            argv[n] = with[n];
    } else {
        argv[n++] = "grep";
        argv[n++] = "-r";
        argv[n++] = "--color=never";
        argv[n++] = "--exclude-dir=.git";
        if (!hidden) {
            argv[n++] = "--exclude-dir=.?*";
            argv[n++] = "--exclude=.?*";
        }
    }
    argv[n++] = git ? "-z" : "-Z";
    argv[n++] = "-n";
    argv[n++] = "-I";
    argv[n++] = "-F";
    if (!capital)
        argv[n++] = "-i";
    argv[n++] = "-e";
    argv[n++] = what;
    argv[n++] = "--";
    argv[n++] = ".";
    argv[n] = NULL;
    fd = child_start(dir, argv, 1, &pid);
    if (fd >= 0 && !term_watch(fd, readable, NULL)) {
        close(fd);
        fd = -1;
        child_left(pid);
    }
    return fd >= 0;
}
