/* sizes.h - how much there is in folders, counted in a process of its own */
#ifndef DCOS_SIZES_H
#define DCOS_SIZES_H

#include "util.h"

typedef enum { NOT_ASKED, COUNTING, COUNTED } Counted;

/* Counts the files of folders, by their whole paths. What was known about others stays.
 * changed is called when something is ready. False if it cannot be started. */
bool sizes_ask(char *const *paths, int n, void (*changed)(void));
Counted sizes_of(const char *path, uint64_t *bytes);
bool sizes_counting(void);
void sizes_stop(void);
void sizes_forget(void); /* and stops */

#endif
