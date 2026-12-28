#include "git.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "child.h"
#include "term.h"

enum { ANSWER_MAX = 16 << 20 };

/* whole: a folder that is unknown to git with everything in it */
typedef struct { char *name; char mark; bool staged, whole, listed; } Mark;

static Mark *marks;
static int nmarks;
static uint32_t state;
static char branch[160], about[PATH_SIZE]; /* the folder of the answer */

static int fd = -1;             /* a question on its way */
static bool again;              /* something has changed since it was asked */
static char asked[PATH_SIZE], inside[PATH_SIZE]; /* inside: from the root of the repository, "" or "a/b/" */
static char *answer;
static size_t len, cap;
static void (*tell)(void);
static pid_t *ended;
static int nended;

void git_reap(void)
{
    for (int i = 0; i < nended; i++)
        if (waitpid(ended[i], NULL, WNOHANG) != 0)
            ended[i--] = ended[--nended];
}

static void clear(void)
{
    for (int i = 0; i < nmarks; i++)
        free(marks[i].name);
    free(marks);
    marks = NULL;
    nmarks = 0;
    branch[0] = about[0] = 0;
}

static void hang_up(void)
{
    if (fd < 0)
        return;
    term_unwatch(fd);
    close(fd); /* a git that still writes ends by itself */
    fd = -1;
}

void git_forget(void)
{
    hang_up();
    again = false;
    clear();
}

/* ---- reading the answer ------------------------------------------------ */

static int rank(char m) { return m == 'U' ? 4 : m == 'M' ? 3 : m == 'A' ? 2 : 1; }

/* The mark of a file, and of the folders on the way to it. */
static void add(const char *path, char mark, bool staged)
{
    enum { DEEP = 64 };
    static int last[DEEP]; /* the marks of the path before this one, one for each folder */
    size_t skip = strlen(inside);
    if (strncmp(path, inside, skip) != 0)
        return; /* a folder that is unknown as a whole, and we are in it */
    path += skip;
    for (size_t n = 0, deep = 0; path[n] && deep < DEEP; deep++) {
        n += deep ? 1 : 0;
        n += strcspn(path + n, "/");
        if (!n)
            return;
        bool below = path[n] && path[n + 1];
        char its = below && mark == 'A' ? 'M' : mark; /* that folder is not new */
        /* git lists the files of a folder one after another. */
        Mark *m = nmarks && last[deep] < nmarks ? &marks[last[deep]] : NULL;
        if (m && strlen(m->name) == n && !strncmp(m->name, path, n)) {
            m->staged &= staged;
            m->listed |= !below;
            if (rank(its) > rank(m->mark))
                m->mark = its;
        } else {
            if (nmarks % 64 == 0)
                marks = xrealloc(marks, (size_t)(nmarks + 64) * sizeof *marks);
            char *name = xmalloc(n + 1);
            memcpy(name, path, n);
            name[n] = 0;
            last[deep] = nmarks;
            marks[nmarks++] = (Mark){name, its, staged, !below && path[n] == '/', !below};
        }
        if (!below)
            return;
    }
}

static int by_name(const void *a, const void *b) { return strcmp(((const Mark *)a)->name, ((const Mark *)b)->name); }

/* The text after n spaces. */
static const char *field(const char *s, int n)
{
    while (n-- && s)
        s = (s = strchr(s, ' ')) ? s + 1 : NULL;
    return s;
}

static void read_answer(void)
{
    char head[120] = "";
    int ahead = 0, behind = 0;
    clear();
    state = 2166136261u;
    for (size_t i = 0; i < len; i++)
        state = (state ^ (uint8_t)answer[i]) * 16777619u;
    for (size_t i = 0; i < len; i += strlen(answer + i) + 1) {
        const char *s = answer + i, *path = NULL;
        if (!strncmp(s, "# branch.head ", 14)) {
            snprintf(head, sizeof head, "%s", s + 14);
        } else if (!strncmp(s, "# branch.ab ", 12)) {
            if (sscanf(s + 12, "+%d -%d", &ahead, &behind) != 2)
                ahead = behind = 0;
        } else if (s[0] == '?' && s[1] == ' ') {
            add(s + 2, '?', false);
        } else if ((s[0] == '1' || s[0] == '2') && strlen(s) > 4) {
            path = field(s, s[0] == '1' ? 8 : 9);
            if (path)
                add(path, s[2] == 'A' || s[0] == '2' ? 'A' : 'M', s[3] == '.');
            if (s[0] == '2') /* the old name comes next */
                i += strlen(s) + 1;
            if (i >= len)
                break;
        } else if (s[0] == 'u') {
            path = field(s, 10);
            if (path)
                add(path, 'U', false);
        }
    }
    if (head[0]) {
        char a[16] = "", b[16] = "";
        if (ahead)
            snprintf(a, sizeof a, " +%d", ahead);
        if (behind)
            snprintf(b, sizeof b, " -%d", behind);
        snprintf(branch, sizeof branch, "%s%s%s", strcmp(head, "(detached)") ? head : "no branch", a, b);
    }
    /* The same folder may come from the tracked and from the unknown files. */
    if (nmarks)
        qsort(marks, (size_t)nmarks, sizeof *marks, by_name);
    int k = 0;
    for (int i = 0; i < nmarks; i++) {
        if (k && !strcmp(marks[k - 1].name, marks[i].name)) {
            if (rank(marks[i].mark) > rank(marks[k - 1].mark))
                marks[k - 1].mark = marks[i].mark;
            marks[k - 1].staged &= marks[i].staged;
            marks[k - 1].whole |= marks[i].whole;
            marks[k - 1].listed |= marks[i].listed;
            free(marks[i].name);
        } else {
            marks[k++] = marks[i];
        }
    }
    nmarks = k;
    snprintf(about, sizeof about, "%s", asked);
}

static void readable(void *ctx)
{
    (void)ctx;
    for (int round = 0; round < 16; round++) {
        if (len + 65536 + 1 > cap)
            answer = xrealloc(answer, cap = (len + 65536 + 1) * 2);
        ssize_t n = read(fd, answer + len, 65536);
        if (n > 0 && (len += (size_t)n) < ANSWER_MAX)
            continue;
        if (n < 0 && (errno == EAGAIN || errno == EINTR))
            return;
        hang_up();
        answer[len] = 0;
        read_answer();
        free(answer);
        answer = NULL;
        len = cap = 0;
        tell();
        if (again) {
            again = false;
            git_ask(asked, tell);
        }
        return;
    }
}

/* ---- asking ------------------------------------------------------------ */

/* Is the folder in a repository? Most are not, and then git is not started. */
static bool find_root(const char *dir)
{
    char real[PATH_MAX], path[PATH_SIZE];
    struct stat st;
    if (!realpath(dir, real))
        return false;
    size_t n = strlen(real);
    for (;;) {
        if (!fmt(path, sizeof path, "%.*s/.git", n == 1 ? 0 : (int)n, real))
            return false;
        if (lstat(path, &st) == 0)
            break;
        while (n > 1 && real[n - 1] != '/')
            n--;
        if (n <= 1 && strlen(path) <= 5)
            return false;
        if (n > 1)
            n--;
    }
    const char *rest = real + n;
    rest += *rest == '/';
    return fmt(inside, sizeof inside, "%s%s", rest, *rest ? "/" : "");
}

void git_ask(const char *dir, void (*changed)(void))
{
    int p[2];
    tell = changed;
    if (fd >= 0 && !strcmp(dir, asked)) {
        again = true;
        return;
    }
    hang_up();
    again = false;
    len = 0;
    if (strcmp(dir, about) != 0)
        clear();
    if (!find_root(dir) || !fmt(asked, sizeof asked, "%s", dir)) {
        clear();
        return;
    }
    if (pipe2(p, O_CLOEXEC) != 0)
        return;
    pid_t pid = fork();
    if (pid == 0) {
        int null = open("/dev/null", O_RDWR);
        dup2(null, 0);
        dup2(p[1], 1);
        dup2(null, 2);
        signal(SIGPIPE, SIG_DFL);
        static const char *const vars[] = {"GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE", "GIT_PREFIX"};
        for (int i = 0; i < LEN(vars); i++)
            unsetenv(vars[i]);
        /* It must not write into the repository, nor start a program that the
         * repository names. */
        if (chdir(dir) == 0)
            execlp("git", "git", "--no-optional-locks", "-c", "core.fsmonitor=false", "status", "--porcelain=v2",
                   "--branch", "-z", "--untracked-files=normal", "--ignore-submodules=dirty", "--", ".", (char *)NULL);
        _exit(127);
    }
    close(p[1]);
    if (pid < 0 || fcntl(p[0], F_SETFL, O_NONBLOCK) != 0 || !term_watch(p[0], readable, NULL)) {
        close(p[0]);
    } else {
        fd = p[0];
    }
    if (pid > 0) {
        ended = xrealloc(ended, (size_t)(nended + 1) * sizeof *ended);
        ended[nended++] = pid;
    }
}

static const Mark *find(const char *name)
{
    Mark key = {.name = (char *)(uintptr_t)name};
    return nmarks ? bsearch(&key, marks, (size_t)nmarks, sizeof *marks, by_name) : NULL;
}

char git_mark(const char *name, bool *staged)
{
    char up[PATH_SIZE], *s;
    const Mark *m = find(name);
    snprintf(up, sizeof up, "%s", name);
    while (!m && (s = strrchr(up, '/'))) { /* git does not list what is in an unknown folder */
        *s = 0;
        m = find(up);
        if (m && !m->whole)
            m = NULL;
    }
    *staged = m && m->staged;
    return m ? m->mark : 0;
}

bool git_changed(int i, const char **name)
{
    if (i >= nmarks)
        return false;
    *name = marks[i].listed ? marks[i].name : NULL;
    return true;
}

bool git_asking(void) { return fd >= 0 && !about[0]; }

/* ---- the next commit --------------------------------------------------- */

static int stage_fd = -1;
static pid_t stage_pid;
static char stage_said[400];
static void (*stage_finished)(bool, const char *);

static void stage_readable(void *ctx)
{
    char b[4096];
    size_t have = strlen(stage_said);
    (void)ctx;
    ssize_t n = read(stage_fd, b, sizeof b);
    if (n < 0 && (errno == EAGAIN || errno == EINTR))
        return;
    if (n > 0) {
        snprintf(stage_said + have, sizeof stage_said - have, "%.*s", (int)n, b);
        return;
    }
    term_unwatch(stage_fd);
    close(stage_fd);
    stage_fd = -1;
    int status = 0;
    while (waitpid(stage_pid, &status, 0) < 0 && errno == EINTR)
        ;
    stage_said[strcspn(stage_said, "\r\n")] = 0; /* the first line tells enough */
    stage_finished(WIFEXITED(status) && !WEXITSTATUS(status), stage_said);
}

bool git_stage(const char *dir, char *const *names, int n, bool in, void (*finished)(bool, const char *))
{
    if (stage_fd >= 0)
        return false;
    const char **argv = xcalloc((size_t)n + 8, sizeof *argv);
    int k = 0;
    argv[k++] = "git";
    argv[k++] = "--literal-pathspecs";
    argv[k++] = "-c";
    argv[k++] = "core.fsmonitor=false";
    argv[k++] = in ? "add" : "reset";
    argv[k++] = in ? "-A" : "-q";
    argv[k++] = "--";
    for (int i = 0; i < n; i++)
        argv[k++] = names[i];
    stage_said[0] = 0;
    stage_finished = finished;
    argv = xrealloc(argv, (size_t)(k + 1) * sizeof *argv);
    argv[k] = NULL;
    stage_fd = child_start(dir, argv, 2, &stage_pid);
    free(argv);
    if (stage_fd >= 0 && !term_watch(stage_fd, stage_readable, NULL)) {
        close(stage_fd);
        stage_fd = -1;
        child_left(stage_pid);
    }
    return stage_fd >= 0;
}

uint32_t git_state(void) { return state; }

const char *git_branch(void) { return branch; }
