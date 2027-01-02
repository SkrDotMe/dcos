#include "module.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static Module *list;
static int count;

enum { LONGEST = 360000 }; /* seconds: 100 hours */

int modules_count(void) { return count; }
Module *module_get(int i) { return &list[i]; }

Module *module_of(pid_t owner)
{
    for (int i = 0; i < count; i++)
        if (list[i].owner == owner)
            return &list[i];
    return NULL;
}

bool module_runs(const Module *m)
{
    return m->state == MODULE_PLAYING && m->duration && module_position(m) < m->duration;
}

int module_position(const Module *m)
{
    int64_t gone = m->state == MODULE_PLAYING ? ((int64_t)now_ms() - m->at) / 1000 : 0;
    if (gone < 0)
        gone = 0;
    return gone > m->duration - m->position ? m->duration : m->position + (int)gone;
}

/* The text of a stranger: what would do something in a terminal is taken out, and so is what is
 * not UTF-8. The end is cut between two characters. */
static void copy_text(char *out, size_t size, const char *s)
{
    size_t n = 0, left = strlen(s);
    while (left) {
        uint32_t c = 0;
        char t[4];
        int k = utf8_decode(s, left, &c);
        s += k;
        left -= (size_t)k;
        if (c == '\t' || c == '\n' || c == '\r')
            c = ' ';
        bool turns = (c >= 0x202a && c <= 0x202e) || (c >= 0x2066 && c <= 0x2069) || c == 0x200e || c == 0x200f; /* the direction */
        if (c < ' ' || (c >= 0x7f && c < 0xa0) || (c >= 0xd800 && c <= 0xdfff) || c == 0x2028 || c == 0x2029 || turns)
            continue;
        int len = utf8_encode(c, t);
        if (n + (size_t)len >= size)
            break;
        memcpy(out + n, t, (size_t)len);
        n += (size_t)len;
    }
    out[n] = 0;
    char *begin = trim(out);
    memmove(out, begin, strlen(begin) + 1);
}

/* Whole seconds or per cent. What comes after a point is left out, as many tell it. */
static bool number(const char *s, int most, int *out)
{
    size_t n = strspn(s, "0123456789");
    const char *end = s + n;
    if (*end == '.')
        end += 1 + strspn(end + 1, "0123456789");
    if (!n || n > 9 || *end)
        return false;
    int v = atoi(s);
    *out = v;
    return v <= most;
}

/* The names of the dc programs are theirs. */
bool module_name_taken(const char *name)
{
    static const char *const names[] = {"dcamp", "dcboard", "dcdocker", "dcedit", "dcfolio", "dcinstall", "dcjson", "dcmon", "dcnotes",
                                        "dcos", "dcprobe", "dcrss", "dcsaver", "dctop", "dcwar", "dczen", "system", "programs"};
    for (int i = 0; i < LEN(names); i++)
        if (strcasecmp(name, names[i]) == 0)
            return true;
    return false;
}

/* A number such as -12.5 at the beginning. Returns what is after it, or NULL. */
static const char *real(const char *s, double *out)
{
    const char *at = s + (*s == '-');
    size_t n = strspn(at, "0123456789"), part = 0;
    if (at[n] == '.' && at[n + 1] >= '0' && at[n + 1] <= '9')
        part = 1 + strspn(at + n + 1, "0123456789");
    if (!n || n > 15 || part > 16)
        return NULL;
    char t[40];
    snprintf(t, sizeof t, "%.*s", (int)((size_t)(at - s) + n + part), s);
    *out = strtod(t, NULL);
    return at + n + part;
}

/* One KEY=VALUE. False and why. */
static bool read_one(Module *m, const char *arg, char *why, size_t size)
{
    static const char *const states[MODULE_STATES] = {"", "playing", "paused", "busy", "good", "warn", "bad"};
    static const char *const does[DO_BUTTON] = {"previous", "pause", "next", "seek"};
    const char *eq = strchr(arg, '='), *v = eq ? eq + 1 : "";
    size_t n = eq ? (size_t)(eq - arg) : 0;
#define IS(key) (n == sizeof key - 1 && memcmp(arg, key, n) == 0)
    if (!eq) {
        snprintf(why, size, "KEY=VALUE is expected, not %.60s", arg);
        return false;
    }
    if (IS("title")) {
        copy_text(m->title, sizeof m->title, v);
        return true;
    }
    if (IS("text")) {
        copy_text(m->text, sizeof m->text, v);
        return true;
    }
    if (IS("name")) {
        char name[sizeof m->name];
        copy_text(name, sizeof name, v);
        if (!module_name_taken(name)) {
            if (name[0])
                memcpy(m->name, name, sizeof name);
            return true;
        }
        snprintf(why, size, "the name %s is taken", name);
        return false;
    }
    if (IS("state")) {
        for (m->state = 0; m->state < MODULE_STATES; m->state++)
            if (strcmp(v, states[m->state]) == 0)
                return true;
        snprintf(why, size, "state is playing, paused, busy, good, warn or bad, not %.60s", v);
        return false;
    }
    if (IS("row")) {
        if (m->rows == MODULE_ROWS) {
            snprintf(why, size, "there can be %d rows", MODULE_ROWS);
            return false;
        }
        const char *bar = strchr(v, '|');
        char left[200];
        snprintf(left, sizeof left, "%.*s", bar ? (int)imin((int)(bar - v), 199) : 199, v);
        copy_text(m->row[m->rows].left, sizeof m->row[0].left, left);
        copy_text(m->row[m->rows++].right, sizeof m->row[0].right, bar ? bar + 1 : "");
        return true;
    }
    if (IS("button")) {
        const char *colon = strchr(v, ':');
        char label[64];
        if (m->buttons == MODULE_BUTTONS) {
            snprintf(why, size, "there can be %d buttons", MODULE_BUTTONS);
            return false;
        }
        snprintf(label, sizeof label, "%.*s", colon ? imin((int)(colon - v), 63) : 0, v);
        copy_text(m->label[m->buttons], sizeof m->label[0], label);
        if (!m->label[m->buttons][0] || !colon[1 + strspn(colon + 1, " ")]) {
            snprintf(why, size, "button is NAME:COMMAND, not %.60s", v);
            return false;
        }
        if (fmt(m->command[DO_BUTTON + m->buttons++], sizeof m->command[0], "%s", colon + 1))
            return true;
        snprintf(why, size, "the command of button is too long");
        return false;
    }
    if (IS("value")) {
        const char *rest = real(v, &m->past[0]);
        if (rest && strlen(rest) <= 8) {
            copy_text(m->value, sizeof m->value, v);
            m->npast = 1;
            return true;
        }
        snprintf(why, size, "value is a number, and its unit if it has one, not %.60s", v);
        return false;
    }
    if (IS("range")) {
        const char *rest = real(v, &m->low);
        rest = rest && strncmp(rest, "..", 2) == 0 ? real(rest + 2, &m->high) : NULL;
        m->ranged = rest && !*rest && m->low < m->high;
        if (!m->ranged)
            snprintf(why, size, "range is LOW..HIGH, not %.60s", v);
        return m->ranged;
    }
    bool percent = IS("percent"), position = IS("position");
    if (percent || position || IS("duration")) {
        if (number(v, percent ? 100 : LONGEST, percent ? &m->percent : position ? &m->position : &m->duration))
            return true;
        snprintf(why, size, "%.*s is a number from 0 to %d, not %.60s", (int)n, arg, percent ? 100 : LONGEST, v);
        return false;
    }
#undef IS
    for (int i = 0; i < DO_BUTTON; i++)
        if (strlen(does[i]) == n && memcmp(arg, does[i], n) == 0) {
            if (fmt(m->command[i], sizeof m->command[i], "%s", v)) /* a part of a command is another command */
                return true;
            snprintf(why, size, "the command of %s is too long", does[i]);
            return false;
        }
    snprintf(why, size, "there is no key %.*s", (int)(n < 60 ? n : 60), arg);
    return false;
}

bool module_set(pid_t owner, const char *program, char *const *arg, int n, bool *changed, char *why, size_t size)
{
    Module *old = module_of(owner), to;
    memset(&to, 0, sizeof to); /* all of it: it is compared below */
    to.owner = owner;
    to.percent = -1;
    copy_text(to.name, sizeof to.name, program);
    *changed = false;
    for (int i = 0; i < n; i++)
        if (!read_one(&to, arg[i], why, size))
            return false;
    if (!to.title[0]) {
        snprintf(why, size, "title=TEXT is needed");
        return false;
    }
    if (to.duration && to.percent >= 0) {
        snprintf(why, size, "percent and duration do not go together");
        return false;
    }
    to.position = imin(to.position, to.duration);
    if (!old && count == MODULES) {
        snprintf(why, size, "there are too many already");
        return false;
    }
    if (old) {
        to.folded = old->folded;
        to.rank = old->rank;
        if (to.npast && old->npast) { /* one more in the graph */
            int keep = imin(old->npast, MODULE_PAST - 1);
            double now = to.past[0];
            memcpy(to.past, old->past + old->npast - keep, (size_t)keep * sizeof *to.past);
            to.past[keep] = now;
            to.npast = keep + 1;
        }
        /* The same again, when its clock is about right: nothing to draw. */
        int off = to.position - module_position(old);
        if (!to.npast && !old->npast && off >= -1 && off <= 1 && old->state == to.state && (to.state == MODULE_PLAYING || !off)
            && strcmp(old->name, to.name) == 0 && strcmp(old->title, to.title) == 0 && strcmp(old->text, to.text) == 0
            && old->duration == to.duration && old->percent == to.percent
            && old->rows == to.rows && old->buttons == to.buttons && memcmp(old->row, to.row, sizeof to.row) == 0 && memcmp(old->label, to.label, sizeof to.label) == 0
            && memcmp(old->command, to.command, sizeof to.command) == 0)
            return true;
    } else {
        list = xrealloc(list, (size_t)(count + 1) * sizeof *list);
        int at = count;
        while (at && list[at - 1].rank > to.rank)
            at--;
        memmove(list + at + 1, list + at, (size_t)(count++ - at) * sizeof *list);
        old = &list[at];
    }
    to.at = (int64_t)now_ms();
    *old = to;
    *changed = true;
    return true;
}

bool module_clear(pid_t owner)
{
    Module *m = module_of(owner);
    if (!m)
        return false;
    memmove(m, m + 1, (size_t)(list + --count - m) * sizeof *m);
    return true;
}

void module_rank(pid_t owner, int rank)
{
    Module *m = module_of(owner);
    if (!m || m->rank == rank)
        return;
    Module *own = xmalloc(sizeof *own); /* too large for the stack */
    *own = *m;
    own->rank = rank;
    module_clear(owner);
    int at = count;
    while (at && list[at - 1].rank > rank)
        at--;
    memmove(list + at + 1, list + at, (size_t)(count++ - at) * sizeof *list);
    list[at] = *own;
    free(own);
}

/* ---- for a new version of dcos ------------------------------------------ */

#define KEPT(kind, m) MEMBER("module.", Module, kind, m)
static const Member kept[] = {
    KEPT(M_CHARS, name), KEPT(M_CHARS, title), KEPT(M_CHARS, text), KEPT(M_INT, state), KEPT(M_INT, position),
    KEPT(M_INT, duration), KEPT(M_INT, percent), KEPT(M_LONG, at), KEPT(M_YES, folded),
    KEPT(M_INT, rank), KEPT(M_INT, rows), KEPT(M_INT, buttons), KEPT(M_CHARS, value), KEPT(M_YES, ranged), KEPT(M_REAL, low), KEPT(M_REAL, high),
#define KEPT_ROW(i) KEPT(M_CHARS, row[i].left), KEPT(M_CHARS, row[i].right)
    KEPT_ROW(0), KEPT_ROW(1), KEPT_ROW(2), KEPT_ROW(3), KEPT_ROW(4),
    KEPT(M_CHARS, label[0]), KEPT(M_CHARS, label[1]), KEPT(M_CHARS, label[2]),
    KEPT(M_CHARS, command[DO_BUTTON]), KEPT(M_CHARS, command[DO_BUTTON + 1]), KEPT(M_CHARS, command[DO_BUTTON + 2]),
    KEPT(M_CHARS, command[DO_PREVIOUS]), KEPT(M_CHARS, command[DO_PAUSE]), KEPT(M_CHARS, command[DO_NEXT]), KEPT(M_CHARS, command[DO_SEEK]),
};

void modules_save(State *s)
{
    for (int i = 0; i < count; i++) {
        state_num(s, "module", list[i].owner); /* it is a child of this process, and stays one */
        state_members(s, &list[i], kept, LEN(kept));
        if (list[i].npast)
            state_data(s, "module.past", list[i].past, (size_t)list[i].npast * sizeof *list[i].past);
    }
}

bool modules_load(const Field *f)
{
    if (field_is(f, "module")) {
        if (count == MODULES)
            return true;
        list = xrealloc(list, (size_t)(count + 1) * sizeof *list);
        memset(&list[count], 0, sizeof *list);
        list[count].percent = -1;
        list[count++].owner = (pid_t)f->num;
        return true;
    }
    Module *m = count ? &list[count - 1] : NULL;
    if (m && field_is(f, "module.past")) {
        m->npast = (int)(f->n <= sizeof m->past ? f->n / sizeof *m->past : 0);
        memcpy(m->past, f->data, (size_t)m->npast * sizeof *m->past);
        return true;
    }
    if (!m || !field_member(f, m, kept, LEN(kept)))
        return false;
    m->rows = iclamp(m->rows, 0, MODULE_ROWS);
    m->buttons = iclamp(m->buttons, 0, MODULE_BUTTONS);
    m->state = iclamp(m->state, 0, MODULE_STATES - 1);
    m->duration = iclamp(m->duration, 0, LONGEST);
    m->position = iclamp(m->position, 0, LONGEST);
    m->percent = iclamp(m->percent, -1, 100);
    return true;
}
