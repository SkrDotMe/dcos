/* load.h - how busy the machine is */
#ifndef DCOS_LOAD_H
#define DCOS_LOAD_H

#include <stdbool.h>

/* Per cent of all processors since the last call, and of the memory that is in
 * use. -1 if it is not known, as the processors at the first call. */
typedef struct { int cpu, mem; } Load;
Load load_read(void);

#endif
