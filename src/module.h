/* module.h - what programs on the tabs tell of themselves for the panel, with dcos --do panel */
#ifndef DCOS_MODULE_H
#define DCOS_MODULE_H

#include <sys/types.h>

#include "state.h"
#include "util.h"

typedef enum { MODULE_NONE, MODULE_PLAYING, MODULE_PAUSED, MODULE_BUSY, MODULE_GOOD, MODULE_WARN, MODULE_BAD, MODULE_STATES } ModuleState;
typedef enum { DO_PREVIOUS, DO_PAUSE, DO_NEXT, DO_SEEK, MODULE_DOES } ModuleDo;

enum { MODULES_SEEN = 3, MODULES = 36 }; /* on the panel, and in all: one for each program */

typedef struct {
    pid_t owner;         /* the program of the tab */
    char name[32];
    char title[140], text[140];
    int state;
    int position;        /* seconds, at the time at */
    int duration;        /* seconds, or 0 */
    int percent;         /* or -1 */
    int64_t at;
    char command[MODULE_DOES][500]; /* "" if there is none */
    bool folded;         /* to one line */
} Module;

/* program: its name, for one that tells no other. arg: KEY=VALUE, n of them. All that was told before is forgotten. False, and why, if they
 * are not understood: then nothing changes. changed: is there something to draw? */
bool module_set(pid_t owner, const char *program, char *const *arg, int n, bool *changed, char *why, size_t size);
bool module_clear(pid_t owner); /* was there one? */

int modules_count(void);
Module *module_get(int i); /* in the order in which they came */
Module *module_of(pid_t owner); /* or NULL */
int module_position(const Module *m); /* now, in seconds */
bool module_runs(const Module *m); /* does its clock go on? */

void modules_save(State *s);
bool modules_load(const Field *f); /* false: it is not of them */

#endif
