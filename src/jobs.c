#include "jobs.h"

#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <dirent.h>
#include <unistd.h>

#include "term.h"

/* ---- in the process that does the work --------------------------------- */

enum { R_DONE, R_FAILED, R_BYTES };
typedef struct {
    int what, item;
    uint64_t bytes;
    int len; /* of the text that follows */
} Report;

static int report_fd;
static volatile sig_atomic_t stop;
static uint64_t copied, told;
static int item_now;
static char why[700]; /* what went wrong */

static void on_stop(int sig) { (void)sig; stop = 1; }

static void report(int what, uint64_t bytes, const char *text)
{
    char buf[sizeof(Report) + PATH_SIZE + 800];
    Report r = {what, item_now, bytes, (int)strnlen(text, PATH_SIZE + 700)};
    memcpy(buf, &r, sizeof r);
    memcpy(buf + sizeof r, text, (size_t)r.len);
    size_t n = sizeof r + (size_t)r.len, at = 0;
    while (at < n) {
        ssize_t w = write(report_fd, buf + at, n - at);
        if (w > 0)
            at += (size_t)w;
        else if (errno != EINTR)
            _exit(1);
    }
}

static bool fail(const char *path, const char *text)
{
    if (!why[0])
        snprintf(why, sizeof why, "%.300s: %s", path_base(path), stop ? "stopped" : text);
    return false;
}

static bool fail_errno(const char *path) { return fail(path, strerror(errno)); }

int rename_new(const char *from, const char *to)
{
#ifdef SYS_renameat2
    if (syscall(SYS_renameat2, AT_FDCWD, from, AT_FDCWD, to, 1 /* RENAME_NOREPLACE */) == 0)
        return 0;
    if (errno != EINVAL && errno != ENOSYS)
        return -1;
#endif
    /* Some file systems do not have it: look first. */
    struct stat a, b;
    if (lstat(to, &b) == 0) {
        /* Another case of the same name, where the case does not matter. */
        if (lstat(from, &a) != 0 || a.st_dev != b.st_dev || a.st_ino != b.st_ino
            || strcasecmp(from, to) != 0 || strcmp(from, to) == 0) {
            errno = EEXIST;
            return -1;
        }
    } else if (errno != ENOENT) {
        return -1;
    }
    return rename(from, to);
}

static int remove_one(const char *path, const struct stat *st, int flag, struct FTW *ftw)
{
    (void)st, (void)ftw;
    return flag == FTW_DP || flag == FTW_D || flag == FTW_DNR ? rmdir(path) : unlink(path);
}

/* For our own unfinished copies, and the originals of a finished move. */
static bool remove_tree(const char *path)
{
    return nftw(path, remove_one, 32, FTW_DEPTH | FTW_PHYS | FTW_MOUNT) == 0;
}

static bool copy_data(int in, int out, const char *from)
{
    static char buf[1 << 18];
    for (;;) {
        if (stop)
            return fail(from, "stopped");
        ssize_t n = read(in, buf, sizeof buf);
        if (n == 0)
            return true;
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return fail_errno(from);
        }
        for (ssize_t at = 0; at < n;) {
            ssize_t w = write(out, buf + at, (size_t)(n - at));
            if (w > 0)
                at += w;
            else if (errno != EINTR)
                return fail_errno(from);
        }
        copied += (uint64_t)n;
        if (copied - told > 8 << 20)
            report(R_BYTES, told = copied, "");
    }
}

static bool copy_tree(const char *from, const char *to);

static bool copy_file(const char *from, const char *to)
{
    int in = open(from, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    struct stat st;
    if (in < 0)
        return fail_errno(from);
    if (fstat(in, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(in);
        return fail(from, "is not a regular file any more");
    }
    int out = open(to, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (out < 0) {
        fail_errno(from);
        close(in);
        return false;
    }
    bool ok = copy_data(in, out, from);
    close(in);
    /* A file system without modes or times is no reason to fail. */
    int r = fchmod(out, st.st_mode & 0777);
    r |= futimens(out, (struct timespec[2]){st.st_atim, st.st_mtim});
    (void)r;
    if (close(out) != 0 && ok)
        ok = fail_errno(from);
    return ok;
}

static bool copy_link(const char *from, const char *to)
{
    char t[PATH_SIZE];
    ssize_t n = readlink(from, t, sizeof t - 1);
    if (n < 0)
        return fail_errno(from);
    t[n] = 0;
    return symlink(t, to) == 0 || fail_errno(from);
}

static bool copy_dir(const char *from, const char *to, const struct stat *st)
{
    DIR *d = opendir(from);
    if (!d)
        return fail_errno(from);
    bool ok = mkdir(to, 0700) == 0 || fail_errno(from);
    struct dirent *e;
    while (ok && (errno = 0, e = readdir(d))) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
            continue;
        char *a = xmalloc(PATH_SIZE), *b = xmalloc(PATH_SIZE); /* not on the stack: this goes deep */
        ok = path_join(a, PATH_SIZE, from, e->d_name) && path_join(b, PATH_SIZE, to, e->d_name);
        ok = ok ? copy_tree(a, b) : fail(from, "the path is too long");
        free(a);
        free(b);
    }
    if (ok && errno)
        ok = fail_errno(from);
    closedir(d);
    int r = chmod(to, st->st_mode & 0777);
    r |= utimensat(AT_FDCWD, to, (struct timespec[2]){st->st_atim, st->st_mtim}, 0);
    (void)r;
    return ok;
}

static bool copy_tree(const char *from, const char *to)
{
    struct stat st;
    if (stop)
        return fail(from, "stopped");
    if (lstat(from, &st) != 0)
        return fail_errno(from);
    if (S_ISLNK(st.st_mode))
        return copy_link(from, to);
    if (S_ISDIR(st.st_mode))
        return copy_dir(from, to, &st);
    if (S_ISREG(st.st_mode))
        return copy_file(from, to);
    return fail(from, "is a device, a socket or a pipe, which are not copied");
}

static bool parent_of(char *out, size_t size, const char *path)
{
    if (!fmt(out, size, "%s", path))
        return false;
    char *s = strrchr(out, '/');
    if (!s)
        return false;
    s[s == out ? 1 : 0] = 0;
    return true;
}

/* Gives "name (k).ext". What a folder has after a dot is not an extension. */
static bool numbered(char *out, size_t size, const char *path, int k, bool dir)
{
    const char *name = path_base(path), *ext = path_ext(name);
    int whole = (int)strlen(path), stem = *ext && !dir ? whole - (int)strlen(ext) - 1 : whole;
    return fmt(out, size, "%.*s (%d)%s", stem, path, k, path + stem);
}

/* Renames to the path in to, or if that is taken, to a free name like it. */
static bool place(const char *from, char *to, size_t size, bool exact)
{
    char first[PATH_SIZE];
    struct stat st;
    bool dir = lstat(from, &st) == 0 && S_ISDIR(st.st_mode);
    snprintf(first, sizeof first, "%s", to);
    for (int k = 2; rename_new(from, to) != 0; k++) {
        if (errno != EEXIST || exact || k > 9999)
            return false;
        if (!numbered(to, size, first, k, dir)) {
            errno = ENAMETOOLONG;
            return false;
        }
    }
    return true;
}

static bool inside(const char *from, const char *dir)
{
    char *a = realpath(from, NULL), *b = realpath(dir, NULL);
    size_t n = a ? strlen(a) : 0;
    struct stat st;
    bool in = a && b && lstat(from, &st) == 0 && S_ISDIR(st.st_mode) && strncmp(a, b, n) == 0
              && (b[n] == '/' || !b[n] || n == 1);
    free(a);
    free(b);
    return in;
}

/* The copy gets its name when it is complete, so a half one is never taken for
 * a whole. */
static bool copy_to(const char *from, char *to, size_t size, bool exact)
{
    char dir[PATH_SIZE], part[PATH_SIZE], name[64];
    if (!parent_of(dir, sizeof dir, to))
        return fail(from, "the path is too long");
    if (inside(from, dir))
        return fail(from, "a folder cannot go into itself");
    snprintf(name, sizeof name, ".dcos-%d-%d.part", (int)getpid(), item_now);
    if (!path_join(part, sizeof part, dir, name))
        return fail(from, "the path is too long");
    struct stat st;
    if (lstat(part, &st) == 0)
        return fail(from, "there is an old unfinished copy in the way");
    bool ok = copy_tree(from, part);
    if (ok && !place(part, to, size, exact))
        ok = fail_errno(from);
    if (!ok)
        remove_tree(part);
    return ok;
}

static bool move_to(const char *from, char *to, size_t size, bool exact)
{
    if (place(from, to, size, exact))
        return true;
    if (errno == EINVAL)
        return fail(from, "a folder cannot go into itself");
    if (errno != EXDEV)
        return fail_errno(from);
    if (!copy_to(from, to, size, exact)) /* to another disk */
        return false;
    if (!remove_tree(from)) {
        snprintf(why, sizeof why, "%.300s: copied, but the original could not be removed: %s", path_base(from),
                 strerror(errno));
        return false;
    }
    return true;
}

/* ---- the trash, as freedesktop.org has it ------------------------------ */

static bool own_dir(const char *path)
{
    struct stat st;
    if (mkdir(path, 0700) != 0 && errno != EEXIST)
        return false;
    if (lstat(path, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid()) {
        errno = EPERM;
        return false;
    }
    return true;
}

/* The trash of the disk that the file is on; top is where that disk begins, or
 * "" for the one in the home directory. */
static bool find_trash(const char *from, char *trash, size_t size, char *top, size_t topsize)
{
    struct stat st, at;
    char base[PATH_SIZE], sub[PATH_SIZE];
    const char *x = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
    top[0] = 0;
    if (lstat(from, &st) != 0)
        return false;
    bool ok = x && *x == '/' ? fmt(base, sizeof base, "%s", x)
            : home && *home ? fmt(base, sizeof base, "%s/.local/share", home) : false;
    if (ok && make_dirs(base) && stat(base, &at) == 0 && at.st_dev == st.st_dev) {
        fmt(trash, size, "%s/Trash", base);
    } else {
        char dir[PATH_SIZE], up[PATH_SIZE];
        if (!parent_of(dir, sizeof dir, from))
            return false;
        char *real = realpath(dir, NULL);
        if (!real)
            return false;
        snprintf(dir, sizeof dir, "%s", real);
        free(real);
        while (strcmp(dir, "/") != 0 && parent_of(up, sizeof up, dir) && stat(up, &at) == 0
               && at.st_dev == st.st_dev)
            snprintf(dir, sizeof dir, "%s", up);
        fmt(top, topsize, "%s", dir);
        fmt(trash, size, "%s%s.Trash-%u", dir, strcmp(dir, "/") ? "/" : "", (unsigned)getuid());
    }
    if (!own_dir(trash))
        return false;
    path_join(sub, sizeof sub, trash, "files");
    if (!own_dir(sub))
        return false;
    path_join(sub, sizeof sub, trash, "info");
    return own_dir(sub);
}

static bool trash_one(const char *from, char *to, size_t size)
{
    char trash[PATH_SIZE], top[PATH_SIZE], info[PATH_SIZE], when[32];
    if (!find_trash(from, trash, sizeof trash, top, sizeof top)) {
        char text[200];
        snprintf(text, sizeof text, "there is no trash for this disk (%s), so nothing was done", strerror(errno));
        return fail(from, text);
    }
    if (inside(from, trash))
        return fail(from, "the trash is in it");
    time_t t = time(NULL);
    struct tm tm;
    strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%S", localtime_r(&t, &tm));
    for (int k = 1; k < 10000; k++) {
        const char *name = path_base(from);
        bool ok = k == 1 ? fmt(to, size, "%s/files/%s", trash, name)
                         : fmt(to, size, "%s/files/%.200s.%d", trash, name, k);
        ok = ok && fmt(info, sizeof info, "%s/info/%s.trashinfo", trash, path_base(to));
        if (!ok)
            return fail(from, "the path is too long");
        int fd = open(info, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd < 0 && errno == EEXIST)
            continue;
        if (fd < 0)
            return fail_errno(from);
        FILE *f = fdopen(fd, "w");
        if (!f) {
            close(fd);
            return fail_errno(from);
        }
        fputs("[Trash Info]\nPath=", f);
        size_t skip = 0; /* on other disks the path is counted from the top */
        char dir[PATH_SIZE], full[PATH_SIZE];
        char *real = parent_of(dir, sizeof dir, from) ? realpath(dir, NULL) : NULL;
        ok = real && path_join(full, sizeof full, real, name);
        free(real);
        if (ok && top[0])
            skip = strlen(top) + (strcmp(top, "/") != 0);
        for (const char *p = ok ? full + skip : from; *p; p++) {
            unsigned char c = (unsigned char)*p;
            if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || strchr("-_.~/", c))
                fputc(c, f);
            else
                fprintf(f, "%%%02X", c);
        }
        fprintf(f, "\nDeletionDate=%s\n", when);
        if (fclose(f) != 0) {
            fail_errno(from);
            unlink(info);
            return false;
        }
        if (rename_new(from, to) == 0)
            return true;
        int e = errno;
        unlink(info);
        errno = e;
        if (e != EEXIST)
            return fail_errno(from);
    }
    return fail(from, "the trash is full of that name");
}

static bool untrash_one(const char *from, char *to, size_t size)
{
    char info[PATH_SIZE], dir[PATH_SIZE], top[PATH_SIZE];
    if (!move_to(from, to, size, true))
        return false;
    if (parent_of(dir, sizeof dir, from) && parent_of(top, sizeof top, dir)
        && fmt(info, sizeof info, "%s/info/%s.trashinfo", top, path_base(from)))
        unlink(info);
    return true;
}

static void work(const Job *j)
{
    struct sigaction sa = {.sa_handler = on_stop};
    for (int sig = 1; sig < 65; sig++)
        signal(sig, SIG_DFL);
    signal(SIGINT, SIG_IGN);
    signal(SIGPIPE, SIG_IGN);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    for (item_now = 0; item_now < j->n && !stop; item_now++) {
        const JobItem *it = &j->items[item_now];
        char to[PATH_SIZE] = "";
        why[0] = 0;
        bool ok = it->to ? fmt(to, sizeof to, "%s", it->to)
                : j->dest ? path_join(to, sizeof to, j->dest, path_base(it->from)) : true;
        if (!ok)
            fail(it->from, "the path is too long");
        else
            switch (j->kind) {
            case J_COPY: ok = copy_to(it->from, to, sizeof to, false); break;
            case J_MOVE: ok = move_to(it->from, to, sizeof to, false); break;
            case J_TRASH: ok = trash_one(it->from, to, sizeof to); break;
            case J_BACK: ok = move_to(it->from, to, sizeof to, true); break;
            case J_UNTRASH: ok = untrash_one(it->from, to, sizeof to); break;
            case J_RMDIR: ok = rmdir(it->from) == 0 || fail_errno(it->from); break;
            }
        report(ok ? R_DONE : R_FAILED, copied, ok ? to : why);
    }
    _exit(0);
}

/* ---- in dcos ----------------------------------------------------------- */

static Job *job;
static pid_t worker;
static int from_worker = -1;
static char *in;
static size_t in_len, in_cap;
static void (*when_finished)(Job *);

static void take_reports(void)
{
    size_t at = 0;
    Report r;
    while (in_len - at >= sizeof r) {
        memcpy(&r, in + at, sizeof r);
        if (r.len < 0 || r.item < 0 || r.item >= job->n || in_len - at - sizeof r < (size_t)r.len)
            break;
        const char *text = in + at + sizeof r;
        JobItem *it = &job->items[r.item];
        job->bytes = r.bytes;
        if (r.what == R_DONE) {
            job->done++;
            it->done = true;
            free(it->to);
            it->to = xmalloc((size_t)r.len + 1);
            memcpy(it->to, text, (size_t)r.len);
            it->to[r.len] = 0;
        } else if (r.what == R_FAILED) {
            if (!job->failed++)
                snprintf(job->error, sizeof job->error, "%.*s", r.len, text);
        }
        at += sizeof r + (size_t)r.len;
    }
    memmove(in, in + at, in_len - at);
    in_len -= at;
}

static void readable(void *ctx)
{
    (void)ctx;
    if (in_len + 65536 > in_cap)
        in = xrealloc(in, in_cap = (in_len + 65536) * 2);
    ssize_t n = read(from_worker, in + in_len, 65536);
    if (n > 0) {
        in_len += (size_t)n;
        take_reports();
        return;
    }
    if (n < 0 && (errno == EINTR || errno == EAGAIN))
        return;
    term_unwatch(from_worker);
    close(from_worker);
    from_worker = -1;
    int status = 0;
    while (waitpid(worker, &status, 0) < 0 && errno == EINTR)
        ;
    if (!(WIFEXITED(status) && WEXITSTATUS(status) == 0) && !job->failed++)
        snprintf(job->error, sizeof job->error, "the work ended unexpectedly");
    Job *j = job;
    job = NULL;
    worker = 0;
    in_len = 0;
    when_finished(j);
}

void job_free(Job *j)
{
    for (int i = 0; i < j->n; i++) {
        free(j->items[i].from);
        free(j->items[i].to);
    }
    free(j->items);
    free(j->dest);
    free(j);
}

bool job_start(JobKind kind, const char *dest, JobItem *items, int n, void (*finished)(Job *))
{
    Job *j = xcalloc(1, sizeof *j);
    *j = (Job){.kind = kind, .dest = dest ? xstrdup(dest) : NULL, .items = items, .n = n};
    int p[2];
    if (job || pipe2(p, O_CLOEXEC) != 0) {
        job_free(j);
        return false;
    }
    worker = fork();
    if (worker == 0) {
        close(p[0]);
        report_fd = p[1];
        work(j);
    }
    close(p[1]);
    if (worker < 0 || !term_watch(p[0], readable, NULL)) {
        close(p[0]);
        if (worker > 0) {
            kill(worker, SIGTERM);
            waitpid(worker, NULL, 0);
        }
        job_free(j);
        return false;
    }
    from_worker = p[0];
    when_finished = finished;
    job = j;
    return true;
}

const Job *job_running(void) { return job; }

void job_stop(void)
{
    if (job) {
        job->stopped = true;
        kill(worker, SIGTERM);
    }
}

void job_wait(void)
{
    while (job)
        readable(NULL);
}
