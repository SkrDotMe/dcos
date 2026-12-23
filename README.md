# dcos

The dc programs under one roof: your files on the left, a program running on the
right, in one Linux terminal. Written in plain C with nothing but libc.

![Files on the left, dctop on the right](screenshots/main.png)

- **Enter opens a file in the right program:** JSON in dcjson, Markdown in dcnotes,
  music in dcamp, captures in dcprobe, and any other text in dcedit.
- **Up to nine programs at once**, as tabs. They go on running while you look at
  something else.
- **A check at the start** tells which dc programs are installed. It is shown the
  first time and when something has changed.
- **Careful with files:** nothing is written over, deleting means the trash, and
  `u` takes back the last 20 changes.
- **The themes of [dckit](../dckit)**, shared with the other dc programs. Programs
  that use the 16 basic colors get those of the theme too.
- **Light:** it does nothing at all while nothing happens, and uses about 2 MB.

dcos is a good file manager without any of the other programs as well: text then
opens in `$VISUAL`, `$EDITOR` or the editor that is found.

## Screenshots

A JSON file open in dcjson, with two files marked on the left. The theme is nord.

![A JSON file in dcjson beside the list of files](screenshots/json.png)

Choosing a theme. dcedit and a shell are open as tabs.

![The list of themes over dcedit, in the gruvbox theme](screenshots/themes.png)

The check at the first start.

![The dc programs that were found, with their versions](screenshots/check.png)

The files and the processes in the screenshots are made up.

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
dcos --list       # which programs there are
```

### In the files

| Key | Action |
|---|---|
| `Enter`, `→` | open the folder, or the file in its program |
| `Backspace`, `←` | the folder above; `~` goes home |
| `Space`, `*`, `Esc` | mark, turn the marks around, clear them |
| `c` `x` `v` | copy, cut, paste into this folder |
| `d` | move to the trash |
| `u` | undo |
| `n`, `R` | new folder, rename |
| `e`, `o` | edit as text, open with another program |
| `/` `.` `s` | filter, hidden files, order |
| `$` | a shell in this folder |
| `a`, `t`, `?`, `q` | programs, theme, help, quit |
| `Tab` | to the program |

What is done to files is done to the marked ones, or else to the one under the
cursor.

### In a program

Every key goes to the program, except `Ctrl+Space`. After it:

| Key | Action |
|---|---|
| `Tab` | to the files, and back |
| `z` | the program in the whole window, and back |
| `a`, `$` | start another program, a shell |
| `1`-`9`, `n`, `p` | choose a program, the next, the previous |
| `<` `>` | move the border |
| `PgUp` `PgDn` | read what has scrolled away in a shell; also `Shift+PgUp` |
| `x`, `q` | close the program, quit |
| `Ctrl+Space` | send `Ctrl+Space` to the program (dc96 opens its Start menu with it) |

The mouse works too: click a file, double-click to open it, click a tab, drag the
border. The mouse goes to a program that uses it. To select text with the terminal,
hold `Shift`.

In a window narrower than 80 columns one side is shown at a time.

## Settings

`~/.config/dcos/config`, every line optional:

```ini
theme = nord          # only for dcos; leave it out to follow the shared theme
prefix = ctrl-space   # or ctrl-a and so on, or f1 to f12
split = 40            # width of the files, per cent (15-80)
hidden = no           # yes shows hidden files from the start
```

`theme`, `background`, `color`, `mouse` and `ascii` in the shared
`~/.config/dc/config` are followed. If you want one theme for all dc programs, make
that file as the README of dckit tells: then `t` in dcos changes it for all.
Programs that are already running take the new theme when they are started again.

### Your own programs

`~/.config/dcos/apps`:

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

## Good to know

- **Programs end with dcos.** Over SSH, run dcos inside tmux if the programs must
  survive a lost connection.
- Copies get their names when they are complete, so a stopped or failed copy leaves
  nothing behind. If the name is taken, the new one becomes `name (2)`.
- Sockets, pipes and devices are not copied, and neither is a folder with one in it.
- Each disk has its own trash, as the freedesktop.org specification says. If a disk
  cannot have one, nothing is deleted. dcos does not empty the trash.
- The list follows changes in the folder. Network and Windows disks do not tell about
  them: press `r`.
- To know the versions, dcos runs the dc programs with `--version`, again only when a
  program has changed. Your own programs are not run for this.

## Source

| File | Contents |
|---|---|
| `src/main.c` | layout, keys, mouse, dialogs |
| `src/apps.c` | the programs: finding, versions, which one opens a file |
| `src/files.c` | the list of files |
| `src/jobs.c` | copying, moving, trash and undo, in a process of their own |
| `src/pane.c` | a program on a pseudo-terminal |
| `src/vt.c` | the terminal emulator, from dc96 |
| `src/term.c` | keys, mouse and output of the real terminal, from dc96 |
| `src/screen.c` | drawing, colors, sending only what changed |
| `src/dckit.h` | themes and settings common to the dc programs (a copy) |

### Tests

**You can skip this** if you only use dcos. `make test` needs python3, tmux and the
libraries of AddressSanitizer and UndefinedBehaviorSanitizer (`libasan` and `libubsan`
on Fedora, part of `build-essential` on Debian and Ubuntu). The tests use made-up
programs and folders of their own under `/tmp`.

## License

MIT
