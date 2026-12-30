#include "load.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include "util.h"

static int cpu(void)
{
    static unsigned long long old_all, old_idle;
    unsigned long long v[8] = {0}, all = 0;
    FILE *f = fopen("/proc/stat", "r");
    if (!f)
        return -1;
    int n = fscanf(f, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5],
                   &v[6], &v[7]);
    fclose(f);
    if (n < 4)
        return -1;
    for (int i = 0; i < 8; i++)
        all += v[i];
    unsigned long long idle = v[3] + v[4]; /* waiting for a disk is not work */
    /* The time spent waiting may go backwards a little. */
    unsigned long long d = all > old_all ? all - old_all : 0, i = idle > old_idle ? idle - old_idle : 0;
    int busy = !old_all || !d ? -1 : i >= d ? 0 : (int)((d - i) * 100 / d);
    old_all = all;
    old_idle = idle;
    return busy;
}

static int memory(void)
{
    unsigned long long total = 0, available = 0, v;
    char line[128];
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f)
        return -1;
    while (fgets(line, sizeof line, f) && !(total && available)) {
        if (sscanf(line, "MemTotal: %llu", &v) == 1)
            total = v;
        else if (sscanf(line, "MemAvailable: %llu", &v) == 1)
            available = v;
    }
    fclose(f);
    return total && available <= total ? (int)((total - available) * 100 / total) : -1;
}

Load load_read(void) { return (Load){cpu(), memory()}; }

/* The interface of the default route, or "". */
static void way_out(char name[32])
{
    char line[256], dev[32];
    unsigned long to, gate, flags;
    FILE *f = fopen("/proc/net/route", "r");
    name[0] = 0;
    while (f && !name[0] && fgets(line, sizeof line, f))
        if (sscanf(line, "%31s %lx %lx %lx", dev, &to, &gate, &flags) == 4 && !to && flags & 1)
            snprintf(name, 32, "%s", dev);
    if (f)
        fclose(f);
}

Net net_read(uint64_t now)
{
    static unsigned long long had_down, had_up;
    static uint64_t was;
    static char of[32];
    unsigned long long down = 0, up = 0;
    char line[512], out[32], name[32];
    FILE *f = fopen("/proc/net/dev", "r");
    if (!f)
        return (Net){-1, -1};
    way_out(out);
    while (fgets(line, sizeof line, f)) {
        unsigned long long d, u;
        if (sscanf(line, " %31[^:]: %llu %*u %*u %*u %*u %*u %*u %*u %llu", name, &d, &u) == 3
            && (out[0] ? strcmp(name, out) == 0 : strcmp(name, "lo") != 0)) {
            down += d;
            up += u;
        }
    }
    fclose(f);
    Net n = {-1, -1};
    /* After a change of the interface, or a counter that began again, it is not known. */
    if (was && now > was && strcmp(of, out) == 0 && down >= had_down && up >= had_up) {
        double sec = (double)(now - was) / 1000;
        n = (Net){(double)(down - had_down) / sec, (double)(up - had_up) / sec};
    }
    had_down = down;
    had_up = up;
    was = now;
    snprintf(of, sizeof of, "%s", out);
    return n;
}

/* The first line of a file about a battery, or "". */
static void about(char out[32], const char *dir, const char *name, const char *what)
{
    char path[PATH_SIZE];
    FILE *f = fmt(path, sizeof path, "%s/%s/%s", dir, name, what) ? fopen(path, "r") : NULL;
    out[0] = 0;
    if (!f)
        return;
    if (!fgets(out, 32, f))
        out[0] = 0;
    out[strcspn(out, "\n")] = 0;
    fclose(f);
}

int battery_read(bool *charging)
{
    const char *dir = getenv("DCOS_POWER"); /* for the tests */
    char v[32];
    int left = -1;
    dir = dir ? dir : "/sys/class/power_supply";
    DIR *d = opendir(dir);
    *charging = false;
    for (struct dirent *e; d && left < 0 && (e = readdir(d));) {
        about(v, dir, e->d_name, "type");
        if (e->d_name[0] == '.' || strcmp(v, "Battery") != 0)
            continue;
        about(v, dir, e->d_name, "scope"); /* a mouse has a battery too */
        if (strcmp(v, "Device") == 0)
            continue;
        about(v, dir, e->d_name, "capacity");
        left = v[0] ? iclamp(atoi(v), 0, 100) : -1;
        about(v, dir, e->d_name, "status");
        *charging = strcmp(v, "Charging") == 0 || strcmp(v, "Full") == 0 || strcmp(v, "Not charging") == 0;
    }
    if (d)
        closedir(d);
    return left;
}

typedef struct { int pid, parent, session; double used; } Process;

static int by_pid(const void *a, const void *b)
{
    int x = ((const Process *)a)->pid, y = ((const Process *)b)->pid;
    return (x > y) - (x < y);
}

/* What a process has in memory, in bytes. */
static uint64_t memory_of(int pid)
{
    char path[64], line[256];
    unsigned long long kb, pages;
    uint64_t bytes = 0;
    snprintf(path, sizeof path, "/proc/%d/smaps_rollup", pid);
    FILE *f = fopen(path, "r");
    while (f && !bytes && fgets(line, sizeof line, f))
        if (sscanf(line, "Pss: %llu", &kb) == 1)
            bytes = kb * 1024;
    if (f)
        fclose(f);
    if (bytes)
        return bytes;
    /* That of another user cannot be read. This one has all of what is shared. */
    snprintf(path, sizeof path, "/proc/%d/statm", pid);
    if (!(f = fopen(path, "r")))
        return 0;
    if (fscanf(f, "%*u %llu", &pages) == 1)
        bytes = pages * (uint64_t)sysconf(_SC_PAGESIZE);
    fclose(f);
    return bytes;
}

void sessions_read(const pid_t *of, double *used, uint64_t *memory, int n)
{
    static Process *all;
    static int cap;
    int count = 0;
    double tick = (double)sysconf(_SC_CLK_TCK);
    DIR *d = opendir("/proc");
    for (int i = 0; i < n; i++)
        used[i] = 0;
    for (int i = 0; memory && i < n; i++)
        memory[i] = 0;
    for (struct dirent *e; d && (e = readdir(d));) {
        char path[280], line[512];
        if (e->d_name[0] < '1' || e->d_name[0] > '9')
            continue;
        snprintf(path, sizeof path, "%s/stat", e->d_name);
        int fd = openat(dirfd(d), path, O_RDONLY | O_CLOEXEC);
        ssize_t k = fd < 0 ? -1 : read(fd, line, sizeof line - 1);
        if (fd >= 0)
            close(fd);
        if (k <= 0) /* it has ended */
            continue;
        line[k] = 0;
        const char *s = strrchr(line, ')'); /* the name before it may be anything */
        Process p = {.pid = atoi(e->d_name)};
        unsigned long long user, sys;
        long long users, syss; /* of its children */
        if (!s || sscanf(s + 1, " %*c %d %*d %d %*d %*d %*u %*u %*u %*u %*u %llu %llu %lld %lld", &p.parent, &p.session, &user, &sys, &users, &syss) != 6)
            continue;
        p.used = ((double)user + (double)sys + (double)users + (double)syss) / tick;
        if (count == cap)
            all = xrealloc(all, (size_t)(cap = cap ? 2 * cap : 256) * sizeof *all);
        all[count++] = p;
    }
    if (d)
        closedir(d);
    if (!count)
        return;
    qsort(all, (size_t)count, sizeof *all, by_pid);
    for (int k = 0; k < count; k++) {
        /* sudo gives a program a session of its own, so its parents are looked at too. */
        const Process *p = &all[k];
        int i = n;
        for (int up = 0; p && up < 32 && i == n; up++) {
            for (i = 0; i < n && of[i] != p->session;)
                i++;
            p = bsearch(&(Process){.pid = p->parent}, all, (size_t)count, sizeof *all, by_pid);
        }
        if (i < n)
            used[i] += all[k].used;
        if (i < n && memory)
            memory[i] += memory_of(all[k].pid);
    }
}

int disk_read(const char *dir)
{
    struct statvfs s;
    if (statvfs(dir, &s) != 0 || s.f_blocks <= s.f_bfree)
        return -1;
    double used = (double)(s.f_blocks - s.f_bfree), all = used + (double)s.f_bavail;
    return (int)(used * 100 / all + 0.5);
}
