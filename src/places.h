/* places.h - the folders that are kept: bookmarks, the ones used last, and
 * layouts, which are a folder with its programs */
#ifndef DCOS_PLACES_H
#define DCOS_PLACES_H

#include "util.h"

extern char **bookmarks, **recent; /* the last one used first */
extern int nbookmarks, nrecent;

void places_load(void); /* another dcos may have changed them */
/* Adds a bookmark or takes it away. 1 added, 0 taken away, -1 and errno. */
int bookmark_toggle(const char *dir);
/* The files that are run without asking, by their whole paths. */
bool run_always(const char *path);
int run_always_toggle(const char *path); /* as bookmark_toggle */
void place_used(const char *dir);

enum { LAYOUT_MAX = 9 };

typedef struct {
    char *name;       /* as in the list of programs, or "shell" or "editor" */
    char *file, *dir; /* file may be NULL */
    char *label;      /* the name that the user has given to the tab, or NULL */
} LayoutProgram;

typedef struct {
    char dir[PATH_SIZE];
    int split, upper, left; /* widths and heights, per cent */
    bool beside;       /* two programs are side by side: above is the left one */
    LayoutProgram program[LAYOUT_MAX];
    int n;
    int above, below;  /* the program that is seen, and the one below it or -1 */
    bool below_first;  /* the keys go to the lower one */
    bool in_program;
} Layout;

extern char **layouts;
extern int nlayouts;
void layouts_load(void); /* their names */
bool layout_good_name(const char *name);
bool layout_exists(const char *name);
bool layout_read(const char *name, Layout *l); /* free it also after a failure */
bool layout_write(const char *name, const Layout *l);
bool layout_remove(const char *name);
void layout_free(Layout *l);

#endif
