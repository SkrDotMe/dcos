#include "session.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <termios.h>
#include <unistd.h>

#include "term.h"

#define MAGIC 0x64630401u

static struct sockaddr_un address;

/* Like tmux, in /tmp: the directory in /run goes away at logout, and that is
 * when the socket is needed. */
static bool find_dir(char *dir, size_t size, char *why, size_t whysize)
{
    const char *base = getenv("DCOS_TMPDIR");
    struct stat st;
    if (!base || *base != '/')
        base = "/tmp";
    if (!fmt(dir, size, "%s/dcos-%u", base, (unsigned)getuid())) {
        fmt(why, whysize, "the path is too long");
        return false;
    }
    if (mkdir(dir, 0700) != 0 && errno != EEXIST) {
        fmt(why, whysize, "%s: %s", dir, strerror(errno));
        return false;
    }
    /* Anybody can make things in /tmp. */
    if (lstat(dir, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid() || st.st_mode & 077) {
        fmt(why, whysize, "%s is not a private folder of yours", dir);
        return false;
    }
    return true;
}

int session_connect(void)
{
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd >= 0 && connect(fd, (struct sockaddr *)&address, sizeof address) != 0) {
        close(fd);
        fd = -1;
    }
    return fd;
}

int session_find(int *listener, char *why, size_t size)
{
    char dir[90], path[108], lock[108];
    *listener = -1;
    if (!find_dir(dir, sizeof dir, why, size))
        return -1;
    address.sun_family = AF_UNIX;
    if (!fmt(path, sizeof path, "%s/session", dir) || !fmt(lock, sizeof lock, "%s/lock", dir)) {
        fmt(why, size, "the path is too long");
        return -1;
    }
    memcpy(address.sun_path, path, sizeof path);
    int l = open(lock, O_RDWR | O_CREAT | O_CLOEXEC, 0600); /* two may start at once */
    if (l < 0 || flock(l, LOCK_EX) != 0) {
        fmt(why, size, "%s: %s", lock, strerror(errno));
        if (l >= 0)
            close(l);
        return -1;
    }
    int fd = session_connect();
    if (fd < 0) {
        unlink(path); /* of a session that is not there any more */
        int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        if (s >= 0 && bind(s, (struct sockaddr *)&address, sizeof address) == 0 && listen(s, 5) == 0) {
            *listener = s;
        } else {
            fmt(why, size, "%s: %s", path, strerror(errno));
            if (s >= 0)
                close(s);
        }
    }
    close(l);
    return fd;
}

void session_remove(void) { unlink(address.sun_path); }

void hello_init(Hello *h)
{
    static const char *const kept[ENV_KEPT] = {"SSH_AUTH_SOCK", "SSH_CONNECTION", "SSH_TTY", "DISPLAY",
                                               "WAYLAND_DISPLAY"};
    memset(h, 0, sizeof *h);
    h->magic = MAGIC;
    for (int i = 0; i < ENV_KEPT; i++) {
        const char *v = getenv(kept[i]);
        /* A name alone means that it is not set. */
        if (!v || !fmt(h->env[i], sizeof h->env[i], "%s=%s", kept[i], v))
            fmt(h->env[i], sizeof h->env[i], "%s", kept[i]);
    }
}

/* ---- the client -------------------------------------------------------- */

static volatile sig_atomic_t resized, lost;
static void on_winch(int sig) { (void)sig; resized = 1; }
static void on_lost(int sig) { (void)sig; lost = 1; }

static bool send_hello(int fd, const Hello *h)
{
    int tty[2] = {STDIN_FILENO, STDOUT_FILENO};
    union { char buf[CMSG_SPACE(sizeof tty)]; struct cmsghdr align; } c;
    memset(&c, 0, sizeof c);
    struct iovec io = {(void *)(uintptr_t)h, sizeof *h};
    struct msghdr m = {.msg_iov = &io, .msg_iovlen = 1, .msg_control = c.buf, .msg_controllen = sizeof c.buf};
    struct cmsghdr *cm = CMSG_FIRSTHDR(&m);
    cm->cmsg_level = SOL_SOCKET;
    cm->cmsg_type = SCM_RIGHTS;
    cm->cmsg_len = CMSG_LEN(sizeof tty);
    memcpy(CMSG_DATA(cm), tty, sizeof tty);
    ssize_t n = sendmsg(fd, &m, MSG_NOSIGNAL);
    for (size_t at = n > 0 ? (size_t)n : sizeof *h; n > 0 && at < sizeof *h; at += (size_t)n)
        n = send(fd, (const char *)h + at, sizeof *h - at, MSG_NOSIGNAL);
    return n > 0;
}

int client_run(int fd, const Hello *h)
{
    struct termios tio;
    if (fd < 0 || tcgetattr(STDIN_FILENO, &tio) != 0) {
        fprintf(stderr, "dcos: the session does not answer: %s\n", strerror(errno));
        return 1;
    }
    /* The signals come only while waiting, so none is missed. */
    static const int losses[] = {SIGHUP, SIGTERM, SIGINT, SIGQUIT};
    sigset_t block, old;
    sigemptyset(&block);
    sigaddset(&block, SIGWINCH);
    struct sigaction sa = {.sa_handler = on_lost};
    for (int i = 0; i < LEN(losses); i++) {
        sigaddset(&block, losses[i]);
        sigaction(losses[i], &sa, NULL);
    }
    sa.sa_handler = on_winch;
    sigaction(SIGWINCH, &sa, NULL);
    signal(SIGTSTP, SIG_IGN);
    sigprocmask(SIG_BLOCK, &block, &old);

    char what = 0;
    bool told = false, taken = false;
    uint64_t end = 0;
    if (send_hello(fd, h))
        for (;;) {
            if (resized) {
                resized = 0;
                session_say(fd, SAY_RESIZED);
            }
            if (lost && !told) {
                told = true;
                end = now_ms() + 2000;
                session_say(fd, SAY_LOST);
            }
            uint64_t t = now_ms();
            if (told && t >= end)
                break;
            struct timespec left = {(time_t)((end - t) / 1000), (long)((end - t) % 1000) * 1000000};
            struct pollfd p = {fd, POLLIN, 0};
            if (ppoll(&p, 1, told ? &left : NULL, &old) <= 0)
                continue;
            ssize_t n = recv(fd, &what, 1, 0);
            if (n < 0 && errno == EINTR)
                continue;
            if (n > 0 && what == SAY_TAKEN) {
                taken = true;
                continue;
            }
            if (n <= 0)
                what = 0;
            break;
        }
    if (!what && !taken && !told) {
        sigprocmask(SIG_SETMASK, &old, NULL);
        close(fd);
        return -1;
    }
    tcsetattr(STDIN_FILENO, TCSANOW, &tio);
    switch (what) {
    case SAY_ENDED: return 0;
    case SAY_DETACHED: puts("[detached: dcos comes back to it]"); return 0;
    case SAY_MOVED: puts("[dcos was opened in another terminal]"); return 0;
    case SAY_REFUSED: fputs("dcos: the session cannot use this terminal. Try dcos --new\n", stderr); return 1;
    case SAY_OTHER_VERSION:
        fputs("dcos: the session is of another version of dcos. End it, or use dcos --new\n", stderr);
        return 1;
    }
    term_reset_screen(STDOUT_FILENO); /* nobody else did */
    fputs(told ? "[the session goes on: dcos comes back to it]\n" : "dcos: the session ended unexpectedly\n", stderr);
    return told ? 0 : 1;
}

/* ---- the session ------------------------------------------------------- */

void session_say(int fd, char what)
{
    ssize_t r = send(fd, &what, 1, MSG_NOSIGNAL | MSG_DONTWAIT);
    (void)r;
}

int session_accept(int listener, Hello *h, int tty[2])
{
    int fd = accept4(listener, NULL, NULL, SOCK_CLOEXEC);
    struct ucred who;
    socklen_t len = sizeof who;
    tty[0] = tty[1] = -1;
    if (fd < 0)
        return -1;
    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &who, &len) != 0 || who.uid != getuid()) {
        close(fd);
        return -1;
    }
    struct timeval wait = {1, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
    union { char buf[CMSG_SPACE(2 * sizeof(int))]; struct cmsghdr align; } c;
    size_t got = 0;
    while (got < sizeof *h) {
        struct iovec io = {(char *)h + got, sizeof *h - got};
        struct msghdr m = {.msg_iov = &io, .msg_iovlen = 1, .msg_control = c.buf, .msg_controllen = sizeof c.buf};
        ssize_t n = recvmsg(fd, &m, MSG_CMSG_CLOEXEC);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        for (struct cmsghdr *cm = CMSG_FIRSTHDR(&m); cm; cm = CMSG_NXTHDR(&m, cm))
            if (cm->cmsg_level == SOL_SOCKET && cm->cmsg_type == SCM_RIGHTS && tty[0] < 0
                && cm->cmsg_len == CMSG_LEN(2 * sizeof(int)))
                memcpy(tty, CMSG_DATA(cm), 2 * sizeof(int));
        got += (size_t)n;
        if (got >= sizeof h->magic && h->magic != MAGIC)
            break; /* the rest may be of another size */
    }
    bool other = got >= sizeof h->magic && h->magic != MAGIC;
    if (other || got < sizeof *h || tty[0] < 0) {
        if (other)
            session_say(fd, SAY_OTHER_VERSION);
        for (int i = 0; i < 2; i++)
            if (tty[i] >= 0)
                close(tty[i]);
        close(fd);
        return -1;
    }
    h->dir[sizeof h->dir - 1] = h->theme[sizeof h->theme - 1] = h->prefix[sizeof h->prefix - 1] = 0;
    h->layout[sizeof h->layout - 1] = 0;
    for (int i = 0; i < ENV_KEPT; i++)
        h->env[i][sizeof h->env[i] - 1] = 0;
    return fd;
}
