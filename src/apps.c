#include "apps.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <unistd.h>

App *apps;
int napps;
char apps_problem[200];

static const struct { const char *name, *files, *about; } family[] = {
    {"dcedit", "text", "Text editor"},
    {"dcnotes", "md markdown", "Markdown notes"},
    {"dcboard", "", "Task board with a clock"},
    {"dczen", "", "Focus timer"},
    {"dcjson", "json jsonl ndjson geojson", "JSON viewer"},
    {"dcamp", "mp3 opus ogg oga flac wav aif aiff m3u m3u8 pls", "Music player"},
    {"dctop", "", "Processes, with a memory"},
    {"dcmon", "", "System monitor"},
    {"dcprobe", "pcap pcapng", "Network conversations"},
    {"dcdocker", "", "Docker containers"},
    {"dcrss", "", "News feeds"},
    {"dcfolio", "", "Cryptocurrency prices"},
    {"dcwar", "", "The war in Ukraine in numbers"},
    {"dcsaver", "", "Screensaver"},
};

static App *add_app(const char *name)
{
    apps = xrealloc(apps, (size_t)(napps + 1) * sizeof *apps);
    App *a = &apps[napps++];
    memset(a, 0, sizeof *a);
    snprintf(a->name, sizeof a->name, "%s", name);
    snprintf(a->command, sizeof a->command, "%s", name);
    return a;
}

App *app_named(const char *name)
{
    for (int i = 0; i < napps; i++)
        if (strcmp(apps[i].name, name) == 0)
            return &apps[i];
    return NULL;
}

/* ---- root -------------------------------------------------------------- */

bool app_needs_root(const App *a)
{
    struct stat st;
    /* With a command of the user's own it is started as that says. */
    if (!a->dc || strcmp(a->name, "dcprobe") != 0 || !a->path[0] || geteuid() == 0)
        return false;
    return stat(a->path, &st) == 0 && !(st.st_mode & S_ISUID) && getxattr(a->path, "security.capability", NULL, 0) <= 0;
}

bool app_as_root(const App *a, char *out, size_t size, const char **with)
{
    static const char *const ways[] = {"sudo", "doas", "su"};
    char where[PATH_SIZE];
    if (strpbrk(a->path, "'\"\\$`")) /* it goes through one shell, or with su two */
        return false;
    for (int i = 0; i < LEN(ways); i++) {
        if (!in_path(ways[i], where, sizeof where))
            continue;
        *with = ways[i];
        /* The whole path, as root has other folders in $PATH. The colors are told
         * because sudo does not pass $COLORTERM on. */
        return i < 2 ? fmt(out, size, "%s '%s' --colors 24bit", ways[i], a->path)
                     : fmt(out, size, "su root -c \"'%s' --colors 24bit\"", a->path);
    }
    return false;
}

/* ---- the user's list --------------------------------------------------- */

void apps_file(char *out, size_t size) { user_file(out, size, "XDG_CONFIG_HOME", ".config", "apps"); }

static void problem(int line, const char *what)
{
    if (!apps_problem[0])
        snprintf(apps_problem, sizeof apps_problem, "~/.config/dcos/apps, line %d: %s", line, what);
}

static void read_user(void)
{
    char path[PATH_SIZE], line[1024];
    apps_file(path, sizeof path);
    FILE *f = path[0] ? fopen(path, "r") : NULL;
    if (!f)
        return;
    int now = -1; /* the section, by number: the array moves when it grows */
    for (int n = 1; fgets(line, sizeof line, f); n++) {
        char *s = trim(line);
        if (!*s || *s == '#')
            continue;
        if (*s == '[') {
            char *end = strchr(s, ']');
            now = -1;
            if (!end || end == s + 1 || end - s > 31) {
                problem(n, "a name of 1-30 letters in [ ] is expected");
                continue;
            }
            *end = 0;
            App *a = app_named(s + 1);
            now = (int)((a ? a : add_app(s + 1)) - apps);
            continue;
        }
        char *eq = strchr(s, '=');
        if (!eq || now < 0) {
            problem(n, now < 0 ? "a [name] has to come first" : "KEY = VALUE is expected");
            continue;
        }
        *eq = 0;
        char *key = trim(s), *val = trim(eq + 1);
        App *a = &apps[now];
        bool ok = true;
        if (strcmp(key, "command") == 0)
            ok = *val && fmt(a->command, sizeof a->command, "%s", val);
        else if (strcmp(key, "files") == 0)
            ok = fmt(a->files, sizeof a->files, "%s", val);
        else if (strcmp(key, "about") == 0)
            snprintf(a->about, sizeof a->about, "%s", val);
        else
            problem(n, "the keys are command, files and about");
        if (!ok)
            problem(n, "the value is empty or too long");
    }
    fclose(f);
}

/* ---- what is installed ------------------------------------------------- */

static bool executable(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode) && access(p, X_OK) == 0;
}

/* The folders of $PATH, open during a search. In WSL many of them are on the
 * Windows side, where walking the whole path for every program takes long. */
static struct { int fd; char name[PATH_SIZE]; } *dirs;
static int ndirs;

static void open_dirs(void)
{
    const char *p = getenv("PATH");
    if (!p || !*p)
        p = "/usr/local/bin:/usr/bin:/bin";
    for (;; p++) {
        size_t n = strcspn(p, ":");
        dirs = xrealloc(dirs, (size_t)(ndirs + 1) * sizeof *dirs);
        /* An empty part would mean the current directory, which is not asked. */
        if (n && *p == '/' && fmt(dirs[ndirs].name, sizeof dirs[ndirs].name, "%.*s", (int)n, p)) {
            dirs[ndirs].fd = open(dirs[ndirs].name, O_PATH | O_DIRECTORY | O_CLOEXEC);
            ndirs += dirs[ndirs].fd >= 0;
        }
        p += n;
        if (!*p)
            break;
    }
}

static void close_dirs(void)
{
    for (int i = 0; i < ndirs; i++)
        close(dirs[i].fd);
    free(dirs);
    dirs = NULL;
    ndirs = 0;
}

bool in_path(const char *program, char *out, size_t size)
{
    if (strchr(program, '/'))
        return executable(program) && fmt(out, size, "%s", program);
    bool mine = !dirs, ok = false;
    if (mine)
        open_dirs();
    for (int i = 0; i < ndirs && !ok; i++) {
        struct stat st;
        ok = fstatat(dirs[i].fd, program, &st, 0) == 0 && S_ISREG(st.st_mode)
             && faccessat(dirs[i].fd, program, X_OK, 0) == 0 && path_join(out, size, dirs[i].name, program);
    }
    if (mine)
        close_dirs();
    if (!ok)
        out[0] = 0;
    return ok;
}

static bool find_command(const char *command, char *out, size_t size)
{
    char cmd[512];
    snprintf(cmd, sizeof cmd, "%s", command);
    cmd[strcspn(cmd, " \t")] = 0;
    if (strpbrk(cmd, "='\"$`(){};&|<>~\\")) /* more than a name: let the shell see to it */
        return fmt(out, size, "%s", cmd);
    return in_path(cmd, out, size);
}

static void locate(App *a) { find_command(a->command, a->path, sizeof a->path); }

bool app_there(const char *command)
{
    char where[PATH_SIZE];
    return find_command(command, where, sizeof where);
}

typedef struct {
    pid_t pid;
    int fd;
    char buf[256];
    size_t n;
} Ask;

static void ask(Ask *q, const char *path)
{
    int p[2];
    q->pid = 0;
    q->fd = -1;
    q->n = 0;
    if (pipe2(p, O_CLOEXEC) != 0)
        return;
    q->pid = fork();
    if (q->pid == 0) {
        int null = open("/dev/null", O_RDWR);
        setsid(); /* without the terminal, so it cannot draw on it */
        dup2(null, 0);
        dup2(p[1], 1);
        dup2(null, 2);
        execl(path, path, "--version", (char *)NULL);
        _exit(127);
    }
    close(p[1]);
    if (q->pid < 0) {
        q->pid = 0;
        close(p[0]);
        return;
    }
    q->fd = p[0];
}

/* The first word that begins with a number: "dctop 1.0.0" gives 1.0.0. */
static void version_of(char *out, size_t size, char *text)
{
    text[strcspn(text, "\r\n")] = 0;
    for (char *w = strtok(text, " \t"); w; w = strtok(NULL, " \t")) {
        if (*w == 'v')
            w++;
        if (*w >= '0' && *w <= '9') {
            w[strspn(w, "0123456789abcdefghijklmnopqrstuvwxyz.-+_")] = 0;
            snprintf(out, size, "%s", w);
            return;
        }
    }
}

/* Reads the answers of all at once, and waits a second at most. */
static void hear(Ask *q, int count)
{
    struct pollfd *p = xcalloc((size_t)count, sizeof *p);
    int left = 0;
    for (int i = 0; i < count; i++)
        left += q[i].fd >= 0;
    uint64_t end = now_ms() + 1000;
    while (left) {
        uint64_t t = now_ms();
        for (int i = 0; i < count; i++)
            p[i] = (struct pollfd){q[i].fd, POLLIN, 0};
        if (t >= end || (poll(p, (nfds_t)count, (int)(end - t)) < 0 && errno != EINTR))
            break;
        for (int i = 0; i < count; i++) {
            if (q[i].fd < 0 || !p[i].revents)
                continue;
            ssize_t n = read(q[i].fd, q[i].buf + q[i].n, sizeof q[i].buf - 1 - q[i].n);
            if (n > 0)
                q[i].n += (size_t)n;
            if (n <= 0 || q[i].n == sizeof q[i].buf - 1) {
                close(q[i].fd);
                q[i].fd = -1;
                left--;
            }
        }
    }
    for (int i = 0; i < count; i++) {
        if (q[i].fd >= 0)
            close(q[i].fd);
        if (!q[i].pid)
            continue;
        int status = 0;
        /* It has said what it had to say, or its time is up. */
        kill(-q[i].pid, SIGKILL);
        kill(q[i].pid, SIGKILL);
        while (waitpid(q[i].pid, &status, 0) < 0 && errno == EINTR)
            ;
        q[i].buf[q[i].n] = 0;
    }
    free(p);
}

static void ask_versions(const bool *wanted)
{
    Ask *q = xcalloc((size_t)napps, sizeof *q);
    for (int i = 0; i < napps; i++) {
        q[i].fd = -1;
        if (wanted[i])
            ask(&q[i], apps[i].path);
    }
    hear(q, napps);
    for (int i = 0; i < napps; i++)
        if (q[i].pid)
            version_of(apps[i].version, sizeof apps[i].version, q[i].buf);
    free(q);
}

void version_ask(const char *path, char *out, size_t size)
{
    Ask q;
    out[0] = 0;
    ask(&q, path);
    hear(&q, 1);
    if (q.pid)
        version_of(out, size, q.buf);
}

/* The programs of the last time are in a file, so that they are asked for their
 * version only when they have changed. */
static bool remember(void)
{
    char path[PATH_SIZE], line[PATH_SIZE + 200], part[PATH_SIZE + 8];
    bool first = true, changed = false;
    bool *want = xcalloc((size_t)napps, sizeof *want);
    user_file(path, sizeof path, "XDG_CACHE_HOME", ".cache", "programs");

    struct stat *st = xcalloc((size_t)napps, sizeof *st);
    for (int i = 0; i < napps; i++) {
        App *a = &apps[i];
        if (!a->dc)
            continue;
        a->change = a->path[0] ? APP_NEW : APP_SAME;
        want[i] = a->path[0] && stat(a->path, &st[i]) == 0;
    }
    FILE *f = path[0] ? fopen(path, "r") : NULL;
    if (f && fgets(line, sizeof line, f) && strcmp(line, "dcos 1\n") == 0) {
        first = false;
        while (fgets(line, sizeof line, f)) {
            char *s = line, *v[5];
            int k = 0;
            line[strcspn(line, "\n")] = 0;
            while (k < 5 && s)
                v[k++] = strsep(&s, "\t");
            App *a = k == 5 ? app_named(v[0]) : NULL;
            if (!a || !a->dc)
                continue;
            int i = (int)(a - apps);
            char stamp[64];
            snprintf(stamp, sizeof stamp, "%lld.%09ld", (long long)st[i].st_mtim.tv_sec, st[i].st_mtim.tv_nsec);
            char bytes[32];
            snprintf(bytes, sizeof bytes, "%lld", (long long)st[i].st_size);
            if (!a->path[0]) {
                a->change = APP_GONE;
            } else if (want[i] && !strcmp(v[1], stamp) && !strcmp(v[2], bytes) && !strcmp(v[4], a->path)) {
                a->change = APP_SAME;
                want[i] = false;
                snprintf(a->version, sizeof a->version, "%s", v[3]);
            } else {
                a->change = APP_UPDATED;
            }
        }
    }
    if (f)
        fclose(f);
    ask_versions(want);
    for (int i = 0; i < napps; i++) {
        changed |= apps[i].dc && apps[i].change != APP_SAME;
        if (first)
            apps[i].change = APP_SAME; /* everything is new: not worth telling */
    }

    if ((changed || first) && path[0]) {
        char *slash = strrchr(path, '/');
        *slash = 0;
        bool ok = make_dirs(path);
        *slash = '/';
        snprintf(part, sizeof part, "%s.part", path);
        f = ok ? fopen(part, "w") : NULL;
        if (f) {
            fputs("dcos 1\n", f);
            for (int i = 0; i < napps; i++)
                if (apps[i].dc && apps[i].path[0])
                    fprintf(f, "%s\t%lld.%09ld\t%lld\t%s\t%s\n", apps[i].name, (long long)st[i].st_mtim.tv_sec,
                            st[i].st_mtim.tv_nsec, (long long)st[i].st_size, apps[i].version, apps[i].path);
            if (fclose(f) != 0 || rename(part, path) != 0)
                unlink(part);
        }
    }
    free(st);
    free(want);
    return changed || first;
}

static struct stat read_at; /* the user's list when it was read */

static struct stat list_now(void)
{
    char path[PATH_SIZE];
    struct stat st;
    apps_file(path, sizeof path);
    if (!path[0] || stat(path, &st) != 0)
        memset(&st, 0, sizeof st);
    return st;
}

static void read_all(void)
{
    read_at = list_now();
    free(apps);
    apps = NULL;
    napps = 0;
    apps_problem[0] = 0;
    for (int i = 0; i < LEN(family); i++) {
        App *a = add_app(family[i].name);
        a->family = a->dc = true;
        snprintf(a->files, sizeof a->files, "%s", family[i].files);
        snprintf(a->about, sizeof a->about, "%s", family[i].about);
    }
    read_user();
    open_dirs();
    for (int i = 0; i < napps; i++) {
        locate(&apps[i]);
        size_t n = strcspn(apps[i].command, " \t");
        const char *slash = memrchr(apps[i].command, '/', n), *word = slash ? slash + 1 : apps[i].command;
        n -= (size_t)(word - apps[i].command);
        apps[i].ours = apps[i].dc && n == strlen(apps[i].name) && strncmp(word, apps[i].name, n) == 0;
        /* With another command it is not our program, so it is not asked. */
        if (strcmp(apps[i].command, apps[i].name) != 0)
            apps[i].dc = false;
    }
    close_dirs();
}

bool apps_load(void)
{
    read_all();
    return remember();
}

bool apps_again(void)
{
    struct stat st = list_now();
    if (st.st_ino == read_at.st_ino && st.st_size == read_at.st_size && st.st_mtim.tv_sec == read_at.st_mtim.tv_sec
        && st.st_mtim.tv_nsec == read_at.st_mtim.tv_nsec)
        return false;
    App *old = apps;
    int n = napps;
    apps = NULL;
    read_all();
    /* The programs are the same: their versions are known. */
    for (int i = 0; i < n; i++) {
        App *a = app_named(old[i].name);
        if (a && a->dc && strcmp(a->path, old[i].path) == 0)
            snprintf(a->version, sizeof a->version, "%s", old[i].version);
    }
    free(old);
    return true;
}

/* ---- changing the user's list ------------------------------------------ */

static const char explained[] =
    "# Custom programs in dcos: Ctrl+Space a and then Tab lists them. There n adds\n"
    "# one and Del removes one, or write them here:\n"
    "#\n"
    "# [vim]                   the name in the list\n"
    "# command = vim -p        how it is started, by the shell\n"
    "# files = c h py text     the files that it opens: extensions, and text for any\n"
    "#                         text file. It can be left out\n"
    "# about = Text editor     what is told of it. It can be left out\n"
    "#\n"
    "# With the name of a dc program, such as [dcjson], these lines change that one.\n";

bool apps_document(const char *path)
{
    char dir[PATH_SIZE];
    struct stat st;
    if (stat(path, &st) == 0)
        return true;
    snprintf(dir, sizeof dir, "%.*s", (int)(strrchr(path, '/') - path), path);
    if (!make_dirs(dir))
        return false;
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    if (fd < 0)
        return false;
    bool ok = write(fd, explained, sizeof explained - 1) == (ssize_t)sizeof explained - 1;
    return close(fd) == 0 && ok;
}

/* The whole list as text, or NULL and errno. */
static char *list_text(const char *path, size_t *n, mode_t *rights)
{
    struct stat st;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return NULL;
    char *s = NULL;
    *n = 0;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size < 1 << 20) {
        s = xrealloc(NULL, (size_t)st.st_size + 1);
        *rights = st.st_mode & 0777;
        ssize_t k;
        while (*n < (size_t)st.st_size && (k = read(fd, s + *n, (size_t)st.st_size - *n)) > 0)
            *n += (size_t)k;
        s[*n] = 0;
        if (*n != (size_t)st.st_size || strlen(s) != *n) { /* not all of it, or not text */
            free(s);
            s = NULL;
        }
    }
    close(fd);
    if (!s)
        errno = EINVAL;
    return s;
}

/* In the place of the old one, or not at all. A link stays one. */
static bool write_list(const char *path, const char *a, size_t an, const char *b, size_t bn, mode_t rights)
{
    char part[PATH_SIZE], *real = realpath(path, NULL);
    bool fits = real && fmt(part, sizeof part, "%s.part", real);
    FILE *f = fits ? fopen(part, "w") : NULL;
    bool ok = f != NULL;
    if (f) {
        ok = fwrite(a, 1, an, f) == an && fwrite(b, 1, bn, f) == bn && fchmod(fileno(f), rights) == 0;
        ok = fclose(f) == 0 && ok && rename(part, real) == 0;
        if (!ok) {
            int e = errno;
            unlink(part);
            errno = e;
        }
    }
    free(real);
    return ok;
}

bool app_add(const char *name, const char *command, const char *about)
{
    char path[PATH_SIZE], add[800];
    size_t n;
    mode_t rights;
    apps_file(path, sizeof path);
    if (!path[0]) {
        errno = ENOENT;
        return false;
    }
    char *s = apps_document(path) ? list_text(path, &n, &rights) : NULL;
    if (!s)
        return false;
    bool ok = fmt(add, sizeof add, "%s\n[%s]\ncommand = %s\n%s%s%s", n && s[n - 1] != '\n' ? "\n" : "", name, command,
                  *about ? "about = " : "", about, *about ? "\n" : "");
    if (ok)
        ok = write_list(path, s, n, add, strlen(add), rights);
    else
        errno = ENAMETOOLONG;
    free(s);
    return ok;
}

/* Is the line, which ends at a newline, the beginning of a section, and of this one? */
static bool begins(const char *line, const char *name, bool *its)
{
    line += strspn(line, " \t");
    size_t n = strcspn(line, "]\n");
    if (*line != '[' || line[n] != ']')
        return false;
    *its = n - 1 == strlen(name) && memcmp(line + 1, name, n - 1) == 0;
    return true;
}

bool app_remove(const char *name)
{
    char path[PATH_SIZE];
    size_t n, kept = 0;
    mode_t rights;
    bool its = false;
    apps_file(path, sizeof path);
    char *s = list_text(path, &n, &rights);
    if (!s)
        return false;
    char *out = xrealloc(NULL, n + 1);
    const char *held = NULL; /* empty lines and comments, which may belong to the next one */
    for (const char *p = s; *p;) {
        size_t k = strcspn(p, "\n");
        k += p[k] == '\n';
        const char *first = p + strspn(p, " \t\r");
        bool was = its;
        if (begins(p, name, &its)) {
            if (was && held && !its) {
                memcpy(out + kept, held, (size_t)(p - held));
                kept += (size_t)(p - held);
            }
            held = NULL;
        } else if (its) {
            if (*first != '#' && *first != '\n' && *first)
                held = NULL;
            else if (!held)
                held = p;
        }
        if (!its) {
            memcpy(out + kept, p, k);
            kept += k;
        }
        p += k;
    }
    if (its && held) { /* comments at the end of the file stay */
        size_t k = strlen(held);
        memcpy(out + kept, held, k);
        kept += k;
    }
    bool ok = write_list(path, out, kept, "", 0, rights);
    free(out);
    free(s);
    return ok;
}

int apps_found(void)
{
    int n = 0;
    for (int i = 0; i < napps; i++)
        n += apps[i].dc && apps[i].path[0];
    return n;
}

int apps_family(void)
{
    int n = 0;
    for (int i = 0; i < napps; i++)
        n += apps[i].dc;
    return n;
}

/* ---- which program opens a file ---------------------------------------- */

static bool opens(const App *a, const char *ext)
{
    size_t n = strlen(ext);
    for (const char *p = a->files; *p;) {
        p += strspn(p, " \t,");
        size_t k = strcspn(p, " \t,");
        const char *w = p;
        size_t wn = k;
        if (wn && *w == '.')
            w++, wn--;
        if (wn && wn == n && strncasecmp(w, ext, n) == 0)
            return true;
        p += k;
    }
    return false;
}

bool is_text(const char *path)
{
    char buf[4096];
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    struct stat st;
    if (fd < 0)
        return false;
    ssize_t n = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) ? read(fd, buf, sizeof buf) : -1;
    close(fd);
    return n >= 0 && !memchr(buf, 0, (size_t)n);
}

bool can_run(const char *path)
{
    unsigned char b[18] = {0};
    const char *name = path_base(path), *ext = path_ext(name);
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || access(path, X_OK) != 0)
        return false;
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return errno == EACCES; /* a program can be run without being read */
    ssize_t n = read(fd, b, sizeof b);
    close(fd);
    if (n >= 2 && b[0] == '#' && b[1] == '!')
        return true;
    if (n == sizeof b && memcmp(b, "\177ELF", 4) == 0) { /* not object files, nor libraries by their names */
        int type = b[5] == 2 ? b[16] << 8 | b[17] : b[17] << 8 | b[16];
        return (type == 2 || type == 3) && strcmp(ext, "so") != 0 && !strstr(name, ".so.");
    }
    if (n >= 2 && b[0] == 'M' && b[1] == 'Z')
        return strcasecmp(ext, "exe") == 0; /* WSL runs these */
    return n > 0 && !memchr(b, 0, (size_t)n) && (strcmp(ext, "sh") == 0 || strcmp(ext, "bash") == 0);
}

App *app_for(const char *path)
{
    const char *ext = path_ext(path_base(path));
    /* The user's own programs are last in the list, and go first here. "text"
     * is not an extension, but a file.text is text anyway. */
    if (*ext)
        for (int i = napps - 1; i >= 0; i--)
            if (apps[i].path[0] && opens(&apps[i], ext))
                return &apps[i];
    if (!is_text(path))
        return NULL;
    for (int i = napps - 1; i >= 0; i--)
        if (apps[i].path[0] && opens(&apps[i], "text"))
            return &apps[i];
    return NULL;
}
