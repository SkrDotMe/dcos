/* module.h - what programs on the tabs tell of themselves for the panel, with dcos --do panel, and
 * what the commands of timed.h do */
#ifndef DCOS_MODULE_H
#define DCOS_MODULE_H

#include <sys/types.h>

#include "state.h"
#include "util.h"

typedef enum { MODULE_NONE, MODULE_PLAYING, MODULE_PAUSED, MODULE_BUSY, MODULE_GOOD, MODULE_WARN, MODULE_BAD, MODULE_STATES } ModuleState;
typedef enum { DO_PREVIOUS, DO_PAUSE, DO_NEXT, DO_SEEK, DO_BUTTON /* the first of its own ones */, MODULE_DOES = DO_BUTTON + 3 } ModuleDo;

enum { MODULES_SEEN = 6, MODULES_TIMED = 12, MODULES = 36 + MODULES_TIMED }; /* on the panel, and in all: one for each program */
enum { MODULE_ROWS = 5, MODULE_BUTTONS = MODULE_DOES - DO_BUTTON, MODULE_PAST = 64 };

typedef struct {
    pid_t owner;         /* the program of the tab, or below 0: see timed.h */
    int rank;            /* those with a smaller one come first */
    char name[32];
    char title[140], text[140];
    int state;
    int position;        /* seconds, at the time at */
    int duration;        /* seconds, or 0 */
    int percent;         /* or -1 */
    int64_t at;
    struct { char left[60], right[40]; } row[MODULE_ROWS];
    int rows, buttons;
    char label[MODULE_BUTTONS][16];
    char value[24];      /* as it is told, or "" */
    int npast;
    double past[MODULE_PAST]; /* the values, the newest one at the end */
    bool ranged;         /* the graph is from low to high */
    double low, high;
    char command[MODULE_DOES][500]; /* "" if there is none */
    bool folded;         /* to one line */
} Module;

/* program: its name, for one that tells no other. arg: KEY=VALUE, n of them. All that was told before is forgotten. False, and why, if they
 * are not understood: then nothing changes. changed: is there something to draw? */
bool module_set(pid_t owner, const char *program, char *const *arg, int n, bool *changed, char *why, size_t size);
bool module_clear(pid_t owner); /* was there one? */
bool module_name_taken(const char *name); /* it is one of the dc programs */
void module_rank(pid_t owner, int rank);

int modules_count(void);
Module *module_get(int i); /* in the order in which they came */
Module *module_of(pid_t owner); /* or NULL */
int module_position(const Module *m); /* now, in seconds */
bool module_runs(const Module *m); /* does its clock go on? */

void modules_save(State *s);
bool modules_load(const Field *f); /* false: it is not of them */

#endif
