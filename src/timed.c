#include "timed.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "child.h"
#include "module.h"
#include "term.h"

enum { USUAL = 300, LEAST = 2, LONGEST = 86400 /* seconds */, PATIENCE = 30000 /* milliseconds */, WORDS = 60 };

typedef struct {
    char *name, *command;
    int every;        /* seconds */
    pid_t owner;      /* of the module */
    uint64_t at;      /* when to run it the next time */
    pid_t pid;        /* it is running, or 0 */
    int fd;
    uint64_t since;
    char said[8192];
    size_t len;
} Timed;

static Timed *list[MODULES_TIMED];
static int count;
char timed_file[PATH_SIZE], timed_problem[200];

static const char text[] =
    "# Your own modules on the panel of dcos: ~/.config/dcos/modules\n"
    "#\n"
    "# [Name]           what it is called on the panel\n"
    "# command = ...    a command of the shell (sh). It writes what there is to show\n"
    "# every = 10m      how often it is run: seconds, or with m or h; 5m is the default\n"
    "#\n"
    "# The command writes a KEY=VALUE on each line, such as title=Sunny and text=21 degrees. The\n"
    "# keys are those of dcos --do panel. If it writes nothing, there is nothing on the panel.\n"
    "# It is run only when the panel is seen, and a click on it runs it at once. What you\n"
    "# save here is in use at once.\n"
    "#\n"
    "# Some examples. Take away the # to have one:\n"
    "#\n"
    "#[Uptime]\n"
    "#command = echo \"title=$(uptime -p)\"\n"
    "#every = 1m\n"
    "#\n"
    "#[Ping]\n"
    "#command = ping -c1 -W2 example.org | sed -n 's/.*time=\\([0-9.]*\\) ms/title=example.org\\nvalue=\\1 ms/p'\n"
    "#every = 10s\n";

bool timed_document(const char *path) { return make_document(path, text); }
int timed_count(void) { return count; }

/* ---- the file ----------------------------------------------------------- */

/* The same name has the same owner also after an update of dcos. */
static pid_t owner_of(const char *name)
{
    unsigned h = 5381;
    for (; *name; name++)
        h = h * 33 + (unsigned char)*name;
    return -(pid_t)(h % 1000000000) - 2;
}

static Timed *timed_of(pid_t owner)
{
    for (int i = 0; i < count; i++)
        if (list[i]->owner == owner)
            return list[i];
    return NULL;
}

bool timed_is(pid_t owner) { return owner < 0 && timed_of(owner); }

void timed_again(pid_t owner)
{
    Timed *m = timed_of(owner);
    if (m)
        m->at = 0;
}

static void problem(int line, const char *what)
{
    if (!timed_problem[0])
        snprintf(timed_problem, sizeof timed_problem, "~/.config/dcos/modules, line %d: %s", line, what);
}

/* 90, 90s, 10m or 2h; 0 if it is none of them. */
static int seconds(const char *s)
{
    size_t n = strspn(s, "0123456789");
    int unit = !s[n] ? 1 : s[n + 1] ? 0 : s[n] == 's' ? 1 : s[n] == 'm' ? 60 : s[n] == 'h' ? 3600 : 0;
    int v = n && n < 6 ? atoi(s) * unit : 0;
    return v >= LEAST && v <= LONGEST ? v : 0;
}

static void read_line(char *s, int n, Timed **now)
{
    s = trim(s);
    if (!*s || *s == '#')
        return;
    if (*s == '[') {
        char *end = strrchr(s, ']');
        *now = NULL;
        if (!end || end == s + 1 || end[1]) {
            problem(n, "a name in [ ] is expected");
            return;
        }
        *end = 0;
        if (module_name_taken(s + 1)) {
            problem(n, "that name is taken");
            return;
        }
        if (strlen(s + 1) >= sizeof ((Module *)0)->name) {
            problem(n, "the name is too long");
            return;
        }
        *now = timed_of(owner_of(s + 1));
        if (*now)
            return;
        if (count == MODULES_TIMED) {
            problem(n, "there are too many");
            return;
        }
        *now = list[count++] = xcalloc(1, sizeof **now);
        **now = (Timed){.name = xstrdup(s + 1), .every = USUAL, .owner = owner_of(s + 1), .fd = -1};
        return;
    }
    char *eq = strchr(s, '=');
    if (!eq || !*now) {
        problem(n, !*now ? "a [name] has to come first" : "KEY = VALUE is expected");
        return;
    }
    *eq = 0;
    char *key = trim(s), *val = trim(eq + 1);
    if (strcmp(key, "command") == 0) {
        free((*now)->command);
        (*now)->command = *val ? xstrdup(val) : NULL;
    } else if (strcmp(key, "every") == 0) {
        if (seconds(val))
            (*now)->every = seconds(val);
        else
            problem(n, "every is a time from 2s to 24h, such as 30s, 10m or 2h");
    } else {
        problem(n, "the keys are command and every");
    }
}

static void stop(Timed *m)
{
    if (!m->pid)
        return;
    kill(m->pid, SIGTERM); /* it has not been waited for, so the number is still its own */
    child_left(m->pid);
    m->pid = 0;
    if (m->fd >= 0) {
        term_unwatch(m->fd);
        close(m->fd);
        m->fd = -1;
    }
}

static void let_go(Timed *m)
{
    stop(m);
    free(m->name);
    free(m->command);
    free(m);
}

bool timed_load(void)
{
    static struct stat was;
    static bool known;
    struct stat st;
    if (!timed_file[0])
        user_file(timed_file, sizeof timed_file, "XDG_CONFIG_HOME", ".config", "modules");
    if (!timed_file[0] || stat(timed_file, &st) != 0 || !S_ISREG(st.st_mode))
        st = (struct stat){0};
    if (known && st.st_ino == was.st_ino && st.st_size == was.st_size && st.st_mtim.tv_sec == was.st_mtim.tv_sec
        && st.st_mtim.tv_nsec == was.st_mtim.tv_nsec)
        return false;
    known = true;
    was = st;
    for (int i = 0; i < count; i++)
        let_go(list[i]);
    count = 0;
    timed_problem[0] = 0;
    FILE *f = st.st_ino ? fopen(timed_file, "re") : NULL;
    char *line = NULL;
    size_t size = 0;
    Timed *now = NULL;
    for (int n = 1; f && getline(&line, &size, f) >= 0; n++)
        read_line(line, n, &now);
    free(line);
    if (f)
        fclose(f);
    int k = 0;
    for (int i = 0; i < count; i++) {
        if (list[i]->command) {
            list[k++] = list[i];
            continue;
        }
        if (!timed_problem[0])
            snprintf(timed_problem, sizeof timed_problem, "~/.config/dcos/modules: %.80s has no command", list[i]->name);
        let_go(list[i]);
    }
    count = k;
    for (int i = modules_count() - 1; i >= 0; i--) {
        pid_t owner = module_get(i)->owner;
        if (owner < 0 && !timed_of(owner))
            module_clear(owner);
    }
    return true;
}

/* ---- the commands ------------------------------------------------------- */

static void readable(void *ctx)
{
    Timed *m = ctx;
    char rest[4096];
    bool room = m->len < sizeof m->said - 1;
    ssize_t n = read(m->fd, room ? m->said + m->len : rest, room ? sizeof m->said - 1 - m->len : sizeof rest);
    if (n > 0) {
        m->len += room ? (size_t)n : 0;
    } else if (n == 0 || (errno != EAGAIN && errno != EINTR)) {
        term_unwatch(m->fd);
        close(m->fd);
        m->fd = -1;
    }
}

static bool show(Timed *m, char *const *arg, int n, char *why, size_t size)
{
    bool changed;
    if (!module_set(m->owner, m->name, arg, n, &changed, why, size))
        return false;
    for (int i = 0; i < count; i++)
        if (list[i] == m)
            module_rank(m->owner, 1 + i); /* after those that have a tab */
    return true;
}

static void show_trouble(Timed *m, const char *state, const char *title, const char *more)
{
    char a[20], b[120], c[300], why[200];
    snprintf(a, sizeof a, "state=%s", state);
    snprintf(b, sizeof b, "title=%s", title);
    snprintf(c, sizeof c, "text=%s", more);
    show(m, (char *const[]){a, b, c}, 3, why, sizeof why);
}

/* The command has ended: what it wrote is shown. */
static void take_answer(Timed *m, int status)
{
    char *arg[WORDS], why[200], t[80], *rest = m->said, *line;
    int n = 0;
    m->said[m->len] = 0;
    if (!WIFEXITED(status) || WEXITSTATUS(status)) {
        snprintf(t, sizeof t, WIFEXITED(status) ? "It failed with code %d" : "It was ended by signal %d",
                 WIFEXITED(status) ? WEXITSTATUS(status) : WTERMSIG(status));
        show_trouble(m, "bad", t, m->command);
        return;
    }
    while ((line = strsep(&rest, "\n"))) {
        line[strcspn(line, "\r")] = 0;
        if (*line && n < WORDS)
            arg[n++] = line;
    }
    if (!n)
        module_clear(m->owner);
    else if (!show(m, arg, n, why, sizeof why))
        show_trouble(m, "warn", "Not understood", why);
}

static void begin(Timed *m, uint64_t t)
{
    const char *home = getenv("HOME");
    const char *const argv[] = {"env", "-u", "DCOS_PANE", "sh", "-c", m->command, "dcos", NULL};
    m->at = t + (uint64_t)m->every * 1000;
    m->len = 0;
    m->since = t;
    m->fd = child_start(home && *home ? home : "/", argv, 1, &m->pid);
    if (m->fd < 0) {
        m->pid = 0;
    } else if (!term_watch(m->fd, readable, m)) {
        close(m->fd);
        m->fd = -1;
    }
}

int timed_run(uint64_t t, bool seen, void (*changed)(void))
{
    uint64_t next = 0;
    for (int i = 0; i < count; i++) {
        Timed *m = list[i];
        int status = 0;
        if (m->pid && waitpid(m->pid, &status, WNOHANG) != 0) {
            for (size_t had = m->len + 1; m->fd >= 0 && had != m->len;) { /* the last words */
                had = m->len;
                readable(m);
            }
            if (m->fd >= 0) { /* what it left running may have it still */
                term_unwatch(m->fd);
                close(m->fd);
                m->fd = -1;
            }
            m->pid = 0;
            take_answer(m, status);
            changed();
        }
        if (m->pid && t - m->since >= PATIENCE) {
            stop(m);
            show_trouble(m, "warn", "It took too long", m->command);
            changed();
        }
        if (!m->pid && seen && t >= m->at)
            begin(m, t);
        uint64_t at = m->pid ? m->since + PATIENCE : seen ? m->at : 0;
        if (at && (!next || at < next))
            next = at;
    }
    return !next ? -1 : next <= t ? 0 : (int)(next - t);
}
