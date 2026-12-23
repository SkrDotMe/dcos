#include "load.h"

#include <stdio.h>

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
