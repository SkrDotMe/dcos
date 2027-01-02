/* util.h - small helpers shared by every part of dcos */
#ifndef DCOS_UTIL_H
#define DCOS_UTIL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define LEN(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define PATH_SIZE 4600 /* buffers for a path: PATH_MAX and a name on top */

static inline int imin(int a, int b) { return a < b ? a : b; }
static inline int imax(int a, int b) { return a > b ? a : b; }
static inline int iclamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* Allocation that never returns NULL: dcos exits when memory runs out. */
void *xmalloc(size_t n);
void *xcalloc(size_t n, size_t size);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);

uint64_t now_ms(void);

/* UTF-8. Invalid bytes decode to U+DC80..U+DCFF, one at a time. */
int utf8_decode(const char *s, size_t n, uint32_t *cp);
int utf8_encode(uint32_t cp, char out[4]);

/* snprintf that says whether everything fitted: a cut path is another path. */
bool fmt(char *out, size_t size, const char *f, ...) __attribute__((format(printf, 3, 4)));
bool path_join(char *out, size_t size, const char *dir, const char *name);
const char *path_base(const char *path);
/* The extension without its dot, or "". A leading dot does not count. */
const char *path_ext(const char *name);
/* "~" instead of the home directory. */
void path_short(char *out, size_t size, const char *path);
/* A file of dcos in the folder that a variable names, or in sub below the home. */
void user_file(char *out, size_t size, const char *var, const char *sub, const char *file);
bool make_dirs(const char *path); /* like mkdir -p, for the owner only */
/* Makes a file with a text in it, and its folder, if it is not there. False and errno. */
bool make_document(const char *path, const char *text);
/* In quotes, as JSON wants it. */
void json_string(FILE *f, const char *s);

char *base64(const char *s, size_t n); /* for free() */
void size_text(char out[16], uint64_t bytes);
char *trim(char *s);

#endif
