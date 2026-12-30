/* status.h - what the session and its programs use, printed: dcos --status */
#ifndef DCOS_STATUS_H
#define DCOS_STATUS_H

#include <stdbool.h>

/* Asks the session what it has, measures for some seconds and prints a table, or JSON.
 * Meanwhile a terminal shows how far it is. Returns the exit code. */
int status_print(bool json, bool ascii);

/* The sessions that are running: dcos --sessions. */
int status_sessions(void);

#endif
