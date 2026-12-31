/* places.h - the folders that are kept: bookmarks, the ones used last, and
 * layouts, which are a folder with its programs */
#ifndef DCOS_PLACES_H
#define DCOS_PLACES_H

#include "util.h"

extern char **bookmarks, **recent; /* the last one used first */
extern int nbookmarks, nrecent;

void places_load(void);
/* The parts of the panel that the user has been given already, so that a new one is added to
 * the settings only once. */
void parts_known(char *out, size_t size); /* "" if there is no file */
bool parts_keep(const char *names); /* another dcos may have changed them */
/* Adds a bookmark or takes it away. 1 added, 0 taken away, -1 and errno. */
int bookmark_toggle(const char *dir);
/* The files that are run without asking, by their whole paths. */
bool run_always(const char *path);
int run_always_toggle(const char *path); /* as bookmark_toggle */
void place_used(const char *dir);

/* What has been chosen in the search, by its name. */
void used_load(void);
void used_add(const char *name);
int used_times(const char *name); /* of the last ones */
int used_place(const char *name); /* 0 for the one used last; -1 if others have been used since */

enum { LAYOUT_MAX = 36 };

typedef struct {
    char *name;       /* as in the list of programs, or "shell" or "editor" */
    char *file, *dir; /* file may be NULL */
    char *label;      /* the name that the user has given to the tab, or NULL */
    char *typed;      /* the command that ran in the shell, or NULL */
    bool runs;        /* it is started again, if it is one of the dc programs */
} LayoutProgram;

/* As Tab in tabs.h, with the numbers of the programs or -1. */
typedef struct {
    int cell[2][2];
    bool beside;
    int sizes[3];     /* of the first half, and of the first one in each half, per cent */
    char label[32];
    char group[32];   /* or "" */
    int color;        /* of the group, from 0 */
    bool folded;
} LayoutTab;

typedef struct {
    char dir[PATH_SIZE];
    int split;         /* width of the files, per cent */
    LayoutProgram program[LAYOUT_MAX];
    int n;
    LayoutTab tab[LAYOUT_MAX]; /* each program is on one of them */
    int ntabs;
    int show;          /* the program that has the keys */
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
