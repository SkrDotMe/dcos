# Orders from scripts

`dcos --do` tells the session that is running to do something. It works in a tab of the session, in
another terminal, in a script and in a Makefile:

```sh
make && dcos --do say "The build is ready" || dcos --do warn "The build failed"
dcos --do open src/main.c:120
dcos --do beside "tail -f server.log"
```

- [All commands](#all-commands)
- [Which tab](#which-tab)
- [Asking the user](#asking-the-user)
- [Starting and waiting](#starting-and-waiting)
- [What there is: `list --json`](#what-there-is-list---json)
- [What happens: `events`](#what-happens-events)
- [Rules](#rules)

## All commands

| Command | |
|---|---|
| `say TEXT`, `warn TEXT` | a message on a [card](README.md#cards), whichever tab is open. If nobody is there, it waits until you come back |
| `open FILE[:LINE]` | opens a file in its program, or shows a folder. It never runs the file |
| `run COMMAND` | a program, or a command of the shell, in a new tab |
| `start NAME COMMAND` | the same in the background: you stay where you are. The tab gets the name, and its number is printed |
| `split [COMMAND]`, `beside [COMMAND]` | the same on this tab, below the program that is seen or at its right side. Without a command it is a shell, and a program that runs already is moved there |
| `show TAB` | goes to a tab by its number or name, or to the `files` |
| `zoom [TAB]`, `zoom off` | gives a program the whole window, and takes it back |
| `layout NAME` | opens a [layout](README.md#layouts) |
| `action NAME` | an [action of your own](README.md#your-own-actions) |
| `ask QUESTION [CHOICE...]` | [asks the user](#asking-the-user) and waits for the answer |
| `copy [TEXT]` | copies the text, or what comes through a pipe: `git diff \| dcos --do copy` |
| `send TAB TEXT` | types the text and `Enter` to a program, such as a command to a shell |
| `keys TAB KEY...` | presses keys: `a`, `enter`, `esc`, `up`, `f5`, `ctrl-c`, `alt-x` and so on |
| `read TAB [LINES]` | prints what is on its screen, so many of its last lines, or `all` |
| `wait TAB` | waits until the command in a shell is ready, or another program has ended. The exit code is the one of the command |
| `wait TAB TEXT` | waits until the program has [written the text](#starting-and-waiting) |
| `name TAB NAME` | gives a name to a tab |
| `group TAB [NAME]` | puts a tab into a group, or without a name takes it out |
| `close TAB` | closes a tab, without asking |
| `session NAME` | shows another [session](README.md#many-sessions) in the same terminal, or makes a new one |
| `panel KEY=VALUE...`, `panel clear` | what this program does, [on the panel](MODULES.md) |
| `list` | the programs: number, name, state (`idle`, `busy` or `ended`), folder and `*` for the chosen one, with tabs between them |
| `list --json` | [the same and more](#what-there-is-list---json) as JSON |
| `events` | [a line whenever something happens](#what-happens-events), until it is stopped |
| `chosen` | the marked files, or else the one under the cursor, one on a line |
| `update` | takes a new version of dcos into use when one is installed; the programs go on |

## Which tab

`TAB` is the number or the name of a tab, `.` for the chosen one, or `me` for the program that asks. If there are many programs on a
tab, `2.1` is the first one of tab 2, and `2` the one that had the keys. `name` can give each of them a
name of its own.

## Asking the user

`ask` waits for an answer. Without choices it is yes or no, and the exit code tells which:

```sh
dcos --do ask "Deploy to production?" && ./deploy.sh
```

With choices, at most 20, the chosen one is printed:

```sh
where=$(dcos --do ask "Where to?" staging production) && ./deploy.sh "$where"
```

![The question over the shell, with staging and production to choose from](screenshots/ask.png)

| Exit code | |
|---|---|
| 0 | yes, or something was chosen |
| 1 | no, `Esc`, or the session ended |
| 124 | there was no answer in time, with `timeout=SECONDS` as the last word |

The question is on the last line and on a card, and **it does not take the keys**, so what you
are just typing to a program does not answer it. `Ctrl+Space` `Space`, or a click, opens it. Then the
arrows and `Enter`, a number, `y` or `n`, or a click answers, and `Ctrl+Space` leaves it for later. Only
when the one who asks is the program that you are using, such as a script in the shell in front of you, it
opens by itself.

If nobody is there, it waits until you come back. Many questions come one after another, and if
the script is stopped, its question goes away.

## Starting and waiting

`start` begins a program in the background, and `wait` with a text waits until it has written that. So
a script can start a server and run the tests when it answers:

```sh
dcos --do start server "npm start"
dcos --do wait server "Listening on" timeout=30 && npm test
dcos --do keys server ctrl-c
```

![The server in a tab of its own in the background, and the tests in the shell after it answered](screenshots/start.png)

`wait` with a text is over with 0 when the text is there, 1 if the program or the command ended without
it, and 124 if the time ran out. Capital and small letters are different.

- In a shell, only what the latest command wrote counts: not the command itself, and not what was there
  before it.
- Of another program it is what its screen had when the waiting began, and everything after that.

`wait` tells the exit code only if the shell tells it, as bash does (see
[Commands in a shell](README.md#commands-in-a-shell)), and otherwise 0.

## What there is: `list --json`

```json
[
  {"tab": "1", "name": "server", "program": "shell", "group": "work", "state": "busy", "chosen": false, "folder": "/home/alice/shop", "command": "npm start", "exit_code": null, "pid": 4711},
  {"tab": "2", "name": "make", "program": "make", "group": null, "state": "ended", "chosen": true, "folder": "/home/alice/shop", "command": null, "exit_code": 2, "pid": null}
]
```

`state` is `idle` (a shell that waits for a command), `busy` or `ended`. What is not known, or is not there, is
`null`. The names of the programs that failed:

```sh
dcos --do list --json | jq -r '.[] | select(.exit_code > 0) | .name'
```

## What happens: `events`

`events` goes on until you stop it or the session ends, and prints a line whenever something happens. The
parts of a line have a tab between them:

| Line | |
|---|---|
| `opened TAB NAME` | a new program |
| `chosen TAB NAME` | the keys go to this one now |
| `done TAB NAME CODE SECONDS COMMAND` | a command in a shell is ready. `CODE` is `-` if the shell does not tell it |
| `ended TAB NAME CODE` | a program has ended |
| `closed TAB NAME` | it is not there any more |

Very short commands are not noticed. A sound when something that took a minute is ready:

```sh
dcos --do events | while IFS="$(printf '\t')" read -r what tab name code seconds command; do
    if [ "$what" = done ] && [ "$seconds" -ge 60 ]; then paplay ~/ready.ogg; fi
done
```

Eight can listen at the same time. One that does not read what it is told is let go.

## Rules

A command in quotes is read by the shell. Of many words each is taken as it is, as in
`dcos --do run grep -n "two words" notes.txt`. The exit code is 0 when it was done, 1 when it could
not be and 2 when the order was not understood. While a question or a list is open in dcos,
orders that would change what is under it are not done: `open`, `run`, `start`, `split`, `beside`, `show`,
`zoom`, `layout`, `action`, `group`, `close`, `session` and `update`.

Only programs of the same user can give orders, through the socket that also brings you back to the
session. A `dcos --temp` has no session, so it does not get any.
