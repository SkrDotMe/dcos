#!/usr/bin/env python3
"""Tests of dcos in a real terminal (tmux), with made-up programs.

Usage: test_dcos.py PROGRAM [part of a test's name ...]
Every test has its own home, tmux and folder, so they run at the same time.
"""
import base64, fcntl, json, os, pty, re, select, shutil, signal, struct, subprocess, sys, tempfile, termios, time, traceback
from concurrent.futures import ThreadPoolExecutor

DCOS = os.path.abspath(sys.argv[1])
FAKE = r"""#!/usr/bin/python3
import os, signal, sys, termios, tty
name = os.path.basename(sys.argv[0])
if sys.argv[1:] == ["--version"]:
    print(name, "1.2.3")
    sys.exit()
def put(text):
    os.write(1, text.encode())
def size():
    c = os.get_terminal_size()
    return f"{c.lines} {c.columns}"
tty.setcbreak(0)
def resized(*a):
    told = ""
    while told != size():  # another change may have come in the middle of this
        told = size()
        put(f"\033[2;1Hsize {told} ")
signal.signal(signal.SIGWINCH, resized)
put(f"\033[?1049h\033[H{name} <{' '.join(sys.argv[1:])}> {size()}")
while True:
    k = os.read(0, 1).decode()
    if k == "q":
        put("\033[?1049l")
        sys.exit()
    if k == "f":
        sys.exit(3)
    put(f"\033[3;1Hkey {k} ")
"""


# Most tests are about what is the same in both arrangements, and look at the files at
# the left side. t.window() before the start takes the default one.
PARTS = "cpu memory disk network battery programs docker task zen folio war rss song modules"
SIDE = "files = side\npanel = none\nborders = line\n"


class T:
    def __init__(self, name):
        self.side = True
        self.patience = 5
        self.home = tempfile.mkdtemp(prefix="dcos-test-")
        self.dir = self.home + "/work"
        self.bin = self.home + "/bin"
        os.mkdir(self.dir)
        os.mkdir(self.bin)
        os.mkdir(self.home + "/tmp")
        self.sock = "dcos-" + os.path.basename(self.home)
        self.env = {"HOME": self.home, "PATH": self.bin + ":/usr/bin:/bin", "TERM": "xterm-256color",
                    "SHELL": "/bin/sh", "PS1": "$ ", "LANG": "C.UTF-8", "ASAN_OPTIONS": "detect_leaks=0",
                    "DCOS_TMPDIR": self.home, "TMPDIR": self.home + "/tmp",
                    "DOCKER_HOST": f"unix://{self.home}/docker.sock"}   # not the real one
        self.file(".local/state/dcos/parts", PARTS + "\n", self.home)     # none of them is new
        for p in ("dcedit", "dcjson", "dctop"):
            self.program(p)
        for p in ("wpctl", "pactl"):     # not the real volume of this computer
            self.program(p, "#!/bin/sh\nexit 1\n")

    def program(self, name, text=FAKE):
        with open(f"{self.bin}/{name}", "w") as f:
            f.write(text)
        os.chmod(f"{self.bin}/{name}", 0o755)

    def file(self, name, text="x", base=None):
        path = os.path.join(base or self.dir, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        if self.side and path == self.home + "/.config/dcos/config":
            text += "" if text.endswith("\n") or not text else "\n"
            text += SIDE
        with open(path, "w") as f:
            f.write(text)
        return path

    def window(self, conf=""):
        self.side = False
        if conf:
            self.file(".config/dcos/config", conf, self.home)

    def config(self):
        """The settings file without the lines of SIDE."""
        if not os.path.exists(self.home + "/.config/dcos/config"):
            return ""
        with open(self.home + "/.config/dcos/config") as f:
            return f.read().replace(SIDE, "").replace("files = side\n", "files = tab\n").replace("panel = none\n", "panel = right\n").replace("borders = line\n", "borders = frame\n")

    def read(self, name):
        with open(os.path.join(self.dir, name)) as f:
            return f.read()

    def tmux(self, *a):
        while True:
            r = subprocess.run(["tmux", "-L", self.sock, "-f", "/dev/null", *a], env=self.env, text=True,
                               capture_output=True, errors="replace")
            if a[0] != "new-session" or "server exited" not in r.stderr:
                return r.stdout
            time.sleep(0.02)            # the one before is still ending after kill-server

    def start(self, args="", w=120, h=30, boot=True, program=DCOS):
        if self.side and not os.path.exists(self.home + "/.config/dcos/config"):
            self.file(".config/dcos/config", "", self.home)
        self.tmux("new-session", "-d", "-s", "t", "-x", str(w), "-y", str(h),
                  f"cd {self.dir}; {program} {args} 2>{self.home}/err; echo code $? done; exec sleep 60")
        if boot:
            self.see("Press any key")
            self.keys("Escape")
            self.gone("Press any key")

    def screen(self, *a):
        return self.tmux("capture-pane", "-p", "-t", "t", *a)

    def wait(self, ok, what, most=None):
        end = time.time() + (most or self.patience)
        while time.time() < end:
            if ok():
                return
            time.sleep(0.03)
        raise AssertionError(f"{what}\n{self.screen()}")

    def see(self, text):
        self.wait(lambda: text in self.screen(), f"not seen: {text!r}")

    def gone(self, text):
        self.wait(lambda: text not in self.screen(), f"still there: {text!r}")

    def keys(self, *k):
        self.tmux("send-keys", "-t", "t", *k)

    def type(self, text):
        self.tmux("send-keys", "-t", "t", "-l", "--", text)

    def pick(self, name):
        """Puts the cursor on a file, by the filter."""
        self.type("/")
        self.see("Filter:")
        self.type(name)
        self.keys("Enter")
        self.see(f"/{name}")
        self.see("1 of 1")

    def unfilter(self):
        self.keys("Escape")
        self.wait(lambda: "/" not in self.screen().split("\n")[0].split("work")[-1].split("│")[0], "filter stays")

    def names(self):
        return sorted(os.listdir(self.dir))

    def sessions(self):
        """The background processes of this test's dcos."""
        found = []
        for p in filter(str.isdigit, os.listdir("/proc")):
            try:
                with open(f"/proc/{p}/environ", "rb") as f:
                    mine = f"HOME={self.home}\0".encode() in f.read()
                if mine and os.readlink(f"/proc/{p}/exe").split(" ")[0] in (DCOS, self.home + "/own-dcos") and os.getsid(int(p)) == int(p):
                    found.append(int(p))
            except OSError:
                pass
        return found

    def close(self):
        self.tmux("kill-server")
        self.close_sessions()
        try:
            with open(self.home + "/err", errors="replace") as f:
                err = f.read()
        except OSError:
            err = ""
        shutil.rmtree(self.home, ignore_errors=True)
        assert "Sanitizer" not in err and "runtime error" not in err, err

    def close_sessions(self):
        for p in self.sessions():
            try:
                os.kill(p, signal.SIGTERM)
            except ProcessLookupError:   # it was just ending
                pass
        end = time.time() + 5
        while self.sessions() and time.time() < end:
            time.sleep(0.03)
        assert not self.sessions(), "a session does not end"


def with_top(t, **a):
    t.start(**a)
    t.type("a")
    t.see("/ search ")
    t.type("/dctop")
    t.keys("Enter")
    t.see("dctop <>")


def test_detach(t):
    with_top(t)
    t.type("k")
    t.see("key k")
    first = t.sessions()
    t.keys("C-Space")
    t.see("d detach")
    t.type("d")
    t.see("[detached: dcos comes back to it]")
    t.see("code 0 done")
    assert "dctop" not in t.screen() and len(first) == 1 and t.sessions() == first
    t.tmux("kill-server")
    t.start(w=100, h=24, boot=False)    # another size
    t.see("key k")
    t.see("size 22 ")
    t.type("j")
    t.see("key j")
    t.keys("C-Space", ":")
    t.type("detach")
    t.see("leave everything")
    t.keys("Enter")
    t.see("code 0 done")
    t.tmux("kill-server")
    os.mkdir(t.dir + "/sub")
    t.start("sub", boot=False)          # to a folder
    t.see("~/work/sub")
    t.see("1 dctop")
    t.keys("q")
    t.see("close dctop?")
    t.type("y")
    t.see("code 0 done")
    t.wait(lambda: not t.sessions(), "the session goes on")
    assert not os.path.exists(f"{t.home}/dcos-{os.getuid()}/session")


def test_lost_terminal(t):
    with_top(t)
    t.tmux("kill-server")
    time.sleep(0.5)
    assert len(t.sessions()) == 1
    t.start(boot=False)
    t.see("dctop <>")
    t.type("q")
    t.gone("1 dctop")
    t.tmux("kill-server")               # nothing runs: nothing is left
    t.wait(lambda: not t.sessions(), "the session goes on")


def test_client_killed(t):
    with_top(t)
    for sig in (signal.SIGTERM, signal.SIGKILL):
        pid = t.tmux("list-panes", "-F", "#{pane_pid}").strip()
        with open(f"/proc/{pid}/task/{pid}/children") as f:
            os.kill(int(f.read().split()[0]), sig)
        if sig == signal.SIGTERM:
            t.see("done")
        else:                           # the shell may write that before the session gives the terminal back
            t.wait(lambda: t.tmux("display-message", "-p", "-t", "t", "#{alternate_on}").strip() == "0", "not given back")
        t.gone("dctop")
        assert "dctop" not in t.screen() and len(t.sessions()) == 1, t.screen()
        t.tmux("kill-server")
        t.start(boot=False)
        t.see("dctop <>")


def test_moves_to_another_terminal(t):
    with_top(t)
    t.tmux("new-window", "-d", "-t", "t:9", f"cd {t.dir}; {DCOS} 2>>{t.home}/err; exec sleep 60")
    t.see("[dcos was opened in another terminal]")
    t.see("code 0 done")
    t.tmux("select-window", "-t", "t:9")
    t.see("dctop <>")
    assert len(t.sessions()) == 1


def test_temporary_beside_a_session(t):
    with_top(t)
    t.tmux("new-window", "-t", "t:9", f"cd {t.dir}; {DCOS} --temp 2>>{t.home}/err; echo code $?; exec sleep 60")
    t.see("programs ready")
    assert "1 dctop" not in t.screen()
    t.type(":")
    t.see(" Find ")
    t.type("detach")
    t.keys("Enter")
    t.see("this dcos is temporary")
    t.keys("q")
    t.see("code 0")
    t.tmux("select-window", "-t", "t:9")
    assert len(t.sessions()) == 1


def test_temporary_without_a_session(t):
    t.start("--temp")
    assert not t.sessions()
    t.keys("C-p")
    t.type("detach")
    t.keys("Enter")
    t.see("this dcos is temporary")
    t.keys("q")
    t.see("code 0 done")


def test_no_session_inside_itself(t):
    t.env["DCOS"] = "1"
    t.start()
    assert not t.sessions()
    t.keys("C-p")
    t.type("detach")
    t.keys("Enter")
    t.see("runs inside another")
    t.keys("q")
    t.see("code 0 done")


def test_unsafe_socket_folder(t):
    os.mkdir(f"{t.home}/dcos-{os.getuid()}", 0o755)
    os.chmod(f"{t.home}/dcos-{os.getuid()}", 0o755)
    t.start()                           # works, but cannot be left
    assert not t.sessions()
    t.keys("C-p")
    t.type("detach")
    t.keys("Enter")
    t.see("is not a private folder")


def test_another_version_is_installed(t):
    own = t.home + "/own-dcos"
    shutil.copy(DCOS, own)
    def install(what):
        if what is None:
            shutil.copy(DCOS, own + ".new")
        else:
            with open(own + ".new", "w") as f:
                f.write(f"#!/bin/sh\necho dcos {what}\n")
            os.chmod(own + ".new", 0o755)
        os.replace(own + ".new", own)
    last = lambda: t.screen().rstrip("\n").split("\n")[-1]
    t.window("files = window\n")
    t.start(program=own)
    t.wait(lambda: re.search(r"Ctrl\+Space +dcos [\d.]+ *$", last()), "no version", 10)
    install(None)                        # the same one again
    time.sleep(4)
    assert "installed" not in t.screen(), t.screen()
    install("9.8.7")
    t.wait(lambda: "(9.8.7 is installed)" in last(), "not told", 10)
    t.see("New version")
    t.see("dcos 9.8.7 is installed, and")
    t.see("takes it into use, and the programs go on")
    assert re.search(r"Ctrl\+Space +dcos 0[\d.]+ \(9\.8\.7 is installed\)", last()), last()
    x, y = at(t, "(9.8.7 is")
    t.type(f"\033[<0;{x + 3};{y + 1}M\033[<0;{x + 3};{y + 1}m")
    t.see("Not updated: dcos 9.8.7 cannot go on")
    t.keys("C-Space", "d")
    t.see("code 0 done")
    t.tmux("kill-server")
    t.start(boot=False)                  # it is told again to the one who comes back
    t.see("New version")
    t.see("(9.8.7 is installed)")
    install(None)
    t.wait(lambda: "installed)" not in last(), "still told", 10)


def own_dcos(t):
    """A copy that can be changed while it runs."""
    shutil.copy(DCOS, t.home + "/own-dcos")
    return t.home + "/own-dcos"


def another(t, script=None):
    own = t.home + "/own-dcos"
    if script is None:
        shutil.copy(DCOS, own + ".new")
    else:
        t.file("own-dcos.new", script, t.home)
        os.chmod(own + ".new", 0o755)
    os.replace(own + ".new", own)


def own_do(t, *a):
    r = subprocess.run([DCOS, "--do", *a], env=t.env, cwd=t.dir, text=True, capture_output=True, timeout=20)
    return r.returncode, r.stdout + r.stderr


def without_cards(t):
    """What the programs show: the cards come and go, and so does the last line."""
    return [r[:60].rstrip() for r in t.screen().rstrip("\n").split("\n")[1:-1]]


def test_update_while_programs_run(t):
    t.window("panel = none\nnotices = 1\nshine = no\n")
    t.start(program=own_dcos(t), w=140, h=30)
    t.see("$")
    t.type("seq 1 200; printf '\\033[1;31mred \\303\\244\\344\\270\\255 end\\033[0m\\n'\n")
    t.see("red \u00e4\u4e2d end")
    t.type("sleep 3; echo late $((40 + 2))\n")
    t.keys("C-Space", "v")
    t.see("shell\u00b7shell")
    t.type("echo at''side\n")
    t.see("atside")
    red = lambda: [l[:80] for l in t.screen("-e").split("\n") if "red " in l and "printf" not in l]
    colored = red()
    assert len(colored) == 1
    t.keys("C-Space", "r")
    t.see("Name of the tab:")
    t.type("work\n")
    t.keys("C-Space", "a")
    t.see("/ search ")
    t.type("/dctop")
    t.keys("Enter")
    t.see("dctop <>")
    t.type("k")
    t.see("key k")
    t.keys("C-Space", "g")
    t.see("roup")
    t.type("group\n")
    t.wait(lambda: "group" in first_row(t), "no group")
    t.gone("Message")
    first, was, row = t.sessions(), without_cards(t), first_row(t)
    code, said = own_do(t, "update")
    assert code == 1 and "nothing newer" in said, said
    another(t)
    t.keys("C-Space", "U")
    t.see("and the programs went on")
    assert t.sessions() == first
    t.wait(lambda: without_cards(t) == was and first_row(t) == row, f"not {was}\n{row}")
    t.type("j")
    t.see("key j")
    t.keys("C-Space", "1")
    t.see("late 42")                     # the command went on
    assert red() == colored, red()
    t.see("atside")
    t.type("echo typ''ed\n")
    t.see("typed")
    t.keys("C-Space", "Left")
    t.keys("C-Space", *["PgUp"] * 6)
    t.see("37")                          # and what had scrolled away is there
    t.keys("Escape")
    time.sleep(0.3)                      # or it would be Alt+e
    t.type("exit\n")
    t.wait(lambda: own_do(t, "list")[1].count("\n") == 2, "the shell does not end")
    another(t)                           # again, and by an order, when nobody looks
    t.keys("C-Space", "d")
    t.see("code 0 done")
    code, said = own_do(t, "update")
    assert code == 0 and not said, said
    assert t.sessions() == first
    t.tmux("kill-server")
    t.start(boot=False)
    t.see("the programs went on")
    t.keys("Escape")
    time.sleep(0.3)
    t.see("typed")
    t.keys("C-Space", "2")
    t.see("key j")
    code, said = own_do(t, "list")
    assert code == 0 and said.count("\n") == 2 and "dctop" in said, said
    t.keys("C-Space", "q")
    t.see("lose")
    t.type("y")
    t.see("code 0 done")
    t.wait(lambda: not t.sessions(), "the session goes on")


def test_update_of_a_temporary_one(t):
    t.start("--temp", program=own_dcos(t))
    t.type("$")
    t.see("1 shell")
    t.type("X=kept\n")
    another(t)
    t.keys("C-Space", "U")
    t.see("the programs went on")
    t.type("echo is $X\n")
    t.see("is kept")
    assert not t.sessions()
    t.type("exit\n")
    t.gone("1 shell")
    t.keys("C-Space", "q")
    t.see("code 0 done")


def test_update_keeps_the_rest(t):
    t.env["SHELL"] = "/bin/bash"         # it tells how its commands end
    for n in "abc":
        t.file(n, n)
    t.file("sub/x")
    t.file(".config/dcos/actions", "[Slow]\ncommand = sleep 2; echo why >&2; exit 3\ntab = no\n", t.home)
    t.start(program=own_dcos(t))
    t.pick("a")
    t.type("d")
    t.wait(lambda: "a" not in t.names(), "not in the trash")
    t.unfilter()
    t.pick("c")
    t.type("c")
    t.unfilter()
    t.type("$")
    t.see("1 shell")
    t.see("work$")                       # what is written before the prompt confuses it
    t.wait(lambda: "idle" in own_do(t, "list")[1], "no prompt")
    t.type("sleep 2; (exit 7)\n")
    waiter = subprocess.Popen([DCOS, "--do", "wait", "1"], env=t.env)
    code, said = own_do(t, "action", "Slow")
    assert code == 0, said
    time.sleep(0.5)
    another(t)
    code, said = own_do(t, "update")
    assert code == 0, said
    t.see("Slow failed with code 3: why")
    assert waiter.wait(10) == 7
    t.keys("C-Space", "Tab")
    t.see("Enter open")
    t.type("u")
    t.wait(lambda: "a" in t.names(), "not undone")
    t.pick("sub")
    t.keys("Enter")
    t.see("work/sub")
    t.type("v")
    t.wait(lambda: os.path.exists(t.dir + "/sub/c"), "not pasted")


def test_update_that_does_not_go_well(t):
    t.start(program=own_dcos(t))
    t.type("$")
    t.see("1 shell")
    t.type("X=kept\n")
    first = t.sessions()
    for script in ("#!/bin/sh\nexit 1\n", "#!/bin/sh\necho dcos 9.8.7\n", "#!/bin/sh\nkill -SEGV $$\n", "#!/no/such/thing\n"):
        another(t, script)
        code, said = own_do(t, "update")
        assert code == 1 and "cannot go on from here" in said, said
    t.keys("C-Space", "U")
    t.see("Not updated")
    says = lambda text: t.wait(lambda: text in own_do(t, "read", "1")[1], "not " + text)   # under the card
    t.type("echo is $X\n")
    says("is kept")
    # A new version that gives up in the end: the old one goes on.
    another(t, f"""#!/usr/bin/python3
import os, struct, sys
if sys.argv[1] == "--take-over-check":
    sys.exit(45)
if sys.argv[1] != "--take-over":
    print("dcos 9.8.7"); sys.exit()
b = os.pread(int(sys.argv[2]), 1 << 26, 0)
key = struct.pack("II", 3, 8) + b"old\\0"
old = struct.unpack_from("q", b, b.index(key) + len(key))[0]
os.execv("/proc/self/fd/%d" % old, ["dcos", "--take-over", sys.argv[2], "back"])
""")
    code, said = own_do(t, "update")
    assert code == 1 and "did not start" in said, said
    assert t.sessions() == first
    t.type("echo again $X\n")
    says("again kept")
    another(t)                           # and it can still be updated
    code, said = own_do(t, "update")
    assert code == 0, said
    t.type("echo third $X\n")
    says("third kept")
    assert t.sessions() == first


def test_job_goes_on_detached(t):
    t.file("a", "a")
    with_top(t)
    t.keys("C-Space", "Tab")
    t.see("Enter open")
    t.type("$")
    t.see("2 shell")
    t.type(f"sleep 1; echo late > {t.dir}/late")
    t.keys("Enter")
    t.keys("C-Space", "d")
    t.see("code 0 done")
    t.wait(lambda: "late" in t.names(), "the shell stopped")
    t.tmux("kill-server")
    t.start(boot=False)
    t.see("late")
    t.see("2 shell")


def settings(t, text):
    t.file(".config/dcos/config", text, t.home)


def at(t, text):
    """The column and the row of a text on the screen."""
    rows = t.screen().split("\n")
    y = next(i for i, l in enumerate(rows) if text in l)
    return rows[y].index(text), y


def click(t, x, y, button=0, up=True):
    t.type(f"\x1b[<{button};{x + 1};{y + 1}M" + (f"\x1b[<{button};{x + 1};{y + 1}m" if up else ""))


def names_seen(t):
    """The names above the programs of a tab, with their places."""
    return sorted((y, m.start(1), m[1]) for y, r in enumerate(t.screen().split("\n")) if y
                  for m in re.finditer("\u2500 ([a-z]\\w*)(?: [^\\s\u2500\u00d7]+)?(?: \u00d7)? (?=\u2500)", r))


def test_two_programs(t):
    t.file("data.json", "{}")
    with_top(t)
    t.see("dctop <> 28 71")
    t.keys("C-Space", "s")              # a shell comes below, on the same tab
    t.see("size 13 71")
    t.see("\u2502$")
    t.see("1 dctop\u00b7shell \u00d7")
    assert [n[2] for n in names_seen(t)] == ["dctop", "shell"], t.screen()
    t.type("stty size")
    t.keys("Enter")
    t.see("13 71")
    t.keys("C-Space", "o")
    t.see("\u2500 dctop \u00d7")
    t.type("k")
    t.see("key k")
    t.keys("C-Space", "Down")
    t.type("echo b''elow")
    t.keys("Enter")
    t.see("\u2502below")
    t.keys("C-Space", "+", "+")
    t.see("size 15 71")
    t.see("z zoom")
    t.keys("Escape")                    # alone: with the next key it would be Alt
    t.gone("z zoom")
    t.keys("C-Space", "z")
    t.gone("dctop <>")
    t.keys("C-Space", "z")
    t.see("dctop <>")
    t.keys("C-Space", "Tab")
    t.see("Enter open")
    t.keys("Enter")                     # a tab of its own
    t.see("dcjson <")
    t.see("2 dcjson \u00d7")
    t.gone("dctop <>")
    t.gone("below")
    t.keys("C-Space", "1")              # both are there still
    t.see("\u2502below")
    t.see("dctop <>")
    t.gone("dcjson <")
    t.type("exit")
    t.keys("Enter")                     # the other one gets the room
    t.see("size 28 71")
    t.type("j")
    t.see("key j")
    t.see("1 dctop \u00d7")


def test_four_programs(t):
    t.window()
    t.start(w=140, h=40)
    t.see("1 shell")
    t.type("echo o''ne")
    t.keys("Enter")
    t.see("one")
    for key, word in (("v", "two"), ("s", "three")):
        t.keys("C-Space", key)
        t.wait(lambda: len(names_seen(t)) == (2 if key == "v" else 3), "not divided")
        t.type(f"echo {word[0]}''{word[1:]}")
        t.keys("Enter")
        t.see(word)
    a, b, c = names_seen(t)              # one at the left side, two at the right
    assert a[0] == b[0] == 1 < c[0] and a[1] < b[1] == c[1], t.screen()
    t.see("\u256d\u2500 shell")
    t.keys("C-Space", "s")
    t.see("This half has two programs already")
    t.keys("C-Space", "v")
    t.see("This half has two programs already")
    t.keys("C-Space", "Left")
    t.keys("C-Space", "v")
    t.see("can be divided only the other way, with s")
    t.keys("C-Space", "s")
    t.wait(lambda: len(names_seen(t)) == 4, "not four")
    t.type("echo f''our")
    t.keys("Enter")
    t.see("four")
    t.see("\u256f\u2570")
    t.see("1 shell\u00b7shell\u00b7shell\u00b7shell")
    for key in "sv":
        t.keys("C-Space", key)
        t.see("There are 4 programs on this tab")
    def where():
        return next(r[0] for r in do_list(t) if r[4] == "*")
    assert where() == "1.2"
    for key, to in (("Right", "1.4"), ("Up", "1.3"), ("Left", "1.1"), ("Left", "1.1"), ("Down", "1.2"), ("o", "1.3"), ("o", "1.4"), ("o", "1.1")):
        t.keys("C-Space", key)
        t.wait(lambda: where() == to, f"{key} does not go to {to}")
    was = names_seen(t)
    t.keys("C-Space", ">")               # the line between the halves
    t.wait(lambda: names_seen(t)[1][1] > was[1][1], "not wider")
    t.keys("Escape")
    t.gone("z zoom")
    was = names_seen(t)
    t.keys("C-Space", "+")               # the one in this half only
    t.wait(lambda: names_seen(t) != was, "not higher")
    t.keys("Escape")
    t.gone("z zoom")
    left = [n for n in names_seen(t) if n[1] < 20]
    right = [n for n in names_seen(t) if n[1] >= 20]
    assert left[1][0] > right[1][0], t.screen()
    y, x, _ = right[1]                   # and with the mouse
    t.type(f"\x1b[<0;{x + 20};{y + 1}M\x1b[<32;{x + 20};{y - 4}M\x1b[<0;{x + 20};{y - 4}m")
    t.wait(lambda: (y - 5, x, "shell") in names_seen(t), "the line did not move")
    assert where() == "1.4"
    t.keys("C-Space", "z")
    t.gone("one")
    t.see("three") if "three" in t.screen() else t.see("two")
    t.keys("C-Space", "z")
    t.see("one")
    for w, h in ((60, 20), (40, 10), (30, 8), (120, 10), (200, 50), (140, 40)):
        t.tmux("resize-window", "-t", "t", "-x", str(w), "-y", str(h))
        time.sleep(0.15)
    t.wait(lambda: len(names_seen(t)) == 4, "not four")
    y, x, _ = names_seen(t)[0]
    row = lambda: t.screen().split("\n")[y]
    click(t, x, y)                       # the first one
    t.wait(lambda: "\u00d7" in row()[x:x + 20], "no cross")
    click(t, row().index("\u00d7"), y)
    t.see("Close shell?")
    t.type("y")
    t.wait(lambda: len(names_seen(t)) == 3, "not closed")
    assert "one" not in t.screen() and "four" in t.screen()
    t.keys("C-Space", "Right")
    t.type("exit\n")
    t.wait(lambda: len(names_seen(t)) == 2, "not two")
    t.type("exit\n")
    t.wait(lambda: not names_seen(t), "not one")
    t.see("four")
    t.see("1 shell \u00d7")


def do_list(t):
    return [r.split("\t") for r in do(t, "list")[1].splitlines()]


def test_each_tab_has_its_own_parts(t):
    t.window()
    t.start(w=140, h=36)
    t.see("$")
    t.keys("C-Space", "v")
    t.see("1 shell\u00b7shell")
    t.keys("C-Space", "$")
    t.see("2 shell \u00d7")
    t.wait(lambda: not names_seen(t), "divided")
    t.see("PROGRAMS")
    t.keys("C-Space", "s")
    t.see("2 shell\u00b7shell")
    a, b = names_seen(t)
    assert a[0] < b[0] and a[1] == b[1], t.screen()
    x = at(t, "\u251c\u25be PROGRAMS")[0]
    rows = [r[x:].strip() for r in t.screen().split("\n")]
    begin = next(i for i, r in enumerate(rows) if "PROGRAMS" in r)
    listed = [r.strip("\u2502").split() for r in rows[begin + 1:rows.index("\u2570" + "\u2500" * 25 + "\u256f")]]
    assert [r[0] for r in listed if r] == ["1", "shell", "2", "shell"], listed
    t.keys("C-Space", "p")
    t.wait(lambda: len(names_seen(t)) == 2 and names_seen(t)[0][0] == names_seen(t)[1][0], "not the first tab")
    t.see("PROGRAMS")
    a, b = names_seen(t)
    assert a[0] == b[0] and a[1] < b[1], t.screen()
    assert [r[0] for r in do_list(t)] == ["1.1", "1.2", "2.1", "2.2"]
    t.keys("C-Space", "w")
    t.see("Esc back")
    t.see("1 shell \u00b7 shell \u00d7")
    t.see("2 shell \u00b7 shell \u00d7")
    t.keys("2")
    t.gone("Esc back")
    t.see("PROGRAMS")
    x, _ = at(t, "\u00d7")
    click(t, x, 0)                       # the cross of the tab closes all of it
    t.see("Close shell and all 2 programs there?")
    t.type("y")
    t.wait(lambda: [r[0] for r in do_list(t)] == ["1.1", "1.2"], "not closed")


def test_turn_a_tab(t):
    t.window()
    t.start(w=140, h=36)
    t.see("$")
    t.keys("C-Space", "M")
    t.see("There is only one program on this tab")
    do(t, "name", ".", "one")
    for key, name in (("v", "two"), ("s", "three")):
        n = len(do_list(t))
        t.keys("C-Space", key)
        t.wait(lambda: len(do_list(t)) == n + 1, "no shell")
        do(t, "name", ".", name)
        if name == "two":
            t.wait(lambda: [n[2] for n in names_seen(t)] == ["one", "two"], "not two")
            t.type("echo st''ays; stty size\n")
            t.see("stays")
            t.keys("C-Space", "M")           # from columns to rows
            t.wait(lambda: len(names_seen(t)) == 2 and names_seen(t)[1][0] > 1, "not turned")
            a, b = names_seen(t)
            assert (a[2], b[2]) == ("one", "two") and a[1] == b[1], t.screen()
            t.see("PROGRAMS")                # the panel has room at the side again
            t.see("stays")
            t.type("echo wi''dth-$(tput cols)\n")   # and it knows its new size
            t.see(f"width-{t.screen().split(chr(10))[b[0] + 1].index(2 * chr(0x2502)) - 1}")
            t.keys("C-Space", "M")
            t.wait(lambda: len(names_seen(t)) == 2 and names_seen(t)[1][0] == 1, "not turned back")
    t.wait(lambda: [n[2] for n in names_seen(t)] == ["one", "two", "three"], "not three")
    was = names_seen(t)
    assert was[0][0] == was[1][0] < was[2][0], t.screen()
    t.keys("C-Space", "z")
    t.wait(lambda: not names_seen(t), "not alone")
    t.keys("C-Space", "M")                   # the two of the right half are now side by side below
    t.wait(lambda: len(names_seen(t)) == 3, "not three")
    a, b, c = names_seen(t)
    assert [a[2], b[2], c[2]] == ["one", "two", "three"] and a[0] < b[0] == c[0] and b[1] < c[1], t.screen()
    assert next(r[1] for r in do_list(t) if r[4] == "*") == "three"
    t.keys("C-Space", "M")
    t.wait(lambda: names_seen(t) == was, "not as it was")
    do(t, "close", "three")
    t.tmux("resize-window", "-t", "t", "-x", "140", "-y", "10")
    t.wait(lambda: len(t.screen().split("\n")) <= 11 and len(names_seen(t)) == 2, "not small")
    t.keys("C-Space", "M")
    t.see("The window is too low for that")


def test_program_to_another_tab(t):
    t.window()
    t.start(w=140, h=36)
    t.see("$")
    t.keys("C-Space", "b")
    t.see("There is no other tab")
    t.type("echo o''ne\n")
    do(t, "run", "dctop")
    t.see("2 dctop \u00d7")
    t.keys("C-Space", "b")               # beside the one that was used before
    t.see("1 shell\u00b7dctop \u00d7")
    t.see("one")
    assert [n[2] for n in names_seen(t)] == ["shell", "dctop"]
    t.see("dctop <>")                    # it forgets the keys that came before it was ready
    t.type("k")
    t.see("key k")
    t.keys("C-Space", "b")               # and back
    t.see("2 dctop \u00d7")
    t.gone("one")
    t.keys("C-Space", "b")
    t.see("1 shell\u00b7dctop \u00d7")
    t.see("one")
    for i in range(2):
        assert do(t, "split" if i else "beside")[0] == (0 if i else 1)
    t.keys("C-Space", "$")
    t.see("2 shell \u00d7")
    t.keys("C-Space", "b")
    t.wait(lambda: len(do_list(t)) == 4 and len(names_seen(t)) == 4, "not four")
    t.keys("C-Space", "$")
    t.see("2 shell \u00d7")
    t.keys("C-Space", "b")
    t.see("There are 4 programs on")


def first_row(t):
    return t.screen().split("\n")[0]


def programs(t, n):
    """n tabs, each with a program of its own name: p1, p2 ..."""
    for i in range(1, n + 1):
        t.program(f"p{i}")
        assert do(t, "run", f"p{i}")[0] == 0
        t.see(f"{i + 1} p{i} \u00d7")


def order(t):
    """The names on the tabs, in their order: ["shell", "p1+p2"]"""
    out = {}
    for r in do_list(t):
        out.setdefault(r[0].split(".")[0], []).append(r[1])
    return ["+".join(v) for v in out.values()]


def ordered(t, *names):
    t.wait(lambda: order(t) == list(names), f"not {names}, but {order(t)}")


def test_move_with_the_keys(t):
    t.window()
    t.start(w=150, h=40)
    t.see("1 shell")
    programs(t, 3)
    t.keys("C-Space", "m")
    t.see("MOVE")
    t.see("Esc undo")
    t.keys("Left")
    t.see("It is alone on its tab")
    t.type("7")
    t.see("There is no tab 7")
    t.type("n")
    t.see("It has a tab of its own already")
    t.type(">")
    t.see("It is the last one already")
    t.type("<")
    ordered(t, "shell", "p1", "p3", "p2")
    t.type("<<<")
    ordered(t, "p3", "shell", "p1", "p2")
    t.see("It is the first one already")
    t.type("3")                          # beside p1, on its tab
    ordered(t, "shell", "p1+p3", "p2")
    assert [n[2] for n in names_seen(t)] == ["p1", "p3"], t.screen()
    t.keys("Left")
    ordered(t, "shell", "p3+p1", "p2")
    assert [n[2] for n in names_seen(t)] == ["p3", "p1"], t.screen()
    t.keys("Up")
    t.see("Nothing is there")
    t.type("M")                          # one above the other
    t.wait(lambda: names_seen(t)[0][0] < names_seen(t)[1][0], "not turned")
    t.keys("Down")
    ordered(t, "shell", "p1+p3", "p2")
    t.type("o")                          # the other one of them
    t.type("n")
    ordered(t, "shell", "p3", "p1", "p2")
    t.keys("Enter")
    t.gone("MOVE")
    t.see("3 p1 \u00d7")
    t.type("k")                          # and it has the keys
    t.see("key k")
    t.keys("C-Space", "m")
    t.see("MOVE")
    t.type("1<")
    t.see("1 shell\u00b7p1")
    ordered(t, "shell+p1", "p3", "p2")
    t.keys("Escape")                     # all is as it was
    t.gone("MOVE")
    ordered(t, "shell", "p3", "p1", "p2")
    t.see("3 p1 \u00d7")
    t.keys("C-Space", "m")
    t.see("MOVE")
    assert do(t, "run", "dctop")[0] == 1
    do(t, "close", "2")
    t.type("z")                          # is for nothing here
    t.keys("Enter")
    t.gone("MOVE")
    assert do(t, "close", "2")[0] == 0
    ordered(t, "shell", "p1", "p2")


def test_move_keeps_the_places(t):
    """Only the programs change places, and a wide one takes the place of the left one."""
    t.window()
    t.start(w=150, h=40)
    t.see("1 shell")
    programs(t, 3)
    t.keys("C-Space", "2")
    t.see("2 p1 \u00d7")
    assert do(t, "split", "p2")[0] == 0   # below p1
    t.wait(lambda: len(names_seen(t)) == 2, "not two")
    assert do(t, "beside", "p3")[0] == 0  # and beside p2
    t.wait(lambda: [n[2] for n in names_seen(t)] == ["p1", "p2", "p3"], "not three")
    places = lambda: [n[:2] for n in names_seen(t)]
    def moved(key, *want):
        t.keys(key)
        t.wait(lambda: [n[2] for n in names_seen(t)] == list(want), f"{key}: not {want}")
        assert places() == was, t.screen()
    even = places()
    for line in ("", "<", ">"):          # the line below is in the middle, at the left and at the right
        if line:
            t.keys("C-Space", *[line] * (6 if line == "<" else 12), "Escape")
            t.wait(lambda: (places()[2][1] < even[2][1] - 5) if line == "<" else (places()[2][1] > even[2][1] + 5), "the line did not move")
            time.sleep(.3)
        was = places()
        for i in range(3):               # p1 has the keys
            if "p1 \u00d7" not in t.screen().split("\n")[was[0][0]]:
                t.keys("C-Space", "o")
                time.sleep(.2)
        t.keys("C-Space", "m")
        t.see("MOVE")
        moved("Down", "p2", "p1", "p3")
        moved("Up", "p1", "p2", "p3")
        moved("Down", "p2", "p1", "p3")
        moved("Right", "p3", "p2", "p1") # those on the way go back to their places
        moved("Left", "p2", "p1", "p3")
        moved("Right", "p3", "p2", "p1")
        moved("Up", "p1", "p2", "p3")
        moved("Down", "p2", "p1", "p3")
        t.type("o")                      # another one is moved from where they are now
        moved("Up", "p3", "p1", "p2")
        t.keys("Escape")                 # all is as it was
        t.gone("MOVE")
        t.wait(lambda: [n[2] for n in names_seen(t)] == ["p1", "p2", "p3"], "not undone")
        # The arrows go from one to another by the same rule.
        for key, to in (("Down", "p2"), ("Right", "p3"), ("Up", "p1"), ("Down", "p2"), ("Up", "p1"), ("Down", "p2")):
            t.keys("C-Space", key)
            t.see(f"{to} \u00d7 \u2500")
    t.keys("C-Space", "Up")
    t.see("p1 \u00d7 \u2500")
    t.keys("C-Space", "m")
    t.see("MOVE")
    was = places()
    moved("Down", "p2", "p1", "p3")
    moved("Right", "p3", "p2", "p1")
    t.keys("Enter")
    t.gone("MOVE")
    t.wait(lambda: [n[2] for n in names_seen(t)] == ["p3", "p2", "p1"], "not kept")
    t.keys("C-Space", "m")               # a new beginning
    t.see("MOVE")
    moved("Left", "p3", "p1", "p2")
    moved("Up", "p1", "p2", "p3")
    t.keys("Enter")
    t.gone("MOVE")
    t.keys("C-Space", "M")               # a long one at the left of two
    t.wait(lambda: len({x for y, x, n in names_seen(t)}) == 2 and names_seen(t)[0][0] == names_seen(t)[1][0], "not turned")
    for key, to in (("Left", "p1"), ("Right", "p2"), ("Down", "p3"), ("Left", "p1"), ("Right", "p2")):
        t.keys("C-Space", key)
        t.see(f"{to} \u00d7 \u2500")


def test_from_a_wide_one_below_two(t):
    t.window()
    t.start(w=150, h=40)
    t.see("1 shell")
    programs(t, 3)
    t.keys("C-Space", "2")
    t.see("2 p1 \u00d7")
    assert do(t, "split", "p3")[0] == 0   # below p1
    t.wait(lambda: len(names_seen(t)) == 2, "not two")
    t.keys("C-Space", "Up")
    t.see("p1 \u00d7 \u2500")
    assert do(t, "beside", "p2")[0] == 0  # and beside p1
    seen = lambda: [n[2] for n in names_seen(t)]
    t.wait(lambda: seen() == ["p1", "p2", "p3"], "not three")
    def go(*steps):
        for key, to in steps:
            t.keys("C-Space", key)
            t.see(f"{to} \u00d7 \u2500")
    even = names_seen(t)[1][1]
    for line in ("", "<", ">"):          # the line above is in the middle, at the left and at the right
        go(("Left", "p1"))
        if line:
            t.keys("C-Space", *[line] * (6 if line == "<" else 12), "Escape")
            t.wait(lambda: (even - names_seen(t)[1][1]) * (1 if line == "<" else -1) > 5, "the line did not move")
            time.sleep(.3)
        go(("Down", "p3"), ("Up", "p1"), ("Right", "p2"), ("Down", "p3"), ("Up", "p1"), ("Down", "p3"))
        was = [n[:2] for n in names_seen(t)]
        t.keys("C-Space", "m")
        t.see("MOVE")
        for key, want in (("Up", ["p3", "p2", "p1"]), ("Down", ["p1", "p2", "p3"]), ("Up", ["p3", "p2", "p1"]), ("Right", ["p1", "p3", "p2"])):
            t.keys(key)
            t.wait(lambda: seen() == want, f"{key}: not {want}")
            assert [n[:2] for n in names_seen(t)] == was, t.screen()
        t.keys("Escape")
        t.gone("MOVE")
        t.wait(lambda: seen() == ["p1", "p2", "p3"], "not undone")
        go(("Up", "p1"))
    t.keys("C-Space", "M")               # a high one at the right of two
    t.wait(lambda: len({x for y, x, n in names_seen(t)}) == 2, "not turned")
    go(("Right", "p3"), ("Left", "p1"), ("Down", "p2"), ("Right", "p3"), ("Left", "p1"))


def test_move_among_four(t):
    t.window()
    t.start(w=150, h=40)
    t.see("1 shell")
    programs(t, 4)
    for i in range(3):
        t.keys("C-Space", "m")
        t.see("MOVE")
        t.type("2" if i else "5")
        t.keys("Enter")
        t.gone("MOVE")
        t.keys("C-Space", "3")
    t.keys("C-Space", "2")
    t.keys("C-Space", "m")
    t.see("MOVE")
    was = set(sum((n.split("+") for n in order(t)), []))
    for key in ("Left", "Up", "Right", "Down", "Left", "Up"):
        t.keys(key)
    assert set(sum((n.split("+") for n in order(t)), [])) == was == {"shell", "p1", "p2", "p3", "p4"}
    t.keys("Escape")
    t.gone("MOVE")
    for w, h in ((40, 10), (60, 14)):    # only one of them is seen
        t.tmux("resize-window", "-t", "t", "-x", str(w), "-y", str(h))
        t.keys("C-Space", "m")
        t.see("MOVE")
        t.keys("Left", "Right")
        t.keys("Escape")
        t.gone("MOVE")


def drag(t, a, b, up=True):
    t.type(f"\x1b[<0;{a[0] + 1};{a[1] + 1}M")
    t.type(f"\x1b[<32;{b[0] + 1};{b[1] + 1}M")
    if up:
        t.type(f"\x1b[<0;{b[0] + 1};{b[1] + 1}m")


def test_move_with_the_mouse(t):
    t.window()
    t.start(w=150, h=40)
    t.see("1 shell")
    programs(t, 3)
    x = lambda text: first_row(t).index(text)
    drag(t, (x("p3"), 0), (x("p1"), 0))  # a tab
    ordered(t, "shell", "p3", "p1", "p2")
    t.see("2 p3 \u00d7  3 p1  4 p2")                  # the order is told before it is drawn
    drag(t, (x("p3"), 0), (120, 0), up=False)
    ordered(t, "shell", "p1", "p2", "p3")
    t.see("The tab goes with the mouse")
    t.type("\x1b[<32;1;1M\x1b[<0;1;1m")
    ordered(t, "p3", "shell", "p1", "p2")
    t.gone("The tab goes with the mouse")
    t.keys("C-Space", "m")
    t.type("3")
    t.keys("Enter")
    ordered(t, "shell", "p1+p3", "p2")
    names = lambda: {n[2]: (n[1], n[0]) for n in names_seen(t)}
    t.wait(lambda: len(names()) == 2, "not two")
    drag(t, names()["p3"], (10, 20), up=False)
    t.see("Release: p3 and p1 change places")
    t.type("\x1b[<0;11;21m")
    ordered(t, "shell", "p3+p1", "p2")
    t.wait(lambda: names()["p3"] < names()["p1"], "not drawn")
    drag(t, names()["p1"], (60, 39), up=False)
    t.see("Take p1 onto another program")
    t.keys("Escape")                     # lets go
    t.gone("Take p1")
    t.type("\x1b[<0;11;21m")
    ordered(t, "shell", "p3+p1", "p2")
    drag(t, names()["p1"], (x("p2"), 0), up=False)
    t.see("Release: to tab 3, p2")
    t.type(f"\x1b[<0;{x('p2') + 1};1m")
    ordered(t, "shell", "p3", "p2+p1")
    t.wait(lambda: "p2" in names(), "not drawn")
    drag(t, names()["p2"], (90, 0), up=False)
    t.see("Release: to a tab of its own")
    t.see("new tab")
    t.type("\x1b[<0;91;1m")
    ordered(t, "shell", "p3", "p1", "p2")
    t.type("k")
    t.see("key k")
    drag(t, (x("p2"), 0), (x("p1"), 0), up=False)
    do(t, "close", ".")                  # it goes away from the hand
    t.type("\x1b[<32;3;1M\x1b[<0;3;1m")
    ordered(t, "shell", "p3", "p1")


def group(t, tab, name=None):
    assert do(t, "group", str(tab), *([name] if name else []))[0] == 0


def test_groups(t):
    t.window()
    t.start(w=150, h=40)
    t.see("1 shell")
    programs(t, 4)
    t.keys("C-Space", "g")
    t.see("Name of a new group of tabs:")
    t.see("A group is for many tabs. Ctrl+Space r names only this one")
    t.type("lantern\n")
    t.see("\u258clantern 5 p4 \u00d7")
    t.keys("C-Space", "2")
    t.keys("C-Space", "g")
    t.see("Group of tabs (lantern, or a new one):")
    t.type("LANTERN\n")
    t.see("\u258clantern 4 p4  5 p1 \u00d7")
    ordered(t, "shell", "p2", "p3", "p4", "p1")
    group(t, 2, "server")
    t.see("\u258cserver 2 p2  3 p3 \u258clantern 4 p4")
    assert "\u258c4 p4" in t.screen(), t.screen()   # on the panel too
    t.program("p5")                      # a new one comes to the group that is in use
    do(t, "run", "p5")
    t.see("4 p4  5 p1  6 p5 \u00d7")
    group(t, 3, "lantern")
    ordered(t, "shell", "p2", "p4", "p1", "p5", "p3")
    t.keys("C-Space", "G")               # the chosen one is still there
    t.see("\u258clantern 4  5 p5 \u00d7")
    assert "p4" not in first_row(t)
    t.keys("C-Space", "n")               # goes over the others
    t.see("1 shell \u00d7")
    t.wait(lambda: first_row(t).split("~")[0].rstrip().endswith("\u258clantern 4"), "not folded")
    t.keys("C-Space", "p")
    t.see("2 p2 \u00d7")
    t.keys("C-Space", "4")
    t.see("4 p1 \u00d7")
    x = first_row(t).index("lantern")
    click(t, x, 0)
    t.see("\u258clantern 3 p4  4 p1 \u00d7  5 p5  6 p3")
    click(t, x, 0)
    t.see("\u258clantern 4  4 p1")
    t.keys("C-Space", ":")
    t.type("group another name")
    t.see("Group: another name")
    t.keys("Enter")
    t.see("New name of the group: lantern")
    t.keys("C-u")
    t.type("server\n")
    t.see("There is a group server already")
    t.keys("C-Space", "g")
    t.see("Group of tabs (")
    t.keys("C-u", "Enter")               # out of it
    ordered(t, "shell", "p2", "p4", "p5", "p3", "p1")
    t.see("\u258clantern 3  6 p1 \u00d7")
    t.keys("C-Space", "G")
    t.see("This tab is in no group")
    for i in range(3, 9):
        assert do(t, "group", "1", f"g{i}")[0] == 0   # the one before is not there any more
    t.wait(lambda: "g3" not in first_row(t) and "g8" in first_row(t), "not the last one alone")
    group(t, 1)
    group(t, 2)
    t.gone("server")


def one_space(s):
    return re.sub(" +", " ", s)


def test_moving_in_groups(t):
    t.window()
    t.start(w=150, h=40)
    t.see("1 shell")
    programs(t, 5)
    for tab, name in ((2, "a"), (3, "a"), (4, "b"), (5, "b")):
        group(t, tab, name)
    t.wait(lambda: "1 shell \u258ca 2 p1 3 p2 \u258cb 4 p3 5 p4 6 p5 \u00d7" in one_space(first_row(t)), "not in that order")
    t.keys("C-Space", "m")
    t.see("MOVE")
    for key, want in (("<", "\u258cb 4 p3 5 p4 6 p5"), ("<", "\u258cb 4 p3 5 p5 \u00d7 6 p4"), ("<", "\u258cb 4 p5 \u00d7 5 p3"),
                      ("<", "3 p2 4 p5 \u00d7 \u258cb 5 p3"), ("<", "\u258ca 2 p1 3 p2 4 p5 \u00d7 \u258cb"),
                      ("}", "1 shell \u258cb 2 p3 3 p4 \u258ca 4 p1 5 p2 6 p5 \u00d7"), ("{", "\u258ca 2 p1 3 p2 4 p5 \u00d7 \u258cb"),
                      ("{", " files \u258ca 1 p1 2 p2 3 p5 \u00d7 4 shell \u258cb")):
        t.type(key)
        t.wait(lambda: want in one_space(first_row(t)), f"{key} does not make {want}")
    t.keys("Escape")
    t.wait(lambda: "1 shell \u258ca 2 p1 3 p2 \u258cb 4 p3 5 p4 6 p5 \u00d7" in one_space(first_row(t)), "not in that order")
    t.keys("C-Space", "4")
    t.keys("C-Space", "G")               # over one that is folded
    t.keys("C-Space", "6")
    t.wait(lambda: "\u258cb 2 6 p5 \u00d7" in one_space(first_row(t)), "not in that order")
    t.keys("C-Space", "m")
    t.type("<")
    t.wait(lambda: "3 p2 4 p5 \u00d7 \u258cb 2" in one_space(first_row(t)), "not in that order")
    t.keys("Enter")
    t.gone("MOVE")
    x = first_row(t).index("p5")
    drag(t, (x, 0), (first_row(t).index("shell"), 0))    # through the other group
    t.wait(lambda: " files 1 p5 \u00d7 2 shell \u258ca 3 p1" in one_space(first_row(t)), "not in that order")


def test_order_at_a_glance(t):
    t.window()
    t.start(w=150, h=40)
    t.see("1 shell")
    programs(t, 4)
    group(t, 2, "lantern")
    group(t, 3, "lantern")
    t.keys("C-Space", "w")
    t.see("Esc back")
    assert t.screen().count("\u258clantern") == 2, t.screen()
    t.keys("Home")
    t.keys("g")                          # a question comes over it
    t.see("Group of tabs (lantern, or a new one):")
    t.see("5 p4 \u00d7")
    t.type("lantern\n")
    ordered(t, "p1", "p2", "shell", "p3", "p4")
    t.wait(lambda: t.screen().count("\u258clantern") == 3, "not in the group")
    t.keys("r")
    t.see("Name of the tab:")
    t.type("logs\n")
    t.see("3 logs \u00d7")
    t.type("<")
    ordered(t, "p1", "logs", "p2", "p3", "p4")
    t.see("Esc back")
    t.type("m")
    t.see("MOVE")
    t.type("5")                          # to the tab of p4
    ordered(t, "p1", "p2", "p3", "p4+logs")
    t.see("4 p4 \u00b7 logs \u00d7")
    t.keys("Left")
    ordered(t, "p1", "p2", "p3", "logs+p4")
    t.keys("Escape")
    ordered(t, "p1", "logs", "p2", "p3", "p4")
    t.see("Esc back")
    t.type("M4")
    ordered(t, "p1", "p2", "p3+logs", "p4")
    t.keys("Enter")
    t.see("Esc back")
    drag(t, [c + d for c, d in zip(at(t, "4 p4"), (3, 5))], [c + d for c, d in zip(at(t, "1 p1"), (3, 5))], up=False)
    t.see("Release: to the place of tab 1, in the group lantern")
    x, y = at(t, "1 p1")
    t.type(f"\x1b[<0;{x + 4};{y + 6}m")
    ordered(t, "p4", "p1", "p2", "p3+logs")
    t.wait(lambda: t.screen().count("\u258clantern") == 3, "not in the group")
    t.keys("Escape")
    t.gone("Esc back")
    t.see("1 p4 \u00d7")                 # the keys are where they were
    t.type("k")
    t.see("key k")
    t.keys("C-Space", "w")
    t.see("Esc back")
    for w, h in ((40, 10), (60, 14), (200, 50)):
        t.tmux("resize-window", "-t", "t", "-x", str(w), "-y", str(h))
        t.type("M")
        t.see("MOVE")
        t.keys("Left", "Down", "Enter")
        t.gone("MOVE")
        t.type("><")


def test_groups_in_a_layout(t):
    t.window()
    t.start(w=150, h=40)
    t.see("1 shell")
    for name in ("dctop", "dcedit"):
        do(t, "run", name)
        t.see(f"{name} \u00d7")
    group(t, 1, "home base")
    group(t, 2, "work")
    group(t, 3, "work")
    t.keys("C-Space", "1")
    t.keys("C-Space", "G")
    t.see("\u258chome base 1  1 shell")
    row = first_row(t).split("~")[0]
    t.keys("C-Space", ":")
    t.type("save layout")
    t.see("Save the layout")
    t.keys("Enter")
    t.see("Name of the layout:")
    t.type("two\n")
    t.see("Saved.")
    with open(t.home + "/.config/dcos/layouts/two") as f:
        text = f.read()
    assert "\ntab = 1\ngroup = home base\ncolor = 1\nfolded = yes\n" in text and text.count("group = work\ncolor = 2\n") == 2, text
    t.keys("C-Space", "q")
    t.see("Quit, and")
    t.type("y")
    t.see("code 0 done")
    t.tmux("kill-server")
    t.start("@two", w=150, h=40, boot=False)
    t.see("Layout two")
    t.wait(lambda: first_row(t).split("~")[0] == row, f"not {row}")


def test_groups_without_room_and_colors(t):
    for args in ("--ascii", "--colors 0", "--colors 16"):
        t.window("borders = bar\n")
        t.start(args + " --temp", w=70, h=20, boot="ascii" in args)   # only the first time
        t.see("1 shell")
        t.keys("C-Space", "v")
        both = "1 shell,shell" if "ascii" in args else "1 shell\u00b7shell"
        t.see(both)
        for name in ("\u00e4\u00e4kk\u00f6set ja pitk\u00e4 nimi", "x"):
            t.keys("C-Space", "g")
            t.see("roup")
            t.keys("C-u")
            t.type(name + "\n")
            t.wait(lambda: name[:4] in first_row(t), "no name")
        t.see(("|" if "ascii" in args else "\u258c") + "x " + both)
        t.keys("C-Space", "m")
        t.see("MOVE")
        t.keys("Left", "Up", "Enter")
        t.gone("MOVE")
        t.tmux("kill-server")


def test_name_of_a_divided_tab(t):
    t.window()
    t.start(w=140, h=36)
    t.see("$")
    t.keys("C-Space", "r")
    t.see("Name of the tab:")
    t.type("code\n")
    t.see("1 code \u00d7")
    t.keys("C-Space", "v")
    t.see("1 code \u00d7")
    assert do(t, "name", ".", "server")[0] == 0
    t.wait(lambda: [n[2] for n in names_seen(t)] == ["shell", "server"], "no name")
    assert [r[:2] for r in do_list(t)] == [["1.1", "shell"], ["1.2", "server"]]
    t.see("1 code \u00d7")
    for to in ("server", "1.2", "code", "1", "."):
        assert do(t, "send", to, f"echo to-$((1+1))-{to}")[0] == 0
        t.see(f"to-2-{to}")
    text = do(t, "read", "1.2")[1]
    assert all(f"to-2-{to}" in text for to in ("server", "1.2", "code", "1", ".")), text
    for to in ("1.3", "2", "1.0", "0", "1.1.1", "1."):
        assert "there is no tab" in do(t, "read", to)[2], to
    assert do(t, "name", ".", "1.2")[0] == 2
    assert do(t, "close", "1.1")[0] == 0
    t.see("1 code \u00d7")
    assert [r[:2] for r in do_list(t)] == [["1", "server"]]


def test_layout_with_divided_tabs(t):
    t.window()
    t.start(w=140, h=36)
    t.see("$")
    for key in "vs$s":
        n = len(do_list(t))
        t.keys("C-Space", key)
        t.wait(lambda: len(do_list(t)) == n + 1, "no shell")
    t.keys("C-Space", "r")
    t.see("Name of the tab:")
    t.type("logs\n")
    t.see("2 logs")
    t.keys("C-Space", "1")
    t.keys("C-Space", ">")
    t.see("z zoom")
    t.keys("Escape")
    t.gone("z zoom")
    places = names_seen(t)
    assert len(places) == 3
    t.keys("C-Space", ":")
    t.type("save layout")
    t.see("Save the layout")
    t.keys("Enter")
    t.see("Name of the layout:")
    t.type("big\n")
    t.see("Saved.")
    with open(t.home + "/.config/dcos/layouts/big") as f:
        text = f.read()
    assert "\ntab = 1 | (2 / 3)\nsizes = 55 50 50\n" in text and "\ntab = 4 / 5\nsizes = 50 50 50\nnamed = logs\n" in text, text
    assert "show = 3" in text, text
    t.keys("C-Space", "b")               # it is put in order again, and nothing is started twice
    t.see("3 logs")
    t.keys("C-Space", ":")
    t.type("big")
    t.wait(lambda: re.search(r"\u2502 +big .*layout", t.screen()), "not found")
    t.keys("Enter")
    t.see("Layout big")
    t.wait(lambda: names_seen(t) == places, "not as it was")
    assert [r[0] for r in do_list(t)] == ["1.1", "1.2", "1.3", "2.1", "2.2"]
    t.keys("C-Space", "q")
    t.see("Quit, and")
    t.type("y")
    t.see("code 0 done")
    t.tmux("kill-server")
    t.start("@big", w=140, h=36, boot=False)
    t.see("Layout big")
    t.see("2 logs")
    t.wait(lambda: names_seen(t) == places, "not as it was")


def test_strange_tabs_in_a_layout(t):
    many = "".join(f"tab = {i}\n" for i in range(50))
    t.file(".config/dcos/layouts/a", f"folder = {t.dir}\n" + "program = shell\n" * 4 + "called = last\n"
           "tab = 1 | 1 / (9 | -3 | 2 | (((\ntab = \ntab = 99999999999999999999 | 3\nsizes = 0 500 x\n" + many + "show = 77\n", t.home)
    t.start("@a", w=140)
    t.see("Layout a")
    t.wait(lambda: len(do_list(t)) == 4, "not all")
    assert "last" in [r[1] for r in do_list(t)]


def test_old_layout_with_two_programs(t):
    for line, at_side in (("upper = 30\n", False), ("upper = 60\nleft = 30\n", True)):
        t.file(".config/dcos/layouts/old", f"folder = {t.dir}\nsplit = 40\n{line}\nprogram = dctop\n\nprogram = shell\n"
               "\nprogram = dcedit\n\nshow = 1 3\nkeys = lower\n", t.home)
        t.start("--temp @old", w=140, h=36, boot=not at_side)
        t.see("Layout old")
        t.see("1 dctop\u00b7dcedit")
        t.see("2 shell")
        t.wait(lambda: len(names_seen(t)) == 2, "not two")
        a, b = names_seen(t)
        assert (a[2], b[2]) == ("dctop", "dcedit") and (a[0] == b[0]) == at_side, t.screen()
        t.tmux("kill-server")


def test_keys_go_to_the_new_part(t):
    t.start()
    for n, key in enumerate("sv", 1):
        t.keys("C-Space", "$")
        t.see(f"{n} shell \u00d7")
        t.keys("C-Space", key)
        t.see(f"{n} shell\u00b7shell")
        t.type(f"echo in''to_{key}")
        t.keys("Enter")
        t.wait(lambda: re.search(f"\u2502 ?into_{key}", t.screen()), "not there")


def test_two_programs_with_the_mouse(t):
    with_top(t)
    t.keys("C-Space", "s")
    t.see("size 13 71")
    click(t, 60, 5)
    t.type("m")
    t.see("key m")
    t.type("\x1b[<0;71;16M\x1b[<32;61;12M\x1b[<0;61;12m") # drag the name of the lower one
    t.see("size 9 71")
    click(t, 60, 20)
    t.type("echo lo''wer")
    t.keys("Enter")
    t.see("\u2502lower")


def test_line_between_two_programs(t):
    t.window("borders = line\n")
    t.start(h=40)
    t.see("1 shell")
    t.keys("C-Space", "s")
    t.wait(lambda: sum(bool(re.match("\u2500 shell work (\u00d7 )?\u2500{70,}[\u2524\u252c]", r)) for r in t.screen().split("\n")) == 2, "no lines")


def test_side_by_side(t):
    with_top(t)
    t.keys("C-Space", "v")
    t.see("size 27 35")
    t.see("\u256d\u2500 shell work \u00d7 \u2500")
    t.see("\u251c\u2500 dctop \u2500")
    t.type("stty size")
    t.keys("Enter")
    t.see("27 34")                       # one column is beside the line
    t.keys("C-Space", "Left")
    t.type("k")
    t.see("key k")
    t.keys("C-Space", "+")
    t.see("size 27 39")
    t.see("z zoom")
    t.keys("Escape")
    t.gone("z zoom")
    t.keys("C-Space", "Right")
    t.type("echo ri''ght")
    t.keys("Enter")
    t.see("\u2502 right")
    x = [r for r in t.screen().split("\n") if "\u256d" in r][0].index("\u256d") + 1
    t.type(f"\x1b[<0;{x};9M\x1b[<32;{x - 10};9M\x1b[<0;{x - 10};9m")   # the line is dragged
    t.see("size 27 29")
    click(t, 55, 10)
    t.type("m")
    t.see("key m")
    t.keys("C-Space", "Tab")             # the preview takes the left one
    t.see("Enter open")
    t.type("0")
    t.gone("dctop <>")
    t.see("\u2502 right")
    t.keys("C-Space", "1")
    t.see("dctop <>")
    for w, h in ((60, 20), (40, 10), (30, 8), (200, 50), (120, 30)):
        t.tmux("resize-window", "-t", "t", "-x", str(w), "-y", str(h))
        time.sleep(0.15)
    t.see("size 27 29")
    click(t, names_seen(t)[1][1], 1, 1)  # the middle button on its name
    t.see("Close shell?")
    t.type("y")
    t.see("size 28 71")


def put_panel(t, *keys, end="Enter"):
    """With the arrows: Ctrl+Space i, them, and Enter."""
    t.keys("C-Space", "i")
    t.see(" PANEL ")
    t.keys(*keys, end)
    t.gone(" PANEL ")


def panel_line(t):
    """The line of a low or a high panel, or None."""
    return next((i for i, r in enumerate(t.screen().split("\n")) if re.match("\u256d?\u2500 CPU ", r)), None)


def test_panel_stays_with_two_side_by_side(t):
    t.window()
    t.start(h=40)
    t.see("PROGRAMS")
    t.keys("C-Space", "v")
    t.wait(lambda: len(names_seen(t)) == 2, "not two")
    row = t.screen().split("\n")[1]
    assert row.count("\u256d") == 3 and row[92:94] == "\u256e\u256d", row
    t.type("tput cols\n")
    t.wait(lambda: re.search("\u2502(4[45])\\s", t.screen()), "not the new width")
    t.type("\x1b[<0;94;20M\x1b[<32;34;20M\x1b[<0;34;20m")     # wider, but not over the programs
    t.wait(lambda: border(t) == 81, "not 40 columns for each program")
    t.tmux("resize-window", "-t", "t", "-x", "101", "-y", "40")   # no room: it does not go elsewhere
    t.gone("PROGRAMS")
    assert panel_line(t) is None, t.screen()
    t.tmux("resize-window", "-t", "t", "-x", "120", "-y", "40")
    t.see("PROGRAMS")
    t.keys("C-Space", "z")               # nor with one of them in the whole window
    t.wait(lambda: not names_seen(t), "not alone")
    t.see("PROGRAMS")
    t.keys("C-Space", "z")
    t.wait(lambda: len(names_seen(t)) == 2, "not two again")
    put_panel(t, "Down")
    t.wait(lambda: panel_line(t) == 36, "not low")
    t.type("exit\n")                     # and it is there on the other tabs too
    t.wait(lambda: not names_seen(t), "not one")
    assert panel_line(t) == 36 and "PROGRAMS" not in t.screen(), t.screen()
    assert re.search("^panel = low$", raw_config(t), re.M), raw_config(t)


def test_panel_goes_with_the_arrows(t):
    t.window()
    with_top_in_window(t)
    t.see("dctop <> 28 93")
    t.keys("C-Space", "i")
    t.see(" PANEL ")
    t.keys("Down")
    t.see("size 25 120")
    assert panel_line(t) == 26, t.screen()
    t.keys("Left")
    t.see("size 28 93")
    rows = t.screen().split("\n")
    assert rows[1].startswith("\u256d\u25be SYSTEM ") and rows[1][26:28] == "\u256ed", t.screen()
    assert rows[0].startswith(" 0 files ") and re.search(r"\d\d:\d\d$", rows[0].rstrip()), rows[0]
    t.keys("Up")
    t.see("size 25 120")
    rows = t.screen().split("\n")
    assert panel_line(t) == 1 and rows[3][0] == "\u2570" and rows[4].startswith("dctop <"), t.screen()
    t.keys("Up")                         # there already: away, and back
    t.see("size 28 120")
    t.see("shows it")
    assert "CPU" in t.screen().split("\n")[29] or panel_line(t) is None
    t.keys("Up")
    t.see("size 25 120")
    assert panel_line(t) == 1
    assert "panel = " not in raw_config(t)           # not before it is accepted
    t.keys("Escape")
    t.see("size 28 93")
    assert border(t) == 93 and "panel = " not in raw_config(t), t.screen()
    for key, name, say in (("Left", "left", "The panel is at the left side"), ("Up", "top", "The panel is above"), ("Up", "none", "No panel"),
                           ("Down", "low", "The panel is below"), ("Right", "right", "The panel is at the right side")):
        put_panel(t, key)
        t.see(say)
        assert f"panel = {name}\n" in raw_config(t)
    put_panel(t, "Left")
    t.type("\x1b[<0;27;20M\x1b[<32;35;20M\x1b[<0;35;20m")      # its border can be moved
    t.see("size 28 85")
    t.keys("C-Space", ">")
    t.see("size 28 82")
    t.type("<")
    t.see("size 28 85")
    x, y = at(t, "PROGRAMS")
    assert x < 34
    click(t, x, y)
    t.see("\u25b8 PROGRAMS")
    click(t, x, y)
    t.see("\u25be PROGRAMS")
    x, y = next((r.index(" 1 shell") + 3, i) for i, r in enumerate(t.screen().split("\n")) if i and " 1 shell" in r)
    click(t, x, y)
    t.see("$")
    t.tmux("resize-window", "-t", "t", "-x", "85", "-y", "30")
    t.gone("PROGRAMS")
    t.keys("C-Space", "i")
    t.keys("Right")
    t.see("no room for the panel there")
    t.keys("Down")
    t.wait(lambda: panel_line(t) == 26, "not low")
    t.keys("Escape")
    t.wait(lambda: panel_line(t) is None, "still low")


def test_panel_places_in_the_settings(t):
    for n, (text, seen) in enumerate((("panel = none\n", None), ("panel = low\n", 36), ("panel = top\n", 1), ("panel = side\n", "right"),
                                      ("panel = left\n", "left"), ("panel = Right\npanel_columns = low\n", "right"))):
        t.window(text)
        t.start("--temp", h=40, boot=not n)
        t.see("1 shell")
        t.keys("C-Space", "v")
        t.wait(lambda: len(names_seen(t)) == 2, "not two")
        s = t.screen()
        side = "PROGRAMS" in s and ("left" if at(t, "PROGRAMS")[0] < 30 else "right")
        assert (side or panel_line(t)) == seen and "not understood" not in s, text + s
        t.tmux("kill-server")


def test_panel_above_and_at_the_left(t):
    """With each kind of borders, and with the files always at the side."""
    t.file("a.txt", "inside\n")
    for n, how in enumerate(("frame", "line", "bar")):
        for place in ("top", "left"):    # there the clock is at the end of the tabs
            t.window(f"files = side\nborders = {how}\npanel = {place}\n")
            t.start("--temp", w=170, h=30, boot=not n and place == "top")
            t.see("a.txt  ")
            t.see("MEM")
            x, y = at(t, "a.txt  ")
            assert (x > 26) == (place == "left") and (y > 3) == (place == "top"), f"{how} {place} {x} {y}\n{t.screen()}"
            click(t, x, y)
            click(t, x, y)
            t.see("dcedit <")
            t.see("0 view")
            click(t, *at(t, "0 view"))   # the tabs are where they are seen to be
            t.see("inside")
            click(t, at(t, "1 dcedit")[0] + 2, 0)
            t.see("dcedit <")
            t.tmux("kill-server")
            t.window(f"borders = {how}\npanel = {place}\n")
            t.start("--temp", w=120, h=30, boot=False)
            t.see("$")
            t.type("stty size\n")
            high = 28 if place == "left" else 25
            t.see(f"{high} {93 if place == 'left' else 120}")
            t.type("clear; seq 100\n")
            # The line that seq writes: the command itself has a 100 too, before there is anything to scroll.
            t.wait(lambda: re.search("(^|\u2502)100 *$", t.screen(), re.M), "seq has not written")
            t.keys("C-Space", "PPage")
            t.see("lines back")          # not under the panel
            t.keys("f")                  # the prefix still waits
            t.see("a.txt  ")
            x, y = at(t, "a.txt  ")
            assert (x > 26) == (place == "left") and (y > 3) == (place == "top"), f"{how} {place} {x} {y}\n{t.screen()}"
            click(t, x, y)
            t.see("inside")
            t.tmux("kill-server")


def test_borders(t):
    t.window("panel = none\n")
    t.start(w=100, h=30)
    t.see("$")
    t.keys("C-Space", "v")
    t.wait(lambda: len(names_seen(t)) == 2, "not two")
    asked = []
    def size():
        asked.append(1)                  # not the answer before this one
        t.type(f"clear; echo {len(asked)}=$(stty size)=\n")
        found = lambda: re.search(rf"\b{len(asked)}=(\d+ \d+)=", t.screen())
        t.wait(found, "no size")
        return found()[1]
    corners = lambda: [sum(c in r for r in t.screen().split("\n")) for c in "\u256d\u256e\u2570\u256f"]
    assert corners() == [1, 1, 1, 1] and size() == "26 48", t.screen()
    row = t.screen().split("\n")[1]
    assert re.match("\u256d\u2500 shell work \u2500+\u256e\u256d\u2500 shell work \u00d7 \u2500+\u256e$", row), row
    for x in (50, 51):                   # both of the borders between them can be dragged
        t.type(f"\x1b[<0;{x};9M\x1b[<32;{x - 10};9M\x1b[<0;{x - 10};9m")
        t.wait(lambda: t.screen().split("\n")[1].index("\u256e") in (x - 11, x - 12), "not moved")
        x = t.screen().split("\n")[1].index("\u256e") + 1
        t.type(f"\x1b[<0;{x};9M\x1b[<32;50;9M\x1b[<0;50;9m")
        t.wait(lambda: t.screen().split("\n")[1].index("\u256e") == 49, "not moved back")
    click(t, 0, 12)                      # a border is of its program
    t.wait(lambda: t.screen().split("\n")[1].index("\u00d7") < 49, "not the left one")
    t.keys("C-Space", "Right")
    t.keys("C-Space", "B")
    t.see("Lines between the programs")
    t.wait(lambda: corners() == [1, 0, 0, 0], "not lines")
    assert size() == "27 48", t.screen()
    with open(t.home + "/.config/dcos/config") as f:
        assert "borders = line\n" in f.read()
    assert re.match("\u2500 shell work \u2500+\u256d\u2500 shell work \u00d7 \u2500+$", t.screen().split("\n")[1])
    t.keys("C-Space", ":")
    t.type("borders of")
    t.see("Borders of the programs")
    t.keys("Enter")
    t.see("Bars above the programs")
    t.wait(lambda: corners() == [0, 0, 0, 0], "not bars")
    assert size() == "27 49", t.screen()
    assert re.match(" shell work +shell work +\u00d7$", t.screen().split("\n")[1].rstrip()), t.screen()
    with open(t.home + "/.config/dcos/config") as f:
        assert "borders = bar\n" in f.read()
    click(t, 98, 1)
    t.see("Close shell?")
    t.type("n")
    t.keys("C-Space", "w")               # at a glance there are lines
    t.see("Esc back")
    t.see("\u252c")
    t.keys("Escape")
    t.gone("Esc back")
    t.keys("C-Space", "B")
    t.see("Frames around the programs")
    t.wait(lambda: corners() == [1, 1, 1, 1], "not frames")
    put_panel(t, "Down")                 # a low panel is right below them
    t.wait(lambda: t.screen().split("\n")[26].startswith("\u256d\u2500 CPU"), "no panel")
    rows = t.screen().split("\n")
    assert rows[25].startswith("\u2570") and rows[28].startswith("\u2570") and rows[28].rstrip().endswith("\u256f"), t.screen()
    t.keys("C-Space", "f")
    t.see("Enter open")
    t.keys("C-Space", "B")               # with lines the one beside the files comes to that of the panel
    t.wait(lambda: t.screen().split("\n")[27].startswith("\u2500 CPU"), "no line")
    assert t.screen().split("\n")[27].count("\u2534") + t.screen().split("\n")[27].count("\u253c") == 1, t.screen()
    t.tmux("kill-server")
    settings(t, "borders = bar\npanel = none\n")   # they need colors
    t.start("--temp --colors 16", w=100, h=30, boot=False)
    t.see("$")
    t.keys("C-Space", "v")
    t.wait(lambda: corners() == [1, 0, 0, 0], "not lines")


def test_two_programs_in_small_windows(t):
    with_top(t)
    t.keys("C-Space", "s")
    t.see("size 13 71")
    for w, h in ((60, 20), (40, 10), (30, 8), (120, 10), (200, 50), (120, 30)):
        t.tmux("resize-window", "-t", "t", "-x", str(w), "-y", str(h))
        time.sleep(0.15)
    t.see("size 13 71")


def test_notes_of_a_shell(t):
    t.start()
    t.type("$")
    t.see("1 shell")
    t.see("\u2502$")
    t.type("sleep 2")
    t.keys("Enter")
    t.keys("C-Space", "a")
    t.see("/ search ")
    t.type("/dctop")
    t.keys("Enter")
    t.see("dctop <>")
    t.see("1 shell ready")
    t.see("sleep is ready in shell, after ")
    t.keys("C-Space", "1")
    t.gone("shell ready")
    t.type("sleep 1; printf '\\a'")
    t.keys("Enter")
    t.keys("C-Space", "2")
    t.see("1 shell bell")
    t.keys("C-Space", "1")
    t.gone("shell bell")
    t.type("sleep 1.5")                 # seen: nothing is told
    t.keys("Enter")
    time.sleep(2.2)
    assert "is ready" not in t.screen()


def bash(t, rc="PS1='$ '\n"):
    t.env["SHELL"] = "/bin/bash"
    t.file(".bashrc", rc, t.home)


def tab_row(t):
    return t.screen().split("\n")[0]


def test_tabs_tell_how_commands_end(t):
    bash(t)
    t.start()
    t.type("$")
    t.see("\u2502$")
    t.type("sleep 2.3")
    t.keys("Enter")
    t.wait(lambda: re.search(r"1 shell [\u2800-\u28ff] 1 s \u00d7", tab_row(t)), "no sign")
    turning = set()
    for i in range(12):
        turning.update(re.findall(r"[\u2800-\u28ff]", tab_row(t)))
        time.sleep(0.05)
    assert len(turning) > 2, turning
    t.see("1 shell \u2713 2 s \u00d7")
    t.type("(sleep 1.1; exit 3)")      # a key: the last one has been seen
    t.wait(lambda: "\u2713" not in tab_row(t), "the mark stays")
    t.keys("Enter")
    t.see("1 shell \u2717 1 s")
    t.type("sleep 9")
    t.keys("Enter")
    t.wait(lambda: re.search(r"[\u2800-\u28ff] 1 s", tab_row(t)), "no sign")
    t.keys("C-c")                       # stopped by the user: no mark
    t.wait(lambda: "1 shell \u00d7" in tab_row(t), "still a mark")
    t.type("(sleep 1.2; exit 7)")
    t.keys("Enter")
    t.keys("C-Space", "$")
    t.see("2 shell")
    t.see("1 shell \u2717 1 s")
    t.see("failed in shell with code 7, after 1 s")


def test_tab_names_a_program_in_the_shell(t):
    bash(t)
    t.start()
    t.type("$")
    t.see("\u2502$")
    for command, name in (("top", "top"), ("seq 200 | less", "less"), ("yes | less", "less")):
        t.type(command)
        t.keys("Enter")
        t.wait(lambda: f"1 shell: {name} \u00d7" in tab_row(t), "no name")
        time.sleep(1.3)
        assert f"1 shell: {name} \u00d7" in tab_row(t), tab_row(t)
        t.type("q")
        t.wait(lambda: "1 shell \u00d7" in tab_row(t), "the name or a mark stays")
    t.type("sleep 1.2")                 # and this is not one
    t.keys("Enter")
    t.see("1 shell \u2713 1 s")


def test_shell_with_its_own_prompt_command(t):
    bash(t, "PS1='$ '\nPROMPT_COMMAND=true\n")  # it does not tell any more
    t.start()
    t.type("$")
    t.see("\u2502$")
    t.type("bash --norc -c 'sleep 1.2; exit 2'")
    t.keys("Enter")
    t.keys("C-Space", "$")
    t.see("2 shell")
    t.see("1 shell ready 1 s")


# An "editor" that runs a sed command given to it on its file.
SED = """#!/bin/sh
echo "editing $1"
while read a; do sed -i "$a" "$1"; echo "done $a"; done
"""


def test_commands_of_a_shell(t):
    bash(t)
    t.start()
    t.tmux("set-option", "-s", "set-clipboard", "on")
    t.type("$")
    t.see("\u2502$")
    def do(s):
        t.type(s)
        t.keys("Enter")
    def row(start):
        return next((l.split("\u2502", 1)[1].rstrip() for l in t.screen().split("\n") if "\u2502$ " + start in l), "")
    do("echo one; echo two")
    t.wait(lambda: row("echo one").endswith("\u2713"), "no sign")
    t.keys("Enter", "Enter")            # these are not commands
    do("(exit 7)")
    t.wait(lambda: row("(exit 7)").endswith("\u2717 7"), "no code")
    do("sleep 0.4")
    t.wait(lambda: re.search(r"\u2713 0\.[4-9] s$", row("sleep")), "no time")
    do("printf half")                   # no end of a line
    t.see("half$")
    assert sum("\u2713" in l or "\u2717" in l for l in t.screen().split("\n")) == 4
    t.keys("C-Space", "[")
    t.see("[ earlier  ] later  y copy what it wrote")
    t.type("y")
    t.see("Copied 1 line")
    assert t.tmux("show-buffer") == "half\n"
    t.keys("C-Space", "[", "[", "[", "[", "[")
    t.type("y")
    t.see("Copied 2 lines")
    assert t.tmux("show-buffer") == "one\ntwo\n"
    t.keys("C-Space", "]")
    t.type("y")
    t.see("The command wrote nothing")
    t.keys("C-c")
    do("clear")
    t.gone("half")
    do("seq 100 299")                   # it goes far away
    t.see("299")
    do("echo last")
    t.see("\u2502last")
    t.keys("C-Space", "[", "[")
    t.see("$ seq 100 299")
    t.see("lines back")
    t.type("y")
    t.see("Copied 200 lines")
    assert t.tmux("show-buffer") == "".join(f"{i}\n" for i in range(100, 300))
    t.keys("C-Space", "[", "Escape")
    t.gone("lines back")
    t.keys("C-l")                       # the prompt is drawn anew
    t.gone("last")
    do("echo after")
    t.wait(lambda: row("echo after").endswith("\u2713"), "no sign after Ctrl+L")
    x, y = at(t, "\u2713")
    click(t, x, y)
    t.see("y copy what it wrote")
    click(t, x, y)
    t.see("Copied 1 line")
    assert t.tmux("show-buffer") == "after\n"
    do("x" * 200 + " 2>/dev/null")      # over many lines
    t.see("\u2717 127")


def test_commands_without_marks(t):
    bash(t)
    settings(t, "marks = no\nload = no\n")
    t.start()
    t.type("$")
    t.see("\u2502$")
    t.type("echo one")
    t.keys("Enter")
    t.see("\u2502one")
    time.sleep(0.3)
    assert "\u2713" not in t.screen()
    t.keys("C-Space", "y")
    t.see("Copied 1 line")


PRIVATE = "[\ue000-\uf8ff\U000f0000-\U000fffff]"


def icons_on(t, more=""):
    t.file(".config/dcos/config", "icons = yes\n" + more, base=t.home)


def test_icons(t):
    t.file("a.c")
    t.file("b/c.py")
    t.start()
    t.see("a.c")
    assert not re.search(PRIVATE, t.screen())
    for answer, said in (("n", "The terminal needs a Nerd Font"), ("y", "Icons are shown")):
        t.type(":")
        t.type("icons")
        t.keys("Enter")
        t.see("Do you see a folder and a memory chip?  \uf07b  \uefc5")
        assert t.config() == ""
        t.type(answer)
        t.see(said)
    t.see("\u25b8 \uf07b b/")
    t.see("\ue61e a.c")
    t.keys("Home", "Right")
    t.see("\u25be \uf07c b/")
    t.see("\ue73c c.py")
    t.see("\ue0b6" "0 \uf06e view\ue0b4")
    assert "icons = yes" in t.config()
    t.type(":")                         # and away without a question
    t.type("icons")
    t.keys("Enter")
    t.see("Icons are not shown")
    assert not re.search(PRIVATE, t.screen())


def test_icons_tabs(t):
    icons_on(t)
    with_top(t)
    t.see("\ue0b6" "1 \uf080 dctop \uf00d\ue0b4")
    click(t, *at(t, "\uf00d"))
    t.see("\uf059 Close dctop?")
    t.type("n")
    t.keys("C-Space", "$")
    t.see("\ue0b6" "2 \uf120 shell")
    t.type("false; true\n")
    t.keys("C-Space", "Tab")
    t.type("$")
    t.see("3 \uf120 shell")
    names = lambda: tab_row(t).count("shell") + tab_row(t).count("dctop")
    assert names() == 3
    for i in range(4):                  # too many: the others have icons alone
        t.keys("C-Space", "$")
        t.see(f"{4 + i} \uf120 shell")
    assert names() == 1 and " 1 \uf080 " in tab_row(t) and " 2 \uf120" in tab_row(t), tab_row(t)
    click(t, *at(t, "1 \uf080"))
    t.see("\ue0b6" "1 \uf080 dctop \uf00d")
    click(t, *at(t, "\uf06e"))          # the preview
    t.see("\ue0b6" "0 \uf06e view\ue0b4")


def test_icons_tab_ends(t):
    icons_on(t, "tabs = slant\n")
    with_top(t)
    t.see("\ue0ba" "1 \uf080 dctop")
    t.keys("C-Space", "Tab")
    t.see("Enter open")
    for name, left in (("arrow", "\ue0b2"), ("plain", " "), ("round", "\ue0b6")):
        icons_on(t, f"tabs = {name}\n")
        t.type("r")
        t.see("The new settings are in use")
        t.see(left + "1 \uf080 dctop")
    icons_on(t, "tabs = square\n")
    t.type("r")
    t.see("tabs has a value that is not understood")


def test_icons_last_line(t):
    icons_on(t)
    power = t.home + "/power"
    t.env["DCOS_POWER"] = power
    for name, kind, left in (("AC", "Mains", ""), ("BAT0", "Battery", "15")):
        t.file(name + "/type", kind + "\n", base=power)
        t.file(name + "/capacity", left, base=power)
        t.file(name + "/status", "Discharging\n", base=power)
    t.start(w=160)
    last = lambda: t.screen().rstrip("\n").split("\n")[-1]
    t.wait(lambda: re.search("\uf0a0 \\d+%  \uf2db .* +\\d+%  \uefc5 .* +\\d+%  \uf243 15%  \uf017 \\d\\d:\\d\\d", last()), "no meters")
    t.type("u")
    t.see("\uf05a Nothing to undo")
    assert "\uf243" not in last() and "\uf2db" in last()


def test_icons_git(t):
    git(t, "init", "-q", "-b", "main")
    t.file("a.c")
    git(t, "add", ".")
    git(t, "commit", "-qm", "x")
    t.file("a.c", "longer")
    t.file("b.c")
    os.symlink("a.c", t.dir + "/link")
    icons_on(t)
    t.start()
    t.see("\ue0a0 main")
    t.wait(lambda: re.search("a\\.c +\uf040", t.screen()) and re.search("b\\.c +\uf128", t.screen()), "no marks")
    t.see("link\uf0c1")
    t.keys("Space")
    t.see("\uf00c")


def test_icons_lists(t):
    t.file("docs/plan.md")
    t.file("docs/a.zip", "")
    t.file("node_modules/x")
    icons_on(t)
    t.start()
    t.see("\uf02d docs/")
    t.see("\ue71e node_modules/")
    t.see("\ue73e plan.md")             # in the preview
    t.type("a")
    t.see("\uf135 Programs")
    t.see("\uf080 dctop")
    t.keys("Escape")
    t.gone("\uf135 Programs")
    t.type(":")
    t.see("\uf002 Find")
    t.see("\uf0c5 Copy")
    t.type("plan")
    t.see("\ue73e docs/plan.md")
    t.keys("Escape")
    t.gone("\uf002 Find")
    t.type("?")
    t.see("\uf059 Help")
    t.keys("Escape")
    t.gone("\uf059 Help")
    t.keys("C-Space")
    t.see("\uf11c Ctrl+Space")
    t.see("\uf08b detach")


def test_icons_ascii(t):
    icons_on(t)
    t.file("a.c")
    t.start("--ascii")
    t.see("a.c")
    assert not re.search(PRIVATE, t.screen())


def test_scroll_bars(t):
    for i in range(200):
        t.file(f"f{i:03}", "x\n" * 500)
    t.start()
    t.see("f000")
    def bars(col):
        rows = t.screen().split("\n")
        return [y for y, l in enumerate(rows) if len(l) > col and l[col] == "\u2503"]
    border = at(t, "\u2503")[0]
    t.wait(lambda: 1 in bars(border) and 1 in bars(119), "no bars at the top")
    t.keys("End")
    t.wait(lambda: 28 in bars(border) and 1 not in bars(border), "not at the end")
    t.type("?")
    t.see("Help")
    t.see("\u2503")


def as_text(t):
    """The settings in the editor."""
    t.type(",")
    t.see("edit the file")
    t.type("e")
    t.gone("edit the file")


def test_settings_file(t):
    t.program("dcedit", SED)
    conf = t.home + "/.config/dcos/config"
    t.file("a.txt")
    t.file(".hid")
    t.start()
    t.keys("C-Space")
    t.see(", settings")                 # in the panel of the keys
    as_text(t)
    t.see("1 dcedit")
    t.see("editing " + conf)
    with open(os.path.dirname(os.path.dirname(os.path.abspath(__file__))) + "/config.example") as e:
        assert t.config() == e.read()
    assert ".hid" not in t.screen()
    def do(s):
        t.type(s)
        t.keys("Enter")
    do("s/^hidden = no/hidden = yes/")  # in use at once
    t.see("The new settings are in use")
    t.see(".hid")
    do("s/^prefix = .*/prefix = f5/")
    t.see("done s/^prefix")
    time.sleep(0.2)
    t.keys("BSpace")                    # the message goes away with a key
    t.wait(lambda: re.search(r"^ F5 +dcos ", t.screen(), re.M), "no last line")
    do("s/^split = 40/split = 60/")
    t.wait(lambda: tab_row(t) and at(t, "1 dcedit")[0] > 70, "the width is the same")
    do("s/^split = 60/split = wide/")
    t.see("split has a value that is not understood")
    t.wait(lambda: at(t, "1 dcedit")[0] < 60, "not the default width")
    do("s/^split = wide/spilt = 40/")
    t.see("There is no setting spilt")
    t.keys("F5", "Tab")
    t.see("Enter open")
    as_text(t)                          # it is open already
    t.wait(lambda: re.search(r"^ F5 +dcos ", t.screen(), re.M), "no last line")
    assert "2 " not in tab_row(t)


def test_settings_file_gets_its_comments(t):
    t.program("dcedit", SED)
    conf = t.home + "/.config/dcos/config"
    settings(t, "split = 33\ntheme = nord\nnew_one = 1\nsaver = 7\n")
    os.chmod(conf, 0o600)
    t.start()
    as_text(t)
    t.see("editing " + conf)
    with open(conf) as f:
        got = f.read()
    assert "\nsplit = 33\n" in got and "\ntheme = nord\n" in got and "\nsaver = 7\n" in got and "#theme" not in got
    assert got.endswith("dcos does not know them:\nnew_one = 1\n") and "\nsplit = 40" not in got
    assert os.stat(conf).st_mode & 0o777 == 0o600
    t.close()


def test_own_comments_in_the_settings_stay(t):
    t.program("dcedit", SED)
    mine = "# mine\nsplit = 33 # narrow\n"
    settings(t, mine)
    t.start()
    as_text(t)
    t.see("editing ")
    assert t.config() == mine


def test_every_setting_is_told(t):
    top = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    said = subprocess.run([DCOS, "--config"], env=t.env, text=True, capture_output=True).stdout
    with open(top + "/config.example") as f:
        assert f.read() == said
    with open(top + "/src/main.c") as f:
        table = f.read().split("} settings[] = {")[1].split("};")[0]
        f.seek(0)
        listed = f.read().split("} set_rows[] = {")[1].split("\n};")[0]
    assert sorted(re.findall(r'^    \{"[^"]+", "(\w+)", ', listed, re.M)) == sorted(re.findall(r"^#?(\w+) = ", said, re.M))
    names = re.findall(r'\{(?:\.key = )?"(\w+)"', table)
    assert len(names) == 31
    assert sorted(names) == sorted(re.findall(r"^#?(\w+) = ", said, re.M))
    # The values that are told to be the default ones are.
    usual = dict(re.findall(r'\{"(\w+)", \S+ \S+ (\d+)', table))
    for k, v in re.findall(r"^(\w+) = (\S+)", said, re.M):
        if k not in ("prefix", "tabs", "files", "panel", "panel_parts", "borders", "panel_folded", "graphics"):
            assert {"yes": "1", "no": "0"}.get(v, v) == usual[k], k


def raw_config(t):
    if not os.path.exists(t.home + "/.config/dcos/config"):
        return ""                       # not yet
    with open(t.home + "/.config/dcos/config") as f:
        return f.read()


def values(t):
    return dict(re.findall(r"^(\w+) = (.*)$", raw_config(t), re.M))


def set_row(t, name):
    """The line of a setting, after going to it."""
    for i in range(33):
        rows = [l for l in t.screen().split("\n") if name in l and ("\u25c2" in l or "press the key" in l)]
        if rows:
            return rows[0]
        t.keys("Down")
        time.sleep(0.05)
    raise AssertionError(f"no {name}\n{t.screen()}")


def test_settings_view(t):
    t.window()
    t.start(w=130, h=50)
    t.keys("C-Space", ",")
    t.see("Place of the files")
    set_row(t, "Between programs")
    t.keys("Right")
    t.see("\u25c2 line \u25b8")
    t.wait(lambda: values(t).get("borders") == "line", "not saved")
    with open(os.path.dirname(os.path.dirname(os.path.abspath(__file__))) + "/config.example") as e:
        assert raw_config(t) == e.read().replace("borders = frame", "borders = line")
    t.keys("Left", "Left")
    t.see("\u25c2 bar \u25b8")                                 # around
    t.see("Del as usual")
    t.keys("DC")
    t.see("\u25c2 frame \u25b8")
    t.gone("Del as usual")
    set_row(t, "Hidden files")
    t.keys("Enter")
    t.see("\u25c2 yes \u25b8")
    assert values(t)["hidden"] == "yes" and values(t)["borders"] == "frame"
    t.keys("Escape")
    t.gone("Place of the files")
    t.file(".hid")
    t.keys("C-Space", "f")
    t.see(".hid")                                               # it is in use
    t.type(",")                                                   # also from the files
    t.see("\u25c2 yes \u25b8")                                 # the same row
    t.keys("Escape")
    t.gone("Place of the files")
    assert "1 dcedit" not in t.screen()


def test_numbers_in_the_settings_view(t):
    t.window()
    t.start(w=130, h=50)
    t.keys("C-Space", ",")
    t.see("Place of the files")
    set_row(t, "Lines kept")
    t.see("From 100 to 50000, usually 3000")
    t.keys("Right")
    t.see("4000 lines")
    t.type("99\n")
    t.see("It has to be a number from 100 to 50000")
    assert values(t)["history"] == "4000"
    t.type("x9-")
    t.see("999_")                                                 # only digits
    t.keys("Enter")
    t.see("999 lines")
    assert values(t)["history"] == "999"
    t.keys("Left")
    t.see("\u25c2 100 lines")
    t.keys("Left")
    t.keys("Enter")
    t.type("50001\n")
    t.see("It has to be")
    t.keys("Escape")
    t.see("\u25c2 100 lines")
    assert values(t)["history"] == "100"
    t.keys("Home")
    set_row(t, "Screensaver after")
    t.see("\u25c2 never \u25b8")
    t.keys("Left", "Right")
    t.see("\u25c2 5 minutes \u25b8")
    t.type("0\n")
    t.see("\u25c2 never \u25b8")
    assert values(t)["saver"] == "0"


def test_key_in_the_settings_view(t):
    t.window()
    t.start(w=130, h=50)
    t.keys("C-Space", ",")
    t.see("Place of the files")
    set_row(t, "Key that calls dcos")
    t.keys("Enter")
    t.see("press the key")
    t.type("x")
    t.see("Not that one")
    t.keys("Tab")                                                 # Ctrl+I
    t.see("press the key")
    t.keys("C-b")
    t.see("\u25c2 ctrl-b \u25b8")
    assert values(t)["prefix"] == "ctrl-b"
    t.keys("Enter", "F5")
    t.see("\u25c2 f5 \u25b8")
    t.keys("Enter", "Escape")
    t.see("\u25c2 f5 \u25b8")
    t.keys("Escape")
    t.gone("Place of the files")
    t.keys("F5", ",")
    t.see("\u25c2 f5 \u25b8")


def test_parts_in_the_settings_view(t):
    t.window()
    t.start(w=130, h=50)
    t.see("SYSTEM")
    t.keys("C-Space", ",")
    t.see("Place of the files")
    for i in range(3):
        t.keys("Tab")                                             # sections
    t.see("panel in the file")
    for i in range(2):
        t.keys("Down")
    t.see("panel_parts in the file")
    t.keys("Enter")
    t.see("[x] cpu")
    t.type(">")                                                   # after the memory
    t.wait(lambda: values(t).get("panel_parts", "").startswith("memory cpu disk"), "not moved")
    t.keys("Down", "Down")
    t.type(" ")
    t.see("[ ] network")
    assert values(t)["panel_parts"] == "memory cpu disk battery programs docker task zen folio war rss song modules"
    t.keys("Escape")
    t.see("Place of the files")
    t.keys("Down", "Enter")
    t.see("[ ] system")
    t.keys("Space", "Down", "Space")
    t.see("[x] docker")
    assert values(t)["panel_folded"] == "system docker"
    t.keys("Space", "Up", "Space")
    t.see("[ ] system")
    assert values(t)["panel_folded"] == "none"


def test_one_part_stays(t):
    t.window("panel_parts = cpu\n")
    t.start(w=130, h=50)
    t.keys("C-Space", ",")
    t.see("Place of the files")
    set_y = next(i for i, l in enumerate(t.screen().split("\n")) if " Parts " in l)
    x = t.screen().split("\n")[set_y].index("cpu")
    click(t, x, set_y)                                            # chooses the line
    t.see("panel_parts in the file")
    assert "[x]" not in t.screen()
    click(t, x, set_y)                                            # and then opens it
    t.see("[x] cpu")
    t.keys("Space")
    t.see("One has to stay")
    assert values(t)["panel_parts"] == "cpu"
    click(t, *at(t, "[ ] disk"))
    t.see("[x] disk")
    assert values(t)["panel_parts"] == "cpu disk"
    click(t, 1, 45)                                               # outside: back, and away
    t.see("Place of the files")
    click(t, 1, 45)
    t.gone("Place of the files")


def test_theme_in_the_settings_view(t):
    t.window()
    t.start(w=130, h=50)
    t.keys("C-Space", ",")
    t.see("Place of the files")
    t.keys("Right")
    t.see("\u25c2 default \u25b8")
    t.keys("Enter")
    t.see("only for dcos")
    t.keys("Down", "Down", "Enter")
    t.see("Place of the files")                                   # it comes back
    t.see("\u25c2 nord \u25b8")
    assert values(t)["theme"] == "nord"
    t.keys("Enter")
    t.see("only for dcos")
    t.keys("Down", "Escape")
    t.see("\u25c2 nord \u25b8")
    t.keys("DC")
    t.see("\u25c2 shared \u25b8")
    assert "theme" not in values(t)


def test_wrong_values_in_the_settings_view(t):
    mine = "# mine\nsplit = wide\nborders = LINE\nhidden = maybe\n"
    t.window(mine)
    t.start("--ascii", w=130, h=50)
    t.keys("C-Space", ",")
    t.see("Place of the files")
    for i in range(8):
        t.keys("Down")
    t.see('The file has "wide" here')
    t.see("< 40 % >")
    t.keys("Right")
    t.see("< 45 % >")
    assert t.config() == mine.replace("wide", "45")               # the rest is as it was
    os.chmod(t.home + "/.config/dcos", 0o500)
    try:
        t.keys("Right")
        if os.getuid():
            t.see("Not saved: ")
            assert values(t)["split"] == "45"
    finally:
        os.chmod(t.home + "/.config/dcos", 0o700)


def test_settings_view_in_a_small_window(t):
    t.window()
    t.start(w=60, h=12)
    t.keys("C-Space", ",")
    t.see("Theme")
    t.keys("Up")
    t.see("Lines kept")
    t.keys("Right")
    t.see("4000 lines")
    t.keys("Home")
    t.see("Looks")
    t.tmux("resize-window", "-t", "t", "-x", "20", "-y", "5")
    time.sleep(0.2)
    t.tmux("resize-window", "-t", "t", "-x", "100", "-y", "30")
    t.see("Usually shared")


def test_one_more_shell(t):
    os.mkdir(t.dir + "/deep")
    t.window()
    t.start(w=130, h=40)
    t.see("1 shell")
    t.type("cd deep\n")
    t.see("work/deep")
    row = lambda: t.screen().split("\n")[0]
    for name in ("1 shell\u00b7shell \u00d7", "1 shell\u00b7shell\u00b7shell \u00d7", "1 shell\u00b7shell\u00b7shell\u00b7shell \u00d7"):
        t.keys("C-Space", "Enter")
        t.wait(lambda: name in row(), f"not {name}")
    t.type("pwd\n")
    t.see(t.dir + "/deep")                # as the one before it
    t.keys("C-Space", "Enter")           # four is the most
    t.wait(lambda: "2 shell \u00d7" in row(), "no new tab")
    t.type("pwd\n")
    t.see(t.dir + "/deep")
    t.keys("C-Space", "f")               # the files have the window: there is no tab to divide
    t.see("Enter open")
    t.keys("C-Space", "Enter")
    t.wait(lambda: "3 shell \u00d7" in row(), "not to a tab of its own")
    t.tmux("resize-window", "-t", "t", "-x", "40", "-y", "10")
    time.sleep(0.5)
    t.keys("C-Space", "Enter")           # a small window has no room for two
    listed = lambda: [r.split("\t")[0] for r in subprocess.run([DCOS, "--do", "list"], env=t.env, text=True, capture_output=True).stdout.split("\n") if r]
    t.wait(lambda: listed() == ["1.1", "1.2", "1.3", "1.4", "2", "3", "4"], "not on a new tab")


def test_groups_of_keys(t):
    t.window()
    t.start("--colors 24bit", w=130, h=36)
    t.see("$")
    def dim():
        """The names in the panel, and those of them that are dim."""
        t.keys("C-Space")
        t.see(" Go to ")
        time.sleep(0.2)
        text = t.screen("-e")
        t.keys("Escape")
        t.gone(" Go to ")
        color = lambda name: re.findall(r"38;(?:2;\d+;\d+;\d+|5;\d+)", text[:text.index(name)])[-1]
        usual = color("whole window")
        return {n for n in ("the next one", "the next on the tab", "divide: side by side", "move programs", "turn: columns", "height", "fold the group", "paste the copy", "update dcos", "find anything") if color(n) != usual}
    alone = {"the next one", "the next on the tab", "move programs", "turn: columns", "height", "fold the group", "paste the copy", "update dcos"}
    assert dim() == alone, dim()
    t.keys("C-Space")
    t.see(" Go to ")
    s = t.screen()
    assert all(f" {g} " in s for g in ("Go to", "Arrange", "Programs", "Text", "dcos")) and "read back" not in s, s
    assert "paste the copy" in s.split("\n")[33] and "fold the group" in s.split("\n")[33], s       # no empty lines
    click(t, *at(t, "Arrange"))          # only a title
    t.gone(" Go to ")
    t.keys("C-Space")
    t.see(" Go to ")
    click(t, *at(t, "new shell"))
    t.see("shell\u00b7shell")
    t.see("shell \u00d7")
    beside = alone - {"the next on the tab", "move programs", "turn: columns"} | {"divide: side by side"}
    assert dim() == beside, dim()        # it can be divided only the other way
    t.tmux("resize-window", "-t", "t", "-x", "80", "-y", "24")
    t.keys("C-Space")
    t.see("all at a glance")             # without the groups there is room for them
    assert " Arrange " not in t.screen() and "new shell" in t.screen(), t.screen()
    t.keys("Escape")
    t.gone("all at a glance")


def test_keys_after_the_prefix(t):
    with_top(t)
    t.keys("C-Space")
    t.see("d detach")
    assert "all at a glance" not in t.screen()
    t.see("all at a glance")
    t.keys("Escape")
    t.gone("all at a glance")
    t.keys("C-Space")
    t.see("all at a glance")
    x, y = at(t, "theme   ")
    click(t, x, y)
    t.see("gruvbox")
    assert "all at a glance" not in t.screen()
    t.keys("Escape")
    t.gone("gruvbox")
    t.keys("C-Space", "<")              # these are pressed many times
    time.sleep(0.8)
    assert "all at a glance" not in t.screen()
    t.keys("Escape")
    t.tmux("resize-window", "-t", "t", "-x", "40", "-y", "10")
    t.see("size 8 40")
    t.keys("C-Space")
    time.sleep(0.8)
    t.keys("x")
    t.see("Close dctop?")


def test_view_tab(t):
    t.file("a.txt", "first words\n")
    t.file("b.txt", "second words\n")
    t.start()
    t.wait(lambda: re.search(r" 0 view {20,}a\.txt$", tab_row(t)), "no tab")
    t.see("first words")
    t.type("a")
    t.see("/ search ")
    t.type("/dctop")
    t.keys("Enter")
    t.see("dctop <>")
    t.see("0 view  1 dctop \u00d7")
    t.keys("C-Space", "Tab")
    t.see("Enter open")
    assert "dctop <>" in t.screen()     # until something is chosen in the files
    t.keys("Down")
    t.see("second words")
    t.wait(lambda: re.search(r"0 view  1 dctop {20,}b\.txt$", tab_row(t)), "no name")
    t.gone("dctop <>")
    t.keys("C-Space", "x")              # it cannot be closed, nor what is behind it
    t.see("The preview is always there")
    t.keys("Tab")
    t.see("dctop <>")
    t.type("k")
    t.see("key k")
    t.keys("C-Space", "0")
    t.see("second words")
    click(t, *at(t, "1 dctop"))
    t.see("dctop <>")
    x, y = at(t, "0 view")
    click(t, x, y)
    t.see("second words")
    click(t, x, y, 1)                   # the middle button
    click(t, x + 20, y + 5)             # nothing happens in the text
    time.sleep(0.2)
    assert "second words" in t.screen() and "Close" not in t.screen()
    click(t, 3, 1)
    t.see("first words")
    t.keys("C-Space", "s")              # two programs: it takes the place of the upper one
    t.see("1 dctop\u00b7shell")
    t.see("dctop <>")
    t.keys("C-Space", "0")
    t.see("first words")
    t.see("1 dctop\u00b7shell")
    t.see("\u2502$")
    click(t, *[c + 2 for c in at(t, "\u2502$")])
    t.see("dctop <>")
    t.type("echo a$((1+1))b")
    t.keys("Enter")
    t.see("a2b")
    t.keys("C-Space", "0")
    t.see("first words")
    t.tmux("resize-window", "-t", "t", "-x", "60", "-y", "20")
    t.gone("first words")
    t.type("0")
    t.see("too narrow")


def test_view_that_does_not_follow(t):
    settings(t, "follow = no\n")
    t.file("a.txt", "first words\n")
    t.file("b.txt", "second words\n")
    with_top(t)
    t.keys("C-Space", "Tab")
    t.see("Enter open")
    t.keys("Down")
    t.see("2 of 2")
    assert "dctop <>" in t.screen()
    t.type("0")
    t.see("second words")
    t.keys("Up")
    t.see("first words")


def script(t, name, text):
    t.file(name, text)
    os.chmod(f"{t.dir}/{name}", 0o755)


def test_running_a_file(t):
    script(t, "bin/it's a job.sh", '#!/bin/sh\necho "in $(pwd) ($#)"; echo x >> count; read a; echo "got $a"; exit 3\n')
    t.start()
    t.keys("Right", "Down", "Enter")
    t.see("Run it's a job.sh?  y yes  a always  e edit  n no")
    t.type("n")
    t.gone("y yes")
    assert not os.path.exists(t.dir + "/bin/count")
    t.keys("Enter")
    t.see("y yes")
    t.type("z")                         # not an answer
    time.sleep(0.2)
    t.see("y yes")
    t.type("y")
    t.see("work/bin (0)")
    t.see("1 ./it's a job.sh")
    t.type("hello")                     # the keys go to it
    t.keys("Enter")
    t.see("got hello")
    t.see("ended with code 3. Press Enter.")
    t.keys("C-Space", "Tab", "Enter")
    t.see("y yes")                      # yes is for one time
    t.type("a")
    t.see("is run without asking from now on")
    t.see("work/bin (0)")
    assert "2 " not in tab_row(t)       # in the place of the one that had ended
    with open(t.home + "/.config/dcos/run") as f:
        assert f.read() == t.dir + "/bin/it's a job.sh\n"
    t.keys("C-Space", "Tab", "Enter")
    t.see("2 ./it's")                   # the first one still runs
    t.wait(lambda: t.read("bin/count") == "x\nx\nx\n", "not run three times")
    t.keys("C-Space", "Tab")
    t.see("Enter run")
    t.type(":")
    t.type("run this file")
    t.keys("Enter")
    t.see("is not run without asking")
    t.keys("Enter")
    t.see("y yes")
    x, y = at(t, "n no")
    click(t, x, y)
    t.gone("y yes")
    t.keys("Enter")
    t.see("y yes")
    click(t, *at(t, "a always"))
    t.see("3 ./it's")


def test_layout_runs_only_what_may_be_run(t):
    for n in "ab":
        script(t, n, f"#!/bin/sh\necho x >> count-{n}\nsleep 60\n")
    t.file(".config/dcos/run", t.dir + "/b\n", base=t.home)
    t.file(".config/dcos/layouts/work", "folder = ~/work\n" + "".join(
        f"\nprogram = ./{n}\nfile = {t.dir}/{n}\nin = {t.dir}\n" for n in "ab"), base=t.home)
    t.start("@work")
    t.see("1 of its programs could not be started")
    t.see("1 ./b")
    t.wait(lambda: os.path.exists(t.dir + "/count-b"), "not run")
    assert not os.path.exists(t.dir + "/count-a")


def test_what_is_not_run(t):
    import shutil
    script(t, "a.txt", "every file on a Windows disk is so\n")
    script(t, "b.so", "")
    shutil.copy("/bin/true", t.dir + "/b.so")
    shutil.copy("/bin/true", t.dir + "/c")
    script(t, "shell", "#!/bin/sh\nsleep 0.1\n")
    t.program("dcedit")
    t.start()
    t.keys("Enter")
    t.see("1 dcedit")
    t.keys("C-Space", "Tab", "Down", "Enter")
    t.see("No program opens b.so")
    t.keys("Down", "Enter")
    t.see("Run c?  y yes  a always  n no")
    t.keys("Escape", "Down")
    t.see("4 of 4")
    t.keys("Enter")
    t.see("Run shell?")
    t.type("e")
    t.see("2 dcedit")
    t.keys("C-Space", "Tab", "Enter")
    t.see("Run shell?")
    t.type("y")
    t.see("./shell ended with code 0. Press Enter.")


def test_tree(t):
    t.file("src/core/deep.c", "int deep;\n")
    t.file("src/main.c", "int main;\n")
    t.file("top.txt", "top\n")
    t.start()
    t.see("\u25b8 src/")
    t.keys("Right")
    t.see("\u25be src/")
    t.see("\u2502 \u25b8 core/")
    t.see("\u2502   main.c")
    t.see("1 of 4")
    t.keys("Right")                     # to the first one in it
    t.see("2 of 4")
    t.keys("Right")
    t.see("\u2502 \u2502   deep.c")
    t.keys("Down")
    t.see("int deep;")
    t.keys("Left")                      # to its folder
    t.see("2 of 5")
    t.keys("Left")                      # and that is closed
    t.gone("\u2502 \u2502   deep.c")
    t.keys("Down")
    t.see("int main;")
    t.type("R")                         # what is done happens in that folder
    t.see("New name: main.c")
    t.keys("C-u")
    t.type("start.c")
    t.keys("Enter")
    t.see("\u2502   start.c")
    t.see("3 of 4")
    assert os.path.exists(t.dir + "/src/start.c")
    t.type("n")
    t.see("New folder in src:")
    t.type("new")
    t.keys("Enter")
    t.see("\u2502 \u25b8 new/")
    t.keys("End")
    t.see("top.txt")
    t.type("c")
    t.see("1 item to copy")
    t.keys("Home")
    t.type("v")                         # an opened folder: into it
    t.see("\u2502   top.txt")
    assert t.read("src/top.txt") == "top\n"
    t.file("src/late.txt")              # a change from elsewhere is seen too
    t.see("\u2502   late.txt")
    t.type("/")
    t.see("Filter:")
    t.type("late")
    t.see("late.txt")
    t.gone("start.c")
    t.see("\u25be src/")
    t.keys("Escape")
    t.see("start.c")
    t.keys("Home")
    t.type(" ")                         # the folder and all in it: only once
    t.type(" ")
    t.see("2 marked")
    t.type("d")
    t.gone("src/")
    assert t.names() == ["top.txt"]
    t.type("u")
    t.see("src/")
    assert "start.c" in os.listdir(t.dir + "/src")


def test_tree_of_a_large_folder(t):
    for i in range(3000):
        t.file(f"many/{i:04}")
    t.file("many/sub/x")
    t.start()
    t.keys("Right")
    t.see("1 of 3002")
    t.keys("Right", "Right")
    t.see("2 of 3003")
    t.keys("End")
    t.see("\u2502   2999")


def test_tree_with_the_mouse(t):
    t.file("src/main.c", "int main;\n")
    t.file("other.txt")
    t.start()
    x, y = at(t, "\u25b8 src/")
    click(t, x, y)
    t.see("\u2502   main.c")
    t.keys("Enter")                     # goes into the folder
    t.see("~/work/src")
    t.gone("other.txt")
    t.keys("BSpace")
    t.see("other.txt")
    t.see("\u2502   main.c")            # which stays open
    click(t, *at(t, "\u25be src/"))
    t.gone("\u2502   main.c")


def test_changes_in_the_preview(t):
    lines = [f"int line{i};" for i in range(1, 81)]
    t.file("src/a.c", "\n".join(lines) + "\n")
    t.file("same.txt", "same\n")
    git(t, "init", "-q", "-b", "main")
    git(t, "add", ".")
    git(t, "commit", "-qm", "x")
    lines[39] = "int changed;"
    del lines[59]
    t.file("src/a.c", "\n".join(lines) + "\n")
    t.file("src/new.txt", "fresh\n")
    t.start()
    t.see("src/")
    t.keys("Right")
    t.wait(lambda: re.search(r"a\.c +M", t.screen()), "no mark in the tree")
    t.wait(lambda: re.search(r"new\.txt +\?", t.screen()), "no mark of a new file")
    t.keys("Down")
    t.see("40 - int line40;")
    t.see("40 + int changed;")
    t.see("60 - int line60;")
    t.see("a.c  changes")
    assert "line20;" not in t.screen()
    t.type("m")
    t.see("int line20;")
    t.gone("- int line40;")
    t.type("m")
    t.see("40 - int line40;")
    git(t, "commit", "-qam", "y")       # there are none any more
    t.type("r")
    t.see("int line20;")
    t.gone("- int line40;")


def test_scrolling_the_preview(t):
    t.file("a.txt", "".join(f"line {i}\n" for i in range(1, 20001)))
    t.file("b.txt", "short\n")
    t.start()
    t.see("line 27")
    t.type("J")
    t.see("line 40")
    t.gone("line 9 ")
    t.keys("S-PPage")
    t.see("line 27")
    t.type("\x1b[<65;80;9M")            # the wheel over it
    t.see("line 31")
    for i in range(4):                  # it is read further
        t.keys("S-End")
        time.sleep(0.1)
    t.see("line 20000")
    t.see("a.txt  100%")
    t.keys("Down")
    t.see("short")
    assert "%" not in tab_row(t)
    t.keys("Up")
    t.see("line 27")


def test_packages_in_the_preview(t):
    import tarfile, zipfile, io
    with zipfile.ZipFile(t.dir + "/a.zip", "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("docs/", "")
        z.writestr("docs/plan.md", "x" * 5000)
        z.writestr("k\u00e4y.txt", "y")
        z.comment = b"a comment PK"
    for name, how in (("b.tar", "w"), ("c: d.tar.gz", "w:gz")):
        with tarfile.open(f"{t.dir}/{name}", how) as z:
            for n in ("src/main.c", "two words.txt"):
                i = tarfile.TarInfo(n)
                i.size = 3000
                z.addfile(i, io.BytesIO(b"z" * 3000))
    t.file("d.tar.gz", "this is not one")
    t.file("e.zip", "PK\3\4 broken \0")
    t.start()
    t.see("2 files, 4.9 K")
    t.see("4.9 K  docs/plan.md")
    t.see("k\u00e4y.txt")
    for name in ("b.tar", "c: d.tar.gz"):
        t.keys("Down")
        t.wait(lambda: tab_row(t).endswith(name), "wrong file")
        t.see("2 files, 5.9 K")
        t.see("2.9 K  src/main.c")
        t.see("  two words.txt")
    t.keys("Down")
    t.see("tar cannot read it")
    t.keys("Down")
    t.see("Mode ")


def test_files_follow_the_shell(t):
    os.makedirs(t.dir + "/in/it's here")
    t.file("in/x.txt")
    t.start()
    t.type("$")
    t.see("\u2502$")
    t.type("cd in")
    t.keys("Enter")
    t.see("~/work/in")
    t.see("x.txt")
    t.type("cd ..")
    t.keys("Enter")
    t.gone("x.txt")
    t.keys("C-Space", "Tab")
    t.see("Enter open")
    t.keys("Right", "Down")
    t.see("it's here")
    t.keys("Right")                     # open, so it is the folder of the cursor
    t.type("g")
    t.see("cd -- ")
    t.see("~/work/in/it's here")
    t.type("pwd")
    t.keys("Enter")
    t.wait(lambda: re.search(r"\u2502/\S+/work/in/it's here", t.screen()), "the shell is elsewhere")
    t.type("cd ../..")
    t.keys("Enter")
    t.see("x.txt")
    t.keys("C-Space", ":")
    t.type("follow cd")
    t.keys("Enter")
    t.see("The files stay where they are")
    t.type("cd /usr")
    t.keys("Enter")
    time.sleep(0.8)
    assert "~/work" in tab_row(t)
    with open(t.home + "/.config/dcos/config") as f:
        assert "follow_shell = no" in f.read()


def test_glance(t):
    t.program("dcmon", "#!/bin/sh\n[ \"$1\" ] && exit\nwhile :; do i=$((i+1)); echo tick $i; sleep 0.2; done\n")
    t.start()
    t.type("w")
    t.see("Start a program first")
    for name in ("dctop", "dcmon", "dcedit"):
        t.keys("C-Space", "a")
        t.see("/ search ")
        t.type("/" + name)
        t.keys("Enter")
        t.see(f"{name} \u00d7")
    t.keys("C-Space", "w")
    t.see("Esc back")
    for name in ("1 dctop \u00d7", "2 dcmon \u00d7", "3 dcedit \u00d7", "tick"):
        t.see(name)
    n = lambda: max(map(int, re.findall(r"tick (\d+)", t.screen())))
    before = n()
    t.wait(lambda: n() > before + 2, "it stands still")
    t.keys("Left")
    t.keys("Enter")
    t.gone("Esc back")
    t.wait(lambda: "2 dcmon \u00d7" in tab_row(t), "the wrong one")
    t.keys("C-Space", "w")
    t.see("Esc back")
    t.keys("x")
    t.see("Close dcmon?")
    t.see("3 dcedit")                   # still all of them
    t.type("n")
    t.gone("Close dcmon?")
    t.see("Esc back")
    click(t, *[c + d for c, d in zip(at(t, "2 dcmon \u00d7"), (8, 0))])
    t.see("Close dcmon?")
    t.type("y")
    t.gone("dcmon")
    t.see("2 dcedit \u00d7")
    t.see("Esc back")
    x, y = at(t, "1 dctop")
    click(t, x + 3, y + 4)
    t.gone("Esc back")
    t.type("k")
    t.see("key k")
    t.keys("C-Space", "w")
    t.see("Esc back")
    for w, h in ((40, 10), (60, 12), (200, 50)):
        t.tmux("resize-window", "-t", "t", "-x", str(w), "-y", str(h))
        t.see("2 dcedit")
    for name in ("dctop", "dcedit"):
        t.keys("Home")
        t.keys("x")
        t.see(f"Close {name}?")
        t.type("y")
        t.gone(name + "?")
    t.see("Enter open")                 # none is left


def test_glance_with_few_colors(t):
    for args in ("--ascii", "--colors 0", "--colors 16", "--colors 256"):
        t.start(args + " --temp", boot=False)
        t.see("Press")
        if "Press any key" in t.screen():
            t.keys("Escape")
            t.gone("Press any key")
        t.type("$")
        t.see("1 shell")
        t.keys("C-Space", "a")
        t.see("/ search ")
        t.type("/dctop")
        t.keys("Enter")
        t.see("dctop <>")
        t.keys("C-Space", "w")
        t.see("Esc back")
        t.see("1 shell")
        t.see("dctop <>")
        t.tmux("kill-server")


def test_dc_programs_shine(t):
    def colors(name):
        """Of every letter of a name on the row of the tabs."""
        row, now, text, out = t.screen("-e").split("\n")[0], "", "", []
        for m in re.finditer(r"\x1b\[([\d;]*)m|([^\x1b])", row):
            if m[1] is not None:
                c = re.search(r"38;2;(\d+;\d+;\d+)", m[1])
                now = c[1] if c else now
            else:
                text += m[2]
                out.append(now)
        i = text.index(name)
        return out[i:i + len(name)]
    t.file(".config/dcos/apps", "[dctop]\ncommand = dctop $NOTHING\n[dcxyz]\ncommand = sleep 60\n", t.home)
    t.start("--colors 24bit --theme midnight")
    t.type("a")
    t.see("/ search ")
    t.type("/dcxyz")
    t.keys("Enter")
    t.see("1 dcxyz")
    time.sleep(0.2)
    assert len(set(colors("dcxyz"))) == 1   # only a name like ours
    t.keys("C-Space", "x")
    t.see("Close dcxyz?")
    t.type("y")
    t.gone("dcxyz")
    t.type("a")
    t.see("/ search ")
    t.type("/dctop")
    t.keys("Enter")
    t.see("dctop <")
    t.keys("C-Space", "$")
    t.see("2 shell")
    seen = set()
    for i in range(20):
        seen.add(tuple(colors("dctop")))
        time.sleep(0.04)
    assert len(seen) > 3, seen          # it moves
    time.sleep(0.6)
    rest = colors("dctop")
    assert len(set(rest)) == 5 and len(set(colors("shell"))) == 1, rest
    time.sleep(0.3)
    assert colors("dctop") == rest      # and stops
    t.see("\u2502$")
    t.type("dctop")
    t.keys("Enter")
    t.see("2 shell: dctop")
    row = t.screen("-e").split("\n")[0].split("shell: ")[1]
    assert len(set(re.findall(r"38;2;(\d+;\d+;\d+)", row.split("p")[0]))) > 2, row
    t.keys("C-Space", "d")
    t.see("code 0 done")
    t.close_sessions()
    t.tmux("kill-server")
    settings(t, "shine = no\n")
    t.start("--colors 24bit --theme midnight", boot=False)
    t.see("programs ready")
    t.type("a")
    t.see("/ search ")
    t.type("/dctop")
    t.keys("Enter")
    t.see("dctop <>")
    assert len(set(colors("dctop"))) == 1


def test_dimming(t):
    def color(text):
        line = next(l for l in t.screen("-e").split("\n") if text in l)
        return re.findall(r"38;2;(\d+;\d+;\d+)", line[:line.index(text)])[-1]
    settings(t, "")
    with_top(t, args="--colors 24bit --theme midnight")
    bright = color("dctop <>")
    t.keys("C-Space", "Tab")
    t.wait(lambda: color("dctop <>") != bright, "not dimmed")
    t.keys("Tab")
    t.wait(lambda: color("dctop <>") == bright, "still dimmed")
    t.keys("C-Space", "d")
    t.see("code 0 done")
    t.close_sessions()
    t.tmux("kill-server")
    settings(t, "dim = no\n")
    t.start("--colors 24bit --theme midnight", boot=False)
    t.see("programs ready")
    t.type(":")
    t.see("Undo")
    t.type("dctop")
    t.keys("Enter")
    t.see("dctop <>")
    t.keys("C-Space", "Tab")
    t.see("Enter open")
    assert color("dctop <>") == bright


def test_note_of_silence(t):
    settings(t, "quiet = 1\n")
    t.program("dcmon", "#!/bin/sh\n[ \"$1\" ] && exit\nfor i in 1 2 3 4 5 6 7 8; do echo $i; sleep 0.25; done\nsleep 50\n")
    t.start()
    t.type(":")
    t.type("dcmon")
    t.keys("Enter")
    t.see("\u25021")
    t.keys("C-Space", "$")
    t.see("1 dcmon quiet")
    t.see("dcmon is quiet")


def test_news_after_detach(t):
    t.program("dcmon", "#!/bin/sh\n[ \"$1\" ] && exit\nsleep 1.5; echo result; exit 4\n")
    t.start()
    t.type("$")
    t.see("\u2502$")
    t.type("sleep 1.4")
    t.keys("Enter")
    t.keys("C-Space", ":")
    t.type("dcmon")
    t.keys("Enter")
    t.see("2 dcmon")
    t.keys("C-Space", "d")
    t.see("code 0 done")
    time.sleep(2.2)
    t.tmux("kill-server")
    t.start(boot=False)
    t.see("While you were away")
    t.see("sleep is ready in shell, after 1 s")
    t.see("dcmon ended with code 4")
    assert re.search(r"\d\d:\d\d  dcmon", t.screen()), t.screen()
    t.keys("Escape")
    t.gone("While you were away")
    t.see("result")
    t.keys("C-Space", "d")
    t.see("code 0 done")
    t.tmux("kill-server")
    t.start(boot=False)                 # nothing new
    t.see("2 dcmon ended")
    assert "While you were away" not in t.screen()


def git(t, *a):
    return subprocess.run(["git", "-c", "user.name=t", "-c", "user.email=t@localhost", *a], cwd=t.dir, check=True,
                          env={**t.env, "GIT_CONFIG_NOSYSTEM": "1"}, capture_output=True, text=True).stdout


def test_git(t):
    for n in ("changed", "same", "staged", "gone", "old name", "sub/deep", "sub/other", "clean/x"):
        t.file(n, n * 9)
    git(t, "init", "-b", "trunk")
    git(t, "add", ".")
    git(t, "commit", "-m", "x")
    t.file("changed", "2")
    t.file("staged", "2")
    t.file("added", "2")
    git(t, "add", "staged", "added")
    git(t, "mv", "old name", "new name")
    t.file("sub/deep", "2")
    t.file("unknown", "2")
    t.file("newdir/x", "2")
    before = os.stat(t.dir + "/.git/index").st_mtime_ns
    t.start()
    t.see("trunk")
    def mark(name):
        line = next(l for l in t.screen().split("\n") if re.match(r" [ \u25b8] " + re.escape(name), l))
        return re.sub(r"^ . " + re.escape(name) + r"[/ ]*", "", line.split("\u2502")[0])[:1]
    for name, want in (("changed", "M"), ("staged", "M"), ("added", "A"), ("new name", "A"), ("sub", "M"),
                       ("unknown", "?"), ("newdir", "?")):
        t.wait(lambda: mark(name) == want, f"{name}: {mark(name)}, not {want}")
    assert mark("same").isdigit() and mark("clean").isdigit(), t.screen()
    assert os.stat(t.dir + "/.git/index").st_mtime_ns == before
    t.pick("sub")
    t.keys("Enter")
    t.see("~/work/sub")
    t.wait(lambda: mark("deep") == "M" and mark("other").isdigit(), "not in the folder below")
    t.keys("BSpace")
    t.see("changed")
    t.type("$")                         # a commit in the shell is noticed
    t.see("\u2502$")
    t.type("git add . && git -c user.name=t -c user.email=t@localhost commit -qm y")
    t.keys("Enter")
    t.wait(lambda: mark("changed").isdigit() and mark("unknown").isdigit(), "the commit is not seen")


def test_git_does_not_run_what_the_repository_says(t):
    t.file("a", "a")
    git(t, "init", "-b", "trunk")
    t.program("evil", f"#!/bin/sh\ntouch {t.home}/ran\n")
    git(t, "add", "a")
    git(t, "commit", "-qm", "x")
    t.file("a", "words\n")
    t.file(".gitattributes", "a diff=bad\n")
    for key in ("core.fsmonitor", "diff.external", "diff.bad.textconv", "diff.bad.command", "core.pager"):
        git(t, "config", key, t.bin + "/evil")
    t.start()
    t.see("trunk")
    t.see("1 + words")
    assert not os.path.exists(t.home + "/ran")


def test_names_to_the_shell(t):
    for n in ("a", "it's $HOME", "-x", "sub/deep file"):
        t.file(n, n)
    t.start()
    t.type("i")
    t.see("No shell waits")
    t.type("$")
    t.see("1 shell")
    t.see("\u2502$")
    t.type("printf '<%s>' ")
    t.keys("C-Space", "Tab")
    t.see("Enter open")
    t.pick("it's")
    t.type("i")
    t.wait(lambda: "printf '<%s>' 'it'\\''s $HOME'" in t.screen(), "not typed")
    t.keys("C-Space", "Tab")
    t.unfilter()
    t.pick("-x")
    t.type("i")
    t.wait(lambda: "s $HOME' ./-x" in t.screen(), "not typed")
    t.keys("Enter")
    t.see("<it's $HOME><./-x>")
    t.keys("C-Space", "Tab")
    t.see("Enter open")
    t.unfilter()
    t.type("*")
    t.see("4 marked")
    t.type("i")
    t.wait(lambda: "sub ./-x a 'it'" in t.screen(), "not all of them")


def test_name_to_the_shell_from_elsewhere(t):
    t.file("a b", "x")
    t.file("sub/x", "x")
    settings(t, "follow_shell = no\n")
    t.start()
    t.type("$")
    t.see("\u2502$")
    t.type("cd sub; cat -- x")          # a part of a word: a space comes between them
    t.keys("C-Space", "Tab")
    t.see("Enter open")
    t.pick("a b")
    t.type("i")
    t.see("cat -- x 'a b'")
    t.keys("C-u")
    t.type("cd sub; echo m''oved")
    t.keys("Enter")
    t.see("\u2502moved")                 # its folder is asked from the system
    t.type("ls -d ")
    t.keys("C-Space", "Tab")
    t.see("Enter open")
    t.type("i")
    t.see(f"ls -d '{t.dir}/a b'")
    t.keys("Enter")
    t.wait(lambda: t.screen().count("/a b") >= 2, "not found")


def test_copy_the_path(t):
    t.file("one", "x")
    t.file("two", "x")
    t.tmux("set-option", "-g", "x", "y")
    t.start()
    t.tmux("set-option", "-s", "set-clipboard", "on")
    t.pick("two")
    t.type("y")
    t.see(f"Copied {t.dir}/two")
    t.wait(lambda: t.tmux("show-buffer") == t.dir + "/two", "not on the clipboard")
    t.unfilter()
    t.type("*y")
    t.see("Copied 2 paths")
    t.wait(lambda: t.tmux("show-buffer") == f"{t.dir}/one\n{t.dir}/two", "not on the clipboard")
    t.gone("marked")


def test_back_and_forward(t):
    for n in ("a/x", "b/y", "b/z/w"):
        t.file(n)
    t.start()
    t.see("1 of 2")
    t.type("[")
    t.see("This is the first folder")
    t.keys("Down", "Enter")
    t.see("~/work/b")
    t.see("1 of 2")
    t.keys("Down", "Up", "Enter")
    t.see("~/work/b/z")
    t.type("[")
    t.gone("~/work/b/z")
    t.see("~/work/b")
    t.keys("M-Left")
    t.gone("~/work/b")
    t.see("2 of 2")                     # on the folder that it came from
    t.keys("M-Right")
    t.see("~/work/b")
    t.type("]")
    t.see("~/work/b/z")
    t.type("]")
    t.see("This is the last folder")
    t.type("[")
    t.gone("~/work/b/z")
    t.keys("BSpace")                    # somewhere else: there is nothing after it
    t.gone("~/work/b")
    t.type("]")
    t.see("This is the last folder")
    t.type("[")
    t.see("~/work/b")
    shutil.rmtree(t.dir + "/a")
    t.type("[")
    t.gone("~/work/b")


def listed(t):
    """The files on the screen: their names and what is after them."""
    rows = [r.split("\u2502")[0].split() for r in t.screen().split("\n")[1:-2]]
    return [r for r in rows if r]


def test_only_what_has_changed(t):
    for n in ("same", "sub/deep/x", "sub/y", "sub/same", "gone", ".hidden"):
        t.file(n, "one\n")
    git(t, "init", "-b", "trunk")
    git(t, "add", ".")
    git(t, "commit", "-qm", "x")
    t.file("sub/deep/x", "two words\n")
    t.file("sub/y", "two\n")
    t.file(".hidden", "two\n")
    t.file("new/a", "two\n")
    os.remove(t.dir + "/gone")
    t.start()
    t.see("trunk")
    t.type("M")
    t.see("changed")
    names = lambda: [r[0] if r[0] not in "\u25b8\u25be" else r[1] for r in listed(t)]
    t.wait(lambda: names() == ["new/", ".hidden", "gone", "sub/deep/x", "sub/y"], "not these")
    t.pick("deep")
    t.see("+ two words")
    t.unfilter()
    t.see("4 of 5")
    t.type("+")
    t.see("In the next commit: 1 item")
    status = lambda: git(t, "status", "--porcelain")
    assert "M  sub/deep/x" in status(), status()
    t.type("-")
    t.see("Not in the next commit: 1 item")
    assert " M sub/deep/x" in status(), status()
    t.keys("Up")
    t.see("3 of 5")                     # one that is not there any more
    t.keys("Enter")
    t.see("gone has been removed")
    t.type("+")
    t.see("In the next commit: 1 item")
    assert "D  gone" in status(), status()
    t.file("sub/same", "three\n")       # in a folder that is watched
    t.wait(lambda: "sub/same" in names(), "the change is not seen")
    t.type("+")
    t.see("That is in the next commit already")
    t.type("*+")
    t.see("In the next commit: 5 items")
    t.gone("marked")
    t.wait(lambda: "new/a" in names(), "the new file is not told")
    git(t, "commit", "-qm", "y")
    t.type("r")
    t.see("Nothing has changed since the last commit")
    t.keys("Escape")
    t.see("same")
    t.see("trunk")
    t.type("+")
    t.see("git knows of no change there")
    t.type("MM")
    t.see("trunk")


def test_changed_names_are_taken_as_they_are(t):
    t.file("a", "1")
    git(t, "init", "-b", "trunk")       # and there is no commit yet
    for n in ("[ab]", "*", "-A", "b"):
        t.file(n, "1")
    t.start()
    t.see("trunk")
    t.type("M")
    t.see("changed")
    t.pick("[ab]")
    t.type("+")
    t.see("In the next commit: 1 item")
    assert git(t, "diff", "--cached", "--name-only").split() == ["[ab]"]
    t.type("-")
    t.see("Not in the next commit: 1 item")
    assert git(t, "diff", "--cached", "--name-only").split() == []
    t.unfilter()
    t.pick("-A")
    t.type("+")
    t.see("In the next commit: 1 item")
    assert git(t, "diff", "--cached", "--name-only").split() == ["-A"]
    t.unfilter()
    open(t.dir + "/.git/index.lock", "w").close()
    t.type("-")
    t.see("git: fatal: Unable to create")


def test_changed_without_git(t):
    t.file("a")
    t.start()
    t.type("M")
    t.see("This folder is not in a git repository")
    t.type("+")
    t.see("This folder is not in a git repository")


def finds(t):
    t.type("F")
    t.see("Find in the files:")
    t.type("needle.")
    t.keys("Enter")
    t.see("3 lines in 2 files")
    t.see('"needle."')
    assert [[r[0], r[-1]] for r in listed(t)] == [["long.txt", "300"], ["sub/two", "1"], ["sub/two", "3"]], t.screen()
    t.see("the needle. is here")        # the preview is at that line
    assert "line 290" in t.screen() and "line 1\n" not in t.screen()
    t.keys("Enter")
    t.see(f"dcedit <+300 {t.dir}/long.txt>")
    t.keys("C-Space", "Tab")
    t.see("Enter open")
    t.keys("End", "Enter")
    t.see(f"dcedit <+3 {t.dir}/sub/two>")
    t.keys("C-Space", "Tab")
    t.see("Enter open")
    t.type(" ")
    t.see("1 marked")
    t.type("*")                         # the lines of a file are marked together
    t.see("1 marked")
    t.type("*")
    t.type("c")
    t.see("1 item to copy")
    t.keys("Escape")
    t.see("sub/")
    t.gone('"needle."')
    t.type("F")
    t.type("Needle.")                   # with a capital the case matters
    t.keys("Enter")
    t.see("1 line in 1 file")
    t.type("F")
    t.type("nothing like it")
    t.keys("Enter")
    t.see("Not found: nothing like it")
    t.see("It is not in these files")
    t.keys("BSpace")
    t.see("long.txt")
    t.see("~/work")


def needles(t):
    t.file("long.txt", "".join("the needle. is here\n" if i == 300 else f"line {i}\n" for i in range(1, 500)))
    t.file("sub/two", "a Needle.\nneedles\nneedle.needle.\n")
    t.file("sub/binary", "needle.\0")
    t.file(".git-not/x", "needle.")


def test_find_in_the_files(t):
    needles(t)
    t.start()
    finds(t)
    t.type(".")
    t.see(".git-not")
    t.type("F")
    t.type("needle.")
    t.keys("Enter")
    t.see("4 lines in 3 files")


def test_find_in_a_repository(t):
    needles(t)
    t.file("ignored/x", "needle.")
    t.file(".gitignore", "ignored\n.git-not\n")
    git(t, "init", "-b", "trunk")
    git(t, "add", "long.txt")
    git(t, "config", "grep.column", "true")
    t.start()
    t.see("trunk")
    finds(t)


def test_find_in_a_changed_file(t):
    lines = [f"row {i}" for i in range(1, 201)]
    t.file("a", "\n".join(lines))
    git(t, "init", "-b", "trunk")
    git(t, "add", ".")
    git(t, "commit", "-qm", "x")
    lines[2] = "other"
    t.file("a", "\n".join(lines))
    t.start()
    t.see("- row 3")                    # the change is shown
    t.type("F")
    t.type("row 150")
    t.keys("Enter")
    t.see("row 151")                    # and here the line, not the change
    t.gone("- row 3")
    t.type("m")
    t.see("shown in the whole file")
    t.keys("Escape")
    t.see("- row 3")


def test_age_in_a_narrow_list(t):
    now = time.time()
    for name, s in (("a", 5), ("b", 125), ("c", 3 * 3600 + 60), ("d", 2 * 86400 + 60), ("e", 30 * 86400), ("f", 500 * 86400), ("g", -7200)):
        os.utime(t.file(name), (now - s, now - s))
    t.start(w=90)
    age = lambda: {r[0]: " ".join(r[3:]) for r in listed(t)}
    day = time.strftime("%-d %b", time.localtime(now - 30 * 86400))
    want = {"a": "now", "b": "2 min", "c": "3 h", "d": "2 d", "e": day, "f": time.strftime("%Y", time.localtime(now - 500 * 86400)), "g": "future"}
    t.wait(lambda: age() == want, "not these ages")
    t.file("needs-all-the-room-ab", "x")
    t.wait(lambda: age().get("b") == "", "no room is given")
    t.see("needs-all-the-room-ab ")


def test_size_of_folders(t):
    t.file("small/x", "x" * 100)
    t.file("large/deep/x", "x" * 3000000)
    t.file("large/.y", "x" * 100000)
    os.symlink("large", t.dir + "/way")
    t.file("file", "x" * 500)
    t.start()
    size = lambda: {r[0] if r[0] not in "\u25b8\u25be" else r[1]: " ".join(r[1 if r[0] not in "\u25b8\u25be" else 2:])[:5].strip() for r in listed(t)}
    t.see("small/")
    t.type("z")
    t.see("The folders are counted")
    t.wait(lambda: size()["large/"] == "3.0 M" and size()["small/"] == "100 B", "not these sizes")
    assert size()["file"] == "500 B" and "3.0 M" not in size()["way/"], t.screen()
    order = lambda: [r[1] for r in listed(t) if r[0] in "\u25b8\u25be"]
    t.type("s")
    t.see("Sorted by size")
    assert order()[:2] == ["large/", "small/"], t.screen()
    t.pick("large")
    t.type(" ")
    t.see("1 marked, 3.0 M")
    t.unfilter()
    t.keys("Escape")
    t.gone("marked")
    t.pick("small")
    t.type(" ")
    t.see("1 marked, 100 B")
    t.unfilter()
    t.keys("Escape")
    t.gone("marked")
    t.type("r")                         # they are forgotten
    t.gone("3.0 M")
    t.type("*")
    t.see("4 marked, 500 B and folders")
    t.keys("Escape")
    t.gone("marked")
    t.pick("file")
    t.type("z")
    t.see("There are no folders here")


# An editor that does to the file what the script says.
EDITOR = """#!/bin/sh
[ "$1" = --version ] && echo dcedit 1.2.3 && exit
cp "$1" "$HOME/before"
printf '\\033[?1049h'
read -r key
%s
printf '\\033[?1049l'
"""


def test_many_names(t):
    for n in ("a", "b", "c", "sub/d", "other"):
        t.file(n, n)
    t.program("dcedit", EDITOR % """printf 'dir\\nb\\na\\nc c\\n' >"$1" """)
    t.start()
    t.see("other")
    t.type("*")
    t.see("5 marked")
    t.keys("End", "Space")              # all but the last one
    t.see("4 marked")
    t.type("R")
    t.see("Edit the names, save and quit")
    t.see("1 dcedit")
    left = lambda: os.listdir(t.home + "/tmp")
    assert len(left()) == 1
    t.keys("Enter")
    t.see("Renamed: 4 items. u undoes it")
    with open(t.home + "/before") as f:
        assert f.read() == "sub\na\nb\nc\n"
    assert t.names() == ["a", "b", "c c", "dir", "other"], t.names()
    assert t.read("a") == "b" and t.read("b") == "a" and t.read("c c") == "c" and t.read("dir/d") == "sub/d"
    assert not left(), left()
    t.gone("marked")
    t.type("u")
    t.wait(lambda: t.names() == ["a", "b", "c", "other", "sub"], "not undone")
    assert t.read("a") == "a" and t.read("b") == "b"


def test_many_names_that_do_not_do(t):
    for n in ("a", "b", "c"):
        t.file(n, n)
    t.program("dcedit", EDITOR % """cp "$HOME/new" "$1"; [ -e "$HOME/bad" ] && exit 3""")
    t.start()
    t.see("1 of 3")
    t.keys("Space", "Space")
    t.see("2 marked")
    for new, why in (("x\n", "there were 2 names and now there are 1"),
                     ("x\nx\n", "two would be x"), ("x\nd/y\n", "line 2 is not a name"), ("x\n\n", "line 2 is not a name"),
                     ("x\nc\n", "c: there is one with that name already"), ("a\nb\n", None)):
        t.file("new", new, t.home)
        t.type("R")
        t.see("1 dcedit")
        t.keys("Enter")
        t.see(f"Nothing was renamed: {why}" if why else "The names are as they were")
        assert t.names() == ["a", "b", "c"] and [t.read(n) for n in "abc"] == ["a", "b", "c"], t.names()
        t.gone("1 dcedit")
    t.file("bad", "", t.home)
    t.file("new", "x\ny\n", t.home)
    t.type("R")
    t.see("1 dcedit")
    t.keys("Enter")
    t.see("Nothing was renamed: the editor failed")
    os.remove(t.home + "/bad")
    t.type("R")
    t.see("1 dcedit")
    t.keys("C-Space", "x")              # the tab is closed instead
    t.see("Close dcedit?")
    t.type("y")
    t.gone("1 dcedit")
    assert t.names() == ["a", "b", "c"] and not os.listdir(t.home + "/tmp")


def test_new_file(t):
    t.file("a", "a")
    t.start()
    t.type("N")
    t.see("New file:")
    t.type("a")
    t.keys("Enter")
    t.see("there is one with that name already")
    assert t.read("a") == "a"
    t.type("N")
    t.type("b.txt")
    t.keys("Enter")
    t.see("2 of 2")
    assert t.read("b.txt") == ""
    t.type("u")
    t.wait(lambda: t.names() == ["a"], "not undone")


def test_last_line_of_the_files(t):
    t.file("a", "one\n")
    os.chmod(t.file("run", "#!/bin/sh\n"), 0o755)
    git(t, "init", "-b", "trunk")
    git(t, "add", ".")
    git(t, "commit", "-qm", "x")
    t.file("a", "two\n")
    t.start(w=160)
    t.see("trunk")
    t.keys("Up")                        # the message goes away
    last = lambda: t.screen().rstrip("\n").split("\n")[-1]
    t.wait(lambda: "Enter open  Space mark" in last() and "M changed" in last() and "undo" not in last(), "not this")
    t.keys("Down")
    t.see("Enter run")
    t.type("c")
    t.keys("Up")
    t.see("v paste")
    t.type(" ")
    t.see("c copy  x cut  d trash  R rename  i to the shell  + stage  Esc unmark")
    t.see("1 marked, 4 B")
    t.keys("Escape")
    t.gone("marked")
    t.type("M")
    t.see("+ stage  - unstage  m whole file")
    t.see("Esc all files")
    t.pick("a")
    t.keys("Up")
    t.see("Esc show all")


def test_find_many(t):
    for i in range(12):
        t.file(f"f{i}", "word\n" * 1000)
    t.start()
    t.type("F")
    t.type("word")
    t.keys("Enter")
    t.see("Only the first 5000 lines are shown")
    t.keys("End")
    t.keys("Escape")
    t.gone('"word"')
    t.type("F")
    t.type("-e")                        # a text, not an option
    t.keys("Enter")
    t.see("Not found: -e")


def test_no_git(t):
    settings(t, "git = no\n")
    t.file("a", "a")
    git(t, "init", "-b", "trunk")
    t.start()
    time.sleep(0.4)
    assert "trunk" not in t.screen()


def test_layout(t):
    t.file("data.json", "{}")
    os.mkdir(t.dir + "/sub")
    t.start()
    t.pick("data.json")
    t.keys("Enter")
    t.see("dcjson <")
    t.keys("C-Space", "s")
    t.see("1 dcjson\u00b7shell")
    t.see("\u2502$")
    t.type("cd sub")
    t.keys("Enter")
    t.keys("C-Space", "-")
    t.see("z zoom")
    t.keys("Escape")
    t.gone("z zoom")
    t.keys("C-Space", ":")
    t.type("save layout")
    t.see("Save the layout")
    t.keys("Enter")
    t.see("Name of the layout:")
    t.type("two words")
    t.keys("Enter")
    t.see("Saved. dcos @two words")
    t.keys("C-Space", "q")
    t.see("Quit, and")
    t.type("y")
    t.see("code 0 done")
    t.tmux("kill-server")
    saved = t.file(".config/dcos/layouts/x", "", t.home).replace("/x", "/two words")
    with open(saved) as f:
        text = f.read()
    assert "file = ~/work/data.json" in text and "in = ~/work/sub" in text and "tab = 1 / 2" in text and "show = 2" in text, text
    os.unlink(t.home + "/.config/dcos/layouts/x")
    assert subprocess.run([DCOS, "@"], env=t.env, text=True, capture_output=True).stdout == "two words\n"
    r = subprocess.run([DCOS, "@other"], env=t.env, text=True, capture_output=True)
    assert r.returncode == 2 and "no such layout" in r.stderr
    t.start("/ '@two words'", boot=False)
    t.see("~/work ")
    t.see("data.json>")
    t.see("Layout two words")
    t.type("pwd")
    t.keys("Enter")
    t.see("\u2502" + t.dir + "/sub")
    t.keys("C-Space", ":")              # again: the same programs
    t.type("two w")
    t.see("layout")
    t.keys("Enter")
    t.see("Layout two words")
    time.sleep(0.3)
    assert "2 " not in t.screen().split("\n")[0], t.screen()
    t.keys("C-Space", ":")
    t.type("two w")
    t.see("Del remove")
    t.keys("DC")
    t.see("Remove the layout two words?")
    t.type("y")
    t.see("is removed")
    assert not os.path.exists(saved)


def test_commands_of_shells_in_a_layout(t):
    t.program("ask", "#!/bin/sh\necho asked >> $HOME/count\necho \"<$*>\"\nread x\n")
    bash(t)                              # and sh in the next one
    t.window()
    t.start(w=160, h=40)
    t.see("1 shell")
    def shell(line, want):
        n = len(do_list(t))
        t.keys("C-Space", "$")
        t.wait(lambda: len(do_list(t)) == n + 1, "no shell")
        t.wait(lambda: do_list(t)[-1][2] == "idle", "not idle")
        t.type(line)
        t.keys("Enter")
        t.see(want)
    shell("dctop -x", "dctop <-x>")
    shell("ask 'two words' it\\'s", "<two words it's>")
    shell("ask piped | cat", "<piped>")
    def save(name):
        t.keys("C-Space", ":")
        t.type("save layout")
        t.see("Save the layout")
        t.keys("Enter")
        t.see("Name of the layout:")
        t.keys("C-u")
        t.type(name + "\n")
        t.see(f"Saved. dcos @{name}")
        with open(t.home + "/.config/dcos/layouts/" + name) as f:
            return f.read()
    text = save("first")
    assert text.count("typed = ") == 2 and "typed = dctop -x\nruns = yes\n" in text, text
    assert "typed = ask 'two words' 'it'\\''s'\n\n" in text, text
    n = lambda: len(t_read(t, "count").split())
    assert n() == 2
    def reopen():
        t.keys("C-Space", ":")
        t.type("first")
        t.see("Del remove")
        t.keys("Enter")
        t.see("Layout first")
        time.sleep(0.3)
        assert len(do_list(t)) == 4 and "Enter starts" not in t.screen(), t.screen()
    reopen()                             # all of them run: nothing new
    assert n() == 2, "it was run"
    t.keys("C-Space", "q")
    t.see("Quit, and")
    t.type("y")
    t.see("code 0 done")
    t.tmux("kill-server")
    t.start("@first", w=160, h=40, boot=False)
    t.see("Layout first. Enter starts the command that is written in the shell")
    t.wait(lambda: "dctop <-x>" in do(t, "read", "2")[1], "dctop does not run")
    t.wait(lambda: "$ ask 'two words' 'it'\\''s'" in do(t, "read", "3")[1], "not written")
    time.sleep(0.3)
    assert n() == 2, "it was run"
    assert len(do_list(t)) == 4, do_list(t)
    at = next(r[0] for r in do_list(t) if "ask" in do(t, "read", r[0])[1])
    do(t, "show", at)
    t.keys("Enter")
    t.see("<two words it's>")
    assert n() == 3
    reopen()
    again = save("second")
    assert again.count("typed = ") == 2, again


def t_read(t, name):
    with open(os.path.join(t.home, name)) as f:
        return f.read()


def test_layout_types_but_does_not_run(t):
    lines = ("dctop; touch BAD", "touch BAD", "dctop $(touch BAD)", "dctop\ttouch BAD\r")
    t.file(".config/dcos/layouts/x", "folder = ~/work\n" + "".join(
        f"\nprogram = shell\nin = ~/work\ntyped = {s}\nruns = yes\n" for s in lines), base=t.home)
    t.window()
    t.start("@x", w=160, h=40)
    t.see("Enter starts the command that is written in each shell")
    t.wait(lambda: len(do_list(t)) == 4, "not four")
    for i, s in enumerate(lines[:3]):
        t.wait(lambda: s in do(t, "read", str(i + 1))[1], f"not written: {s}")
    time.sleep(0.3)
    assert "touch" not in do(t, "read", "4")[1]
    assert not os.path.exists(t.dir + "/BAD") and all(r[2] == "idle" for r in do_list(t)), do_list(t)
    t.keys("C-Space", ":")               # again: the same shells
    t.type("x")
    t.see("Del remove")
    t.keys("Enter")
    t.gone("Enter starts")
    time.sleep(0.3)
    assert len(do_list(t)) == 4 and do(t, "read", "2")[1].count("touch") == 1, do(t, "read", "2")


def test_layout_that_does_not_fit_any_more(t):
    t.file(".config/dcos/layouts/a", f"folder = {t.dir}\nsplit = x\nprogram = dcmon\nprogram = dctop\nnonsense\nshow = 1 9\nkeys = lower\n", t.home)
    t.file(".config/dcos/layouts/b", "folder = /not/there\nprogram = dctop\n", t.home)
    t.start("@a")
    t.see("Layout a: 1 of its programs could not be started")
    t.see("1 dctop")
    t.keys("C-Space", ":")
    t.type("b")
    t.keys("C-u")
    t.type("b")
    t.wait(lambda: re.search(r"b +layout", t.screen()), "no layout")
    while not re.search(r"^.*\bb +layout", t.screen(), re.M):
        t.keys("Down")
    t.keys("Escape")


def test_bookmarks_and_last_folders(t):
    for d in ("alpha", "beta"):
        os.mkdir(f"{t.dir}/{d}")
    t.start("alpha")
    t.type("b")
    t.see("Bookmarked")
    t.keys("BSpace")
    t.see("~/work ")
    t.type(":")
    t.wait(lambda: re.search(r"~/work/alpha +bookmark", t.screen()), "no bookmark")
    t.type("work/alp")
    t.keys("Enter")
    t.gone(" Find ")
    t.see("~/work/alpha ")
    t.keys("BSpace", "Down")
    t.keys("Enter")
    t.see("~/work/beta ")
    t.type("$")                         # that is using it
    t.see("1 shell")
    t.type("exit")
    t.keys("Enter")
    t.see("Enter open")
    t.keys("BSpace")
    t.see("~/work ")
    t.type(":")
    t.wait(lambda: re.search(r"~/work/beta +used", t.screen()), "not among the last ones")
    t.type("work/alpha")
    t.see("Del remove")
    t.keys("DC")
    t.wait(lambda: not re.search(r"bookmark", t.screen()), "still there")
    t.keys("Escape")
    with open(t.home + "/.config/dcos/bookmarks") as f:
        assert f.read() == ""


def border(t):
    """The column of the line beside the panel."""
    row = t.screen().split("\n")[3].rstrip()
    return row[:-1].rfind("\u2502")      # not the right side of its frame


def head(t, name, right):
    """Waits for the line that a part of the panel begins with. It goes from edge to edge."""
    t.wait(lambda: re.search(f"[\u251c\u256d]\u25be {re.escape(name)} \u2500+ {right} \u2500[\u2524\u256e]$", t.screen(), re.M), f"no line for {name}")


def test_files_as_a_tab(t):
    t.file("a.json", '{"key": 1}')
    t.file("b.txt", "words of b\n")
    t.window()
    t.start(h=36)
    t.see("$")
    t.type("echo so-$((40+2))\n")
    t.see("so-42")
    assert "1 shell \u00d7" in tab_row(t)
    t.keys("C-Space", "f")
    t.see('"key": 1')                    # the preview is beside them
    t.see("PROGRAMS")                    # the panel stays
    rows = t.screen().split("\n")
    assert rows[1].startswith(" ~/work") and "~/work" not in rows[0], rows[:2]
    assert "so-42" not in t.screen() and " Files " not in t.screen()
    assert "1 shell \u00d7" not in tab_row(t) and "1 shell" in tab_row(t)
    x, y = at(t, "b.txt")
    click(t, x, y)
    t.see("words of b")
    side = lambda: t.screen().split("\n")[y].index("\u2502", x)
    was = side()
    t.type(f"\x1b[<0;{was + 1};9M\x1b[<32;{was + 11};9M\x1b[<0;{was + 11};9m")
    t.wait(lambda: abs(side() - was - 10) <= 1, "the line did not move")
    border = lambda: t.screen().split("\n")[y].rstrip()[:-1].rindex("\u2502")
    was = border()
    t.type(f"\x1b[<0;{was + 1};9M\x1b[<32;{was - 4};9M\x1b[<0;{was - 4};9m")   # that of the panel
    t.wait(lambda: border() == was - 5, "the border of the panel did not move")
    t.keys("Escape")
    t.see("so-42")
    click(t, 2, 0)
    t.see("words of b")
    click(t, at(t, "1 shell")[0], 0)     # as any tab
    t.see("so-42")
    t.keys("C-Space", "v")               # over two programs too
    t.see("1 shell\u00b7shell \u00d7")
    t.keys("C-Space", "f")
    t.see("words of b")
    assert not names_seen(t), t.screen()
    t.keys("Home", "Enter")
    t.see("dcjson <")
    t.keys("C-Space", "1")
    t.wait(lambda: len(names_seen(t)) == 2, "not two")


def test_welcome_goes_by_itself(t):
    t.window("files = window\n")
    t.start(h=36)
    last = lambda *a: t.screen(*a).rstrip("\n").split("\n")[-1]
    begin = lambda: last("-e").split("Ctrl+Space")[0]
    t.wait(lambda: re.match(r" Ctrl\+Space +3 of 14 dc programs ready", last()), "no welcome")
    assert "dcos 0." not in last(), last()
    at, colors = last().index("3 of 14"), begin()
    assert abs(at + 13 - 60) <= 1, last()        # in the middle of 120
    t.type("true\n")                     # a key does not take it away
    time.sleep(2)
    assert "programs ready" in last(), last()
    t.gone("dc programs ready")
    assert re.match(r" Ctrl\+Space +dcos 0\.", last()), last()
    assert begin() == colors, (begin(), colors)  # what is at the left stays as it was


def test_files_in_a_window(t):
    t.file("a.json", '{"key": 1}')
    t.file("b.txt", "words of b\n")
    t.window("files = window\n")
    t.start(h=36)
    t.see("$")
    t.see("dc programs ready")
    assert " 0 files  1 shell" in tab_row(t) and "a.json" not in t.screen()
    assert "~/work" in tab_row(t) and re.search(r"\d\d:\d\d$", tab_row(t).rstrip())
    t.type("echo so-$((40+2))\n")
    t.see("so-42")
    t.keys("C-Space", "f")
    t.see("\u2500 Files \u2500")
    t.see('"key": 1')                    # the preview is beside them
    t.keys("Down")
    t.see("words of b")
    t.see("so-42")                       # and the program behind
    t.keys("Escape")
    t.gone(" Files ")
    t.type("echo x-$((40+3))\n")         # the keys go to the shell again
    t.see("x-43")
    for close in ("q", "Tab"):
        t.keys("C-Space", "Tab")
        t.see(" Files ")
        t.keys(close)
        t.gone(" Files ")
    t.keys("C-Space", "0")
    t.see(" Files ")
    t.keys("Home", "Enter")              # opens a program and closes the window
    t.see("dcjson <")
    assert " Files " not in t.screen()
    t.keys("C-Space", "f")
    t.see(" Files ")
    t.keys("Space")                      # Esc first clears what is marked
    t.see("1 marked")
    t.keys("Escape")
    t.gone("1 marked")
    assert " Files " in t.screen()
    t.keys("Escape")
    t.gone(" Files ")
    t.keys("C-Space", ":")               # what needs the files opens them, the rest does not
    t.type("new folder")
    t.keys("Enter")
    t.see("New folder:")
    t.type("made")
    t.keys("Enter")
    t.see("made/")
    t.keys("Escape")
    t.gone(" Files ")
    t.keys("C-Space", ":")
    t.type("theme")
    t.keys("Enter")
    t.see("midnight")
    t.keys("Escape")
    t.gone("midnight")
    assert " Files " not in t.screen()


def test_files_window_without_programs(t):
    t.file("a.txt")
    t.window("files = window\n")
    t.start()
    t.type("exit\n")
    t.see(" Files ")                      # there is nothing else to look at
    t.see("a.txt")
    t.keys("Escape")
    time.sleep(0.2)
    assert " Files " in t.screen() and "Esc closes" not in t.screen()
    t.keys("q")
    t.see("code 0 done")


def test_files_window_with_the_mouse(t):
    t.file("a.txt", "first\n")
    t.file("b.txt", "second\n")
    t.file("c/d.txt")
    t.window("files = window\n")
    t.start(h=36)
    t.see("1 shell")
    click(t, 2, 0)                       # the tab opens it
    t.see(" Files ")
    x, y = at(t, "b.txt")
    click(t, x, y)
    t.see("second")
    click(t, *at(t, "\u25b8"))
    t.see("d.txt")
    side = lambda: t.screen().split("\n")[y].index("\u2502", x)
    was = side()
    t.type(f"\x1b[<0;{was + 1};9M\x1b[<32;{was + 9};9M\x1b[<32;{was + 11};9M\x1b[<0;{was + 11};9m")
    t.wait(lambda: abs(side() - was - 10) <= 1, "the border did not move")
    t.wait(lambda: "split = " in t.config(), "not saved")
    assert "panel_width" not in t.config()
    click(t, 1, 33)                      # beside it
    t.gone(" Files ")
    click(t, at(t, "~/work")[0], 0)
    t.see(" Files ")
    x, y = at(t, "a.txt")
    click(t, x, y)
    click(t, x, y)                       # twice: opens
    t.see("dcedit <")
    assert " Files " not in t.screen()


def test_files_window_in_a_narrow_one(t):
    t.file("a.txt", "inside\n")
    t.window()
    t.start(w=60, h=20)
    t.keys("C-Space", "f")
    t.see("a.txt")
    assert "inside" not in t.screen() and "CPU" not in t.screen()
    put_panel(t, "Down")
    t.see("CPU")
    t.tmux("resize-window", "-t", "t", "-x", "45", "-y", "12")
    t.gone("CPU")
    t.see("a.txt")
    t.keys("Escape")
    t.see("1 shell")


def test_files_arrangement_changes(t):
    t.file("a.txt", "inside\n")
    t.window()
    t.start()
    t.see("1 shell")
    for say, name in (("The files are in a window", "window"), ("The files are at the left side", "side"), ("The files are a tab", "tab")):
        t.keys("C-Space", ":")
        t.type("files as a tab")
        t.keys("Enter")
        t.see(say)
        assert ("a.txt" in t.screen()) == (name == "side")
        assert f"files = {name}\n" in open(t.home + "/.config/dcos/config").read()


def test_panel(t):
    t.file("a.json", "{}")
    t.window()
    with_top_in_window(t)
    for name in ("CPU", "MEM", "DISK", "NET", "PROGRAMS"):
        t.see(name)
    assert border(t) == 93
    t.see("dctop <> 28 93")
    rows = t.screen().split("\n")
    assert [re.sub(r" +[\d.]+%$", "", r).split() for r in side(t) if re.match(r" \d ", r)] == [["1", "shell", "work"], ["2", "dctop"]]
    assert "CPU" not in rows[29]         # and not on the last line too
    cpu = next(i for i, r in enumerate(rows) if r[94:].startswith(" CPU"))
    assert cpu == 2 and rows[3][94:].startswith(" MEM") and rows[4][94:].startswith(" DISK")
    assert rows[1][93:] == "\u256d\u25be SYSTEM " + "\u2500" * 16 + "\u256e"
    k = next(i for i, r in enumerate(rows) if "PROGRAMS" in r)
    assert k < 9 and rows[k][93:] == "\u251c\u25be PROGRAMS " + "\u2500" * 14 + "\u2524" and rows[k + 2][94:].startswith(" 2 dctop")
    assert rows[28][93:] == "\u2570" + "\u2500" * 25 + "\u256f"
    t.keys("C-Space", "z")               # it has the whole window already
    t.see("It is alone here already")
    assert border(t) == 93
    put_panel(t, "Down")
    t.see("size 25 120")
    assert "PROGRAMS" not in t.screen()
    put_panel(t, "Down")
    t.see("size 28 120")
    t.type("k")
    t.see("CPU")                         # then it is on the last line
    assert "CPU" in t.screen().split("\n")[29]


def test_zoom_is_told(t):
    last = lambda: t.screen().rstrip("\n").split("\n")[-1]
    t.window()
    t.start(w=130, h=40)
    t.see("1 shell")
    assert "ZOOM" not in last()
    t.keys("C-Space", "s")
    t.wait(lambda: len(names_seen(t)) == 2, "not two")
    t.keys("C-Space", "v")
    t.wait(lambda: len(names_seen(t)) == 3, "not three")
    t.keys("C-Space", "z")
    t.wait(lambda: re.search(r"Ctrl\+Space +ZOOM +2 hidden, z brings them back +dcos 0", last()), "not told")
    t.keys("C-Space")
    t.see("z unzoom")
    t.keys("Escape")
    t.gone("z unzoom")
    for w, want in ((80, r"ZOOM +2 hidden +dcos 0"), (44, r"ZOOM"), (130, r"ZOOM +2 hidden, z brings them back")):
        t.tmux("resize-window", "-t", "t", "-x", str(w), "-y", "40")
        t.wait(lambda: re.search(r"Ctrl\+Space +" + want, last()), f"not told with {w} columns")
    x, y = at(t, "ZOOM")
    click(t, x, y)                       # as the key does
    t.wait(lambda: len(names_seen(t)) == 3 and "ZOOM" not in last(), "not three again")
    t.keys("C-Space", "z")
    t.wait(lambda: "ZOOM" in last(), "not told again")
    t.keys("C-Space", "z")
    t.wait(lambda: "ZOOM" not in last(), "still told")


def test_whole_window_without_the_panel(t):
    t.window("zoom_panel = no\n")
    with_top_in_window(t)
    t.see("dctop <> 28 93")
    t.keys("C-Space", "z")
    t.see("size 28 120")
    t.keys("C-Space", "i")
    t.see("size 28 93")                  # to be moved it is seen
    t.keys("Escape")
    t.see("size 28 120")
    put_panel(t, "Down")
    t.see("size 25 120")
    assert "panel = low\n" in raw_config(t) and "zoom_panel = yes\n" in raw_config(t)


def with_top_in_window(t, **a):
    t.start(**a)
    t.see("1 shell")
    t.keys("C-Space", "a")
    t.see("/ search ")
    t.type("/dctop")
    t.keys("Enter")
    t.see("dctop <>")


def test_programs_by_a_letter(t):
    for name in ("dcamp", "dctop", "dcedit"):
        t.program(name)
    t.file("a.txt", "words\n")
    t.file(".config/dcos/apps", "[lazy]\ncommand = dctop lazy\n", t.home)
    t.window()
    t.start()
    t.keys("C-Space", "a")
    t.see("letter: a new tab, CAPITAL: this tab")
    t.type("k")                          # nothing has it
    time.sleep(.2)
    t.see("/ search ")
    t.type("a")
    t.see("2 dcamp")
    t.keys("C-Space", "a")
    t.see("/ search ")
    t.type("t")
    t.see("3 dctop")
    t.keys("C-Space", "a")
    t.see("/ search ")
    t.type("a")                          # it runs already
    t.wait(lambda: "2 dcamp \u00d7" in tab_row(t) and "4 dc" not in tab_row(t), "not shown")
    t.keys("C-Space", "a")
    t.see("/ search ")
    t.type("s")
    t.see("dcsaver is not installed")
    t.keys("C-Space", "a")
    t.see("/ search ")
    t.type("/laz")
    t.see("/laz")
    t.keys("Escape")                     # first the search, then the list
    t.see("/ search ")
    t.type("/laz")
    t.keys("Enter")
    t.see("4 lazy")
    t.see("dctop <lazy>")
    t.keys("C-Space", "f")
    t.see("a.txt")
    t.type("/a.txt")
    t.keys("Enter")
    t.type("o")
    t.see("Open with")
    t.type("e")
    t.see("5 dcedit")
    t.see("a.txt>")


def own_list(t):
    t.keys("C-Space", "a")
    t.see("letter: a new tab")
    t.keys("Tab")
    t.see("n add")


def apps_text(t):
    path = t.home + "/.config/dcos/apps"
    return open(path).read() if os.path.exists(path) else ""


def test_list_of_own_programs(t):
    t.program("mytop")
    t.window()
    t.start(w=130, h=40)
    t.see("1 shell")
    own_list(t)
    t.see("None yet. n adds one, such as top")
    assert "Text editor" not in t.screen(), t.screen()
    t.type("t")                          # letters start nothing here
    t.keys("Enter", "Delete", "Space")
    time.sleep(.3)
    t.see("None yet")
    t.type("n")
    t.see("Command of the program, such as top:")
    t.type("nosuchthing -x\n")
    t.see("There is no program nosuchthing")
    t.see("None yet")
    assert apps_text(t) == ""
    t.type("n")
    t.see("Command of the program")
    t.keys("Escape")                     # back to the list
    t.see("None yet")
    t.type("n")
    t.type("mytop fast 'a b'\n")
    t.see("What it does, in a few words:")
    t.type("Fast one\n")
    t.see("mytop is in the list")
    t.wait(lambda: re.search(r"mytop +(OK|✓) +Fast one", t.screen()), "not in the order")
    assert apps_text(t).startswith("# Custom programs")
    assert apps_text(t).endswith("\n[mytop]\ncommand = mytop fast 'a b'\nabout = Fast one\n"), apps_text(t)
    t.type("n")
    t.type("mytop fast 'a b'\n")
    t.see("mytop fast 'a b' is already in the list")
    t.type("n")
    t.type("dctop\n")
    t.see("dctop is already in the list of the dc programs")
    t.type("n")                          # another with the same program
    t.type("mytop slow\n")
    t.see("What it does")
    t.keys("Enter")                      # it need not be told
    t.see("mytop slow is in the list")
    t.wait(lambda: re.search(r"mytop slow +(OK|✓) +mytop slow", t.screen()), "not told")
    assert apps_text(t).endswith("\n[mytop slow]\ncommand = mytop slow\n"), apps_text(t)
    t.type("n")
    t.type("env X=1 mytop [x] a long command that goes on\n\n")
    t.see("env X=1 mytop  x  a long comma is in the list")
    t.keys("Delete")
    t.type("y")
    t.see("is not in the list any more")
    t.keys("End")
    t.keys("Enter")                      # the new one is chosen
    t.see("mytop <slow>")
    t.see("2 mytop slow")
    own_list(t)
    t.keys("Down", "Up", "Enter")
    t.see("mytop <fast a b>")
    t.see("3 mytop")
    n = len(do_list(t))
    own_list(t)
    t.keys("Down", "Space")              # on this tab
    t.wait(lambda: len(do_list(t)) == n + 1, "not started")
    ordered(t, "shell", "mytop slow", "mytop+mytop slow")
    t.tmux("kill-server")
    t.start(boot=False, w=130, h=40)     # they are there the next time
    t.see("1 shell")
    own_list(t)
    t.see("mytop slow")


def test_own_programs_are_removed(t):
    t.program("mytop")
    t.file(".config/dcos/apps", "# mine\n[one]\ncommand = mytop 1\n# of one\nabout = First\n\n# of two\n"
           "[two]\ncommand = mytop 2\n\n[three]\ncommand = mytop 3\n# the end", t.home)
    os.chmod(t.home + "/.config/dcos/apps", 0o600)
    os.rename(t.home + "/.config/dcos/apps", t.home + "/real")
    os.symlink(t.home + "/real", t.home + "/.config/dcos/apps")
    t.window()
    t.start(w=130, h=40)
    t.see("1 shell")
    own_list(t)
    t.see("First")
    t.keys("Delete")
    t.see("Take one out of the list?")
    t.type("n")
    t.see("First")
    t.keys("Delete")
    t.type("y")
    t.see("one is not in the list any more")
    t.gone("First")
    assert apps_text(t) == ("# mine\n\n# of two\n[two]\ncommand = mytop 2\n\n[three]\ncommand = mytop 3\n# the end")
    t.keys("End", "Delete")
    t.see("Take three out")
    t.type("y")
    t.see("three is not")
    assert apps_text(t) == "# mine\n\n# of two\n[two]\ncommand = mytop 2\n\n# the end"
    t.type("n")
    t.type("mytop 4\n\n")
    t.see("mytop is in the list")
    assert apps_text(t).endswith("\n# the end\n\n[mytop]\ncommand = mytop 4\n"), apps_text(t)
    assert os.path.islink(t.home + "/.config/dcos/apps")
    assert os.stat(t.home + "/real").st_mode & 0o777 == 0o600


def test_both_lists(t):
    for name in ("mytop", "dcedit"):
        t.program(name)
    t.file(".config/dcos/apps", "[dcxyz]\ncommand = mytop x\n[other]\ncommand = mytop y\n", t.home)
    t.window()
    t.start(w=130, h=40)
    t.see("1 shell")
    t.keys("C-Space", "a")
    t.see("letter: a new tab")
    assert "dcxyz" not in t.screen(), t.screen()
    t.keys("Tab")
    t.see("dcxyz")
    assert "Text editor" not in t.screen(), t.screen()
    t.keys("Tab")
    t.see("Text editor")
    t.type("/mytop")                     # a search finds from both
    t.see("dcxyz")
    t.see("other")
    t.keys("Escape")
    t.see("letter: a new tab")
    at = next((i, l.index("custom")) for i, l in enumerate(t.screen().split("\n")) if "custom" in l)
    click(t, at[1] + 2, at[0])
    t.see("n add")
    click(t, at[1] - 5, at[0])
    t.see("letter: a new tab")
    t.type("x")                          # the letter of an own dc program works
    t.see("mytop <x>")
    t.keys("C-Space", "a", "Down", "Down", "Up", "Up", "Enter")
    t.see("3 dcedit")                    # the arrows start a dc program too
    t.keys("C-Space", ":")
    t.type("custom")
    t.see("Custom programs: start, add, remove")
    t.keys("Enter")
    t.see("n add")
    t.type("e")                          # the file, and what is saved is in use
    t.see("dcos/apps>")
    t.file(".config/dcos/apps", "[later]\ncommand = mytop z\n", t.home)
    own_list(t)
    t.see("later")
    assert "other" not in t.screen(), t.screen()
    t.keys("Escape")
    t.gone("n add")
    t.keys("C-Space", "A")
    t.see("Replace the program")
    t.keys("Tab", "Enter")
    t.see("Close dcedit and start later in its place?")
    t.type("y")
    t.see("mytop <z>")


def test_programs_on_this_tab(t):
    t.program("dcrss")
    t.window()
    t.start(w=160, h=40)
    t.see("1 shell")
    t.keys("C-Space", "a")
    t.see("/ search ")
    t.type("t")
    t.see("2 dctop \u00d7")
    def add(*keys):
        n = len(do_list(t))
        t.keys("C-Space", "a")
        t.see("/ search ")
        t.keys(*keys)
        t.wait(lambda: len(do_list(t)) == n + 1, f"{keys} started nothing")
    add("R")                             # beside it
    t.see("2 dctop\u00b7dcrss \u00d7")
    t.keys("C-Space", "1")
    t.see("1 shell \u00d7")
    add("T")                             # another one, though it runs on tab 2
    ordered(t, "shell+dctop", "dctop+dcrss")
    t.see("1 shell\u00b7dctop \u00d7 2 dctop\u00b7dcrss".replace(" 2", "  2"))
    t.see("dctop <>")                    # it reads the keys now
    t.type("k")
    t.see("key k")
    t.keys("C-Space", "a")               # the one on this tab is shown
    t.see("/ search ")
    t.type("t")
    t.see("key k")
    assert next(r[0] for r in do_list(t) if r[4] == "*") == "1.2"
    t.keys("C-Space", ":")               # the same from the search
    t.type("dcjson")
    t.wait(lambda: re.search(r"\u2502 +dcjson ", t.screen()), "not found")
    t.keys("Tab")
    t.wait(lambda: order(t)[0].count("+") == 2, "not on this tab")
    add("Space")                         # the first one of the list
    t.keys("C-Space", "a")
    t.see("/ search ")
    t.type("T")
    t.see("There are 4 programs on")
    assert len(do_list(t)) == 6
    was = sorted(order(t))
    t.keys("C-Space", ":")
    t.type("save layout")
    t.see("Save the layout")
    t.keys("Enter")
    t.see("Name of the layout:")
    t.type("both\n")
    t.see("Saved.")
    t.keys("C-Space", "q")
    t.see("Quit, and")
    t.type("y")
    t.see("code 0 done")
    t.tmux("kill-server")
    t.start("@both", w=160, h=40, boot=False)
    t.see("Layout both")
    t.wait(lambda: sorted(order(t)) == was, "not the same programs twice")


def test_replace_a_program(t):
    t.program("dcrss")
    t.window()
    t.start(w=160, h=40)
    t.see("$")
    def put(key):
        t.keys("C-Space", "A")
        t.see("Replace the program")
        t.type(key)
    do(t, "run", "dctop")
    t.see("2 dctop \u00d7")
    for key in "vs":
        n = len(do_list(t))
        t.keys("C-Space", key)
        t.wait(lambda: len(do_list(t)) == n + 1, "not divided")
        t.wait(lambda: do_list(t)[-1][2] == "idle", "no shell")
    group(t, 2, "work")
    t.keys("C-Space", ">")
    t.see("z zoom")
    t.keys("Escape")
    t.gone("z zoom")
    places = lambda: [n[:2] for n in names_seen(t)]
    was = places()
    t.keys("C-Space", "Up")
    t.wait(lambda: next(r[0] for r in do_list(t) if r[4] == "*") == "2.2", "not there")
    put("r")                             # an idle shell goes without asking
    ordered(t, "shell", "dctop+dcrss+shell")
    t.wait(lambda: places() == was, "the places changed")
    t.see("\u258cwork 2 dctop\u00b7dcrss\u00b7shell \u00d7")
    t.see("dcrss <>")                    # now it reads the keys
    t.type("k")
    t.see("key k")
    put("t")                             # it runs on this tab too, and a new one comes
    t.see("Close dcrss and start dctop in its place?")
    t.type("n")
    t.gone("Close dcrss")
    ordered(t, "shell", "dctop+dcrss+shell")
    put("t")
    t.see("Close dcrss and start")
    t.type("y")
    ordered(t, "shell", "dctop+dctop+shell")
    t.wait(lambda: places() == was, "the places changed")
    put("s")
    t.see("dcsaver is not installed")
    ordered(t, "shell", "dctop+dctop+shell")
    t.keys("C-Space", "z")
    t.wait(lambda: not names_seen(t), "not alone")
    put("r")
    t.see("in its place?")
    t.type("y")
    t.see("dcrss <>")
    assert not names_seen(t), t.screen()  # still in the whole window
    t.keys("C-Space", "z")
    t.wait(lambda: places() == was, "the places changed")
    t.keys("C-Space", "1")
    t.see("1 shell \u00d7")
    put("/dcj")
    t.keys("Enter")                      # the only one on its tab
    t.see("1 dcjson \u00d7")
    ordered(t, "dcjson", "dctop+dcrss+shell")
    t.keys("C-Space", "A")
    t.see("Replace the program")
    do(t, "close", "1")                  # refused or not, the list stays usable
    t.keys("Escape")
    t.gone("Replace the program")
    for i in range(3, 10):
        do(t, "run", "shell")
        t.see(f"{i} shell")
    put("r")                             # there are nine tabs, and it needs none
    t.see("9 dcrss \u00d7")
    assert len(order(t)) == 9


def test_names_of_programs_on_the_tabs(t):
    t.window()
    t.start(w=160, h=40)
    t.see("1 shell")
    programs(t, 2)
    for name in ("p1", "p2"):
        do(t, "show", name)
        do(t, "split")
    t.see("2 p1\u00b7shell  3 p2\u00b7shell \u00d7")
    t.type("dctop\n")                    # a shell tells what is used in it
    t.see("3 p2\u00b7dctop \u00d7")
    t.keys("C-Space", "1")
    for w, want in ((160, "2 p1\u00b7shell  3 p2\u00b7dctop"), (50, "2 shell +1  3 shell: dctop +1"), (160, "2 p1\u00b7shell")):
        t.tmux("resize-window", "-t", "t", "-x", str(w), "-y", "40")
        t.see(want)
    do(t, "show", "3")
    do(t, "beside")
    t.see("3 p2\u00b7dctop\u00b7shell \u00d7")
    t.keys("C-Space", "2")
    t.see("3 p2\u00b7dctop\u00b7shell")
    t.tmux("resize-window", "-t", "t", "-x", "70", "-y", "40")
    t.see("2 p1\u00b7shell \u00d7  3 shell +2")   # the chosen one first
    t.tmux("resize-window", "-t", "t", "-x", "160", "-y", "40")
    t.keys("C-Space", "r")
    t.see("Name of the tab:")
    t.type("work\n")
    t.see("2 work \u00d7")
    assert "work +" not in first_row(t)


def test_panel_has_the_names_of_tabs(t):
    t.window()
    t.start(w=130, h=40)
    t.see("$")
    listed = lambda: [" ".join(re.sub(r" +[\d.]+%$", "", r[104:].rstrip(" \u2502")).split()) for r in t.screen().split("\n")[1:] if re.match(r"\u2502[ \u258c]", r[103:])
                      and re.search("shell|server|logs", r[103:])]
    def name(text):
        t.keys("C-Space", "r")
        t.see("Name of the tab:")
        t.keys("C-u")
        t.type(text + "\n")
        t.gone("Name of the tab:")
    name("logs")                         # alone the program has it
    t.wait(lambda: listed() == ["1 logs work"], "not the name of the one")
    t.keys("C-Space", "$")
    t.see("2 shell \u00d7")
    t.keys("C-Space", "s")
    t.see("2 shell\u00b7shell")
    t.wait(lambda: listed() == ["1 logs work", "2 shell work", "shell work"], "not three")
    name("server")
    t.wait(lambda: listed() == ["1 logs work", "2 server", "shell work", "shell work"], "no line for the name")
    t.keys("C-Space", "1")
    t.see("1 logs \u00d7")
    x = 107
    y = next(i for i, r in enumerate(t.screen().split("\n")) if i and "2 server" in r[103:])
    click(t, x, y)                       # goes to the tab
    t.see("2 server \u00d7")
    click(t, x, y + 1)                   # and the lines below it are still of the programs
    t.wait(lambda: names_seen(t)[0][1] >= 0 and "shell work \u00d7" in t.screen().split("\n")[1], "not the first one")
    click(t, x, y, 1)
    t.see("Close server and all 2 programs there?")
    t.type("n")
    t.gone("Close server")
    # In a low window the name gives way before anything else does.
    t.tmux("resize-window", "-t", "t", "-x", "130", "-y", "12")
    t.wait(lambda: listed() == ["1 logs work", "2 shell work", "shell work"], "the name takes the room of others")
    t.tmux("resize-window", "-t", "t", "-x", "130", "-y", "40")
    t.wait(lambda: len(listed()) == 4, "not back")
    name("")
    t.wait(lambda: listed() == ["1 logs work", "2 shell work", "shell work"], "the name is still there")


def test_date_and_time(t):
    t.window()
    t.start()
    date = r"(Mon|Tue|Wed|Thu|Fri|Sat|Sun) [ \d]\d [A-Z][a-z][a-z] \d\d:\d\d$"
    row = lambda: t.screen().split("\n")[0].rstrip()
    t.wait(lambda: re.search("~/work  " + date, row()), "no date")
    for i in range(6):
        t.keys("C-Space", "$")
    t.wait(lambda: "7 shell" in row(), "not seven")
    t.tmux("resize-window", "-t", "t", "-x", "92", "-y", "30")
    t.wait(lambda: re.search(r"\d\d:\d\d$", row()) and not re.search(date, row()), "the date takes the room")


def test_panel_with_the_mouse(t):
    t.program("dcmon")
    t.window()
    with_top_in_window(t)
    click(t, *at(t, "shell work"))
    t.wait(lambda: "1 shell \u00d7" in tab_row(t), "not the shell")
    click(t, *at(t, "MEM"))
    t.see("dcmon <>")
    t.type("\x1b[<0;94;9M\x1b[<32;90;9M\x1b[<32;84;9M\x1b[<0;84;9m")
    t.wait(lambda: border(t) == 83, "the border did not move")
    t.see("size 28 83")
    t.wait(lambda: t.config() == "panel_width = 36\n", "not saved")
    t.keys("C-Space", ">", "Escape")
    t.wait(lambda: border(t) == 86, "the keys do not move it")
    t.wait(lambda: t.config() == "panel_width = 33\n", "not saved")
    click(t, 90, next(i for i, r in enumerate(t.screen().split("\n")) if i and "2 dctop" in r[87:]), 1)
    t.see("Close dctop?")


def test_parts_of_the_panel_fold(t):
    d = Docker(t, dict(WELL))
    clock_file(t, 84)
    t.window()
    t.start(h=40)
    head(t, "DCDOCKER", "2/5")
    head(t, "\u25cf DCBOARD", "1:24")
    rows = [r.split() for r in side(t)]
    heads = [i for i, r in enumerate(rows) if r and r[0] == "\u25be"]
    assert len(heads) == 4 and all(not rows[i - 1] for i in heads[1:]), rows     # an empty line above each
    saved = lambda: re.findall("^panel_folded = (.*)$", open(t.home + "/.config/dcos/config").read(), re.M)
    x, y = at(t, "DCDOCKER")
    click(t, x, y)
    t.gone("all is well")
    t.see("\u251c\u25b8 DCDOCKER ")
    t.wait(lambda: saved() == ["docker"], "not saved")
    assert "2/5" in t.screen() and at(t, "DCDOCKER")[1] == 37, t.screen()
    click(t, *at(t, "SYSTEM"))
    t.gone(" MEM ")
    t.wait(lambda: re.search(r"\u25b8 SYSTEM \u2500+ CPU \d+% \u2500", t.screen()), "no load on the folded line")
    assert saved() == ["system docker"], t.screen()
    click(t, at(t, "1:24")[0], at(t, "1:24")[1])     # any place on the line
    t.gone("SPARK-42")
    t.keys("C-Space", ":")
    t.type("open the programs")
    t.see("Panel: fold or open the programs")
    t.keys("Enter")
    t.see("\u25b8 PROGRAMS")
    t.wait(lambda: saved() == ["system docker task programs"], "not saved")
    assert "The new settings" not in t.screen()
    rows = side(t)
    assert "PROGRAMS" in rows[2] and rows[2].endswith(" 1 \u2500\u2524"), rows
    assert "DCBOARD" in rows[36] and "DCDOCKER" in rows[37], rows                # at the bottom
    t.tmux("kill-server")
    t.start("--temp", boot=False, h=40)               # it is remembered
    t.see("\u25b8 DCDOCKER")
    t.see("\u25b8 SYSTEM")
    assert " MEM " not in t.screen() and "SPARK-42" not in t.screen()
    t.tmux("resize-window", "-t", "t", "-x", "120", "-y", "10")
    t.wait(lambda: "\u25b8 PROGRAMS" in t.screen() and len(t.screen().rstrip().split("\n")) <= 10, "not in a low window")
    t.tmux("resize-window", "-t", "t", "-x", "120", "-y", "40")
    t.wait(lambda: at(t, "DCDOCKER")[1] == 37, "not high")
    for name in ("SYSTEM", "DCDOCKER", "DCBOARD", "PROGRAMS"):
        click(t, *at(t, name))
        t.see("\u25be " + ("\u25cf " if name == "DCBOARD" else "") + name)
    t.see("all is well")
    t.see("SPARK-42")
    t.wait(lambda: saved() == ["none"], "not saved")
    d.s.close()


FOLIO = '''[
  {"symbol":"NIGHT","currency":"USDT","source":"Binance","price":0.04013,"change_24h_percent":3.61,"updated":1,"amount":5000,"value":200.65,"value_change_24h":6.99,"error":null},
  {"symbol":"ETH","currency":"USDT","source":"Binance","price":2411.5,"change_24h_percent":1.2,"updated":1,"error":null},
  {"symbol":"BTC","currency":"USDT","source":"Kraken \\"}]","price":43339.61,"change_24h_percent":-4.3,"updated":1,"amount":0.05,"value":2166.98,"value_change_24h":-97.37,"error":null},
  {"symbol":"GONE","currency":"USDT","source":null,"price":null,"change_24h_percent":null,"updated":null,"amount":5,"value":null,"value_change_24h":null,"error":"no such coin"},
  {"symbol":"EUR","currency":"usd","source":null,"price":1.05,"change_24h_percent":null,"updated":null,"amount":800,"value":840,"value_change_24h":null,"error":null}
]'''


def test_coins_on_the_panel(t):
    t.program("dcfolio", """#!/bin/sh
[ "$1" = --json ] || exec sh -c 'echo "dcfolio <$*>"; exec sleep 60'
echo asked >> "$HOME/asked"
cat "$HOME/answer"
exit 1
""")
    t.file("answer", FOLIO, t.home)
    t.file(".config/dcfolio/config", "#coin = btc hold=1\ncoin = night\nasset = eur hold=800\n", t.home)
    t.window()
    t.start(h=40)
    t.see("PROGRAMS")
    time.sleep(1)
    assert not os.path.exists(t.home + "/asked") and "DCFOLIO" not in t.screen()      # nothing is owned: it is not run
    t.tmux("kill-server")
    t.file(".config/dcfolio/config", "coin = btc hold=0.05\ncoin = night hold=5000\n", t.home)
    t.start("--temp", boot=False, h=40)
    head(t, "DCFOLIO", "-3.68%")
    k = at(t, "DCFOLIO")[1]
    assert [r.split() for r in side(t)[k + 1:]][:2] == [["$BTC", "43339.61", "-4.30%"], ["$NIGHT", "0.04013", "+3.61%"]], t.screen()
    assert k == 35 and not any(x in t.screen() for x in ("ETH", "GONE", "EUR", "5000", "2166")), t.screen()
    click(t, *at(t, "$NIGHT"))
    t.see("dcfolio <>")
    click(t, *at(t, "DCFOLIO"))
    t.see("\u25b8 DCFOLIO")
    t.gone("$NIGHT")
    assert open(t.home + "/asked").read() == "asked\n"                                # not at each drawing
    t.tmux("kill-server")
    t.window("panel_width = 34\nfolio_top = 1\n")
    t.start("--temp", boot=False, h=40)                                              # wider: with the pair
    t.see("+1 more")
    assert re.search(r"\$BTC/USDT +43339\.61 -4\.30%", t.screen()) and "$NIGHT" not in t.screen(), t.screen()
    t.tmux("kill-server")
    t.window("panel = low\n")
    t.start("--temp --ascii", boot=False, w=170, h=30)
    t.see("DCFOLIO")
    t.wait(lambda: re.search(r"\$BTC(/USDT)? +43339\.61 -4\.30%", t.screen()), "not low")
    t.tmux("kill-server")
    t.file("answer", "dcfolio: it is broken", t.home)
    t.window("panel = side\n")
    t.start("--temp", boot=False, h=40)
    t.see("PROGRAMS")
    time.sleep(1)
    assert "DCFOLIO" not in t.screen()


WAR = """{
  "date": "%s",
  "losses": {
    "personnel": {
      "day": 1614,
      "average_30_days": 1917.83,
      "total": 1711000
    },
    "tanks": { "day": 4 }
  },
  "front": { "date": "2026-12-27", "occupied_km2": 117008.29, "occupied_percent": 19.38 },
  "regions_under_air_alert": %s
}"""


def test_news_on_the_panel(t):
    for name, what in (("dcwar", "--offline --json summary"), ("dcrss", "--list")):
        t.program(name, f"""#!/bin/sh
[ "$*" = "{what}" ] || exec sh -c 'echo "{name} <$*>"; exec sleep 60'
echo {name} >> "$HOME/asked"
cat "$HOME/{name}.says"
""")
    day = time.time()
    short = lambda s: time.strftime("%d %b", time.localtime(s)).lstrip("0")
    war = lambda alerts, when=day: t.file("dcwar.says", WAR % (time.strftime("%Y-%m-%d", time.localtime(when)), alerts), t.home)
    war(11)
    t.file("dcrss.says", "".join(f"2026-12-29 21:0{9 - i}\t{f}\t{h}\thttps://example.com/{i}\n" for i, (f, h) in enumerate(
        [("LWN", "Kernel released"), ("BBC", "Storm closes ferry routes today"), ("Yle", "Uusi ratayhteys p\u00e4\u00e4ttyi"), ("LWN", "The fourth")])), t.home)
    t.window()
    t.start(h=40)
    t.see("PROGRAMS")
    time.sleep(1)
    assert not os.path.exists(t.home + "/asked") and "DCWAR" not in t.screen() and "DCRSS" not in t.screen()   # not in use: they are not run
    t.tmux("kill-server")
    t.file(".cache/dcwar/personnel.json", "{}", t.home)
    t.file(".config/dcrss/feeds", "https://example.com\n", t.home)
    t.start("--temp", boot=False, h=40)
    head(t, "DCWAR", short(day))
    head(t, "DCRSS", "4 unread")
    k, j = at(t, "DCWAR")[1], at(t, "DCRSS")[1]
    rows = [re.sub(" +", " ", r.strip(" \u2502")) for r in side(t)]
    assert rows[k + 1:k + 4] == ["Air alert 11 regions", "Losses +1,614 avg 1,918", "Occupied 117,008 km\u00b2"], rows
    assert rows[j + 1:j + 4] == ["LWN Kernel released", "BBC Storm closes ferry\u2026", "Yle Uusi ratayhteys p\u00e4\u2026"], rows
    assert j < k == 34 and "fourth" not in t.screen(), rows
    click(t, *at(t, "Air alert"))
    t.see("dcwar <>")
    click(t, *at(t, "Storm"))
    t.see("dcrss <>")
    assert sorted(open(t.home + "/asked").read().split()) == ["dcrss", "dcwar"]      # not at each drawing
    click(t, *at(t, "DCWAR"))
    t.wait(lambda: re.search("\u25b8 DCWAR \u2500+ 11 regions \u2500", t.screen()), "not folded")
    click(t, *at(t, "DCRSS"))
    t.wait(lambda: re.search("\u25b8 DCRSS \u2500+ 4 unread \u2500", t.screen()), "not folded")
    t.gone("Storm")
    t.tmux("kill-server")
    war("null", day - 5 * 86400)
    t.window("panel_width = 34\nrss_top = 1\npanel_folded = none\n")
    t.start("--temp", boot=False, h=40)                                              # wider: everything has room
    t.wait(lambda: re.search("Air alert +no new data", t.screen()) and re.search(r"Personnel +\+1,614 avg 1,918", t.screen())
           and re.search("Occupied +117,008 km\u00b2 19.4%", t.screen()) and "Kernel released" in t.screen(), "not wide")
    assert short(day - 5 * 86400) in t.screen() and "Storm" not in t.screen(), t.screen()
    t.tmux("kill-server")
    war(1)
    t.window("panel = low\npanel_parts = cpu war rss\n")
    t.start("--temp --ascii", boot=False, w=120, h=30)
    t.wait(lambda: re.search("Air alert +1 region ", t.screen()) and "LWN Kernel released" in t.screen(), "not low")
    t.tmux("kill-server")
    war(0)
    t.file("dcrss.says", "", t.home)
    t.window("panel = side\n")
    t.start("--temp", boot=False, h=40)
    t.wait(lambda: re.search("Air alert +none", t.screen()), "no peace")
    assert "DCRSS" not in t.screen()                                                 # all is read
    for h in (24, 18, 14, 10):
        t.tmux("resize-window", "-t", "t", "-x", "120", "-y", str(h))
        t.wait(lambda: len(t.screen().rstrip().split("\n")) <= h and ("DCWAR" in t.screen()) == (h > 10) and "PROGRAMS" in t.screen(), f"not in {h} rows")
    t.tmux("kill-server")
    t.window("panel_parts = cpu programs docker task folio song\n")                  # they were left out
    t.file("asked", "", t.home)
    t.start("--temp", boot=False, h=40)
    t.see("PROGRAMS")
    time.sleep(1)
    assert "DCWAR" not in t.screen() and open(t.home + "/asked").read() == ""


def test_order_of_the_panel(t):
    d = Docker(t, dict(WELL))
    clock_file(t, 84)
    names = lambda: [n for r in side(t) for n in ("SYSTEM", "PROGRAMS", "DCDOCKER", "DCBOARD") if n in r]
    ours = ["SYSTEM", "PROGRAMS", "DCBOARD", "DCDOCKER"]                           # by their names
    # the usual order of older versions is in the settings of many, and means the usual one
    t.window("panel_parts = cpu memory disk network battery docker task song programs\n")
    t.start(h=40)
    t.wait(lambda: names() == ours, "not the usual order")
    rows = side(t)
    assert rows[37].strip() == "all is well", rows                       # the last one is at the bottom
    assert at(t, "PROGRAMS")[1] < 9 and at(t, "DCBOARD")[1] > 30, rows
    for i in range(8):
        t.keys("C-Space", "$")
    t.wait(lambda: "9 shell" in "\n".join(side(t)), "not nine")
    t.tmux("resize-window", "-t", "t", "-x", "120", "-y", "16")                  # too many programs: the others have room
    t.wait(lambda: names()[-3:] == ours[1:] and "9 shell" not in "\n".join(side(t)), "no room for the others")
    t.file(".config/dcos/config", "panel_parts = cpu docker task programs\n", t.home)
    t.tmux("kill-server")
    t.start("--temp", boot=False, h=40)
    t.wait(lambda: names() == ["SYSTEM", "DCBOARD", "DCDOCKER", "PROGRAMS"], "not the order of the settings", 9)
    t.wait(lambda: "1 shell" in side(t)[37], "the programs are not at the bottom")
    d.s.close()


def test_panel_settings(t):
    t.window("panel_parts = programs, memory\nzoom_panel = no\npanel_width = 30\n")
    with_top_in_window(t)
    t.see("dctop <> 28 89")
    s = t.screen()
    assert "CPU" not in s and "DISK" not in s and s.index("PROGRAMS") < s.index("MEM")
    t.keys("C-Space", "z")
    t.see("size 28 120")
    t.keys("C-Space", "q")
    t.see("Quit, and")
    t.type("y")
    t.see("code 0 done")
    t.tmux("kill-server")
    t.window("panel_parts = cpu clock\n")
    t.start(boot=False)
    t.see("panel_parts has a value that is not understood")
    t.see("PROGRAMS")


def test_panel_beside_files_at_the_side(t):
    t.file("a.txt", "inside\n")
    t.window("files = side\n")
    t.start(w=150)
    t.see("a.txt")
    t.see("MEM")
    t.type("$")
    t.see("PROGRAMS")
    assert border(t) == 123 and t.screen().split("\n")[3].index("\u2502") == 60
    t.type("tput cols\n")
    t.see("62")
    t.keys("C-Space", "0")
    t.see("inside")
    t.tmux("resize-window", "-t", "t", "-x", "110", "-y", "30")
    t.gone("PROGRAMS")                   # no room
    t.see("MEM")                         # so it is on the last line


def test_panel_in_ascii_and_a_low_window(t):
    t.window()
    t.start("--ascii", h=17)
    t.see("PROGRAMS")
    for name in ("CPU", "MEM", "DISK"):
        t.see(name)
    t.see("1 shell work")
    assert t.screen().isascii(), t.screen()
    for key in ("Down", "Up", "Left"):
        put_panel(t, key)
        t.see("CPU")
        assert t.screen().isascii(), t.screen()


def play(t, levels, player="", **more):
    """Something that answers as dcamp does. player: the name of one that has a name."""
    import socket, threading
    path = t.home + "/.local/state/dcamp" + ("/players/" + player if player else "")
    os.makedirs(path)
    now = {"state": "playing", "title": "Evening Walk", "artist": "The Lanterns", "position": 65, "duration": 200,
           "volume": 70, "queue": 12, "index": 3, **more}
    s = socket.socket(socket.AF_UNIX)
    s.bind(path + "/socket")
    s.listen(20)
    done, asked = [], []
    def serve():
        while True:
            try:
                c, _ = s.accept()
            except OSError:
                return
            data = b""
            while d := c.recv(100):
                data += d
            for k in data.decode().split("\0"):
                if k.startswith("levels "):
                    asked.append(int(k[7:]))
                elif k and k != "status":
                    done.append(k)
                if k == "toggle":
                    now["state"] = "paused" if now["state"] == "playing" else "playing"
            if data.startswith(b"levels "):
                n = asked[-1]
                c.sendall(("0levels=" + " ".join(str(100 * i // (n - 1)) for i in range(n)) + "\n").encode() if levels else b"1unknown command\n")
            else:
                c.sendall(("0" + "".join(f"{k}={v}\n" for k, v in now.items())).encode())
            c.close()
    threading.Thread(target=serve, daemon=True).start()
    return s, now, done, asked


class Docker:
    """Something that answers as the daemon of Docker does. of: name -> (state, status)"""
    def __init__(self, t, of):
        import json, socket, threading
        self.of, self.asked, self.whole = of, [], True
        t.patience = 12     # it is asked every 5 seconds
        self.s = socket.socket(socket.AF_UNIX)
        self.s.bind(t.home + "/docker.sock")
        self.s.listen(20)
        def serve():
            while True:
                try:
                    c, _ = self.s.accept()
                except OSError:
                    return
                data = b""
                while b"\r\n\r\n" not in data:
                    data += c.recv(1000)
                self.asked.append(data.decode().split("\r\n")[0])
                got = json.dumps([{"Id": self.id(n), "Names": ["/" + n, "/x/y"], "Labels": {"a": 'say "}]" \\', "State": "no", "n": [1, {}]},
                                   "State": s, "Ports": [], "HostConfig": {"NetworkMode": "x"}, "Status": u, "Created": 1.5}
                                  for n, (s, u) in self.of.items()])
                c.sendall(("HTTP/1.0 200 OK\r\nContent-Type: application/json\r\n\r\n" + (got if self.whole else got[:-20])).encode())
                c.close()
        threading.Thread(target=serve, daemon=True).start()

    @staticmethod
    def id(name):
        return (name.encode().hex() + "0" * 64)[:64]


WELL = {"web": ("running", "Up 3 minutes (healthy)"), "cache": ("running", "Up 2 hours"), "once": ("exited", "Exited (0) 5 minutes ago"),
        "stopped": ("exited", "Exited (137) 5 minutes ago"), "ancient": ("exited", "Exited (1) 3 days ago")}


def test_docker_on_the_panel(t):
    d = Docker(t, dict(WELL))
    t.program("dcdocker")
    t.window()
    t.start(h=40)
    head(t, "DCDOCKER", "2/5")
    assert d.asked[0] == "GET /containers/json?all=1 HTTP/1.0", d.asked
    rows = side(t)
    k = next(i for i, r in enumerate(rows) if "DOCKER" in r)
    assert rows[k + 1].strip() == "all is well" and k + 1 == 37, rows     # at the bottom
    d.of.update(api=("exited", "Exited (1) 2 minutes ago"), db=("running", "Up 1 hour (unhealthy)"),
                worker=("restarting", "Restarting (2) 3 seconds ago"))
    head(t, "DCDOCKER", "3/8")
    below = lambda n: side(t)[at(t, "DCDOCKER")[1] + 1:][:n]   # it grows upwards
    assert [r.split() for r in below(3)] == [["\u2717", "api", "exited", "(1)"], ["\u21bb", "worker", "restarting"],
                                                        ["!", "db", "unhealthy"]], t.screen()
    d.of["worker"] = ("running", "Up 1 second")       # between two attempts
    d.of["a-container-with-a-very-long-name"] = ("dead", "Dead")
    d.of["b"] = ("exited", "Exited (127) About an hour ago")
    t.see("+2 more")
    assert [r.split() for r in below(4)] == [["\u2717", "a-container-with-a-very-lo"[:21]], ["\u2717", "api", "exited", "(1)"],
                                                        ["\u2717", "b", "exited", "(127)"], ["+2", "more"]], t.screen()
    click(t, *at(t, "+2 more"))
    t.see("dcdocker <>")
    t.keys("C-Space", "1")
    t.wait(lambda: "1 shell \u00d7" in tab_row(t), "not the shell")
    click(t, *at(t, "+2 more"))                       # it is there already, and this is no container
    t.wait(lambda: "2 dcdocker \u00d7" in tab_row(t) and "3 dc" not in tab_row(t), "not shown")
    d.whole = False                                   # the answer is cut
    t.gone("DOCKER")
    d.whole = True
    t.see("DOCKER")
    d.of.clear()
    t.gone("DOCKER")
    d.s.close()


def test_docker_on_two_lines(t):
    d = Docker(t, dict(WELL))
    t.program("dcdocker")
    t.window("panel = low\n")
    t.start(w=160)
    t.see("2/5")
    t.see("all is well")
    t.tmux("resize-window", "-t", "t", "-x", "70", "-y", "30")
    t.gone("DOCKER")                                  # the first ones take the room
    d.of["api"] = ("exited", "Exited (1) 2 minutes ago")
    t.see("DOCKER")
    t.see("\u2717 api")
    t.see("CPU")
    click(t, *at(t, "\u2717 api"))
    t.see("dcdocker <api>")
    d.s.close()


def test_docker_opens_a_container(t):
    d = Docker(t, {"api": ("exited", "Exited (1) 2 minutes ago"), "db": ("running", "Up 1 minute (unhealthy)")})
    t.program("dcdocker")
    t.window()
    t.start(h=40)
    t.see("\u2717 api")
    click(t, *at(t, "! db"))
    t.see("2 dcdocker")
    t.see("dcdocker <db>")
    click(t, *at(t, "\u2717 api"))
    t.see("3 dcdocker")
    t.see("dcdocker <api>")
    click(t, *at(t, "! db"))                          # that one is open already
    t.see("dcdocker <db>")
    assert "4 dc" not in tab_row(t)
    d.s.close()


def test_docker_of_an_older_version(t):
    d = Docker(t, {"api": ("exited", "Exited (1) 2 minutes ago")})
    t.program("dcdocker", FAKE.replace("1.2.3", "0.3.0"))
    t.window()
    t.start(h=40)
    t.see("\u2717 api")
    click(t, *at(t, "\u2717 api"))
    t.see("dcdocker <>")
    d.s.close()


def test_docker_busiest(t):
    d = Docker(t, {n: ("running", "Up 1 minute") for n in ("a", "b", "c", "d", "gone")} | {"api": ("exited", "Exited (1) 2 minutes ago")})
    used = {"a": 0.004, "b": 1.5, "c": 0.25, "d": 0}  # of a processor
    began, on = time.time(), [True]
    top = t.home + "/cgroup"
    t.env["DCOS_CGROUPS"] = top
    def work():
        while on[0]:
            for n, share in used.items():
                folder = f"{top}/" + (f"docker/{d.id(n)}" if n == "b" else f"system.slice/docker-{d.id(n)}.scope")
                os.makedirs(folder, exist_ok=True)
                with open(folder + "/new", "w") as f:
                    f.write(f"usage_usec {int((time.time() - began) * share * 1e6) + 5000000}\nuser_usec 1\n")
                os.rename(folder + "/new", folder + "/cpu.stat")
            time.sleep(0.02)
    import threading
    w = threading.Thread(target=work, daemon=True)
    w.start()
    t.window()
    t.start(h=40)
    def names():
        rows = side(t)
        return [r.split() for r in rows[next((i for i, r in enumerate(rows) if "DOCKER" in r), len(rows)) + 1:][:4]]
    def told():
        """Those with a per cent."""
        return [r for r in names() if len(r) == 2 and r[1][-1] == "%"]
    def as_told():
        n = told()
        return ([x[0] for x in n] == ["b", "c", "a"] and 140 < int(n[0][1][:-1]) < 160 and 20 < int(n[1][1][:-1]) < 30
                and re.fullmatch(r"0\.[3-5]%", n[2][1]) and names()[0] == ["\u2717", "api", "exited", "(1)"])
    t.wait(as_told, "not the busiest ones")
    used["d"] = 0.9
    t.wait(lambda: [x[0] for x in told()] == ["b", "d", "c"], "d is busy now")
    t.tmux("resize-window", "-t", "t", "-x", "120", "-y", "12")
    t.wait(lambda: "\u2717 api" in t.screen() and not told(), "no room for them")
    on[0] = False
    w.join()
    d.s.close()


def test_docker_news(t):
    d = Docker(t, {"old": ("exited", "Exited (1) 2 minutes ago"), "api": ("running", "Up 1 minute"), "db": ("running", "Up 1 minute"),
                   "web": ("running", "Up 1 minute")})
    t.window("panel = none\n")
    t.start()
    t.wait(lambda: d.asked, "not asked")
    time.sleep(0.5)
    assert "ontainer" not in t.screen()               # it was so already
    d.of["web"] = ("exited", "Exited (137) 1 second ago")   # somebody stopped it
    d.of["api"] = ("exited", "Exited (3) 1 second ago")
    d.of["db"] = ("running", "Up 1 minute (unhealthy)")
    t.see("Container api ended with code 3, and 1 more in trouble")
    t.keys("C-Space", "d")
    t.see("[detached: dcos comes back to it]")
    d.of["db"] = ("restarting", "Restarting (1) 1 second ago")
    n = len(d.asked)
    t.wait(lambda: len(d.asked) > n + 1, "not asked when detached", 25)
    t.tmux("kill-server")
    t.start(boot=False)
    t.see("Container db starts again and again")
    d.s.close()


def test_docker_news_can_be_left_out(t):
    d = Docker(t, {"api": ("running", "Up 1 minute")})
    t.window("docker_news = no\n")
    t.start()
    head(t, "DCDOCKER", "1/1")
    d.of["api"] = ("exited", "Exited (3) 1 second ago")
    t.see("\u2717 api")
    time.sleep(0.3)
    assert "ended" not in t.screen()
    d.s.close()


def test_docker_can_be_left_out(t):
    d = Docker(t, dict(WELL))
    t.window("panel_parts = cpu programs\ndocker_news = no\n")
    t.start()
    t.see("PROGRAMS")
    time.sleep(1)
    assert "DOCKER" not in t.screen() and not d.asked
    d.s.close()


def test_docker_in_ascii_and_a_low_window(t):
    d = Docker(t, {"api": ("exited", "Exited (1) 2 minutes ago"), "web": ("running", "Up 1 minute"),
                   "db": ("running", "Up 1 minute (unhealthy)"), "w": ("restarting", "Restarting (1) 1 second ago")})
    t.window()
    t.start("--ascii", h=30)
    for s in ("x api", "! db", "~ w", "2/4"):
        t.see(s)
    assert t.screen().isascii(), t.screen()
    t.tmux("resize-window", "-t", "t", "-x", "120", "-y", "12")
    t.gone("! db")
    t.see("DOCKER")
    t.see("PROGRAMS")
    d.s.close()


def side(t):
    return [r[94:].rstrip(" \u2502") for r in t.screen().split("\n")]


def clock_file(t, minutes, key="SPARK-42", title="Mouse lock in the arena", **more):
    """What dcboard writes when its clock runs."""
    with open("/proc/sys/kernel/random/boot_id") as f:
        boot = f.read().strip()
    now = int(time.time())
    awake = int(time.clock_gettime(time.CLOCK_MONOTONIC)) - minutes * 60
    v = {"board": "/b", "log": "time/a.log", "task": key + "/9c1f02ab", "title": title, "color": 3, "entry": "7f3a91c2",
         "from": time.strftime("%Y-%m-%dT%H:%M:%S+02:00", time.gmtime(now - minutes * 60 + 7200)), "boot": boot,
         "seen": now - minutes * 60, "awake": awake, **more}
    path = t.home + "/.local/state/dcboard/now"
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + ".tmp", "w") as f:
        f.write("".join(f"{k} = {x}\n" for k, x in v.items()))
    os.rename(path + ".tmp", path)
    return path


def test_task_on_the_panel(t):
    t.program("dcboard")
    t.window()
    t.start(h=40)
    t.see("PROGRAMS")
    path = clock_file(t, 84)
    head(t, "\u25cf DCBOARD", "1:24")
    rows = side(t)
    k = next(i for i, r in enumerate(rows) if "DCBOARD" in r)
    assert rows[k + 1].strip() == "SPARK-42" and rows[k + 2].split()[:3] == ["Mouse", "lock", "in"] and k + 2 == 37, t.screen()
    clock_file(t, 600, "HOME-2", "\u00c4iti \x1b[31m\u65e5\u672c")
    t.see("HOME-2")
    t.see("10:00")
    t.see("\u00c4iti")
    clock_file(t, 5, title="A title that is too long for the panel")
    t.see("A title that is too lo\u2026")
    clock_file(t, 59.95)                              # it goes on by itself
    t.see("0:59")
    t.see("1:00")
    click(t, *at(t, "Mouse lock"))
    t.see("dcboard <>")
    t.keys("C-Space", "1")
    t.wait(lambda: "1 shell \u00d7" in tab_row(t), "not the shell")
    click(t, *at(t, "SPARK-42"))                      # it is there already
    t.wait(lambda: "2 dcboard \u00d7" in tab_row(t) and "3 dc" not in tab_row(t), "not shown")
    for text in ("", "nonsense\n= =\n", "task = SPARK-42/1\nfrom = yesterday\n", "x" * 40000):
        clock_file(t, 5)
        t.see("SPARK-42")
        with open(path, "w") as f:
            f.write(text)
        t.gone("SPARK-42")
    clock_file(t, 5)
    t.see("SPARK-42")
    os.remove(path)                                   # the clock was stopped
    t.gone("SPARK-42")


def test_task_that_is_not_sure(t):
    t.window()
    clock_file(t, 90, awake=int(time.clock_gettime(time.CLOCK_MONOTONIC)) - 60)  # asleep for most of it
    t.start()
    t.see("1:30?")
    clock_file(t, 90, awake=int(time.clock_gettime(time.CLOCK_MONOTONIC)) - 90 * 60 + 200)  # for a moment
    t.gone("1:30?")
    t.see("1:30")


def test_task_on_two_lines(t):
    clock_file(t, 5)
    t.window("panel = low\n")
    t.start(w=160)
    t.see("SPARK-42")
    t.see("Mouse lock in the arena")
    t.tmux("resize-window", "-t", "t", "-x", "70", "-y", "30")
    time.sleep(.3)
    t.see("SPARK-42")                                 # in the place of the last one
    t.see("CPU")
    d = Docker(t, {"api": ("exited", "Exited (1) 2 minutes ago")})
    t.see("\u2717 api")                                # and trouble has room too
    t.see("SPARK-42")
    t.see("CPU")
    d.s.close()


def test_task_elsewhere_in_ascii_and_left_out(t):
    path = clock_file(t, 5)
    t.env["XDG_STATE_HOME"] = t.home + "/state"
    os.makedirs(t.home + "/state/dcboard")
    os.rename(path, t.home + "/state/dcboard/now")
    t.window()
    t.start("--ascii")
    t.see("* DCBOARD")
    assert t.screen().isascii(), t.screen()
    t.tmux("resize-window", "-t", "t", "-x", "120", "-y", "11")
    t.gone("Mouse lock")
    t.see("* DCBOARD")
    t.keys("C-Space", "q")
    t.wait(lambda: "done" in t.screen() or "?" in t.screen(), "no end")


def test_task_can_be_left_out(t):
    clock_file(t, 5)
    t.window("panel_parts = cpu programs\n")
    t.start()
    t.see("PROGRAMS")
    time.sleep(1.2)
    assert "SPARK-42" not in t.screen()


def zen_file(t, left=600, phase="work", state="runs", ago=0, length=1500, **more):
    """What dczen writes when its clock changes."""
    with open("/proc/sys/kernel/random/boot_id") as f:
        boot = f.read().strip()
    now = time.time()
    v = {"phase": phase, "state": state, "left": f"{left:.3f}", "length": length, "round": 1, "rounds": 4, "began": now - ago,
         "at": f"{now - ago:.3f}", "awake": f"{time.clock_gettime(time.CLOCK_MONOTONIC) - ago:.3f}", "boot": boot, **more}
    path = t.home + "/.local/state/dczen/now"
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + ".tmp", "w") as f:
        f.write("".join(f"{k} = {x}\n" for k, x in v.items()))
    os.rename(path + ".tmp", path)
    return path


def test_zen_on_the_panel(t):
    t.program("dczen")
    t.window()
    t.start(h=40)
    t.see("PROGRAMS")
    assert "DCZEN" not in t.screen()
    path = zen_file(t, 750)
    head(t, "DCZEN", "13 min")
    rows = side(t)
    k = next(i for i, r in enumerate(rows) if "DCZEN" in r)
    ends = {time.strftime("%H:%M", time.localtime(time.time() + 750 + d)) for d in (-3, 0, 3)}
    assert rows[k + 1].split()[:2] == ["Work", "until"] and rows[k + 1].split()[2] in ends, t.screen()
    assert re.search("\u2501{5,}.?\u2500{5,}", rows[k + 2]), rows
    zen_file(t, 720.8)                                # it goes on by itself
    t.see("13 min")
    t.see("12 min")
    zen_file(t, 45, "break", length=300)
    t.see("Break")
    t.see("44 s")
    t.see("43 s")
    zen_file(t, 1500, state="paused", ago=5000)
    t.see("25 min")
    t.see("paused")
    zen_file(t, 1.2)                                  # dczen is not open
    t.see("over")
    t.see("has ended")
    zen_file(t, 300, "break", "ready", length=300, ago=100)
    t.see("Work")
    t.see("over")
    click(t, *at(t, "has ended"))
    t.see("dczen <>")
    t.keys("C-Space", "1")
    t.wait(lambda: "1 shell \u00d7" in tab_row(t), "not the shell")
    click(t, *at(t, "has ended"))                     # it is there already
    t.wait(lambda: "2 dczen \u00d7" in tab_row(t) and "3 dc" not in tab_row(t), "not shown")
    for text in ("", "nonsense\n= =\n", "phase = work\nstate = runs\nleft = nan\nlength = nan\nat = inf\n", "x" * 40000,
                 "phase = break\nstate = runs\nleft = 1e300\nlength = 1e300\n"):
        zen_file(t)
        t.see("10 min")
        with open(path, "w") as f:
            f.write(text)
        t.gone("DCZEN")
    zen_file(t, 300, "break", "ready", ago=700)       # long ago
    time.sleep(1.2)
    assert "DCZEN" not in t.screen()
    zen_file(t)
    t.see("DCZEN")
    os.remove(path)
    t.gone("DCZEN")


def test_zen_when_the_machine_slept(t):
    awake = time.clock_gettime(time.CLOCK_MONOTONIC)
    t.window()
    zen_file(t, 600, ago=3600, awake=awake - 60)      # work waits for the machine
    t.start()
    t.see("9 min")
    zen_file(t, 600, "break", ago=300, awake=awake - 60)
    t.see("5 min")


def test_zen_low_folded_and_left_out(t):
    path = zen_file(t, 595)
    clock_file(t, 5)
    t.window("panel = low\n")
    t.start("--ascii", w=160)
    t.see("DCZEN")
    t.see("until")
    assert t.screen().isascii(), t.screen()
    for w in (110, 80, 70, 62):
        t.tmux("resize-window", "-t", "t", "-x", str(w), "-y", "30")
        time.sleep(.3)
        t.see("SPARK-42")                             # the task goes first
        t.see("ZEN")                                  # its name is shorter if there is no room
    t.tmux("kill-server")
    t.window("panel_folded = zen\n")
    t.start("--temp", boot=False, h=40)
    t.see("DCZEN")
    assert "until" not in t.screen()
    click(t, *at(t, "DCZEN"))
    t.see("until")
    t.tmux("kill-server")
    t.window("panel_parts = cpu programs\n")
    t.start("--temp", boot=False, h=40)
    t.see("PROGRAMS")
    time.sleep(1.2)
    assert "DCZEN" not in t.screen()


def test_new_part_is_added_once(t):
    kept = t.home + "/.local/state/dcos/parts"
    line = lambda: re.findall("^panel_parts = (.*)$", raw_config(t), re.M)
    os.remove(kept)                                   # as after 0.56
    zen_file(t, 595)
    t.window("# mine\npanel_parts = rss programs task cpu\nsplit = 30\n")
    t.start(h=40)
    t.see("New on the panel: zen modules")
    t.see("DCZEN")
    assert raw_config(t) == "# mine\npanel_parts = rss modules programs task zen cpu\nsplit = 30\n", raw_config(t)
    with open(kept) as f:
        assert sorted(f.read().split()) == sorted(PARTS.split())
    t.tmux("kill-server")
    t.window("panel_parts = cpu programs\n")          # it was taken out, and stays out
    t.start("--temp", boot=False, h=40)
    t.see("PROGRAMS")
    time.sleep(1)
    assert "New on" not in t.screen() and "DCZEN" not in t.screen() and line() == ["cpu programs"], t.screen()
    t.tmux("kill-server")
    os.remove(kept)                                   # all is there without a line, or with it
    for conf, after in (("split = 30\n", []), (f"panel_parts = {PARTS}\n", [PARTS])):
        t.window(conf)
        t.start("--temp", boot=False, h=40)
        t.see("DCZEN")
        time.sleep(.5)
        assert "New on" not in t.screen() and line() == after, t.screen()
        t.tmux("kill-server")
        os.remove(kept)
    os.makedirs(kept)                                 # it cannot be kept: nothing is added
    t.window("panel_parts = cpu programs\n")
    t.start("--temp", boot=False, h=40)
    t.see("PROGRAMS")
    time.sleep(1)
    assert "DCZEN" not in t.screen() and line() == ["cpu programs"], t.screen()


def test_new_part_after_an_update(t):
    zen_file(t, 595)
    t.window("panel_parts = cpu programs\n")
    t.start(program=own_dcos(t), w=140, h=40)
    t.see("PROGRAMS")
    os.remove(t.home + "/.local/state/dcos/parts")
    another(t)
    t.keys("C-Space", "U")
    t.see("New on the panel: zen modules")
    t.see("DCZEN")
    assert "panel_parts = cpu programs zen modules\n" in raw_config(t), raw_config(t)


def pids(t):
    """The processes of the programs, by the names of their tabs."""
    return {r.split("\t")[2]: r.split("\t")[0] for r in do(t, "pids")[1].splitlines()[1:]}


def tell(t, name, *a):
    """What the program of a tab tells of itself for the panel."""
    return do(t, "panel", *a, DCOS_PANE=pids(t)[name])


def named(t, name):
    """The part begins with its name alone."""
    t.wait(lambda: re.search(f"[\u251c\u256d]\u25be {name} \u2500+[\u2524\u256e]$", t.screen(), re.M), f"no line for {name}")


def with_programs(t, *names, **a):
    os.symlink(DCOS, t.bin + "/dcos")
    t.start(**a)
    for i, n in enumerate(names):
        t.program(n)
        assert do(t, "run", n)[0] == 0
        t.see(f"{n} <>")


def test_module_on_the_panel(t):
    t.window()
    with_programs(t, "kasetti", h=44)
    assert "KASETTI" not in t.screen().replace("kasetti", "")
    assert tell(t, "kasetti", "title=Winter evening", "text=The Band", "state=playing", "position=42", "duration=245") == (0, "", "")
    named(t, "KASETTI")
    rows = side(t)
    k = next(i for i, r in enumerate(rows) if "KASETTI" in r)
    assert rows[k + 1].strip() == "Winter evening" and rows[k + 2].strip() == "The Band", rows
    assert re.search("\u2501{3,}.?\u2500{5,}", rows[k + 3]) and re.search(r"0:4\d / 4:05$", rows[k + 4]), rows
    assert "\u25aa\u25aa" not in rows[k + 4] and "\u25b8\u25b8" not in rows[k + 4], rows    # it has no commands for them
    t.see("0:44 / 4:05")                              # the clock goes on by itself
    t.see("0:45 / 4:05")
    assert tell(t, "kasetti", "title=Winter evening", "state=paused", "position=100", "duration=245")[0] == 0
    head(t, "KASETTI", "paused")
    t.see("1:40 / 4:05")
    t.gone("The Band")                                # what was not told again is not there
    time.sleep(1.3)
    t.see("1:40 / 4:05")
    assert tell(t, "kasetti", "title=x", "state=playing", "position=243.7", "duration=245")[0] == 0
    t.see("4:05 / 4:05")
    time.sleep(1.2)
    t.see("4:05 / 4:05")                              # and not further
    for state, word in (("busy", "40%"), ("good", "40%"), ("warn", "warning"), ("bad", "failed")):
        assert tell(t, "kasetti", "title=Copying", "name=Copy", "state=" + state, "percent=40")[0] == 0
        head(t, "COPY", word)
    assert tell(t, "kasetti", "title=Copying", "state=good")[0] == 0
    head(t, "KASETTI", "ok")
    before = t.screen()
    for bad, why in ((["title="], "title=TEXT is needed"), (["text=x"], "title=TEXT is needed"), (["title=x", "percent=101"], "from 0 to 100"),
                     (["title=x", "percent=-1"], "from 0 to 100"), (["title=x", "position=1e3"], "position is a number"), (["title=x", "duration=9999999999"], "duration is"),
                     (["title=x", "state=gone"], "state is playing"), (["title=x", "color=red"], "there is no key color"), (["title"], "KEY=VALUE is expected"),
                     (["title=x", "percent=4", "duration=5"], "do not go together"), (["title=x", "name=DCamp"], "is taken"),
                     (["title=x", "pause=" + "x" * 600], "is too long"), ([], "is not used like that")):
        code, out, err = tell(t, "kasetti", *bad)
        assert code == 2 and why in err, (bad, code, err)
    assert side(t)[k:] == [r[94:].rstrip(" \u2502") for r in before.split("\n")][k:], "a mistake changed it"
    code, out, err = do(t, "panel", "title=x")        # not on a tab
    assert code == 1 and "only a program on a tab" in err, err
    code, out, err = do(t, "panel", "title=x", DCOS_PANE="1")
    assert code == 1 and "only a program on a tab" in err, err
    assert tell(t, "kasetti", "clear")[0] == 0
    t.gone("KASETTI")
    assert tell(t, "kasetti", "clear")[0] == 0        # it is so already


def test_module_goes_with_its_program(t):
    t.window()
    with_programs(t, "aaa", "bbb", h=44)
    assert tell(t, "aaa", "title=First one")[0] == 0 and tell(t, "bbb", "title=Second one")[0] == 0
    t.see("First one")
    t.see("Second one")
    assert at(t, "First one")[1] < at(t, "Second one")[1]
    assert tell(t, "bbb", "clear")[0] == 0            # only its own
    t.gone("Second one")
    t.see("First one")
    assert tell(t, "bbb", "title=Second one")[0] == 0
    t.see("Second one")
    click(t, *at(t, "First one"))
    t.see("aaa <>")
    click(t, *at(t, "AAA"))                           # the line folds it
    t.gone("First one")
    t.see("AAA")
    assert "aaa" not in raw_config(t).lower()         # which is not in the settings
    click(t, *at(t, "AAA"))
    t.see("First one")
    os.kill(int(pids(t)["bbb"]), signal.SIGKILL)
    t.gone("Second one")
    t.see("First one")
    t.type("q")                                       # aaa ends
    t.gone("First one")
    assert do(t, "list")[0] == 0


def test_module_buttons(t):
    t.file(".config/dcos/actions", "[Mine]\ncommand = echo done > mine\ntab = no\n", t.home)
    t.window()
    with_programs(t, "kasetti", h=44)
    said = ["title=Song", "state=playing", "duration=200", "pause=dcos --do keys me x", "next=echo oh no >&2; exit 4",
            'seek=echo "$1" "$DCOS_PANE" > sought', "previous=touch began; sleep 60"]
    assert tell(t, "kasetti", *said)[0] == 0
    t.see("\u25c2\u25c2 \u25aa\u25aa \u25b8\u25b8")
    assert do(t, "show", "1")[0] == 0                 # it is not the one that has the keys
    t.gone("kasetti <>")
    x, y = at(t, "\u25aa\u25aa")
    click(t, x, y)
    time.sleep(.5)
    assert "failed" not in t.screen()
    assert "key x" in do(t, "read", "2")[1]
    click(t, *at(t, "\u25b8\u25b8"))
    t.see("kasetti failed with code 4: oh no")
    bx, by = at(t, "\u2500\u2500\u2500\u2500 \u2502")[0], y - 1
    row = t.screen().split("\n")[by]
    first = next(i for i in range(94, len(row)) if row[i] in "\u2501\u2578\u2500")
    last = max(i for i in range(94, len(row)) if row[i] in "\u2501\u2578\u2500")
    for at_x, least, most in ((first, 0, 0), ((first + last) // 2, 85, 110), (last, 200, 200)):
        if os.path.exists(t.dir + "/sought"):
            os.remove(t.dir + "/sought")
        click(t, at_x, by)
        t.wait(lambda: os.path.exists(t.dir + "/sought") and t.read("sought").endswith("\n"), "not sought")
        second, pane = t.read("sought").split()
        assert least <= int(second) <= most and pane == pids(t)["kasetti"], (second, pane)
        time.sleep(.2)
    click(t, *at(t, "\u25c2\u25c2"))                  # this one does not end
    t.wait(lambda: os.path.exists(t.dir + "/began"), "not begun")
    click(t, x, y)
    t.see("kasetti is still doing the last one")
    assert do(t, "action", "Mine")[0] == 0            # but it is not in the way of others
    t.wait(lambda: os.path.exists(t.dir + "/mine"), "no action")
    sleeping = lambda: subprocess.run(["pgrep", "-f", f"^env DCOS_PANE={pid} |^sh -c touch began"], capture_output=True, text=True).stdout.split()
    pid = pids(t)["kasetti"]
    mine = lambda: [p for p in sleeping() if f"HOME={t.home}\0".encode() in open(f"/proc/{p}/environ", "rb").read()]
    assert mine()
    assert do(t, "close", "kasetti")[0] == 0
    t.gone("KASETTI")
    t.wait(lambda: not sleeping() or not mine(), "it is left running")
    assert "ended by signal" not in t.screen()


def test_me_in_orders(t):
    t.window()
    with_programs(t, "kasetti", h=30)
    pane = pids(t)["kasetti"]
    assert do(t, "show", "1")[0] == 0
    assert do(t, "name", "me", "music", DCOS_PANE=pane)[0] == 0
    t.wait(lambda: "music" in first_row(t), "no name")
    assert "kasetti <>" in do(t, "read", "me", DCOS_PANE=pane)[1]
    code, out, err = do(t, "read", "me")
    assert code == 1 and "there is no tab me" in err
    assert do(t, "name", "1", "me")[0] == 2
    assert do(t, "say", "me", DCOS_PANE=pane)[0] == 0
    t.see("me")
    assert do(t, "close", "me", DCOS_PANE=pane)[0] == 0
    t.gone("music")
    assert do(t, "read", "me", DCOS_PANE=pane)[0] == 1


def test_module_with_a_strange_text(t):
    t.window()
    with_programs(t, "kasetti", h=44)
    pane = pids(t)["kasetti"]
    clean = t.screen().split("\n")
    for text in (b"\033[2J\033[31mred\a\033]0;title\a", b"\xff\xfe broken \xc3", b"two\nlines\tand\rmore", "\u202eturned\u2066".encode(),
                 b"\xc2\x9b31mc1", ("\u4e2d" * 300).encode(), b"x" * 9000, b"$(touch bad) `touch bad` '\"; touch bad"):
        r = subprocess.run([os.fsencode(DCOS), b"--do", b"panel", b"title=" + text, b"text=" + text, b"name=" + text],
                           env={**t.env, "DCOS_PANE": pane}, capture_output=True, timeout=15)
        assert r.returncode == 0, r
        time.sleep(.15)
        rows = t.screen().split("\n")
        assert [r[:92] for r in rows[1:-2]] == [r[:92] for r in clean[1:-2]], t.screen()     # the rest is as it was
        assert "\u202e" not in t.screen()
        assert all(r[-1:] in "\u2502\u2524\u256f" and len(r) > 90 for r in rows[2:20]), t.screen()                      # and so is the frame
    t.see("$(touch bad)")
    assert not os.path.exists(t.dir + "/bad")
    assert tell(t, "kasetti", "title= \033 ")[0] == 2                                         # nothing is left of it


def test_modules_in_small_windows(t):
    t.window()
    with_programs(t, "aaa", "bbb", "ccc", "ddd", h=44, w=130)
    for n in ("aaa", "bbb", "ccc", "ddd"):
        assert tell(t, n, "title=Song of " + n, "text=By " + n, "state=playing", "duration=100", "pause=true", "next=true", "previous=true")[0] == 0
    t.see("Song of ddd")
    for w, h in ((130, 26), (92, 24), (90, 14), (100, 10)):
        t.tmux("resize-window", "-t", "t", "-x", str(w), "-y", str(h))
        time.sleep(.4)
        t.see("CPU")                                  # the parts of dcos go first
        t.gone("DDD")
    for n in ("eee", "fff", "ggg"):
        t.program(n)
        assert do(t, "run", n)[0] == 0
        assert tell(t, n, "title=Song of " + n)[0] == 0
    t.tmux("resize-window", "-t", "t", "-x", "200", "-y", "70")
    t.see("Song of fff")
    assert "Song of ggg" not in t.screen()            # six at most
    assert do(t, "close", "aaa")[0] == 0
    t.see("Song of ggg")
    t.tmux("kill-server")
    t.close_sessions()
    t.window("panel = low\n")
    t.start("--ascii", w=130, boot=False)
    t.see("CPU")
    t.wait(lambda: do(t, "list")[1], "no shell")
    for n in ("aaa", "bbb"):
        assert do(t, "run", n)[0] == 0
        t.see(f"{n} <>")
        assert tell(t, n, "title=Song of " + n, "state=paused")[0] == 0
    t.see("Song of aaa")
    t.see("paused")
    assert "Song of bbb" not in t.screen() and t.screen().isascii()
    click(t, *at(t, "Song of aaa"))
    t.see("aaa <>")
    for w in (100, 80, 62):
        t.tmux("resize-window", "-t", "t", "-x", str(w), "-y", "24")
        time.sleep(.3)
        t.see("CPU")
        t.see("AAA")


def test_modules_left_out(t):
    t.window("panel_parts = cpu programs\n")
    with_programs(t, "kasetti", h=40)
    assert tell(t, "kasetti", "title=Song")[0] == 0   # it need not know
    time.sleep(.5)
    assert "KASETTI" not in t.screen()


def test_modules_stay_over_an_update(t):
    t.window()
    with_programs(t, "kasetti", h=44, program=own_dcos(t))
    assert tell(t, "kasetti", "title=Winter evening", "text=The Band", "name=tape", "state=playing", "position=60", "duration=245",
                "pause=dcos --do keys me x", "previous=sleep 2; echo late >&2; exit 3")[0] == 0
    t.see("1:01 / 4:05")
    click(t, *at(t, "\u25c2\u25c2"))
    another(t)
    code, said = own_do(t, "update")
    assert code == 0, said
    named(t, "TAPE")
    t.see("The Band")
    t.see("tape failed with code 3: late")
    click(t, *at(t, "\u25aa\u25aa"))
    t.see("key x")
    t.keys("C-Space", "d")
    t.see("code 0 done")
    assert tell(t, "kasetti", "title=Told while away", "state=busy")[0] == 0
    t.tmux("kill-server")
    t.start(h=44, boot=False, program=t.home + "/own-dcos")
    t.see("Told while away")


def test_very_many_words_of_a_module(t):
    """The keys work while a program tells its state without a pause."""
    import socket
    t.window()
    with_programs(t, "kasetti", h=44)
    pane = pids(t)["kasetti"]
    def order(*a):
        data = b"".join(x.encode() + b"\0" for x in (t.dir, *a))
        s = socket.socket(socket.AF_UNIX)
        s.settimeout(5)
        s.connect(f"{t.home}/dcos-{os.getuid()}/session")
        s.sendall(struct.pack("II", 0x64630402, len(data)) + data)
        answer = s.recv(1000)
        s.close()
        return answer
    slowest = 0
    for i in range(1000):
        order("panel", pane, f"title=Number {i}", "state=busy", f"percent={i // 10}")
        if i % 200 == 100:
            k = "abcde"[i // 200]
            began = time.time()
            t.type(k)
            t.see(f"key {k}")
            slowest = max(slowest, time.time() - began)
    assert slowest < 1, slowest
    t.see("Number 999")
    for part in (("panel",), ("panel", pane), ("panel", "x", "title=x"), ("panel", "-1", "clear"), ("panel", "99999999999", "clear")):
        order(*part)
    assert do(t, "list")[0] == 0
    t.see("Number 999")


def test_example_of_a_module(t):
    """The program in MODULES.md works as it is."""
    with open(os.path.dirname(os.path.dirname(os.path.abspath(__file__))) + "/MODULES.md") as f:
        text = re.search(r"```bash\n(#!/bin/bash\n# tea .*?)```", f.read(), re.S)[1]
    t.program("tea", text)
    os.symlink(DCOS, t.bin + "/dcos")
    t.file(".config/dcos/apps", "[tea]\ncommand = tea 6\nabout = Tells when the tea is ready\n", t.home)
    t.window()
    t.start(h=44)
    assert do(t, "run", "tea")[0] == 0
    t.see("Green tea")
    named(t, "TEA")
    assert do(t, "show", "1")[0] == 0
    t.see("0:01 / 0:06")
    click(t, *at(t, "\u25aa\u25aa"))
    head(t, "TEA", "paused")
    stands = re.search(r"0:0\d / 0:06", t.screen())[0]
    time.sleep(1.5)
    t.see(stands)
    click(t, *at(t, "\u25b8  "))
    named(t, "TEA")
    t.patience = 12
    t.see("The tea is ready")
    t.gone("Green tea")


def test_simple_examples_of_modules(t):
    """The same in a shell, in Python and in C, as they are in the README."""
    with open(os.path.dirname(os.path.dirname(os.path.abspath(__file__))) + "/MODULES.md") as f:
        part = re.search(r"## A simple example\n(.*?)\n## An example with", f.read(), re.S)[1]
    shell, python, c = (re.search(r"```%s\n(.*?)```" % kind, part, re.S)[1] for kind in ("sh", "python", "c"))
    os.symlink(DCOS, t.bin + "/dcos")
    t.program("copy1", "#!/bin/sh\n" + shell)
    t.program("copy2", python)
    subprocess.run(["cc", "-std=c11", "-D_GNU_SOURCE", "-Wall", "-Wextra", "-Werror", "-o", t.bin + "/copy3", "-x", "c", "-"],
                   input=c, text=True, check=True)
    t.window()
    t.start(h=44)
    assert do(t, "beside")[0] == 0                    # a shell, which stays when they end
    for name in ("copy1", "copy2", "copy3"):
        assert do(t, "send", ".", name)[0] == 0
        t.see("2 of 5")
        head(t, "COPY", "40%")
        t.patience = 12
        if name == "copy1":
            t.see("All copied")
        t.gone("Photos")
    env = {k: v for k, v in t.env.items() if k != "DCOS_PANE"}
    alone = [subprocess.Popen([t.bin + "/" + name], env=env, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
             for name in ("copy2", "copy3")]          # not on a tab: they work as before
    for p in alone:
        assert p.communicate()[0] == "" and p.returncode == 0


def test_visualizer_on_the_low_panel(t):
    s, now, done, asked = play(t, True, title="Evening Walk")
    t.window("panel = low\n")
    t.start()
    row = lambda: t.screen().rstrip("\n").split("\n")[-3].strip(" \u2502")
    t.wait(lambda: re.search("\u25c2\u25c2  ..  \u25b8\u25b8 +[\u2581-\u2588]{8}  [^ ]{8}  \\d:\\d\\d / \\d:\\d\\d", row()), "no visualizer")
    assert asked[-1] == 8, asked[-5:]
    now["duration"] = 0                  # a station: all the room is for the visualizer
    t.wait(lambda: re.search("\u25b8\u25b8 +[\u2581-\u2588]{20,}  \\d:\\d\\d$", row().rstrip()), "not wide")
    now["duration"] = 120
    t.tmux("resize-window", "-t", "t", "-x", "90", "-y", "30")
    t.wait(lambda: "\u25b8\u25b8" in row() and "\u2588" not in row(), "no room, but it is there")


def test_long_song_and_visualizer(t):
    title, artist = "A Very Long Evening Walk Along the River", "The Lanterns of the Old Harbour"
    s, now, done, asked = play(t, True, title=title, artist=artist)
    t.window()
    t.start(h=40)
    t.see(" A Very Long Evening Wal")
    bars = lambda: [r for r in side(t) if "\u2581" in r and "\u2588" in r and "\u2584" in r]
    t.wait(bars, "no visualizer")
    assert asked[-1] == 23, asked[-5:]
    rows = side(t)
    assert rows.index(bars()[0]) > next(i for i, r in enumerate(rows) if "\u25b8\u25b8" in r)
    assert t.screen().split("\n")[39].endswith(" vol 70%")
    seen = set()
    def moved():
        for r in side(t):
            if len(r.strip()) > 8 and (r.strip() in title or r.strip() in artist):
                seen.add(r.strip())
        return any(title.endswith(x) for x in seen) and any(artist.endswith(x) for x in seen)
    t.wait(moved, "the names do not move", 14)
    assert len(seen) > 8
    now["state"] = "paused"
    t.see("paused")
    t.see(" A Very Long Evening Wal")
    n = len(asked)
    time.sleep(.5)
    assert len(asked) <= n + 1           # it rests
    now["state"] = "playing"
    t.gone("paused")
    t.file(".config/dcos/config", "visualizer = no\n", t.home)
    t.keys("C-Space", "d")
    t.see("code 0 done")
    t.tmux("kill-server")
    t.start(boot=False, h=40)
    t.see("DCAMP")
    n = len(asked)
    time.sleep(.5)
    assert len(asked) <= n + 1 and not bars()
    s.close()


def test_radio_has_no_time_line(t):
    s, now, done, asked = play(t, True)
    t.window("panel_parts = cpu memory song programs\n")
    t.start(h=40)
    t.see("3:20")
    line = lambda: [r for r in side(t) if r[:2] in (" \u2501", " \u2500", " \u2578")]
    assert line()
    now.update(title="Radio - Night", artist="", duration=0)
    t.see("Night")
    t.wait(lambda: not line(), "the line is still there")
    rows = [r.strip() for r in side(t)]
    i = rows.index("Night")
    assert rows[i + 1] == "Radio" and re.match("\u25c2\u25c2  \u25aa\u25aa  \u25b8\u25b8 +\\d+:\\d\\d$", rows[i + 2]), rows
    assert "\u2588" in rows[i + 3] and not any(rows[i + 4:36]) and rows[36].startswith("\u25be PROGRAMS"), rows
    t.tmux("resize-window", "-t", "t", "-x", "120", "-y", "10")
    t.gone("DCAMP")
    t.see("\u266a Night")
    rows = [r.strip() for r in side(t)]
    assert "\u25b8\u25b8" in rows[rows.index("\u266a Night") + 1] and not line(), rows
    t.tmux("resize-window", "-t", "t", "-x", "120", "-y", "40")
    t.see("DCAMP")
    put_panel(t, "Down")
    t.see("Night  Radio")
    assert "\u2501" not in t.screen().split("\n")[37].split("\u25c2\u25c2")[1]
    s.close()


SUDO = '''#!/bin/sh
stty -echo; printf '[sudo] password for me: '; read p; stty echo; echo
[ "$p" = secret ] && exec "$@"
echo 'sudo: 1 incorrect password attempt'; exit 1
'''


def test_program_that_needs_root(t):
    t.program("dcprobe")
    t.program("sudo", SUDO)
    t.file("a.pcap")
    t.window()
    t.start()
    def pick():
        t.keys("C-Space", "a")
        t.see("/ search ")
        t.type("/dcprobe")
        t.keys("Enter")
    pick()
    t.see("dcprobe needs root rights. Log in with sudo and start it?  y yes  n no")
    t.type("n")
    t.gone("needs root")
    assert "dcprobe" not in tab_row(t)
    pick()
    t.see("y yes")
    t.type("y")
    t.see("[sudo] password for me:")
    t.type("wrong")
    t.keys("Enter")
    t.see("1 incorrect password attempt")
    t.see("ended with code 1. Press Enter.")
    t.keys("Enter")
    t.gone("incorrect")
    pick()
    t.see("y yes")
    t.type("y")
    t.see("[sudo] password for me:")
    t.type("secret")
    t.keys("Enter")
    t.see("dcprobe <--colors 24bit>")
    assert "secret" not in t.screen()
    t.keys("C-Space", "1")
    pick()                               # it runs already
    t.wait(lambda: "2 dcprobe \u00d7" in tab_row(t), "not shown")
    assert "needs root" not in t.screen()
    t.keys("C-Space", "f")
    t.type("/a.pcap")
    t.keys("Enter")
    t.wait(lambda: "a.pcap" in t.screen(), "no file")
    t.keys("Enter")
    t.see("a.pcap>")                     # a capture needs no rights
    assert "needs root" not in t.screen()


def test_use_of_programs(t):
    t.window()
    t.start(h=40)
    t.see("PROGRAMS")
    percent = lambda: [float(m[1]) for r in side(t) if (m := re.match(r" 1 shell.* ([\d.]+)%$", r))]
    t.wait(lambda: percent() and percent()[0] < 20, "no per cent", 8)
    t.type("while :; do :; done | while :; do :; done\n")
    t.wait(lambda: percent() and percent()[0] > 60, "it does not grow", 10)
    t.keys("C-c")
    t.wait(lambda: percent() and percent()[0] < 20, "it does not come down", 10)
    t.type("setsid -w timeout 6 sh -c 'while :; do :; done'\n")  # as sudo does
    t.wait(lambda: percent() and percent()[0] > 60, "another session is not counted", 10)


def test_volume_of_the_output(t):
    """wpctl and pactl tell about the default output, and dcamp's own volume is another."""
    s, now, done, asked = play(t, False)
    def out(text):
        t.file("new", text, t.home)      # in one step: it may be read at any time
        os.replace(t.home + "/new", t.home + "/out")
    def called():
        try:
            with open(t.home + "/called") as f:
                return f.read().splitlines()
        except FileNotFoundError:
            return []
    fake = '#!/bin/sh\ncase $1 in\nget-*) cat ~/out;;\n*) echo "$*" >> ~/called;;\nesac\n'
    corner = lambda: t.screen().split("\n")[39]
    shows = lambda text: t.wait(lambda: corner().endswith(" " + text), f"not {text}")
    out("Volume: 0.45\n")
    t.program("wpctl", fake)
    t.window()
    t.start(h=40)
    shows("vol 45%")
    out("Volume: 0.30\n")                # headphones
    shows("vol 30%")
    out("Volume: 0.30 [MUTED]\n")
    shows("muted")
    click(t, *at(t, "muted"), 64, up=False)
    t.wait(lambda: called() == ["set-volume @DEFAULT_AUDIO_SINK@ 0.35", "set-mute @DEFAULT_AUDIO_SINK@ 0"], "not set")
    out("Volume: 0.98\n")
    shows("vol 98%")
    click(t, *at(t, "vol 98%"), 64, up=False)
    t.wait(lambda: called()[2:] == ["set-volume @DEFAULT_AUDIO_SINK@ 1.00"], "over the top")
    out("Volume: 1.20\n")
    shows("vol 120%")
    # Only PulseAudio is there.
    t.program("wpctl", "#!/bin/sh\nexit 1\n")
    t.program("pactl", fake)
    out("Volume: front-left: 39322 /  60% / -13.31 dB,   front-right: 26214 /  40% / -23.88 dB\n"
        "        balance -0.33\nMute: no\n")
    shows("vol 60%")
    x, y = at(t, "\u25c2\u25c2")
    click(t, x, y, 65, up=False)
    t.wait(lambda: called()[3:] == ["set-sink-volume @DEFAULT_SINK@ 55%"], "not set by pactl")
    assert not done, done                # dcamp was left alone
    t.program("pactl", "#!/bin/sh\nexec sleep 60\n")
    t.wait(lambda: corner().endswith(" vol 70%"), "stuck", 9)
    s.close()


def test_song_on_the_panel(t):
    s, now, done, asked = play(t, False)
    t.window()
    t.start(h=40)
    t.see("DCAMP")
    t.see("Evening Walk")
    t.see("The Lanterns")
    t.see("3/12")
    t.see(" / 3:20")
    t.see("vol 70%")
    t.see("1:07")                        # the clock goes on by itself
    assert "\u266a" not in t.screen().split("\n")[39]
    x, y = at(t, "\u25c2\u25c2")
    click(t, x + 4, y)
    t.see("paused")
    click(t, x, y)
    click(t, x + 8, y)
    t.wait(lambda: done == ["toggle", "previous", "next"], "not the buttons")
    click(t, x + 12, y - 1)              # the middle of the line
    t.wait(lambda: len(done) == 4, "no seek")
    assert done[3].startswith("seek ") and 90 < int(done[3][5:]) < 120, done
    click(t, x, y, 64, up=False)
    t.wait(lambda: done[4:] == ["volume +5"], "no volume")
    click(t, *at(t, "vol 70%"), 65, up=False)
    t.wait(lambda: done[5:] == ["volume -5"], "no volume in the corner")
    t.keys("C-Space", ":")
    t.type("play or pause")
    t.keys("Enter")
    t.gone("paused")
    click(t, *at(t, "DCAMP"))            # folded it is one line
    t.gone("Evening Walk")
    t.see("\u25b8 DCAMP ")
    now["state"] = "paused"
    t.see("paused")
    now["state"] = "playing"
    t.gone("paused")
    click(t, *at(t, "DCAMP"))
    t.see("Evening Walk")
    put_panel(t, "Down")
    t.see("The panel is below")
    t.type(" ")
    t.see("Evening Walk  The Lanterns")
    assert re.search("\u25c2\u25c2  \u25b8   \u25b8\u25b8|\u25c2\u25c2  \u25aa\u25aa  \u25b8\u25b8", t.screen().split("\n")[37]) and " / 3:20" in t.screen().split("\n")[37]
    now.update(title="Radio - Night", artist="", duration=0)
    t.see("Night  Radio")
    now["state"] = "stopped"
    t.gone("Night")
    s.close()


def test_players_on_the_panel(t):
    """Several dcamps, each with a name and an output of its own."""
    on = {"repeat": "off", "muted": "no", "waiting": "no"}
    s, now, done, asked = play(t, True, "Anna", output="WH-1000XM4", selected="yes", **on)
    s2, now2, done2, asked2 = play(t, True, "Ville", title="Sandstorm", artist="Darude", output="JBL", volume=40, selected="no", **on)
    row = lambda text: next((r for r in side(t) if text in r), "")
    t.program("wpctl", '#!/bin/sh\ncase $1 in\nget-*) echo "Volume: 0.11";;\n*) echo "$*" >> ~/called;;\nesac\n')
    t.window()
    t.start(h=44)
    t.see("Evening Walk")
    t.see("Sandstorm")
    assert re.search("Anna WH-1000XM4 +70%", row("Anna")) and re.search("\u25b8 Ville Sandstorm +40%", row("Ville")), t.screen()
    at_y = lambda text: at(t, text)[1]
    assert at_y("Anna") < at_y("Evening Walk") < at_y("The Lanterns") < at_y("\u25c2\u25c2") < at_y("Ville"), t.screen()
    t.wait(lambda: asked and "\u2588" in side(t)[at_y("Ville") - 1], "no visualizer above the others")
    assert t.screen().split("\n")[43].endswith("vol 70%"), t.screen()   # not that of the default output
    x, y = at(t, "Ville")
    click(t, x + 2, y, 64, up=False)     # the wheel is for the one below it
    t.wait(lambda: done2 == ["volume +5"] and not done, "not the volume of Ville")
    click(t, x - 2, y)
    t.wait(lambda: done2[1:] == ["toggle"], "no pause")
    t.wait(lambda: "\u2016 Ville" in row("Ville"), "not seen as paused")
    click(t, *at(t, "Evening Walk"), 65, up=False)
    t.wait(lambda: done == ["volume -5"] and not os.path.exists(t.home + "/called"), "not the volume of Anna")
    now2["selected"], now["selected"] = "yes", "no"
    click(t, x + 2, y)
    t.wait(lambda: done2[2:] == ["select"] and at_y("Ville") < at_y("Sandstorm") < at_y("Anna"), "not chosen")
    assert re.search("\u25b8 Anna Evening.* 70%", row("Anna")), t.screen()
    t.keys("C-Space", ":")
    t.type("play or pause")
    t.keys("Enter")
    t.wait(lambda: done2[3:] == ["toggle"] and len(done) == 1, "the keys are not for Ville")
    now["state"], now["waiting"], now2["muted"] = "paused", "yes", "yes"
    t.wait(lambda: re.search("! Anna no output", row("Anna")) and "muted" in row("Ville"), "nobody tells that the output is gone", 9)
    now["selected"], now2["selected"] = "yes", "no"
    t.keys("C-Space", ":")
    t.type("another player")
    t.keys("Enter")
    t.wait(lambda: done[1:] == ["select"] and at_y("Anna") < at_y("Ville"), "the keys do not change the player")
    t.see("no output \u2500")
    now["state"], now["waiting"] = "playing", "no"
    put_panel(t, "Down")
    t.see("The panel is below")
    t.type(" ")
    t.see("Anna +1 Evening Walk")
    now["selected"], now2["selected"] = "no", "yes"
    click(t, *at(t, "Anna"))
    t.see("Ville +1 Sandstorm")
    s.close()                            # Anna goes home
    t.wait(lambda: "Ville" not in t.screen() and "Sandstorm" in t.screen(), "one alone needs no name", 9)
    s2.close()
    t.gone("Sandstorm")


def test_players_in_a_low_window(t):
    """No room for a line each: a number tells that there are others. One is named by its output."""
    on = {"repeat": "off", "muted": "no", "waiting": "no"}
    s, now, done, asked = play(t, False, output="WH-1000XM4", selected="yes", name="", **on)
    s2, now2, done2, asked2 = play(t, False, "JBL Tune 760NC", title="Sandstorm", artist="Darude", output="JBL Tune 760NC", volume=40, selected="no", **on)
    t.window()
    t.start(h=13)                        # the lowest one where a song is seen
    t.see("dcamp +1 Evening Wa")
    t.see("\u25c2\u25c2")
    assert "Sandstorm" not in t.screen(), t.screen()
    now2["selected"], now["selected"] = "yes", "no"
    click(t, *at(t, "dcamp +1"))
    t.wait(lambda: re.search(r"JBL Tun.* \+1 Sands", t.screen()), "the number is not after the long name")
    assert done2 == ["select"] and not done and "Evening" not in t.screen(), t.screen()
    s.close()
    t.wait(lambda: "+1" not in t.screen() and "Sandstorm" in t.screen(), "one alone needs no name", 9)
    s2.close()


def test_song(t):
    import socket, threading
    path = t.home + "/.local/state/dcamp"
    os.makedirs(path)
    playing = ["0state=playing\ntitle=Evening Walk\nartist=The Lanterns\nalbum=x\n"]
    s = socket.socket(socket.AF_UNIX)
    s.bind(path + "/socket")
    s.listen(5)
    asked = []
    def serve():
        while True:
            try:
                c, _ = s.accept()
            except OSError:
                return
            data = b""
            while True:
                d = c.recv(100)
                if not d:
                    break
                data += d
            asked.append(data)
            c.sendall(playing[0].encode())
            c.close()
    threading.Thread(target=serve, daemon=True).start()
    t.start()
    t.see("The Lanterns - Evening")
    assert asked[0] == b"status\0"
    t.type("$")
    t.see("\u266a The Lanterns - Evening Walk")
    playing[0] = "0state=paused\ntitle=Evening Walk\n"
    t.gone("The Lanterns")
    playing[0] = "0state=playing\ntitle=\nartist=\nfile=/m/No Tags.v2.flac\n"
    t.see("\u266a No Tags.v2 ")
    s.close()


SAVER = """#!/bin/sh
[ "$1" ] && exit
printf '\\033[?1049hstars'
stty -icanon -echo
dd bs=1 count=1 >/dev/null 2>&1
printf '\\033[?1049l'
"""


def test_screensaver(t):
    t.start()
    t.type(":")
    t.type("screensaver now")
    t.keys("Enter")
    t.see("dcsaver is not installed")
    t.program("dcsaver", SAVER)
    t.keys("q")
    t.see("code 0 done")
    t.tmux("kill-server")
    t.start()
    t.type("$")
    t.see("\u2502$")
    t.type("sleep 1.3")
    t.keys("Enter")
    t.keys("C-Space", ":")
    t.type("screensaver now")
    t.see("Screensaver now")
    t.keys("Enter")
    t.see("stars")
    assert "shell" not in t.screen() and "CPU" not in t.screen()
    time.sleep(1.6)
    t.type("q")                         # only ends it
    t.see("While you were away")
    t.see("sleep is ready in shell")
    t.keys("Escape")
    t.gone("While you were away")
    t.see("1 shell")
    t.keys("C-Space", ":")
    t.type("screensaver after")
    t.keys("Enter")
    t.see("starts after 10 minutes")
    assert t.config() == "saver = 10\n"


def test_screensaver_and_detach(t):
    t.program("dcsaver", SAVER)
    with_top(t)
    t.keys("C-Space", ":")
    t.type("screensaver now")
    t.keys("Enter")
    t.see("stars")
    t.tmux("kill-server")
    time.sleep(0.4)
    t.start(boot=False)
    t.see("dctop <>")


def test_check_at_start(t):
    t.start(boot=False)
    t.see("3 of 14 programs ready")
    assert re.search(r"dctop +1\.2\.3 +OK", t.screen()), t.screen()
    t.keys("Escape")
    t.gone("Press any key")
    t.keys("q")
    t.see("code 0 done")
    t.tmux("kill-server")
    t.start(boot=False)  # nothing has changed: no check
    t.see("3 of 14 dc programs ready")
    t.tmux("kill-server")
    os.unlink(t.bin + "/dctop")
    t.program("dcmon")
    t.start(boot=False)
    t.see("Press any key")
    s = t.screen()
    assert re.search(r"dctop .* gone", s) and re.search(r"dcmon .* new", s), s


def test_slow_version_does_not_hang(t):
    t.program("dcmon", "#!/bin/sh\nsleep 30\n")
    begin = time.time()
    out = subprocess.run([DCOS, "--list"], env=t.env, text=True, capture_output=True).stdout
    assert time.time() - begin < 5 and re.search(r"dcmon +OK", out), out


def test_split_and_keys(t):
    t.file("data.json", "{}")
    t.start()
    t.keys("Enter")
    t.see(f"dcjson <{t.dir}/data.json> 28 71")
    t.see("data.json ")          # the files stay
    t.type("k")
    t.see("key k")
    t.keys("C-Space")
    t.see("z zoom")
    t.keys("z")
    t.see("size 28 120")
    t.keys("C-Space", "z")
    t.see("size 28 71")
    t.keys("C-Space", "Tab")
    t.see("Enter open")
    t.keys("Tab")
    t.gone("Enter open")
    t.type("q")                  # the program ends by itself
    t.gone("1 dcjson")
    t.see("Enter open")


def test_many_programs(t):
    t.file("data.json", "{}")
    t.start()
    t.type("a")
    t.see("/ search ")
    t.type("/dctop")
    t.keys("Enter")
    t.see("dctop <>")
    t.keys("C-Space", "Tab")
    t.see("Enter open")
    t.keys("Enter")
    t.see("2 dcjson")
    t.keys("C-Space", "1")
    t.see("dctop <>")
    t.keys("C-Space", "a")       # it runs already: no second one
    t.see("/ search ")
    t.type("/dctop")
    t.keys("Enter")
    t.gone("/ search ")
    assert "3 dctop" not in t.screen()
    t.keys("C-Space", "q")
    t.see("Quit, and close dctop, dcjson?")
    t.type("n")
    t.gone("Quit, and")
    t.keys("C-Space", "x")
    t.see("Close dctop?")
    t.type("y")
    t.see("1 dcjson")
    t.keys("C-Space", "q")
    t.type("y")
    t.see("code 0 done")


def test_failing_program_stays(t):
    t.start()
    t.type("a")
    t.see("/ search ")
    t.type("/dctop")
    t.keys("Enter")
    t.see("dctop <>")
    t.type("f")
    t.see("[dctop ended with code 3. Press Enter.]")
    t.keys("Enter")
    t.gone("dctop ended")


def test_own_programs(t):
    t.file(".config/dcos/apps", "[wc]\ncommand = wc -c\nfiles = csv .tsv\nabout = Counts\n"
           "[dcjson]\nfiles = json conf5\n", t.home)
    t.file("it's $HOME; x.csv", "12345")
    t.start()
    t.keys("Enter")
    t.see(f"5 {t.dir}/it's $HOME; x.csv")
    t.see("[wc ended with code 0")


def test_mistake_in_own_programs(t):
    t.file(".config/dcos/apps", "[a]\ncolour = red\n", t.home)
    t.start()
    t.see("line 2: the keys are command, files and about")


def do(t, *a, cwd=None, **env):
    """An order from outside: the exit code, what it printed and what it complained."""
    r = subprocess.run([DCOS, "--do", *a], env={**t.env, **env}, cwd=cwd or t.dir, text=True, capture_output=True, timeout=15)
    return r.returncode, r.stdout, r.stderr


def tabs(t):
    return [r.split("\t") for r in do(t, "list")[1].splitlines()]


def test_do_without_a_session(t):
    assert do(t, "list") == (1, "", "dcos: no session is running\n")
    assert not t.sessions()
    code, out, err = do(t, "help")
    assert code == 0 and "say TEXT" in out and not err
    assert do(t)[0] == 2


def status(t, *a):
    r = subprocess.run([DCOS, "--status", *a], env=t.env, text=True, capture_output=True, timeout=20)
    return r.returncode, r.stdout, r.stderr


def in_bytes(s):
    n, unit = s.split()
    return float(n) * 1024 ** "BKMG".index(unit)


def test_status(t):
    """What the programs use, in a terminal and when nobody looks."""
    assert status(t) == (1, "", "dcos: no session is running\n")
    t.start(w=120)
    code, out, err = status(t)
    assert code == 0 and not err and out.startswith("dcos 0.") and ", in a terminal\n" in out, out + err
    big = "b = bytearray(90 << 20); b[::4096] = b[::4096]; import time; time.sleep(99)"
    for i, a in enumerate((["python3", "-c", big], ["sh", "-c", "(while :; do :; done) & wait"], ["true"], ["shell"])):
        assert do(t, "run", *a)[0] == 0
    assert do(t, "split", "sleep 77")[0] == 0
    assert do(t, "name", "2", "työ")[0] == 0                          # its width is not its bytes
    t.wait(lambda: tabs(t)[2][2] == "ended", "true goes on")
    t.keys("C-Space", "d")
    t.see("code 0 done")
    def rows():
        code, out, err = status(t)
        assert code == 0 and not err and ", detached\n\n" in out, out + err
        lines = out.split("\n")[2:-1]
        assert len({len(l) for l in lines}) == 1, out                 # the columns are straight
        assert lines[0].split() == ["TAB", "PROGRAM", "CPU", "MEMORY"], out
        return {l[:4].strip() or l[5:].split()[0]: (l[5:].split()[0], l[-16:-9].strip(), l[-8:].strip()) for l in lines[1:]}
    t.wait(lambda: in_bytes(rows()["1"][2]) > 80 << 20, "the memory is not seen", 15)
    r = rows()
    assert list(r) == ["1", "2", "3", "4.1", "4.2", "dcos", "total"], r
    assert [r[k][0] for k in ("1", "2", "3", "4.1", "4.2")] == ["python3", "työ", "true", "shell", "sleep"], r
    cpu = {k: float(v[1][:-1]) for k, v in r.items() if v[1] != "ended"}
    assert r["3"][1:] == ("ended", "-") and "3" not in cpu, r
    assert 25 < cpu["2"] < 130 and cpu["4.2"] < 10 and cpu["total"] >= cpu["2"], r    # also what it has started
    assert 80 << 20 < in_bytes(r["1"][2]) < 130 << 20 and in_bytes(r["total"][2]) > in_bytes(r["1"][2]), r
    assert 0 < in_bytes(r["4.2"][2]) < 5 << 20 and in_bytes(r["dcos"][2]) > 0, r

    assert do(t, "name", "1", 'a "b" \\ ö')[0] == 0
    code, out, err = status(t, "--json")
    assert code == 0 and not err, err
    j = json.loads(out)
    assert list(j) == ["version", "session", "detached", "seconds", "programs", "dcos", "total"] and j["detached"] is True and 2.9 < j["seconds"] < 6, j
    p = {x["tab"]: x for x in j["programs"]}
    assert list(p) == ["1", "2", "3", "4.1", "4.2"] and [x["name"] for x in p.values()] == ['a "b" \\ ö', "työ", "true", "shell", "sleep"], p
    assert p["3"] == {"tab": "3", "name": "true", "running": False, "pid": None, "cpu_percent": None, "memory_bytes": None}, p
    assert p["2"]["running"] and p["2"]["cpu_percent"] > 25 and p["1"]["memory_bytes"] > 80 << 20, p
    assert os.path.exists(f"/proc/{p['4.2']['pid']}") and j["dcos"]["pid"] in map(int, t.sessions()), j
    parts = [x for x in [*p.values(), j["dcos"]] if x["pid"]]
    assert sum(x["memory_bytes"] for x in parts) == j["total"]["memory_bytes"], j
    assert abs(sum(x["cpu_percent"] for x in parts) - j["total"]["cpu_percent"]) < 0.5, j
    assert status(t, "--json", "--ascii")[0] == 0
    r = subprocess.run([DCOS, "--json"], env=t.env, text=True, capture_output=True)
    assert r.returncode == 2 and "only for --status" in r.stderr, r


def test_status_shows_how_far_it_is(t):
    """On a terminal, but not in what is printed."""
    t.start(w=120)
    t.keys("C-Space", "d")
    t.see("code 0 done")
    for ascii, bar in (("", "━"), (" --ascii", "#")):
        t.tmux("kill-server")
        t.tmux("new-session", "-d", "-s", "t", "-x", "80", "-y", "24",
               f"{DCOS} --status{ascii} > {t.home}/out; echo ready; exec sleep 60")
        t.see("Measuring " + bar)
        t.see("ready")
        assert "Measuring" not in t.screen() and t.screen().strip() == "ready", t.screen()
        out = open(t.home + "/out").read()
        assert out.startswith("dcos 0.") and "easuring" not in out and "\r" not in out, out


def test_status_of_an_older_session(t):
    import socket, threading
    os.mkdir(f"{t.home}/dcos-{os.getuid()}", 0o700)
    s = socket.socket(socket.AF_UNIX)
    s.bind(f"{t.home}/dcos-{os.getuid()}/session")
    s.listen()
    def answer():
        for reply in (b"?there is no command pids", b"-no", b"+", b"+junk\n", b"V"):
            c = s.accept()[0]
            c.recv(10000)
            c.sendall(reply)
            c.close()
    threading.Thread(target=answer, daemon=True).start()
    code, out, err = status(t)
    assert code == 1 and not out and "dcos --do update" in err, err
    assert status(t) == (1, "", "dcos: no\n")
    for _ in range(2):
        assert status(t)[:2] == (1, "")
    assert "another version" in status(t)[2]


def sessions(t, **env):
    r = subprocess.run([DCOS, "--sessions"], env={**t.env, **env}, text=True, capture_output=True, timeout=20)
    return r.returncode, [re.split("  +", l) for l in r.stdout.splitlines()], r.stderr


def do_in(t, name, *a):
    r = subprocess.run([DCOS, "-s", name, "--do", *a], env=t.env, cwd=t.dir, text=True, capture_output=True, timeout=15)
    return r.returncode, r.stdout, r.stderr


def test_sessions(t):
    """Two of them at the same time, with their own programs."""
    assert sessions(t) == (1, [], "dcos: no session is running\n")
    t.start(w=120)
    assert do(t, "run", "dctop")[0] == 0
    t.see("dctop <>")
    assert "home" not in t.screen().split("\n")[-2]
    t.keys("C-Space", "d")
    t.see("[detached: dcos comes back to it]")
    t.tmux("kill-server")
    t.start("-s home", boot=False)
    t.see("An empty folder")
    assert do_in(t, "home", "run", "sleep 60")[0] == 0
    t.see("dcos 0.")
    t.see(" \u00b7 home")
    assert sessions(t) == (0, [["SESSION", "STATE", "PROGRAMS"], ["default", "detached", "1"], ["home", "in a terminal", "1"]], "")
    assert len(t.sessions()) == 2
    assert [r[1] for r in tabs(t)] == ["dctop"] and do_in(t, "home", "list")[1].split("\t")[1] == "sleep"
    assert do_in(t, "default", "list")[1] == do(t, "list")[1]
    assert do_in(t, "work", "list") == (1, "", "dcos: no session work is running\n")
    r = subprocess.run([DCOS, "--status", "--json", "-s", "home"], env=t.env, text=True, capture_output=True)
    assert json.loads(r.stdout)["session"] == "home", r
    r = subprocess.run([DCOS, "--status", "-s", "home"], env=t.env, text=True, capture_output=True)
    assert ", session home, in a terminal\n" in r.stdout, r
    t.keys("C-Space", "d")
    t.see("[detached: dcos -s home comes back to it]")
    t.tmux("kill-server")
    t.start("-s home", boot=False)
    t.see("sleep")
    t.keys("C-Space", "q")
    t.see("close sleep?")
    t.type("y")
    t.see("code 0 done")
    t.wait(lambda: [r[0] for r in sessions(t)[1]] == ["SESSION", "default"], "it does not end")
    assert os.listdir(f"{t.home}/dcos-{os.getuid()}").count("session.home") == 0


def test_go_to_another_session(t):
    t.start("--ascii", w=120)
    assert do(t, "run", "dctop")[0] == 0
    t.see("dctop <>")
    first = t.sessions()
    t.keys("C-Space", "S")
    t.see("n new session")
    t.see("here")
    t.type("n")
    t.see("Name of the new session:")
    t.type("a b")
    t.keys("Enter")
    t.see("Names of sessions have letters")
    t.keys("C-Space", "S")
    t.see("n new session")
    t.type("n")
    t.see("Name of the new session:")
    t.type("home")
    t.keys("Enter")
    t.see("An empty folder")
    t.wait(lambda: len(sessions(t)[1]) == 3, "it is not there")
    assert "+--" in t.screen() or "|" in t.screen()                # --ascii goes with it
    assert do_in(t, "home", "run", "sleep 60")[0] == 0
    t.see(" - home")
    t.keys("C-Space", "S")                                       # and back
    t.wait(lambda: re.search(r"default +detached +1 program ", t.screen()) and re.search(r"home +here +1 program ", t.screen()), "not listed")
    t.keys("Up", "Enter")
    t.see("dctop <>")
    assert set(first) < set(t.sessions()) and len(t.sessions()) == 2
    t.type("k")
    t.see("key k")
    assert do(t, "session", "home")[0] == 0                       # from a script
    t.see(" - home")
    code, out, err = do(t, "session", "home")
    assert code == 1 and "not shown in any terminal" in err, err
    assert do_in(t, "home", "session", "../x")[0] == 2
    t.keys("C-Space", "S")
    t.see("n new session")
    y = next(i for i, l in enumerate(t.screen().split("\n")) if "default" in l)
    click(t, 50, y)
    t.see("dctop <>")
    t.tmux("resize-window", "-t", "t", "-x", "100", "-y", "28")   # the signals work after all that
    t.see("size 26 ")
    t.keys("C-Space", "d")
    t.see("[detached: dcos comes back to it]")
    t.see("code 0 done")
    assert [r[1] for r in sessions(t)[1][1:]] == ["detached", "detached"]


def test_programs_know_their_session(t):
    t.start("-s home", w=120)
    t.type("$")
    t.see("1 shell")
    t.type(f"{DCOS} --do name . here; echo $DCOS_SESSION; {DCOS} -s work; echo $((40+2))\n")
    t.see("42")
    assert "\nhome" in t.screen().replace("│", "\n").replace(" ", "") and do_in(t, "home", "list")[1].split("\t")[1] == "here", t.screen()
    t.see("this is inside dcos")
    assert "work" not in str(sessions(t))
    code, rows, err = sessions(t, DCOS_SESSION="home")
    assert code == 0 and len(rows) == 2, rows


def test_names_of_sessions(t):
    for name in ("", "a/b", "..", "-x", "a b", "ä", "x" * 24):
        r = subprocess.run([DCOS, "-s", name], env=t.env, text=True, capture_output=True)
        assert r.returncode == 2 and "not a name" in r.stderr, (name, r)
    assert subprocess.run([DCOS, "-s"], env=t.env, capture_output=True).returncode == 2
    assert subprocess.run([DCOS, "-s", "x", "--temp"], env=t.env, capture_output=True).returncode == 2
    t.start("--temp", w=120)
    t.keys("C-Space", "S")
    t.see("There are no other sessions here: this dcos is temporary")
    d = f"{t.home}/dcos-{os.getuid()}"
    os.makedirs(d, 0o700, exist_ok=True)
    import socket
    s = socket.socket(socket.AF_UNIX)
    s.bind(d + "/session.old")
    s.close()                                                     # one that ended badly
    t.file("session.no name", "", d)
    assert sessions(t)[0] == 1
    t.tmux("kill-server")
    t.start("-s old", boot=False)                                 # its name can be used again
    t.wait(lambda: sessions(t)[1][1:] == [["old", "in a terminal", "0"]], "it does not start")


def test_sessions_and_layouts(t):
    os.mkdir(t.dir + "/sub")
    t.file(".config/dcos/layouts/web", f"folder = {t.dir}/sub\n[dctop]\n", t.home)
    t.start("-s home @web", w=120)
    t.wait(lambda: "~/work/sub" in t.screen(), "the layout does not open")


def test_update_of_a_session_with_a_name(t):
    t.start("-s home", program=own_dcos(t))
    assert do_in(t, "home", "run", "dctop")[0] == 0
    t.see("dctop <>")
    pids = t.sessions()
    another(t)
    t.keys("C-Space", "U")
    t.see("the programs went on")
    t.see("\u00b7 home")
    assert t.sessions() == pids and do_in(t, "home", "list")[1].split("\t")[1] == "dctop"
    another(t, "#!/bin/sh\necho dcos 0.46.0\n")
    r = do_in(t, "home", "update")
    assert r[0] == 1 and "does not know sessions with a name" in r[2], r
    t.keys("C-Space", "S")
    t.see("n new session")
    t.keys("Escape")
    t.gone("n new session")
    another(t)
    assert do_in(t, "home", "session", "default")[0] == 0         # the client still can
    t.wait(lambda: [r[0] for r in sessions(t)[1]] == ["SESSION", "default", "home"], "it does not go")


def test_an_older_client_stays(t):
    """It does not know what to do with another session."""
    import array, pty, socket, struct
    t.start(w=120)
    t.keys("C-Space", "d")
    t.see("code 0 done")
    master, slave = pty.openpty()
    s = socket.socket(socket.AF_UNIX)
    s.connect(f"{t.home}/dcos-{os.getuid()}/session")
    hello = struct.pack("=I4i", 0x64630401, 24, 1, 0, 0).ljust(7724, b"\0")
    s.sendmsg([hello], [(socket.SOL_SOCKET, socket.SCM_RIGHTS, array.array("i", [slave, slave]))])
    s.settimeout(5)
    assert s.recv(1) == b"T"
    code, out, err = do(t, "session", "home")
    assert code == 1 and "older version" in err, err
    assert "home" not in str(sessions(t)) and sessions(t)[1][1][1] == "in a terminal"
    s.close()


def test_the_keys_tell_of_update_and_sessions(t):
    t.start(w=130, h=36)
    t.keys("C-Space")
    t.see("U update dcos")
    t.see("S sessions")


def test_list_of_layouts(t):
    t.start(w=130, h=36)
    t.keys("C-Space")
    t.see("L layouts")
    t.keys("L")
    t.see("None yet")
    t.keys("Enter", "Down", "DC")                                 # there is nothing to do these to
    t.see("None yet")
    t.type("s")
    t.see("Name of the layout:")
    t.type("plain\n")
    t.see("Saved. dcos @plain or Ctrl+Space L opens it")
    assert do(t, "run", "dctop")[0] == 0
    t.see("dctop <>")
    os.mkdir(t.dir + "/sub")
    t.file(".config/dcos/layouts/web", f"folder = {t.dir}/sub\n\nprogram = dcjson\n\nprogram = shell\ncalled = tests\n", t.home)
    t.keys("C-Space", "L")
    t.see("Enter open")
    s = t.screen()
    assert re.search(r"plain .* ~/work ", s) and re.search(r"web +dcjson, tests .* ~/work/sub ", s), s
    t.type("s")                                                   # the name of the last one is there
    t.see("Name of the layout: plain")
    t.keys("Enter")
    t.see("Saved. dcos @plain")
    t.keys("C-Space", "L")
    t.wait(lambda: re.search(r"plain +dctop .* ~/work ", t.screen()), "it was not kept")
    t.keys("Down", "Enter")
    t.see("Layout web")
    t.wait(lambda: "~/work/sub" in t.screen() and "tests" in t.screen(), "the layout does not open")
    t.keys("C-Space", "L")
    t.see("Enter open")
    y = next(i for i, l in enumerate(t.screen().split("\n")) if re.search(r"plain +dctop", l))
    click(t, 50, y)
    t.see("Layout plain")
    t.gone("Enter open")
    t.keys("C-Space", "L")
    t.see("Enter open")
    click(t, 2, 20)                                               # outside
    t.gone("Enter open")
    t.keys("C-Space", "L")
    t.see("Enter open")
    t.keys("End", "DC")
    t.see("Remove the layout web?")
    t.type("n")
    t.gone("Remove the layout")
    assert os.path.exists(t.home + "/.config/dcos/layouts/web")
    t.keys("C-Space", "L")
    t.see("Enter open")
    t.keys("End", "DC")
    t.see("Remove the layout web?")
    t.type("y")
    t.see("Enter open")                                           # the list comes back
    assert "tests" not in t.screen().split("Layouts")[1].split("Enter open")[0]
    assert os.listdir(t.home + "/.config/dcos/layouts") == ["plain"]


def test_many_layouts_in_a_small_window(t):
    for i in range(30):
        t.file(f".config/dcos/layouts/n{i:02}", f"folder = {t.dir}\n\nprogram = shell\n", t.home)
    t.file(".config/dcos/layouts/n05", "\0\1 strange", t.home)
    t.start(w=60, h=14)
    t.keys("C-Space", "L")
    t.see("n00")
    assert "n29" not in t.screen()
    t.keys("Up")
    t.see("n29")
    t.gone("n00")
    t.keys("Home")
    t.see("n00")
    t.keys("Escape")
    t.gone("n00")


def test_do_say(t):
    t.start()
    assert do(t, "say", "it is", "ready\x1b[31m\n") == (0, "", "")
    t.see("it is ready [31m")
    t.type("$")
    t.see("1 shell")
    do(t, "say", "hello")
    t.type("ab")                        # keys to a program do not take it away at once
    t.see("$ ab")
    t.see("hello")
    time.sleep(4)
    t.type("c")
    t.patience = 9                      # the card
    t.gone("hello")
    do(t, "warn", "x" * 5000)           # is cut
    t.see("x" * 50)
    assert do(t, "say", "y" * 70000) == (1, "", "dcos: that is too long\n")
    t.keys("C-Space", "d")
    t.see("code 0 done")
    assert do(t, "say", "while you were away")[0] == 0
    t.tmux("kill-server")
    t.start(boot=False)
    t.see("while you were away")


def test_cards(t):
    settings(t, "notices = 2")
    t.start()
    t.type("$")
    t.see("1 shell")
    do(t, "say", "the build of everything is ready and it is " + "very " * 14 + "good")
    t.see("* Message")
    rows = t.screen().split("\n")
    y = next(i for i, l in enumerate(rows) if "* Message" in l)
    assert y == 1 and "the build" in rows[2] and "good" in rows[3] + rows[4], t.screen()
    t.gone("* Message")                 # by itself
    t.see("the build of")               # the last line has it
    do(t, "warn", "it failed")
    t.see("! Warning")
    time.sleep(2.5)
    assert "! Warning" in t.screen()    # nobody may have looked
    t.type("echo a$((40+2))")
    t.keys("Enter")
    t.see("a42")                        # the keys were for the program
    t.gone("! Warning")
    for i in range(6):
        do(t, "warn", f"number {i}")
    t.see("number 5")
    assert t.screen().count("! Warning") == 4 and "number 1" not in t.screen(), t.screen()
    do(t, "warn", "number 5")           # the same again
    time.sleep(0.3)
    assert t.screen().count("! Warning") == 4
    assert "! Warning ×2" in t.screen()
    top, text = t.screen("-e").split("\n")[1:3]
    assert not re.search(r"\x1b\[(\d+;)*7m", top), repr(top)   # not every terminal reverses colors
    ground = [re.findall(r"48;[\d;]+", s)[-1] for s in (top.split("! Warning")[0], text.split("number 5")[0])]
    assert ground[0] != ground[1], ground
    x, y = at(t, "! Warning")
    click(t, x + 3, y)                  # no tab to go to
    t.wait(lambda: t.screen().count("! Warning") == 3, "the card stays")


def test_card_goes_to_its_tab(t):
    t.env["SHELL"] = "/bin/bash"        # tells how a command ended
    settings(t, "notices = 30")
    t.start()
    t.type("$")
    t.see("1 shell")
    t.type("(sleep 1.5; false)")
    t.keys("Enter")
    t.keys("C-Space", "$")
    t.see("2 shell")
    t.see("! Failed")
    t.see("a click goes there")
    x, y = at(t, "a click goes")
    click(t, x, y)
    t.gone("! Failed")
    t.see("(sleep 1.5; false)")
    t.type("sleep 1.5")
    t.keys("Enter")
    t.keys("C-Space", "2")
    t.see("* Ready")
    t.keys("C-Space", "1")              # it is seen there
    t.gone("* Ready")
    t.type("sleep 1.5; printf '\\a'")
    t.keys("Enter")
    t.keys("C-Space", "2")
    t.see("! Bell")
    rows = t.screen().split("\n")
    click(t, rows[1].index("×"), 1)      # only away
    t.gone("! Bell")
    assert "sleep 1.5" not in t.screen()


def test_no_cards(t):
    settings(t, "notices = 0")
    t.start()
    do(t, "warn", "only a line")
    t.see("only a line")
    assert "Warning" not in t.screen()


def test_do_from_a_shell_of_the_session(t):
    t.start()
    t.type("$")
    t.see("1 shell")
    t.type(f"{DCOS} --do say from inside; echo code $?")
    t.keys("Enter")
    t.see("code 0")
    t.see(" from inside")
    t.type(f"{DCOS} --do run 'echo a; echo $((40+2))'")
    t.keys("Enter")
    t.see("2 echo")
    t.see("42")
    assert len(t.sessions()) == 1


def test_do_wrong(t):
    t.start()
    assert do(t, "dance") == (2, "", "dcos: there is no command dance. Try dcos --do help\n")
    for a in (("say",), ("open",), ("open", "a", "b"), ("list", "x"), ("show",)):
        code, out, err = do(t, *a)
        assert code == 2 and "not used like that" in err, err
    code, out, err = do(t, "open", "nothing.txt")
    assert code == 1 and "nothing.txt: No such file" in err
    assert do(t, "show", "7")[2] == "dcos: There is no tab 7\n"
    assert do(t, "action", "no")[2] == "dcos: There is no action no\n"
    assert "No such file" not in t.screen() and "There is no" not in t.screen()
    t.type("n")
    t.see("New folder:")                # the folder does not change under a question
    assert do(t, "open", "/") == (1, "", "dcos: a question or a list is open in dcos\n")
    assert do(t, "say", "x")[0] == 0
    t.see("New folder:")


def test_do_with_an_older_session(t):
    """Something else than this version answers, or nothing does."""
    import socket, threading
    os.mkdir(f"{t.home}/dcos-{os.getuid()}", 0o700)
    s = socket.socket(socket.AF_UNIX)
    s.bind(f"{t.home}/dcos-{os.getuid()}/session")
    s.listen()
    def answer():
        for reply in (b"V", b""):
            c = s.accept()[0]
            c.recv(10000)
            c.sendall(reply)
            c.close()
    threading.Thread(target=answer, daemon=True).start()
    code, out, err = do(t, "list")
    assert code == 1 and "another version" in err, err
    code, out, err = do(t, "list")
    assert code == 1 and "does not answer" in err, err


def test_do_broken_orders(t):
    import socket, struct
    t.start()
    for data in (struct.pack("II", 0x64630402, 0), struct.pack("II", 0x64630402, 0xffffffff) + b"x", struct.pack("II", 0x64630402, 3) + b"abc",
                 struct.pack("II", 0x64630402, 3) + b"a\0b\0", struct.pack("II", 0x64630402, 1) + b"\0", struct.pack("I", 0x64630402)):
        s = socket.socket(socket.AF_UNIX)
        s.connect(f"{t.home}/dcos-{os.getuid()}/session")
        s.sendall(data)
        s.shutdown(socket.SHUT_WR)
        s.settimeout(5)
        try:
            assert not s.recv(1000).startswith(b"+")
        except ConnectionResetError:
            pass
    assert do(t, "list") == (0, "", "")


def test_do_open(t):
    t.file("sub/a b.txt", "x")
    t.file("odd:12", "x")
    t.file("bin.dat", "\0\1\2")
    os.chmod(t.file("tool", "#!/bin/sh\ntouch ran\n"), 0o755)
    shutil.copy("/bin/true", t.dir + "/binary")
    t.start()
    assert do(t, "open", "a b.txt:7", cwd=t.dir + "/sub")[0] == 0
    t.see(f"dcedit <+7 {t.dir}/sub/a b.txt>")
    assert do(t, "open", "sub/a b.txt:9:3")[0] == 0
    t.see(f"dcedit <+9 {t.dir}/sub/a b.txt>")
    assert do(t, "open", "odd:12")[0] == 0
    t.see(f"dcedit <{t.dir}/odd:12>")
    assert do(t, "open", "tool")[0] == 0    # a program is not run
    t.see(f"dcedit <{t.dir}/tool>")
    err = do(t, "open", "binary")[2]
    assert "is not text" in err, err
    assert do(t, "open", "sub")[0] == 0
    t.see("work/sub")
    assert do(t, "open", "..", cwd=t.dir + "/sub")[0] == 0
    t.see("odd:12")
    assert not os.path.exists(t.dir + "/ran") and len(tabs(t)) == 4


def test_do_run_and_list(t):
    os.mkdir(t.dir + "/sub")
    t.start(w=200)
    assert tabs(t) == []
    assert do(t, "run", "pwd; echo $((6*7))", cwd=t.dir + "/sub")[0] == 0
    t.see("work/sub")
    t.see("42")
    t.see("[pwd ended with code 0")
    assert do(t, "run", "printf", "<%s>", "a  b", "$HOME")[0] == 0    # words are not read by a shell
    t.see("<a  b><$HOME>")
    assert do(t, "run", "dctop")[0] == 0
    t.see("dctop <>")
    assert do(t, "run", "dctop")[0] == 0    # it runs already
    assert do(t, "run", "sleep 60")[0] == 0
    assert do(t, "run", "sleep 61")[0] == 0 # another command of the same name
    assert do(t, "run", "shell", cwd=t.dir + "/sub")[0] == 0
    t.see("6 shell")
    t.wait(lambda: tabs(t)[5][2] == "idle", "the shell is not idle")
    assert [r[:3] + r[4:] for r in tabs(t)] == [["1", "pwd", "ended", ""], ["2", "printf", "ended", ""], ["3", "dctop", "busy", ""],
                                               ["4", "sleep", "busy", ""], ["5", "sleep", "busy", ""], ["6", "shell", "idle", "*"]], tabs(t)
    assert tabs(t)[5][3] == t.dir + "/sub"
    assert do(t, "show", "dctop")[0] == 0 and tabs(t)[2][4] == "*"
    assert do(t, "show", "5")[0] == 0 and tabs(t)[4][4] == "*"
    assert do(t, "show", "files")[0] == 0 and not any(r[4] for r in tabs(t))
    for i in range(3):
        assert do(t, "run", "sleep 60")[0] == 0
    assert "9 tabs are open already" in do(t, "run", "sleep 60")[2]


def test_do_split(t):
    t.window()
    t.start(w=140)
    t.see("1 shell")
    assert do(t, "split", "echo be''low; sleep 60")[0] == 0
    t.see("below")
    t.see(" 1 shell\u00b7echo")
    assert do(t, "beside", "echo ri''ght; sleep 60")[0] == 0    # the lower half is divided
    t.see("right")
    row = next(r for r in t.screen().split("\n") if "right" in r)
    assert row.startswith("\u2502below"), row
    code, out, err = do(t, "beside")
    assert code == 1 and "This half has two programs already" in err, err
    assert do(t, "show", "1.1")[0] == 0
    assert do(t, "beside")[0] == 0
    t.wait(lambda: [r[:2] for r in tabs(t)] == [["1.1", "shell"], ["1.2", "shell"], ["1.3", "echo"], ["1.4", "echo"]], "no shell")
    assert do(t, "run", "dctop")[0] == 0
    t.see("2 dctop")
    assert do(t, "run", "shell")[0] == 0
    t.see("3 shell")
    assert do(t, "split", "dctop")[0] == 0  # it runs already, and is moved
    t.wait(lambda: [r[:2] for r in tabs(t)][4:] == [["2.1", "shell"], ["2.2", "dctop"]], "not moved")


def test_do_split_in_a_small_window(t):
    t.window()
    t.start(w=60, h=10)
    t.see("$")
    assert "too low" in do(t, "split", "sleep 60")[2]
    assert len(tabs(t)) == 1


def test_commands_are_not_in_layouts(t):
    t.start(w=140)
    t.type("$")
    t.see("1 shell")
    do(t, "split", "sleep 60")
    t.see("1 shell\u00b7sleep")
    t.keys("C-Space", ":")
    t.type("save the layout")
    t.keys("Enter")
    t.see("Name of the layout:")
    t.type("w")
    t.keys("Enter")
    t.see("Saved.")
    with open(t.home + "/.config/dcos/layouts/w") as f:
        s = f.read()
    assert "sleep" not in s and "shell" in s, s


OWN = """# mine
[Show the names]
key = P
command = printf '<%s>\\n' "$@"; pwd

[Count = in the background]
key = ä
command = cat -- "$@" >"$PWD/out"; echo fine
tab = no

[Fails]
key = X
command = echo "no way" >&2; echo more >&2; exit 4
tab = no
"""


def test_own_actions(t):
    settings(t, "notices = 0")          # a card would be over what is looked for
    t.file(".config/dcos/actions", OWN, t.home)
    t.file("a b", "1")
    t.file("c'd", "2")
    t.file("e", "3")
    t.start()
    t.type("P")                         # the one under the cursor
    t.see("1 Show the names")
    t.see(f"<{t.dir}/a b>")
    t.see("[Show the names ended with code 0")
    t.keys("Enter")
    t.see("1 of 3")
    t.type("  ")
    t.see("2 marked")
    t.type("ä")
    t.see("Count = in the background: ready")
    t.wait(lambda: t.names() == ["a b", "c'd", "e", "out"] and t.read("out") == "12", "not run")
    t.see(" out ")
    t.type("X")
    t.see("Fails failed with code 4: no way")
    assert "more" not in t.screen()
    t.type(":")
    t.see(" Find ")
    t.type("show the na")
    t.see("P ")
    t.keys("Enter")
    t.see(f"<{t.dir}/c'd>")
    assert do(t, "chosen")[1] == f"{t.dir}/a b\n{t.dir}/c'd\n"
    os.remove(t.dir + "/out")
    assert do(t, "action", "Count = in the background")[0] == 0
    t.wait(lambda: "out" in t.names() and t.read("out") == "12", "not run")


def test_own_action_that_leaves_something_running(t):
    t.file(".config/dcos/actions", "[Go]\nkey = P\ncommand = sleep 3 & echo x >&2\ntab = no\n", t.home)
    t.start()
    t.patience = 2
    t.type("P")
    t.see("Go: ready")


def test_own_actions_with_very_many_files(t):
    t.file(".config/dcos/actions", "[Count]\nkey = P\ncommand = echo $# files\n[Behind]\nkey = B\ncommand = echo $# >out\ntab = no\n", t.home)
    for i in range(3000):
        open(f"{t.dir}/{i:04}-{'x' * 100}", "w").close()
    t.start()
    t.type("*")
    t.see("3000 marked")
    t.type("P")
    t.see("3000 files")
    t.keys("Enter")
    t.type("B")
    t.wait(lambda: "out" in t.names() and t.read("out") == "3000\n", "not run")


def test_edit_own_actions(t):
    t.program("dcedit", EDITOR % """printf '[Mine]\\nkey = P\\ncommand = echo made it\\n' >"$1" """)
    t.start()
    t.type(":")
    t.type("your own actions")
    t.keys("Enter")
    t.see("1 dcedit")
    with open(t.home + "/.config/dcos/actions") as f:
        text = f.read()
    assert "Take away the #" in text and all(r.startswith("#") for r in text.splitlines())
    t.keys("Enter")
    t.gone("1 dcedit")
    t.type("P")
    t.see("made it")


def test_mistakes_in_own_actions(t):
    for text, why in (("key = P\n", "line 1: a [name] has to come first"), ("[a\n", "line 1: a name in [ ]"),
                      ("[a]\ncommand = x\nkey = c\n", "line 3: dcos uses that key itself"),
                      ("[a]\ncommand = x\nkey = PP\n", "line 3: the key is one letter"), ("[a]\nkey = P\n", "a has no command"),
                      ("[a]\ncommand = x\nkey = P\n[b]\ncommand = y\nkey = P\n", "line 6: another action has that key"),
                      ("[a]\ncommand = x\ntab = maybe\n", "line 3: tab is yes or no"), ("[a]\ncolour = red\n", "line 2: the keys are"),
                      ("[a]\ncommand\n", "line 2: KEY = VALUE")):
        t.file(".config/dcos/actions", text, t.home)
        if not t.sessions():
            t.start()
        else:
            t.type("P")
        t.see(why)
    t.file("work/.config/dcos/actions", "[a]\nkey = P\ncommand = touch bad\n", t.home)  # that of a project is not read
    t.file(".config/dcos/actions", "", t.home)
    t.type("P")
    time.sleep(0.3)
    assert "bad" not in t.names()


def test_keys_that_dcos_uses_itself(t):
    with open(os.path.dirname(os.path.dirname(os.path.abspath(__file__))) + "/src/main.c") as f:
        s = f.read()
    part = s[s.index("static void files_key(const Event *ev)\n{"):]
    part = part[part.index("    switch (ev->key) {"):part.index("    default:\n        if (load_own()")]
    used = set(re.findall(r"case '(.)'", part))
    said = set(re.search(r'files_keys\[\] = "(.*)";', s).group(1))
    assert used == said and len(used) > 30, used ^ said


def a_shell(t):
    bash(t)
    t.start()
    t.tmux("set-option", "-s", "set-clipboard", "on")
    t.type("$")
    t.see("\u2502$")


def test_find_in_what_was_written(t):
    a_shell(t)
    t.type("seq -f 'Row %g.' 1 200\r")
    t.see("Row 200.")
    t.keys("C-Space")
    t.type("/")
    t.see("Find what was written:")
    t.type("row 5")
    t.keys("Enter")
    t.see("Row 59.")                    # the last one first, whatever the case
    t.see("lines back")
    t.see("earlier, later")
    t.type("n")
    t.see("Row 58.")
    for _ in range(9):
        t.type("n")
    t.see("Row 5.")
    t.gone("Row 58.")
    t.type("y")                         # the line of the cursor
    t.see("Copied 1 line")
    assert t.tmux("show-buffer") == "Row 5.\n"
    t.see("Row 200.")
    t.keys("C-Space")
    t.type("/")
    t.see("Find what was written:")
    t.type("ROW")                       # a capital letter: just that
    t.keys("Enter")
    t.see("There is no earlier ROW")
    t.type("echo back\r")               # the keys are the shell's again
    t.see("\u2502back")


def test_choose_text_to_copy(t):
    a_shell(t)
    t.type("clear; printf 'one two\\nthree four\\nfive  \\n'\r")
    t.see("five")
    t.gone("clear")
    t.keys("C-Space")
    t.type("c")
    t.see("Space mark")
    t.type("g")
    t.type("w")                         # to "two"
    t.type(" ")
    t.see("Esc unmark")
    t.type("j")
    t.type("y")
    t.see("Copied 2 lines")
    assert t.tmux("show-buffer") == "two\nthree"
    t.keys("C-Space")
    t.type("cgVjy")                     # whole lines
    t.wait(lambda: t.tmux("show-buffer") == "one two\nthree four\n", "no lines")
    t.keys("C-Space")
    t.type("cgrjlly")                   # a block
    t.wait(lambda: t.tmux("show-buffer") == "one\nthr", "no block")
    t.keys("C-Space")
    t.type("P")                         # it waits for Enter
    t.see("$ one")
    t.keys("C-c")
    t.keys("C-Space")
    t.type("c")
    t.see("Space mark")
    t.keys("Escape")
    t.gone("Space mark")
    t.type("echo b$((1+1))\r")
    t.see("b2")


def test_text_that_goes_on_is_one_line(t):
    a_shell(t)
    t.type("clear; printf 'a%.0s' $(seq 100); echo END\r")
    t.see("END")
    t.gone("clear")
    t.keys("C-Space")
    t.type("/")
    t.see("Find what was written:")
    t.type("aaaend")
    t.keys("Enter")
    t.see("Space mark")
    t.type("gV")
    t.type("jy")
    t.see("Copied 1 line")
    assert t.tmux("show-buffer") == "a" * 100 + "END\n"


def test_mouse_chooses_text(t):
    a_shell(t)
    t.type("clear; echo alpha beta gamma\r")
    t.see("\u2502alpha")
    t.gone("clear")
    x, y = at(t, "beta")
    click(t, x, y, up=False)
    t.type(f"\x1b[<32;{x + 3};{y + 1}M")
    t.type(f"\x1b[<32;{x + 4};{y + 1}M")
    t.see("Esc unmark")
    t.type(f"\x1b[<0;{x + 4};{y + 1}m")
    t.see("Copied 1 line")
    assert t.tmux("show-buffer") == "beta"
    t.gone("Esc unmark")
    click(t, x, y)                      # a click alone copies nothing
    t.type("echo on\r")
    t.see("\u2502on")
    assert t.tmux("show-buffer") == "beta"


def test_reading_stays_when_more_is_written(t):
    a_shell(t)
    t.type("clear; echo first; sleep 1.5; seq 300 400\r")
    t.see("\u2502first")
    t.keys("C-Space")
    t.type("cg")
    t.see("lines back")
    t.see("first")
    t.type("y")
    t.see("Copied 1 line")
    assert t.tmux("show-buffer") == "first\n"
    t.see("400")


def test_length_of_the_history(t):
    settings(t, "history = 100\n")
    a_shell(t)
    t.type("seq 1000 1999\r")
    t.see("1999")
    t.keys("C-Space")
    t.type("cg")
    t.see(" 100 lines back")
    t.close()


def test_name_of_a_tab(t):
    a_shell(t)
    t.keys("C-Space")
    t.type("r")
    t.see("Name of the tab:")
    t.type("server")
    t.keys("Enter")
    t.see("1 server")
    assert "shell" not in tab_row(t)
    t.keys("C-Space")
    t.type("r")
    t.see("Name of the tab: server")
    t.keys("C-u")
    t.type("7")
    t.keys("Enter")
    t.see("A tab cannot be called 7")
    t.see("1 server")
    assert do(t, "name", "server", "my log")[0] == 0
    t.see("1 my log")
    assert do(t, "list")[1].split("\t")[1] == "my log"
    t.keys("C-Space")
    t.type(":")
    t.type("Save the layout")
    t.keys("Enter")
    t.see("Name")
    t.keys("C-u")
    t.type("lay")
    t.keys("Enter")
    t.wait(lambda: os.path.exists(t.home + "/.config/dcos/layouts/lay"), "no layout")
    with open(t.home + "/.config/dcos/layouts/lay") as f:
        assert "\ncalled = my log\n" in f.read()
    assert do(t, "name", "my log", "")[0] == 0
    t.see("1 shell")


def test_orders_to_a_program(t):
    a_shell(t)
    code, out, err = do(t, "send", "shell", "(sleep 1; exit 7)")
    assert (code, out, err) == (0, "", "")
    began = time.time()
    assert do(t, "wait", "1")[0] == 7
    assert time.time() - began > 0.6
    assert do(t, "wait", ".")[0] == 7  # it is over already
    assert do(t, "send", "1", "echo", "a", "b$((1+1))")[0] == 0
    assert do(t, "wait", "1")[0] == 0
    lines = do(t, "read", "1")[1].split("\n")
    assert "a b2" in lines, lines
    assert do(t, "send", "1", "seq 500")[0] == 0
    assert do(t, "wait", "1")[0] == 0
    assert do(t, "read", "1", "3")[1].split("\n")[:2] == ["499", "500"]
    everything = do(t, "read", "1", "all")[1].split("\n")
    assert "1" in everything and "500" in everything and "a b2" in everything
    assert do(t, "read", "1", "few")[0] == 2
    assert do(t, "keys", "1", "x", "y", "ctrl-u", "e", "c", "h", "o", "space", "K", "enter")[0] == 0
    t.see("\u2502K")
    code, out, err = do(t, "keys", "1", "x", "hyper")
    assert code == 2 and "there is no key hyper" in err
    assert "$ x" not in t.screen()
    code, out, err = do(t, "send", "nothing", "x")
    assert code == 1 and "there is no tab nothing" in err


def test_order_to_a_shell_that_is_starting(t):
    a_shell(t)
    assert do(t, "run", "bash -c 'read x; echo got $x; exit 3'")[0] == 0
    assert do(t, "send", "2", "it")[0] == 0
    assert do(t, "wait", "2")[0] == 3
    assert "got it" in do(t, "read", "2")[1]
    assert do(t, "send", "2", "it")[0] == 1
    assert do(t, "close", "2")[0] == 0
    assert len(tabs(t)) == 1
    assert do(t, "split")[0] == 0
    assert do(t, "send", "1.2", "echo n$((3+4))")[0] == 0
    assert do(t, "wait", "1.2")[0] == 0
    assert "n7" in do(t, "read", "1.2")[1]


def test_wait_for_a_tab_that_is_closed(t):
    a_shell(t)
    assert do(t, "send", "1", "sleep 50")[0] == 0
    p = subprocess.Popen([DCOS, "--do", "wait", "1"], env=t.env, text=True, stderr=subprocess.PIPE)
    gone = subprocess.Popen([DCOS, "--do", "wait", "1"], env=t.env, text=True, stderr=subprocess.PIPE)
    time.sleep(0.4)
    assert p.poll() is None
    gone.kill()                         # nobody waits any more
    gone.communicate()
    assert do(t, "close", "1")[0] == 0
    said = p.communicate(timeout=5)[1]
    assert p.returncode == 1 and "the tab was closed" in said
    assert do(t, "list")[1] == ""


def test_shell_and_history(t):
    t.start()
    t.type("$")
    t.see("1 shell")
    t.type("pwd; seq 100")
    t.keys("Enter")
    t.see("100")
    t.keys("S-PPage")
    t.see("lines back")
    t.type(" ")
    t.gone("lines back")
    t.type("touch made")
    t.keys("Enter")
    t.see(" made ")              # the list follows the folder
    t.type("exit")
    t.keys("Enter")
    t.gone("1 shell")


def test_copy_never_overwrites(t):
    t.file("a.txt", "one")
    t.file("sub/a.txt", "two")
    t.start()
    t.pick("a.txt")
    t.type("c")
    t.see("1 item to copy")
    t.unfilter()
    t.keys("Home", "Enter")
    t.see("~/work/sub")
    t.type("v")
    t.see("Copied 1 item")
    assert t.read("sub/a.txt") == "two" and t.read("sub/a (2).txt") == "one"
    t.type("v")
    t.wait(lambda: os.path.exists(t.dir + "/sub/a (3).txt"), "no third")
    t.see("a (3).txt")
    t.type("u")
    t.wait(lambda: not os.path.exists(t.dir + "/sub/a (3).txt"), "not undone")
    t.see("Undone: 1 item")
    assert t.read("a.txt") == "one"


def test_copy_tree(t):
    t.file("tree/x/y.txt", "deep")
    os.symlink("x/y.txt", t.dir + "/tree/link")
    os.chmod(t.dir + "/tree/x/y.txt", 0o640)
    os.utime(t.dir + "/tree/x/y.txt", (1e9, 1e9))
    t.start()
    t.type("cv")
    t.see("Copied 1 item")
    n = t.dir + "/tree (2)"
    st = os.stat(n + "/x/y.txt")
    assert st.st_mode & 0o777 == 0o640 and st.st_mtime == 1e9 and os.readlink(n + "/link") == "x/y.txt"
    t.keys("Home", "Enter")
    t.see("work/tree ")
    t.type("v")
    t.see("a folder cannot go into itself")
    assert sorted(os.listdir(t.dir + "/tree")) == ["link", "x"]


def test_special_file_is_not_half_copied(t):
    t.file("tree/a", "a")
    os.mkfifo(t.dir + "/tree/pipe")
    t.start()
    t.type("cv")
    t.see("which are not copied")
    assert t.names() == ["tree"], t.names()


def test_move_and_undo(t):
    t.file("a", "a")
    t.file("b", "b")
    os.mkdir(t.dir + "/sub")
    t.start()
    t.keys("End", "Space", "Up", "Space")
    t.see("2 marked")
    t.type("x")
    t.see("2 items to move")
    t.keys("Home", "Enter")
    t.see("~/work/sub")
    t.type("v")
    t.see("Moved 2 items")
    assert t.names() == ["sub"] and sorted(os.listdir(t.dir + "/sub")) == ["a", "b"]
    t.type("u")
    t.see("Undone: 2 items")
    assert t.names() == ["a", "b", "sub"]


def test_move_to_another_disk(t):
    other = tempfile.mkdtemp(prefix="dcos-test-", dir="/dev/shm")
    try:
        if os.stat(other).st_dev == os.stat(t.dir).st_dev:
            return
        t.file("tree/f", "data")
        os.symlink(other, t.dir + "/zz")
        t.start()
        t.pick("tree")
        t.type("x")
        t.unfilter()
        t.keys("End", "Enter")
        t.see("work/zz")
        t.type("v")
        t.see("Moved 1 item")
        with open(other + "/tree/f") as f:
            assert f.read() == "data"
        assert t.names() == ["zz"]
        t.type("u")
        t.see("Undone: 1 item")
        assert t.read("tree/f") == "data" and os.listdir(other) == []
    finally:
        shutil.rmtree(other)


def test_trash_and_undo(t):
    t.file("ä b.txt", "mine")
    t.start()
    t.type("d")
    t.see("Moved to the trash: 1 item")
    trash = t.home + "/.local/share/Trash"
    assert t.names() == [] and os.listdir(trash + "/files") == ["ä b.txt"]
    with open(trash + "/info/ä b.txt.trashinfo") as f:
        assert f"Path={t.dir}/%C3%A4%20b.txt\n" in f.read()
    t.type("u")
    t.see("Undone: 1 item")
    assert t.read("ä b.txt") == "mine" and os.listdir(trash + "/info") == []


def test_undo_does_not_overwrite(t):
    t.file("a", "old")
    t.start()
    t.type("d")
    t.see("Moved to the trash")
    t.file("a", "new")
    t.type("u")
    t.see("1 not done")
    assert t.read("a") == "new"
    os.unlink(t.dir + "/a")
    t.type("u")                  # it can be tried again
    t.see("Undone: 1 item")
    assert t.read("a") == "old"


def test_rename_and_new_folder(t):
    t.file("a", "a")
    t.file("b", "b")
    t.start()
    t.type("R")
    t.see("New name:")
    t.keys("C-u")
    t.type("b")
    t.keys("Enter")
    t.see("there is one with that name already")
    assert t.read("b") == "b"
    t.type("R")
    t.keys("C-u")
    t.type("öö")
    t.keys("BSpace", "Enter")
    t.wait(lambda: t.names() == ["b", "ö"], "not renamed")
    t.type("n")
    t.see("New folder:")
    t.type("x/y")
    t.keys("Enter")
    t.see("cannot have a /")
    t.type("n")
    t.type("dir")
    t.keys("Enter")
    t.wait(lambda: "dir" in t.names(), "no folder")
    t.type("u")
    t.wait(lambda: "dir" not in t.names(), "the folder stays")
    t.see("Undone: 1 item")
    t.type("u")
    t.wait(lambda: t.names() == ["a", "b"], "not undone")


def test_stop_copying(t):
    with open(t.dir + "/big", "wb") as f:
        f.truncate(200 << 30)    # takes no room, and would take minutes
    t.start()
    t.type("cv")
    t.see("Ctrl+C stops")
    t.keys("C-c")
    t.see("1 not done")
    assert t.names() == ["big"], t.names()


def test_strange_names(t):
    open(os.fsencode(t.dir) + b"/bad\xff\x1b[31mname", "w").close()
    t.file("漢字漢字漢字漢字漢字漢字漢字漢字漢字漢字漢字漢字漢字.txt")
    t.file("new\nline")
    t.start()
    t.see("bad\ufffd·[31mname")
    t.see("new·line")
    assert all(len(l) <= 120 for l in t.screen().split("\n"))


def test_narrow_and_small(t):
    t.file("data.json", "{}")
    t.start(w=60, h=20)
    t.keys("Enter")
    t.see("18 60")
    t.gone("Enter open")
    t.keys("C-Space", "Tab")
    t.see("Enter open")
    t.tmux("resize-window", "-t", "t", "-x", "30", "-y", "8")
    t.see("dcos needs 40 x 10")
    t.tmux("resize-window", "-t", "t", "-x", "100", "-y", "24")
    t.see("size 22 59")


def test_colors_of_a_program_in_the_theme_of_the_terminal(t):
    t.window("theme = terminal\n")
    for bits, kept in (("24bit", "38;2;12;200;99"), ("256", "38;5;41"), ("16", None)):
        t.start(f"--temp --colors {bits}", boot=bits == "24bit")   # only the first time
        t.see("$")
        t.type("printf '\\033[38;2;12;200;99mgre''en \\033[31mre''d\\033[0m\\n'\n")
        t.see("green red")
        row = next(l for l in t.screen("-e").split("\n") if "green" in l)
        assert (kept in row) if kept else ("8;2;" not in row and "8;5;" not in row), row
        assert re.search(r"\x1b\[(\d+;)*31(;\d+)*mred", row), row       # that of the terminal
        t.tmux("kill-server")


ASKS = r"""#!/usr/bin/python3
import os, select, sys, tty
tty.setraw(0)
os.write(1, b"\x1b[0;38;2;1;2;3;48;5;9m\x1bP$qm\x1b\\\x1b[0m\x1bPno question\x1b\\\x1b[c")
b = b""
while not b.endswith(b"c") and select.select([0], [], [], 3)[0]:
    b += os.read(0, 200)
with open(os.environ["HOME"] + "/" + sys.argv[1], "wb") as f:
    f.write(b)
"""


def test_all_colors_over_ssh(t):
    """Nothing in the environment tells of them, so the terminal is asked. A program in dcos can ask dcos."""
    t.program("asks", ASKS)
    t.window("theme = nord\n")
    last = b"\x1b[?62;22c"
    kinds = {"wt": (b"\x1bP1$r0;38;2;1;2;3m\x1b\\" + last, True), "xterm": (b"\x1bP1$r0;38:2::1:2:3m\x1b\\" + last, True),
             "few": (b"\x1bP1$r0;38;5;16m\x1b\\" + last, False), "old": (last, False), "told": (None, False)}

    def one(name):
        answer, full = kinds[name]
        pid, fd = pty.fork()
        if not pid:
            os.chdir(t.dir)
            os.execve(DCOS, [DCOS, "--temp", "--check"] + ([] if answer else ["--colors", "256"]), t.env)
        fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", 30, 100, 0, 0))
        out, asked, step, end = b"", False, 0, time.time() + 12
        try:
            while time.time() < end and not os.path.exists(f"{t.home}/{name}"):
                if select.select([fd], [], [], .05)[0]:
                    out += os.read(fd, 65536)
                if not asked and b"\x1bP$qm\x1b\\" in out:
                    asked = True
                    os.write(fd, answer or b"")
                if not step and b"any key" in out:
                    step, out = 1, b""
                    os.write(fd, b"\x1b")
                    time.sleep(.5)
                    os.write(fd, f"asks {name}\r".encode())
            time.sleep(.1)
        finally:
            os.kill(pid, signal.SIGKILL)
            os.waitpid(pid, 0)
            os.close(fd)
        assert os.path.exists(f"{t.home}/{name}"), (name, out[-900:])
        with open(f"{t.home}/{name}", "rb") as f:
            told = f.read()
        assert asked == (answer is not None), name
        assert (b"8;2;" in out) == full and (b"8;5;" in out) != full, (name, out[-900:])
        assert told == b"\x1bP1$r0;38;" + (b"2;1;2;3" if full else b"5;16") + b";48;5;9m\x1b\\\x1b[?62;22c", (name, told)

    for name in kinds:
        one(name)


def test_theme(t):
    t.file(".config/dc/config", "theme = nord\n", t.home)
    t.start("--colors 24bit")
    t.type("t")
    t.see("shared (nord)")
    t.keys("Down", "Down", "Down", "Down")
    t.see("all programs")
    t.type("s")
    t.see("Theme shared (gruvbox), saved for all dc programs")
    with open(t.home + "/.config/dc/config") as f:
        assert f.read() == "theme = gruvbox\n"
    assert "48;2;40;40;40" in t.screen("-e"), t.screen("-e")[:500]
    t.type("t")
    t.see("solarized")
    t.keys("Down", "Down", "Escape")
    t.gone("solarized")
    t.type("t")
    t.see("solarized")
    t.keys("Down", "Down", "Enter")
    t.see("Theme midnight, saved for this program")
    assert "\ntheme = midnight\n" in "\n" + t.config()
    t.type("t")
    t.keys("Home", "Enter")
    t.see("Theme shared (gruvbox), as in the other dc programs")
    assert "theme = midnight" not in t.config()
    with open(t.home + "/.config/dc/config") as f:
        assert f.read() == "theme = gruvbox\n"


def test_name_in_the_middle_of_the_last_line(t):
    t.patience = 10                 # the welcome is there for 5 seconds first
    version = subprocess.run([DCOS, "--version"], env=t.env, text=True, capture_output=True).stdout.strip()
    text = version
    assert re.fullmatch(r"dcos \d+\.\d+\.\d+", version), version
    t.window()
    t.start()
    last = lambda: t.screen().split("\n")[29]
    t.keys("C-Space", "a")
    t.see("/ search ")
    t.keys("Escape")
    t.wait(lambda: last().find(text) == (120 - len(text)) // 2, "not in the middle")
    assert last().startswith(" Ctrl+Space  ")
    t.tmux("resize-window", "-t", "t", "-x", "60", "-y", "30")
    t.wait(lambda: 0 < last().find(text) <= (60 - len(text)) // 2, "not in a narrow window")
    t.tmux("resize-window", "-t", "t", "-x", "40", "-y", "30")
    t.wait(lambda: 0 < last().find(text) <= (40 - len(text)) // 2, "not in the narrowest window")
    assert last().startswith(" Ctrl+Space ")


def test_right_click_lends_the_mouse(t):
    t.start()
    t.type("$")
    t.see("Ctrl+Space")
    ours = lambda: t.tmux("display-message", "-p", "-t", "t", "#{mouse_any_flag}").strip() == "1"
    t.wait(ours, "dcos has no mouse")
    click(t, 60, 10, 2)
    t.see("Click again to paste")
    t.wait(lambda: not ours(), "the terminal did not get the mouse")
    t.type("\x1b[200~echo $((40+2))x\x1b[201~")
    t.see("echo $((40+2))x")
    t.wait(ours, "the mouse is not back after a paste")
    assert "Click again" not in t.screen()
    t.type("\r")
    t.see("42x")
    click(t, 60, 10, 2)
    t.see("Click again to paste")
    t.wait(lambda: not ours(), "no second time")
    time.sleep(3)
    assert not ours()
    t.wait(lambda: ours() and "Click again" not in t.screen(), "the mouse is not back by itself")
    t.type("printf '\\033[?1000h\\033[?1006h'; cat -v\r")
    time.sleep(0.5)
    click(t, 60, 10, 2)
    t.see("^[[<2;")                     # a program that uses the mouse gets it
    assert "Click again" not in t.screen() and ours()


def test_ctrl_v_that_does_not_paste(t):
    t.start()
    t.type("$")
    t.see("Ctrl+Space")
    t.keys("C-v")
    t.see("Ctrl+V does not paste in this terminal. Try Shift+Insert")
    t.type("x")
    t.wait(lambda: "does not paste" not in t.screen(), "it stays")
    t.keys("C-c")
    t.type("printf '\\033[?1049h'; stty -echo; cat -v\r")
    time.sleep(0.5)
    t.keys("C-v", "C-v", "Enter")
    t.see("^V")                         # the whole window is an editor's: only the key
    assert "does not paste" not in t.screen()


def test_paste_on_the_files(t):
    t.file("a.txt", "a")
    t.start()
    t.type("\x1b[200~q\x1b[201~")
    t.see("Nothing here takes a paste")
    t.see("a.txt")


def test_paste_that_loses_its_end(t):
    t.env["SHELL"] = "/bin/bash"         # it waits for Enter after a paste
    t.start()
    t.type("$")
    t.see("Ctrl+Space")
    t.type("\x1b[200~echo one$((1+1))")
    t.see("echo one$((1+1))")
    t.type("3")                         # the keys work again
    t.type("\r")
    t.see("one23")
    # The rest comes late: it is still a paste, and does not run by itself.
    t.type("\x1b[200~echo four$((2+3))")
    t.see("echo four$((2+3))")
    t.type("six\recho seven$((3+5))\x1b[201~")
    t.see("echo seven$((3+5))")
    time.sleep(0.3)
    assert "four5six" not in t.screen() and "seven8" not in t.screen()
    t.type("\r")
    t.see("four5six")
    t.see("seven8")


def test_shared_theme_from_another_program(t):
    conf = lambda text: (t.file(".config/dc/new", text, t.home),
                         os.replace(t.home + "/.config/dc/new", t.home + "/.config/dc/config"))
    has = lambda color: t.wait(lambda: "48;2;" + color in t.screen("-e"), "not in the colors " + color)
    nord, gruvbox = "46;52;64", "40;40;40"
    t.start("--colors 24bit")
    t.see("work")
    conf("theme = nord\n")               # there was no file before
    has(nord)
    conf("theme = gruvbox\n")
    has(gruvbox)
    t.type("t")                          # not in the middle of a choice
    t.see("shared (gruvbox)")
    conf("theme = nord\n")
    time.sleep(1.2)
    assert "48;2;" + nord not in t.screen("-e")
    t.keys("Escape")
    has(nord)
    t.type("t")
    t.see("shared (nord)")
    t.keys("Down", "Down", "Down", "Down")
    t.keys("Enter")
    t.see("Theme gruvbox, saved for this program")
    conf("theme = midnight\n")           # it has its own now
    time.sleep(1.2)
    assert "48;2;" + gruvbox in t.screen("-e")


def test_every_theme_and_depth(t):
    t.file("data.json", "{}")
    themes = subprocess.run([DCOS, "--theme", "list"], env=t.env, text=True, capture_output=True).stdout.split()
    assert len(themes) > 20
    subprocess.run([DCOS, "--list"], env=t.env, capture_output=True)
    for args in ["-t " + n for n in themes[::6]] + ["--colors 0", "--colors 16", "--colors 256", "--ascii"]:
        t.start(args, boot=False)
        t.see("data.json")
        s = t.screen("-e")
        if args == "--colors 0":
            assert not re.search(r"\x1b\[[0-9;]*[34][0-9][;m]", s), s
        if args == "--ascii":
            assert t.screen().isascii(), t.screen()
        t.type("q")
        t.see("code 0 done")
        t.tmux("kill-server")


def test_prefix_from_settings(t):
    t.file(".config/dcos/config", "prefix = ctrl-a\n", t.home)
    t.start()
    t.type("$")
    t.wait(lambda: re.search(r"^ Ctrl\+A +dcos ", t.screen(), re.M), "no last line")
    t.keys("C-a", "Tab")
    t.see("Enter open")


def test_signal_restores_the_terminal(t):
    t.start()
    t.type("$")
    t.see("1 shell")
    child, = t.sessions()
    inner = subprocess.run(["pgrep", "-P", str(child)], text=True, capture_output=True).stdout.split()
    assert inner
    os.kill(child, signal.SIGTERM)
    t.see("code 0 done")
    t.wait(lambda: not any(os.path.exists(f"/proc/{p}") for p in inner), "the shell was left behind")


def test_load(t):
    t.start()
    t.wait(lambda: re.search(r"CPU [\u2581-\u2588]{8} +\d+%  MEM [\u2581-\u2588]{8} +\d+% *$", t.screen().rstrip()), "no load")
    t.type("$")
    t.wait(lambda: re.search(r"^ Ctrl\+Space +dcos ", t.screen(), re.M), "no last line")
    assert "MEM" in t.screen()
    t.keys("C-Space")
    t.type(":")
    t.see(" Find ")
    t.type("load")
    t.see("Show or hide the load")
    t.keys("Enter")
    t.see("The load is hidden")
    assert "MEM" not in t.screen()
    assert t.config() == "load = no\n"
    t.keys("C-Space", "q")
    t.see("Quit, and close")
    t.type("y")
    t.see("code 0 done")
    t.tmux("kill-server")
    t.start(boot=False)
    t.see("programs ready")
    time.sleep(0.7)
    assert "MEM" not in t.screen()


def test_no_load_in_narrow_window(t):
    t.start(w=70)
    time.sleep(0.7)
    assert "MEM" not in t.screen()


def test_palette_files(t):
    t.file("one/two/three/station.json", "{}")
    t.file("one/other.txt")
    t.file(".git/station.old")
    os.symlink("..", t.dir + "/one/loop")
    t.start()
    t.type(":")
    t.see("6 files")             # not what is hidden, nor through the link
    t.type("station")
    t.see("one/two/three/station.json")
    assert "station.old" not in t.screen()
    t.keys("Tab")
    t.see("~/work/one/two/three")
    t.gone(" Find ")
    t.see("1 of 1")
    t.keys("BSpace", "BSpace", "BSpace")
    t.see("~/work ")
    t.keys("C-p")
    t.see(" Find ")
    t.type("sttnjsn")            # only some of the letters
    t.see("one/two/three/station.json")
    t.keys("Enter")
    t.see(f"dcjson <{t.dir}/one/two/three/station.json>")
    t.keys("C-Space", "Tab")
    t.type(":")
    t.type("two/ three")
    t.see("one/two/three/ ")
    t.type("zzz")
    t.see("Nothing matches")
    t.keys("Escape")
    t.gone(" Find ")
    t.see("~/work ")


def test_palette_actions_and_programs(t):
    t.file("a", "a")
    t.start()
    t.type(":")
    t.see("New folder")
    assert "Close the program" not in t.screen()
    t.type("dctop")
    t.see("Processes, with a memory")
    t.keys("Enter")
    t.see("dctop <>")
    t.keys("C-Space")
    t.type(":")
    t.see("tab 1")
    t.type("trash")
    t.see("Move to the trash")
    t.keys("Enter")
    t.see("Moved to the trash: 1 item")
    assert t.names() == []
    t.type(":")
    t.type("close the")
    t.see("Close the program")
    t.keys("Enter")
    t.see("Close dctop?")
    t.type("y")
    t.gone("1 dctop")
    t.type(":")
    t.type("new fold")
    t.see("New folder")
    t.keys("Enter")
    t.see("New folder:")
    t.type("ö")
    t.keys("Enter")
    t.wait(lambda: t.names() == ["ö"], "no folder")


def picks(t):
    """The names in the search, from the first one."""
    rows = t.screen().split("\n")
    top = next((i for i, r in enumerate(rows) if " Find " in r), None)
    if top is None:
        return [""]
    left = rows[top].index("Find") - 3
    return [re.split("  +", r[left + 1:].strip())[0] for r in rows[top + 3:]]


def test_palette_remembers(t):
    t.file("a", "a")
    t.window()
    t.start()
    t.see("1 shell")
    def choose(text, name):
        t.keys("C-Space")
        t.type(":")
        t.see(" Find ")
        t.type(text)
        t.wait(lambda: picks(t)[0].startswith(name), f"not {name}")
        t.keys("Enter")
        t.gone(" Find ")
    def first(*names):
        t.keys("C-Space")
        t.type(":")
        t.wait(lambda: len(picks(t)) > 3 and all(p.startswith(n) for p, n in zip(picks(t), names)), f"not {names}")
        t.keys("Escape")
        t.gone(" Find ")
    first("shell")
    t.keys("C-Space")
    t.type(":")
    t.see(" Find ")
    assert "New folder" not in t.screen() and "All programs at a glance" in t.screen()    # a program has the keys
    t.keys("Escape")
    t.gone(" Find ")
    choose("load show", "Show or hide the load")
    t.see("The load is hidden")
    first("Show or hide the load", "shell")
    choose("dctop", "dctop")
    t.see("dctop <>")
    first("Show or hide the load", "shell")                          # it runs, and is there as a tab
    choose("close the prog", "Close the program")
    t.see("Close dctop?")
    t.type("y")
    t.gone("2 dctop")
    first("dctop", "Show or hide the load", "shell")                 # closing is not remembered
    choose("", "dctop")
    t.see("dctop <>")
    file = t.home + "/.local/state/dcos/used"
    assert open(file).read() == "dctop\ndctop\nShow or hide the load\n", open(file).read()
    # What is used often is before others that match as well.
    t.keys("C-Space", "x")
    t.see("Close dctop?")
    t.type("y")
    t.gone("2 dctop")
    t.keys("C-Space")
    t.type(":")
    t.see(" Find ")
    t.type("song")
    t.wait(lambda: picks(t)[0].startswith("Song: play"), "not the usual one")
    t.keys("Escape")
    t.gone(" Find ")
    with open(file, "w") as f:
        f.write("no such thing\n" * 5 + "Song: the previous one\n" * 4)
    t.keys("C-Space")
    t.type(":")
    t.see(" Find ")
    assert picks(t)[0].startswith("Song: the previous"), picks(t)    # what is not there is passed by
    t.type("song")
    t.wait(lambda: picks(t)[0].startswith("Song: the previous"), "not the one used often")


def test_long_names_on_the_panel(t):
    os.mkdir(t.dir + "/a-long-name-of-a-folder")
    os.mkdir(t.dir + "/lantern")
    t.env["SHELL"] = "/bin/bash"        # tells how a command ended
    t.window()
    t.start(w=130, h=40)
    t.see("$")
    line = lambda: next((r[104:].strip(" \u2502") for r in t.screen().split("\n")[1:] if re.match(r"1 shell", r[104:].strip(" \u2502"))), "")
    t.wait(lambda: re.fullmatch(r"1 shell work +[\d.]+%", line()), "no load")
    t.type("cd a-long-name-of-a-folder\n")
    t.wait(lambda: re.fullmatch("1 shell a-long-name-of\u2026", line()), "no sign of the rest")
    t.type("cd ../lantern; sleep 2\n")
    t.wait(lambda: re.fullmatch("1 shell lantern +\u2713 2 s", line()), "the load takes the room of the name")


def test_an_answer_is_drawn_at_once(t):
    """A key, and what the program writes for it, do not wait for each other."""
    pid, fd = pty.fork()
    if pid == 0:
        os.chdir(t.dir)
        os.execve(DCOS, [DCOS, "--temp"], {**t.env, "TERM": "xterm-256color"})
    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", 30, 100, 0, 0))
    def read(until, wait):
        got, end = b"", time.time() + wait
        while time.time() < end and not (until and until in got):
            if select.select([fd], [], [], 0.05)[0]:
                got += os.read(fd, 65536)
        return got
    read(None, 1.5)
    os.write(fd, b"q")                   # the check at the start
    read(None, 1)
    os.write(fd, b"$")
    read(None, 1)
    took = []
    for c in b"abcdefghijklmnopqrst":
        begin = time.time()
        os.write(fd, bytes([c]))
        assert bytes([c]) in read(bytes([c]), 2)
        took.append(time.time() - begin)
        time.sleep(0.05)
    os.kill(pid, signal.SIGTERM)
    while True:                          # it may have more to write
        try:
            if not os.read(fd, 65536):
                break
        except OSError:
            break
    os.waitpid(pid, 0)
    os.close(fd)
    assert sorted(took)[3] < 0.012, took  # the quickest ones: the machine may be busy with other tests


def test_palette_when_a_program_ends(t):
    t.program("dcmon", "#!/bin/sh\n[ \"$1\" ] && exit\nprintf '\\033[?1049hshort'; sleep 1; printf '\\033[?1049l'\n")
    t.start()
    t.type(":")
    t.type("dcmon")
    t.keys("Enter")
    t.see("short")
    t.keys("C-Space")
    t.type(":")
    t.see("tab 1")
    t.gone("tab 1")
    t.see(" Find ")
    t.keys("Escape")
    t.see("Enter open")


def test_palette_in_a_big_tree(t):
    for i in range(300):
        os.makedirs(f"{t.dir}/d{i}")
        for k in range(200):
            open(f"{t.dir}/d{i}/file{k}", "w").close()
    t.start()
    t.type(":")
    t.type("d299/file199")
    t.see("50000 files, not all")
    t.keys("C-u")
    t.type("d99 file4")          # whole words go first
    t.wait(lambda: re.search(r"files, not all.*\n.*\n.*│ d99/file4 ", t.screen()), "not the first")
    t.keys("Escape")
    t.gone(" Find ")


def test_palette_mouse(t):
    t.start()
    t.type(":")
    t.type("help")
    t.see("Help  ")
    rows = t.screen().split("\n")
    y = next(i for i, l in enumerate(rows) if "Help  " in l)
    x = rows[y].index("Help")
    t.type(f"\x1b[<0;{x + 1};{y + 1}M\x1b[<0;{x + 1};{y + 1}m")
    t.see("the folder above; ~ goes home")


def test_preview_colors(t):
    t.file("a.c", "/* one\n two */ int x = 42; // end\nchar *s = \"text\";\n\treturn;\n")
    t.file("b/c.txt")
    os.mkdir(t.dir + "/b/deep")
    t.file("plain.txt", "int 42 \"text\"\n")
    t.file("script", "#!/usr/bin/env python3\nimport os\n")
    t.file("z.bin", "\0\1")
    t.start("--colors 24bit --theme midnight")
    def color(text):
        """The color of a text in the right half."""
        now = ""
        for line in t.screen("-e").split("\n"):
            right = line.split("\u2502", 1)
            for m in re.finditer(r"\x1b\[([\d;]*)m|([^\x1b]+)", line):
                if m[1] is not None:
                    c = re.search(r"38;2;(\d+;\d+;\d+)", m[1])
                    now = c[1] if c else now
                elif text in m[2] and len(right) > 1 and text in right[1]:
                    return now
    def show(name, text):
        filtered = lambda: " /" in t.screen().split("\n")[0]
        if filtered():
            t.keys("Escape")
            t.wait(lambda: not filtered(), "still filtered")
        t.pick(name)
        t.see(text)
        t.wait(lambda: color(text), f"{text}: no color")
    show("a.c", "two */")
    seen = {w: color(w) for w in ("one", "two */", "int", "42", '"text"', "return", "// end")}
    assert None not in seen.values(), seen
    assert seen["one"] == seen["two */"] == seen["// end"] and seen["int"] == seen["return"], seen
    assert len(set(seen.values())) == 4, seen
    show("plain.txt", 'int 42 "text"')  # one color
    show("script", "import")
    assert color("import") == seen["int"]
    show("z.bin", "Size")
    assert color("Size") != color("2 B")
    t.keys("Escape")
    t.see("5 of 5")
    t.keys("Home")
    t.see("deep/")
    assert color("deep/") != color("c.txt")


def test_width_is_kept(t):
    settings(t, "# mine\nhidden = yes\nsplit = 30\n")
    border = lambda: t.screen().split("\n")[2].index("\u2502")
    def saved(n):
        return t.config() == f"# mine\nhidden = yes\nsplit = {n}\n"
    t.start()
    assert border() == 36 and saved(30)
    t.type("\x1b[<0;37;9M\x1b[<32;50;9M\x1b[<32;61;9M\x1b[<0;61;9m")
    t.wait(lambda: border() == 60, "not moved")
    t.wait(lambda: saved(50), "the mouse: not saved")
    t.keys("C-Space", "<")
    t.keys("Escape")
    t.wait(lambda: saved(47), "the keys: not saved")
    t.keys("C-Space", ">")              # at once before the end
    time.sleep(0.1)
    t.keys("Escape")
    time.sleep(0.1)
    t.keys("q")
    t.see("code 0 done")
    assert saved(50)
    t.tmux("kill-server")
    t.file(".config/dcos/layouts/x", f"folder = {t.dir}\nsplit = 20\n", t.home)
    t.start(boot=False)
    t.see("programs ready")
    assert border() == 60
    t.type(":")
    t.wait(lambda: re.search(r"x +layout", t.screen()), "no layout")
    t.keys("Enter")
    t.wait(lambda: border() == 24, "not the width of the layout")
    time.sleep(0.8)
    assert saved(50)                    # a layout does not change it


def test_close_with_the_mouse(t):
    with_top(t)
    x, y = at(t, "\u00d7")
    click(t, x, y)
    t.see("Close dctop?")
    x, y = at(t, "n no")
    click(t, x + 2, y)
    t.gone("Close dctop?")
    t.see("1 dctop")
    t.keys("C-Space", "s")
    t.see("1 dctop\u00b7shell")
    t.see("\u2502$")
    crossed = lambda name: [(l.index("\u00d7"), i) for i, l in enumerate(t.screen().split("\n")) if i and re.search(f" {name} .*\u00d7", l)]
    x, line = crossed("shell")[0]
    click(t, 60, 4)                     # the upper one has the keys, and the cross
    t.wait(lambda: crossed("dctop") and not crossed("shell"), "the cross did not move")
    click(t, x, line)                   # its name gives them back
    t.wait(lambda: crossed("shell"), "no cross")
    click(t, x, line)
    t.see("Close shell?")
    x, y = at(t, "y yes")
    click(t, x, y)
    t.gone("dctop\u00b7shell")
    t.see("1 dctop \u00d7")


def test_click_ends_dcsaver(t):
    t.program("dcsaver", SAVER)
    t.start()
    t.type(":")
    t.type("screensaver now")
    t.keys("Enter")
    t.see("stars")
    t.type("\x1b[<35;30;9M")            # a movement does not
    time.sleep(0.4)
    assert "stars" in t.screen()
    click(t, 30, 8)
    t.gone("stars")
    t.see("Enter open")
    for closing in ("click", "cross"):  # and in a tab
        t.type("a")
        t.see("/ search ")
        t.type("/dcsaver")
        t.keys("Enter")
        t.see("1 dcsaver \u00d7")
        t.see("stars")
        click(t, *((70, 10) if closing == "click" else at(t, "\u00d7")))
        t.gone("1 dcsaver")
        t.see("Enter open")


def test_mouse(t):
    t.file("a.json", "{}")
    t.file("b.json", "{}")
    t.start()
    click = lambda x, y: t.type(f"\x1b[<0;{x};{y}M\x1b[<0;{x};{y}m")
    click(5, 3)
    t.see("2 of 2")
    click(5, 3)
    t.see("b.json> 28 71")
    t.type("\x1b[<0;49;9M\x1b[<32;61;9M\x1b[<0;61;9m")
    t.see("size 28 59")
    click(5, 2)
    t.see("1 of 2")


class Kitty:
    """A terminal that shows pictures as kitty does, for what tmux cannot: it has the letters,
    the pictures it was given and where they are."""
    CW, CH = 10, 20

    def __init__(self, t, args="", w=120, h=30, can=True, program=DCOS):
        self.t, self.w, self.h, self.can = t, w, h, can
        self.cells = [[" "] * w for _ in range(h)]
        self.x = self.y = 0
        self.images, self.places, self.raw, self.rest, self.gave = {}, {}, b"", b"", 0
        self.reads = True       # takes the files of the pictures
        if t.side and not os.path.exists(t.home + "/.config/dcos/config"):
            t.file(".config/dcos/config", "", t.home)
        self.pid, self.fd = pty.fork()
        if not self.pid:
            os.closerange(3, 1000)  # a program that another test writes now could not be started
            time.sleep(0.1)     # the size
            os.chdir(t.dir)
            os.execvpe("/bin/sh", ["sh", "-c", f"{program} {args} 2>>{t.home}/err"], {**t.env, "COLORTERM": "truecolor"})
        self.resize(w, h)

    def resize(self, w, h):
        self.w, self.h = w, h
        self.cells = [[" "] * w for _ in range(h)]
        fcntl.ioctl(self.fd, termios.TIOCSWINSZ, struct.pack("HHHH", h, w, w * self.CW, h * self.CH))

    def order(self, text):
        keys, _, data = text.partition(";")
        k = dict(p.split("=") for p in keys.split(",") if p)
        i, a = int(k.get("i", 0)), k["a"]
        if a in "qt":
            assert k["t"] == "s" and "/" not in (name := base64.b64decode(data).decode())
            if not self.reads:
                return
            try:
                with open("/dev/shm/" + name, "rb") as f:
                    pixels = f.read()
                os.unlink("/dev/shm/" + name)
            except OSError:
                return
            if a == "q":
                self.send(f"\x1b_Gi={i};OK\x1b\\")
            else:
                self.images[i] = (int(k["s"]), int(k["v"]), int(k["f"]) // 8, pixels)
                self.gave += 1
        elif a == "p" and i in self.images:
            x, y, w, h = (int(k[n]) for n in "xywh")
            self.places[i, int(k["p"])] = (self.x, self.y, int(k.get("c", -(-w // self.CW))), int(k.get("r", -(-h // self.CH))), x, y, w, h)
        elif a == "d":
            for key in [q for q in self.places if q[0] == i and k.get("p") in (None, str(q[1]))]:
                del self.places[key]
            if k["d"] == "I":
                self.images.pop(i, None)

    def read(self, wait=0.03):
        alive = True
        while alive and select.select([self.fd], [], [], wait)[0]:
            try:
                b = os.read(self.fd, 1 << 16)
            except OSError:
                b = b""
            alive = bool(b)
            self.raw += b
            self.rest += b
            wait = 0
        s = self.rest
        for m in re.finditer(rb"\x1b_G([^\x1b]*)\x1b\\|\x1b\[([<-?]?)([0-9;]*)([@-~])|\x1b\][^\x07\x1b]*(?:\x07|\x1b\\)|\x1bP[^\x1b]*\x1b\\"
                             rb"|([\x20-\x7e]|[\xc2-\xdf].|[\xe0-\xef]..|[\xf0-\xf4]...)|[\r\n\x08]", s, re.S):
            self.rest = s[m.end():]
            if m[1] is not None:
                if self.can:
                    self.order(m[1].decode())
            elif m[4]:
                p = [int(n or 0) for n in m[3].split(b";")]
                if m[4] == b"H":
                    self.y, self.x = max(p[0], 1) - 1, max((p + [1])[1], 1) - 1
                elif m[4] == b"J" and p[0] == 2:
                    self.cells = [[" "] * self.w for _ in range(self.h)]
                    self.places.clear()
                elif m[4] == b"c":
                    self.send("\x1b[?62c")
                elif m[4] == b"t" and p[0] == 16 and self.can:
                    self.send(f"\x1b[6;{self.CH};{self.CW}t")
            elif m[5] and self.y < self.h and self.x < self.w:
                self.cells[self.y][self.x] = m[5].decode()
                self.x += 1
        return alive

    def send(self, text):
        os.write(self.fd, text.encode())

    def screen(self):
        """The letters that are seen: a picture is over those below it, and shows as #."""
        rows = [list(r) for r in self.cells]
        for x, y, w, h, *_ in self.places.values():
            for j in range(y, y + h):
                for i in range(x, x + w):
                    if j < self.h and i < self.w:
                        rows[j][i] = "#"
        return "\n".join("".join(r) for r in rows)

    def wait(self, ok, what):
        end = time.time() + 2 * self.t.patience
        while time.time() < end:
            alive = self.read()
            if ok():
                return
            if not alive:
                break
        raise AssertionError(f"{what}\n{self.places}\n{self.screen()}")

    def see(self, text):
        self.wait(lambda: text in self.screen(), f"not seen: {text!r}")

    def gone(self, text):
        self.wait(lambda: text not in self.screen(), f"still there: {text!r}")

    def box(self):
        """Where the picture is: x, y, w, h of the cells."""
        at = [(x, y) for y, r in enumerate(self.screen().split("\n")) for x, c in enumerate(r) if c == "#"]
        if not at:
            return None
        xs, ys = [x for x, _ in at], [y for _, y in at]
        return min(xs), min(ys), max(xs) - min(xs) + 1, max(ys) - min(ys) + 1

    def right_pixels(self):
        """Each part shows the pixels that belong there: FILM has the place in the color."""
        if not self.places:
            return False
        bx, by, *_ = self.box()
        for (i, _), (cx, cy, cw, ch, x, y, w, h) in self.places.items():
            iw, ih, n, data = self.images[i]
            if cx + cw > self.w or cy + ch > self.h:
                return False        # outside the window
            if x != (cx - bx) * self.CW or y != (cy - by) * self.CH or x + w > iw or y + h > ih:
                return False
            at = (y * iw + x) * n
            if data[at:at + 2] != bytes((x % 251, y % 251)):
                return False
        return True

    def end(self):
        while self.read():
            pass
        os.waitpid(self.pid, 0)
        os.close(self.fd)


# Sends pictures as mpv --vo=kitty does, each the size of its window, all but the last two lines.
FILM = r"""#!/usr/bin/python3
import base64, fcntl, os, select, signal, struct, sys, termios, tty
how = sys.argv[1] if sys.argv[1:] else "s"
def put(text):
    os.write(1, text.encode())
n = 0
def picture():
    global n
    rows, cols, w, h = struct.unpack("HHHH", fcntl.ioctl(0, termios.TIOCGWINSZ, b"\0" * 8))
    if not w:
        put("\033[H\033[Kno pixels ")
        return
    h = h // rows * (rows - 2)
    n += 1
    data = b"".join(row(w, y) for y in range(h))
    put("\033[3;1H")
    if how != "d":
        with open(f"/dev/shm/film-{os.getpid()}", "wb") as f:
            f.write(data)
        put(f"\033_Ga=T,t=s,f=24,s={w},v={h},C=1,q=2,m=1;" + base64.b64encode(f"film-{os.getpid()}".encode()).decode() + "\033\\")
    else:
        text = base64.b64encode(data).decode()
        parts = [text[i:i + 4096] for i in range(0, len(text), 4096)]
        put(f"\033_Ga=T,f=24,s={w},v={h},C=1,q=2,m=1;" + parts[0] + "\033\\")
        for p in parts[1:]:
            put(f"\033_Gm={int(p is not parts[-1])};{p}\033\\")
    put(f"\033[1;1H\033[Kpicture {n} {w}x{h} ")
def row(w, y):
    b = bytearray(bytes((0, y % 251, n % 251)) * w)
    b[::3] = (bytes(range(251)) * (w // 251 + 1))[:w]
    return b
tty.setcbreak(0)
changed, told = os.pipe()
if how != "still":
    signal.signal(signal.SIGWINCH, lambda *a: os.write(told, b"w"))
put("\033[?1049h\033[?25l\033[2J")
picture()
while True:
    if changed in select.select([0, changed], [], [])[0]:
        os.read(changed, 100)
        picture()
        continue
    k = os.read(0, 1).decode()
    if k == "q":
        break
    if k == "n":
        picture()
put("\033_Ga=d;\033[?25h\033[?1049l")
"""


def pictures_left():
    return [n for n in os.listdir("/dev/shm") if n.startswith(("dcos-picture-", "film-"))]


def film(t, how="s", args="", config="", **more):
    t.window(config)
    t.program("film", FILM)
    k = Kitty(t, args, **more)
    k.see("Press any key")
    k.send("\x1b")
    k.gone("Press any key")
    k.see("$ ")
    k.send(f"film {how}\r")
    return k


def test_graphics_in_its_place(t):
    k = film(t)
    k.see("picture 1 ")
    k.wait(k.right_pixels, "the picture")
    x, y, w, h = k.box()
    size = re.search(r"picture 1 (\d+)x(\d+)", k.screen())
    assert (w * 10, h * 20) == (int(size[1]), int(size[2])) and len(k.places) == 1, (k.box(), size)
    k.see("PROGRAMS")               # the panel beside it
    k.send("n")
    k.see("picture 2 ")
    k.wait(lambda: k.gave >= 2 and k.right_pixels() and len(k.images) == 1, "the next one in place of the first")
    k.send("\x00a")                 # a window over it
    k.see("/ search ")
    k.wait(lambda: len(k.places) > 1 and k.right_pixels(), "a hole for the window")
    lines = [l for l in k.screen().split("\n") if "dcedit" in l or "dctop" in l]
    assert lines and all("#" in l for l in lines), lines
    k.send("\x1b")
    k.gone("/ search ")
    k.wait(lambda: len(k.places) == 1 and k.right_pixels(), "whole again")
    k.send("\x00v")                 # another shell beside it
    k.wait(lambda: k.box() and k.box()[2] < w * 2 // 3 and k.right_pixels(), "a smaller one")
    k.send("\x00\x1b[D")
    k.send("\x00z")                 # and as large as the window
    k.wait(lambda: k.box() and k.box()[2] == w and k.right_pixels(), "the whole window beside the panel")
    k.send("\x00i\x1b[C\r")        # and without the panel
    k.wait(lambda: k.box() and k.box()[2] == 120 and k.right_pixels(), "the whole window")
    k.send("\x00z")
    k.wait(lambda: k.box() and k.box()[2] < w and k.right_pixels(), "small again")
    k.send("q")
    k.wait(lambda: not k.places and not k.images, "gone with the program")
    k.send("\x00q")
    k.see("yes")
    k.send("y")
    k.end()
    assert not [n for n in pictures_left() if str(k.pid) in n]


def test_graphics_come_back(t):
    k = film(t)
    k.wait(k.right_pixels, "the picture")
    k.send("\x00$")                 # another tab: nothing of it there
    k.wait(lambda: not k.places and not k.images, "hidden with its tab")
    k.send("\x001")
    k.wait(k.right_pixels, "back without a new one from the program")
    k.send("\x00w")
    k.wait(lambda: not k.places, "not at a glance")
    k.send("\x1b")
    k.wait(k.right_pixels, "back again")
    k.send("\x00d")
    k.end()
    assert not k.places and not k.images and b"detached" in k.raw
    k = Kitty(t, "--experimental-graphics")
    k.wait(k.right_pixels, "in the next terminal")
    k.resize(90, 24)
    k.wait(lambda: k.right_pixels() and k.box()[0] + k.box()[2] <= 90, "in a smaller window")
    k.CW, k.CH = 8, 16              # smaller letters
    k.resize(110, 34)
    k.wait(lambda: k.right_pixels() and k.box()[2] * 8 == k.images[next(iter(k.images))][0], "with other letters")
    k.send("\x00d")
    k.end()
    k = Kitty(t, can=False)         # and in one that cannot there are none
    k.see("no pixels")
    assert b"a=T" not in k.raw and not k.places
    k.send("\x00d")
    k.end()


def test_graphics_of_a_paused_video(t):
    k = film(t, "still")            # it makes no new one when the window changes
    k.wait(k.right_pixels, "the picture")
    x, y, w, h = k.box()
    k.send("\x00v")
    k.wait(lambda: k.box() and k.box()[2] < w * 2 // 3, "smaller")
    (_, _, c, r, *part), = k.places.values()
    iw, ih, *_ = next(iter(k.images.values()))
    assert part == [0, 0, iw, ih] and abs(c * 10 / (r * 20) - iw / ih) < 0.15, (c, r, part)
    k.send("\x00\x1b[D")
    k.send("\x00z")
    k.wait(lambda: k.box() == (x, y, w, h) and k.right_pixels(), "as it was")
    k.resize(150, 45)
    k.wait(lambda: k.box() and k.box()[2] > w and k.box()[3] > h, "larger")


def test_order_without_its_end(t):
    """The Esc that ends it begins the next one. mpv leaves the end out when it closes."""
    t.program("rude", r'''#!/usr/bin/python3
import os
os.write(1, b"\033[2J\033[H")
for n, begin in enumerate((b"_Ga=d;", b"]0;a name", b"Pa question", b"^a secret", b"_Ga=d;\033"), 1):
    os.write(1, b"\033" + begin + b"\033[%d;3Hline %d." % (2 * n, n) + b"\033" + begin + b"\033[?25h")
os.write(1, b"\033[12;1H\033_Ga=d;\033\\the end")
''')
    t.start()
    t.type("$")
    t.see("1 shell")
    t.type("rude")
    t.keys("Enter")
    t.see("the end")
    s = t.screen()
    assert "[" not in s.split("line 1.")[1].split("the end")[0] and "?25h" not in s and ";3H" not in s, s
    at = [next((i, l.index(f"line {n}.")) for i, l in enumerate(s.split("\n")) if f"line {n}." in l) for n in range(1, 6)]
    assert all(b == (a[0] + 2, a[1]) for a, b in zip(at, at[1:])), s


def test_esc_while_a_program_writes(t):
    t.program("busy", "#!/usr/bin/python3\nimport time\nwhile True:\n    print(time.time(), flush=True)\n    time.sleep(0.004)\n")
    t.start()
    t.type("$")
    t.see("1 shell")
    t.type("busy")
    t.keys("Enter")
    t.keys("C-Space", "a")
    t.see("/ search ")
    t.keys("Escape")
    t.gone("/ search ")


def test_graphics_after_an_update(t):
    k = film(t, program=own_dcos(t))
    k.wait(k.right_pixels, "the picture")
    another(t)
    k.send("\x00U")
    k.see("Updated")
    k.send("n")
    k.wait(lambda: k.right_pixels() and len(k.images) == 1, "the next picture")
    k.send("q")
    k.wait(lambda: not k.places, "gone with the program")


def test_graphics_of_two_sizes_with_one_name(t):
    t.program("two", r'''#!/usr/bin/python3
import base64, os, sys, time
def order(w, h):
    return f"\033_Ga=T,t=s,f=24,s={w},v={h},C=1,q=2;".encode() + base64.b64encode(name) + b"\033\\"
name = b"film-two-%d" % os.getpid()
for w, h in ((100, 60), (200, 120), (100, 60)):     # the next one is there when the first is told of
    with open(b"/dev/shm/" + name, "wb") as f:
        f.write(b"".join(bytes((x % 251, y % 251, 7)) for y in range(h) for x in range(w)))
    os.write(1, b"\033[2J\033[5;1H" + order(300 - w, 180 - h) + order(w, h))
    print("\033[1;1Hsize", w)
    sys.stdin.readline()
''')
    k = film(t)
    k.wait(k.right_pixels, "the picture")
    k.send("q")
    k.wait(lambda: not k.places, "gone")
    k.send("two\r")
    for w in 100, 200, 100:
        k.see(f"size {w}")
        k.wait(lambda: k.right_pixels() and next(iter(k.images.values()))[0] == w, f"the one of {w}")
        k.send("\r")


def test_graphics_when_the_letters_change(t):
    k = film(t)
    k.wait(k.right_pixels, "the picture")
    for i in range(6):              # two changes at once: the answer to the first one is old
        k.resize(100 + i, 30)
        k.read(0)
        k.CW, k.CH = (8, 16) if i % 2 else (12, 24)
        k.resize(110 + i, 32)
        k.wait(lambda: k.right_pixels() and k.box()[2] * k.CW == next(iter(k.images.values()))[0], "the new size")


def test_graphics_direct(t):
    k = film(t, "d", w=80, h=24)
    k.wait(k.right_pixels, "a picture in parts")
    k.send("n")
    k.wait(lambda: k.gave >= 2 and k.right_pixels(), "and the next one")


def test_graphics_slow_terminal(t):
    k = film(t)
    k.wait(k.right_pixels, "the picture")
    k.reads = False
    for i in range(2, 12):
        k.send("n")
        k.see(f"picture {i} ")
    assert len([n for n in pictures_left() if n.startswith("dcos-picture-")]) < 40
    k.reads = True
    k.send("n")
    k.wait(lambda: k.images and next(iter(k.images.values()))[3][2] == 12, "the last one in the end")


ASKS_PICTURES = ("#!/bin/sh\nstty -icanon -echo min 0 time 5\n"
        "printf '\\033_Gi=7,s=1,v=1,a=q,t=d,f=24;AAAA\\033\\\\'\n"
        "a=$(dd bs=100 count=1 2>/dev/null | tr -cd 'A-Za-z0-9;=')\nstty sane\necho \"answer<$a>\"\n")


def test_graphics_no(t):
    t.program("asks", ASKS_PICTURES)
    k = film(t, config="graphics = no\n")
    k.see("no pixels")
    k.send("q")
    k.gone("no pixels")
    k.send("asks\r")
    k.see("answer<>")
    assert b"\x1b_G" not in k.raw and b"\x1b[16t" not in k.raw
    k.send("\x00d")
    k.end()
    k = Kitty(t, "--experimental-graphics")     # the option is stronger
    k.see("$ ")
    k.send("clear; asks\r")
    k.see("answer<Gi=7;OK>")
    k.send("\x00d")
    k.end()


def test_graphics_setting_at_once(t):
    def put(value):
        t.file(".config/dcos/config", f"graphics = {value}\n", t.home)
        k.send("\x00,")             # the list of the settings reads the file
        k.see("Between programs")
        k.send("\x1b")
        k.gone("Between programs")
    k = film(t)
    k.wait(k.right_pixels, "the picture")
    put("no")
    k.see("no pixels")
    k.wait(lambda: not k.places and not k.images, "the picture did not go")
    put("auto")
    k.wait(k.right_pixels, "the picture did not come back")
    k.send("\x00z")                 # the same when it has the whole window
    k.wait(k.right_pixels, "the whole window")
    put("no")
    k.see("no pixels")
    k.send("\x00d")
    k.end()
    t.file(".config/dcos/config", "graphics = auto\n", t.home)
    k = Kitty(t)                    # asked again when it comes back
    k.wait(k.right_pixels, "the picture is not in the new terminal")
    k.send("\x00d")
    k.end()
    k = Kitty(t, can=False)         # and this one cannot
    k.see("no pixels")
    k.send("\x00d")
    k.end()


def test_graphics_not_asked_in_vain(t):
    """Over ssh there is no shared memory, and tmux takes the question for a title."""
    for more in {"SSH_CONNECTION": "1 2 3 4"}, {"TMUX": "/tmp/x,1,0"}, {"TERM": "linux"}, {"TERM": "screen-256color"}:
        was = dict(t.env)
        t.env.update(more)
        k = Kitty(t, "--temp")
        k.see("~/work")
        assert b"\x1b_G" not in k.raw, more
        k = Kitty(t, "--temp --experimental-graphics")      # but when told to
        k.see("~/work")
        assert b"\x1b_G" in k.raw, more
        t.env.clear()
        t.env.update(was)


def test_graphics_need_a_terminal_that_can(t):
    k = Kitty(t, f"--experimental-graphics 2>{t.home}/why; echo code $?", can=False)
    k.see("code 1")                 # it does not start, and leaves nothing behind
    with open(t.home + "/why") as f:
        assert "this terminal cannot show pictures" in f.read()
    k.end()
    assert b"\x1b[?1049h" not in k.raw and not [n for n in os.listdir(t.home) if n.startswith("dcos-")]
    k = Kitty(t, "", can=False)     # without the option it does, and says nothing of it
    k.see("Press any key")
    assert b"\x1b_G" in k.raw and "pictures" not in k.screen()
    with open(t.home + "/err") as f:
        assert "pictures" not in f.read()
    assert not [n for n in pictures_left() if str(k.pid) in n]


def test_graphics_warn_of_a_bad_mpv(t):
    warning = "mpv 0.40 crashes when"
    def mpv(version):
        t.program("mpv", FILM.replace("how = ", f"""if "--version" in sys.argv:
    open("{t.home}/asked", "a").write("asked\\\\n")
    print("mpv {version} Copyright (c) 2000-2025")
    print("x\\\\n" * 2000)
    sys.exit()
how = """.replace("\\\\", "\\"), 1))
    film(t, args="--temp")          # past the start-up check
    for version, bad in ("v0.40.0", True), ("0.40.0", True), ("v0.41.0", False), ("v0.40.0-123-gabc", False), ("v0.39.0", False):
        mpv(version)
        k = Kitty(t, "--temp")
        k.see("$ ")
        assert not os.path.exists(t.home + "/asked")        # not before there is a video
        k.send("mpv\r")
        if bad:
            k.see(warning)
        else:
            k.wait(lambda: os.path.exists(t.home + "/asked"), "mpv was not asked")
            end = time.time() + 0.5
            while time.time() < end:
                k.read()
            assert warning not in k.screen(), version
        os.unlink(t.home + "/asked")
    mpv("v0.40.0")
    t.window("graphics = no\n")     # without pictures it is not asked
    k = Kitty(t, "--temp")
    k.see("$ ")
    k.send("mpv\r")
    k.see("no pixels")
    time.sleep(0.3)
    assert not os.path.exists(t.home + "/asked")


def test_graphics_over_everything(t):
    k = film(t)
    k.wait(k.right_pixels, "the picture")
    k.send("f")                     # it is only for mpv
    k.see("key f") if "key f" in FILM else time.sleep(0.2)
    k.read()
    assert "1 shell" in k.screen()
    k.send("q")
    k.wait(lambda: not k.places, "gone")
    t.program("film.py", FILM)
    with open(t.bin + "/mpv", "w") as f:
        f.write(f"#!/bin/sh\nexec /usr/bin/python3 -c 'import sys; open(\"/proc/self/comm\", \"w\").write(\"mpv\"); sys.argv[0:1] = []; exec(open(\"{t.bin}/film.py\").read())' x s\n")
    os.chmod(t.bin + "/mpv", 0o755)
    k.send("mpv\r")
    k.wait(k.right_pixels, "the video")
    small = k.box()
    whole = lambda: k.right_pixels() and k.box()[2] * k.CW == next(iter(k.images.values()))[0]
    for back in "f", "\x1b", "\x00":
        k.send("f")
        k.wait(lambda: whole() and k.box()[3] > small[3] and k.box()[2] > small[2], "over everything")
        for text in "1 shell", "PROGRAMS", "Ctrl+Space":
            assert text not in k.screen(), text
        k.resize(100 if back == "f" else 120, 30)
        k.wait(lambda: whole() and k.box()[2] > (70 if back == "f" else small[2]), "in another size")
        k.send(back)
        k.see("1 shell")
        k.see("PROGRAMS") if back != "f" else None
        k.resize(120, 30)
        k.wait(lambda: k.right_pixels() and k.box() == small, "as it was")
        if back == "\x00":
            k.send("\x1b")
    time.sleep(0.1)
    k.send("f")
    k.gone("1 shell")
    k.send("q")                     # the video ends
    k.see("1 shell")
    k.wait(lambda: not k.places, "gone with the video")
    k.send("echo a''live\r")
    k.see("alive")


def test_graphics_program_asks_for_everything(t):
    k = film(t)
    k.wait(k.right_pixels, "the picture")
    k.send("q")
    k.wait(lambda: not k.places, "gone")
    k.send("printf '\\033[10;1t'; echo nor''mal\r")     # not on the usual screen
    k.see("normal")
    time.sleep(0.1)
    k.see("1 shell")
    ask = "printf '\\033[?1049h\\033[10;1t'; echo fi''rst; read x; printf '\\033[10;0t'; echo sec''ond; read x; printf '\\033[10;1t'; read x; printf '\\033[?1049l'\r"
    k.send(ask)
    k.see("first")
    k.gone("1 shell")
    k.gone("PROGRAMS")
    k.send("\r")
    k.see("second")
    k.see("1 shell")
    k.send("\r")
    k.gone("1 shell")
    k.send("\x00")                   # the user has the last word
    k.see("1 shell")
    k.send("\x1b")
    time.sleep(0.3)                  # or it would be Alt+Enter
    k.send("\r")
    k.see("normal")                  # the usual screen is back


def test_graphics_bad_orders(t):
    t.program("bad", r'''#!/usr/bin/python3
import base64, os, sys
def put(s):
    os.write(1, s)
def g(keys, data=b""):
    put(b"\033_G" + keys + b";" + base64.b64encode(data) + b"\033\\")
name = b"bad-%d" % os.getpid()
def shared(n, size):
    with open(b"/dev/shm/" + name, "wb") as f:
        f.write(bytes(n))
    g(b"a=T,t=s,f=24," + size, name)
shared(5, b"s=100,v=100")
shared(30, b"s=99999999,v=99999999")
shared(30, b"s=-4,v=10")
g(b"a=T,t=s,f=24,s=1,v=1", b"../../etc/passwd")
g(b"a=T,t=f,f=24,s=1,v=1", b"/etc/passwd")
g(b"a=T,f=100", b"\x89PNG\r\n\x1a\n")
g(b"a=T,f=24,s=10,v=10,m=1", b"abc")
g(b"m=1", b"x" * 100)
g(b"a=p,i=9")
g(b"a=d,d=i,i=9")
g(b"")
g(b"=,=,a", b"x")
put(b"\033_G\033\\\033_G;\033\\\033_Gm=0;!!!\033\\")
g(b"a=T,f=24,s=2,v=2,c=5,r=3,x=9,y=9,w=9,h=9", bytes(12))
put(b"\033_Ga=d\033\\")
print("still", "here")
''')
    k = film(t, "s")
    k.wait(k.right_pixels, "the picture")
    k.send("q")
    k.wait(lambda: not k.places, "gone")
    k.send("clear; bad\r")
    k.see("still here")
    assert not k.places


def test_graphics_scrolls_with_text(t):
    t.program("show", r'''#!/usr/bin/python3
import base64, os
d = bytes(v for y in range(60) for x in range(100) for v in (x, y, 1))
os.write(1, b"above\r\n\033_Ga=T,f=24,s=100,v=60,q=2,m=1;" + base64.b64encode(d)[:4096] + b"\033\\")
os.write(1, b"\033_Gm=0;" + base64.b64encode(d)[4096:] + b"\033\\\r\nbelow\r\n")
''')
    k = film(t, "s")
    k.wait(k.right_pixels, "the picture")
    k.send("q")
    k.wait(lambda: not k.places, "gone")
    k.send("clear; show\r")
    k.see("below")
    k.wait(k.right_pixels, "the picture of a command")
    x, y, w, h = k.box()
    lines = k.screen().split("\n")
    assert (w, h) == (10, 3) and "above" in lines[y - 1] and "below" in lines[y + 3], lines
    k.send("seq 100\r")
    k.see("100")
    k.wait(lambda: not k.places, "it went up with the text")
    k.send("\x00z")
    k.send("clear\r")
    k.wait(lambda: not k.places, "and it is not there after clear")


def test_module_rows_buttons_and_graph(t):
    t.window()
    with_programs(t, "kasetti", h=44)
    assert do(t, "show", "1")[0] == 0
    said = ["title=Tests", "row=Passed|142", "row=Failed|3 of them", "row=Alone", "button=Again:echo again >> pressed",
            "button=Log:echo log >> pressed", "button=Oh:echo no >&2; exit 2"]
    for v in ("1", "2", "8"):
        assert tell(t, "kasetti", *said, f"value={v} ms")[0] == 0
    t.see("8 ms")
    rows = side(t)
    k = next(i for i, r in enumerate(rows) if "Tests" in r)
    assert re.match(r" Passed +142$", rows[k + 1]) and re.match(r" Failed +3 of them$", rows[k + 2]) and rows[k + 3].strip() == "Alone", rows
    assert re.search("\u2581\u2581\u2582\u2588 8 ms$", rows[k + 4]), rows[k + 4]
    assert rows[k + 5].strip() == "[Again] [Log] [Oh]", rows
    assert tell(t, "kasetti", *said, "value=-8", "range=-10..10")[0] == 0
    t.wait(lambda: re.search("\u2585\u2585\u2587\u2581 -8$", "\n".join(side(t)), re.M) or re.search("[\u2584-\u2588]{3}\u2581 -8$", "\n".join(side(t)), re.M), "no range")
    click(t, *at(t, "Log]"))
    t.wait(lambda: os.path.exists(t.dir + "/pressed") and t.read("pressed") == "log\n", "not pressed")
    time.sleep(.2)
    click(t, *at(t, "Again]"))
    t.wait(lambda: t.read("pressed") == "log\nagain\n", "not pressed")
    time.sleep(.2)
    click(t, *at(t, "Oh]"))
    t.see("kasetti failed with code 2: no")
    for bad, why in (("row=x", "there can be 5 rows"), ("button=x:true", "there can be 3 buttons")):
        code, out, err = tell(t, "kasetti", "title=x", *[bad] * 9)
        assert code == 2 and why in err, err
    for bad, why in (("button=x", "button is NAME:COMMAND"), ("button=:true", "button is"), ("button=x: ", "button is"), ("value=x", "value is a number"),
                     ("value=", "value is"), ("value=1e99999999", "value is"), ("value=nan", "value is"), ("range=5..1", "range is"), ("range=1", "range is"), ("range=1..2x", "range is")):
        code, out, err = tell(t, "kasetti", "title=x", bad)
        assert code == 2 and why in err, (bad, err)
    for i in range(100):                              # more than it remembers
        tell(t, "kasetti", "title=Tests", f"value={i}")
    t.see("\u2588 99")
    assert tell(t, "kasetti", "title=Tests")[0] == 0
    t.gone("\u2588 99")
    t.tmux("resize-window", "-t", "t", "-x", "100", "-y", "14")
    time.sleep(.3)
    t.see("CPU")


def timed(t, text):
    t.file(".config/dcos/modules", text, t.home)


def test_modules_without_a_tab(t):
    timed(t, "# mine\n[Weather]\ncommand = echo run >> runs; echo title=Sunny; echo 'text=21 degrees'; echo 'button=More:echo more > more'\nevery = 1h\n"
             "[Empty]\ncommand = true\n[Broken]\ncommand = exit 3\n[Odd]\ncommand = echo hello\n")
    t.window()
    with_programs(t, "kasetti", h=48)
    named(t, "WEATHER")
    t.see("Sunny")
    t.see("21 degrees")
    head(t, "BROKEN", "failed")
    t.see("It failed with code 3")
    head(t, "ODD", "warning")
    t.see("KEY=VALUE is expected")
    assert "EMPTY" not in t.screen()
    runs = lambda: open(t.home + "/runs").read().count("run")
    assert runs() == 1
    assert tell(t, "kasetti", "title=Mine")[0] == 0
    t.see("Mine")
    assert at(t, "Mine")[1] < at(t, "Sunny")[1]       # what is used now comes first
    click(t, *at(t, "Sunny"))
    t.wait(lambda: runs() == 2, "a click does not run it")
    click(t, *at(t, "More]"))
    t.wait(lambda: os.path.exists(t.home + "/more") and runs() == 3, "the button does nothing, or it is not run after it")
    click(t, *at(t, "WEATHER"))
    t.gone("Sunny")
    timed(t, "[Clock]\ncommand = date +title=%s\nevery = 2s\n")   # in use at once
    t.see("1 module of yours is in use")
    t.gone("WEATHER")
    named(t, "CLOCK")
    first = re.search(r"\d{10}", t.screen())[0]
    t.wait(lambda: re.search(r"\d{10}", t.screen())[0] != first, "it is not run again", 6)
    timed(t, "[dcmon]\ncommand = true\n")
    t.see("line 1: that name is taken")
    t.gone("CLOCK")
    t.see("Mine")
    for bad, why in (("every = 1m\n", "line 1: a [name] has to come first"), ("[a]\nevery = 1s\n", "line 2: every is a time"), ("[a]\ncolour = x\n", "line 2: the keys are"),
                     ("[a]\n", "a has no command")):
        timed(t, bad)
        t.see(why)
    os.remove(t.home + "/.config/dcos/modules")
    time.sleep(1.2)
    t.keys("C-Space", ":")
    t.type("own modules")
    t.see("Your own modules on the panel")
    t.keys("Enter")
    t.wait(lambda: os.path.exists(t.home + "/.config/dcos/modules"), "no file")
    assert "#[Uptime]" in open(t.home + "/.config/dcos/modules").read()


def test_example_of_modules_without_a_tab(t):
    with open(os.path.dirname(os.path.dirname(os.path.abspath(__file__))) + "/MODULES.md") as f:
        text = f.read()
    timed(t, re.search(r"```ini\n(\[Backup\].*?)```", text, re.S)[1])
    os.makedirs(t.home + "/backup")
    os.makedirs(t.home + "/bin", exist_ok=True)
    t.file("bin/server-time", re.search(r"```sh\n(#!/bin/sh\nms=.*?)```", text, re.S)[1], t.home)
    os.chmod(t.home + "/bin/server-time", 0o755)
    t.program("curl", "#!/bin/sh\nprintf 0.037412\n")
    t.window()
    t.start(h=44)
    named(t, "BACKUP")
    t.see(time.strftime("%d.%m. "))
    head(t, "SERVER", "ok")
    t.see("37 ms")


def test_modules_without_a_tab_rest(t):
    """They are not run when nobody sees them."""
    timed(t, "[Clock]\ncommand = echo run >> runs; echo title=x\nevery = 2s\n")
    t.window("panel = none\n")
    t.start(h=40)
    t.see("1 shell")
    time.sleep(2.5)
    assert not os.path.exists(t.home + "/runs")
    put_panel(t, "Right")
    t.wait(lambda: os.path.exists(t.home + "/runs"), "not run")
    t.keys("C-Space", "d")
    t.see("code 0 done")
    time.sleep(.3)
    n = len(open(t.home + "/runs").read())
    time.sleep(2.5)
    assert len(open(t.home + "/runs").read()) == n


def later(t, *a, **env):
    """An order that is not answered at once."""
    return subprocess.Popen([DCOS, "--do", *a], env={**t.env, **env}, cwd=t.dir, text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)


def answer(p, most=6):
    out, err = p.communicate(timeout=most)
    return p.returncode, out, err


def test_ask(t):
    t.window()
    with_programs(t, "kasetti", w=110)
    p = later(t, "ask", "Deploy to production?")
    t.see("Deploy to production?  Ctrl+Space Space answers")
    t.see("Question")                                 # a card
    t.type("y")                                       # this is for the program
    t.see("key y")
    assert p.poll() is None
    t.keys("C-Space", "Space")
    t.see("Enter answer")
    t.keys("C-Space")                                 # later
    t.gone("Enter answer")
    assert p.poll() is None
    x, y = at(t, "answers")
    click(t, x, y)
    t.see("Enter answer")
    t.type("y")
    assert answer(p) == (0, "", "")
    t.gone("Deploy to production?  Ctrl")
    for key, code in (("n", 1), ("Escape", 1), ("Enter", 0), ("2", 1)):
        p = later(t, "ask", "Again?")
        t.see("Again?  Ctrl+Space")
        t.keys("C-Space", "Space")
        t.see("Enter answer")
        t.keys(key)
        assert answer(p) == (code, "", ""), key
        t.gone("Enter answer")
    p = later(t, "ask", "Where?", "staging", "production", "työ")
    t.see("Where?  Ctrl+Space")
    q = later(t, "ask", "And then?", "a", "b")        # they wait in a line
    time.sleep(.3)
    assert "And then?  Ctrl" not in t.screen()
    t.keys("C-Space", "Space")
    t.see("3  työ")
    t.keys("Down", "Down", "Enter")
    assert answer(p) == (0, "työ\n", "")
    t.see("And then?  Ctrl+Space")
    t.keys("C-Space", "Space")
    t.see("2  b")
    click(t, *at(t, "2  b"))
    assert answer(q) == (0, "b\n", "")
    p = later(t, "ask", "Which?", "a", "b")
    t.see("Which?  Ctrl+Space")
    t.keys("C-Space", "Space")
    t.see("Esc none  Ctrl+Space later")
    t.keys("Escape")
    assert answer(p) == (1, "", "")
    t.keys("C-Space", "Space")
    t.see("Nobody asks anything")
    p = later(t, "ask", "Is anybody there?", "timeout=1")
    t.see("Is anybody there?")
    assert answer(p) == (124, "", "")
    t.gone("there?  Ctrl+Space")
    p = later(t, "ask", "Gone soon?")
    t.see("Gone soon?  Ctrl+Space")
    t.keys("C-Space", "Space")
    t.see("Enter answer")
    p.kill()
    p.communicate()
    t.gone("Enter answer")
    assert "Gone soon?  Ctrl" not in t.screen()
    for bad in ((), ("",), ("x", " "), ("x", "timeout=y"), ("x", *"abcdefghijklmnopqrstu")):
        assert do(t, "ask", *bad)[0] == 2, bad
    long = "word " * 60 + "end?"
    p = later(t, "ask", long)
    t.see("word word")
    t.keys("C-Space", "Space")
    t.see("Enter answer")
    for w, h in ((40, 10), (200, 50), (60, 12)):
        t.tmux("resize-window", "-t", "t", "-x", str(w), "-y", str(h))
        time.sleep(.2)
        t.see("Question")
    t.type("n")
    assert answer(p)[0] == 1


def test_ask_in_the_shell_that_asks(t):
    """Then it opens by itself."""
    os.symlink(DCOS, t.bin + "/dcos")
    t.window()
    t.start(w=100)
    t.see("$")
    t.type("dcos --do ask 'Really do it?' && echo did-it || echo did-not\n")
    t.see("Enter answer")
    t.type("y")
    t.see("\ndid-it")
    t.type("got=$(dcos --do ask 'Which one?' red green); echo \"<$got>\"\n")
    t.see("2  green")
    t.type("2")
    t.see("<green>")


def test_ask_when_nobody_is_there(t):
    t.window()
    t.start(w=100)
    t.see("1 shell")
    t.keys("C-Space", "d")
    t.see("code 0 done")
    p = later(t, "ask", "Are you back?")
    time.sleep(.5)
    assert p.poll() is None
    t.tmux("kill-server")
    t.start(w=100, boot=False)
    t.see("A question: Are you back?")               # with the other news
    t.keys("Escape")
    t.gone("A question:")
    t.see("Are you back?  Ctrl+Space")
    t.keys("C-Space", "Space")
    t.see("Enter answer")
    t.type("y")
    assert answer(p)[0] == 0


def test_wait_for_a_text(t):
    t.window()
    with_programs(t, "kasetti", w=110)
    p = later(t, "wait", "kasetti", "key w")
    time.sleep(.3)
    assert p.poll() is None
    assert do(t, "keys", "kasetti", "w")[0] == 0
    assert answer(p) == (0, "", "")
    assert do(t, "wait", "kasetti", "key w")[0] == 0  # it is seen already
    assert do(t, "wait", "kasetti", "never", "timeout=1") == (124, "", "")
    assert do(t, "wait", "kasetti", "timeout=0")[0] == 124
    p = later(t, "wait", "kasetti", "never")
    assert do(t, "keys", "kasetti", "q")[0] == 0
    code, out, err = answer(p)
    assert code == 1 and "did not write never" in err, err
    assert do(t, "run", "sh -c 'sleep 1; seq 30000; echo is ready; sleep 60'")[0] == 0
    assert answer(later(t, "wait", ".", "is ready"), 15)[0] == 0    # also much text
    assert do(t, "run", "sh -c 'sleep 1; printf %0300d 0; echo long-line; sleep 60'")[0] == 0
    assert answer(later(t, "wait", ".", "0long-line"))[0] == 0      # on two lines
    for bad in (("wait", "1", "a", "b"), ("wait", "1", "a", "timeout=x"), ("wait", "1", "timeout=-1")):
        assert do(t, *bad)[0] == 2, bad


def waits_in_a_shell(t):
    """What the command itself has is not what it writes, and neither is that of the one before."""
    t.window()
    t.start(w=100)
    t.see("$")
    t.wait(lambda: tabs(t)[0][2] == "idle", "not idle")
    assert do(t, "send", "1", "sleep 1; echo it-is-on")[0] == 0
    began = time.time()
    assert answer(later(t, "wait", "1", "it-is-on"))[0] == 0
    assert time.time() - began > .6, "the command was taken for its output"
    t.wait(lambda: tabs(t)[0][2] == "idle", "not idle")
    time.sleep(.3)
    assert do(t, "send", "1", "sleep 1; echo something else")[0] == 0
    code, out, err = answer(later(t, "wait", "1", "it-is-on"))
    assert code == 1, (code, out, err)
    assert do(t, "send", "1", "echo quick-one")[0] == 0
    assert answer(later(t, "wait", "1", "quick-one"))[0] == 0


def test_wait_for_a_text_in_a_shell(t):
    waits_in_a_shell(t)


def test_wait_for_a_text_in_bash(t):
    t.env["SHELL"] = "/bin/bash"
    waits_in_a_shell(t)


def test_start_behind(t):
    t.window()
    with_programs(t, "kasetti", w=110)
    assert do(t, "start", "server", "echo up; sleep 60") == (0, "3\n", "")
    assert [(r[1], r[4]) for r in tabs(t)] == [("shell", ""), ("kasetti", "*"), ("server", "")]
    t.see("3 server")
    t.type("k")
    t.see("key k")                                    # the keys stay where they were
    assert do(t, "wait", "server", "up", "timeout=5")[0] == 0
    assert do(t, "start", "a b", "sleep", "60")[:2] == (0, "4\n")
    assert do(t, "start", "again", "kasetti") == (0, "5\n", "")     # one more, also of a program that runs
    assert do(t, "start", "me", "true")[0] == 2 and do(t, "start", "x")[0] == 2
    t.keys("C-Space", "f")
    t.see("An empty folder")
    assert do(t, "start", "more", "sleep 60")[0] == 0
    t.see("An empty folder")
    assert not any(r[4] for r in tabs(t))
    for i in range(3):
        assert do(t, "start", f"x{i}", "sleep 60")[0] == 0
    code, out, err = do(t, "start", "x", "sleep 60")
    assert code == 1 and "are open already" in err


def test_list_as_json(t):
    t.env["SHELL"] = "/bin/bash"        # tells how a command ended
    t.window()
    with_programs(t, "kasetti", w=110)
    assert do(t, "start", 'a "b" ö', "sleep 61")[0] == 0
    assert do(t, "start", "over", "exit 3")[0] == 0
    assert do(t, "group", "over", "work")[0] == 0
    t.wait(lambda: json.loads(do(t, "list", "--json")[1])[3]["state"] == "ended", "it goes on")
    assert do(t, "send", "1", "sleep 62")[0] == 0
    t.wait(lambda: json.loads(do(t, "list", "--json")[1])[0]["command"] == "sleep 62", "no command")
    j = json.loads(do(t, "list", "--json")[1])
    assert [x["tab"] for x in j] == ["1", "2", "3", "4"] and [x["name"] for x in j] == ["shell", "kasetti", 'a "b" ö', "over"], j
    assert list(j[0]) == ["tab", "name", "program", "group", "state", "chosen", "folder", "command", "exit_code", "pid"], j
    assert j[0]["state"] == "busy" and j[1]["chosen"] and not j[0]["chosen"] and j[0]["folder"] == t.dir and "sleep 61" in j[2]["command"], j
    assert j[3]["exit_code"] == 3 and j[3]["pid"] is None and j[3]["command"] is None and j[3]["group"] == "work" and j[0]["group"] is None, j
    assert str(j[1]["pid"]) == pids(t)["kasetti"] and j[1]["exit_code"] is None, j
    assert do(t, "keys", "1", "ctrl-c")[0] == 0
    assert do(t, "wait", "1")[0] == 130
    j = json.loads(do(t, "list", "--json")[1])[0]
    assert (j["state"], j["exit_code"], j["command"]) == ("idle", 130, None), j
    assert do(t, "list", "--xml")[0] == 2


def test_events(t):
    t.env["SHELL"] = "/bin/bash"        # tells how a command ended
    t.window()
    with_programs(t, "kasetti", w=110)
    p = later(t, "events")
    got = []
    import threading
    threading.Thread(target=lambda: [got.append(l.rstrip("\n").split("\t")) for l in p.stdout], daemon=True).start()
    time.sleep(.4)
    def comes(*want):
        t.wait(lambda: list(want) in got, f"no {want} in {got}")
    assert do(t, "show", "1")[0] == 0
    comes("chosen", "1", "shell")
    assert do(t, "send", "1", "sh -c 'sleep 1; exit 4'")[0] == 0
    t.wait(lambda: any(g[:4] == ["done", "1", "shell", "4"] and g[5] == "sh" for g in got), f"no done in {got}")
    assert do(t, "start", "job", "sleep 1; exit 5")[0] == 0
    comes("opened", "3", "job")
    comes("ended", "3", "job", "5")
    assert do(t, "close", "job")[0] == 0
    comes("closed", "3", "job")
    assert p.poll() is None
    p.kill()
    p.wait()
    time.sleep(.2)
    assert do(t, "show", "2")[0] == 0
    q = [later(t, "events") for _ in range(8)]
    time.sleep(.5)
    assert do(t, "events")[0] == 1                    # enough
    t.keys("C-Space", "q")
    t.see("Quit")
    t.type("y")
    for p in q:
        assert p.wait(5) == 0


def test_layout_zoom_and_copy(t):
    t.window()
    with_programs(t, "kasetti", w=110)
    last = lambda: t.screen().rstrip("\n").split("\n")[-1]
    assert do(t, "beside")[0] == 0
    t.wait(lambda: len(names_seen(t)) == 2, "not two")
    assert do(t, "zoom", "2.1")[0] == 0
    t.wait(lambda: "ZOOM" in last(), "no zoom")
    assert [r[0] for r in tabs(t) if r[4]] == ["2.1"]
    assert do(t, "zoom", "2.1")[0] == 0               # it is so already
    time.sleep(.2)
    assert "ZOOM" in last()
    assert do(t, "zoom", "off")[0] == 0 and do(t, "zoom", "off")[0] == 0
    t.wait(lambda: len(names_seen(t)) == 2, "not two again")
    assert do(t, "zoom")[0] == 0
    t.wait(lambda: "ZOOM" in last(), "no zoom")
    assert do(t, "zoom", "nothing")[0] == 1
    assert do(t, "layout", "nothing") == (1, "", "dcos: There is no layout nothing\n")
    assert do(t, "layout", "../config")[0] == 1
    assert do(t, "close", "kasetti")[0] == 0 and do(t, "beside")[0] == 0
    t.wait(lambda: len(names_seen(t)) == 2, "no two shells")
    t.keys("C-Space", "L")
    t.see("save this one")
    t.type("s")
    t.see("Name of the layout:")
    t.type("work\n")
    t.wait(lambda: os.path.isdir(t.home + "/.config/dcos") and subprocess.run(["grep", "-rlx", ".*shell.*", t.home, "--include=work*"], capture_output=True).stdout, "not saved")
    assert do(t, "close", "2.2")[0] == 0
    assert do(t, "layout", "work")[0] == 0
    t.see("Layout work")
    t.wait(lambda: len(names_seen(t)) == 2, "not two again")
    assert do(t, "copy", "echo from-the-copy")[0] == 0
    t.see("Copied 1 line")
    assert do(t, "show", "1")[0] == 0
    t.keys("C-Space", "P")
    t.see("echo from-the-copy")
    r = subprocess.run([DCOS, "--do", "copy"], input="a\nb\nc\n", env=t.env, text=True, capture_output=True)
    assert r.returncode == 0, r
    t.see("Copied 3 lines")
    r = subprocess.run([DCOS, "--do", "copy"], input="", env=t.env, text=True, capture_output=True)
    assert r.returncode == 1 and "nothing to copy" in r.stderr, r
    r = subprocess.run([DCOS, "--do", "copy"], input="x" * 70000, env=t.env, text=True, capture_output=True)
    assert r.returncode == 1 and "too long" in r.stderr, r


def test_those_who_wait_stay_over_an_update(t):
    timed(t, "[Weather]\ncommand = echo title=Sunny; echo value=$(date +%S)\nevery = 1h\n")
    t.window()
    with_programs(t, "kasetti", h=44, program=own_dcos(t))
    t.see("Sunny")
    assert tell(t, "kasetti", "title=Tests", "row=Passed|142", "button=Again:true", "value=4")[0] == 0
    ask, wait, events = later(t, "ask", "Which?", "red", "green"), later(t, "wait", "kasetti", "key w"), later(t, "events")
    t.see("Which?  Ctrl+Space")
    time.sleep(.3)
    another(t)
    code, said = own_do(t, "update")
    assert code == 0, said
    t.see("[Again]")
    t.see("142")
    t.see("Sunny")
    assert ask.poll() is None and wait.poll() is None and events.poll() is None
    assert do(t, "keys", "kasetti", "w")[0] == 0
    assert answer(wait)[0] == 0
    t.keys("C-Space", "Space")
    t.see("2  green")
    t.type("2")
    assert answer(ask) == (0, "green\n", "")
    assert do(t, "show", "1")[0] == 0
    assert events.stdout.readline() == "chosen\t1\tshell\n"
    events.kill()
    events.communicate()


def test_options(t):
    run = lambda *a: subprocess.run([DCOS, *a], env=t.env, text=True, capture_output=True)
    assert run("--version").stdout.startswith("dcos ") and "Usage" in run("--help").stdout
    for bad in (["--what"], ["-t", "nothing"], ["--prefix", "ctrl-m"], ["--colors", "7"], ["-t"]):
        r = run(*bad)
        assert r.returncode == 2 and r.stderr.startswith("dcos: "), r


def one(item):
    name, test = item
    begin = time.time()
    t = T(name)
    problem = ""
    try:
        test(t)
    except Exception:
        problem = traceback.format_exc()
    try:
        t.close()
    except AssertionError as e:
        problem += str(e)
    print(f"{'FAIL' if problem else 'ok  '} {name[5:]} ({time.time() - begin:.1f} s)", flush=True)
    return problem


wanted = sys.argv[2:]
tests = [(n, f) for n, f in list(globals().items())
         if n.startswith("test_") and (not wanted or any(w in n for w in wanted))]
with ThreadPoolExecutor(min(6, os.cpu_count() or 2)) as pool:
    problems = [p for p in pool.map(one, tests) if p]
print("\n".join(problems))
print(f"{len(tests) - len(problems)} of {len(tests)} tests passed")
sys.exit(bool(problems))
