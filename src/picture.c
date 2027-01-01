#include "picture.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define SHARED "/dev/shm/"
enum { PIC_MAX = 64 << 20, PIC_SIDE = 16384 }; /* bytes; pixels */

/* ---- files in the shared memory ---------------------------------------- */

static void path_of(const char *name, char path[PIC_NAME + 16]) { fmt(path, PIC_NAME + 16, SHARED "%s", name); }

static void new_name(char name[PIC_NAME])
{
    static unsigned n;
    snprintf(name, PIC_NAME, "dcos-picture-%d-%u", (int)getpid(), n++);
}

static void remove_name(char name[PIC_NAME])
{
    char path[PIC_NAME + 16];
    if (!name[0])
        return;
    path_of(name, path);
    unlink(path);
    name[0] = 0;
}

static int create(char name[PIC_NAME])
{
    char path[PIC_NAME + 16];
    new_name(name);
    path_of(name, path);
    int fd = open(path, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0)
        name[0] = 0;
    return fd;
}

static bool write_all(int fd, const char *s, size_t n)
{
    while (n) {
        ssize_t w = write(fd, s, n);
        if (w < 0 && errno == EINTR)
            continue;
        if (w <= 0)
            return false;
        s += w;
        n -= (size_t)w;
    }
    return true;
}

/* Takes the file of a program from it: it gets another name, and the next picture of the
 * program is a new file. It is never mapped, because the program could still cut it.
 * mpv uses one name for all. When its window changes, there may already be the next picture, of
 * another size, when the one before is heard of. That is left for the order that comes after.
 * least: the size that it should have, or 0. A whole page more is not a picture of that size. */
static int take(const char *theirs, char name[PIC_NAME], size_t *size, size_t least)
{
    char path[300], own[PIC_NAME + 16];
    struct stat st;
    while (*theirs == '/')
        theirs++;
    name[0] = 0;
    if (!*theirs || *theirs == '.' || strchr(theirs, '/') || !fmt(path, sizeof path, SHARED "%s", theirs))
        return -1;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0)
        return -1;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != getuid() || st.st_size <= 0) {
        close(fd);
        return -1;
    }
    *size = (size_t)st.st_size;
    if (least && (*size < least || *size >= least + 4096)) {
        close(fd);
        return -1;
    }
    new_name(name);
    path_of(name, own);
    if (rename(path, own) != 0) {
        unlink(path);
        name[0] = 0;
    }
    return fd;
}

/* ---- to the terminal --------------------------------------------------- */

static struct { char name[PIC_NAME]; uint64_t at; } given[4];

bool pic_busy(void)
{
    int n = 0;
    uint64_t t = now_ms();
    for (int i = 0; i < LEN(given); i++) {
        char path[PIC_NAME + 16];
        if (!given[i].name[0])
            continue;
        path_of(given[i].name, path);
        if (access(path, F_OK) != 0)
            given[i].name[0] = 0;
        else if (t - given[i].at > 2000) /* it never will */
            remove_name(given[i].name);
        else
            n++;
    }
    return n > 1;
}

void pic_forget(void)
{
    for (int i = 0; i < LEN(given); i++)
        remove_name(given[i].name);
}

bool pic_give(Picture *p, char name[PIC_NAME])
{
    int slot = 0;
    for (int i = 0; i < LEN(given); i++)
        if (!given[i].name[0] || (given[slot].name[0] && given[i].at < given[slot].at))
            slot = i;
    if (!p->name[0]) { /* given already, maybe to another terminal: a copy */
        char b[65536];
        ssize_t n = 0;
        int fd = create(p->name);
        if (fd < 0)
            return false;
        for (off_t at = 0; (n = pread(p->fd, b, sizeof b, at)) > 0; at += n)
            if (!write_all(fd, b, (size_t)n)) {
                n = -1;
                break;
            }
        close(fd);
        if (n < 0) {
            remove_name(p->name);
            return false;
        }
    }
    remove_name(given[slot].name);
    memcpy(given[slot].name, p->name, PIC_NAME);
    given[slot].at = now_ms();
    memcpy(name, p->name, PIC_NAME);
    p->name[0] = 0;
    return true;
}

bool pic_try(char name[PIC_NAME])
{
    int fd = create(name);
    if (fd < 0)
        return false;
    bool ok = write_all(fd, "\0\0\0", 3);
    close(fd);
    return ok;
}

void pic_try_end(const char *name)
{
    char own[PIC_NAME];
    snprintf(own, sizeof own, "%s", name);
    remove_name(own);
}

/* ---- orders of a program ----------------------------------------------- */

/* What comes in many parts. */
typedef struct PicParts {
    char keys[300]; /* of the first one */
    char *data;
    size_t n, room;
    bool bad;
} PicParts;

typedef struct {
    int action, medium, format, quiet, deletes, packed; /* letters and numbers */
    int w, h, more, stay, from_x, from_y, from_w, from_h, cols, rows, virtual;
    uint32_t id, number;
} Keys;

static Keys read_keys(const char *s)
{
    Keys k = {.action = 't', .medium = 'd', .format = 32, .deletes = 'a'};
    while (*s) {
        char key = *s++;
        if (*s++ != '=' || !*s)
            break;
        char letter = *s;
        unsigned long v = strtoul(s, NULL, 10);
        int n = v > 1 << 24 ? 1 << 24 : (int)v;
        switch (key) {
        case 'a': k.action = letter; break;
        case 't': k.medium = letter; break;
        case 'd': k.deletes = letter; break;
        case 'o': k.packed = letter; break;
        case 'f': k.format = n; break;
        case 'q': k.quiet = n; break;
        case 's': k.w = n; break;
        case 'v': k.h = n; break;
        case 'm': k.more = n; break;
        case 'C': k.stay = n; break;
        case 'x': k.from_x = n; break;
        case 'y': k.from_y = n; break;
        case 'w': k.from_w = n; break;
        case 'h': k.from_h = n; break;
        case 'c': k.cols = n; break;
        case 'r': k.rows = n; break;
        case 'U': k.virtual = n; break;
        case 'i': k.id = (uint32_t)v; break;
        case 'I': k.number = (uint32_t)v; break;
        }
        s += strcspn(s, ",");
        if (*s)
            s++;
    }
    return k;
}

static void answer(Vt *v, const Keys *k, const char *problem)
{
    char b[160];
    if ((!k->id && !k->number) || k->quiet > 1 || (!problem && k->quiet))
        return;
    int n = snprintf(b, sizeof b, "\x1b_G");
    if (k->id)
        n += snprintf(b + n, sizeof b - (size_t)n, "i=%u", k->id);
    if (k->number)
        n += snprintf(b + n, sizeof b - (size_t)n, "%sI=%u", k->id ? "," : "", k->number);
    n += snprintf(b + n, sizeof b - (size_t)n, ";%s\x1b\\", problem ? problem : "OK");
    if (v->reply)
        v->reply(v->ctx, b, (size_t)n);
}

static void parts_free(Vt *v)
{
    if (v->parts)
        free(v->parts->data);
    free(v->parts);
    v->parts = NULL;
}

static void picture_free(Picture *p)
{
    if (!p)
        return;
    remove_name(p->name);
    if (p->fd >= 0)
        close(p->fd);
    free(p);
}

void pic_drop(Vt *v)
{
    picture_free(v->picture);
    v->picture = NULL;
    parts_free(v);
}

static size_t unbase64(const char *s, char *out)
{
    static signed char value[256];
    size_t n = 0;
    uint32_t acc = 0;
    int bits = 0;
    if (!value['B']) {
        memset(value, -1, sizeof value);
        for (int i = 0; i < 64; i++)
            value[(unsigned char)"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"[i]] = (signed char)i;
    }
    for (; value[(unsigned char)*s] >= 0; s++) {
        acc = acc << 6 | (uint32_t)value[(unsigned char)*s];
        if ((bits += 6) >= 8)
            out[n++] = (char)(acc >> (bits -= 8) & 0xFF);
    }
    return n;
}

/* The size of a PNG is in its beginning. */
static bool png_size(Picture *p)
{
    unsigned char b[24];
    if (pread(p->fd, b, sizeof b, 0) != sizeof b || memcmp(b, "\x89PNG\r\n\x1a\n", 8) != 0)
        return false;
    for (int i = 0; i < 2; i++) {
        const unsigned char *s = b + 16 + 4 * i;
        uint32_t n = (uint32_t)s[0] << 24 | (uint32_t)s[1] << 16 | (uint32_t)s[2] << 8 | s[3];
        *(i ? &p->h : &p->w) = n > PIC_SIDE ? 0 : (int)n;
    }
    return true;
}

/* Makes a picture of the data. Returns what is wrong, or NULL. */
static const char *make(const Keys *k, const char *data, size_t n, Picture **out)
{
    Picture *p = xcalloc(1, sizeof *p);
    static uint64_t serial;
    const char *problem = NULL;
    p->fd = -1;
    p->format = k->format;
    p->w = k->w;
    p->h = k->h;
    p->packed = k->packed == 'z';
    p->id = k->id;
    p->serial = ++serial;
    size_t least = (size_t)imax(p->w, 0) * (size_t)imax(p->h, 0) * (p->format == 24 ? 3 : 4);
    if (k->medium == 's') {
        char name[256];
        if (n >= sizeof name || memchr(data, 0, n)) {
            problem = "EINVAL:the name";
        } else {
            memcpy(name, data, n);
            name[n] = 0;
            if ((p->fd = take(name, p->name, &p->size, p->packed || p->format == 100 ? 0 : least)) < 0)
                problem = "EBADF:no such picture in the shared memory";
        }
    } else if (k->medium == 'd') {
        if (!n)
            problem = "ENODATA:no data";
        else if ((p->fd = create(p->name)) < 0 || !write_all(p->fd, data, n))
            problem = "EIO:no shared memory";
        p->size = n;
    } else { /* files are not read for a program */
        problem = "EINVAL:only direct data and shared memory";
    }
    if (!problem && p->format != 24 && p->format != 32 && p->format != 100)
        problem = "EINVAL:the format";
    if (!problem && p->format == 100 && !png_size(p))
        problem = "EBADPNG:not a PNG";
    if (!problem && (p->w < 1 || p->h < 1 || p->w > PIC_SIDE || p->h > PIC_SIDE || p->size > PIC_MAX))
        problem = "EINVAL:the size";
    if (!problem && p->format != 100 && !p->packed && p->size < least)
        problem = "ENODATA:too little data";
    if (problem) {
        picture_free(p);
        p = NULL;
    }
    *out = p;
    return problem;
}

void pic_cells(const Picture *p, int cell_w, int cell_h, int *cols, int *rows)
{
    *cols = p->cols ? p->cols : (p->from_w + cell_w - 1) / cell_w;
    *rows = p->rows ? p->rows : (p->from_h + cell_h - 1) / cell_h;
    if (p->cols && !p->rows) /* the other side follows */
        *rows = imax((int)(((int64_t)p->from_h * p->cols * cell_w / p->from_w + cell_h - 1) / cell_h), 1);
    else if (p->rows && !p->cols)
        *cols = imax((int)(((int64_t)p->from_w * p->rows * cell_h / p->from_h + cell_w - 1) / cell_w), 1);
}

static bool place(Vt *v, const Keys *k, int *cols, int *rows)
{
    Picture *p = v->picture;
    p->owner = v;
    p->shown = !k->virtual;
    p->alt = v->on_alt;
    p->x = v->x;
    p->line = v->y + (v->on_alt ? 0 : (int64_t)v->pushed);
    p->from_x = imin(k->from_x, p->w - 1);
    p->from_y = imin(k->from_y, p->h - 1);
    p->from_w = imin(k->from_w ? k->from_w : p->w, p->w - p->from_x);
    p->from_h = imin(k->from_h ? k->from_h : p->h, p->h - p->from_y);
    p->cols = imin(k->cols, 2000);
    p->rows = imin(k->rows, 2000);
    pic_cells(p, v->cell_w, v->cell_h, cols, rows);
    p->made.cols = 0;
    if (k->cols || k->rows) { /* both are told to the terminal */
        p->cols = *cols;
        p->rows = *rows;
    } else if (p->alt) {
        p->made.cols = v->cols;
        p->made.rows = v->rows;
        p->made.cell_w = v->cell_w;
        p->made.cell_h = v->cell_h;
        p->made.x = v->x;
        p->made.y = v->y;
    }
    return p->shown && !k->stay;
}

/* Where something of so many cells goes, when it had that place before. */
static int place_in(int all, int takes, int was_all, int was_takes, int was_at)
{
    int left = was_all - was_takes;
    return left > 0 ? iclamp((all - takes) * was_at / left, 0, all - takes) : (all - takes) / 2;
}

void pic_fit(Vt *v)
{
    Picture *p = v->picture;
    if (!p || !p->made.cols || !v->cell_w)
        return;
    p->cols = p->rows = 0;
    p->x = p->made.x;
    p->line = p->made.y;
    if (v->cols == p->made.cols && v->rows == p->made.rows && v->cell_w == p->made.cell_w && v->cell_h == p->made.cell_h)
        return;
    /* It fills as much of the window as it did, in the direction where there is less room. */
    double w = (double)p->from_w / (p->made.cols * p->made.cell_w), h = (double)p->from_h / (p->made.rows * p->made.cell_h);
    double by_w = (double)(v->cols * v->cell_w) / p->from_w, by_h = (double)(v->rows * v->cell_h) / p->from_h;
    double by = (w > h ? w : h) * (by_w < by_h ? by_w : by_h);
    int cols, rows;
    pic_cells(p, p->made.cell_w, p->made.cell_h, &cols, &rows);
    p->cols = iclamp((int)(p->from_w * by / v->cell_w + 0.5), 1, v->cols);
    p->rows = iclamp((int)(p->from_h * by / v->cell_h + 0.5), 1, v->rows);
    p->x = place_in(v->cols, p->cols, p->made.cols, cols, p->made.x);
    p->line = place_in(v->rows, p->rows, p->made.rows, rows, p->made.y);
}

static void drop_some(Vt *v, const Keys *k)
{
    Picture *p = v->picture;
    int how = k->deletes | 32;
    if (!p || (how == 'i' && k->id != p->id) || how == 'n' || how == 'f')
        return;
    if (k->deletes == how && p->id) /* it may be shown again */
        p->shown = false;
    else
        pic_drop(v);
}

static bool obey(Vt *v, const Keys *k, const char *data, size_t n, int *cols, int *rows)
{
    Picture *p = NULL;
    const char *problem = NULL;
    switch (k->action) {
    case 'q':
        problem = make(k, data, n, &p);
        picture_free(p);
        answer(v, k, problem);
        return false;
    case 't': case 'T':
        /* When two come at once from one file, the second one has nothing left: the first has all. */
        problem = make(k, data, n, &p);
        if (p) {
            picture_free(v->picture);
            v->picture = p;
        }
        answer(v, k, problem);
        return p && k->action == 'T' && place(v, k, cols, rows);
    case 'p':
        if (!v->picture || v->picture->id != k->id)
            problem = "ENOENT:no such picture";
        answer(v, k, problem);
        return !problem && place(v, k, cols, rows);
    case 'd':
        drop_some(v, k);
        return false;
    }
    answer(v, k, "EINVAL:not known here");
    return false;
}

bool pic_order(Vt *v, int *cols, int *rows)
{
    if (!v->slen || v->str[0] != 'G')
        return false;
    v->str[v->slen] = 0;
    char *keys = v->str + 1, *text = strchr(keys, ';');
    if (text)
        *text++ = 0;
    else
        text = v->str + v->slen;
    Keys k = read_keys(keys);
    /* mpv says that more is coming also when the picture is in the shared memory. */
    bool more = k.more && k.medium == 'd' && k.action != 'd' && k.action != 'p';
    if (!v->parts && !more) {
        size_t n = unbase64(text, text); /* it gets shorter */
        return obey(v, &k, text, n, cols, rows);
    }
    if (!v->parts) {
        v->parts = xcalloc(1, sizeof *v->parts);
        v->parts->bad = !fmt(v->parts->keys, sizeof v->parts->keys, "%s", keys);
    } else if (strchr(keys, 'a')) { /* the rest of the one before never came */
        parts_free(v);
        if (text > keys && text < v->str + v->slen)
            text[-1] = ';';
        return pic_order(v, cols, rows);
    }
    PicParts *all = v->parts;
    size_t n = strlen(text);
    if (all->n + n > PIC_MAX) {
        all->bad = true;
    } else {
        if (all->n + n > all->room)
            all->data = xrealloc(all->data, all->room = (all->n + n) * 2);
        all->n += unbase64(text, all->data + all->n);
    }
    if (k.more)
        return false;
    k = read_keys(all->keys);
    bool past = !all->bad && obey(v, &k, all->data ? all->data : "", all->n, cols, rows);
    parts_free(v);
    return past;
}
