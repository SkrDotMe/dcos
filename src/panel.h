/* panel.h - how the machine is doing, the containers of Docker, the task that a clock runs
 * for, what dcamp plays and which programs there are: at the right side of the window, or on two lines below the programs */
#ifndef DCOS_PANEL_H
#define DCOS_PANEL_H

#include "load.h"
#include "util.h"

/* What it shows, in the order that the user wants. */
typedef enum { PART_CPU, PART_MEMORY, PART_DISK, PART_NETWORK, PART_BATTERY, PART_DOCKER, PART_TASK, PART_SONG, PART_PROGRAMS, PARTS } Part;
/* Names between spaces, "" for all. False, and nothing changes, if one is not known. */
bool panel_choose(const char *names);
bool panel_has(Part p);

typedef struct {
    Load load;
    Net net;
    int battery, disk; /* per cent, or -1 */
    bool charging;
} Facts;
/* Adds to the graphs. */
void panel_remember(const Facts *f);

typedef struct {
    int programs;
    /* Draws one of them on a line. */
    void (*program)(int i, int x, int y, int w);
} Programs;

enum { LOW_ROWS = 2 };

void panel_side(int x, int y, int w, int h, const Facts *f, const Programs *p);
/* line: there is one above it, on the line before y. */
void panel_low(int y, int w, const Facts *f, bool line);

/* The volume of the output, when there is a song, on another line, before the column right. Returns the
 * columns it took. */
int panel_volume(int right, int y);

/* What the mouse is on. */
typedef enum { ON_NOTHING, ON_LOAD, ON_DOCKER, ON_TASK, ON_SONG, ON_TOGGLE, ON_PREVIOUS, ON_NEXT, ON_TIME, ON_VOLUME, ON_PROGRAM } Spot;
/* ref: the number of a program, the second of the song, or see panel_container. */
Spot panel_at(int x, int y, int *ref);
/* Milliseconds until a long name of a song moves, or -1. */
int panel_wait(uint64_t now);
/* The bars that there is room for below the song, or 0. */
int panel_levels(void);
void panel_visualizer(bool on);
void panel_busiest(int n); /* so many of the containers that use the processors the most, if there is room */
/* The name of the container that ref of ON_DOCKER is, or NULL. */
const char *panel_container(int ref);
void panel_forget(void); /* it is not drawn: nothing is there */

#endif
