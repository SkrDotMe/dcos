#include "util.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static void *check(void *p)
{
    if (!p) {
        fputs("dcos: out of memory\n", stderr);
        exit(1);
    }
    return p;
}

void *xmalloc(size_t n) { return check(malloc(n ? n : 1)); }
void *xcalloc(size_t n, size_t size) { return check(calloc(n ? n : 1, size ? size : 1)); }
void *xrealloc(void *p, size_t n) { return check(realloc(p, n ? n : 1)); }

char *xstrdup(const char *s)
{
    size_t n = strlen(s) + 1;
    return memcpy(xmalloc(n), s, n);
}

uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

int utf8_decode(const char *str, size_t n, uint32_t *cp)
{
    const unsigned char *s = (const unsigned char *)str;
    if (n == 0) {
        *cp = 0;
        return 0;
    }
    if (s[0] < 0x80) {
        *cp = s[0];
        return 1;
    }
    int len = s[0] >= 0xF0 && s[0] < 0xF5 ? 4 : s[0] >= 0xE0 && s[0] < 0xF0 ? 3
            : s[0] >= 0xC2 && s[0] < 0xE0 ? 2 : 0;
    if (len && (size_t)len <= n) {
        static const uint32_t least[5] = {0, 0, 0x80, 0x800, 0x10000};
        uint32_t c = s[0] & (0x7F >> len);
        int i = 1;
        while (i < len && (s[i] & 0xC0) == 0x80)
            c = c << 6 | (s[i++] & 0x3F);
        if (i == len && c >= least[len] && c <= 0x10FFFF && (c < 0xD800 || c > 0xDFFF)) {
            *cp = c;
            return len;
        }
    }
    *cp = 0xDC00 | s[0];
    return 1;
}

int utf8_encode(uint32_t cp, char out[4])
{
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | cp >> 6);
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | cp >> 12);
        out[1] = (char)(0x80 | (cp >> 6 & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | cp >> 18);
    out[1] = (char)(0x80 | (cp >> 12 & 0x3F));
    out[2] = (char)(0x80 | (cp >> 6 & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

bool fmt(char *out, size_t size, const char *f, ...)
{
    va_list ap;
    va_start(ap, f);
    int n = vsnprintf(out, size, f, ap);
    va_end(ap);
    return n >= 0 && (size_t)n < size;
}

bool path_join(char *out, size_t size, const char *dir, const char *name)
{
    size_t n = strlen(dir);
    return fmt(out, size, "%s%s%s", dir, n && dir[n - 1] == '/' ? "" : "/", name);
}

const char *path_base(const char *path)
{
    const char *p = strrchr(path, '/');
    return p && p[1] ? p + 1 : path;
}

const char *path_ext(const char *name)
{
    const char *p = strrchr(name, '.');
    return p && p != name ? p + 1 : "";
}

void path_short(char *out, size_t size, const char *path)
{
    const char *home = getenv("HOME");
    size_t n = home ? strlen(home) : 0;
    if (n > 1 && strncmp(path, home, n) == 0 && (!path[n] || path[n] == '/'))
        snprintf(out, size, "~%s", path + n);
    else
        snprintf(out, size, "%s", path);
}

bool make_dirs(const char *path)
{
    char p[PATH_SIZE];
    if (!fmt(p, sizeof p, "%s", path))
        return false;
    for (char *s = p + 1; *s; s++)
        if (*s == '/') {
            *s = 0;
            if (mkdir(p, 0700) != 0 && errno != EEXIST)
                return false;
            *s = '/';
        }
    return mkdir(p, 0700) == 0 || errno == EEXIST;
}

void user_file(char *out, size_t size, const char *var, const char *sub, const char *file)
{
    const char *x = getenv(var), *home = getenv("HOME");
    bool ok = x && *x == '/' ? fmt(out, size, "%s/dcos/%s", x, file)
            : home && *home ? fmt(out, size, "%s/%s/dcos/%s", home, sub, file) : false;
    if (!ok)
        out[0] = 0;
}

char *base64(const char *s, size_t n)
{
    static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char *out = xmalloc(n / 3 * 4 + 8), *p = out;
    for (size_t i = 0; i < n; i += 3) {
        size_t left = n - i;
        unsigned v = (unsigned)(unsigned char)s[i] << 16;
        if (left > 1)
            v |= (unsigned)(unsigned char)s[i + 1] << 8;
        if (left > 2)
            v |= (unsigned char)s[i + 2];
        *p++ = b64[v >> 18];
        *p++ = b64[v >> 12 & 63];
        *p++ = left > 1 ? b64[v >> 6 & 63] : '=';
        *p++ = left > 2 ? b64[v & 63] : '=';
    }
    *p = 0;
    return out;
}

void size_text(char out[16], uint64_t bytes)
{
    static const char unit[] = "BKMGTPE";
    double v = (double)bytes;
    int u = 0;
    while (v >= 999.5 && u < 6)
        v /= 1024, u++;
    if (u == 0)
        snprintf(out, 16, "%d B", (int)bytes);
    else
        snprintf(out, 16, v < 9.95 ? "%.1f %c" : "%.0f %c", v, unit[u]);
}

char *trim(char *s)
{
    while (*s == ' ' || *s == '\t')
        s++;
    size_t n = strlen(s);
    while (n && strchr(" \t\r\n", s[n - 1]))
        s[--n] = 0;
    return s;
}

bool make_document(const char *path, const char *text)
{
    char dir[PATH_SIZE];
    struct stat st;
    if (stat(path, &st) == 0)
        return true;
    snprintf(dir, sizeof dir, "%.*s", (int)(strrchr(path, '/') - path), path);
    if (!make_dirs(dir))
        return false;
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    if (fd < 0)
        return false;
    size_t n = strlen(text);
    bool ok = write(fd, text, n) == (ssize_t)n;
    return close(fd) == 0 && ok;
}

void json_string(FILE *f, const char *s)
{
    uint32_t cp;
    fputc('"', f);
    for (size_t n = strlen(s); n;) {
        int k = utf8_decode(s, n, &cp);
        if (cp < ' ' || cp == 0x7f)
            fprintf(f, "\\u%04x", (unsigned)cp);
        else if (cp >= 0xd800 && cp < 0xe000) /* not UTF-8 */
            fputs("\\ufffd", f);
        else
            fprintf(f, "%s%.*s", cp == '"' || cp == '\\' ? "\\" : "", k, s);
        s += k;
        n -= (size_t)k;
    }
    fputc('"', f);
}
