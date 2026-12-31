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
static bool is_taken(const char *name)
{
    static const char *const names[] = {"dcamp", "dcboard", "dcdocker", "dcedit", "dcfolio", "dcinstall", "dcjson", "dcmon", "dcnotes",
                                        "dcos", "dcprobe", "dcrss", "dcsaver", "dctop", "dcwar", "dczen", "system", "programs"};
    for (int i = 0; i < LEN(names); i++)
        if (strcasecmp(name, names[i]) == 0)
            return true;
    return false;
}

/* One KEY=VALUE. False and why. */
static bool read_one(Module *m, const char *arg, char *why, size_t size)
{
    static const char *const states[MODULE_STATES] = {"", "playing", "paused", "busy", "good", "warn", "bad"};
    static const char *const does[MODULE_DOES] = {"previous", "pause", "next", "seek"};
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
        if (!is_taken(name)) {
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
    bool percent = IS("percent"), position = IS("position");
    if (percent || position || IS("duration")) {
        if (number(v, percent ? 100 : LONGEST, percent ? &m->percent : position ? &m->position : &m->duration))
            return true;
        snprintf(why, size, "%.*s is a number from 0 to %d, not %.60s", (int)n, arg, percent ? 100 : LONGEST, v);
        return false;
    }
#undef IS
    for (int i = 0; i < MODULE_DOES; i++)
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
        /* The same again, when its clock is about right: nothing to draw. */
        int off = to.position - module_position(old);
        if (off >= -1 && off <= 1 && old->state == to.state && (to.state == MODULE_PLAYING || !off)
            && strcmp(old->name, to.name) == 0 && strcmp(old->title, to.title) == 0 && strcmp(old->text, to.text) == 0
            && old->duration == to.duration && old->percent == to.percent
            && memcmp(old->command, to.command, sizeof to.command) == 0)
            return true;
    } else {
        list = xrealloc(list, (size_t)(count + 1) * sizeof *list);
        old = &list[count++];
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

/* ---- for a new version of dcos ------------------------------------------ */

#define KEPT(kind, m) MEMBER("module.", Module, kind, m)
static const Member kept[] = {
    KEPT(M_CHARS, name), KEPT(M_CHARS, title), KEPT(M_CHARS, text), KEPT(M_INT, state), KEPT(M_INT, position),
    KEPT(M_INT, duration), KEPT(M_INT, percent), KEPT(M_LONG, at), KEPT(M_YES, folded),
    KEPT(M_CHARS, command[DO_PREVIOUS]), KEPT(M_CHARS, command[DO_PAUSE]), KEPT(M_CHARS, command[DO_NEXT]), KEPT(M_CHARS, command[DO_SEEK]),
};

void modules_save(State *s)
{
    for (int i = 0; i < count; i++) {
        state_num(s, "module", list[i].owner); /* it is a child of this process, and stays one */
        state_members(s, &list[i], kept, LEN(kept));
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
    if (!count || !field_member(f, &list[count - 1], kept, LEN(kept)))
        return false;
    Module *m = &list[count - 1];
    m->state = iclamp(m->state, 0, MODULE_STATES - 1);
    m->duration = iclamp(m->duration, 0, LONGEST);
    m->position = iclamp(m->position, 0, LONGEST);
    m->percent = iclamp(m->percent, -1, 100);
    return true;
}
