#include "own.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

OwnAction *own_actions;
int nown;
char own_problem[200], own_file[PATH_SIZE];

static const char text[] =
    "# Your own actions in dcos: ~/.config/dcos/actions\n"
    "#\n"
    "# [Name]           what it is called in the search (:) and on its tab\n"
    "# key = P          a key for it in the files, one that dcos does not use itself\n"
    "# command = ...    a command of the shell (sh)\n"
    "# tab = no         run it in the background and tell how it went; yes is the default\n"
    "#\n"
    "# \"$@\" in the command stands for the marked files, or else the one under the cursor.\n"
    "# Keep the quotes: they hold names with spaces together. The command is run in the\n"
    "# folder that the files show. What you save here is in use at once.\n"
    "#\n"
    "# Some examples. Take away the # to have one:\n"
    "#\n"
    "#[Shrink the pictures]\n"
    "#key = P\n"
    "#command = mogrify -resize 50% \"$@\"\n"
    "#tab = no\n"
    "#\n"
    "#[Count the words]\n"
    "#key = C\n"
    "#command = wc -- \"$@\"\n"
    "#\n"
    "#[Commit what is staged]\n"
    "#command = git commit\n";

int own_named(const char *name)
{
    for (int i = 0; i < nown; i++)
        if (strcmp(own_actions[i].name, name) == 0)
            return i;
    return -1;
}

int own_of_key(uint32_t key)
{
    for (int i = 0; i < nown; i++)
        if (key && own_actions[i].key == key)
            return i;
    return -1;
}

static void problem(int line, const char *what)
{
    if (!own_problem[0])
        snprintf(own_problem, sizeof own_problem, "~/.config/dcos/actions, line %d: %s", line, what);
}

static void read_line(char *s, int n, int *now, const char *taken)
{
    s = trim(s);
    if (!*s || *s == '#')
        return;
    if (*s == '[') {
        char *end = strrchr(s, ']');
        *now = -1;
        if (!end || end == s + 1 || end[1]) {
            problem(n, "a name in [ ] is expected");
            return;
        }
        *end = 0;
        *now = own_named(s + 1);
        if (*now < 0) {
            own_actions = xrealloc(own_actions, (size_t)(nown + 1) * sizeof *own_actions);
            own_actions[*now = nown++] = (OwnAction){.name = xstrdup(s + 1), .tab = true};
        }
        return;
    }
    char *eq = strchr(s, '=');
    if (!eq || *now < 0) {
        problem(n, *now < 0 ? "a [name] has to come first" : "KEY = VALUE is expected");
        return;
    }
    *eq = 0;
    char *key = trim(s), *val = trim(eq + 1);
    OwnAction *a = &own_actions[*now];
    if (strcmp(key, "command") == 0) {
        free(a->command);
        a->command = *val ? xstrdup(val) : NULL;
    } else if (strcmp(key, "key") == 0) {
        uint32_t c = 0;
        size_t len = strlen(val);
        a->key = 0;
        if (!len || (size_t)utf8_decode(val, len, &c) != len || c <= ' ' || c == 0x7f || (c >= 0xdc80 && c <= 0xdcff))
            problem(n, "the key is one letter or sign");
        else if (c < 0x80 && strchr(taken, (int)c))
            problem(n, "dcos uses that key itself");
        else if (own_of_key(c) >= 0)
            problem(n, "another action has that key");
        else
            a->key = c;
    } else if (strcmp(key, "tab") == 0) {
        int yes = strcasecmp(val, "yes") == 0 ? 1 : strcasecmp(val, "no") == 0 ? 0 : -1;
        a->tab = yes != 0;
        if (yes < 0)
            problem(n, "tab is yes or no");
    } else {
        problem(n, "the keys are key, command and tab");
    }
}

bool own_load(const char *taken)
{
    static struct stat was;
    static bool known;
    struct stat st;
    if (!own_file[0])
        user_file(own_file, sizeof own_file, "XDG_CONFIG_HOME", ".config", "actions");
    if (!own_file[0] || stat(own_file, &st) != 0 || !S_ISREG(st.st_mode))
        st = (struct stat){0};
    if (known && st.st_ino == was.st_ino && st.st_size == was.st_size && st.st_mtim.tv_sec == was.st_mtim.tv_sec
        && st.st_mtim.tv_nsec == was.st_mtim.tv_nsec)
        return false;
    known = true;
    was = st;
    for (int i = 0; i < nown; i++) {
        free(own_actions[i].name);
        free(own_actions[i].command);
    }
    nown = 0;
    own_problem[0] = 0;
    FILE *f = st.st_ino ? fopen(own_file, "re") : NULL;
    char *line = NULL;
    size_t size = 0;
    int now = -1;
    for (int n = 1; f && getline(&line, &size, f) >= 0; n++)
        read_line(line, n, &now, taken);
    free(line);
    if (f)
        fclose(f);
    int k = 0;
    for (int i = 0; i < nown; i++) {
        if (own_actions[i].command) {
            own_actions[k++] = own_actions[i];
            continue;
        }
        if (!own_problem[0])
            snprintf(own_problem, sizeof own_problem, "~/.config/dcos/actions: %.80s has no command", own_actions[i].name);
        free(own_actions[i].name);
    }
    nown = k;
    return true;
}

bool own_document(const char *path)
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
    bool ok = write(fd, text, sizeof text - 1) == (ssize_t)sizeof text - 1;
    return close(fd) == 0 && ok;
}
