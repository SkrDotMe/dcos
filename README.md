# dcos

The dc programs under one roof: programs and files as tabs,
and how the machine is doing at the side, in one Linux terminal. Written in
plain C with nothing but libc.

![dctop, and beside it the panel with the load, the programs, the song, a task, coins, news and the focus timer](screenshots/main.png)

dcos is a good file manager without any of the other programs as well: text then
opens in `$VISUAL`, `$EDITOR` or the editor that is found.

The files, the processes, the news and the prices in the pictures are made up.

## Contents

- **[Features](#features)**
- **[Build](#build)**
- **[Usage](#usage)**
- **[Keys and mouse](#keys-and-mouse)**: [Cheat sheets to print](#cheat-sheets-to-print)
- **[Files](#files)**: [In the files](#in-the-files) · [Folders in their place](#folders-in-their-place) · [The preview](#the-preview) · [Git](#git) · [Only what has changed](#only-what-has-changed) · [Text in the files](#text-in-the-files) · [Many new names at once](#many-new-names-at-once) · [How much there is in a folder](#how-much-there-is-in-a-folder) · [Running a file](#running-a-file) · [The files at the side](#the-files-at-the-side)
- **[Programs and tabs](#programs-and-tabs)**: [Starting a program](#starting-a-program) · [The dc programs](#the-dc-programs) · [Programs that need root](#programs-that-need-root) · [Many programs on a tab](#many-programs-on-a-tab) · [Moving programs and tabs](#moving-programs-and-tabs) · [Tabs as workspaces](#tabs-as-workspaces) · [Names of tabs](#names-of-tabs) · [Names on the tabs](#names-on-the-tabs) · [Groups of tabs](#groups-of-tabs) · [All at a glance](#all-at-a-glance) · [Finding](#finding)
- **[The shell](#the-shell)**: [Commands in a shell](#commands-in-a-shell) · [What happened](#what-happened) · [The files and the shell](#the-files-and-the-shell) · [Names to the shell](#names-to-the-shell) · [Finding and copying what was written](#finding-and-copying-what-was-written)
- **[Panel and messages](#panel-and-messages)**: [The panel](#the-panel) · [The load on the last line](#the-load-on-the-last-line) · [Cards](#cards)
- **[Sessions and layouts](#sessions-and-layouts)**: [Leaving and coming back](#leaving-and-coming-back) · [Many sessions](#many-sessions) · [Layouts](#layouts)
- **[Settings and looks](#settings-and-looks)**: [Settings](#settings) · [Themes](#themes) · [Borders](#borders) · [Icons](#icons) · [Screensaver](#screensaver)
- **[Your own programs and scripts](#your-own-programs-and-scripts)**: [Your own programs](#your-own-programs) · [Your own actions](#your-own-actions) · [Orders from scripts](#orders-from-scripts) · [Modules on the panel](#modules-on-the-panel)
- **[Videos and pictures](#videos-and-pictures)**
- **[Good to know](#good-to-know)**: [Files that dcos keeps](#files-that-dcos-keeps)
- **[Source](#source)**: [Tests](#tests)
- **[License](#license)**

## Features

**Files**

- **The files when you need them:** `Ctrl+Space` `f` opens them in the middle, with a
  preview, and `Esc` closes them. The programs have the room the rest of the time.
- **Enter opens a file in the right program:** JSON in dcjson, Markdown in dcnotes,
  music in dcamp, captures in dcprobe, and any other text in dcedit.
- **A preview in colors** of the file or folder under the cursor, for the same languages
  as in dcedit. It shows what is in zip and tar packages too.
- **Folders open in their place**, as a tree, and the list of files goes along when you
  use `cd` in the shell.
- **Git** marks in the list of files, the branch above it, and the changed lines of a
  file in the preview. One key lists only what has changed, to be looked through and staged.
- **Text in the files:** `F` finds it below this folder, and `Enter` opens the file at that line.
- **Careful with files:** nothing is written over, deleting means the trash, and
  `u` takes back the last 20 changes.

**Programs and tabs**

- **Up to nine tabs of programs.** They go on running while you look at
  something else.
- **Up to four programs on a tab**, one above the other and side by side, such as an editor and two
  shells. Each tab is divided in its own way.
- **Groups of tabs** with a name and a color, which fold out of the way.
- **Everything can be moved:** drag a tab or a program with the mouse, or press `Ctrl+Space` `m`
  and use the arrows. `Esc` puts all back.
- **All programs at a glance:** `Ctrl+Space` `w` shows them side by side, alive, to
  choose, close, move or group them.
- **One search for everything:** `:` finds actions, programs, open tabs and the files
  in this folder and below it.
- **Nothing to learn by heart:** stop after `Ctrl+Space`, and the keys are shown.

**The shell**

- **Commands as blocks:** in a shell each command has `✓` or `✗` and its time beside it.
  Two keys go from one command to another, and one copies what it wrote.
- **It tells what happened:** a tab shows how long its command has run and whether it
  went well, and coming back shows what was going on while you were away.
- **Names to the shell:** `i` writes the chosen files to the command that you are typing.
- **What was written is not lost:** find it, mark it with the keys or the mouse, and copy it.

**The panel**

- **A panel that tells how it is going:** processor, memory, disk, network and battery, the
  containers of Docker, the task of dcboard, the clock of dczen, the coins that you own in dcfolio, the war in Ukraine from dcwar, the news in dcrss, the song in dcamp with its buttons, and what each program does. It is
  at either side, or on two lines below or above the programs, and you choose what is on it.

**Sessions**

- **Leave and come back:** `Ctrl+Space` `d` leaves everything running, and `dcos` comes
  back to it, also after a lost SSH connection.
- **Layouts:** `dcos @work` opens a folder with its programs.

**Your own**

- **Your own programs on the panel:** a script tells what it is doing with one command, and has its
  own [part of the panel](#modules-on-the-panel) with a time line and buttons.
- **Your own actions:** a name, a key and a command of the shell, for the marked files.
- **Scripts can use it:** `dcos --do` shows a message, opens a file at a line, runs a command in a new tab,
  waits for it and reads what it wrote.

**The rest**

- **The themes of [dcinstall](../dcinstall)**, shared with the other dc programs. Programs
  that use the 16 basic colors get those of the theme too.
- **A check at the start** tells which dc programs are installed. It is shown the
  first time and when something has changed.
- **Light:** it uses about 2 MB, and while nothing happens it only looks at the load
  every two seconds, at the song every four and at the clocks of dcboard and dczen every second, asks dcfolio once a minute if you own coins, and dcwar and dcrss twice a minute if you use them, and draws the visualizer 10 times a second
  while a song plays. With `panel = none`, `load = no` and
  `song = no`, or detached, it does nothing at all.

## Build

You need a C compiler and make.

```sh
make
sudo make install          # optional, installs to /usr/local
```

`make static` builds `dcos-static`, one file that runs on any Linux of the same
architecture. The other dc programs are looked for in `$PATH`.

## Usage

```sh
dcos              # this folder
dcos ~/projects   # another one
dcos @work        # a layout: a folder and its programs; @ alone lists them
dcos -s work      # another session beside the usual one
dcos --sessions   # which sessions are running
dcos --temp       # a temporary one that ends with its terminal
dcos --status     # how much processor and memory the session uses
dcos --list       # which programs there are
dcos --do say Hi  # tells the session to do something
```

dcos starts with a shell in that folder.

## Keys and mouse

Every key goes to the program, except `Ctrl+Space`. If you wait for half a second after
it, a panel shows what can follow, in groups, and a click on it does the same. What would do nothing
just now is dim, such as the next tab when there is only one.

![A panel with the keys in five groups at the bottom of the window; those that would do nothing now are dim](screenshots/keys.png)

The keys are:

| Key | Action |
|---|---|
| `f`, `Tab`, `0` | the files |
| `i` | the panel: the arrows move it to a side of the window or hide it, and `Enter` accepts |
| `w` | all programs at a glance |
| `z` | the program in the whole window, with the panel where it is, and back |
| `:` | find an action, a program or a file |
| `a`, `$` | [the list of programs](#starting-a-program), a shell on a new tab |
| `Enter` | a new shell: [on this tab](#many-programs-on-a-tab), or on a new one if this has no room |
| `A` | [another program in the place of this one](#starting-a-program) |
| `1`-`9`, `n`, `p` | choose a tab, the next, the previous |
| `s`, `v` | [divide the tab](#many-programs-on-a-tab): a shell below, or at the right side |
| `o`, arrows | to the other programs of the tab |
| `b` | the program to a tab of its own, or to the tab before |
| `m` | [move programs and tabs](#moving-programs-and-tabs) |
| `M` | turn the tab: what is side by side comes one above the other, and back |
| `g`, `G` | [the group of the tab](#groups-of-tabs), and fold it |
| `<` `>` | the width: of the programs side by side, or else of the panel or the list of files |
| `+` `-` | the height of the programs one above the other |
| `PgUp` `PgDn` | read what has scrolled away in a shell; also `Shift+PgUp` |
| `/` | find in what the program has written |
| `c` | choose text to copy with the keys |
| `P` | paste what was copied last in dcos |
| `r` | give a [name to the tab](#names-of-tabs), shown instead of its programs |
| `[` `]` | an earlier command of the shell, a later one |
| `y` | copy what the chosen command wrote, or else the last one |
| `x`, `q` | close the program, quit |
| `d` | detach: leave everything running |
| `L` | [the layouts](#layouts): open, save or remove one |
| `S` | [another session](#many-sessions) |
| `U` | take a new version of dcos into use, and [the programs go on](#a-new-version-of-dcos) |
| `,` | the settings |
| `Ctrl+Space` | send `Ctrl+Space` to the program |

The mouse works too: click a file, double-click to open it, click a tab, drag the
borders. The `×` on the tab closes the program, and so does the middle button on any tab;
`yes` and `no` can be clicked. A click ends dcsaver. The mouse goes to a program that uses it. In others, such as a shell, dragging
chooses text and copies it when the button is let go. To select text with the terminal instead,
hold `Shift`.

To paste into a shell, use the keys of the terminal, such as `Ctrl+V` in Windows Terminal
and `Shift+Insert` in PuTTY and most others. Bitvise SSH Client has both, to be chosen in
Properties of its terminal window. When the terminal does not paste with `Ctrl+V`, the key
comes to the shell, and dcos tells what to try.

The right button pastes with two clicks: only the terminal can read the clipboard of your
computer, so after the first click it has the mouse for five seconds. With `Shift` held
one click is enough in most terminals.

### Cheat sheets to print

- [cheatsheet.pdf](docs/cheatsheet.pdf): the keys on A5, half of A4.
  [cheatsheet-a4.pdf](docs/cheatsheet-a4.pdf) has two of them on a sheet of A4 with a line to cut along.
- [cheatsheet-full.pdf](docs/cheatsheet-full.pdf): everything on both sides of A4, with examples, the
  orders for scripts and the settings.

Print them in their actual size (100%). `make cheatsheets` makes them again with Chromium.

## Files

### In the files

`Ctrl+Space` `f`, or a click on the tab `0 files` or on the folder at the top, shows the
files. Opening a file goes to its program, and `Esc`, `q`, `Tab` and a click on a tab go back
to the programs. If no program is open, the files stay. With `files = window` they are in a
window over the program, and a click beside it closes it.

Beside the list is what has changed in a file since the last commit:

![The list of files and the changed lines of a C file](screenshots/files.png)

| Key | Action |
|---|---|
| `Enter` | go into the folder, open the file in its program, or run it if it is one |
| `Backspace` | the folder above; `~` goes home |
| `→` | open the folder in its place, and then go to the first file in it |
| `←` | close the folder, or go to the one the file is in |
| `Space`, `*`, `Esc` | mark, turn the marks around, clear them |
| `c` `x` `v` | copy, cut, paste into this folder |
| `d` | move to the trash |
| `u` | undo |
| `n`, `N` | new folder, new file |
| `R` | rename; many marked ones in the editor |
| `z` | count how much there is in the folders of the list |
| `e`, `o` | edit as text, open with another program |
| `/` `.` `s` | filter, hidden files, order |
| `F` | find text in the files of this folder and those below it |
| `M` | only what git says has changed, and back |
| `+` `-` | stage: to the next commit, or not |
| `i`, `y` | the name to the command line of a shell, copy the path |
| `Alt+←` `Alt+→` | back to the folder before this one, forward; also `[` `]` |
| `b` | bookmark this folder, or take the bookmark away |
| `:`, `Ctrl+P` | find an action, a folder, a layout, a program or a file |
| `$` | a shell in this folder |
| `g` | take the shell to this folder |
| `a`, `t`, `,` | programs, theme, settings |
| `?` | help |
| `J` `K` | scroll the preview; also `Shift` with `↑` `↓` `PgUp` `PgDn` `Home` `End` |
| `m` | in the preview: what has changed, or the whole file |
| `w` | all programs at a glance |
| `Tab`, `q`, `Esc` | back to the program; `Esc` first clears the filter and the marks |

What is done to files is done to the marked ones, or else to the one under the
cursor.

### Folders in their place

`→` or a click on `▸` opens a folder below its name, and `←` or a click on `▾` closes it.
"This folder" is then the one the cursor is in: `n` makes a new folder there, `v` pastes
there and `g` takes the shell there. On an opened folder it is that folder itself. The filter
finds files in the opened folders too. Folders stay open when you go elsewhere and
come back.

### The preview

It shows the file or folder under the cursor, if the window has 80 columns.

The wheel of the mouse scrolls it, and so do `J` and `K`; the right end of the line tells how
far it is. At most the first 4 MB of a file are read.

Of a file that git marks with `M`, the lines changed since the last commit are shown, with
three lines around them. `m` changes to the whole file and back.

Of a zip or tar package the files in it are listed, and nothing is unpacked. Many other
files are zips inside, such as jar, docx and epub. tar packages are read with `tar`, which
needs `gzip`, `xz` or `zstd` for the packed ones.

### Git

`M` changed, `A` added, `?` unknown to git, `U` in conflict; green when all of it goes to
the next commit. A folder has the mark of what is in it. After the branch, `+1 -2` means
one commit to push and two to pull. dcos only asks, with `git status`, and changes
nothing. Changes made elsewhere are noticed when a file here changes, a command ends in
a shell, or you press `r`.

### Only what has changed

`M` lists the files that git says have changed, from this folder and all those below it, with the
folders in their names. The preview shows the changed lines, so going down the list goes through
everything before a commit. `+` puts the changes of a file to the next commit (`git add`) and `-`
takes them out of it (`git reset`); the mark of a file is green when all of it is there. The
file itself is never changed. A removed file is there too, and a folder that is all new is one
line, which `→` opens. The list follows what happens. `M`, `Esc` or `Backspace` shows the
folder again, with the cursor where that file is.

### Text in the files

`F` asks for a text and lists every line that has it, in this folder and those below it. The
preview is at that line, and `Enter` opens the file there in dcedit, nano, vim, less and other
editors that take `+LINE`. Capital letters matter only if you write one. The text is taken as
it is: `a.b` does not find `axb`.

In a git repository the files that git ignores are left out (`git grep`), elsewhere the hidden
ones if they are not shown (`grep`). Files that are not text are left out always. The first 5000
lines are listed. `Esc` or `Backspace` shows the folder again.

### Many new names at once

Mark files and press `R`: their names open in the editor, one on each line. Change them, save and
quit, and the files have their new names. The lines have to stay in their order. Files may take
each other's names. If something is wrong, such as a name that is taken or a line that is
missing, nothing is renamed. `u` brings the old names back. Closing the tab renames nothing.

### How much there is in a folder

`z` counts the files in the folders of the list, with everything below them, and shows the
sums in the place of the size. With the order by size (`s`) the largest folder is then the first
one. It is done in the background. Links are not followed, other disks are left out, and so is what
you may not read. The numbers are from the time they were counted: `z` counts again and
`r` forgets them.

The list tells how old a file is, such as `2 h` or `14 Dec`, when the names leave room for it, and
the whole time when it has 48 columns.

### Running a file

`Enter` on a program or script with the right to be run (`x`) asks first. `y` runs it, in a
new tab and in the folder where it is. `a` runs it and does not ask about that file again,
`e` opens a script in the editor and `n` does nothing. When it ends, its tab stays until you
press `Enter` there.

`a` remembers the whole path, not what is in the file: it is run without asking also after it
has changed. `:` "Run this file without asking, or ask again" takes that back. A layout
starts only such files again.

On Windows disks every file has that right, so dcos also looks at how the file begins: it
asks about programs, scripts with `#!` on the first line, and `.sh` files.

### The files at the side

With `files = side`, or `:` "Files as a tab, in a window, or always at the left side", the files are
always at the left of the programs, and dcos starts with them. `Ctrl+Space` `Tab` goes from
one to the other, and `q` in the files quits. The panel is at a side only if the programs still
have 60 columns.

The preview is then tab `0 view`, which cannot be closed. Moving in the files brings it in
the place of the program, which goes on running; `Tab`, its number or a click on its tab
brings the program back. On a divided tab it takes the place of the first half, and the lower or the right one stays. With `follow = no` the
preview comes only with `0`, `Ctrl+Space` `0` or a click on its tab. In a window narrower
than 80 columns one side is shown at a time.

## Programs and tabs

### Starting a program

`Ctrl+Space` `a`, or `a` in the files, opens the list of programs. The letter after `dc`
starts one at once: `a` is dcamp, `t` is dctop and `e` is dcedit. It is underlined in each name.
The arrows and `Enter` start one, too. A program that runs already is shown instead. The same
letters work in *Open with* (`o` in the files).

`Tab` changes to *custom*, [your own ones](#your-own-programs) such as `top`, and back. There `n` adds one,
`Del` removes one, and the arrows and `Enter` start one. `/` searches both lists, by the name and by
what the program does.

That gives the program a tab of its own. A capital letter, `Space` in place of `Enter` or the middle button
starts it on the tab where you are, beside or below the others: `Ctrl+Space` `a` `T` brings dctop
there. It is always a new one, so the same program can be on many tabs. In the
search `:` it is `Tab` that does this for a program.

`Ctrl+Space` `A` opens the same list to replace the program that has the keys: the new one comes to
its place, and the others on the tab stay as they are. A shell that waits for a command is closed at
once, and for anything else dcos asks first. The shell is not in the list; `Ctrl+Space` `s` or `v` starts one.

### The dc programs

The dc programs are told apart from others by their names: they have the accent colors of
the theme, also in a shell (`shell: dctop`). A gleam goes over them when you choose a tab,
and then every 10 seconds; it rests when you have not touched anything for a minute.
`shine = no` leaves the names plain.

### Programs that need root

Only root may listen to the network, so dcos asks before it starts dcprobe: `y` opens its tab
with `sudo`, which asks for the password there, and dcprobe starts at once. dcos does not
keep the password. Without `sudo` it is `doas` or `su`. Nothing is asked when dcos itself
runs as root, when dcprobe has got the right to listen with `setcap`, or when it opens a
capture. dcprobe gives up the rights of root when it has started. In a layout the tab asks
for the password without the question.

To start it in another way, give it a command in `~/.config/dcos/apps`.

### Many programs on a tab

Each tab has one to four programs. `Ctrl+Space` `s` divides the program you are in and starts a
shell below it, and `Ctrl+Space` `v` starts one at its right side. The shell opens in the folder of
the one that was divided. `Ctrl+Space` `Enter` finds the place itself, and starts the shell on a new
tab when there are four already. A tab has at most two columns and two rows, so these can be made:

```
┌───┬───┐  ┌───────┐  ┌───┬───┐  ┌───┬───┐  ┌───────┐  ┌───┬───┐  ┌───┬───┐
│   │   │  │       │  │   │   │  │   │   │  │       │  │   │   │  │   │   │
│   │   │  ├───────┤  │   ├───┤  ├───┤   │  ├───┬───┤  ├───┴───┤  ├───┼───┤
│   │   │  │       │  │   │   │  │   │   │  │   │   │  │       │  │   │   │
└───┴───┘  └───────┘  └───┴───┘  └───┴───┘  └───┴───┘  └───────┘  └───┴───┘
```

The arrows after `Ctrl+Space` go to the program in that direction and `o` to the next one, and so
does a click. From a wide one above or below two others the arrow goes to the left one, and from a high one
beside two others to the upper one. The one that has the keys has a border in the accent color, and the cross that closes it. `z` gives it the
whole window for a while: `ZOOM` on the last line tells so, and how many programs of the tab are
hidden. The same key or a click on `ZOOM` brings them back. Drag the lines, or move them with `Ctrl+Space` `+` `-` (height) and `<` `>`
(width). When a program is closed, the one next to it gets its room.

`Ctrl+Space` `M` turns the tab: what is side by side comes one above the other, and the other way
round. The programs go on running, and the same key turns them back.

`Ctrl+Space` `b` takes the program to a tab of its own. If it has one already, it goes to the tab that
you used before, so the same key brings it back. That is also how two programs that run on their own
tabs come together.

Four programs on one tab, which is the most:

![dcedit and dctop above two shells, with lines and names between them](screenshots/four.png)

### Moving programs and tabs

`Ctrl+Space` `m` takes hold of the program that has the keys. It has a yellow border, and the last
line tells the keys:

| Key | Action |
|---|---|
| arrows | swap it with the program in that direction |
| `1`-`9` | take it to that tab |
| `n` | give it a tab of its own |
| `<` `>` | move the whole tab on the first line, also into a group and out of it |
| `{` `}` | move the whole group |
| `M`, `o` | turn the tab, take hold of the next program there |
| `Enter`, `Esc` | ready, or everything back as it was |

With the arrows the places and their sizes stay as they are, and only the programs change places. A wide
program above two others goes with `↓` to the place of the left one, and that one comes to the wide
place. If `→` then takes it on to the right one, the left one goes back to its own place: when you press
`Enter`, only two programs have changed places, however long the way was. In the same way one below two others goes with `↑` to the left
one, and one beside two others to the upper one.

With the mouse, drag a tab along the first line. Drag a program by its name: onto another program they
change places, onto a tab it goes there, and beside the tabs it gets one of its own. Before you let go,
the place is yellow and the last line tells what will happen. The rest of the line that has the
name moves the line, as before.

The shell has changed places with dcedit. The tabs are in the [groups](#groups-of-tabs) lantern and server:

![A shell with a yellow border beside dcedit, and the keys for moving on the last line](screenshots/move.png)

### Tabs as workspaces

A tab with its [one to four programs](#many-programs-on-a-tab) is a workspace. Such as:

```
 0 files  1 shell  2 dcwar·dctop  3 shell·dcrss·shell·dctop
```

Tab 2 is `Ctrl+Space` `a` `w` and `Ctrl+Space` `a` `T`. `Ctrl+Space` `2` goes there, and
`Ctrl+Space` `w` shows [all of them at a glance](#all-at-a-glance). `Ctrl+Space` `r` gives one a name, and
[a layout](#layouts) keeps them for the next time.

### Names of tabs

`Ctrl+Space` `r` gives a tab a name of its own, such as `server`, and an empty name takes it away. On the
first line a tab with many programs then has only that name: `2 server`. The panel at a side has the
name on a line above the programs of the tab, if there is room, and a click on it goes to the tab. The
name is kept in a layout, and `dcos --do` finds the tab by it.

### Names on the tabs

The tab has the names of its programs: `1 dcedit·shell·dctop`. When there is no room for that, only the
chosen tab has them all, and the others tell of one program and how many more there are: `1 dcedit +2`. So does one
where something has happened. `r` gives the tab a name of its own, which is then shown instead of them. The cross of the tab closes all of its programs, and the
one beside the name of a program closes only that. In a window that is too small, only the one that
has the keys is shown.

### Groups of tabs

A group is for many tabs that belong together. To name only the tab that you see, use
[`Ctrl+Space` `r`](#names-of-tabs).

`Ctrl+Space` `g` asks for the name of a group, such as `lantern` or `server`. A new name makes a group, and an
empty one takes the tab out of its own. The tabs of a group are side by side after its name, and
their numbers have its color, also on the panel and at a glance:

```
 0 files ▌lantern 1 dcedit  2 shell·dctop ▌server 3 ssh  4 dcrss ▌other 3
```

A click on the name, or `Ctrl+Space` `G`, folds the group: only its name and the number of its
tabs are left, and the chosen tab if it is there. `n` and `p` go past folded tabs, and the numbers still open
them. When something happens in one, the name turns yellow and has a `!`.

A program that you start comes to the group you are in. `:` gives a group another name or color.
There can be eight groups. They are kept in [layouts](#layouts).

### All at a glance

`w` in the files, or `Ctrl+Space` `w`, shows a part of every program, and it goes on
living there. Choose one with the arrows and `Enter`, by its number, or with a click. `x`
or the `×` closes it, and `Esc` goes back. After the name is the file that is open, or the
command that runs in a shell. A tab with many programs has the names of all of them, and one in a
group has its color and name.

This is also the place to put things in order: `<` and `>` move the chosen tab, `g` puts it into a
group, `r` names it, and `m` moves its programs with [the same keys](#moving-programs-and-tabs) as elsewhere. With the
mouse, drag a tab to the place of another one; it comes to the same group too.

Three tabs with one, two and three programs. The last one has a name:

![Three tabs at a glance: a shell, dcedit beside dctop, and dcjson with two shells](screenshots/workspaces.png)

### Finding

`:` opens a list of everything that can be done, and typing makes it shorter. Every
word has to match, in any order: `plan docs` finds `docs/plan.md`. Some of the letters
are enough too, so `lntrn` finds `lantern.c`, but better matches go first.

![Actions, programs and files that match the letters la](screenshots/find.png)

Before you type, the five actions and programs that you chose last are at the top, so `:` `Enter`
does the last one again. Those that you use often are also higher when you type. What ends or removes
something, such as closing a program or moving a file to the trash, is not remembered. When a program
has the keys, the actions for programs are before those for files.

Bookmarks, layouts and the folders used last are in the same list. A folder counts as
used when a program was started or files were changed there, or you stayed for 10 seconds.
`Del` removes a bookmark.

`Enter` does the action, starts the program or opens the file. `Tab` shows the file in
its folder instead. Hidden files are found when they are shown in the list. Links are
not followed, other disks are left out, and in a very large folder the 50,000 nearest
files are found.

## The shell

### Commands in a shell

At the right end of the line of each command is how it ended: `✓`, or `✗` and the exit code,
and the time if it took at least 0.1 seconds. There is no sign if the line has no room for it.

Here the first command is chosen, and `y` copies what it wrote:

![Three commands with their results at the right end, one of them highlighted](screenshots/shell.png)

`Ctrl+Space` `[` chooses the last command and scrolls to it, and then `[` and `]` go to earlier
and later ones. `y` copies what the command wrote, also what has scrolled away, and `Esc` goes
back. With the mouse, a click on the sign chooses the command and another click copies. The
terminal has to allow programs to use the clipboard (OSC 52), and 73 kB is the most it takes.

bash 4.4 and later tells about its commands by itself, unless your `.bashrc` sets `PS0` or
`PROMPT_COMMAND`. For zsh, see [What happened](#what-happened). `marks = no` leaves the
signs out, but the keys work.

### What happened

The tab of a shell tells about a command that takes at least a second:

| Tab | Meaning |
|---|---|
| `⠹ 12 s` | it has run for 12 seconds |
| `✓ 12 s` | it went well, in 12 seconds |
| `✗ 12 s` | it failed. If you did not see it, the last line tells the exit code |

A program that is used with keys, such as `top`, `less` or `ssh`, is named instead:
`shell: top`.

The mark goes away with the next key in that shell. A command that you stop with `Ctrl+C`
gets none.

bash tells how a command ended without any settings, unless your `.bashrc` sets
`PROMPT_COMMAND` anew. Other shells have to be asked, with the sequence that many
terminals know (OSC 133). For zsh, in `~/.zshrc`:

```sh
precmd() { printf '\033]133;D;%s\033\\' $? }
preexec() { printf '\033]133;C\033\\' }
```

A shell that does not tell gets `ready` instead of `✓` and `✗`. When a program is not on
the screen, its tab tells in yellow:

| Tab | Meaning |
|---|---|
| `ready 12 s` | a command has ended, but not how |
| `bell` | it rang the bell |
| `quiet` | it wrote for a while, and then nothing for 10 seconds |
| `ended` | the program has ended, and what it wrote can be read |

What happens while dcos is detached is listed with the times when you come back.

### The files and the shell

When you use `cd` in a shell, the files go to the same folder. They stay where they are if
some are marked, or if the shell is not the program in use. `follow_shell = no` turns this
off, and so does `:` "Files follow cd in the shell, or not".

The other way round, `g` takes a shell that waits for a command to the folder of the
cursor, or starts one if there is none. What was typed there and not entered is wiped.

### Names to the shell

Begin a command in a shell, such as `tar czf old.tgz `, go to the files, mark some and press `i`:
their names are written to the command, in quotes if they need them, and the keys go to the
shell. Nothing is run before you press `Enter`. The names are from the folder of the shell on, or
whole paths if the files are elsewhere. It needs a shell that waits for a command.

`y` copies the whole paths to the clipboard, one on each line.

### Finding and copying what was written

`Ctrl+Space` `/` finds text in what the program in use has written, also what has scrolled away. The last
place is shown first, and all the places on the screen have a color. Small letters find capital ones
too, and a capital letter finds only itself. A long line that goes on in the next row is one line.

`Ctrl+Space` `c` starts without a search. In both, the program goes on running, but the keys are:

| Key | Action |
|---|---|
| `n` `N` | the place before this one, the one after it |
| `/` | find something else |
| arrows, `h` `j` `k` `l` | move; `PgUp` and `PgDn` a screen |
| `w` `b` | the next word, the one before |
| `Home` `End`, `g` `G` | the ends of the line, the first line of all, the last one |
| `Space` or `v`, `V`, `r` | begin to mark: letters, whole lines, a block |
| `y`, `Enter` | copy what is marked, or else the line, and go back |
| `Esc`, `q` | go back |

What is copied goes to the clipboard of your computer, if the terminal allows it (OSC 52), and
`Ctrl+Space` `P` pastes it to a program in dcos in any case. A shell does not run it before `Enter`.

3000 lines are kept of each program. `history = 10000` in the settings keeps more, for the
programs that are started after that.

## Panel and messages

### The panel

`Ctrl+Space` `i` moves it. An arrow shows where it goes: to the right or the left side, below
the programs, or above them. The arrow of the side where it is already hides it, and the same
arrow once more brings it back. `Enter` accepts, and `Esc` puts the panel back where it was.

dcos remembers the place, and the panel stays there on every tab, until you move it. It is there
also when a program has the whole window (`z`), unless `zoom_panel = no`. If the window has no room
for it, it is not seen until there is room again: at a side it needs a window of 90 columns, or
102 when programs are side by side. The files at the side need their own columns besides that.

With `panel = low`, in the theme nord:

![dcedit, and below it the load and the song](screenshots/low.png)

#### What is on it

| Part | What it tells |
|---|---|
| `CPU` | the use of all processors together, with a graph of the last readings, one every 2 seconds |
| `MEM` | the memory in use, without the caches that the system gives up when needed |
| `DISK` | how full the disk of the folder is |
| `NET` | bytes in a second from the network and to it |
| `BAT` | the battery, if there is one; `+` when it is charged |
| `PROGRAMS` | every program with its file, folder or command, how it is going, and its use of the processor; above those of a divided tab its [name](#names-of-tabs), if you have given one |
| `DCDOCKER` | how many of the containers run, and those in trouble by name |
| `DCBOARD` | the task that the clock of dcboard runs for, and how long it has run |
| `DCZEN` | what is left of the work or the break in dczen, and when it ends |
| `DCFOLIO` | the coins that you own, with the price and the change in 24 hours, and at the top the change of them all |
| `DCWAR` | the regions of Ukraine under air alert, the Russian losses of personnel on the latest day and the average of 30 days, and the occupied area. At the top is the day of the losses |
| `DCRSS` | how many articles are not read, and the newest ones of them |
| `DCAMP` | the song in dcamp, also in one that runs elsewhere; `paused` when it does not play |
| other names | what programs on the tabs tell of themselves: see [modules](#modules-on-the-panel) |

The per cent of a program is that of one processor, as in dctop and top, so 200% is two of
them. It has in it all that the program has started, such as the commands of a shell. `CPU`
above is the share of all processors.

The numbers turn yellow at 80% and red at 95%, those of the disk at 90% and 95%.

A click on the name of a part folds it to one line, which still tells the most important
number, and another click opens it. dcos remembers it (`panel_folded`), and `:` *Panel: fold or
open* does the same without a mouse. This is for the panel at the side.

#### Containers of Docker

A container is in trouble when it has ended with an error in the last two days (`✗`), when it
starts again and again (`↻`) and when its health check fails (`!`). The three worst ones are
told by name. One that somebody has stopped is not in trouble, not even if it had to be killed
(code 130, 137 or 143); so one that ran out of memory, which is 137 too, is not told. On the
low panel the worst one takes the place of the last meter if there is no room for both.

At the side the three busiest containers come after them, if there is room, with the per cent
of one processor that they use; `docker_top` tells how many, and 0 leaves them out. The numbers
come from the kernel (cgroup v2) and are no work for the daemon. They are not there when the
daemon runs in another machine, as that of Docker Desktop does, or without root rights.

A click below `DCDOCKER` opens dcdocker or goes to it. A click on a container opens a dcdocker
that shows it, which needs dcdocker 0.4; an older one is opened as it is.

When a container gets into trouble, dcos tells about it on a [card](#cards), or after you come
back if you have detached. It does so without the panel too, and with `docker_news = no` not
at all.

dcos asks the daemon itself every 5 seconds while the panel is seen, and otherwise every 10
seconds if it tells the news, so dcdocker need not run.
The socket is the same that dcdocker takes: `$DOCKER_HOST`, or else the usual places. Without
Docker, without the right to use it (the group `docker`) and without containers the part is
not there. dcos does not start a daemon that has been stopped, and leaves out Podman.

#### The clocks of dcboard and dczen

The task comes from the file that dcboard keeps of its clock, so dcboard need not run. Without
a clock the part is not there. A click opens dcboard, or goes to it. The time turns yellow and
gets `?` when the machine has slept or been off with the clock running: dcboard asks then
what to do with that time. On the low panel the task takes the place of the last meter if there
is no room for both.

What is left in dczen comes in the same way from the file that it keeps of its clock, so dczen need not
be open. The minutes are rounded up, and the last one is told in seconds. When a period has ended and the
next one has not begun, the part says `over` for ten minutes. Without a clock it is not there. A click opens
dczen, or goes to it. On the low panel it takes the place of a meter in the same way as the task.

#### Coins, the war and the news

The coins are those that have `hold=` in the settings of dcfolio, or that were added in it with
an amount, the most valuable ones first; `folio_top` tells how many. Its other assets are not
there, and neither is how much you own. The pair, as in `$NIGHT/USDT`, is told when the panel is
wide enough for it. dcos asks `dcfolio --json` once a minute while the panel is seen, and dcfolio
gets the prices from the network; if you own nothing in it, it is not run. Prices that are over
ten minutes old are dim. Leave `folio` out of `panel_parts` if you do not want this. A click opens
dcfolio, or goes to it.

`DCWAR` and `DCRSS` tell what those programs have fetched already: dcos asks them twice a minute
while the panel is seen (`dcwar --offline --json summary` and `dcrss --list`), and the network is
not used. New data comes when they are open, or from cron with `dcwar --update` and
`dcrss --update`. The air alerts are there only if dcwar has fetched them in the last ten minutes,
and otherwise it says `no new data`. The day of the losses turns yellow when it is over three days
old. `rss_top` tells how many articles there are. When all is read, `DCRSS` is not there, and
neither is `DCWAR` if you have not used dcwar. A click opens the program, or goes to it. Leave
`war` or `rss` out of `panel_parts` if you do not want them.

#### The song and the volume

While a song plays, a title or an artist that is too long for the panel moves slowly to its
end and back. The last line of the song is a visualizer, from the low sounds to the high
ones; on the low panel it is after the buttons. It needs a dcamp that tells its levels; with
an older one, in a small window and with `visualizer = no` it is left out. A radio station has no end, so it has no time line.

With the mouse: `◂◂` `▪▪` `▸▸` go to the previous song, pause and go to the next one, a click
on the line moves in the song, and the wheel over it, or over the volume in the bottom right corner, changes the volume. The name of the
song goes to dcamp. A click on the load opens dcmon, one on a program goes to it, and the
middle button closes it. The border can be dragged. Without a mouse, `:` finds the actions
that begin with *Song*.

The volume is that of the output in use, the same that the keys of the keyboard change, so
it follows when headphones are plugged in. It comes from PipeWire (`wpctl`) or PulseAudio
(`pactl`). Without them it is the volume of dcamp itself, which is a separate one and is
otherwise changed in dcamp.

#### The order of the parts, and the room

`panel_parts` tells what there is and in which order. At a side the parts of the dc programs that
follow each other are always in the order of the alphabet, from `DCAMP` to `DCZEN`; below and above
the programs the first ones are those that are seen when there is no room for all. What comes from the
dc programs and is after `programs` is at the bottom of the panel, and so are the programs when
they are the last ones. The usual order until 0.36, with the programs last, is taken as the one
of today, as it is in the settings that were made then. When the window is low, the parts
get closer to each other and have no lines between them. At a side the panel needs a
window of 90 columns, and below or above the programs 60 columns and 16 lines. Without it the load
and the song are [on the last line](#the-load-on-the-last-line).

If your settings have a
`panel_parts`, a part that comes with a new version is added to it once, and a card tells it. Take
it out if you do not want it, and it stays out. This began with `zen`: add `task`, `folio`, `war`
and `rss` yourself if your line is older than they are.

With the panel, the date and the time are at the right end of the first line. When there are
many tabs, the date is the first to give room.

### The load on the last line

When there is no panel, `CPU` and `MEM` are on the last line of a window of 80 columns. One of
100 columns or more has a graph of the last two minutes beside each; it gives its room to
messages and questions. Hide them with `:` and *Show or hide the load*. If dcamp is
playing, the song is there too.

### Cards

What you should not miss comes on a card at the upper right corner of the programs, blinks twice
and is on the last line too:

- a message of `dcos --do say` or `warn`, and how an action in the background ended
- a command that took a while and got ready or failed in a tab you do not see
- a bell in a tab you do not see, such as from a program that waits for your answer
- a program that ended with an error there, and a container in trouble

A click on it goes to the tab it tells of, and one on the cross only takes it away. It goes by
itself in 8 seconds, but a red one stays after that until you press a key. The keys go to the
program all the time. The same message again is counted on its card: `×3`. `notices = 20` in the settings keeps them longer, and with `notices = 0`
there is only the last line.

Here a command has failed in the other tab, and a script has told that it is ready:

![Two cards at the upper right corner: a message, and a command that failed](screenshots/cards.png)

## Sessions and layouts

### Leaving and coming back

`Ctrl+Space` `d` detaches: the terminal is free again, and the programs, copying and
undo go on in the background. The next `dcos` shows them again, in a terminal of any
size and colors. `dcos folder` also goes to that folder.

The same happens when the window is closed or the connection is lost. If no program
was running then, dcos just ends.

A session is shown in one terminal at a time: opening it in another one moves it there. Usually
one is enough, but there can be [many with names](#many-sessions). `dcos --temp` starts a temporary dcos beside it instead, which
cannot be detached and ends with its terminal. A dcos inside dcos cannot be either.

Programs that run already do not hear of a new SSH agent or display; the ones that are
started after coming back do.

#### How much a session uses

`dcos --status` tells what the session uses, also when it is detached:

```
$ dcos --status
dcos 0.64.0, detached

TAB  PROGRAM     CPU   MEMORY
1    shell      0.0%    5.1 M
2    dcamp      1.3%     12 M
3.1  dcedit     0.0%    2.3 M
3.2  make     187.4%    240 M
     dcos       0.3%    3.4 M
     total    189.0%    263 M
```

It measures for three seconds, and a terminal shows how far it is. The numbers have also what a program has started, and as in the panel,
100% is one processor. Memory that many programs share is divided between them.

`dcos --status --json` prints the same for scripts. A program that has ended has `null` in the place
of its numbers, and `tab` is what [`--do`](#orders-from-scripts) understands:

```json
{
  "version": "0.64.0",
  "session": "default",
  "detached": true,
  "seconds": 3.0,
  "programs": [
    {"tab": "1", "name": "shell", "running": true, "pid": 4711, "cpu_percent": 0.0, "memory_bytes": 5347737},
    {"tab": "2", "name": "dcamp", "running": true, "pid": 4718, "cpu_percent": 1.3, "memory_bytes": 12582912}
  ],
  "dcos": {"pid": 4702, "cpu_percent": 0.3, "memory_bytes": 3565158},
  "total": {"cpu_percent": 1.6, "memory_bytes": 21495807}
}
```

```sh
dcos --status --json | jq .total.memory_bytes
```

#### A new version of dcos

A session goes on with the version of dcos it was started with, also when you update dcos
and come back. A card then tells it, and `dcos 0.45.0 (0.46.0 is installed)` stays on the last
line. `Ctrl+Space` `U`, a click on that line, or `dcos --do update` from a script takes the
new version into use, and **the programs go on**: the music plays, a command runs to its
end and an SSH connection stays. Tabs, what has scrolled away, undo and what was copied stay
too. dcos never does it by itself.

First the new version tries, beside the old one, whether it can go on from there. If not, nothing
is changed and a card tells so. Then quit with `Ctrl+Space` `q` and start dcos again; a
[layout](#layouts) saved before that opens the same programs. It is the same for a session that is
older than 0.45.0, as that does not know how to do this. While files are being copied or moved,
an update has to wait. The other dc programs that run in tabs are not updated: start them again.

### Many sessions

`dcos -s work` opens a session called `work`, or starts it. It is a dcos of its own: it has its own
tabs, history, undo and messages, and it is detached, updated and quit by itself. So two of them can be
in two windows at the same time. The session without a name is called `default`. The settings, the
theme, bookmarks and layouts are the same in all of them, and `dcos -s work @web` opens a layout in one.

`Ctrl+Space` `S` lists the sessions. `Enter` or a click shows another one in the same window, and the
programs of this one go on in the background. `n` makes a new one. The last line tells the name.

```
$ dcos --sessions
SESSION                 STATE          PROGRAMS
default                 in a terminal         4
work                    detached              2
```

`--do` and `--status` are about the session of the tab they are used in, or else the usual one.
`dcos -s work --do list` asks another one, and `dcos --do session work` goes there. A name has
letters `a`-`z`, numbers, `-` and `_`. To work with many projects by turns, [layouts](#layouts) or
[groups](#groups-of-tabs) may be enough: they need no session of their own.

### Layouts

`Ctrl+Space` `L` lists the layouts, with their programs and folders. `s` in it saves a new one: it asks for a
name, and keeps the folder, the programs with their files, how they are placed on the tabs, and the
groups. `Enter` or a click opens a layout, and `Del` removes it. `dcos @name` opens one from the shell,
and `:` finds them too. Programs that run already are used
as they are. A shell opens in the folder where it was. If one of the dc programs ran in it, it is
started again. Any other command, such as `ssh server`, is written to the shell and waits for your `Enter`.
A pipe is left out, and what a command read from or wrote to a file with `<` or `>` is not kept. The
command is in `~/.config/dcos/layouts/` as it was, also a password if you wrote one in it.

## Settings and looks

### Settings

`Ctrl+Space` `,` opens the settings, and so does `,` in the files. They are in a list with an
explanation of the one you are on, and only values that dcos understands can be chosen. A change
is saved and in use at once, so you see at the same time what it does. Those that are not as
usual are in the accent color.

| Key | |
|---|---|
| `Left` `Right` | another value, or a smaller and a larger number |
| `Enter`, `Space` | the next value; the list of themes; a new key for dcos, which you press then; the parts of the panel |
| `0`-`9` | write a number, and `Enter` |
| `Del` | the usual value |
| `Tab` | the next group of settings |
| `e` | the file in the editor |
| `Esc` | close |

In the list of the parts `Space` takes one in or out, and `<` and `>` move it. With the mouse a
click chooses a setting and another click changes it.

`e` opens the file itself. It explains every setting and has its default value. When you save it
there, the new values are in use at once.

If the file is not there, it is made then. One that has only values, as dcos writes it when
you change something with the keys, gets the explanations and keeps its values. A file with
comments of your own is left as it is; `dcos --config` prints the one with the explanations,
which is also [config.example](config.example).

In short, `~/.config/dcos/config`, every line optional:

```ini
theme = shared        # that of all dc programs; or a name, such as nord, only for dcos
prefix = ctrl-space   # or ctrl-a and so on, or f1 to f12
files = tab           # or window: over the program; or side: always at the left
panel = right         # or left; low or top: two lines below or above the programs; or none
zoom_panel = yes      # no gives a program the whole window without the panel
panel_parts = cpu memory disk network battery programs docker task zen folio war rss song modules   # in this order
panel_folded = none   # or parts that are folded to a line: system docker task zen folio war rss song programs
panel_width = 26      # columns (20-60); moving the border sets it
visualizer = yes      # no leaves out the visualizer of the song
docker_top = 3        # so many of the busiest containers on the panel (0-9)
folio_top = 5         # so many of the coins of dcfolio on the panel (1-9)
rss_top = 3           # and of the articles that are not read in dcrss (1-9)
docker_news = yes     # no does not tell when a container gets into trouble
split = 40            # width of the files, per cent (15-80); moving the border sets it
hidden = no           # yes shows hidden files from the start
load = yes            # no hides the load on the last line
song = yes            # no hides the song on the last line
git = yes             # no leaves git alone
follow = yes          # with files = side: no keeps the program when you move in them
borders = frame       # around the programs of a divided tab: frame, line, bar
icons = no            # yes shows the icons of a Nerd Font
tabs = round          # ends of the chosen tab with icons: round, slant, arrow, plain
history = 3000        # lines kept of what a program writes (100-50000)
marks = yes           # no leaves out how the commands in a shell ended
follow_shell = yes    # no keeps the files where they are when you use cd in a shell
shine = yes           # no leaves the names of the dc programs plain
dim = yes             # no draws the sides without the keys as bright as the other
graphics = auto       # videos and pictures, if the terminal can show them; or no
quiet = 10            # seconds of silence before a tab says so, 0 never
notices = 8           # seconds that a card is seen (0-3600), 0 only the last line
saver = 0             # minutes without a key before dcsaver starts, 0 never
```

### Themes

`t` in the files, or `Ctrl+Space` `t`, lists the themes:

![The list of themes over dcedit, in the gruvbox theme](screenshots/themes.png)

`theme`, `background`, `color`, `mouse` and `ascii` in the shared
`~/.config/dc/config` are followed. In the choice of themes (`t`) the first one, `shared`, is that
theme, and what dcos uses if you choose nothing. `Enter` keeps another one for dcos only,
and `s` makes it the shared theme of all dc programs, writing that file if needed.
dcos asks the terminal whether it has 24 bit colors, as nothing else tells it over ssh. If yours has
them and dcos still uses 256, write `color = true` in the shared file.

A new shared theme is taken at once: when it is saved in dcos, a dcamp that is running changes
too, and when it is saved in dcamp, so does dcos. The other dc programs do the same in their
versions since dckit 0.4, except dcsaver. One that has a theme of its own keeps that.

### Borders

What is around the programs, and between the parts of the panel, is chosen with `Ctrl+Space` `B`, with `:` *Borders of the programs*, or in the
settings:

| `borders =` | |
|---|---|
| `frame` | a frame around each program |
| `line` | thin lines between them, which leaves a little more room |
| `bar` | a bar with the name above each, and no lines. With less than 256 colors there are lines instead |

### Icons

With `icons = yes`, or `:` "Icons, or not", dcos has icons:

- on the tabs, for some fifty programs, also for one that you use in a shell. If the tabs
  do not fit, the others than the chosen one are icons alone;
- on the panel and its buttons, and on the last line, where a wide window without it also shows the disk of the folder, the battery
  and the time. Less than 20 % of the battery is in a warning color;
- before the names of files, by their kinds, and of folders such as `docs`, `tests` and
  `node_modules`, in the list, the preview, packages and the search;
- for git: the branch, and a pencil, a plus, a question mark or a warning beside a file
  that is changed, added, unknown or in conflict;
- in the search, the lists, the keys after `Ctrl+Space`, the questions and the messages.

`tabs` tells what the ends of the chosen tab are like: `round`, `slant`, `arrow` or `plain`.

They are characters of a [Nerd Font](https://www.nerdfonts.com), version 3.2 or newer,
which has to be the font of your terminal; without one you see empty boxes. That is why
they are off at first, and why dcos asks whether you see them. Without icons nothing is
different.

![Tabs with icons, the chosen one with round ends, above a shell](screenshots/icons.png)

#### Installing a Nerd Font on Linux

<details>
<summary>The steps, from finding out if you need one to choosing it in the terminal</summary>

A Nerd Font is a usual font with icons added to it. JetBrains Mono is the example here;
any other from the [list](https://www.nerdfonts.com/font-downloads) will do.

**1. See if you need one.** Write this in bash, in the terminal you use:

```sh
printf '\uf07b \ue702 \ue61e \ue73c \uf1c5\n'
```

If you see a folder, git, C, Python and a picture, all is ready: go to step 5. Some
terminals, such as kitty, WezTerm and Ghostty, have the icons without any font.

**2. Get the tools**, if you do not have them:

```sh
sudo apt install curl xz-utils fontconfig     # Debian, Ubuntu, Mint
sudo dnf install curl xz fontconfig           # Fedora
```

Arch has the font itself as a package. Install it and go to step 4:

```sh
sudo pacman -S ttf-jetbrains-mono-nerd
```

**3. Install the font.** This is for you only and needs no root:

```sh
mkdir -p ~/.local/share/fonts/JetBrainsMono
curl -fLo /tmp/JetBrainsMono.tar.xz https://github.com/ryanoasis/nerd-fonts/releases/latest/download/JetBrainsMono.tar.xz
tar xJf /tmp/JetBrainsMono.tar.xz -C ~/.local/share/fonts/JetBrainsMono
fc-cache -f
```

For all users, use the folder `/usr/local/share/fonts/JetBrainsMono` and `sudo` before
`mkdir`, `tar` and `fc-cache`. Then see that the system finds it:

```sh
fc-match 'JetBrainsMono Nerd Font Mono'
```

The answer has to begin with `JetBrainsMono`. If it is another font, such as DejaVu
Sans, the font was not found: see that the folder has `.ttf` files in it.

**4. Choose it in the terminal.** Installing is not enough. Close every window of the
terminal and open it again, so that it finds the font. Then choose
`JetBrainsMono Nerd Font Mono`:

| Terminal | Where |
|---|---|
| GNOME Terminal | Preferences, your profile, Text, Custom font |
| Konsole | Settings, Edit Current Profile, Appearance, Font |
| Xfce Terminal | Edit, Preferences, Appearance, Font |
| Alacritty | `~/.config/alacritty/alacritty.toml`: `[font]`, then `normal = { family = "JetBrainsMono Nerd Font Mono" }` |
| foot | `~/.config/foot/foot.ini`: `font=JetBrainsMono Nerd Font Mono:size=11` |
| xterm | `xterm -fa 'JetBrainsMono Nerd Font Mono' -fs 11` |
| VS Code | setting `terminal.integrated.fontFamily` |

In GNOME this changes it for all terminals that use the font of the system:

```sh
gsettings set org.gnome.desktop.interface monospace-font-name 'JetBrainsMono Nerd Font Mono 11'
```

The fonts come in three kinds. *Nerd Font Mono* has icons one character wide, and it
works in every terminal. In *Nerd Font* they are bigger. dcos leaves an empty column after
nearly all of its icons, so try that too if they look small: some terminals show them
whole, some cut them. *Nerd Font Propo* is not for terminals.

**5. Turn the icons on.** Run the `printf` of step 1 again. When it shows pictures, press
`:` in the files, write `icons` and press `Enter`. dcos shows two icons: answer `y` if you see them. The
choice is kept in the settings.

If it does not work:

- **Empty boxes or question marks**: the terminal uses another font. Check step 4.
- **Some icons are there and some are not**: the font is older than 3.2. Install a new one.
- **`printf` shows pictures, dcos shows none**: `ascii = yes` in the settings hides them.
- **The text console** (without a desktop) cannot show them: keep `icons = no`.

To remove the font, delete the folder `~/.local/share/fonts/JetBrainsMono` and run
`fc-cache -f`.

**WSL and SSH:** the font belongs to the computer whose screen you look at, not to the
Linux where dcos runs. With WSL, install it in Windows: extract
[JetBrainsMono.zip](https://github.com/ryanoasis/nerd-fonts/releases/latest/download/JetBrainsMono.zip),
select the files that begin with `JetBrainsMonoNerdFontMono-`, right-click them and choose
*Install*. Then choose the font in Windows Terminal: Settings, Defaults, Appearance,
Font face.

</details>

### Screensaver

`:` and *Screensaver now* starts dcsaver in the whole window. *Screensaver after 10
minutes* starts it when no key has been pressed; it is off until you turn it on. Any key
or a click ends it, and `L` in dcsaver locks it. Leaving dcos ends it, also when it is locked, so do
not rely on that lock alone.

## Your own programs and scripts

### Your own programs

`Ctrl+Space` `a` `Tab` lists them under *custom*. `n` asks for a command, such as `top` or `ssh server`, and
then what it does, in a few words. The program is at the left and what you told at the right. `Del` takes one out of the list, and the program itself stays.
`e` opens the file where they are, and what you save there is in use at once.
It is `~/.config/dcos/apps`:

```ini
[vim]
command = vim -p
files = c h py text
about = Text editor
```

`files` lists extensions, and `text` stands for any text file. Your own programs go
before the dc programs. The section of a dc program changes that one, for example
`[dcjson]` with another `files` line. The command is run by the shell, with the file
as its last argument.

### Your own actions

`~/.config/dcos/actions`, which `:` and *Your own actions* opens with an explanation in it:

```ini
[Shrink the pictures]
key = P
command = mogrify -resize 50% "$@"
tab = no

[Commit what is staged]
command = git commit
```

An action is in the search (`:`) by its name, and `key` gives it a key in the files. Any letter
or sign that dcos does not use there itself will do. The command is run by `sh` in the folder that
the files show, and `"$@"` stands for the marked files, or else the one under the cursor, with
their whole paths. Keep the quotes, as they hold names with spaces together.

It gets a tab of its own. With `tab = no` it runs in the background, and a [card](#cards) tells when it
is ready, or the first line of its complaint. Changes to the file are in use at once. Actions are
read only from there and never from the folder you are in, so what you download cannot bring any.

### Orders from scripts

`dcos --do` tells the session that is running to do something. It works in a tab of the session, in
another terminal, in a script and in a Makefile:

```sh
make && dcos --do say "The build is ready" || dcos --do warn "The build failed"
dcos --do open src/main.c:120
dcos --do beside "tail -f server.log"
```

| Command | |
|---|---|
| `say TEXT`, `warn TEXT` | a message on a [card](#cards), whichever tab is open. If nobody is there, it waits until you come back |
| `open FILE[:LINE]` | opens a file in its program, or shows a folder. It never runs the file |
| `run COMMAND` | a program, or a command of the shell, in a new tab |
| `split [COMMAND]`, `beside [COMMAND]` | the same on this tab, below the program that is seen or at its right side. Without a command it is a shell, and a program that runs already is moved there |
| `show TAB` | goes to a tab by its number or name, or to the `files` |
| `action NAME` | an action of your own |
| `send TAB TEXT` | types the text and `Enter` to a program, such as a command to a shell |
| `keys TAB KEY...` | presses keys: `a`, `enter`, `esc`, `up`, `f5`, `ctrl-c`, `alt-x` and so on |
| `read TAB [LINES]` | prints what is on its screen, so many of its last lines, or `all` |
| `wait TAB` | waits until the command in a shell is ready, or another program has ended. The exit code is the one of the command |
| `name TAB NAME` | gives a name to a tab |
| `group TAB [NAME]` | puts a tab into a group, or without a name takes it out |
| `close TAB` | closes a tab, without asking |
| `session NAME` | shows another [session](#many-sessions) in the same terminal, or makes a new one |
| `panel KEY=VALUE...`, `panel clear` | what this program does, [on the panel](#modules-on-the-panel) |
| `list` | the programs: number, name, state (`idle`, `busy` or `ended`), folder and `*` for the chosen one, with tabs between them |
| `chosen` | the marked files, or else the one under the cursor, one on a line |
| `update` | takes a new version of dcos into use when one is installed; the programs go on |

`TAB` is the number or the name of a tab, `.` for the chosen one, or `me` for the program that asks. If there are many programs on a
tab, `2.1` is the first one of tab 2, and `2` the one that had the keys. `name` can give each of them a
name of its own. A script can start a server and
run the tests when it answers:

```sh
dcos --do beside && dcos --do name . server
dcos --do send server "npm start"
until dcos --do read server | grep -q "Listening on"; do sleep 1; done
npm test; dcos --do keys server ctrl-c
```

`wait` tells the exit code only if the shell tells it, as bash does (see
[Commands in a shell](#commands-in-a-shell)), and otherwise 0.

A command in quotes is read by the shell. Of many words each is taken as it is, as in
`dcos --do run grep -n "two words" notes.txt`. The exit code is 0 when it was done, 1 when it could
not be and 2 when the order was not understood. While a question or a list is open in dcos, only
`say`, `warn`, `list`, `chosen`, `send`, `keys`, `read`, `wait` and `name` are done.

Only programs of the same user can give orders, through the socket that also brings you back to the
session. A `dcos --temp` has no session, so it does not get any.

### Modules on the panel

A module is any program on a tab that tells dcos what it is doing, and dcos shows that on the
[panel](#the-panel): a player its song, a backup how far it is, a test run how it went. It can be written
in any language, because all it does is run one command:

```sh
dcos --do panel title="Winter evening" text="The Lanterns" state=playing position=42 duration=245
```

```text
├▾ TAPE ──────────────────┤
│ Winter evening          │
│ The Lanterns            │
│ ━━━━─────────────────── │
│ ◂◂ ▪▪ ▸▸    0:42 / 4:05 │
```

Try it in a shell of dcos: the shell is then the module, and `dcos --do panel clear` takes it away.

| Key | |
|---|---|
| `title=TEXT` | the first line. It is needed, the others are not |
| `text=TEXT` | the second line, dim |
| `name=TEXT` | the name of the part; without it that of the program. Those of the dc programs are taken |
| `state=STATE` | `playing`, `paused`, `busy`, `good`, `warn` or `bad`: the color, and a word beside the name |
| `position=N`, `duration=N` | a time line, in seconds |
| `percent=N` | how much is ready, 0-100. It does not go together with `duration` |
| `previous=COMMAND`, `pause=COMMAND`, `next=COMMAND` | what `◂◂`, `▪▪` and `▸▸` do. A button without a command is not there |
| `seek=COMMAND` | what a click on the time line does; `"$1"` in the command is the second |

- **Tell all of it each time.** What is not told again is gone.
- **Tell only when something changes.** With `state=playing` dcos runs the clock itself, so there is nothing
  to tell every second. A pause, a move in the song and a new song have to be told.
- **One for each program.** A second `panel` from the same tab takes the place of the first one.
- **It goes with its program.** When the program ends or its tab is closed, its part is gone too. If the
  command came from a script in a shell, the program is the shell: end the script with `panel clear`.
- **Exit codes:** 0 when it is shown, 1 when it could not be, such as outside the tabs of dcos, and
  2 when something in it was not understood. A dcos older than 0.63 gives 2 too.

The commands of the buttons are run by `sh` in the background, in the folder of the module, one at a time.
If one fails, a [card](#cards) tells the first line of its complaint. In them, and in all
[orders](#orders-from-scripts), `me` is the tab of the module, so a button can press a key in it:
`pause='dcos --do keys me space'`.

The panel shows the first three modules, after the parts of dcos itself, and only if there is room. A
click on the name folds one until it ends, and a click on the title goes to its tab. On the low panel
there is the title of the first one. Take `modules` out of `panel_parts` and none are shown; the programs
go on as before.

#### A simple example

Paste this into a shell of dcos, and look at the panel:

```sh
for i in 1 2 3 4 5; do
    dcos --do panel name=Copy title="Photos" text="$i of 5" state=busy percent=$((i * 20))
    sleep 1                         # the real work is done here
done
dcos --do panel name=Copy title="Photos" text="All copied" state=good
sleep 3
dcos --do panel clear
```

That is all there is to it: tell when something has changed, and clear it at the end.

#### In your own program

There is no library to link. The program runs the same command, and only if it has `DCOS_PANE` in its
environment, which means that it is on a tab of dcos. Elsewhere it works as before. The same copying in Python:

```python
#!/usr/bin/env python3
import os, shutil, subprocess, time

def panel(*words):
    if "DCOS_PANE" in os.environ and shutil.which("dcos"):
        subprocess.run(["dcos", "--do", "panel", *words], stderr=subprocess.DEVNULL)

try:
    for i in range(1, 6):
        panel("name=Copy", "title=Photos", f"text={i} of 5", "state=busy", f"percent={i * 20}")
        time.sleep(1)               # the real work is done here
finally:
    panel("clear")                  # also after Ctrl+C
```

And in C:

```c
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

static void panel(char *const words[])
{
    if (!getenv("DCOS_PANE"))
        return;
    pid_t pid = fork();
    if (pid == 0) {
        int null = open("/dev/null", O_WRONLY);
        dup2(null, STDERR_FILENO);  /* a complaint would spoil the screen */
        execvp(words[0], words);
        _exit(127);
    }
    if (pid > 0)
        waitpid(pid, NULL, 0);
}

int main(void)
{
    for (int i = 1; i <= 5; i++) {
        char text[32], percent[32];
        snprintf(text, sizeof text, "text=%d of 5", i);
        snprintf(percent, sizeof percent, "percent=%d", i * 20);
        panel((char *[]){"dcos", "--do", "panel", "name=Copy", "title=Photos", text, "state=busy", percent, NULL});
        sleep(1);                   /* the real work is done here */
    }
    panel((char *[]){"dcos", "--do", "panel", "clear", NULL});
}
```

Both give the words to dcos without a shell, so a strange file name in `title` or `text` can do no harm.

#### An example with a button

A timer for tea. Save it as `~/.local/bin/tea`, and make it a program with `chmod +x ~/.local/bin/tea`:

```bash
#!/bin/bash
# tea [SECONDS]: tells when the tea is ready. Space pauses it.
all=${1:-180} gone=0 state=playing
tell() {
    dcos --do panel title="Green tea" text="Space pauses" state=$state \
        position=$gone duration=$all pause='dcos --do keys me space'
}
trap 'dcos --do panel clear' EXIT
tell
while [ $gone -lt $all ]; do
    if IFS= read -rsn1 -t1 key; then
        [ "$key" = " " ] || continue
        if [ $state = playing ]; then state=paused; else state=playing; fi
        tell                        # only now: dcos runs the clock
    elif [ $state = playing ]; then
        gone=$((gone + 1))
    fi
done
dcos --do say "The tea is ready"
```

Start it with `tea` in a shell of dcos, or put it among [your own programs](#your-own-programs) in
`~/.config/dcos/apps`, and it is in the list of `Ctrl+Space` `a` `Tab`:

```ini
[tea]
command = tea 180
about = Tells when the tea is ready
```

Go to another tab. The time goes on on the panel, `▪▪` pauses it there, and a card tells when it is ready.

#### What a module can do, and what it cannot

A module is a program of its own, and none of its code is in dcos. If it crashes, its part goes away and
everything else goes on. With `panel` it can change only its own part: no keys, colors, settings or
other parts. Characters that would do something in a terminal are taken out of its texts.

It is not shut in, though. Like every program that you start, it can read and change your files, and with
the other [orders](#orders-from-scripts) it can type into your other tabs. Use only modules that you trust.

If you write one: never put the name of a song, a file or a page into the command of a button. Somebody
else wrote it, and the shell could run a part of it. As a `title` or `text`, in quotes, it is safe:

```sh
dcos --do panel title="$song" pause="player --pause '$song'"   # wrong
dcos --do panel title="$song" pause='player --pause'           # right
```

## Videos and pictures

In kitty and Ghostty a program can show real pictures in its own place, and a video plays in a
shell:

```sh
mpv --vo=kitty --vo-kitty-use-shm=yes video.mp4
```

The picture stays where the program is: it moves with it, gets a new size with it, goes away with
its tab, and windows of dcos are drawn over it. When dcos is detached, the video goes on.

In mpv `f` gives the video the whole window of the terminal, without the tabs, the panel and the
last line. `f`, `Esc` or `Ctrl+Space` brings them back, and so does the end of the video. In
ugtubes 0.6 `f` does the same. Any program in the alternate screen can ask for it with the usual
`CSI 10 ; 1 t`, and give it back with `CSI 10 ; 0 t`.

For the whole screen the window of the terminal has to fill it, and a program cannot ask for that.
Press `Ctrl+Enter` in Ghostty or `Ctrl+Shift+F11` in kitty, or start it so:

```sh
ghostty --fullscreen -e dcos
kitty --start-as=fullscreen dcos
```

If kitty leaves an empty edge around dcos, put these at the end of `~/.config/kitty/kitty.conf` and
press `Ctrl+Shift+F5`:

```
window_padding_width 0
window_margin_width 0
placement_strategy top-left
```

A terminal draws only whole characters, so a strip narrower than one may stay on the right and at the
bottom. Another `font_size` makes it smaller.

- The terminal has to know the graphics protocol of kitty, and be on the same computer: kitty and
  Ghostty do. dcos asks the terminal when it starts or comes back. In one that cannot, such as
  GNOME Terminal, over ssh and in tmux, all is as without pictures.
- kitty is the better one for videos: we have seen the same videos play smoothly in it and stutter a
  little in Ghostty, with and without dcos. Ghostty copies every frame, converts its colors with the
  processor and makes a new texture for it, while kitty gives it to the graphics card as it is.
  This is only about videos.
- `graphics = no` in the settings turns this off, and `graphics = auto` on again. If the pictures
  do not come then, detach (`Ctrl+Space d`) and start dcos again.
- `dcos --experimental-graphics` is for finding out why there are no pictures: it asks also with
  `graphics = no`, over ssh and in tmux, and if the terminal cannot show them, it tells so and
  does not start.
- mpv has to be 0.41 or newer. 0.40, which Debian 13 has, crashes when its window changes size,
  with or without dcos, and dcos warns of it when the first video starts. If there is no newer one, divide the
  tab first and then start the video so that it does not hear of new sizes. It is then cut, not
  made smaller, if its place gets smaller, and `f` does not make it larger:
  `env --block-signal=WINCH mpv --vo=kitty --vo-kitty-use-shm=yes video.mp4`
- Without `--vo-kitty-use-shm=yes` all pixels are written as text, which is many times slower.
- A program has one picture at a time. Animations and pictures from files are not shown.

## Good to know

- **Quitting ends the programs**, and so does turning the machine off. Some systems
  also end them at logout (`KillUserProcesses` of systemd). WSL may stop the whole
  Linux when no window is open, and a detached session with it.
- Copies get their names when they are complete, so a stopped or failed copy leaves
  nothing behind. If the name is taken, the new one becomes `name (2)`.
- Sockets, pipes and devices are not copied, and neither is a folder with one in it.
- Each disk has its own trash, as the freedesktop.org specification says. If a disk
  cannot have one, nothing is deleted. dcos does not empty the trash.
- The list follows changes in the folder. Network and Windows disks do not tell about
  them: press `r`.
- To know the versions, dcos runs the dc programs with `--version`, again only when a
  program has changed. Your own programs are not run for this.

### Files that dcos keeps

| Path | Content |
|---|---|
| `~/.config/dcos/actions` | your own actions |
| `~/.config/dcos/layouts/` | layouts, as text that can be edited |
| `~/.config/dcos/bookmarks` | one folder on a line |
| `~/.config/dcos/run` | the files that are run without asking, one on a line |
| `~/.local/state/dcos/folders` | the folders used last |
| `~/.local/state/dcos/used` | the actions and programs that you have chosen in the search |
| `~/.local/state/dcos/parts` | the parts of the panel that you have been given |
| `~/.cache/dcos/programs` | the programs that were found |

## Source

| File | Contents |
|---|---|
| `src/main.c` | layout, keys, mouse, dialogs |
| `src/apps.c` | the programs: finding, versions, which one opens a file |
| `src/files.c` | the list of files |
| `src/find.c` | the files below a folder, and matching |
| `src/icons.c` | icons for files, programs and actions |
| `src/git.c` | what git says about the files, and staging |
| `src/search.c` | text in the files, with grep or git |
| `src/sizes.c` | how much there is in folders |
| `src/rename.c` | new names for many files at once |
| `src/child.c` | a command that is run in the background |
| `src/preview.c` | the file or folder under the cursor |
| `src/archive.c` | the names in zip and tar packages |
| `src/reader.c` | what git and tar say to the preview, read in the background |
| `src/load.c` | the load of the machine |
| `src/docker.c` | the containers of Docker |
| `src/folio.c` | the coins that are owned in dcfolio |
| `src/news.c` | what dcwar and dcrss have fetched |
| `src/task.c` | the task that the clock of dcboard runs for |
| `src/zen.c` | the clock of dczen |
| `src/song.c` | what dcamp plays |
| `src/module.c` | what other programs tell of themselves for the panel |
| `src/syntax.c` | colors for the preview, from dcedit |
| `src/settings.c` | the settings file with its explanations |
| `src/places.c` | bookmarks, folders used last, layouts |
| `src/tabs.c` | how the programs of a tab are placed |
| `src/jobs.c` | copying, moving, trash and undo, in a process of their own |
| `src/own.c` | the user's own actions |
| `src/pane.c` | a program on a pseudo-terminal |
| `src/vt.c` | the terminal emulator |
| `src/picture.c` | pictures of programs, for `graphics = auto` |
| `src/text.c` | finding and copying in what a program has written |
| `src/status.c` | what the session and its programs use |
| `src/session.c` | the background process, its connection to a terminal, and orders to it |
| `src/term.c` | keys, mouse and output of the real terminal |
| `src/screen.c` | drawing, colors, sending only what changed |
| `src/dckit.h` | themes and settings common to the dc programs (a copy) |

### Tests

**You can skip this** if you only use dcos. `make test` needs python3, tmux and the
libraries of AddressSanitizer and UndefinedBehaviorSanitizer (`libasan` and `libubsan`
on Fedora, part of `build-essential` on Debian and Ubuntu). The tests use made-up
programs and folders of their own under `/tmp`.

## License

MIT
