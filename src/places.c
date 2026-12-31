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

static void read_lines(const char *path, char ***list, int *n, int max, bool paths)
{
    char line[PATH_SIZE];
    clear(list, n);
    FILE *f = path[0] ? fopen(path, "r") : NULL;
    if (!f)
        return;
    while (*n < max && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        if (paths ? line[0] == '/' : line[0] != 0)
            push(list, n, line);
    }
    fclose(f);
}

static void read_list(const char *path, char ***list, int *n, int max) { read_lines(path, list, n, max, true); }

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

static void parts_file(char *out, size_t size) { user_file(out, size, "XDG_STATE_HOME", ".local/state", "parts"); }

void parts_known(char *out, size_t size)
{
    char path[PATH_SIZE];
    parts_file(path, sizeof path);
    FILE *f = path[0] ? fopen(path, "r") : NULL;
    if (!f || !fgets(out, (int)size, f))
        out[0] = 0;
    out[strcspn(out, "\n")] = 0;
    if (f)
        fclose(f);
}

bool parts_keep(const char *names)
{
    char path[PATH_SIZE], part[PATH_SIZE];
    parts_file(path, sizeof path);
    FILE *f = begin(path, part, sizeof part);
    if (!f)
        return false;
    fprintf(f, "%s\n", names);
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

/* ---- what is used in the search ---------------------------------------- */

enum { USED = 60, LATELY = 5 };
static char **used; /* the last one first, and each as many times as it has been used */
static int nused;
static void used_file(char *out, size_t size) { user_file(out, size, "XDG_STATE_HOME", ".local/state", "used"); }

void used_load(void)
{
    char path[PATH_SIZE];
    used_file(path, sizeof path);
    read_lines(path, &used, &nused, USED, false);
}

void used_add(const char *name)
{
    char path[PATH_SIZE];
    if (!*name || strchr(name, '\n'))
        return;
    used_load(); /* another dcos may have written it */
    push(&used, &nused, name);
    char *s = used[nused - 1];
    memmove(used + 1, used, (size_t)(nused - 1) * sizeof *used);
    used[0] = s;
    while (nused > USED)
        take(used, &nused, nused - 1);
    used_file(path, sizeof path);
    write_list(path, used, nused); /* no harm if it fails */
}

int used_times(const char *name)
{
    int n = 0;
    for (int i = 0; i < nused; i++)
        n += strcmp(used[i], name) == 0;
    return n;
}

int used_place(const char *name)
{
    int place = 0;
    for (int i = 0; i < nused && place < LATELY; i++) {
        if (strcmp(used[i], name) == 0)
            return place;
        place += find(used, i, used[i]) < 0; /* the same one again is not another */
    }
    return -1;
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

/* The programs of a tab: "1 | (2 / 3)" is 1 at the left side of 2, which is above 3.
 * What is not understood is left out. */
static void read_tab(LayoutTab *t, const char *s)
{
    int half = 0, i = 0;
    bool in = false; /* parentheses */
    *t = (LayoutTab){.cell = {{-1, -1}, {-1, -1}}, .sizes = {50, 50, 50}};
    for (; *s; s++) {
        if (*s >= '0' && *s <= '9') {
            char *end;
            long n = strtol(s, &end, 10);
            if (half < 2 && i < 2)
                t->cell[half][i] = n >= 1 && n <= LAYOUT_MAX ? (int)n - 1 : -1;
            s = end - 1;
        } else if (*s == '(' || *s == ')') {
            in = *s == '(';
        } else if (*s == '|' || *s == '/') {
            if (in) {
                i++;
                t->beside = *s == '/';
            } else {
                half++;
                i = 0;
                t->beside = *s == '|';
            }
        }
    }
}

bool layout_read(const char *name, Layout *l)
{
    int above = 0, below = -1, upper = 50, left = 0; /* in files of the versions before 0.31 */
    char path[PATH_SIZE], line[PATH_SIZE + 40];
    *l = (Layout){.split = 40};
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
            upper = iclamp(atoi(v), 10, 90);
        } else if (!strcmp(k, "left")) { /* only if they are side by side */
            left = iclamp(atoi(v), 10, 90);
        } else if (!strcmp(k, "tab") && l->ntabs < LAYOUT_MAX) {
            read_tab(&l->tab[l->ntabs++], v);
        } else if (!strcmp(k, "sizes") && l->ntabs) {
            int *to = l->tab[l->ntabs - 1].sizes;
            sscanf(v, "%d %d %d", to, to + 1, to + 2);
            for (int i = 0; i < 3; i++)
                to[i] = iclamp(to[i], 10, 90);
        } else if (!strcmp(k, "named") && l->ntabs) {
            snprintf(l->tab[l->ntabs - 1].label, sizeof l->tab[0].label, "%s", trim(v));
        } else if (!strcmp(k, "group") && l->ntabs) {
            snprintf(l->tab[l->ntabs - 1].group, sizeof l->tab[0].group, "%s", trim(v));
        } else if (!strcmp(k, "color") && l->ntabs) {
            l->tab[l->ntabs - 1].color = iclamp(atoi(v), 1, 8) - 1;
        } else if (!strcmp(k, "folded") && l->ntabs) {
            l->tab[l->ntabs - 1].folded = !strcmp(trim(v), "yes");
        } else if (!strcmp(k, "program") && l->n < LAYOUT_MAX) {
            l->program[l->n++] = (LayoutProgram){.name = xstrdup(trim(v))};
        } else if (!strcmp(k, "file") && p && !p->file) {
            p->file = full(v);
        } else if (!strcmp(k, "in") && p && !p->dir) {
            p->dir = full(v);
        } else if (!strcmp(k, "called") && p && !p->label) {
            p->label = xstrdup(trim(v));
        } else if (!strcmp(k, "typed") && p && !p->typed) {
            p->typed = xstrdup(v);
        } else if (!strcmp(k, "runs") && p) {
            p->runs = !strcmp(trim(v), "yes");
        } else if (!strcmp(k, "show")) {
            int a = 1, b = 0;
            sscanf(v, "%d %d", &a, &b);
            l->show = above = a - 1;
            below = b - 1;
        } else if (!strcmp(k, "keys")) {
            l->in_program = strcmp(v, "files") != 0;
            if (!strcmp(v, "lower"))
                l->show = below;
        }
    }
    fclose(f);
    l->show = iclamp(l->show, 0, imax(l->n - 1, 0));
    bool placed[LAYOUT_MAX] = {false};
    for (int i = 0; i < l->ntabs; i++)
        for (int k = 0; k < 4; k++) {
            int *p = &l->tab[i].cell[k / 2][k % 2];
            if (*p >= l->n || (*p >= 0 && placed[*p])) /* only once */
                *p = -1;
            if (*p >= 0)
                placed[*p] = true;
        }
    if (!l->ntabs && above >= 0 && above < l->n && below >= 0 && below < l->n && above != below)
        placed[below] = true;
    else
        below = -1;
    for (int i = 0; i < l->n && l->ntabs < LAYOUT_MAX; i++)
        if (!placed[i])
            l->tab[l->ntabs++] = (LayoutTab){.cell = {{i, -1}, {i == above ? below : -1, -1}}, .beside = left > 0,
                                             .sizes = {left ? left : upper, 50, 50}};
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

static void write_tab(FILE *f, const LayoutTab *t)
{
    char half[2][40];
    int n = 0;
    for (int i = 0; i < 2; i++) {
        int a = t->cell[i][0], b = t->cell[i][1];
        if (a >= 0 && b >= 0)
            snprintf(half[n++], sizeof half[0], "(%d %c %d)", a + 1, t->beside ? '/' : '|', b + 1);
        else if (a >= 0 || b >= 0)
            snprintf(half[n++], sizeof half[0], "%d", (a >= 0 ? a : b) + 1);
    }
    if (!n)
        return;
    fprintf(f, "\ntab = %s", half[0]);
    if (n > 1)
        fprintf(f, " %c %s", t->beside ? '|' : '/', half[1]);
    if (n > 1 || half[0][0] == '(')
        fprintf(f, "\nsizes = %d %d %d", t->sizes[0], t->sizes[1], t->sizes[2]);
    fprintf(f, "\n");
    if (t->label[0])
        fprintf(f, "named = %s\n", t->label);
    if (t->group[0])
        fprintf(f, "group = %s\ncolor = %d\n%s", t->group, t->color + 1, t->folded ? "folded = yes\n" : "");
}

bool layout_write(const char *name, const Layout *l)
{
    char path[PATH_SIZE], part[PATH_SIZE];
    FILE *f = layout_file(path, sizeof path, name) ? begin(path, part, sizeof part) : NULL;
    if (!f)
        return false;
    put(f, "folder", l->dir);
    fprintf(f, "split = %d\n", l->split);
    for (int i = 0; i < l->n; i++) {
        fprintf(f, "\nprogram = %s\n", l->program[i].name);
        if (l->program[i].file)
            put(f, "file", l->program[i].file);
        put(f, "in", l->program[i].dir);
        if (l->program[i].label)
            fprintf(f, "called = %s\n", l->program[i].label);
        if (l->program[i].typed)
            fprintf(f, "typed = %s\n%s", l->program[i].typed, l->program[i].runs ? "runs = yes\n" : "");
    }
    for (int i = 0; i < l->ntabs; i++)
        write_tab(f, &l->tab[i]);
    if (l->n)
        fprintf(f, "\nshow = %d", l->show + 1);
    fprintf(f, "\nkeys = %s\n", l->in_program ? "program" : "files");
    return finish(f, part, path);
}

void layout_free(Layout *l)
{
    for (int i = 0; i < l->n; i++) {
        free(l->program[i].name);
        free(l->program[i].file);
        free(l->program[i].dir);
        free(l->program[i].label);
        free(l->program[i].typed);
    }
    l->n = 0;
}
