/* own.h - the user's own actions: a name, perhaps a key, and a command of the shell */
#ifndef DCOS_OWN_H
#define DCOS_OWN_H

#include "util.h"

typedef struct {
    char *name, *command;
    uint32_t key; /* in the files, or 0 */
    bool tab;     /* it has a tab, or else it runs in the background */
} OwnAction;

extern OwnAction *own_actions;
extern int nown;
extern char own_problem[200]; /* a mistake in the file, or "" */
extern char own_file[PATH_SIZE]; /* "" if there is no home folder */

/* Reads the file if it is not the same as the last time: true then. taken: keys that
 * dcos has itself. */
bool own_load(const char *taken);
int own_named(const char *name); /* or -1 */
int own_of_key(uint32_t key);
/* Makes the file, with an explanation in it, if it is not there. False and errno. */
bool own_document(const char *path);

#endif
