#include "places.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { RECENT = 20, BOOKMARKS = 200 };

char **bookmarks, **recent, **layouts;
int nbookmarks, nrecent, nlayouts;

static void clear(char ***list, int *n)
{
    for (int i = 0; i < *n; i++)
        free((*list)[i]);
    free(*list);
    *list = NULL;
    *n = 0;
}

static void push(char ***list, int *n, const char *s)
{
    *list = xrealloc(*list, (size_t)(*n + 1) * sizeof **list);
    (*list)[(*n)++] = xstrdup(s);
}

/* ---- lists of folders -------------------------------------------------- */

static void bookmarks_file(char *out, size_t size) { user_file(out, size, "XDG_CONFIG_HOME", ".config", "bookmarks"); }
static void recent_file(char *out, size_t size) { user_file(out, size, "XDG_STATE_HOME", ".local/state", "folders"); }

static void read_list(const char *path, char ***list, int *n, int max)
{
    char line[PATH_SIZE];
    clear(list, n);
    FILE *f = path[0] ? fopen(path, "r") : NULL;
    if (!f)
        return;
    while (*n < max && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        if (line[0] == '/')
            push(list, n, line);
    }
    fclose(f);
}

/* Opens a file that replaces another when it is complete. */
static FILE *begin(const char *path, char *part, size_t size)
{
    char dir[PATH_SIZE];
    if (!path[0] || !fmt(part, size, "%s.part", path)) {
        errno = ENAMETOOLONG;
        return NULL;
    }
    snprintf(dir, sizeof dir, "%.*s", (int)(strrchr(path, '/') - path), path);
    return make_dirs(dir) ? fopen(part, "w") : NULL;
}

static bool finish(FILE *f, const char *part, const char *path)
{
    bool ok = !ferror(f);
    if (fclose(f) == 0 && ok && rename(part, path) == 0)
        return true;
    int e = errno;
    unlink(part);
    errno = e;
    return false;
}

static bool write_list(const char *path, char **list, int n)
{
    char part[PATH_SIZE];
    FILE *f = begin(path, part, sizeof part);
    if (!f)
        return false;
    for (int i = 0; i < n; i++)
        fprintf(f, "%s\n", list[i]);
    return finish(f, part, path);
}

void places_load(void)
{
    char path[PATH_SIZE];
    bookmarks_file(path, sizeof path);
    read_list(path, &bookmarks, &nbookmarks, BOOKMARKS);
    recent_file(path, sizeof path);
    read_list(path, &recent, &nrecent, RECENT);
}

static int find(char **list, int n, const char *s)
{
    for (int i = 0; i < n; i++)
        if (strcmp(list[i], s) == 0)
            return i;
    return -1;
}

static void take(char **list, int *n, int i)
{
    free(list[i]);
    memmove(list + i, list + i + 1, (size_t)(--*n - i) * sizeof *list);
}

static int toggle(const char *file, char ***list, int *n, const char *s)
{
    if (strchr(s, '\n')) {
        errno = EINVAL;
        return -1;
    }
    read_list(file, list, n, BOOKMARKS);
    int i = find(*list, *n, s);
    if (i >= 0) {
        take(*list, n, i);
    } else if (*n == BOOKMARKS) {
        errno = ENOSPC;
        return -1;
    } else {
        push(list, n, s);
    }
    return write_list(file, *list, *n) ? i < 0 : -1;
}

int bookmark_toggle(const char *dir)
{
    char path[PATH_SIZE];
    bookmarks_file(path, sizeof path);
    return toggle(path, &bookmarks, &nbookmarks, dir);
}

static char **trusted;
static int ntrusted;
static void run_file(char *out, size_t size) { user_file(out, size, "XDG_CONFIG_HOME", ".config", "run"); }

bool run_always(const char *file)
{
    char path[PATH_SIZE];
    run_file(path, sizeof path);
    read_list(path, &trusted, &ntrusted, BOOKMARKS);
    return find(trusted, ntrusted, file) >= 0;
}

int run_always_toggle(const char *file)
{
    char path[PATH_SIZE];
    run_file(path, sizeof path);
    return toggle(path, &trusted, &ntrusted, file);
}

void place_used(const char *dir)
{
    char path[PATH_SIZE];
    if (strchr(dir, '\n') || (nrecent && strcmp(recent[0], dir) == 0))
        return;
    recent_file(path, sizeof path);
    read_list(path, &recent, &nrecent, RECENT);
    int i = find(recent, nrecent, dir);
    if (i >= 0)
        take(recent, &nrecent, i);
    push(&recent, &nrecent, dir);
    char *s = recent[nrecent - 1];
    memmove(recent + 1, recent, (size_t)(nrecent - 1) * sizeof *recent);
    recent[0] = s;
    while (nrecent > RECENT)
        take(recent, &nrecent, nrecent - 1);
    write_list(path, recent, nrecent); /* no harm if it fails */
}

/* ---- layouts ----------------------------------------------------------- */

bool layout_good_name(const char *s)
{
    return *s && *s != '.' && *s != '@' && strlen(s) <= 60 && !strpbrk(s, "/\n");
}

static bool layout_file(char *out, size_t size, const char *name)
{
    char sub[80];
    if (!layout_good_name(name)) {
        errno = EINVAL;
        return false;
    }
    snprintf(sub, sizeof sub, "layouts/%s", name);
    user_file(out, size, "XDG_CONFIG_HOME", ".config", sub);
    return out[0] != 0;
}

static int by_name(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

void layouts_load(void)
{
    char path[PATH_SIZE];
    clear(&layouts, &nlayouts);
    user_file(path, sizeof path, "XDG_CONFIG_HOME", ".config", "layouts");
    DIR *d = path[0] ? opendir(path) : NULL;
    if (!d)
        return;
    for (struct dirent *e; (e = readdir(d)) && nlayouts < 200;) {
        size_t n = strlen(e->d_name);
        if (layout_good_name(e->d_name) && !(n > 5 && strcmp(e->d_name + n - 5, ".part") == 0))
            push(&layouts, &nlayouts, e->d_name);
    }
    closedir(d);
    if (nlayouts)
        qsort(layouts, (size_t)nlayouts, sizeof *layouts, by_name);
}

bool layout_exists(const char *name)
{
    char path[PATH_SIZE];
    return layout_file(path, sizeof path, name) && access(path, R_OK) == 0;
}

bool layout_remove(const char *name)
{
    char path[PATH_SIZE];
    return layout_file(path, sizeof path, name) && unlink(path) == 0;
}

static char *full(const char *s) /* the opposite of path_short */
{
    char path[PATH_SIZE];
    const char *home = getenv("HOME");
    if (*s == '~' && (!s[1] || s[1] == '/') && home && fmt(path, sizeof path, "%s%s", home, s + 1))
        return xstrdup(path);
    return xstrdup(s);
}

bool layout_read(const char *name, Layout *l)
{
    char path[PATH_SIZE], line[PATH_SIZE + 40];
    *l = (Layout){.split = 40, .upper = 60, .left = 50, .below = -1};
    FILE *f = layout_file(path, sizeof path, name) ? fopen(path, "r") : NULL;
    if (!f)
        return false;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        char *v = strchr(line, '=');
        if (line[0] == '#' || !v)
            continue;
        *v++ = 0;
        v += *v == ' '; /* one: a name may begin with another */
        char *k = trim(line);
        LayoutProgram *p = l->n ? &l->program[l->n - 1] : NULL;
        if (!strcmp(k, "folder")) {
            char *s = full(v);
            fmt(l->dir, sizeof l->dir, "%s", s);
            free(s);
        } else if (!strcmp(k, "split")) {
            l->split = iclamp(atoi(v), 15, 80);
        } else if (!strcmp(k, "upper")) {
            l->upper = iclamp(atoi(v), 10, 90);
        } else if (!strcmp(k, "left")) { /* only if they are side by side */
            l->left = iclamp(atoi(v), 10, 90);
            l->beside = true;
        } else if (!strcmp(k, "program") && l->n < LAYOUT_MAX) {
            l->program[l->n++] = (LayoutProgram){xstrdup(trim(v)), NULL, NULL, NULL};
        } else if (!strcmp(k, "file") && p && !p->file) {
            p->file = full(v);
        } else if (!strcmp(k, "in") && p && !p->dir) {
            p->dir = full(v);
        } else if (!strcmp(k, "called") && p && !p->label) {
            p->label = xstrdup(trim(v));
        } else if (!strcmp(k, "show")) {
            int a = 1, b = 0;
            sscanf(v, "%d %d", &a, &b);
            l->above = a - 1;
            l->below = b - 1;
        } else if (!strcmp(k, "keys")) {
            l->in_program = strcmp(v, "files") != 0;
            l->below_first = !strcmp(v, "lower");
        }
    }
    fclose(f);
    l->above = iclamp(l->above, 0, imax(l->n - 1, 0));
    if (l->below >= l->n || l->below == l->above)
        l->below = -1;
    for (int i = 0; i < l->n; i++)
        if (!l->program[i].dir)
            l->program[i].dir = xstrdup(l->dir);
    return true;
}

static void put(FILE *f, const char *key, const char *path)
{
    char s[PATH_SIZE];
    path_short(s, sizeof s, path);
    fprintf(f, "%s = %s\n", key, s);
}

bool layout_write(const char *name, const Layout *l)
{
    char path[PATH_SIZE], part[PATH_SIZE];
    FILE *f = layout_file(path, sizeof path, name) ? begin(path, part, sizeof part) : NULL;
    if (!f)
        return false;
    put(f, "folder", l->dir);
    fprintf(f, "split = %d\nupper = %d\n", l->split, l->upper);
    if (l->beside)
        fprintf(f, "left = %d\n", l->left);
    for (int i = 0; i < l->n; i++) {
        fprintf(f, "\nprogram = %s\n", l->program[i].name);
        if (l->program[i].file)
            put(f, "file", l->program[i].file);
        put(f, "in", l->program[i].dir);
        if (l->program[i].label)
            fprintf(f, "called = %s\n", l->program[i].label);
    }
    if (l->n)
        fprintf(f, "\nshow = %d", l->above + 1);
    if (l->n && l->below >= 0)
        fprintf(f, " %d", l->below + 1);
    fprintf(f, "\nkeys = %s\n", !l->in_program ? "files" : l->below_first ? "lower" : "program");
    return finish(f, part, path);
}

void layout_free(Layout *l)
{
    for (int i = 0; i < l->n; i++) {
        free(l->program[i].name);
        free(l->program[i].file);
        free(l->program[i].dir);
        free(l->program[i].label);
    }
    l->n = 0;
}
