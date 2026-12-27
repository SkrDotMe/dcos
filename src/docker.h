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
    int cpu;             /* its use of one processor in tenths of a per cent, or -1 */
    double used;         /* processor time in microseconds at measured, which is 0 when not known */
    uint64_t measured;
} Container;

typedef struct {
    Container *of;       /* those in trouble first */
    int n, running, bad;
} Containers;

/* Asks the daemon, if there is one that runs. changed is called when something is
 * not as it was, and news with a sentence when a container has got into trouble. */
void docker_ask(void (*changed)(void), void (*news)(const char *text));
/* Without a daemon, or the right to ask it, there are none. */
const Containers *docker_get(void);

/* Reads from the kernel how much the containers use the processors. The daemon has no
 * work with it. */
void docker_measure(void);
/* The busiest ones, at most n of them. Returns how many are known. */
int docker_busiest(const Container **out, int n);

#endif
