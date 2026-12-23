/* pane.h - a program that runs inside dcos, on a pseudo-terminal of its own */
#ifndef DCOS_PANE_H
#define DCOS_PANE_H

#include <sys/types.h>

#include "vt.h"

typedef struct {
    char name[32];
    bool plain;      /* started without a file */
    bool told;       /* the end of the program is written on its screen */
    Vt *vt;
    int fd;          /* master side of the pseudo-terminal, -1 when it is closed */
    pid_t pid;       /* 0 once it has ended */
    int status;
    char *out;       /* bytes waiting to go to the program */
    size_t on;
    int view;        /* history lines scrolled back */
    uint64_t seen;   /* vt->pushed when it was drawn */
    bool changed;    /* since it was drawn */
} Pane;

/* Runs a command of the shell with a file as its last argument, or without one
 * if file is NULL. NULL and errno if it cannot be started. */
Pane *pane_open(const char *name, const char *command, const char *file, const char *dir, int cols, int rows);
void pane_size(Pane *p, int cols, int rows);
void pane_send(Pane *p, const char *s, size_t n);
void pane_flush(Pane *p);
/* True when the program has ended and all it wrote has been read. */
bool pane_ended(Pane *p);
/* Ends the program as closing a terminal window does. */
void pane_close(Pane *p);
void panes_reap(void); /* waits for the programs of closed panes */
const char *login_shell(void);

#endif
