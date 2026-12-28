/* search.h - looks for a text in the files below a folder, in the background */
#ifndef DCOS_SEARCH_H
#define DCOS_SEARCH_H

#include "files.h"

enum { SEARCH_MAX = 5000 };

/* The case matters only if there is a capital letter in the text. With git the
 * files that it ignores are left out. changed is called when more has been found
 * and at the end. */
bool search_start(const char *dir, const char *text, bool git, bool hidden, void (*changed)(void));
void search_stop(void);
bool search_running(void);
/* A line of a file for each, up to SEARCH_MAX. The names go away with the next search. */
extern Row *hits;
extern int nhits;

#endif
