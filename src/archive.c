#include "archive.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

enum { END = 22, HEAD = 46, LIST_MAX = 16 << 20 };

static uint32_t u16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t u32(const uint8_t *p) { return u16(p) | u16(p + 2) << 16; }
static uint64_t u64(const uint8_t *p) { return u32(p) | (uint64_t)u32(p + 4) << 32; }

static bool read_at(int fd, void *b, size_t n, uint64_t at)
{
    for (size_t got = 0; got < n;) {
        ssize_t r = pread(fd, (char *)b + got, n - got, (off_t)(at + got));
        if (r <= 0)
            return false;
        got += (size_t)r;
    }
    return true;
}

bool archive_zip(int fd, bool (*each)(void *ctx, const Packed *p), void *ctx)
{
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size < END)
        return false;
    /* The list is at the end, and what tells where is after it, before a comment. */
    uint64_t all = (uint64_t)st.st_size;
    size_t n = all < 65536 + END ? (size_t)all : 65536 + END, i = n - END;
    uint8_t *tail = xmalloc(n);
    bool found = read_at(fd, tail, n, all - n);
    while (found && u32(tail + i) != 0x06054b50)
        if (i-- == 0)
            found = false;
    if (!found) {
        free(tail);
        return false;
    }
    uint64_t size = u32(tail + i + 12), at = u32(tail + i + 16), end = all - n + i;
    if ((size == UINT32_MAX || at == UINT32_MAX) && i >= 20 && u32(tail + i - 20) == 0x07064b50) { /* a large one */
        uint8_t big[56];
        uint64_t where = u64(tail + i - 20 + 8);
        if (where < all && read_at(fd, big, sizeof big, where) && u32(big) == 0x06064b50) {
            size = u64(big + 40);
            end = where;
        }
    }
    free(tail);
    if (size > end)
        return false;
    /* Counted from the end: a program that unpacks itself may come first. */
    at = end - size;
    bool whole = size <= LIST_MAX;
    n = whole ? (size_t)size : LIST_MAX;
    uint8_t *list = xmalloc(n + 1);
    if (!read_at(fd, list, n, at)) {
        free(list);
        return false;
    }
    for (i = 0; i + HEAD <= n && u32(list + i) == 0x02014b50;) {
        const uint8_t *h = list + i;
        size_t name = u16(h + 28), extra = u16(h + 30), comment = u16(h + 32);
        if (i + HEAD + name + extra + comment > n)
            break;
        Packed p = {(const char *)h + HEAD, name, u32(h + 24), name && h[HEAD + name - 1] == '/'};
        if (p.size == UINT32_MAX) /* the true size is the first number of the field 1 */
            for (size_t k = 0; k + 12 <= extra; k += 4 + u16(h + HEAD + name + k + 2))
                if (u16(h + HEAD + name + k) == 1) {
                    p.size = u64(h + HEAD + name + k + 4);
                    break;
                }
        if (!each(ctx, &p))
            break;
        i += HEAD + name + extra + comment;
    }
    free(list);
    return true;
}

bool archive_is_tar(const char *name, const char *start, size_t n)
{
    static const char *const ends[] = {".tar", ".tgz", ".tbz2", ".tbz", ".txz", ".tzst", ".tar.gz", ".tar.bz2",
                                       ".tar.xz", ".tar.zst", ".tar.lz", ".tar.lz4", ".tar.lzma", ".tar.Z"};
    size_t len = strlen(name);
    if (n > 262 && memcmp(start + 257, "ustar", 5) == 0)
        return true;
    for (int i = 0; i < LEN(ends); i++)
        if (len > strlen(ends[i]) && strcasecmp(name + len - strlen(ends[i]), ends[i]) == 0)
            return true;
    return false;
}

/* -rw-r--r-- alice/users 1234 2026-01-31 12:00 src/main.c */
bool archive_tar_line(const char *s, size_t n, Packed *p)
{
    size_t i = 0, from[5] = {0};
    for (int f = 0; f < 5; f++) {
        while (i < n && s[i] == ' ')
            i++;
        from[f] = i;
        while (i < n && s[i] != ' ')
            i++;
    }
    i++; /* one space: the name may begin with others */
    if (i >= n || from[1] < 10 || !strchr("-dlhcbps", s[0]))
        return false;
    *p = (Packed){s + i, n - i, 0, s[0] == 'd'};
    for (size_t k = from[2]; k < n && s[k] >= '0' && s[k] <= '9'; k++)
        p->size = p->size * 10 + (uint64_t)(s[k] - '0');
    return true;
}
