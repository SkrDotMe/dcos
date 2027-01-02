# Modules on the panel

A module is any program on a tab that tells dcos what it is doing, and dcos shows that on the
[panel](README.md#the-panel): a player its song, a backup how far it is, a test run how it went. It can be written
in any language, because all it does is run one command:

```sh
dcos --do panel name=Tape title="Winter evening" text="The Lanterns" \
    state=playing position=42 duration=245
```

![A shell where the command was given, and on the panel the part Tape with the song and its time line](screenshots/module.png)

Try it in a shell of dcos: the shell is then the module, and `dcos --do panel clear` takes it away.

- [What it can tell](#what-it-can-tell)
- [Modules without a tab](#modules-without-a-tab): the weather, a server or a backup, asked every now and then
- [A simple example](#a-simple-example)
- [In your own program](#in-your-own-program)
- [An example with a button](#an-example-with-a-button)
- [What a module can do, and what it cannot](#what-a-module-can-do-and-what-it-cannot)

## What it can tell

| Key | |
|---|---|
| `title=TEXT` | the first line. It is needed, the others are not |
| `text=TEXT` | the second line, dim |
| `name=TEXT` | the name of the part; without it that of the program. Those of the dc programs are taken |
| `state=STATE` | `playing`, `paused`, `busy`, `good`, `warn` or `bad`: the color, and a word beside the name |
| `position=N`, `duration=N` | a time line, in seconds |
| `percent=N` | how much is ready, 0-100. It does not go together with `duration` |
| `previous=COMMAND`, `pause=COMMAND`, `next=COMMAND` | what `◂◂`, `▪▪` and `▸▸` do. A button without a command is not there |
| `row=LEFT\|RIGHT` | one more line, with something at both ends. At most five of them |
| `value=N` | a number, and a graph of it and those that were told before: `value=21.5`, `value="37 ms"` |
| `range=LOW..HIGH` | what the graph is from and to. Without it, from 0 to the largest value |
| `button=NAME:COMMAND` | a button of its own. At most three of them |
| `seek=COMMAND` | what a click on the time line does; `"$1"` in the command is the second |

- **Tell all of it each time.** What is not told again is gone. Only the graph remembers the last 64 values.
- **Tell only when something changes.** With `state=playing` dcos runs the clock itself, so there is nothing
  to tell every second. A pause, a move in the song and a new song have to be told.
- **One for each program.** A second `panel` from the same tab takes the place of the first one.
- **It goes with its program.** When the program ends or its tab is closed, its part is gone too. If the
  command came from a script in a shell, the program is the shell: end the script with `panel clear`.
- **Exit codes:** 0 when it is shown, 1 when it could not be, such as outside the tabs of dcos, and
  2 when something in it was not understood. A dcos older than 0.63 gives 2 too.

The commands of the buttons are run by `sh` in the background, in the folder of the module, one at a time.
If one fails, a [card](README.md#cards) tells the first line of its complaint. In them, and in all
[orders](SCRIPTS.md), `me` is the tab of the module, so a button can press a key in it:
`pause='dcos --do keys me space'`.

The panel shows the first six modules, after the parts of dcos itself, and only if there is room. A
click on the name folds one until it ends, and a click on the title goes to its tab. On the low panel
there is the title of the first one. Take `modules` out of `panel_parts` and none are shown; the programs
go on as before.

With all of them, a test run could look like this:

```sh
dcos --do panel name=Tests title="2 of 144 failed" state=bad row="Passed|142" row="Failed|2" \
    value="38 s" button="Again:dcos --do send me 'make test'" button="Log:dcos --do open test.log"
```

![The tests on the panel: two of 144 failed, a red graph of how long they took, and the buttons Again and Log](screenshots/module-tests.png)

The graph has the earlier runs too.

## Modules without a tab

The weather, the age of a backup or whether a server answers need no program that runs all the time. Put a
command into `~/.config/dcos/modules`, and dcos runs it every now and then. `:` and *Your own modules on the
panel* opens the file with an explanation in it.

```ini
[Backup]
command = echo "title=$(du -sh ~/backup | cut -f1)"; echo "text=$(date -r ~/backup '+%d.%m. %H:%M')"
every = 1h

[Server]
command = ~/bin/server-time
every = 30s
```

The command writes the same `KEY=VALUE` as above, each on a line of its own and without quotes around them.
`~/bin/server-time` could be:

```sh
#!/bin/sh
ms=$(curl -so /dev/null -m 5 -w '%{time_total}' https://example.org | awk '{print int($1 * 1000)}')
if [ "$ms" -gt 0 ] && [ "$ms" -lt 5000 ]; then
    printf 'title=example.org\nstate=good\nvalue=%s ms\n' "$ms"
else
    printf 'title=example.org does not answer\nstate=bad\n'
fi
```

![The file with the two modules, and on the panel how large the backup is and how fast the server answers](screenshots/module-timed.png)

- `every` is a time from `2s` to `24h`, and `5m` if it is not told. There can be 12 modules.
- The command is run by `sh` in your home folder, and **only while the panel is seen**: not when you are
  detached, and not with `modules` left out of `panel_parts`.
- **If it writes nothing, there is nothing on the panel.** So a module can come only when something is wrong.
- A click on the title runs it at once, and so does a button of it when its command is ready.
- If it fails, its exit code is on the panel. After 30 seconds it is stopped.
- What you save in the file is in use at once. It is read only from there, never from the folder you are in.
- They come after the modules that have a tab.

## A simple example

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

## In your own program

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

## An example with a button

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

Start it with `tea` in a shell of dcos, or put it among [your own programs](README.md#your-own-programs) in
`~/.config/dcos/apps`, and it is in the list of `Ctrl+Space` `a` `Tab`:

```ini
[tea]
command = tea 180
about = Tells when the tea is ready
```

Go to another tab. The time goes on on the panel, `▪▪` pauses it there, and a card tells when it is ready.

![Another tab, while the tea is on the panel with its time line and a button](screenshots/module-tea.png)

## What a module can do, and what it cannot

A module is a program of its own, and none of its code is in dcos. If it crashes, its part goes away and
everything else goes on. With `panel` it can change only its own part: no keys, colors, settings or
other parts. Characters that would do something in a terminal are taken out of its texts.

It is not shut in, though. Like every program that you start, it can read and change your files, and with
the other [orders](SCRIPTS.md) it can type into your other tabs. Use only modules that you trust.

If you write one: never put the name of a song, a file or a page into the command of a button. Somebody
else wrote it, and the shell could run a part of it. As a `title` or `text`, in quotes, it is safe:

```sh
dcos --do panel title="$song" pause="player --pause '$song'"   # wrong
dcos --do panel title="$song" pause='player --pause'           # right
```
