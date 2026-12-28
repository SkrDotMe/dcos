/* child.h - a command that is run in the background, and what it says */
#ifndef DCOS_CHILD_H
#define DCOS_CHILD_H

#include <sys/types.h>

#include "util.h"

/* Runs a command in a folder, without a shell. Gives the end of a pipe with what
 * it writes to out (1 or 2), or -1. The rest of it is thrown away. */
int child_start(const char *dir, const char *const argv[], int out, pid_t *pid);
void child_left(pid_t pid); /* nobody asks how it does: only wait for it */
void child_reap(void);

#endif
