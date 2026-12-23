/* syntax.h - colors for the text of a file, the same as in dcedit */
#ifndef DCOS_SYNTAX_H
#define DCOS_SYNTAX_H

#include "util.h"

typedef struct Lang Lang;

/* The language of a file, by its name or its first line; NULL if not known. */
const Lang *syntax_of(const char *name, const char *text, size_t len);
/* Gives every byte of a line a role of dckit (DK_*). state is what the line
 * before this returned, and 0 for the first one. */
int syntax_line(const Lang *l, const char *s, int n, int state, uint8_t *roles);

#endif
