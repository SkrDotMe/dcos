/* files.h - the list of files in a folder */
#ifndef DCOS_FILES_H
#define DCOS_FILES_H

#include <sys/types.h>
#include <time.h>

#include "sizes.h"
#include "util.h"

typedef struct {
    char *name;      /* from the folder of the list: of a tree also "src/main.c" */
    uint64_t size;
    time_t mtime;
    mode_t mode;     /* of the target, when it is a link that works */
    bool dir, link, broken, marked;
    bool gone;       /* only in a list that names it: it has been removed */
    bool opened;     /* a folder whose files are in the list */
    int parent, depth; /* the folder it is in, as an index of all, or -1 */
    Counted counted; /* a folder whose files have been counted */
    uint64_t sum;    /* and how much there is */
    int line;        /* where the text that was looked for is, or 0 */
} Entry;

typedef struct { char *name; int line; } Row; /* a name as in Entry */

typedef enum { SORT_NAME, SORT_SIZE, SORT_TIME, SORT_KIND, SORTS } Sort;

typedef struct {
    char dir[PATH_SIZE];
    Entry *all;
    int n;
    int *view;       /* those that are shown, as indexes of all */
    int nv;
    int cur, top;    /* in view */
    bool hidden;     /* names that begin with a dot are shown */
    Sort sort;
    char filter[128];
    char **open;     /* the folders that are opened in place, as whole paths */
    int nopen;
    bool flat;       /* the list has only these, from the folders below too */
    Row *only;
    int nonly;
} Files;

/* Reads a folder. If that fails, the old list stays and errno tells why. The
 * marks and the cursor stay when it is the same folder. */
bool files_load(Files *f, const char *dir);
/* Shows these instead of what is in the folder, or with NULL the folder again. The
 * names are copied. Going to another folder shows all of that. */
bool files_show_only(Files *f, const Row *rows, int n);
/* How it is called in the list: with its folders, if they are not above it. */
const char *files_label(const Files *f, const Entry *e);
/* A file may be there many times, for each of its lines. */
void files_mark(Files *f, const Entry *e, bool on);
void files_count(Files *f);   /* takes what sizes.h knows into the list */
void files_arrange(Files *f); /* after a change of sort, hidden or filter */
Entry *files_at(const Files *f, int row); /* NULL outside the list */
Entry *files_current(const Files *f);
bool files_select(Files *f, const char *name);
/* Opens a folder in its place, or closes it. */
bool files_fold(Files *f, const Entry *e, bool open);
/* Is it in a marked folder? What is done to that is done to it too. */
bool files_marked_above(const Files *f, const Entry *e);
void files_move(Files *f, int by);
void files_scroll(Files *f, int rows); /* keeps the cursor in the window */
int files_marked(const Files *f);
void files_free(Files *f);

#endif
