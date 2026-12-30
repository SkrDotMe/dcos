#include "state.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

/* A field is the lengths of its name and data, and then those with a 0 after each. */
typedef struct { uint32_t key, data; } Head;
static const char last_key[] = "end"; /* without it something is missing */

void state_data(State *s, const char *key, const void *data, size_t n)
{
    Head h = {(uint32_t)strlen(key), (uint32_t)n};
    size_t need = sizeof h + h.key + n + 2;
    if (n > UINT32_MAX - 1)
        return;
    if (s->n + need > s->cap)
        s->data = xrealloc(s->data, s->cap = (s->n + need) * 2);
    char *to = s->data + s->n;
    memcpy(to, &h, sizeof h);
    memcpy(to + sizeof h, key, h.key + 1u);
    to += sizeof h + h.key + 1;
    if (n)
        memcpy(to, data, n);
    to[n] = 0;
    s->n += need;
}

void state_num(State *s, const char *key, int64_t num) { state_data(s, key, &num, sizeof num); }

void state_str(State *s, const char *key, const char *text)
{
    if (text)
        state_data(s, key, text, strlen(text));
}

bool state_next(State *s, Field *f)
{
    Head h;
    if (s->n - s->at < sizeof h)
        return false;
    memcpy(&h, s->data + s->at, sizeof h);
    size_t left = s->n - s->at - sizeof h;
    if ((size_t)h.key + h.data + 2 > left)
        return false;
    f->key = s->data + s->at + sizeof h;
    f->data = f->key + h.key + 1;
    f->n = h.data;
    f->num = 0;
    if (f->n == sizeof f->num)
        memcpy(&f->num, f->data, sizeof f->num);
    s->at += sizeof h + h.key + h.data + 2;
    return strcmp(f->key, last_key) != 0;
}

bool field_is(const Field *f, const char *key) { return strcmp(f->key, key) == 0; }
void field_copy(const Field *f, char *out, size_t size) { snprintf(out, size, "%s", f->data); }

void state_members(State *s, const void *from, const Member *m, int n)
{
    for (; n-- > 0; m++) {
        const char *at = (const char *)from + m->at;
        switch (m->kind) {
        case M_YES: state_num(s, m->key, *(const bool *)at); break;
        case M_INT: state_num(s, m->key, *(const int *)(const void *)at); break;
        case M_UINT: state_num(s, m->key, *(const uint32_t *)(const void *)at); break;
        case M_LONG: state_num(s, m->key, (int64_t)*(const uint64_t *)(const void *)at); break;
        case M_REAL: state_data(s, m->key, at, sizeof(double)); break;
        case M_CHARS: state_str(s, m->key, at); break;
        case M_STRING: state_str(s, m->key, *(char *const *)(const void *)at); break;
        }
    }
}

bool field_member(const Field *f, void *to, const Member *m, int n)
{
    for (; n-- > 0; m++) {
        if (!field_is(f, m->key))
            continue;
        char *at = (char *)to + m->at;
        switch (m->kind) {
        case M_YES: *(bool *)at = f->num != 0; break;
        case M_INT: *(int *)(void *)at = (int)f->num; break;
        case M_UINT: *(uint32_t *)(void *)at = (uint32_t)f->num; break;
        case M_LONG: *(uint64_t *)(void *)at = (uint64_t)f->num; break;
        case M_REAL:
            if (f->n == sizeof(double))
                memcpy(at, f->data, sizeof(double));
            break;
        case M_CHARS: field_copy(f, at, m->size); break;
        case M_STRING:
            free(*(char **)(void *)at);
            *(char **)(void *)at = xstrdup(f->data);
            break;
        }
        return true;
    }
    return false;
}

int state_file(const State *s)
{
    State end = {0};
    state_num(&end, last_key, 1);
    int fd = memfd_create("dcos", MFD_CLOEXEC);
    const State *part[] = {s, &end};
    for (int i = 0; fd >= 0 && i < LEN(part); i++)
        for (size_t at = 0; at < part[i]->n;) {
            ssize_t w = write(fd, part[i]->data + at, part[i]->n - at);
            if (w < 0 && errno == EINTR)
                continue;
            if (w <= 0) {
                close(fd);
                fd = -1;
                break;
            }
            at += (size_t)w;
        }
    free(end.data);
    return fd;
}

bool state_read(State *s, int fd)
{
    struct stat st;
    *s = (State){0};
    if (fstat(fd, &st) != 0 || st.st_size <= 0)
        return false;
    s->data = xmalloc(s->cap = (size_t)st.st_size);
    while (s->n < s->cap) { /* not from where the one before has left it */
        ssize_t r = pread(fd, s->data + s->n, s->cap - s->n, (off_t)s->n);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            break;
        s->n += (size_t)r;
    }
    Field f = {0};
    while (state_next(s, &f))
        ;
    bool whole = f.key && field_is(&f, last_key);
    s->at = 0;
    return whole;
}

void state_free(State *s)
{
    free(s->data);
    *s = (State){0};
}
