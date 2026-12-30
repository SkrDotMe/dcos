#include "zen.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { TOLD = 600 }; /* seconds that an end is told */

static Zen zen;

const Zen *zen_get(void) { return &zen; }

static void first_line(const char *path, char *out, size_t size)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    ssize_t n = fd < 0 ? 0 : read(fd, out, size - 1);
    if (fd >= 0)
        close(fd);
    out[n > 0 ? n : 0] = 0;
    out[strcspn(out, "\n")] = 0;
}

static double seconds(clockid_t id)
{
    struct timespec t;
    clock_gettime(id, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* The rules are those of dczen. Work goes on only when the machine is awake, and a break always. False:
 * the machine has been off, and dczen will not go on with that work. */
static bool gone_since(bool work, const char *boot, double at, double awake, double *gone)
{
    static char is[64], release[256];
    if (!is[0]) {
        first_line("/proc/sys/kernel/random/boot_id", is, sizeof is);
        first_line("/proc/sys/kernel/osrelease", release, sizeof release);
    }
    bool same = strcmp(boot, is) == 0;
    *gone = work && same ? seconds(CLOCK_MONOTONIC) - awake : seconds(CLOCK_REALTIME) - at;
    if (!(*gone > 0))
        *gone = 0;
    /* WSL turns its machine off when its last window is closed, and Windows goes on. */
    return !work || same || strcasestr(release, "microsoft");
}

void zen_ask(void (*changed)(void))
{
    char path[PATH_SIZE], text[2048], phase[16] = "", state[16] = "", boot[64] = "";
    const char *x = getenv("XDG_STATE_HOME"), *home = getenv("HOME");
    double left = -1, length = 0, at = 0, awake = 0, gone = 0, now = seconds(CLOCK_REALTIME);
    Zen to = {0};
    text[0] = 0;
    if (x && *x == '/' ? fmt(path, sizeof path, "%s/dczen/now", x) : home && *home && fmt(path, sizeof path, "%s/.local/state/dczen/now", home)) {
        int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
        ssize_t n = fd < 0 ? 0 : read(fd, text, sizeof text - 1); /* it is replaced whole */
        if (fd >= 0)
            close(fd);
        text[n > 0 ? n : 0] = 0;
    }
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
        if (strcmp(k, "phase") == 0)
            snprintf(phase, sizeof phase, "%s", v);
        else if (strcmp(k, "state") == 0)
            snprintf(state, sizeof state, "%s", v);
        else if (strcmp(k, "boot") == 0)
            snprintf(boot, sizeof boot, "%s", v);
        else if (strcmp(k, "left") == 0)
            left = strtod(v, NULL);
        else if (strcmp(k, "length") == 0)
            length = strtod(v, NULL);
        else if (strcmp(k, "at") == 0)
            at = strtod(v, NULL);
        else if (strcmp(k, "awake") == 0)
            awake = strtod(v, NULL);
    }
    to.work = strcmp(phase, "work") == 0;
    bool runs = strcmp(state, "runs") == 0, sane = (to.work || strcmp(phase, "break") == 0 || strcmp(phase, "long_break") == 0)
                && length >= 1 && length <= 86400 && left >= -1 && left <= length && at >= 0 && at < 1e11;
    if (sane && strcmp(state, "ready") == 0) { /* the phase is the next one */
        to.on = to.over = at > 0 && now - at < TOLD;
        to.work = !to.work;
    } else if (sane && strcmp(state, "paused") == 0) {
        to.on = to.paused = true;
    } else if (sane && runs && gone_since(to.work, boot, at, awake, &gone)) {
        left -= gone;
        to.on = left > -TOLD;
        to.over = left <= 0;
    }
    if (!to.on) {
        to = (Zen){0};
    } else if (!to.over) {
        int s = (int)left + (left > (int)left);
        to.left = s > 60 ? (s + 59) / 60 * 60 : s;
        to.length = (int)length;
        to.until = runs ? (int64_t)(now + left) : 0;
    }
    /* The time that it ends at is told in minutes. */
    bool same = to.on == zen.on && to.paused == zen.paused && to.over == zen.over && to.work == zen.work
                && to.left == zen.left && to.length == zen.length && to.until / 60 == zen.until / 60;
    zen = to;
    if (!same)
        changed();
}
