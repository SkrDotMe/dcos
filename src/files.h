/* files.h - the list of files in a folder */
#ifndef DCOS_FILES_H
#define DCOS_FILES_H

#include <sys/types.h>
#include <time.h>

#include "util.h"

typedef struct {
    char *name;
    uint64_t size;
    time_t mtime;
    mode_t mode;     /* of the target, when it is a link that works */
    bool dir, link, broken, marked;
} Entry;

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
} Files;

/* Reads a folder. If that fails, the old list stays and errno tells why. The
 * marks and the cursor stay when it is the same folder. */
bool files_load(Files *f, const char *dir);
void files_arrange(Files *f); /* after a change of sort, hidden or filter */
Entry *files_at(const Files *f, int row); /* NULL outside the list */
Entry *files_current(const Files *f);
bool files_select(Files *f, const char *name);
void files_move(Files *f, int by);
void files_scroll(Files *f, int rows); /* keeps the cursor in the window */
int files_marked(const Files *f);
void files_free(Files *f);

#endif
