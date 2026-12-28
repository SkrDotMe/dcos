#include "rename.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct { char *from, *to; } Step;

static char *beside(const char *path, const char *name)
{
    size_t dir = (size_t)(strrchr(path, '/') + 1 - path);
    char *s = xmalloc(dir + strlen(name) + 1);
    memcpy(s, path, dir);
    strcpy(s + dir, name);
    return s;
}

static bool good(char *const *names, int n, char *why, size_t size)
{
    for (int i = 0; i < n; i++)
        if (!names[i][0] || strchr(names[i], '/') || !strcmp(names[i], ".") || !strcmp(names[i], "..")) {
            snprintf(why, size, "line %d is not a name", i + 1);
            return false;
        }
    return true;
}

/* Puts the renames in an order where each new name is free when its turn comes. In a
 * ring, such as when two change names, one waits under a name of ours. */
static Step *in_order(Step *todo, int n, int *nsteps)
{
    Step *out = xcalloc((size_t)n * 2 + 1, sizeof *out);
    int k = 0, rings = 0;
    for (bool down = true; n; down = !down) { /* a row of names is ready in one round from its end */
        int before = n;
        for (int j = 0; j < before; j++) {
            int i = down ? before - 1 - j : j;
            bool is_free = todo[i].from != NULL;
            for (int m = 0; m < before && is_free; m++)
                is_free = m == i || !todo[m].from || strcmp(todo[m].from, todo[i].to) != 0;
            if (is_free) {
                out[k++] = todo[i];
                todo[i].from = NULL;
                n--;
            }
        }
        int left = 0;
        for (int i = 0; i < before; i++)
            if (todo[i].from)
                todo[left++] = todo[i];
        if (n == before) {
            char name[64];
            snprintf(name, sizeof name, ".dcos-%d-%d.name", (int)getpid(), rings++);
            char *wait = beside(todo[0].from, name);
            out[k++] = (Step){todo[0].from, xstrdup(wait)};
            todo[0].from = wait;
        }
    }
    *nsteps = k;
    return out;
}

int rename_many(char *const *paths, char *const *names, int n, JobItem **undo, int *nundo, char *why, size_t size)
{
    *undo = NULL;
    *nundo = 0;
    if (!good(names, n, why, size))
        return -1;
    Step *todo = xcalloc((size_t)n + 1, sizeof *todo);
    int changed = 0, nsteps, done = 0;
    for (int i = 0; i < n; i++)
        if (strcmp(path_base(paths[i]), names[i]) != 0)
            todo[changed++] = (Step){xstrdup(paths[i]), beside(paths[i], names[i])};
    for (int i = 0; i < changed; i++)
        for (int k = 0; k < i; k++)
            if (strcmp(todo[i].to, todo[k].to) == 0) {
                snprintf(why, size, "two would be %.200s", path_base(todo[i].to));
                for (int m = 0; m < changed; m++) {
                    free(todo[m].from);
                    free(todo[m].to);
                }
                free(todo);
                return -1;
            }
    Step *step = in_order(todo, changed, &nsteps);
    free(todo);
    while (done < nsteps && rename_new(step[done].from, step[done].to) == 0)
        done++;
    bool ok = done == nsteps;
    if (!ok) {
        snprintf(why, size, "%.200s: %s", path_base(step[done].to), errno == EEXIST ? "there is one with that name already" : strerror(errno));
        while (done > 0 && rename_new(step[done - 1].to, step[done - 1].from) == 0)
            done--;
        if (done) { /* somebody else has been here meanwhile */
            size_t at = strlen(why);
            snprintf(why + at, size - at, ". %d could not be put back", done);
        }
    }
    /* What was done and is not undone can be undone later. */
    *undo = xcalloc((size_t)nsteps + 1, sizeof **undo);
    for (int i = nsteps - 1; i >= 0; i--) {
        if (i < done) {
            (*undo)[(*nundo)++] = (JobItem){.from = step[i].to, .to = step[i].from};
        } else {
            free(step[i].from);
            free(step[i].to);
        }
    }
    free(step);
    return ok ? changed : -1;
}
