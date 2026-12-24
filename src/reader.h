/* reader.h - what one command says, read in the background for the preview */
#ifndef DCOS_READER_H
#define DCOS_READER_H

#include "util.h"

/* Runs a command in a folder, without a shell. The one before it is stopped.
 * changed is called when more has come. After max bytes the rest is not read. */
bool reader_start(const char *dir, const char *const argv[], size_t max, void (*changed)(void));
void reader_stop(void);
void reader_reap(void);
/* What has come so far, ending in a zero byte. */
const char *reader_text(size_t *len);
bool reader_done(void);

#endif
