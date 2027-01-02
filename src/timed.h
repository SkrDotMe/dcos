/* timed.h - modules of the panel that have no tab: commands that are run every now and then, and
 * write the same KEY=VALUE as dcos --do panel takes, each on a line */
#ifndef DCOS_TIMED_H
#define DCOS_TIMED_H

#include <sys/types.h>

#include "util.h"

extern char timed_file[PATH_SIZE]; /* "" if there is no home folder */
extern char timed_problem[200];    /* a mistake in the file, or "" */

/* Reads the file if it is not the same as the last time: true then. What is not in it any more
 * goes from the panel, and the rest is run again. */
bool timed_load(void);
int timed_count(void);
/* Makes the file, with an explanation in it, if it is not there. False and errno. */
bool timed_document(const char *path);

/* Takes what has been answered, and if they are seen, starts the commands whose time it is.
 * Returns milliseconds to the next one, or -1. changed is called when there is something new. */
int timed_run(uint64_t t, bool seen, void (*changed)(void));
bool timed_is(pid_t owner);    /* is this module one of them? Its owner is below 0 */
void timed_again(pid_t owner); /* now, and not only when its time comes */

#endif
