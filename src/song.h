/* song.h - what dcamp is playing, or several of them: each can have a name and an output of its own */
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
    char player[48];     /* the name of this dcamp, "" for the one without a name */
    char output[100];    /* the speakers or headphones that were chosen for it, "" for the default ones */
    bool muted, waiting; /* waiting: for that output, which is not connected */
} Song;

/* Asks every dcamp that is running. changed is called when something
 * has changed that is not known from the time alone. */
void song_ask(void (*changed)(void));
/* The song of the player that is selected, or of another one if that has none. */
const Song *song_get(void);
/* Commands of dcamp for it, such as "next" or "seek 60". Its answer tells the new state. */
void song_do(const char *command, void (*changed)(void));
const char *song_now(void); /* "Artist - Title", or "" when nothing is playing */
int song_position(void);    /* now, in seconds */

/* The other players that have a song. */
int song_others(void);
const Song *song_other(int i);
void song_tell(int i, const char *command, void (*changed)(void));
/* Makes it the selected one, which also dcamp itself remembers. */
void song_select(int i, void (*changed)(void));
/* The one after the selected one. False if there is no other. */
bool song_select_next(void (*changed)(void));

/* The sound at this moment in some bars from the low to the high ones, 0-100 each.
 * NULL if dcamp does not tell: an older one does not. */
const int *song_levels(int *n);
bool song_no_levels(void); /* it has been asked, and does not tell */
void song_ask_levels(int n, void (*changed)(void));

#endif
