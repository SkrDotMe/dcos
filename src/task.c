#include "task.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static Task task;

const Task *task_get(void) { return &task; }

/* A small file whole, or "". */
static void slurp(const char *path, char *out, size_t size)
{
    size_t len = 0;
    ssize_t n;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    while (fd >= 0 && len < size - 1 && (n = read(fd, out + len, size - 1 - len)) > 0)
        len += (size_t)n;
    if (fd >= 0)
        close(fd);
    out[len] = 0;
}

/* 2026-12-27T09:12:05+02:00 as seconds, or 0. */
static int64_t moment(const char *s)
{
    struct tm t = {0};
    char sign, end;
    int h, m;
    if (sscanf(s, "%4d-%2d-%2dT%2d:%2d:%2d%c%2d:%2d%c", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min, &t.tm_sec,
               &sign, &h, &m, &end) != 9 || (sign != '+' && sign != '-'))
        return 0;
    t.tm_year -= 1900;
    t.tm_mon--;
    return (int64_t)timegm(&t) - (sign == '-' ? -1 : 1) * (h * 3600 + m * 60);
}

/* The rule is that of dcboard: five minutes asleep or off is worth a question. */
static bool doubtful(const char *boot, int64_t seen, int64_t awake, int64_t now)
{
    enum { SLEPT = 300 };
    static char is[64], release[256];
    char stat[16384];
    struct timespec up;
    if (!is[0]) {
        slurp("/proc/sys/kernel/random/boot_id", is, sizeof is);
        slurp("/proc/sys/kernel/osrelease", release, sizeof release);
        is[strcspn(is, "\n")] = 0;
    }
    if (!seen || !boot[0] || !is[0])
        return false;
    if (strcmp(boot, is) == 0) {
        clock_gettime(CLOCK_MONOTONIC, &up);
        return now - seen - (up.tv_sec - awake) >= SLEPT;
    }
    /* WSL turns its machine off when its last window is closed, and Windows goes on. */
    if (strcasestr(release, "microsoft"))
        return false;
    slurp("/proc/stat", stat, sizeof stat);
    const char *s = strstr(stat, "\nbtime ");
    /* With many processors it does not fit; then the time that it has been on tells. */
    clock_gettime(CLOCK_BOOTTIME, &up);
    return (s ? atoll(s + 7) : now - up.tv_sec) - seen >= SLEPT;
}

void task_ask(void (*changed)(void))
{
    char path[PATH_SIZE], text[16384], boot[64] = "";
    const char *x = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
    int64_t from = 0, seen = 0, awake = 0, now = (int64_t)time(NULL);
    Task to = {.color = 1};
    text[0] = 0;
    if (x && *x == '/' ? fmt(path, sizeof path, "%s/dcboard/now", x) : home && *home && fmt(path, sizeof path, "%s/.local/state/dcboard/now", home))
        slurp(path, text, sizeof text);
    for (char *line = text, *next; line; line = next) {
        next = strchr(line, '\n');
        if (next)
            *next++ = 0;
        char *v = strchr(line, '=');
        if (!v)
            continue;
        *v++ = 0;
        v = trim(v);
        const char *k = trim(line);
        if (strcmp(k, "task") == 0) /* SPARK-42/9c1f02ab */
            snprintf(to.key, sizeof to.key, "%.*s", (int)strcspn(v, "/"), v);
        else if (strcmp(k, "title") == 0)
            snprintf(to.title, sizeof to.title, "%s", v);
        else if (strcmp(k, "color") == 0)
            to.color = iclamp(atoi(v), 1, 8);
        else if (strcmp(k, "from") == 0)
            from = moment(v);
        else if (strcmp(k, "boot") == 0)
            snprintf(boot, sizeof boot, "%s", v);
        else if (strcmp(k, "seen") == 0)
            seen = atoll(v);
        else if (strcmp(k, "awake") == 0)
            awake = atoll(v);
    }
    to.on = to.key[0] && from;
    if (to.on) {
        to.minutes = now > from ? (int)((now - from) / 60) : 0;
        to.unsure = doubtful(boot, seen, awake, now);
    } else {
        to = (Task){0};
    }
    bool same = to.on == task.on && to.unsure == task.unsure && to.color == task.color && to.minutes == task.minutes
                && strcmp(to.key, task.key) == 0 && strcmp(to.title, task.title) == 0;
    task = to;
    if (!same)
        changed();
}
