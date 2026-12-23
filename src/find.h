/* find.h - the files below a folder, and how well a text matches */
#ifndef DCOS_FIND_H
#define DCOS_FIND_H

#include "util.h"

enum { FIND_MAX = 50000 };

/* Paths from the folder on, the nearest first; folders end with a slash. */
extern char **found;
extern int nfound;

void find_start(const char *root, bool hidden);
/* Reads folders for some milliseconds. False when there are no more. Links are
 * not followed, and other disks are not looked at. */
bool find_step(int ms);
void find_end(void);

/* Every word of the pattern has to be in the text, at least as letters in the
 * same order. The higher the better, or -1. */
int match(const char *pattern, const char *text);

#endif
