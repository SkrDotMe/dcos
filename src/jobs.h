/* jobs.h - copying, moving and putting to the trash. The work is done in a
 * process of its own, so that dcos can be used meanwhile. Nothing is ever
 * written over, and nothing is deleted for good but the originals of a move to
 * another disk, once their copy is complete. */
#ifndef DCOS_JOBS_H
#define DCOS_JOBS_H

#include "util.h"

typedef enum {
    J_COPY,       /* to a folder, under a new name if the old one is taken */
    J_MOVE,
    J_TRASH,
    J_BACK,       /* undo: to exactly the path it had */
    J_UNTRASH,    /* the same from the trash */
    J_RMDIR       /* undo of a new folder: only if it is empty */
} JobKind;

typedef struct {
    char *from, *to;  /* to: where it went; for undo, where it goes */
    bool done;
} JobItem;

typedef struct {
    JobKind kind;
    char *dest;       /* folder, for copying and moving */
    JobItem *items;
    int n, done, failed;
    char error[400];  /* the first one */
    uint64_t bytes;   /* copied until now */
    bool stopped;     /* by the user */
} Job;

/* Starts a job and takes the items and their strings. finished is called from
 * term_poll, and then owns the job. False if one is running already. */
bool job_start(JobKind kind, const char *dest, JobItem *items, int n, void (*finished)(Job *job));
const Job *job_running(void);
void job_stop(void);  /* what is half done is cleaned up; finished is called */
void job_wait(void);
void job_free(Job *job);

/* Fails with EEXIST if there is something at to. */
int rename_new(const char *from, const char *to);

#endif
