#include "load.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>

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

int disk_read(const char *dir)
{
    struct statvfs s;
    if (statvfs(dir, &s) != 0 || s.f_blocks <= s.f_bfree)
        return -1;
    double used = (double)(s.f_blocks - s.f_bfree), all = used + (double)s.f_bavail;
    return (int)(used * 100 / all + 0.5);
}
