/* docker.h - the containers of Docker, asked from its daemon */
#ifndef DCOS_DOCKER_H
#define DCOS_DOCKER_H

#include "util.h"

typedef enum { C_FINE, C_UNHEALTHY, C_RESTARTING, C_FAILED } Trouble; /* the worst is the last */

typedef struct {
    char id[65], name[64];
    bool running;
    Trouble trouble;
    char what[20];       /* "exited (1)", or "" when it is fine */
    uint64_t restarting; /* when it was that the last time, or 0 */
} Container;

typedef struct {
    Container *of;       /* those in trouble first */
    int n, running, bad;
} Containers;

/* Asks the daemon, if there is one that runs. changed is called when something is
 * not as it was. */
void docker_ask(void (*changed)(void));
/* Without a daemon, or the right to ask it, there are none. */
const Containers *docker_get(void);

#endif
