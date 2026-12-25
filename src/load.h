/* load.h - how busy the machine is */
#ifndef DCOS_LOAD_H
#define DCOS_LOAD_H

#include <stdbool.h>

/* Per cent of all processors since the last call, and of the memory that is in
 * use. -1 if it is not known, as the processors at the first call. */
typedef struct { int cpu, mem; } Load;
Load load_read(void);

/* Per cent that is left, or -1 without a battery. charging: it is on mains power. */
int battery_read(bool *charging);
/* Per cent in use of the disk that a folder is on, or -1. */
int disk_read(const char *dir);

#endif
