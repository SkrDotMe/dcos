#include "reader.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

#include "term.h"

static int fd = -1;
static pid_t pid;
static char *text;
static size_t len, cap, most;
static void (*tell)(void);
static pid_t *ended;
static int nended;

void reader_reap(void)
{
    for (int i = 0; i < nended; i++)
        if (waitpid(ended[i], NULL, WNOHANG) != 0)
            ended[i--] = ended[--nended];
}

void reader_stop(void)
{
    if (fd < 0)
        return;
    term_unwatch(fd);
    close(fd);
    fd = -1;
    kill(pid, SIGTERM); /* it has not been waited for, so the number is still its own */
    ended = xrealloc(ended, (size_t)(nended + 1) * sizeof *ended);
    ended[nended++] = pid;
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
    int p[2];
    reader_stop();
    len = 0;
    most = max;
    tell = changed;
    if (pipe2(p, O_CLOEXEC) != 0)
        return false;
    pid = fork();
    if (pid == 0) {
        int null = open("/dev/null", O_RDWR);
        dup2(null, 0);
        dup2(p[1], 1);
        dup2(null, 2);
        signal(SIGPIPE, SIG_DFL);
        signal(SIGTERM, SIG_DFL);
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        static const char *const vars[] = {"GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE", "GIT_PREFIX",
                                           "GIT_EXTERNAL_DIFF", "TAR_OPTIONS"};
        for (int i = 0; i < LEN(vars); i++)
            unsetenv(vars[i]);
        setenv("LC_ALL", "C.UTF-8", 1);
        if (chdir(dir) == 0)
            execvp(argv[0], (char *const *)(uintptr_t)argv);
        _exit(127);
    }
    close(p[1]);
    if (pid < 0 || fcntl(p[0], F_SETFL, O_NONBLOCK) != 0 || !term_watch(p[0], readable, NULL)) {
        close(p[0]);
        if (pid > 0) {
            ended = xrealloc(ended, (size_t)(nended + 1) * sizeof *ended);
            ended[nended++] = pid;
        }
        return false;
    }
    fd = p[0];
    return true;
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
