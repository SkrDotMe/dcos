/* git.h - what git says about the files of a folder, asked in the background */
#ifndef DCOS_GIT_H
#define DCOS_GIT_H

#include "util.h"

/* Asks git about a folder. The old answer stays until the new one is ready, if
 * it was about the same folder. changed is called when the answer has changed. */
void git_ask(const char *dir, void (*changed)(void));
void git_forget(void); /* no answer, and no question on its way */
void git_reap(void);   /* waits for a git that has ended */

/* 'M' changed, 'A' added, '?' unknown to git, 'U' in conflict, or 0. A folder
 * has the mark of what is in it. The name can be of a file further down, as a/b. staged: all of it goes to the next commit. */
uint32_t git_state(void); /* another number when the answer is another */
char git_mark(const char *name, bool *staged);
const char *git_branch(void); /* "main +1 -2", or "" outside a repository */

#endif
