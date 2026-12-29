#include "folio.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "child.h"
#include "term.h"

enum { PATIENCE = 30000, OLD = 600000 }; /* milliseconds */

static Folio now;
static uint64_t came, since;
static int fd = -1;
static pid_t pid;
static char answer[65536];
static size_t len;
static void (*tell)(void);

const Folio *folio_get(void) { return &now; }
bool folio_old(void) { return now.n && now_ms() - came > OLD; }

/* ---- is anything owned? ------------------------------------------------- */

/* A file of dcfolio. */
static FILE *file_of(const char *var, const char *sub, const char *file)
{
    char path[PATH_SIZE];
    const char *x = getenv(var), *home = getenv("HOME");
    if (x && *x == '/' ? fmt(path, sizeof path, "%s/dcfolio/%s", x, file) : home && *home && fmt(path, sizeof path, "%s/%s/dcfolio/%s", home, sub, file))
        return fopen(path, "re");
    return NULL;
}

/* Without that dcfolio is not run at all: it would ask the network for nothing. */
static bool any_owned(void)
{
    char line[1024];
    bool found = false;
    FILE *f = file_of("XDG_CONFIG_HOME", ".config", "config");
    while (f && !found && fgets(line, sizeof line, f)) { /* coin = night hold=5000 */
        const char *s = line + strspn(line, " \t");
        found = strncmp(s, "coin", 4) == 0 && strstr(s, "hold");
    }
    if (f)
        fclose(f);
    f = found ? NULL : file_of("XDG_STATE_HOME", ".local/state", "coins");
    while (f && !found && fgets(line, sizeof line, f)) /* +SOL:5@150, added in dcfolio */
        found = line[0] == '+' && strchr(line, ':');
    if (f)
        fclose(f);
    return found;
}

/* ---- the answer --------------------------------------------------------- */

/* What comes after a key of an object that has no others in it, or NULL. */
static const char *value_of(const char *object, const char *key)
{
    char name[40];
    snprintf(name, sizeof name, "\"%s\":", key);
    const char *s = strstr(object, name);
    return s ? s + strlen(name) + strspn(s + strlen(name), " \t\r\n") : NULL;
}

/* False if it is null. */
static bool number(const char *object, const char *key, double *out)
{
    char *end;
    const char *s = value_of(object, key);
    *out = s ? strtod(s, &end) : 0;
    return s && end != s && *out - *out == 0; /* neither infinite nor NaN */
}

static bool word(const char *object, const char *key, char *out, size_t size)
{
    const char *s = value_of(object, key);
    size_t n = 0;
    if (s && *s == '"')
        for (s++; *s && *s != '"' && *s != '\\' && n + 1 < size; s++)
            if ((unsigned char)*s > ' ' && (unsigned char)*s < 127)
                out[n++] = *s;
    out[n] = 0;
    return n > 0;
}

static int by_value(const void *a, const void *b)
{
    const Coin *x = a, *y = b;
    return x->value != y->value ? (x->value < y->value) - (x->value > y->value) : strcmp(x->symbol, y->symbol);
}

/* A coin without a price keeps the one that it had. Other assets, such as money, have no
 * source, and neither has a coin whose price did not come. */
static void add(Folio *to, const char *object, bool *priced)
{
    Coin c = {0};
    double amount;
    char source[24];
    if (!number(object, "amount", &amount) || amount <= 0 || !word(object, "symbol", c.symbol, sizeof c.symbol))
        return;
    word(object, "currency", c.currency, sizeof c.currency);
    if (word(object, "source", source, sizeof source) && number(object, "price", &c.price)) {
        c.known = number(object, "change_24h_percent", &c.change);
        number(object, "value", &c.value);
        if (!number(object, "value_change_24h", &c.gain))
            c.known = false;
        *priced = true;
    } else {
        int i = 0;
        while (i < now.n && (strcmp(now.of[i].symbol, c.symbol) != 0 || strcmp(now.of[i].currency, c.currency) != 0))
            i++;
        if (i == now.n)
            return;
        c = now.of[i];
    }
    to->of = xrealloc(to->of, (size_t)(to->n + 1) * sizeof *to->of);
    to->of[to->n++] = c;
}

static void read_answer(void)
{
    Folio to = {0};
    char *begin = NULL;
    bool text = false, whole = false, priced = false;
    answer[len] = 0;
    for (char *s = answer; *s; s++) {
        if (text) {
            if (*s == '\\' && s[1])
                s++;
            else if (*s == '"')
                text = false;
        } else if (*s == '"') {
            text = true;
        } else if (*s == '{') {
            begin = s;
        } else if (*s == '}' && begin) {
            *s = 0;
            add(&to, begin, &priced);
            begin = NULL;
        } else if (*s == ']') {
            whole = true;
        }
    }
    if (!whole) { /* it could not tell, or was stopped */
        free(to.of);
        return;
    }
    double value = 0, gain = 0;
    for (int i = 0; i < to.n; i++)
        if (to.of[i].known) {
            value += to.of[i].value;
            gain += to.of[i].gain;
        }
    to.known = value - gain > 0;
    to.change = to.known ? 100 * gain / (value - gain) : 0;
    if (to.n)
        qsort(to.of, (size_t)to.n, sizeof *to.of, by_value);
    free(now.of);
    now = to;
    if (priced)
        came = now_ms();
    tell();
}

/* ---- the program -------------------------------------------------------- */

static void hang_up(void)
{
    term_unwatch(fd);
    close(fd);
    fd = -1;
    child_left(pid);
}

static void readable(void *ctx)
{
    (void)ctx;
    ssize_t n = read(fd, answer + len, sizeof answer - 1 - len);
    if (n < 0 && (errno == EAGAIN || errno == EINTR))
        return;
    if (n > 0 && (len += (size_t)n) < sizeof answer - 1)
        return;
    hang_up();
    read_answer();
}

void folio_ask(const char *path, void (*changed)(void))
{
    const char *const argv[] = {path, "--json", NULL};
    tell = changed;
    if (fd >= 0) {
        if (now_ms() - since < PATIENCE)
            return;
        kill(pid, SIGTERM); /* it has not been waited for, so the number is still its own */
        hang_up();
    }
    if (!path[0] || !any_owned()) {
        if (now.n) {
            free(now.of);
            now = (Folio){0};
            changed();
        }
        return;
    }
    len = 0;
    since = now_ms();
    fd = child_start("/", argv, 1, &pid);
    if (fd >= 0 && !term_watch(fd, readable, NULL)) {
        close(fd);
        fd = -1;
        child_left(pid);
    }
}
