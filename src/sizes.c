#include "sizes.h"

#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "child.h"
#include "term.h"

typedef struct { char *path; uint64_t bytes; Counted state; } Folder;
typedef struct { uint64_t which, bytes; } Report;

static Folder *known; /* in the order of their paths */
static int nknown;
static int fd = -1;
static pid_t pid;
static void (*tell)(void);

/* ---- in the process that counts ---------------------------------------- */

static uint64_t sum;

static int count_one(const char *path, const struct stat *st, int flag, struct FTW *ftw)
{
    (void)path, (void)ftw;
    if (flag == FTW_F && S_ISREG(st->st_mode))
        sum += (uint64_t)st->st_size;
    return 0;
}

static void count(int out)
{
    for (int sig = 1; sig < 65; sig++)
        signal(sig, SIG_DFL);
    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, NULL);
    for (int i = 0; i < nknown; i++) {
        if (known[i].state != COUNTING)
            continue;
        sum = 0;
        nftw(known[i].path, count_one, 32, FTW_PHYS | FTW_MOUNT);
        Report r = {(uint64_t)i, sum};
        if (write(out, &r, sizeof r) != sizeof r) /* so little goes at once or not at all */
            break;
    }
    _exit(0);
}

/* ---- in dcos ----------------------------------------------------------- */

static int by_path(const void *a, const void *b) { return strcmp(((const Folder *)a)->path, ((const Folder *)b)->path); }

static Folder *find(const char *path)
{
    Folder key = {.path = (char *)(uintptr_t)path};
    return nknown ? bsearch(&key, known, (size_t)nknown, sizeof *known, by_path) : NULL;
}

Counted sizes_of(const char *path, uint64_t *bytes)
{
    const Folder *f = find(path);
    *bytes = f ? f->bytes : 0;
    return f ? f->state : NOT_ASKED;
}

bool sizes_counting(void) { return fd >= 0; }

static void hang_up(void)
{
    term_unwatch(fd);
    close(fd);
    fd = -1;
    for (int i = 0; i < nknown; i++)
        if (known[i].state == COUNTING)
            known[i].state = NOT_ASKED;
}

void sizes_stop(void)
{
    if (fd < 0)
        return;
    hang_up();
    kill(pid, SIGTERM);
    child_left(pid);
}

void sizes_forget(void)
{
    sizes_stop();
    for (int i = 0; i < nknown; i++)
        free(known[i].path);
    free(known);
    known = NULL;
    nknown = 0;
}

static void readable(void *ctx)
{
    Report r[256];
    (void)ctx;
    ssize_t n = read(fd, r, sizeof r);
    if (n < 0 && (errno == EAGAIN || errno == EINTR))
        return;
    for (int i = 0; n > 0 && i < (int)(n / (ssize_t)sizeof *r); i++)
        if (r[i].which < (uint64_t)nknown) {
            known[r[i].which].bytes = r[i].bytes;
            known[r[i].which].state = COUNTED;
        }
    if (n <= 0) {
        hang_up();
        child_left(pid);
    }
    tell();
}

bool sizes_ask(char *const *paths, int n, void (*changed)(void))
{
    int p[2], had = nknown;
    sizes_stop();
    tell = changed;
    known = xrealloc(known, (size_t)(nknown + n + 1) * sizeof *known);
    for (int i = 0; i < n; i++) {
        Folder key = {.path = paths[i]};
        Folder *f = had ? bsearch(&key, known, (size_t)had, sizeof *known, by_path) : NULL;
        if (f)
            f->state = COUNTING;
        else
            known[nknown++] = (Folder){xstrdup(paths[i]), 0, COUNTING};
    }
    qsort(known, (size_t)nknown, sizeof *known, by_path);
    if (pipe2(p, O_CLOEXEC) == 0) {
        pid = fork();
        if (pid == 0) {
            close(p[0]);
            count(p[1]);
        }
        close(p[1]);
        fd = p[0];
        if (pid > 0 && fcntl(fd, F_SETFL, O_NONBLOCK) == 0 && term_watch(fd, readable, NULL))
            return true;
        if (pid > 0)
            sizes_stop();
        else
            hang_up();
        return false;
    }
    for (int i = 0; i < nknown; i++)
        if (known[i].state == COUNTING)
            known[i].state = NOT_ASKED;
    return false;
}
