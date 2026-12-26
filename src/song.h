/* song.h - what dcamp is playing */
#ifndef DCOS_SONG_H
#define DCOS_SONG_H

#include "util.h"

typedef struct {
    bool on;             /* there is a song, also when it is paused */
    bool playing;
    char title[140], artist[140]; /* the latter may be "" */
    int duration;        /* seconds, 0 when it has no end, such as a radio station */
    int volume;          /* per cent */
    int index, queue;    /* its place among the songs, from 1 */
    int position;        /* seconds, at the time at */
    uint64_t at;
} Song;

/* Asks a dcamp that is running, if there is one. changed is called when something
 * has changed that is not known from the time alone. */
void song_ask(void (*changed)(void));
/* Commands of dcamp, such as "next" or "seek 60". Its answer tells the new state. */
void song_do(const char *command, void (*changed)(void));
const char *song_now(void); /* "Artist - Title", or "" when nothing is playing */
const Song *song_get(void);
int song_position(void);    /* now, in seconds */


/* The sound at this moment in some bars from the low to the high ones, 0-100 each.
 * NULL if dcamp does not tell: an older one does not. */
const int *song_levels(int *n);
bool song_no_levels(void); /* it has been asked, and does not tell */
void song_ask_levels(int n, void (*changed)(void));

#endif
