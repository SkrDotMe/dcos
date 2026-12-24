#include "files.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static void free_entries(Entry *e, int n)
{
    for (int i = 0; i < n; i++)
        free(e[i].name);
    free(e);
}

/* Without regard to case, and numbers by their value: a2 before a10. */
static int by_name(const char *a, const char *b)
{
    const char *a0 = a, *b0 = b;
    while (*a && *b) {
        if (isdigit((unsigned char)*a) && isdigit((unsigned char)*b)) {
            a += strspn(a, "0");
            b += strspn(b, "0");
            size_t m = strspn(a, "0123456789"), n = strspn(b, "0123456789");
            if (m != n)
                return m < n ? -1 : 1;
            int c = strncmp(a, b, m);
            if (c)
                return c;
            a += m;
            b += n;
            continue;
        }
        int x = tolower((unsigned char)*a), y = tolower((unsigned char)*b);
        if (x != y)
            return x - y;
        a++, b++;
    }
    if (*a || *b)
        return *a ? 1 : -1;
    return strcmp(a0, b0);
}

static const Files *sorting;

static int compare(const void *pa, const void *pb)
{
    const Entry *a = &sorting->all[*(const int *)pa], *b = &sorting->all[*(const int *)pb];
    if (a->parent != b->parent)
        return a->parent < b->parent ? -1 : 1;
    if (a->dir != b->dir)
        return a->dir ? -1 : 1;
    int c = 0;
    switch (sorting->sort) {
    case SORT_SIZE: c = a->dir ? 0 : a->size > b->size ? -1 : a->size < b->size; break;
    case SORT_TIME: c = a->mtime > b->mtime ? -1 : a->mtime < b->mtime; break;
    case SORT_KIND: c = a->dir ? 0 : strcasecmp(path_ext(path_base(a->name)), path_ext(path_base(b->name))); break;
    default: break;
    }
    return c ? c : by_name(a->name, b->name);
}

Entry *files_at(const Files *f, int row)
{
    return row >= 0 && row < f->nv ? &f->all[f->view[row]] : NULL;
}

Entry *files_current(const Files *f) { return files_at(f, f->cur); }

bool files_select(Files *f, const char *name)
{
    for (int i = 0; i < f->nv; i++)
        if (strcmp(f->all[f->view[i]].name, name) == 0) {
            f->cur = i;
            return true;
        }
    return false;
}

void files_move(Files *f, int by)
{
    f->cur = iclamp(f->cur + by, 0, imax(f->nv - 1, 0));
}

void files_scroll(Files *f, int rows)
{
    if (f->cur < f->top)
        f->top = f->cur;
    if (f->cur >= f->top + rows)
        f->top = f->cur - rows + 1;
    f->top = iclamp(f->top, 0, imax(f->nv - rows, 0));
}

/* Puts the files of a folder in the view, each opened folder followed by its own.
 * rows are sorted by the folder, and those of folder k begin at first[k + 1]. */
static void put_folder(Files *f, const int *rows, int n, const int *first, int parent)
{
    for (int i = first[parent + 1]; i >= 0 && i < n && f->all[rows[i]].parent == parent; i++) {
        f->view[f->nv++] = rows[i];
        if (f->all[rows[i]].opened)
            put_folder(f, rows, n, first, rows[i]);
    }
}

void files_arrange(Files *f)
{
    Entry *e = files_current(f);
    char *name = e ? xstrdup(e->name) : NULL;
    size_t n = (size_t)imax(f->n, 1);
    f->view = xrealloc(f->view, n * sizeof *f->view);
    f->nv = 0;
    bool *seen = xcalloc(n, sizeof *seen), *shown = xcalloc(n, sizeof *shown);
    int *rows = xmalloc(n * sizeof *rows), *first = xmalloc((n + 1) * sizeof *first), m = 0;
    for (int i = 0; i < f->n; i++) /* a folder comes before what is in it */
        seen[i] = (f->hidden || path_base(f->all[i].name)[0] != '.') && (f->all[i].parent < 0 || seen[f->all[i].parent]);
    for (int i = f->n - 1; i >= 0; i--) {
        const Entry *a = &f->all[i];
        shown[i] = seen[i] && (shown[i] || !f->filter[0] || strcasestr(path_base(a->name), f->filter));
        if (shown[i] && a->parent >= 0)
            shown[a->parent] = true; /* a match is seen in its folder */
    }
    for (int i = 0; i < f->n; i++)
        if (shown[i])
            rows[m++] = i;
        else
            f->all[i].marked = false; /* nothing is done to files that are not seen */
    sorting = f;
    qsort(rows, (size_t)m, sizeof *rows, compare);
    for (size_t i = 0; i <= n; i++)
        first[i] = -1;
    for (int i = m - 1; i >= 0; i--)
        first[f->all[rows[i]].parent + 1] = i;
    put_folder(f, rows, m, first, -1);
    free(seen);
    free(shown);
    free(rows);
    free(first);
    if (!name || !files_select(f, name))
        files_move(f, 0);
    free(name);
    /* Not on a folder that is there only because of what is in it. */
    e = files_current(f);
    if (e && f->filter[0] && !strcasestr(path_base(e->name), f->filter))
        for (int i = 0; i < f->nv; i++)
            if (strcasestr(path_base(files_at(f, i)->name), f->filter)) {
                f->cur = i;
                break;
            }
}

static int find_open(const Files *f, const char *path)
{
    for (int i = 0; i < f->nopen; i++)
        if (strcmp(f->open[i], path) == 0)
            return i;
    return -1;
}

bool files_fold(Files *f, const Entry *e, bool open)
{
    char path[PATH_SIZE];
    if (!e->dir || !path_join(path, sizeof path, f->dir, e->name))
        return false;
    int i = find_open(f, path);
    if (open && i < 0) {
        f->open = xrealloc(f->open, (size_t)(f->nopen + 1) * sizeof *f->open);
        f->open[f->nopen++] = xstrdup(path);
    } else if (!open && i >= 0) {
        free(f->open[i]);
        f->open[i] = f->open[--f->nopen];
    }
    return files_load(f, f->dir);
}

bool files_marked_above(const Files *f, const Entry *e)
{
    for (int i = e->parent; i >= 0; i = f->all[i].parent)
        if (f->all[i].marked)
            return true;
    return false;
}

static int by_text(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

typedef struct { Entry *all; int n, cap; } List;

/* Adds the files of a folder. parent: its place in the list, or -1. */
static bool read_folder(List *l, const char *dir, int parent)
{
    int fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    DIR *d = fd >= 0 ? fdopendir(fd) : NULL;
    if (!d) {
        int e = errno;
        if (fd >= 0)
            close(fd);
        errno = e;
        return false;
    }
    struct dirent *de;
    while ((de = readdir(d))) {
        char path[PATH_SIZE];
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
            continue;
        struct stat st;
        if (fstatat(fd, de->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0)
            continue; /* it is gone already */
        if (!fmt(path, sizeof path, "%s%s%s", parent < 0 ? "" : l->all[parent].name, parent < 0 ? "" : "/", de->d_name))
            continue;
        if (l->n == l->cap)
            l->all = xrealloc(l->all, (size_t)(l->cap = l->cap ? l->cap * 2 : 64) * sizeof *l->all);
        Entry *e = &l->all[l->n++];
        *e = (Entry){.name = xstrdup(path), .link = S_ISLNK(st.st_mode), .parent = parent,
                     .depth = parent < 0 ? 0 : l->all[parent].depth + 1};
        if (e->link) {
            struct stat to;
            if (fstatat(fd, de->d_name, &to, 0) == 0)
                st = to;
            else
                e->broken = true;
        }
        e->dir = S_ISDIR(st.st_mode);
        e->size = (uint64_t)st.st_size;
        e->mtime = st.st_mtime;
        e->mode = st.st_mode;
    }
    closedir(d);
    return true;
}

bool files_load(Files *f, const char *dir)
{
    List l = {0};
    char path[PATH_SIZE];
    if (!read_folder(&l, dir, -1))
        return false;
    for (int i = 0; i < l.n && f->nopen; i++) /* it grows: a folder in an opened one may be open too */
        if (l.all[i].dir && path_join(path, sizeof path, dir, l.all[i].name) && find_open(f, path) >= 0) {
            bool opened = read_folder(&l, path, i); /* this may move the list */
            l.all[i].opened = opened;
        }
    Entry *all = l.all;
    int n = l.n;

    bool again = strcmp(dir, f->dir) == 0;
    if (again) {
        int m = 0;
        char **was = xmalloc((size_t)imax(f->n, 1) * sizeof *was);
        for (int i = 0; i < f->n; i++)
            if (f->all[i].marked)
                was[m++] = f->all[i].name;
        qsort(was, (size_t)m, sizeof *was, by_text);
        for (int i = 0; i < n && m; i++)
            all[i].marked = bsearch(&all[i].name, was, (size_t)m, sizeof *was, by_text) != NULL;
        free(was);
    }
    Entry *cur = again ? files_current(f) : NULL;
    char *name = cur ? xstrdup(cur->name) : NULL;
    int row = f->cur;
    free_entries(f->all, f->n);
    f->all = all;
    f->n = n;
    f->nv = 0;
    f->cur = 0;
    if (!again) {
        f->top = 0;
        f->filter[0] = 0;
        if (dir != f->dir)
            fmt(f->dir, sizeof f->dir, "%s", dir);
    }
    files_arrange(f);
    if (again && (!name || !files_select(f, name))) { /* the file is gone: stay in the same place */
        f->cur = 0;
        files_move(f, row);
    }
    free(name);
    return true;
}

int files_marked(const Files *f)
{
    int n = 0;
    for (int i = 0; i < f->n; i++)
        n += f->all[i].marked;
    return n;
}

void files_free(Files *f)
{
    free_entries(f->all, f->n);
    free(f->view);
    for (int i = 0; i < f->nopen; i++)
        free(f->open[i]);
    free(f->open);
    *f = (Files){0};
}
