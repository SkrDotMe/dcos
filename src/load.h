/* load.h - how busy the machine is */
#ifndef DCOS_LOAD_H
#define DCOS_LOAD_H

#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

/* Per cent of all processors since the last call, and of the memory that is in
 * use. -1 if it is not known, as the processors at the first call. */
typedef struct { int cpu, mem; } Load;
Load load_read(void);

/* Bytes in a second from and to the network since the last call, or -1. Of the
 * interface that leads out, or of all of them if there is none. */
typedef struct { double down, up; } Net;
Net net_read(uint64_t now);

/* Per cent that is left, or -1 without a battery. charging: it is on mains power. */
int battery_read(bool *charging);
/* Per cent in use of the disk that a folder is on, or -1. */
int disk_read(const char *dir);

/* Processor time that the programs of each session and what they have started have
 * used, in seconds, with the children that have ended. A program inside dcos has a
 * session of its own. memory, if it is not NULL, gets the bytes they have in memory; what
 * many processes share is divided between them. */
void sessions_read(const pid_t *of, double *used, uint64_t *memory, int n);

#endif
