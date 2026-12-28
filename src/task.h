/* task.h - the task that the clock of dcboard runs for */
#ifndef DCOS_TASK_H
#define DCOS_TASK_H

#include "util.h"

typedef struct {
    bool on;         /* a clock runs */
    bool unsure;     /* the machine has slept or been off since: dcboard will ask about it */
    char key[24];    /* SPARK-42 */
    char title[260]; /* may be "" */
    int color;       /* 1-8, of its project */
    int minutes;     /* so long it has run */
} Task;

/* Reads the file that dcboard keeps of its clock; dcboard itself need not run.
 * changed is called when something is not as it was, such as the minutes. */
void task_ask(void (*changed)(void));
const Task *task_get(void);

#endif
