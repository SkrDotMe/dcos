/* tabs.h - what is on a tab: one to four programs. The tab has one half or two, side by
 * side or one above the other, and each half can be divided once more, the other way. */
#ifndef DCOS_TABS_H
#define DCOS_TABS_H

#include "pane.h"

typedef struct { int x, y, w, h; } Area;

enum { TAB_PANES = 4, COLUMNS_MIN = 41, ROWS_MIN = 9 }; /* room for two, and the line between them */

typedef struct {
    Pane *cell[2][2];     /* of each half. The first ones are there if any are. */
    bool beside;          /* the halves are side by side */
    int middle, inner[2]; /* where the lines are between the halves and in them, per cent */
    Pane *last;           /* the one that has the keys when the tab is chosen */
    char label[32];       /* what the user calls it, or "" */
    int group;            /* 1 to GROUPS, or 0 */
} Tab;

/* Tabs that belong together are side by side. The first one of the list is not used. */
enum { GROUPS = 8 };
typedef struct {
    char name[32];        /* "" when there is no such group */
    int color;            /* 0 to GROUPS - 1 */
    bool folded;          /* its tabs are not on the first line, except the chosen one */
} Group;

/* A line that can be moved. *at is its place, per cent of the whole. */
typedef struct {
    bool column;
    int half;             /* the half that it divides, or -1 */
    int x, y, n;
    int *at, from, whole;
} Line;

void tab_begin(Tab *t, Pane *p);
int tab_panes(const Tab *t, Pane *out[TAB_PANES]); /* how many; out may be NULL */
int tab_half_of(const Tab *t, const Pane *p);      /* or -1 */
bool tab_columns(const Tab *t);                    /* are some of them side by side? */
bool tab_fits(const Tab *t, int w, int h);
/* side: the new one comes to the right side of the old one, else below it. */
bool tab_can_divide(const Tab *t, const Pane *old, bool side);
void tab_divide(Tab *t, const Pane *old, Pane *p, bool side);
/* The one next to it gets its room. */
void tab_take(Tab *t, const Pane *p);
/* After cells have been emptied: moves the others to their places. */
void tab_tidy(Tab *t);

/* Two of the same tab change places. */
void tab_swap(Tab *t, const Pane *a, const Pane *b);

/* Puts the tabs of each group side by side, at the place of its first one. */
void tabs_gather(Tab *t, int n);
/* Tab i goes one step to the left (-1) or to the right (1). From the edge of its group it comes
 * out, and beside another group it goes in, but over one that is folded. The only tab of a group
 * takes the group along. Returns its new number, or -1 if it is at the end already. */
int tabs_step(Tab *t, int n, int i, int by, const Group *groups);
/* The same for all of its group. */
int tabs_step_group(Tab *t, int n, int i, int by);
/* Tab i comes to the place of tab to, and into the group of that. */
int tabs_place(Tab *t, int n, int i, int to);
/* Tab i becomes the last one of a group, or with 0 comes out of its own. */
int tabs_join(Tab *t, int n, int i, int group);

/* Do the places touch each other, as frames do, or is there a column between two side by side? */
void tab_close(bool yes);
/* The places when the tab has the room of in. The first line of each program is for its name. */
Area tab_half(const Tab *t, int half, Area in);
Area tab_block(const Tab *t, const Pane *p, Area in);
int tab_lines(Tab *t, Area in, Line out[3]);
Pane *tab_next_to(const Tab *t, const Pane *p, Area in, int dx, int dy); /* or NULL */
/* The one to change places with. Of two beside a long one it is always the first, wherever the lines are. */
Pane *tab_swap_with(const Tab *t, const Pane *p, Area in, int dx, int dy);

#endif
