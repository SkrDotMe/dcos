/* archive.h - the names of the files in a package */
#ifndef DCOS_ARCHIVE_H
#define DCOS_ARCHIVE_H

#include "util.h"

typedef struct {
    const char *name; /* not ended with a zero byte */
    size_t len;
    uint64_t size;
    bool dir;
} Packed;

/* Calls each for the files of a zip, until it returns false. Every document and
 * program that is a zip inside will do. False if it is not one. */
bool archive_zip(int fd, bool (*each)(void *ctx, const Packed *p), void *ctx);

/* tar is read by tar itself, which knows the ways to pack it. This tells if a
 * file is one, by its name or its beginning. */
bool archive_is_tar(const char *name, const char *start, size_t n);
/* Reads a line of tar -tv. */
bool archive_tar_line(const char *s, size_t n, Packed *p);

#endif
