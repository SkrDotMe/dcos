/* pane.h - a program that runs inside dcos, on a pseudo-terminal of its own */
#ifndef DCOS_PANE_H
#define DCOS_PANE_H

#include <sys/types.h>

#include "vt.h"

/* Why a program that is not seen should be looked at. */
typedef enum { NOTE_NONE, NOTE_BELL, NOTE_READY, NOTE_QUIET, NOTE_ENDED } Note;

typedef struct {
    char name[32];
    char label[32];  /* what the user calls it, or "" */
    char *later;     /* to be typed to the shell when it is ready, or NULL */
    char *file;      /* what it was started with, or NULL */
    char *dir;
    bool plain;      /* started without a file */
    bool once;       /* a command, not one of the programs */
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
    uint32_t block;  /* the command that is chosen, or 0 */
    Note note;
    char *was_in;    /* the folder of a shell when it was looked at */
    uint64_t wrote, writing_since; /* when it wrote the last time, and without a long pause */
    uint64_t look_at;              /* when to see which command has the terminal */
    bool entered;                  /* a line has been given to it, and it was not looked at yet */
    int64_t entered_at;            /* the line after it, counted as in text.h */
    pid_t home, job;               /* the shell itself, and its command or 0 */
    uint64_t job_since;
    char job_name[32];
    bool takes_keys;               /* it is used with keys, as top is: it does not get ready */
    bool tells;                    /* the shell tells how its commands end */
    int job_status;                /* how the last one did, or -1 */
    uint64_t job_took;             /* and how long it was, or 0 when it is not shown any more */
    double used;                   /* seconds of processor time, as it was read the last time */
    int cpu;                       /* of one processor, in tenths of a per cent, or -1 */
    bool used_known;
    bool heard;                    /* those who listen to events know that it is there */
} Pane;

extern int pane_history; /* lines that are kept of what new ones write */
/* The pixels of a cell, for programs that show pictures, or 0: there are none. It is for new
 * programs, and pane_size gives it to the others. */
extern int pane_cell_w, pane_cell_h;

/* Runs a command of the shell with a file as its last argument, or without one
 * if file is NULL. With args, which end in a NULL, the command is run as it is and they
 * are its "$@". NULL and errno if it cannot be started. */
Pane *pane_open(const char *name, const char *command, const char *file, char *const *args, const char *dir, int cols, int rows);
void pane_size(Pane *p, int cols, int rows);
void pane_send(Pane *p, const char *s, size_t n);
void pane_flush(Pane *p);
/* True when the program has ended and all it wrote has been read. */
bool pane_ended(Pane *p);
/* Ends the program as closing a terminal window does. */
void pane_close(Pane *p);
/* Follows what a shell runs. True when a command has ended: job_name tells which
 * one, job_took how long it took and job_status its exit code. */
bool pane_job_ended(Pane *p);
/* Is it a shell that waits for a command? */
bool pane_idle(const Pane *p);
/* Is this the command that has the terminal? */
bool pane_runs(const Pane *p, const char *name);
/* Does it read keys and not lines now? */
bool pane_reads_keys(const Pane *p);
/* The words of the command that runs in a shell, each ending in a 0, and *size bytes in all.
 * NULL if there is none, or if they do not tell all of it, as those of a pipe. */
char *pane_command(const Pane *p, size_t *size);
/* The folder the program is in now. */
void pane_dir(const Pane *p, char *out, size_t size);
void panes_reap(void); /* waits for the programs of closed panes */
const char *login_shell(void);

/* For another version of dcos, which goes on with the same programs. Its fields begin with
 * "pane." or "vt.", and "pane.new" is the first one. */
void pane_save(const Pane *p, State *s);
Pane *pane_empty(void);
bool pane_load(Pane *p, VtLoad *vt, const Field *f);
bool pane_loaded(Pane *p, VtLoad *vt);
bool pane_go_on(Pane *p); /* reads the program again */
/* Waits also for the other child processes that this one had before it was another version. */
void panes_adopt(Pane *const *known, int n, const pid_t *others, int nothers);

#endif
