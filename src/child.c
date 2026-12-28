#include "child.h"

#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

static pid_t *left;
static int nleft;

void child_left(pid_t pid)
{
    left = xrealloc(left, (size_t)(nleft + 1) * sizeof *left);
    left[nleft++] = pid;
}

void child_reap(void)
{
    for (int i = 0; i < nleft; i++)
        if (waitpid(left[i], NULL, WNOHANG) != 0)
            left[i--] = left[--nleft];
}

int child_start(const char *dir, const char *const argv[], int out, pid_t *pid)
{
    int p[2];
    if (pipe2(p, O_CLOEXEC) != 0)
        return -1;
    *pid = fork();
    if (*pid == 0) {
        int null = open("/dev/null", O_RDWR);
        dup2(null, 0);
        dup2(out == 1 ? p[1] : null, 1);
        dup2(out == 2 ? p[1] : null, 2);
        signal(SIGPIPE, SIG_DFL);
        signal(SIGTERM, SIG_DFL);
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        static const char *const vars[] = {"GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE", "GIT_PREFIX",
                                           "GIT_EXTERNAL_DIFF", "TAR_OPTIONS", "GREP_OPTIONS"};
        for (int i = 0; i < LEN(vars); i++)
            unsetenv(vars[i]);
        setenv("LC_ALL", "C.UTF-8", 1);
        if (chdir(dir) == 0)
            execvp(argv[0], (char *const *)(uintptr_t)argv);
        _exit(127);
    }
    close(p[1]);
    if (*pid < 0 || fcntl(p[0], F_SETFL, O_NONBLOCK) != 0) {
        close(p[0]);
        if (*pid > 0)
            child_left(*pid);
        return -1;
    }
    return p[0];
}
