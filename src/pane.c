#include "pane.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#include "picture.h"
#include "term.h"

int pane_history = 3000;
int pane_cell_w, pane_cell_h;

static pid_t *closed; /* still to be waited for */
static int nclosed;

void pane_flush(Pane *p)
{
    while (p->on && p->fd >= 0) {
        ssize_t r = write(p->fd, p->out, p->on);
        if (r <= 0)
            return; /* full: the rest goes later */
        memmove(p->out, p->out + r, p->on - (size_t)r);
        p->on -= (size_t)r;
    }
}

void pane_send(Pane *p, const char *s, size_t n)
{
    if (p->fd < 0 || !n)
        return;
    p->out = xrealloc(p->out, p->on + n);
    memcpy(p->out + p->on, s, n);
    p->on += n;
    if (p->home && !p->job && s[n - 1] == '\r') { /* the command may be over before it is seen */
        p->entered = true;
        p->entered_at = (int64_t)p->vt->pushed + p->vt->y + 1 + (int64_t)((size_t)p->vt->x + n - 1) / imax(p->vt->cols, 1);
        p->look_at = now_ms() + 300;
    }
    pane_flush(p);
}

static void to_program(void *ctx, const char *s, size_t n) { pane_send(ctx, s, n); }
static void to_clipboard(void *ctx, const char *s, size_t n) { (void)ctx; term_set_clipboard(s, n); }

static void hang_up(Pane *p)
{
    if (p->fd >= 0) {
        term_unwatch(p->fd);
        close(p->fd);
        p->fd = -1;
    }
}

static void readable(void *ctx)
{
    Pane *p = ctx;
    char buf[65536];
    p->changed = true;
    uint64_t t = now_ms();
    if (!p->writing_since || t - p->wrote > 3000)
        p->writing_since = t;
    p->wrote = t;
    /* A command gets the terminal a moment after its line has been written. */
    if (!p->look_at)
        p->look_at = p->home ? t + 300 : t;
    for (int round = 0; round < 8; round++) { /* the keyboard gets its turn too */
        ssize_t n = read(p->fd, buf, sizeof buf);
        if (n > 0) {
            vt_write(p->vt, buf, (size_t)n);
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EINTR))
            return;
        hang_up(p); /* EIO: nobody has the terminal open any more */
        return;
    }
}

const char *login_shell(void)
{
    const char *s = getenv("SHELL");
    return s && *s && access(s, X_OK) == 0 ? s : "/bin/sh";
}

static struct winsize window(int cols, int rows)
{
    return (struct winsize){(unsigned short)rows, (unsigned short)cols, (unsigned short)imin(cols * pane_cell_w, 65535),
                            (unsigned short)imin(rows * pane_cell_h, 65535)};
}

static void child(const char *command, const char *file, char *const *args, const char *dir, const char *slave)
{
    setsid();
    int s = open(slave, O_RDWR);
    if (s < 0)
        _exit(127);
    ioctl(s, TIOCSCTTY, 0);
    struct termios tio;
    if (tcgetattr(s, &tio) == 0) {
        tio.c_iflag |= IUTF8;
        tio.c_cc[VERASE] = 0x7f;
        tcsetattr(s, TCSANOW, &tio);
    }
    dup2(s, 0);
    dup2(s, 1);
    dup2(s, 2);
    long max = sysconf(_SC_OPEN_MAX);
    for (int fd = 3; fd < (max > 0 && max < 65536 ? max : 65536); fd++)
        close(fd);
    for (int sig = 1; sig < 65; sig++)
        signal(sig, SIG_DFL);
    sigset_t none;
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, NULL);

    setenv("TERM", "xterm-256color", 1);
    setenv("COLORTERM", "truecolor", 1);
    setenv("TERM_PROGRAM", "dcos", 1);
    setenv("DCOS", "1", 1); /* so that a dcos in it knows */
    char own[24];
    snprintf(own, sizeof own, "%d", (int)getpid());
    setenv("DCOS_PANE", own, 1); /* so that dcos --do in it can tell which program it is */
    /* bash tells how a command ended before it asks for the next one. Others may
     * do it by themselves: this is how terminals are told in general. */
    setenv("PROMPT_COMMAND", "printf '\\033]133;D;%s\\033\\\\' \"$?\"", 0);
    /* And this is written when a command has been read, before it is run. */
    setenv("PS0", "\033]133;C\007", 0);
    /* The terminal is dcos now, not the one that these tell about. */
    static const char *const outer[] = {"COLUMNS", "LINES", "TMUX", "TMUX_PANE", "STY", "WT_SESSION",
                                        "KITTY_WINDOW_ID", "VTE_VERSION", "TERM_PROGRAM_VERSION"};
    for (int i = 0; i < LEN(outer); i++)
        unsetenv(outer[i]);
    if (chdir(dir) != 0 && chdir("/") != 0)
        _exit(127);
    setenv("PWD", dir, 1);

    if (args) {
        int n = 0;
        while (args[n])
            n++;
        const char **argv = xcalloc((size_t)n + 5, sizeof *argv);
        argv[0] = "sh";
        argv[1] = "-c";
        argv[2] = command;
        argv[3] = "dcos";
        memcpy(argv + 4, args, (size_t)n * sizeof *argv);
        execv("/bin/sh", (char *const *)(uintptr_t)argv);
        dprintf(2, "%s\r\n", strerror(errno)); /* too many files for one command */
        _exit(127);
    }
    char line[PATH_SIZE + 100];
    snprintf(line, sizeof line, "%s \"$@\"", command);
    execl("/bin/sh", "sh", "-c", line, "dcos", file, (char *)NULL); /* file may be NULL: the end */
    _exit(127);
}

Pane *pane_open(const char *name, const char *command, const char *file, char *const *args, const char *dir, int cols, int rows)
{
    int m = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
    char slave[128];
    if (m < 0)
        return NULL;
    if (grantpt(m) != 0 || unlockpt(m) != 0 || ptsname_r(m, slave, sizeof slave) != 0) {
        close(m);
        return NULL;
    }
    struct winsize ws = window(imax(cols, 2), imax(rows, 1));
    ioctl(m, TIOCSWINSZ, &ws); /* not in the child: it could undo a later change */
    pid_t pid = fork();
    if (pid == 0)
        child(command, file, args, dir, slave);
    Pane *p = xcalloc(1, sizeof *p);
    p->cpu = -1;
    if (pid < 0 || fcntl(m, F_SETFL, O_NONBLOCK) != 0 || !term_watch(m, readable, p)) {
        int e = pid < 0 ? errno : EMFILE;
        close(m);
        free(p);
        if (pid > 0) {
            kill(pid, SIGHUP);
            closed = xrealloc(closed, (size_t)(nclosed + 1) * sizeof *closed);
            closed[nclosed++] = pid;
        }
        errno = e;
        return NULL;
    }
    snprintf(p->name, sizeof p->name, "%s", name);
    p->file = file ? xstrdup(file) : NULL;
    p->dir = xstrdup(dir);
    p->fd = m;
    p->pid = pid;
    p->vt = vt_new(cols, rows, pane_history);
    p->vt->cell_w = pane_cell_w;
    p->vt->cell_h = pane_cell_h;
    p->vt->reply = to_program;
    p->vt->clipboard = to_clipboard;
    p->vt->ctx = p;
    p->changed = true;
    return p;
}

void pane_size(Pane *p, int cols, int rows)
{
    cols = imax(cols, 2);
    rows = imax(rows, 1);
    bool same_cell = p->vt->cell_w == pane_cell_w && p->vt->cell_h == pane_cell_h;
    if (p->vt->cols == cols && p->vt->rows == rows && same_cell)
        return;
    p->vt->cell_w = pane_cell_w;
    p->vt->cell_h = pane_cell_h;
    if (!pane_cell_w)
        pic_drop(p->vt);
    vt_resize(p->vt, cols, rows);
    pic_fit(p->vt);
    struct winsize ws = window(cols, rows);
    if (p->fd >= 0)
        ioctl(p->fd, TIOCSWINSZ, &ws);
    p->changed = true;
}

bool pane_ended(Pane *p)
{
    if (!p->pid)
        return true;
    pid_t r = waitpid(p->pid, &p->status, WNOHANG);
    if (r == 0)
        return false;
    if (r < 0)
        p->status = 0;
    p->pid = 0;
    if (p->fd >= 0) /* the last words */
        readable(p);
    hang_up(p);
    if (p->vt->picture && p->vt->picture->alt) /* it did not tidy up */
        pic_drop(p->vt);
    return true;
}

/* Reads the name, parent and group of a process. */
static bool process(int pid, char name[32], int *parent, int *group)
{
    char path[64], b[512];
    snprintf(path, sizeof path, "/proc/%d/stat", pid);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t n = fd >= 0 ? read(fd, b, sizeof b - 1) : -1;
    if (fd >= 0)
        close(fd);
    if (n <= 0)
        return false;
    b[n] = 0;
    char *from = strchr(b, '('), *to = strrchr(b, ')'); /* the name may have them too */
    if (!from || !to || sscanf(to + 1, " %*c %d %d", parent, group) != 2)
        return false;
    *to = 0;
    snprintf(name, 32, "%s", from + 1);
    return true;
}

/* The name of the command: the first one of a pipe, or the last one, which is what
 * is seen of "ls | less". The first one may have ended already. */
static void name_job(Pane *p, bool last)
{
    char name[32], up[32];
    int parent, group, best = 0, g;
    if (!last && process(p->job, p->job_name, &parent, &group))
        return;
    DIR *d = opendir("/proc");
    for (struct dirent *e; d && (e = readdir(d));) {
        int pid = atoi(e->d_name);
        if (pid <= best || !process(pid, name, &parent, &group) || group != p->job)
            continue;
        int grand;
        if (process(parent, up, &grand, &g) && g == p->job)
            continue; /* started by the command and not by the shell */
        best = pid;
        snprintf(p->job_name, sizeof p->job_name, "%s", name);
    }
    if (d)
        closedir(d);
    if (!best && !last)
        snprintf(p->job_name, sizeof p->job_name, "The command");
}

/* Such a program has told the terminal so. */
bool pane_reads_keys(const Pane *p)
{
    struct termios tio;
    return p->vt->on_alt || (p->fd >= 0 && tcgetattr(p->fd, &tio) == 0 && !(tio.c_lflag & ICANON));
}

bool pane_job_ended(Pane *p)
{
    uint64_t t = now_ms();
    if (!p->look_at || t < p->look_at || p->fd < 0)
        return false;
    p->look_at = 0;
    pid_t fg = tcgetpgrp(p->fd);
    if (fg <= 0)
        return false;
    if (!p->home)
        p->home = fg;
    if (fg == p->home && !p->job) {
        p->tells |= p->vt->prompt_told;
    } else if (fg == p->home) {
        p->job = 0;
        p->job_took = t - p->job_since;
        p->job_status = p->tells && p->vt->prompt_told ? p->vt->prompt_status : -1;
        return true;
    } else if (fg != p->job) {
        p->job = fg;
        p->job_since = t;
        p->job_took = 0;
        p->vt->prompt_told = false; /* that was about the one before */
        p->takes_keys = false;
        name_job(p, false);
    }
    if (p->job) {
        bool before = p->takes_keys;
        p->takes_keys = pane_reads_keys(p);
        if (p->takes_keys && !before)
            name_job(p, true);
    }
    return false;
}

bool pane_idle(const Pane *p)
{
    return p->fd >= 0 && p->home && !p->vt->on_alt && tcgetpgrp(p->fd) == p->home;
}

bool pane_runs(const Pane *p, const char *name)
{
    char is[32];
    int parent, group;
    pid_t pid = p->fd >= 0 ? tcgetpgrp(p->fd) : 0;
    return pid > 0 && process(pid, is, &parent, &group) && strcmp(is, name) == 0;
}

/* A script is run as "/bin/sh /usr/bin/name", but was written as "name". Returns where that begins. */
static size_t script_at(char *s, size_t n, const char *name)
{
    size_t at = 0;
    for (int i = 0; i < 3 && at < n; i++, at += strlen(s + at) + 1) {
        const char *slash = strrchr(s + at, '/'), *base = slash ? slash + 1 : s + at;
        if (strncmp(base, name, 15) != 0) /* the system knows no more of it */
            continue;
        if (!i)
            return 0;
        size_t k = slash ? (size_t)(slash - (s + at)) : 0;
        for (const char *d = getenv("PATH"); d && *d && k;) {
            size_t len = strcspn(d, ":");
            if (len == k && strncmp(d, s + at, k) == 0)
                return at + k + 1; /* found by its name alone */
            d += len + (d[len] == ':');
        }
        return at;
    }
    return 0;
}

char *pane_command(const Pane *p, size_t *size)
{
    char name[32], other[32], path[64];
    int parent = 0, group, up, g, same = 0;
    pid_t pid = p->fd >= 0 && p->home ? tcgetpgrp(p->fd) : 0;
    if (pid <= 0 || pid == p->home || !process(pid, name, &parent, &group))
        return NULL;
    for (int i = 0; parent != p->home; i++) { /* it may have been started in another shell or by a program */
        pid = parent;
        if (i == 50 || pid <= 1 || !process(pid, name, &parent, &group))
            return NULL;
    }
    DIR *d = opendir("/proc");
    for (struct dirent *e; d && (e = readdir(d));)
        same += atoi(e->d_name) > 0 && process(atoi(e->d_name), other, &up, &g) && up == p->home && g == group;
    if (d)
        closedir(d);
    if (same != 1)
        return NULL;
    snprintf(path, sizeof path, "/proc/%d/cmdline", (int)pid);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return NULL;
    enum { MOST = 1000 };
    char *s = xmalloc(MOST + 1);
    ssize_t n = read(fd, s, MOST + 1);
    close(fd);
    if (n <= 1 || n > MOST || s[n - 1] || !s[0] || s[0] == '-') {
        free(s);
        return NULL;
    }
    size_t at = script_at(s, (size_t)n, name);
    *size = (size_t)n - at;
    memmove(s, s + at, *size);
    return s;
}

void pane_dir(const Pane *p, char *out, size_t size)
{
    char path[64];
    snprintf(path, sizeof path, "/proc/%d/cwd", (int)(p->home ? p->home : p->pid));
    ssize_t n = p->pid ? readlink(path, out, size - 1) : -1;
    if (n > 0 && out[0] == '/')
        out[n] = 0;
    else
        snprintf(out, size, "%s", p->dir);
}

void pane_close(Pane *p)
{
    if (p->pid) {
        pid_t fg = p->fd >= 0 ? tcgetpgrp(p->fd) : -1;
        if (fg > 0 && fg != p->pid)
            kill(-fg, SIGHUP);
        kill(-p->pid, SIGHUP);
        kill(-p->pid, SIGCONT); /* a stopped program has to wake up to hear it */
        closed = xrealloc(closed, (size_t)(nclosed + 1) * sizeof *closed);
        closed[nclosed++] = p->pid;
    }
    hang_up(p);
    vt_free(p->vt);
    free(p->out);
    free(p->file);
    free(p->dir);
    free(p->was_in);
    free(p->later);
    free(p);
}

void panes_reap(void)
{
    for (int i = 0; i < nclosed; i++)
        if (waitpid(closed[i], NULL, WNOHANG) != 0)
            closed[i--] = closed[--nclosed];
}

/* ---- to another version of dcos ---------------------------------------- */

#define KEPT(kind, m) MEMBER("pane.", Pane, kind, m)
static const Member kept[] = {
    KEPT(M_CHARS, name), KEPT(M_CHARS, label), KEPT(M_STRING, later), KEPT(M_STRING, file), KEPT(M_STRING, dir), KEPT(M_YES, plain),
    KEPT(M_YES, once), KEPT(M_YES, told), KEPT(M_INT, fd), KEPT(M_INT, pid), KEPT(M_INT, status), KEPT(M_INT, view), KEPT(M_LONG, seen),
    KEPT(M_UINT, block), KEPT(M_STRING, was_in), KEPT(M_LONG, wrote), KEPT(M_LONG, writing_since), KEPT(M_LONG, look_at),
    KEPT(M_YES, entered), KEPT(M_INT, home), KEPT(M_INT, job), KEPT(M_LONG, job_since), KEPT(M_CHARS, job_name), KEPT(M_YES, takes_keys),
    KEPT(M_YES, tells), KEPT(M_INT, job_status), KEPT(M_LONG, job_took), KEPT(M_REAL, used), KEPT(M_INT, cpu), KEPT(M_YES, used_known),
};

void pane_save(const Pane *p, State *s)
{
    state_num(s, "pane.new", 1);
    state_members(s, p, kept, LEN(kept));
    state_num(s, "pane.note", p->note);
    state_data(s, "pane.out", p->out, p->on);
    vt_save(p->vt, s);
}

Pane *pane_empty(void)
{
    Pane *p = xcalloc(1, sizeof *p);
    p->fd = p->cpu = p->job_status = -1;
    return p;
}

bool pane_load(Pane *p, VtLoad *vt, const Field *f)
{
    if (strncmp(f->key, "vt.", 3) == 0)
        return vt_load(vt, f);
    if (field_member(f, p, kept, LEN(kept)))
        return true;
    if (field_is(f, "pane.note"))
        p->note = f->num >= NOTE_NONE && f->num <= NOTE_ENDED ? (Note)f->num : NOTE_NONE;
    if (field_is(f, "pane.out") && f->n) {
        p->out = xrealloc(p->out, f->n);
        memcpy(p->out, f->data, p->on = f->n);
    }
    return true;
}

bool pane_loaded(Pane *p, VtLoad *vt)
{
    if (!vt_loaded(vt) || !p->name[0])
        return false;
    p->vt = vt->vt;
    p->vt->cell_w = pane_cell_w;
    p->vt->cell_h = pane_cell_h;
    p->vt->reply = to_program;
    p->vt->clipboard = to_clipboard;
    p->vt->ctx = p;
    if (!p->dir)
        p->dir = xstrdup("/");
    p->view = iclamp(p->view, 0, vt_history(p->vt));
    p->changed = true;
    return true;
}

bool pane_go_on(Pane *p) { return p->fd < 0 || term_watch(p->fd, readable, p); }

void panes_adopt(Pane *const *known, int n, const pid_t *others, int nothers)
{
    char path[64], b[4096];
    snprintf(path, sizeof path, "/proc/self/task/%d/children", (int)getpid());
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t got = fd >= 0 ? read(fd, b, sizeof b - 1) : -1;
    if (fd >= 0)
        close(fd);
    if (got <= 0)
        return;
    b[got] = 0;
    for (char *s = b, *end; ; s = end) {
        long pid = strtol(s, &end, 10);
        if (end == s)
            break;
        bool mine = pid <= 0;
        for (int i = 0; i < n; i++)
            mine |= known[i]->pid == pid;
        for (int i = 0; i < nothers; i++)
            mine |= others[i] == pid;
        if (mine)
            continue;
        closed = xrealloc(closed, (size_t)(nclosed + 1) * sizeof *closed);
        closed[nclosed++] = (pid_t)pid;
    }
}
