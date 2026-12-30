/* apps.h - the programs that dcos knows: which of them are installed, and which
 * one opens a file */
#ifndef DCOS_APPS_H
#define DCOS_APPS_H

#include "util.h"

typedef enum { APP_SAME, APP_NEW, APP_UPDATED, APP_GONE } AppChange;

typedef struct {
    char name[32];
    char command[512];  /* for the shell; the file comes last */
    char files[768];    /* extensions, and "text" for any text file */
    char about[96];
    bool family;        /* in the list of the dc programs, whatever its command is */
    bool dc;            /* of the dc family, not one of the user's own */
    bool ours;          /* a dc program, also when the user has given it options */
    char path[PATH_SIZE]; /* "" if it is not installed */
    char version[32];   /* "" if it does not tell */
    AppChange change;
} App;

extern App *apps;
extern int napps;
extern char apps_problem[200]; /* a mistake in the user's list, or "" */

/* Finds the programs. True if something has changed since the last time. */
bool apps_load(void);
/* What a program tells with --version, or "". Waits a second at most. */
void version_ask(const char *path, char *out, size_t size);
int apps_found(void);     /* installed ones of the family */
int apps_family(void);    /* all of the family */
App *app_named(const char *name);
/* Does it need the rights of root, which neither we nor the program itself have? */
bool app_needs_root(const App *a);
/* The command that asks for the password and starts it as root. with: what asks,
 * such as "sudo". False if there is nothing that does. */
bool app_as_root(const App *a, char *out, size_t size, const char **with);
/* The program that opens a file, or NULL. */
App *app_for(const char *path);
bool is_text(const char *path);
/* Is it a program or a script that may be run? On Windows disks every file says
 * so, and that is why its beginning is looked at too. */
bool can_run(const char *path);
bool in_path(const char *program, char *out, size_t size);
void apps_file(char *out, size_t size); /* where the user's list is */
/* Reads the user's list if it is not the same as the last time: true then. */
bool apps_again(void);
/* Can the command be started: is its first word a program that is there? */
bool app_there(const char *command);
/* To the user's list, and out of it. False and errno. */
bool app_add(const char *name, const char *command, const char *about);
bool app_remove(const char *name);
/* Makes the file of the list, with an explanation in it, if it is not there. */
bool apps_document(const char *path);

#endif
