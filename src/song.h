/* song.h - what dcamp is playing */
#ifndef DCOS_SONG_H
#define DCOS_SONG_H

#include "util.h"

/* Asks a dcamp that is running, if there is one. changed is called when the
 * song has changed. */
void song_ask(void (*changed)(void));
const char *song_now(void); /* "Artist - Title", or "" when nothing is playing */

#endif
