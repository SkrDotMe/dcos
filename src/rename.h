/* rename.h - new names for many files at once, where they may take each other's names */
#ifndef DCOS_RENAME_H
#define DCOS_RENAME_H

#include "jobs.h"

/* The files stay in their folders. Either all get their names or none does: then the
 * answer is -1 and why tells the reason. undo: what J_BACK needs for the old ones, in
 * its order. Returns how many got another name. */
int rename_many(char *const *paths, char *const *names, int n, JobItem **undo, int *nundo, char *why, size_t size);

#endif
