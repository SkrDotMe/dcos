#include "settings.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* The same as config.example, which a test sees to. */
static const char *const text[] = {
    "# Settings of dcos: ~/.config/dcos/config",
    "#",
    "# Ctrl+Space and then the comma lists the settings to choose from, and e there opens this",
    "# file. When you save it there, the new values are taken into use at once. Otherwise they",
    "# are read when dcos starts or comes back.",
    "#",
    "# One setting on a line: name = value. What follows # is a comment. The values below",
    "# are the default ones, and a line that is taken out means the default value too.",
    "# \"dcos --config\" prints this text with the default values.",
    "",
    "# ---- Looks --------------------------------------------------------------------",
    "",
    "# Color theme: shared, default, midnight, nord, gruvbox, dracula, solarized, ember,",
    "# paper, snow, green, amber, contrast, colorblind, mono, terminal and more. The key t shows",
    "# them all, and so does \"dcos --theme list\".",
    "# shared, or no line at all, is the theme of all dc programs in ~/.config/dc/config.",
    "# Take away the first # to have another one here.",
    "#theme = nord",
    "",
    "# Where the files are: tab, window or side. As a tab they have all the room of a",
    "# program, with the preview beside them, and Ctrl+Space f shows them. In a window they",
    "# are the same way but over the program. At the side they are always at the left of the",
    "# programs, and the preview is tab 0.",
    "files = tab",
    "",
    "# Width of the files, per cent of the window: 15-80. dcos writes this line itself",
    "# when you move the border with the mouse or, in the files, with Ctrl+Space < and >.",
    "split = 40",
    "",
    "# Draw the side that does not have the keys a little darker: yes or no.",
    "dim = yes",
    "",
    "# Names of the dc programs in the colors of the theme on their tabs: yes or no.",
    "shine = yes",
    "",
    "# What is around the programs when a tab has many of them: frame, line or bar. That is a",
    "# frame around each, thin lines between them, or a bar with the name above each and no",
    "# lines. The one that has the keys is in the accent color. The panel looks the same way.",
    "# Ctrl+Space B changes this.",
    "borders = frame",
    "",
    "# Icons on the tabs, on the last line, before the names of the files and in the lists:",
    "# yes or no. They are characters of a Nerd Font, 3.2 or newer. If the font of your",
    "# terminal is not one, you see empty boxes instead of them. The README tells how to",
    "# install one, under Icons. With icons a wide window shows the time, the battery and",
    "# the disk on the last line too, beside the load.",
    "icons = no",
    "",
    "# Ends of the tab that is chosen, when there are icons: round, slant, arrow or plain.",
    "tabs = round",
    "",
    "# ---- Keys ---------------------------------------------------------------------",
    "",
    "# The key that calls dcos from a program: ctrl-space, ctrl-a and so on, or f1 to f12.",
    "# ctrl-h, ctrl-i, ctrl-j and ctrl-m cannot be used: to a terminal they are Backspace,",
    "# Tab and Enter. Pressed twice, the key goes to the program.",
    "prefix = ctrl-space",
    "",
    "# ---- Files --------------------------------------------------------------------",
    "",
    "# Show hidden files, whose names begin with a dot: yes or no. The key . switches",
    "# until dcos is closed.",
    "hidden = no",
    "",
    "# Ask git which files have changed, and on which branch you are: yes or no.",
    "git = yes",
    "",
    "# With the files at the side: show the preview, tab 0, when you move in them, yes or no.",
    "# With no the program stays there, and the preview comes with the key 0.",
    "follow = yes",
    "",
    "# Go to the same folder in the files when you use cd in a shell: yes or no. The other",
    "# way round, the key g takes the shell to the folder of the files.",
    "follow_shell = yes",
    "",
    "# ---- The panel ----------------------------------------------------------------",
    "",
    "# How the machine is doing, the containers of Docker, what dcamp plays and which programs",
    "# there are: right, low, left, top or none. At a side it needs a window of 90 columns, and",
    "# 102 for programs side by side. low is two lines below the programs, and top above them.",
    "# It stays there until you move it, with Ctrl+Space i and the arrows.",
    "panel = right",
    "",
    "# When a program has the whole window (Ctrl+Space z), show the panel too: yes or no.",
    "zoom_panel = yes",
    "",
    "# What there is on it, in this order. Leave out what you do not need. The battery is",
    "# shown if there is one, docker when there are containers, task when the clock of",
    "# dcboard runs, zen when that of dczen does, folio when you own a coin in dcfolio, war when",
    "# dcwar has fetched something, rss when there is something to read in dcrss, and the song when",
    "# dcamp has one. modules are what programs on the tabs tell of themselves with",
    "# dcos --do panel, at most three of them.",
    "# Low and at the top there are no programs. At the side those of the dc programs that",
    "# follow each other are in the order of the alphabet.",
    "panel_parts = cpu memory disk network battery programs docker task zen folio war rss song modules",
    "",
    "# Those of its parts at the side that are folded to one line: system, docker, task, zen, folio,",
    "# war, rss, song and programs, or none. dcos writes this line itself when you click the name of a part.",
    "panel_folded = none",
    "",
    "# Columns of the panel at the side: 20-60, and at most a third of the window. dcos",
    "# writes this line itself when you move the border with the mouse or Ctrl+Space < and >.",
    "panel_width = 26",
    "",
    "# A visualizer with the song on the panel, if there is room for it and",
    "# dcamp tells how it sounds: yes or no. It is drawn 10 times a second.",
    "visualizer = yes",
    "",
    "# So many of the containers that use the processors the most are told by name at the",
    "# side, if there is room for them: 0-9. Those in trouble are always told.",
    "docker_top = 3",
    "",
    "# So many of the coins that you own in dcfolio are at the side, the most valuable ones",
    "# first: 1-9. dcfolio gets the prices from the network, once a minute.",
    "folio_top = 5",
    "",
    "# So many of the articles that are not read in dcrss are at the side, the newest ones",
    "# first: 1-9.",
    "rss_top = 3",
    "",
    "# Tell when a container ends with an error, starts again and again or gets unhealthy,",
    "# also when the panel is not seen and when you have detached: yes or no.",
    "docker_news = yes",
    "",
    "# ---- The last line ------------------------------------------------------------",
    "",
    "# Load of the processor and the memory, read every two seconds: yes or no. A window of",
    "# 100 columns or more shows the last two minutes too. It is not here when the panel",
    "# tells it.",
    "load = yes",
    "",
    "# The song that dcamp plays, when it is not on the panel: yes or no.",
    "song = yes",
    "",
    "# ---- Programs -----------------------------------------------------------------",
    "",
    "# Videos and pictures of programs, such as mpv --vo=kitty, in a terminal that can show them:",
    "# auto or no. With auto dcos asks the terminal when it starts or comes back. kitty and Ghostty",
    "# on this computer can. Elsewhere and with no, programs show what they can with characters.",
    "graphics = auto",
    "",
    "# When a program that you do not see has written something and then been silent for",
    "# this many seconds, its tab says \"quiet\". 0 is never.",
    "quiet = 10",
    "",
    "# Start dcsaver when no key has been pressed for this many minutes, 1-1440. 0 is never.",
    "saver = 0",
    "",
    "# Messages of \"dcos --do say\", commands that got ready in a tab you do not see, bells and",
    "# trouble are on a card over the programs for this many seconds, 0-3600. Those of trouble",
    "# stay after that until you press a key. 0 tells them on the last line only.",
    "notices = 8",
    "",
    "# Tell beside each command in a shell how it ended and how long it took: yes or no.",
    "marks = yes",
    "",
    "# How many lines are kept of what a program writes, to be read, searched and copied when",
    "# they have scrolled away: 100-50000. It is for the programs that are started after this.",
    "history = 3000",
    "",
    "# ---- Elsewhere ----------------------------------------------------------------",
    "#",
    "# ~/.config/dc/config       settings of all dc programs: theme, background, color,",
    "#                           mouse and ascii",
    "# ~/.config/dcos/apps       your own programs, and which files they open",
    "# ~/.config/dcos/run        files that are run without asking",
    "# ~/.config/dcos/bookmarks  bookmarks",
    "# ~/.config/dcos/layouts/   layouts",
};

enum { MOST = 200, LONG = 1000 };

void settings_print(FILE *f)
{
    for (int i = 0; i < LEN(text); i++)
        fprintf(f, "%s\n", text[i]);
}

/* The name of a setting in a line, also in one that is only an example, "#theme = nord". */
static size_t name_of(const char *s, const char **name)
{
    s += *s == '#';
    size_t n = strcspn(s, "= \t");
    *name = s;
    return *s && *s != ' ' && s[n + strspn(s + n, " \t")] == '=' ? n : 0;
}

/* The text, with the lines of the user in the places of the settings they set. */
static void merge(FILE *f, char **own, int n)
{
    bool told = false, *used = xcalloc((size_t)n + 1, sizeof *used);
    for (int i = 0; i < LEN(text); i++) {
        const char *name, *its, *line = text[i];
        size_t len = name_of(text[i], &name);
        for (int k = 0; k < n && len; k++)
            if (name_of(own[k], &its) == len && memcmp(its, name, len) == 0) {
                used[k] = true;
                line = own[k]; /* the last one counts */
            }
        fprintf(f, "%s\n", line);
    }
    for (int k = 0; k < n; k++)
        if (!used[k]) {
            fprintf(f, "%s%s\n", told ? "" : "\n# These were in the file, but dcos does not know them:\n", own[k]);
            told = true;
        }
    free(used);
}

bool settings_document(const char *path)
{
    char real[PATH_SIZE], part[PATH_SIZE], line[LONG], *own[MOST];
    int n = 0;
    bool leave = false;
    mode_t mode = 0644;
    struct stat st;
    char *to = realpath(path, NULL); /* a link stays one */
    if (!to && errno != ENOENT)
        return false;
    bool fits = fmt(real, sizeof real, "%s", to ? to : path) && fmt(part, sizeof part, "%s.part", real);
    free(to);
    if (!fits) {
        errno = ENAMETOOLONG;
        return false;
    }
    if (stat(real, &st) == 0) {
        FILE *f = S_ISREG(st.st_mode) ? fopen(real, "r") : NULL;
        if (!f) {
            errno = S_ISREG(st.st_mode) ? errno : EINVAL;
            return false;
        }
        mode = st.st_mode & 0777;
        while (!leave && fgets(line, sizeof line, f)) {
            leave = strchr(line, '#') || strlen(line) == sizeof line - 1 || n == MOST;
            char *s = trim(line);
            if (!leave && *s)
                own[n++] = xstrdup(s);
        }
        leave |= ferror(f) != 0;
        fclose(f);
    } else {
        char dir[PATH_SIZE];
        snprintf(dir, sizeof dir, "%.*s", (int)(strrchr(real, '/') - real), real);
        if (!make_dirs(dir))
            return false;
    }
    bool ok = true;
    if (!leave) {
        FILE *f = fopen(part, "w");
        ok = f != NULL;
        if (f) {
            merge(f, own, n);
            ok = fchmod(fileno(f), mode) == 0 && !ferror(f);
            ok = fclose(f) == 0 && ok && rename(part, real) == 0;
            if (!ok) {
                int e = errno;
                unlink(part);
                errno = e;
            }
        }
    }
    int e = errno;
    while (n)
        free(own[--n]);
    errno = e;
    return ok;
}
