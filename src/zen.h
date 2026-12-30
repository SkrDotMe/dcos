/* zen.h - the period of work or the break that the clock of dczen has */
#ifndef DCOS_ZEN_H
#define DCOS_ZEN_H

#include "util.h"

typedef struct {
    bool on;       /* there is something to tell */
    bool paused;
    bool over;     /* it ended a moment ago, and the next one has not begun */
    bool work;     /* or a break */
    int left;      /* seconds; whole minutes, rounded up, when there is more than one */
    int length;
    int64_t until; /* when it ends */
} Zen;

/* Reads the file that dczen keeps of its clock; dczen itself need not run.
 * changed is called when something is not as it was, such as the minutes. */
void zen_ask(void (*changed)(void));
const Zen *zen_get(void);

#endif
