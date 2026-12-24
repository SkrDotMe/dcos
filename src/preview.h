/* preview.h - what is in the file or folder under the cursor */
#ifndef DCOS_PREVIEW_H
#define DCOS_PREVIEW_H

#include "files.h"

/* path "" shows nothing. changes: what git says has changed is shown instead of
 * the file, for the state of git_state(). hidden: names with a dot are listed.
 * Nothing is read again if all is as before. */
void preview_load(const char *path, const Entry *e, bool hidden, bool changes, void (*changed)(void));
void preview_draw(int x, int y, int w, int h);
void preview_scroll(int by); /* lines */
int preview_page(void);      /* lines that were seen the last time */
/* "main.c", "main.c  changes" or "main.c  35%" */
void preview_title(char *out, size_t size);
/* The role of the color of a name. */
int entry_color(const Entry *e);

#endif
