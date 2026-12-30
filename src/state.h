/* state.h - what a session knows, as a list of named fields. A new version of dcos takes it
 * over from the old one, so neither has to know all the names of the other: a name that is
 * not known is passed over, and what is not told keeps its usual value. */
#ifndef DCOS_STATE_H
#define DCOS_STATE_H

#include "util.h"

typedef struct {
    char *data;
    size_t n, cap, at; /* at: where it is being read */
} State;

typedef struct {
    const char *key, *data; /* there is a 0 after the data: it can be used as text */
    size_t n;
    int64_t num;            /* if the data is a number */
} Field;

void state_num(State *s, const char *key, int64_t num);
void state_str(State *s, const char *key, const char *text); /* NULL: nothing is written */
void state_data(State *s, const char *key, const void *data, size_t n);
/* The next field, or false at the end. The strings last as long as the state. */
bool state_next(State *s, Field *f);
bool field_is(const Field *f, const char *key);
void field_copy(const Field *f, char *out, size_t size);

/* The members of a struct that are kept as they are. */
typedef struct {
    const char *key;
    enum { M_YES, M_INT, M_UINT, M_LONG, M_REAL, M_CHARS, M_STRING } kind;
    size_t at, size;
} Member;
#define MEMBER(prefix, type, kind, m) {prefix #m, kind, offsetof(type, m), sizeof(((type *)0)->m)}
void state_members(State *s, const void *from, const Member *m, int n);
bool field_member(const Field *f, void *to, const Member *m, int n); /* false: it is none of them */

/* Through a file in memory. */
int state_file(const State *s);           /* or -1 */
bool state_read(State *s, int fd);        /* false if it is not whole */
void state_free(State *s);

#endif
