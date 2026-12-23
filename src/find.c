#include "find.h"

#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

char **found;
int nfound;
static int cap, at; /* at: the next one to look into; -1 is the root */
static char root[PATH_SIZE];
static bool with_hidden, active;
static dev_t disk;

void find_end(void)
{
    for (int i = 0; i < nfound; i++)
        free(found[i]);
    free(found);
    found = NULL;
    nfound = cap = 0;
    active = false;
}

void find_start(const char *dir, bool hidden)
{
    struct stat st;
    find_end();
    snprintf(root, sizeof root, "%s", dir);
    with_hidden = hidden;
    at = -1;
    active = stat(dir, &st) == 0;
    disk = st.st_dev;
}

static void look_into(const char *sub)
{
    char path[PATH_SIZE];
    struct stat st;
    int fd = path_join(path, sizeof path, root, sub) ? open(path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC) : -1;
    /* The root itself may be a link; of the others O_NOFOLLOW sees to that. */
    if (fd < 0 && !*sub)
        fd = open(root, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    DIR *d = fd >= 0 && fstat(fd, &st) == 0 && st.st_dev == disk ? fdopendir(fd) : NULL;
    if (!d) {
        if (fd >= 0)
            close(fd);
        return;
    }
    struct dirent *e;
    while (nfound < FIND_MAX && (e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || (e->d_name[0] == '.' && !with_hidden))
            continue;
        bool dir = e->d_type == DT_DIR;
        if (e->d_type == DT_UNKNOWN)
            dir = fstatat(fd, e->d_name, &st, AT_SYMLINK_NOFOLLOW) == 0 && S_ISDIR(st.st_mode);
        if (!fmt(path, sizeof path, "%s%s%s", sub, e->d_name, dir ? "/" : ""))
            continue;
        if (nfound == cap)
            found = xrealloc(found, (size_t)(cap = cap ? cap * 2 : 256) * sizeof *found);
        found[nfound++] = xstrdup(path);
    }
    closedir(d);
}

bool find_step(int ms)
{
    uint64_t end = now_ms() + (uint64_t)ms;
    while (active && now_ms() < end) {
        if (at < 0)
            look_into("");
        else if (found[at][strlen(found[at]) - 1] == '/')
            look_into(found[at]); /* what is in it goes to the end of the list */
        at++;
        active = at < nfound && nfound < FIND_MAX;
    }
    return active;
}

/* ---- matching ---------------------------------------------------------- */

static bool starts_word(const char *text, const char *p)
{
    return p == text || strchr("/ ._-", p[-1]) != NULL;
}

static int match_word(const char *w, size_t n, const char *text, const char *base)
{
    int best = -1;
    for (const char *p = text; *p; p++) {
        if (strncasecmp(p, w, n) != 0)
            continue;
        int s = 400 + (starts_word(text, p) ? 60 : 0) + (p >= base ? 80 : 0) + (p == base ? 40 : 0)
                + (!p[n] || strchr("/ ._-", p[n]) ? 30 : 0) + (p == base && strlen(base) == n ? 60 : 0);
        best = imax(best, s);
    }
    if (best >= 0 || n < 2)
        return best;
    /* The letters in their order: "tdc" finds test_dcos. */
    int gaps = 0, starts = 0;
    const char *p = text, *last = NULL;
    for (size_t i = 0; i < n; i++, p++) {
        while (*p && tolower((unsigned char)*p) != tolower((unsigned char)w[i]))
            p++;
        if (!*p)
            return -1;
        starts += starts_word(text, p);
        if (last)
            gaps += imin((int)(p - last - 1), 20);
        last = p;
    }
    return imax(200 + starts * 20 - gaps * 5, 1);
}

int match(const char *pattern, const char *text)
{
    size_t len = strlen(text);
    const char *base = text; /* the last part of a path; the slash of a folder is at the end */
    for (const char *p = text; *p; p++)
        if (*p == '/' && p[1])
            base = p + 1;
    int sum = 0;
    for (const char *w = pattern; *w;) {
        w += strspn(w, " ");
        size_t n = strcspn(w, " ");
        if (!n)
            break;
        int s = match_word(w, n, text, base);
        if (s < 0)
            return -1;
        sum += s;
        w += n;
    }
    return imax(sum - (int)imin((int)len, 200) / 4, 0);
}
