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
    case SORT_SIZE: {
        uint64_t x = a->dir ? a->sum : a->size, y = b->dir ? b->sum : b->size;
        c = x > y ? -1 : x < y;
        break;
    }
    case SORT_TIME: c = a->mtime > b->mtime ? -1 : a->mtime < b->mtime; break;
    case SORT_KIND: c = a->dir ? 0 : strcasecmp(path_ext(path_base(a->name)), path_ext(path_base(b->name))); break;
    default: break;
    }
    c = c ? c : by_name(a->name, b->name);
    return c ? c : a->line - b->line;
}

Entry *files_at(const Files *f, int row)
{
    return row >= 0 && row < f->nv ? &f->all[f->view[row]] : NULL;
}

Entry *files_current(const Files *f) { return files_at(f, f->cur); }

/* line 0: any of them */
static bool select_row(Files *f, const char *name, int line)
{
    for (int i = 0; i < f->nv; i++) {
        const Entry *e = &f->all[f->view[i]];
        if ((!line || e->line == line) && strcmp(e->name, name) == 0) {
            f->cur = i;
            return true;
        }
    }
    return false;
}

bool files_select(Files *f, const char *name) { return select_row(f, name, 0); }

const char *files_label(const Files *f, const Entry *e)
{
    return f->flat && e->parent < 0 ? e->name : path_base(e->name);
}

void files_mark(Files *f, const Entry *e, bool on)
{
    for (int i = 0; i < f->n; i++)
        if (&f->all[i] == e || (e->line && strcmp(f->all[i].name, e->name) == 0))
            f->all[i].marked = on;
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
    int line = e ? e->line : 0;
    size_t n = (size_t)imax(f->n, 1);
    f->view = xrealloc(f->view, n * sizeof *f->view);
    f->nv = 0;
    bool *seen = xcalloc(n, sizeof *seen), *shown = xcalloc(n, sizeof *shown);
    int *rows = xmalloc(n * sizeof *rows), *first = xmalloc((n + 1) * sizeof *first), m = 0;
    for (int i = 0; i < f->n; i++) /* a folder comes before what is in it */
        seen[i] = (f->hidden || (f->flat && f->all[i].parent < 0) || path_base(f->all[i].name)[0] != '.') && (f->all[i].parent < 0 || seen[f->all[i].parent]);
    for (int i = f->n - 1; i >= 0; i--) {
        const Entry *a = &f->all[i];
        shown[i] = seen[i] && (shown[i] || !f->filter[0] || strcasestr(files_label(f, a), f->filter));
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
    if (!name || !select_row(f, name, line))
        files_move(f, 0);
    free(name);
    /* Not on a folder that is there only because of what is in it. */
    e = files_current(f);
    if (e && f->filter[0] && !strcasestr(files_label(f, e), f->filter))
        for (int i = 0; i < f->nv; i++)
            if (strcasestr(files_label(f, files_at(f, i)), f->filter)) {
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

/* st: what lstat said. fd: the folder that name is in. */
static void take_stat(Entry *e, struct stat st, int fd, const char *name)
{
    e->link = S_ISLNK(st.st_mode);
    if (e->link) {
        struct stat to;
        if (fstatat(fd, name, &to, 0) == 0)
            st = to;
        else
            e->broken = true;
    }
    e->dir = S_ISDIR(st.st_mode);
    e->size = (uint64_t)st.st_size;
    e->mtime = st.st_mtime;
    e->mode = st.st_mode;
}

static Entry *add(List *l)
{
    if (l->n == l->cap)
        l->all = xrealloc(l->all, (size_t)(l->cap = l->cap ? l->cap * 2 : 64) * sizeof *l->all);
    return &l->all[l->n++];
}

/* Adds the files that the list is limited to. */
static bool read_only(List *l, const Files *f)
{
    int fd = open(f->dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0)
        return false;
    for (int i = 0; i < f->nonly; i++) {
        const Row *r = &f->only[i];
        struct stat st;
        Entry e = {.parent = -1, .line = r->line};
        if (l->n && r->line && strcmp(l->all[l->n - 1].name, r->name) == 0) { /* another line of it */
            e = l->all[l->n - 1];
            e.line = r->line;
        } else if (fstatat(fd, r->name, &st, AT_SYMLINK_NOFOLLOW) == 0) {
            take_stat(&e, st, fd, r->name);
        } else if (r->line) {
            continue;
        } else {
            e.gone = e.broken = true;
        }
        e.name = xstrdup(r->name);
        *add(l) = e;
    }
    close(fd);
    return true;
}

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
        Entry *e = add(l);
        *e = (Entry){.name = xstrdup(path), .parent = parent, .depth = parent < 0 ? 0 : l->all[parent].depth + 1};
        take_stat(e, st, fd, de->d_name);
    }
    closedir(d);
    return true;
}

void files_count(Files *f)
{
    char path[PATH_SIZE];
    for (int i = 0; i < f->n; i++)
        if (f->all[i].dir && path_join(path, sizeof path, f->dir, f->all[i].name))
            f->all[i].counted = sizes_of(path, &f->all[i].sum);
    files_arrange(f);
}

static void free_only(Files *f)
{
    for (int i = 0; i < f->nonly; i++)
        free(f->only[i].name);
    free(f->only);
    f->only = NULL;
    f->nonly = 0;
    f->flat = false;
}

bool files_show_only(Files *f, const Row *rows, int n)
{
    free_only(f);
    f->flat = rows != NULL;
    if (n)
        f->only = xmalloc((size_t)n * sizeof *f->only);
    for (int i = 0; i < n; i++)
        f->only[f->nonly++] = (Row){xstrdup(rows[i].name), rows[i].line};
    return files_load(f, f->dir);
}

bool files_load(Files *f, const char *dir)
{
    List l = {0};
    char path[PATH_SIZE];
    bool again = strcmp(dir, f->dir) == 0;
    if (!(f->flat && again ? read_only(&l, f) : read_folder(&l, dir, -1)))
        return false;
    if (!again)
        free_only(f);
    for (int i = 0; i < l.n && f->nopen; i++) /* it grows: a folder in an opened one may be open too */
        if (l.all[i].dir && path_join(path, sizeof path, dir, l.all[i].name) && find_open(f, path) >= 0) {
            bool opened = read_folder(&l, path, i); /* this may move the list */
            l.all[i].opened = opened;
        }
    Entry *all = l.all;
    int n = l.n;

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
    int row = f->cur, line = cur ? cur->line : 0;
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
    files_count(f);
    if (again && (!name || !(select_row(f, name, line) || files_select(f, name)))) { /* the file is gone: stay in the same place */
        f->cur = 0;
        files_move(f, row);
    }
    free(name);
    return true;
}

int files_marked(const Files *f)
{
    int n = 0, last = -1;
    for (int i = 0; i < f->n; i++)
        if (f->all[i].marked) { /* the lines of a file come one after another */
            n += last < 0 || !f->all[i].line || strcmp(f->all[i].name, f->all[last].name) != 0;
            last = i;
        }
    return n;
}

void files_free(Files *f)
{
    free_entries(f->all, f->n);
    free(f->view);
    for (int i = 0; i < f->nopen; i++)
        free(f->open[i]);
    free(f->open);
    free_only(f);
    *f = (Files){0};
}
