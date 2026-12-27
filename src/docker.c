#include "docker.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "term.h"

enum { MOST = 16 << 20, SLOW = 10000, HELD = 15000 };

static int fd = -1;
static char *answer;
static size_t len, cap;
static uint64_t asked_at;
static void (*tell)(void);
static void (*tell_news)(const char *text);
static Containers now;
static bool known; /* now is what the daemon has told, so what differs from it is new */

const Containers *docker_get(void) { return &now; }

/* ---- the socket -------------------------------------------------------- */

/* With systemd, a connection to the socket starts a daemon that has been stopped. That
 * is not for a panel to do. The one of Podman ends by itself, and would be started
 * again and again. */
static bool asleep(const char *path)
{
    static const char *const units[] = {"/usr/lib/systemd/system/docker.socket", "/lib/systemd/system/docker.socket",
                                        "/etc/systemd/system/docker.socket"};
    static const char *const services[] = {"/sys/fs/cgroup/system.slice/docker.service",
                                           "/sys/fs/cgroup/systemd/system.slice/docker.service"};
    char real[PATH_MAX], proc[32];
    if (!realpath(path, real))
        return false;
    if (strstr(real, "podman"))
        return true;
    if (strcmp(real, "/run/docker.sock") != 0)
        return false;
    for (int i = 0; i < LEN(services); i++)
        if (access(services[i], F_OK) == 0)
            return false;
    FILE *f = fopen("/run/docker.pid", "re");
    int pid = 0;
    if (f) {
        if (fscanf(f, "%d", &pid) != 1)
            pid = 0;
        fclose(f);
    }
    snprintf(proc, sizeof proc, "/proc/%d", pid);
    if (pid > 0 && access(proc, F_OK) == 0)
        return false;
    for (int i = 0; i < LEN(units); i++)
        if (access(units[i], F_OK) == 0)
            return true;
    return false;
}

/* The same one that dcdocker takes. */
static bool find_socket(char *out, size_t size)
{
    const char *host = getenv("DOCKER_HOST"), *home = getenv("HOME"), *run = getenv("XDG_RUNTIME_DIR");
    if (host && *host)
        return strncmp(host, "unix://", 7) == 0 && fmt(out, size, "%s", host + 7) && !asleep(out);
    if (fmt(out, size, "/var/run/docker.sock") && access(out, F_OK) == 0)
        return !asleep(out);
    if (run && *run && fmt(out, size, "%s/docker.sock", run) && access(out, F_OK) == 0)
        return !asleep(out);
    return home && *home && fmt(out, size, "%s/.docker/desktop/docker.sock", home) && access(out, F_OK) == 0;
}

/* ---- the answer -------------------------------------------------------- */

/* The end of a value of JSON, or NULL if it is cut. */
static const char *past_value(const char *s)
{
    int depth = 0;
    do {
        s += strspn(s, " \t\r\n,:");
        if (*s == '"') {
            for (s++; *s != '"'; s++)
                if (!*s || (*s == '\\' && !*++s))
                    return NULL;
            s++;
        } else if (*s == '{' || *s == '[') {
            depth++, s++;
        } else if (*s == '}' || *s == ']') {
            depth--, s++;
        } else {
            size_t n = strcspn(s, " \t\r\n,:]}\"");
            if (!n)
                return NULL;
            s += n;
        }
    } while (depth > 0);
    return depth < 0 ? NULL : s;
}

/* The first text in a value that ends at end. The ones that are read here have no escapes. */
static void take(char *out, size_t size, const char *s, const char *end)
{
    size_t n = 0;
    while (s < end && *s != '"')
        s++;
    for (s++; s < end && *s != '"' && *s != '\\' && n + 1 < size; s++)
        if ((unsigned char)*s >= ' ')
            out[n++] = *s;
    out[n] = 0;
}

/* "Exited (1) 5 minutes ago": not one that ended days ago, or that somebody stopped. A
 * container that does not end when it is asked to is killed, and that is 137. */
static bool failed(const char *status, int code)
{
    return code && code != 130 && code != 137 && code != 143
           && (strstr(status, "second") || strstr(status, "minute") || strstr(status, "hour"));
}

static const Container *find(const char *id)
{
    for (int i = 0; i < now.n; i++)
        if (strcmp(now.of[i].id, id) == 0)
            return &now.of[i];
    return NULL;
}

static void judge(Container *c, const char *state, const char *status, uint64_t t)
{
    const char *p = strchr(status, '(');
    int code = p ? atoi(p + 1) : 0;
    const Container *was = find(c->id);
    c->running = strcmp(state, "running") == 0 || strcmp(state, "paused") == 0;
    c->cpu = -1;
    if (was) {
        c->restarting = was->restarting;
        c->cpu = c->running ? was->cpu : -1;
        c->used = was->used;
        c->measured = c->running ? was->measured : 0;
    }
    if (strcmp(state, "restarting") == 0)
        c->restarting = t;
    if (strcmp(state, "dead") == 0) {
        c->trouble = C_FAILED;
        snprintf(c->what, sizeof c->what, "dead");
    } else if (strcmp(state, "exited") == 0 && failed(status, code)) {
        c->trouble = C_FAILED;
        snprintf(c->what, sizeof c->what, "exited (%d)", code);
    } else if (c->restarting == t || (c->running && c->restarting && t - c->restarting < HELD)) {
        c->trouble = C_RESTARTING; /* it runs for a moment between the attempts */
        snprintf(c->what, sizeof c->what, "restarting");
    } else if (c->running && strstr(status, "(unhealthy)")) {
        c->trouble = C_UNHEALTHY;
        snprintf(c->what, sizeof c->what, "unhealthy");
    }
}

static int by_trouble(const void *a, const void *b)
{
    const Container *x = a, *y = b;
    return x->trouble != y->trouble ? (int)y->trouble - (int)x->trouble : strcmp(x->name, y->name);
}

/* False if it is not a whole list. */
static bool read_list(const char *s, Containers *to)
{
    uint64_t t = now_ms();
    if (*(s += strspn(s, " \t\r\n")) != '[')
        return false;
    for (s++; *(s += strspn(s, " \t\r\n,")) != ']';) {
        char state[16] = "", status[128] = "", name[sizeof to->of->name + 1] = "";
        Container c = {0};
        if (*s++ != '{')
            return false;
        while (*(s += strspn(s, " \t\r\n,")) != '}') {
            const char *key = s, *value = *s == '"' ? past_value(s) : NULL, *end = value ? past_value(value) : NULL;
            if (!end)
                return false;
            if (strncmp(key, "\"Id\"", 4) == 0)
                take(c.id, sizeof c.id, value, end);
            else if (strncmp(key, "\"Names\"", 7) == 0)
                take(name, sizeof name, value, end);
            else if (strncmp(key, "\"State\"", 7) == 0)
                take(state, sizeof state, value, end);
            else if (strncmp(key, "\"Status\"", 8) == 0)
                take(status, sizeof status, value, end);
            s = end;
        }
        s++;
        snprintf(c.name, sizeof c.name, "%.63s", name[0] == '/' ? name + 1 : name[0] ? name : c.id);
        judge(&c, state, status, t);
        if (to->n % 16 == 0)
            to->of = xrealloc(to->of, (size_t)(to->n + 16) * sizeof *to->of);
        to->of[to->n++] = c;
        to->running += c.running;
        to->bad += c.trouble != C_FINE;
    }
    if (to->n)
        qsort(to->of, (size_t)to->n, sizeof *to->of, by_trouble);
    return true;
}

/* Tells about the worst one of those that have got into trouble, or into a worse one. */
static void tell_trouble(const Containers *to)
{
    static const char *const how[] = {[C_UNHEALTHY] = "is unhealthy", [C_RESTARTING] = "starts again and again",
                                      [C_FAILED] = "is dead"};
    const Container *worst = NULL;
    char t[160], more[40] = "";
    int n = 0;
    for (int i = 0; i < to->bad; i++) {
        const Container *was = find(to->of[i].id);
        if (was && was->trouble >= to->of[i].trouble)
            continue;
        if (!n++)
            worst = &to->of[i];
    }
    if (!n)
        return;
    if (n > 1)
        snprintf(more, sizeof more, ", and %d more in trouble", n - 1);
    if (strncmp(worst->what, "exited (", 8) == 0)
        snprintf(t, sizeof t, "Container %s ended with code %d%s", worst->name, atoi(worst->what + 8), more);
    else
        snprintf(t, sizeof t, "Container %s %s%s", worst->name, how[worst->trouble], more);
    tell_news(t);
}

static void set(Containers to, bool told)
{
    if (known && told)
        tell_trouble(&to);
    known = told;
    bool same = to.n == now.n && to.running == now.running && to.bad == now.bad;
    for (int i = 0; same && i < to.bad; i++)
        same = strcmp(to.of[i].name, now.of[i].name) == 0 && strcmp(to.of[i].what, now.of[i].what) == 0;
    free(now.of);
    now = to;
    if (!same)
        tell();
}

static void hang_up(void)
{
    if (fd >= 0) {
        term_unwatch(fd);
        close(fd);
        fd = -1;
    }
    free(answer);
    answer = NULL;
    len = cap = 0;
}

static void readable(void *ctx)
{
    (void)ctx;
    if (cap - len < 4096)
        answer = xrealloc(answer, cap = imax((int)cap * 2, 16384));
    ssize_t n = recv(fd, answer + len, cap - len - 1, MSG_DONTWAIT);
    if (n < 0 && (errno == EAGAIN || errno == EINTR))
        return;
    if (n > 0 && (len += (size_t)n) < MOST)
        return;
    Containers to = {0};
    answer[len] = 0;
    const char *body = strstr(answer, "\r\n\r\n");
    bool good = !n && strncmp(answer, "HTTP/1.", 7) == 0 && strncmp(answer + 8, " 200", 4) == 0 && body && read_list(body, &to);
    if (!good) {
        free(to.of);
        to = (Containers){0};
    }
    hang_up();
    set(to, good);
}

void docker_ask(void (*changed)(void), void (*news)(const char *text))
{
    /* In HTTP/1.0 the answer comes in one piece, and its end is the end of the connection. */
    static const char ask[] = "GET /containers/json?all=1 HTTP/1.0\r\nHost: docker\r\n\r\n";
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    char path[PATH_SIZE];
    uint64_t t = now_ms();
    if (fd >= 0 && t - asked_at < SLOW) /* it is still on its way */
        return;
    tell = changed;
    tell_news = news;
    asked_at = t;
    hang_up();
    if (find_socket(path, sizeof path) && strlen(path) < sizeof a.sun_path) {
        memcpy(a.sun_path, path, strlen(path) + 1);
        fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        if (fd >= 0 && connect(fd, (struct sockaddr *)&a, sizeof a) == 0
            && send(fd, ask, sizeof ask - 1, MSG_NOSIGNAL) == (ssize_t)sizeof ask - 1 && term_watch(fd, readable, NULL))
            return;
        if (fd >= 0)
            close(fd);
        fd = -1;
    }
    set((Containers){0}, false);
}

/* ---- the use of the processors ----------------------------------------- */

/* Microseconds that the processes of a container have used, or -1. */
static double cpu_time(const char *id)
{
    /* As the daemon makes them with systemd, and without it. */
    static const char *const places[] = {"%s/system.slice/docker-%s.scope/cpu.stat", "%s/docker/%s/cpu.stat"};
    const char *top = getenv("DCOS_CGROUPS"); /* for the tests */
    char path[PATH_SIZE], line[64];
    double v = -1;
    if (!*id || strspn(id, "0123456789abcdef") != strlen(id))
        return -1;
    for (int i = 0; i < LEN(places) && v < 0; i++) {
        snprintf(path, sizeof path, places[i], top ? top : "/sys/fs/cgroup", id);
        FILE *f = fopen(path, "re");
        if (!f)
            continue;
        while (v < 0 && fgets(line, sizeof line, f))
            if (strncmp(line, "usage_usec ", 11) == 0)
                v = strtod(line + 11, NULL);
        fclose(f);
    }
    return v;
}

void docker_measure(void)
{
    for (int i = 0; i < now.n; i++) {
        Container *c = &now.of[i];
        double v = c->running ? cpu_time(c->id) : -1;
        uint64_t t = now_ms();
        if (v < 0) {
            c->cpu = -1;
            c->measured = 0;
            continue;
        }
        if (c->measured && t - c->measured < 500) /* too short to tell */
            continue;
        c->cpu = !c->measured ? -1 : v <= c->used ? 0 : (int)((v - c->used) / (double)(t - c->measured) + 0.5);
        c->used = v;
        c->measured = t;
    }
}

int docker_busiest(const Container **out, int n)
{
    int found = 0;
    for (int i = 0; i < now.n; i++) {
        const Container *c = &now.of[i];
        if (c->cpu < 0)
            continue;
        int at = found < n ? found++ : n;
        for (; at > 0 && (out[at - 1]->cpu < c->cpu || (out[at - 1]->cpu == c->cpu && strcmp(out[at - 1]->name, c->name) > 0)); at--)
            if (at < n)
                out[at] = out[at - 1];
        if (at < n)
            out[at] = c;
    }
    return found;
}
