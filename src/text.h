/* text.h - the text that a program has written, with what has scrolled away: finding in it
 * and copying from it */
#ifndef DCOS_TEXT_H
#define DCOS_TEXT_H

#include "vt.h"

/* A cell. y counts from the first line that was ever written, so it is the same text also
 * when more is written. */
typedef struct { int64_t y; int x; } TextSpot;

int64_t text_first(const Vt *v); /* the oldest line that is left */
int64_t text_last(const Vt *v);  /* the last line of the screen */
const VLine *text_line(const Vt *v, int64_t y);

typedef struct {
    uint32_t c[256];
    int n;
    bool any_case; /* there is no capital letter in it */
} Needle;

void needle_set(Needle *n, const char *text);
/* The nearest place before the spot (by < 0) or after it. A line that goes on in the next
 * one is one line. */
bool text_find(const Vt *v, const Needle *n, TextSpot *at, int by);
/* Sets hit[x] of the cells of a line that are in a place that was looked for. */
void text_hits(const Vt *v, const Needle *n, int64_t y, bool *hit, int cols);

void text_word(const Vt *v, TextSpot *at, int by); /* to the beginning of the next word, or of one before */

typedef enum { TEXT_RUN, TEXT_LINES, TEXT_BLOCK } TextKind;
/* Which cells of line y are between two spots, both of them included. False if none. */
bool text_part(const Vt *v, TextSpot a, TextSpot b, TextKind kind, int64_t y, int *from, int *to);
/* The text between them, to be freed. lines: how many there are. */
char *text_copy(const Vt *v, TextSpot a, TextSpot b, TextKind kind, size_t *n, int *lines);

#endif
