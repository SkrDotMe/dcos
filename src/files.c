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
    if (a->dir != b->dir)
        return a->dir ? -1 : 1;
    int c = 0;
    switch (sorting->sort) {
    case SORT_SIZE: c = a->dir ? 0 : a->size > b->size ? -1 : a->size < b->size; break;
    case SORT_TIME: c = a->mtime > b->mtime ? -1 : a->mtime < b->mtime; break;
    case SORT_KIND: c = a->dir ? 0 : strcasecmp(path_ext(a->name), path_ext(b->name)); break;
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

void files_arrange(Files *f)
{
    Entry *e = files_current(f);
    char *name = e ? xstrdup(e->name) : NULL;
    f->view = xrealloc(f->view, (size_t)imax(f->n, 1) * sizeof *f->view);
    f->nv = 0;
    for (int i = 0; i < f->n; i++) {
        bool dot = f->all[i].name[0] == '.';
        bool shown = (f->hidden || !dot) && (!f->filter[0] || strcasestr(f->all[i].name, f->filter));
        if (shown)
            f->view[f->nv++] = i;
        else
            f->all[i].marked = false; /* nothing is done to files that are not seen */
    }
    sorting = f;
    qsort(f->view, (size_t)f->nv, sizeof *f->view, compare);
    if (!name || !files_select(f, name))
        files_move(f, 0);
    free(name);
}

static int by_text(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

bool files_load(Files *f, const char *dir)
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
    Entry *all = NULL;
    int n = 0, cap = 0;
    struct dirent *de;
    while ((de = readdir(d))) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
            continue;
        struct stat st;
        if (fstatat(fd, de->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0)
            continue; /* it is gone already */
        if (n == cap)
            all = xrealloc(all, (size_t)(cap = cap ? cap * 2 : 64) * sizeof *all);
        Entry *e = &all[n++];
        *e = (Entry){.name = xstrdup(de->d_name), .link = S_ISLNK(st.st_mode)};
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
    *f = (Files){0};
}
