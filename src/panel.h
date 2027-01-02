/* panel.h - how the machine is doing, the containers of Docker, the task that a clock runs
 * for, the clock of dczen, the coins of dcfolio, the news of dcwar and dcrss, what dcamp plays, what other programs tell of themselves and which programs there are: at a side of the window, or low, below or above the programs */
#ifndef DCOS_PANEL_H
#define DCOS_PANEL_H

#include "load.h"
#include "util.h"

/* What it shows, in the order that the user wants. */
typedef enum { PART_CPU, PART_MEMORY, PART_DISK, PART_NETWORK, PART_BATTERY, PART_DOCKER, PART_TASK, PART_ZEN, PART_FOLIO, PART_WAR, PART_RSS, PART_SONG, PART_PROGRAMS, PART_MODULES, PARTS } Part;
/* Names between spaces, "" for all. False, and nothing changes, if one is not known. */
bool panel_choose(const char *names);
/* Adds the parts that are not among the known ones, each after the one that is before it in
 * the usual order. The names of all that are not known go to fresh, and of those that were
 * added to added. */
void panel_add_new(const char *known, char *fresh, size_t nfresh, char *added, size_t nadded);
void panel_names(char *out, size_t size); /* as panel_choose takes them */
bool panel_has(Part p);
/* The parts at the side fold to a line. Names as in the settings, or none. */
typedef enum { FOLD_SYSTEM, FOLD_DOCKER, FOLD_TASK, FOLD_ZEN, FOLD_FOLIO, FOLD_WAR, FOLD_RSS, FOLD_SONG, FOLD_PROGRAMS, FOLDS } Fold;
bool panel_fold_choose(const char *names);
void panel_fold(int which); /* or unfold */
void panel_folded(char *names, size_t size);

/* How its parts, and the programs of a divided tab, are kept apart. */
typedef enum { AS_FRAMES, AS_LINES, AS_BARS, BORDERS } Borders;

typedef struct {
    Load load;
    Net net;
    int battery, disk; /* per cent, or -1 */
    bool charging;
} Facts;
/* Adds to the graphs. */
void panel_remember(const Facts *f);

typedef struct {
    int programs, names; /* names: of tabs, each on a line above its programs, if there is room for all */
    /* Draws the line i of them, and returns what a click on it has as its ref. */
    int (*line)(int i, bool names, int x, int y, int w);
} Programs;

/* The names of the parts are on the lines or the bars between them. A frame begins on the column
 * before x. With lines there is one already, beside it: before x, or after it if x is 0.
 * joined: another line comes to the top of that one. */
void panel_side(int x, int y, int w, int h, const Facts *f, const Programs *p, Borders how, bool joined);
/* A line with the names, one with the rest, and the end of a frame. */
static inline int low_rows(Borders how) { return how == AS_FRAMES ? 3 : 2; }
/* closed: a line below it, which is one row more, if it has no frame. */
void panel_low(int y, int w, const Facts *f, Borders how, bool closed);

/* The volume of the output, when there is a song, on another line, before the column right. Returns the
 * columns it took. */
int panel_volume(int right, int y);

/* What the mouse is on. */
typedef enum { ON_NOTHING, ON_LOAD, ON_DOCKER, ON_TASK, ON_ZEN, ON_FOLIO, ON_WAR, ON_RSS, ON_SONG, ON_TOGGLE, ON_PREVIOUS, ON_NEXT, ON_TIME, ON_VOLUME, ON_PLAYER, ON_PLAYER_TOGGLE, ON_PROGRAM, ON_FOLD,
               ON_MODULE, ON_MODULE_FOLD, ON_MODULE_PREVIOUS, ON_MODULE_PAUSE, ON_MODULE_NEXT, ON_MODULE_TIME, ON_MODULE_BUTTON, ON_MODULE_BUTTON_2, ON_MODULE_BUTTON_3 } Spot;
/* ref: a Fold, the number of another player as in song_other, what the line of a program returned, the second of the song, or see panel_container.
 * Of a module it is the owner, and panel_second the second of its time line. */
Spot panel_at(int x, int y, int *ref);
int panel_second(void);
/* Is there a module whose clock is seen to go on? */
bool panel_module_runs(void);
/* Milliseconds until a long name of a song moves, or -1. */
int panel_wait(uint64_t now);
/* The bars that there is room for below the song, or 0. */
int panel_levels(void);
void panel_visualizer(bool on);
void panel_busiest(int n); /* so many of the containers that use the processors the most, if there is room */
void panel_coins(int n);   /* so many of the coins at the side */
void panel_headlines(int n); /* and of the articles that are not read */
/* The name of the container that ref of ON_DOCKER is, or NULL. */
const char *panel_container(int ref);
void panel_forget(void); /* it is not drawn: nothing is there */

#endif
