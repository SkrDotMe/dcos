#include "reader.h"

#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <unistd.h>

#include "child.h"
#include "term.h"

static int fd = -1;
static pid_t pid;
static char *text;
static size_t len, cap, most;
static void (*tell)(void);

void reader_stop(void)
{
    if (fd < 0)
        return;
    term_unwatch(fd);
    close(fd);
    fd = -1;
    kill(pid, SIGTERM); /* it has not been waited for, so the number is still its own */
    child_left(pid);
}

static void readable(void *ctx)
{
    (void)ctx;
    for (int round = 0; round < 4; round++) {
        if (len + 65536 + 1 > cap)
            text = xrealloc(text, cap = (len + 65536 + 1) * 2);
        ssize_t n = read(fd, text + len, 65536);
        if (n > 0 && (len += (size_t)n) < most)
            continue;
        if (n < 0 && (errno == EAGAIN || errno == EINTR))
            break;
        reader_stop();
        break;
    }
    tell();
}

bool reader_start(const char *dir, const char *const argv[], size_t max, void (*changed)(void))
{
    reader_stop();
    len = 0;
    most = max;
    tell = changed;
    fd = child_start(dir, argv, 1, &pid);
    if (fd >= 0 && !term_watch(fd, readable, NULL)) {
        close(fd);
        fd = -1;
        child_left(pid);
    }
    return fd >= 0;
}

const char *reader_text(size_t *n)
{
    if (!text)
        text = xmalloc(cap = 1);
    text[len] = 0;
    *n = len;
    return text;
}

bool reader_done(void) { return fd < 0; }
