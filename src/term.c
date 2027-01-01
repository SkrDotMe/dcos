#include "term.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

#include "picture.h"

static struct termios saved_tio;
static volatile sig_atomic_t active, got_winch, got_quit, got_child;
static int wake_fd[2] = {-1, -1};

/* The terminal that is in use, or -1. It can change while dcos runs. */
static int in_fd = -1, out_fd = -1;
static int terminal_no; /* how many there have been */
static char *queue;     /* bytes that the terminal has not taken yet */
static size_t queued, queue_cap;

/* input bytes that are not decoded yet */
static char *in;
static size_t in_len, in_cap;
static char *paste;
static uint64_t in_at;     /* when the last input came */
static bool paste_open;    /* one was given without its end: the rest may come yet */
enum { ESC_WAIT = 30 };      /* ms for the rest of a sequence */
enum { PASTE_WAIT = 1000 }; /* ms without input: the end of it was lost on the way */

/* other files to wait for, such as the master side of a pseudo-terminal */
typedef struct {
    int fd;
    void (*ready)(void *ctx);
    void *ctx;
} Watch;
static Watch watches[32];
static int nwatch;

static const char on_seq[] =
    "\x1b[?1049h\x1b[?25l\x1b[?7l\x1b[?2004h\x1b[2J";
static const char mouse_seq[] = "\x1b[?1000h\x1b[?1002h\x1b[?1003h\x1b[?1006h";
static const char no_mouse_seq[] = "\x1b[?1006l\x1b[?1003l\x1b[?1002l\x1b[?1000l";
static bool has_mouse; /* dcos uses the mouse of this terminal */
static const char off_seq[] =
    "\x1b[?2004l\x1b[?1006l\x1b[?1003l\x1b[?1002l\x1b[?1000l\x1b[?7h\x1b[0m\x1b[2J\x1b[?25h\x1b[?1049l";

static void flush_queue(void)
{
    size_t at = 0;
    while (at < queued) {
        ssize_t w = write(out_fd, queue + at, queued - at);
        if (w > 0)
            at += (size_t)w;
        else if (w < 0 && errno == EAGAIN)
            break;
        else if (w == 0 || errno != EINTR)
            at = queued; /* it is gone, which reading will tell */
    }
    queued -= at;
    memmove(queue, queue + at, queued);
}

/* Never waits: a terminal behind a dead connection must not stop the programs. */
void term_write(const char *s, size_t n)
{
    if (out_fd < 0 || queued + n > 1 << 23)
        return;
    if (queued + n > queue_cap)
        queue = xrealloc(queue, queue_cap = (queued + n) * 2);
    memcpy(queue + queued, s, n);
    queued += n;
    flush_queue();
}

bool term_pending(void) { return queued > 0; }
bool term_attached(void) { return out_fd >= 0; }

void term_reset_screen(int fd)
{
    /* Not at the first try if somebody else, such as the shell, writes there right now. */
    uint64_t end = now_ms() + 300;
    for (size_t n = 0; n < sizeof off_seq - 1;) {
        ssize_t w = write(fd, off_seq + n, sizeof off_seq - 1 - n);
        if (w > 0)
            n += (size_t)w;
        else if ((w < 0 && errno != EAGAIN && errno != EINTR) || now_ms() >= end)
            break;
        else
            poll(NULL, 0, 2);
    }
}

/* For signal handlers and exit(): only async-signal-safe calls here. */
static void restore(void)
{
    if (!active)
        return;
    active = 0;
    term_reset_screen(out_fd);
    tcsetattr(in_fd, TCSANOW, &saved_tio);
}

void term_detach(void)
{
    if (out_fd < 0)
        return;
    uint64_t end = now_ms() + 300;
    while (queued && now_ms() < end) { /* a part of a sequence would swallow the next */
        struct pollfd p = {out_fd, POLLOUT, 0};
        if (poll(&p, 1, (int)(end - now_ms())) > 0 && p.revents & (POLLHUP | POLLERR))
            break;
        flush_queue();
    }
    restore();
    tcflush(in_fd, TCIFLUSH); /* not for the shell: answers and mouse movements */
    close(in_fd);
    close(out_fd);
    in_fd = out_fd = -1;
    queued = in_len = 0;
}

static void wake(void)
{
    int e = errno;
    ssize_t r = write(wake_fd[1], "", 1);
    (void)r;
    errno = e;
}

static void on_winch(int sig) { (void)sig; got_winch = 1; wake(); }
static void on_child(int sig) { (void)sig; got_child = 1; wake(); }
static void on_quit(int sig) { (void)sig; got_quit = 1; wake(); }
static void on_crash(int sig) { restore(); raise(sig); } /* SA_RESETHAND: default action */

static void hook(int sig, void (*fn)(int), int flags)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = fn;
    sa.sa_flags = flags;
    sigemptyset(&sa.sa_mask);
    sigaction(sig, &sa, NULL);
}

bool term_init(bool background)
{
    if (pipe2(wake_fd, O_NONBLOCK | O_CLOEXEC) != 0)
        return false;
    hook(SIGWINCH, on_winch, SA_RESTART);
    hook(SIGCHLD, on_child, SA_RESTART | SA_NOCLDSTOP);
    hook(SIGTERM, on_quit, 0);
    hook(SIGHUP, background ? SIG_IGN : on_quit, 0);
    hook(SIGINT, background ? SIG_IGN : on_quit, 0);
    hook(SIGPIPE, SIG_IGN, 0);
    static const int fatal[] = {SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL};
    for (int i = 0; i < LEN(fatal); i++)
        hook(fatal[i], on_crash, (int)SA_RESETHAND);
    atexit(restore);
    return true;
}

/* The same terminal opened again, so that not waiting for it concerns only dcos
 * and not the shell. If that cannot be, the old one will do. */
static int open_again(int fd)
{
    char path[40];
    unsigned a = 0, b = 1;
    snprintf(path, sizeof path, "/proc/self/fd/%d", fd);
    int n = open(path, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    /* /dev/tty means another terminal to another process: compare the devices. */
    if (n >= 0 && ioctl(fd, TIOCGDEV, &a) == 0 && ioctl(n, TIOCGDEV, &b) == 0 && a == b)
        return n;
    if (n >= 0)
        close(n);
    return fcntl(fd, F_DUPFD_CLOEXEC, 3);
}

/*
 * Over ssh nothing in the environment tells of the 24 bit colors. So a color is set and the
 * terminal is asked which one it has now. Not all of them know that question, but they do
 * know the one after it, so its answer tells that there is nothing more to wait for.
 */
static bool ask_terminal(const char *ask, char *b, size_t size)
{
    struct termios was, t;
    size_t n = 0;
    uint64_t end = now_ms() + 1000;
    if (!isatty(0) || !isatty(1) || tcgetattr(0, &was) != 0)
        return false;
    t = was;
    t.c_lflag &= ~(tcflag_t)(ECHO | ICANON);
    t.c_cc[VMIN] = 0;
    t.c_cc[VTIME] = 0;
    tcsetattr(0, TCSADRAIN, &t);
    if (write(1, ask, strlen(ask)) == (ssize_t)strlen(ask))
        while (n < size - 1 && now_ms() < end) {
            struct pollfd p = {0, POLLIN, 0};
            if (poll(&p, 1, (int)(end - now_ms())) <= 0)
                break;
            ssize_t r = read(0, b + n, size - 1 - n);
            if (r <= 0)
                break;
            n += (size_t)r;
            b[n] = 0;
            const char *last = strstr(b, "\x1b[?");
            if (last && strchr(last, 'c'))
                break;
        }
    b[n] = 0;
    tcsetattr(0, TCSADRAIN, &was);
    return true;
}

bool term_all_colors(void)
{
    char b[256];
    return ask_terminal("\x1b[0;38;2;1;2;3m\x1bP$qm\x1b\\\x1b[0m\x1b[c", b, sizeof b)
           && (strstr(b, "8;2;1;2;3") || strstr(b, "8:2::1:2:3") || strstr(b, "8:2:1:2:3"));
}

bool term_may_show_pictures(void)
{
    const char *term = getenv("TERM");
    if (!term || getenv("SSH_CONNECTION") || getenv("SSH_TTY") || getenv("TMUX") || getenv("STY"))
        return false; /* to tmux the question is a title */
    return strcmp(term, "linux") != 0 && strcmp(term, "dumb") != 0 && strncmp(term, "tmux", 4) != 0
           && strncmp(term, "screen", 6) != 0;
}

bool term_pictures(int *cell_w, int *cell_h)
{
    char name[PIC_NAME], ask[256], b[512], *text;
    struct winsize ws;
    if (!pic_try(name))
        return false;
    text = base64(name, strlen(name));
    snprintf(ask, sizeof ask, "\x1b_Gi=%d,s=1,v=1,a=q,t=s,f=24;%s\x1b\\\x1b[16t\x1b[c", 31, text);
    free(text);
    bool ok = ask_terminal(ask, b, sizeof b) && strstr(b, "\x1b_Gi=31;OK");
    pic_try_end(name);
    if (!ok)
        return false;
    const char *cell = strstr(b, "\x1b[6;");
    if (cell && sscanf(cell, "\x1b[6;%d;%dt", cell_h, cell_w) == 2 && *cell_w > 0 && *cell_h > 0)
        return true;
    if (ioctl(1, TIOCGWINSZ, &ws) != 0 || !ws.ws_col || !ws.ws_row)
        return false;
    *cell_w = ws.ws_xpixel / ws.ws_col;
    *cell_h = ws.ws_ypixel / ws.ws_row;
    return *cell_w > 0 && *cell_h > 0;
}

static bool cell_asked; /* before that such an answer is not ours */

void term_ask_cell(void)
{
    cell_asked = true;
    term_write("\x1b[16t", 5);
}

bool term_attach(int from, int to, bool mouse)
{
    if (!isatty(from) || !isatty(to) || tcgetattr(from, &saved_tio) != 0)
        return false;
    in_fd = open_again(from);
    out_fd = open_again(to);
    if (in_fd < 0 || out_fd < 0) {
        if (in_fd >= 0)
            close(in_fd);
        if (out_fd >= 0)
            close(out_fd);
        in_fd = out_fd = -1;
        return false;
    }
    struct termios t = saved_tio;
    t.c_iflag &= ~(tcflag_t)(BRKINT | ICRNL | INPCK | ISTRIP | IXON | INLCR | IGNCR);
    t.c_oflag &= ~(tcflag_t)OPOST;
    t.c_cflag |= CS8;
    t.c_lflag &= ~(tcflag_t)(ECHO | ICANON | IEXTEN | ISIG);
    t.c_cc[VMIN] = 0;
    t.c_cc[VTIME] = 0;
    queued = in_len = 0;
    terminal_no++;
    active = 1;
    tcsetattr(in_fd, TCSAFLUSH, &t);
    term_write(on_seq, sizeof on_seq - 1);
    has_mouse = mouse;
    term_mouse(true);
    return true;
}

void term_mouse(bool on)
{
    if (out_fd < 0 || !has_mouse)
        return;
    if (on)
        term_write(mouse_seq, sizeof mouse_seq - 1);
    else
        term_write(no_mouse_seq, sizeof no_mouse_seq - 1);
}

void term_resized(void) { got_winch = 1; }

void term_size(int *w, int *h)
{
    struct winsize ws;
    if (ioctl(out_fd, TIOCGWINSZ, &ws) == 0 && ws.ws_col && ws.ws_row) {
        *w = ws.ws_col;
        *h = ws.ws_row;
    } else {
        *w = 80;
        *h = 24;
    }
}

void term_set_clipboard(const char *s, size_t n)
{
    if (n > CLIPBOARD_MAX)
        return;
    char *text = base64(s, n), *out = xmalloc(strlen(text) + 16);
    term_write(out, (size_t)sprintf(out, "\x1b]52;c;%s\a", text));
    free(out);
    free(text);
}

/* ---- decoding ---------------------------------------------------------- */

static void mouse_event(Event *ev, MouseAction act, int btn, int x, int y, int mods)
{
    static uint64_t last_time;
    static int last_x, last_y, last_btn;
    ev->type = EV_MOUSE;
    ev->act = act;
    ev->btn = btn;
    ev->x = x;
    ev->y = y;
    ev->mods = mods;
    ev->clicks = 1;
    if (act == MA_DOWN) {
        uint64_t t = now_ms();
        if (btn == last_btn && abs(x - last_x) <= 1 && y == last_y && t - last_time < 450) {
            ev->clicks = 2;
            last_btn = 0; /* a third press starts over */
        } else {
            last_btn = btn;
        }
        last_time = t;
        last_x = x;
        last_y = y;
    }
}

static void key_event(Event *ev, int key, int mods)
{
    ev->type = EV_KEY;
    ev->key = key;
    ev->mods = mods;
}

static void sgr_mouse(Event *ev, const int *p, bool release)
{
    static int held;
    int b = p[0], x = p[1] - 1, y = p[2] - 1;
    int mods = (b & 4 ? MOD_SHIFT : 0) | (b & 8 ? MOD_ALT : 0) | (b & 16 ? MOD_CTRL : 0);
    if (b & 64) {
        if ((b & 3) < 2) {
            mouse_event(ev, MA_WHEEL, 0, x, y, mods);
            ev->wheel = b & 1 ? 1 : -1;
        }
        return;
    }
    if (b & 128)
        return;
    int btn = (b & 3) == 3 ? 0 : (b & 3) + 1;
    if (b & 32) {
        held = btn;
        mouse_event(ev, MA_MOVE, btn, x, y, mods);
    } else if (release) {
        mouse_event(ev, MA_UP, btn ? btn : held, x, y, mods);
        held = 0;
    } else if (btn) {
        held = btn;
        mouse_event(ev, MA_DOWN, btn, x, y, mods);
    }
}

static int tilde_key(int n)
{
    switch (n) {
    case 1: case 7: return K_HOME;
    case 2: return K_INS;
    case 3: return K_DEL;
    case 4: case 8: return K_END;
    case 5: return K_PGUP;
    case 6: return K_PGDN;
    case 23: return K_F11;
    case 24: return K_F12;
    }
    if (n >= 11 && n <= 15)
        return K_F1 + n - 11;
    if (n >= 17 && n <= 21)
        return K_F6 + n - 17;
    return 0;
}

static int letter_key(char c)
{
    switch (c) {
    case 'A': return K_UP;
    case 'B': return K_DOWN;
    case 'C': return K_RIGHT;
    case 'D': return K_LEFT;
    case 'H': return K_HOME;
    case 'F': return K_END;
    case 'P': case 'Q': case 'R': case 'S': return K_F1 + c - 'P';
    }
    return 0;
}

static int control_key(unsigned char c, int *mods)
{
    if (c == '\r' || c == '\n')
        return K_ENTER;
    if (c == '\t')
        return K_TAB;
    if (c == 0x7F || c == 0x08)
        return K_BACKSPACE;
    if (c >= 32)
        return 0;
    *mods |= MOD_CTRL;
    return c == 0 ? ' ' : c <= 26 ? 'a' + c - 1 : c + 64;
}

static void paste_event(Event *ev, const char *s, size_t len)
{
    paste = xrealloc(paste, len + 1);
    memcpy(paste, s, len);
    paste[len] = 0;
    ev->type = EV_PASTE;
    ev->text = paste;
    ev->len = len;
}

/* Decodes one event from s. Returns the bytes used, or 0 if more are needed. */
static size_t decode(const char *s, size_t n, Event *ev)
{
    if (s[0] != 0x1b) {
        unsigned char c = (unsigned char)s[0];
        int mods = 0, key = control_key(c, &mods);
        if (key) {
            key_event(ev, key, mods);
            return 1;
        }
        size_t want = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        if (n < want)
            return 0;
        uint32_t cp;
        size_t used = (size_t)utf8_decode(s, n, &cp);
        if (cp < 0xD800 || cp > 0xDFFF)
            key_event(ev, (int)cp, 0);
        return used;
    }
    if (n < 2)
        return 0;
    if (s[1] == 'O') {
        if (n < 3)
            return 0;
        int key = letter_key(s[2]);
        if (key)
            key_event(ev, key, 0);
        return 3;
    }
    if (s[1] == '[') {
        if (n < 3)
            return 0;
        if (s[2] == '[') { /* Linux console F1-F5 */
            if (n < 4)
                return 0;
            if (s[3] >= 'A' && s[3] <= 'E')
                key_event(ev, K_F1 + s[3] - 'A', 0);
            return 4;
        }
        bool mouse = s[2] == '<';
        int p[4] = {0}, np = 0;
        size_t i = mouse ? 3 : 2;
        for (; i < n && (s[i] < 0x40 || s[i] > 0x7E); i++) {
            if (s[i] == 0x1b)
                return i; /* broken sequence: drop it, keep the next one */
            if (s[i] == ';')
                np = imin(np + 1, 3);
            else if (s[i] >= '0' && s[i] <= '9' && p[np] < 100000)
                p[np] = p[np] * 10 + s[i] - '0';
        }
        if (i >= n)
            return i > 64 ? i : 0;
        char f = s[i++];
        if (mouse) {
            if (f == 'M' || f == 'm')
                sgr_mouse(ev, p, f == 'm');
            return i;
        }
        if (f == '~' && p[0] == 200) {
            const char *end = NULL;
            for (size_t k = i; k + 6 <= n; k++)
                if (s[k] == 0x1b && memcmp(s + k, "\x1b[201~", 6) == 0) {
                    end = s + k;
                    break;
                }
            if (!end)
                return 0;
            size_t len = (size_t)(end - (s + i));
            paste_event(ev, s + i, len);
            return i + len + 6;
        }
        if (f == 't' && p[0] == 6 && cell_asked && p[1] > 0 && p[2] > 0) {
            ev->type = EV_CELL;
            ev->x = p[2];
            ev->y = p[1];
            return i;
        }
        int m = p[1] > 1 ? p[1] - 1 : 0;
        int mods = (m & 1 ? MOD_SHIFT : 0) | (m & 2 ? MOD_ALT : 0) | (m & 4 ? MOD_CTRL : 0);
        int key = f == '~' ? tilde_key(p[0]) : f == 'Z' ? K_TAB : letter_key(f);
        if (f == 'Z')
            mods |= MOD_SHIFT;
        if (key)
            key_event(ev, key, mods);
        return i;
    }
    if (s[1] == 0x1b) {
        key_event(ev, K_ESC, 0);
        return 1;
    }
    size_t used = decode(s + 1, n - 1, ev); /* Alt + key */
    if (!used)
        return 0;
    if (ev->type == EV_KEY)
        ev->mods |= MOD_ALT;
    return used + 1;
}

static bool in_paste(void) { return in_len >= 6 && memcmp(in, "\x1b[200~", 6) == 0; }

/* The rest of a paste must not become keys: a line end in it would run a command. */
static void paste_goes_on(void)
{
    if (!paste_open)
        return;
    paste_open = false;
    if (in[0] == 0x1b || (in_len <= 4 && !memchr(in, 0x1b, in_len)))
        return; /* a key */
    if (in_len + 6 > in_cap)
        in = xrealloc(in, in_cap = in_len + 4096);
    memmove(in + 6, in, in_len);
    memcpy(in, "\x1b[200~", 6);
    in_len += 6;
}

static bool take(Event *ev, bool timed_out)
{
    while (in_len) {
        memset(ev, 0, sizeof *ev);
        size_t used = decode(in, in_len, ev);
        if (!used) {
            if (in_paste()) {
                if (now_ms() - in_at < PASTE_WAIT)
                    return false;
                paste_event(ev, in + 6, in_len - 6);
                in_len = 0;
                paste_open = true;
                return true;
            }
            if (!timed_out)
                return false;
            /* A lone Esc, or Alt+[ / Alt+O that looked like a sequence. */
            if (in[0] == 0x1b && in_len == 2) {
                key_event(ev, in[1], MOD_ALT);
                used = 2;
            } else {
                if (in[0] == 0x1b)
                    key_event(ev, K_ESC, 0);
                used = 1;
            }
        }
        in_len -= used;
        memmove(in, in + used, in_len);
        if (ev->type != EV_NONE)
            return true;
    }
    return false;
}

bool term_watch(int fd, void (*ready)(void *ctx), void *ctx)
{
    if (nwatch == LEN(watches))
        return false;
    watches[nwatch++] = (Watch){fd, ready, ctx};
    return true;
}

void term_unwatch(int fd)
{
    for (int i = 0; i < nwatch; i++)
        if (watches[i].fd == fd) {
            watches[i] = watches[--nwatch];
            return;
        }
}

bool term_poll(Event *ev, int timeout)
{
    uint64_t end = timeout >= 0 ? now_ms() + (uint64_t)timeout : 0;
    for (;;) {
        memset(ev, 0, sizeof *ev);
        if (got_quit) {
            ev->type = EV_QUIT;
            return true;
        }
        if (got_winch) {
            got_winch = 0;
            ev->type = EV_RESIZE;
            return true;
        }
        if (got_child) { /* EV_NONE: somebody has to be waited for */
            got_child = 0;
            return true;
        }
        if (take(ev, false))
            return true;

        bool partial = in_len > 0 && !in_paste();
        int wait = -1;
        if (timeout >= 0) {
            uint64_t t = now_ms();
            wait = t >= end ? 0 : (int)(end - t);
        }
        if (partial) { /* decides whether Esc was a key or the start of a sequence */
            uint64_t gone = now_ms() - in_at;
            wait = gone < ESC_WAIT ? (int)(ESC_WAIT - gone) : 0;
        }
        if (in_paste()) {
            uint64_t gone = now_ms() - in_at;
            int left = gone < PASTE_WAIT ? (int)(PASTE_WAIT - gone) : 0;
            wait = wait < 0 ? left : imin(wait, left);
        }
        struct pollfd p[3 + LEN(watches)] = {{in_fd, POLLIN, 0}, {wake_fd[0], POLLIN, 0}, {queued ? out_fd : -1, POLLOUT, 0}};
        int terminal = terminal_no;
        Watch w[LEN(watches)];
        int nw = nwatch;
        memcpy(w, watches, sizeof w);
        for (int i = 0; i < nw; i++)
            p[3 + i] = (struct pollfd){w[i].fd, POLLIN, 0};
        int r = poll(p, (nfds_t)(3 + nw), wait);
        if (r < 0) {
            if (errno != EINTR)
                got_quit = 1;
            continue;
        }
        if (r == 0) {
            if (partial && take(ev, true))
                return true;
            if (timeout >= 0 && now_ms() >= end)
                return false;
            continue;
        }
        bool any = false; /* a callback may unwatch others: check each is still there */
        for (int i = 0; i < nw; i++)
            if (p[3 + i].revents)
                for (int k = 0; k < nwatch; k++)
                    if (watches[k].fd == w[i].fd && watches[k].ctx == w[i].ctx) {
                        watches[k].ready(watches[k].ctx);
                        any = true;
                        break;
                    }
        if (p[1].revents) {
            char junk[64];
            while (read(wake_fd[0], junk, sizeof junk) > 0)
                ;
        }
        if (in_fd < 0 || terminal != terminal_no)
            return true; /* a callback has changed the terminal */
        if (p[2].revents) {
            flush_queue();
            any |= !queued;
        }
        if (p[0].revents) {
            if (in_len + 4096 > in_cap)
                in = xrealloc(in, in_cap = (in_len + 4096) * 2);
            ssize_t n = read(in_fd, in + in_len, 4096);
            if (n > 0) {
                in_len += (size_t)n;
                in_at = now_ms();
                paste_goes_on();
            } else if (p[0].revents & (POLLHUP | POLLERR | POLLNVAL)
                       || (n < 0 && errno != EINTR && errno != EAGAIN)) {
                ev->type = EV_GONE;
                return true;
            }
        }
        /* Programs that write all the time, as a video does, must not keep an Esc waiting. */
        if (partial && !p[0].revents && now_ms() - in_at >= ESC_WAIT && take(ev, true))
            return true;
        if (any && !(p[0].revents && in_len))
            return true;
    }
}

/* ---- to another version of dcos ---------------------------------------- */

void term_save(State *s)
{
    if (out_fd < 0)
        return;
    state_num(s, "term.in", in_fd);
    state_num(s, "term.out", out_fd);
    state_num(s, "term.mouse", has_mouse);
    state_num(s, "term.paste_open", paste_open);
    state_data(s, "term.was", &saved_tio, sizeof saved_tio);
    state_data(s, "term.input", in, in_len);
    state_data(s, "term.queue", queue, queued);
}

bool term_load(const Field *f)
{
    if (strncmp(f->key, "term.", 5) != 0)
        return false;
    if (field_is(f, "term.in"))
        in_fd = (int)f->num;
    else if (field_is(f, "term.out"))
        out_fd = (int)f->num;
    else if (field_is(f, "term.mouse"))
        has_mouse = f->num != 0;
    else if (field_is(f, "term.paste_open"))
        paste_open = f->num != 0;
    else if (field_is(f, "term.was") && f->n == sizeof saved_tio)
        memcpy(&saved_tio, f->data, sizeof saved_tio);
    else if (field_is(f, "term.input") && f->n)
        memcpy(in = xrealloc(in, in_cap = f->n + 4096), f->data, in_len = f->n);
    else if (field_is(f, "term.queue") && f->n)
        memcpy(queue = xrealloc(queue, queue_cap = f->n * 2), f->data, queued = f->n);
    return true;
}

void term_inherit(bool yes)
{
    if (out_fd < 0)
        return;
    fcntl(in_fd, F_SETFD, yes ? 0 : FD_CLOEXEC);
    fcntl(out_fd, F_SETFD, yes ? 0 : FD_CLOEXEC);
}

void term_go_on(void)
{
    if (out_fd < 0)
        return;
    active = 1;
    terminal_no++;
    in_at = now_ms();
}
