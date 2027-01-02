#include "session.h"

#include <dirent.h>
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
#define ORDER_MAGIC 0x64630402u

enum { ORDER_MAX = 60000 };
typedef struct { uint32_t magic, size; } OrderHead;

static struct sockaddr_un address;
char session_name[SESSION_NAME];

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

static bool good_name(const char *s)
{
    size_t n = strspn(s, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_");
    return n && n < SESSION_NAME && !s[n] && *s != '-';
}

bool session_choose(const char *name)
{
    if (!good_name(name))
        return false;
    snprintf(session_name, sizeof session_name, "%s", strcmp(name, "default") ? name : "");
    return true;
}

const char *session_called(void) { return session_name[0] ? session_name : "default"; }

static bool find_address(struct sockaddr_un *to, const char *name, char *why, size_t size)
{
    char dir[90];
    if (!find_dir(dir, sizeof dir, why, size))
        return false;
    memset(to, 0, sizeof *to);
    to->sun_family = AF_UNIX;
    if (fmt(to->sun_path, sizeof to->sun_path, "%s/session%s%s", dir, *name ? "." : "", name))
        return true;
    fmt(why, size, "the path is too long");
    return false;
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
    char dir[90], lock[108];
    const char *path = address.sun_path;
    *listener = -1;
    if (!find_address(&address, session_name, why, size) || !find_dir(dir, sizeof dir, why, size))
        return -1;
    fmt(lock, sizeof lock, "%s/lock", dir);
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

bool session_go_on(void)
{
    char why[300];
    return find_address(&address, session_name, why, sizeof why);
}

static int by_name(const void *a, const void *b) { return strcmp(a, b); }

static int connect_to(const char *name)
{
    struct sockaddr_un to;
    char why[300];
    int fd = find_address(&to, name, why, sizeof why) ? socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0) : -1;
    if (fd >= 0 && connect(fd, (struct sockaddr *)&to, sizeof to) != 0 && errno != EAGAIN) { /* EAGAIN: it is busy */
        close(fd);
        fd = -1;
    }
    return fd;
}

int session_list(char (**names)[SESSION_NAME])
{
    char dir[90], why[300];
    int n = 0;
    *names = NULL;
    DIR *d = find_dir(dir, sizeof dir, why, sizeof why) ? opendir(dir) : NULL;
    for (struct dirent *e; d && (e = readdir(d));) {
        const char *name = e->d_name + 7;
        if (strncmp(e->d_name, "session", 7) != 0 || (*name && (*name != '.' || !good_name(++name))))
            continue;
        int fd = connect_to(name);
        if (fd < 0) /* it ended badly, and only its socket is left */
            continue;
        close(fd);
        *names = xrealloc(*names, (size_t)(n + 1) * sizeof **names);
        snprintf((*names)[n++], SESSION_NAME, "%s", name);
    }
    if (d)
        closedir(d);
    if (n)
        qsort(*names, (size_t)n, sizeof **names, by_name);
    return n;
}

int session_ask(const char *name, const char *order)
{
    char s[64] = {0};
    size_t n = sizeof(OrderHead);
    int fd = connect_to(name);
    if (fd < 0)
        return -1;
    n += (size_t)snprintf(s + n, sizeof s - n, "/%c%s", 0, order) + 1;
    OrderHead head = {ORDER_MAGIC, (uint32_t)(n - sizeof head)};
    memcpy(s, &head, sizeof head);
    if (send(fd, s, n, MSG_NOSIGNAL) != (ssize_t)n) {
        close(fd);
        return -1;
    }
    return fd;
}

void hello_init(Hello *h)
{
    static const char *const kept[ENV_KEPT] = {"SSH_AUTH_SOCK", "SSH_CONNECTION", "SSH_TTY", "DISPLAY",
                                               "WAYLAND_DISPLAY"};
    memset(h, 0, sizeof *h);
    h->magic = MAGIC;
    h->switches = 1;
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
    struct sigaction sa = {.sa_handler = on_lost}, was[LEN(losses)], was_winch, was_stop;
    for (int i = 0; i < LEN(losses); i++) {
        sigaddset(&block, losses[i]);
        sigaction(losses[i], &sa, &was[i]);
    }
    sa.sa_handler = on_winch;
    sigaction(SIGWINCH, &sa, &was_winch);
    sa.sa_handler = SIG_IGN;
    sigaction(SIGTSTP, &sa, &was_stop);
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
    if (what == SAY_SWITCH) {
        char name[SESSION_NAME] = "";
        size_t got = 0;
        for (ssize_t n; got < sizeof name - 1 && ((n = recv(fd, name + got, sizeof name - 1 - got, 0)) > 0 || (n < 0 && errno == EINTR));)
            got += n > 0 ? (size_t)n : 0;
        close(fd);
        /* Another dcos comes to the place of this one, and begins as this did. */
        for (int i = 0; i < LEN(losses); i++)
            sigaction(losses[i], &was[i], NULL);
        sigaction(SIGWINCH, &was_winch, NULL);
        sigaction(SIGTSTP, &was_stop, NULL);
        sigprocmask(SIG_SETMASK, &old, NULL);
        if (session_choose(name))
            return CLIENT_SWITCH;
        what = 0;
    }
    switch (what) {
    case SAY_ENDED: return 0;
    case SAY_DETACHED: printf("[detached: dcos%s%s comes back to it]\n", session_name[0] ? " -s " : "", session_name); return 0;
    case SAY_MOVED: puts("[dcos was opened in another terminal]"); return 0;
    case SAY_REFUSED: fputs("dcos: the session cannot use this terminal. Try dcos --temp\n", stderr); return 1;
    case SAY_OTHER_VERSION:
        fputs("dcos: the session is of another version of dcos. End it, or use dcos --temp\n", stderr);
        return 1;
    }
    term_reset_screen(STDOUT_FILENO); /* nobody else did */
    if (told)
        fprintf(stderr, "[the session goes on: dcos%s%s comes back to it]\n", session_name[0] ? " -s " : "", session_name);
    else
        fputs("dcos: the session ended unexpectedly\n", stderr);
    return told ? 0 : 1;
}

static bool send_all(int fd, const char *s, size_t n)
{
    while (n) {
        ssize_t r = send(fd, s, n, MSG_NOSIGNAL);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            return false;
        s += r;
        n -= (size_t)r;
    }
    return true;
}

char order_ask(int n, char *const *arg, char **answer, size_t *len)
{
    char cwd[PATH_SIZE], why[300], *all = NULL;
    size_t got = 0, room = 0;
    if (!getcwd(cwd, sizeof cwd)) {
        fprintf(stderr, "dcos: this folder: %s\n", strerror(errno));
        return 0;
    }
    if (!find_address(&address, session_name, why, sizeof why)) {
        fprintf(stderr, "dcos: %s\n", why);
        return 0;
    }
    int fd = session_connect();
    if (fd < 0) {
        fprintf(stderr, "dcos: no session%s%s is running\n", session_name[0] ? " " : "", session_name);
        return 0;
    }
    size_t size = strlen(cwd) + 1;
    for (int i = 0; i < n; i++)
        size += strlen(arg[i]) + 1;
    if (size > ORDER_MAX) {
        fputs("dcos: that is too long\n", stderr);
        close(fd);
        return 0;
    }
    OrderHead head = {ORDER_MAGIC, (uint32_t)size};
    char *s = xmalloc(sizeof head + size), *to = s + sizeof head;
    memcpy(s, &head, sizeof head);
    to = stpcpy(to, cwd) + 1;
    for (int i = 0; i < n; i++)
        to = stpcpy(to, arg[i]) + 1;
    bool stream = strcmp(arg[0], "events") == 0; /* printed as it comes */
    bool any_time = stream || strcmp(arg[0], "wait") == 0 || strcmp(arg[0], "ask") == 0;
    struct timeval wait = {any_time ? 0 : 10, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof wait);
    send_all(fd, s, sizeof head + size);
    free(s);
    for (;;) { /* all of it first: the session does not wait for a slow reader */
        if (room - got < 65536)
            all = xrealloc(all, room = room * 2 + 131072);
        ssize_t r = recv(fd, all + got, room - got - 1, 0);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            break;
        got += (size_t)r;
        if (stream && all[0] == ORDER_DONE) {
            size_t from = got == (size_t)r; /* the first letter tells how it went */
            if (fwrite(all + got - (size_t)r + from, 1, (size_t)r - from, stdout) != (size_t)r - from || fflush(stdout) != 0)
                break;
            got = 1;
        }
    }
    close(fd);
    all[got] = 0;
    char how = got ? all[0] : 0;
    if (!how || how == SAY_OTHER_VERSION) {
        fputs(how ? "dcos: the session is of another version of dcos\n" : "dcos: the session does not answer. It may be of an older version\n", stderr);
        free(all);
        return 0;
    }
    memmove(all, all + 1, got);
    *answer = all;
    if (len)
        *len = got - 1;
    return how;
}

/* What is to be copied, when it is not in the command but comes through a pipe. */
static char *read_input(void)
{
    char *s = xmalloc(ORDER_MAX + 1);
    size_t n = 0;
    for (ssize_t r; n < ORDER_MAX && ((r = read(STDIN_FILENO, s + n, ORDER_MAX - n)) > 0 || (r < 0 && errno == EINTR));)
        n += r > 0 ? (size_t)r : 0;
    s[n] = 0;
    return s;
}

int order_give(int n, char *const *arg)
{
    if (n == 1 && strcmp(arg[0], "copy") == 0 && !isatty(STDIN_FILENO)) {
        char *s = read_input();
        int code = order_give(2, (char *const[]){arg[0], s});
        free(s);
        return code;
    }
    /* Which program asks: its place on the panel, and what "me" means. */
    static const char *const of_tab[] = {"show", "send", "keys", "read", "wait", "name", "group", "close", "zoom"};
    const char *own = getenv("DCOS_PANE");
    char me[32], who[24], **to = xcalloc((size_t)n + 2, sizeof *to), *text = NULL;
    size_t len = 0;
    int k = 0;
    snprintf(who, sizeof who, "%d", own ? atoi(own) : 0);
    snprintf(me, sizeof me, "me:%s", who);
    for (int i = 0; i < n; i++) {
        bool mine = false;
        for (int j = 0; j < LEN(of_tab) && i == 1 && own; j++)
            mine |= strcmp(arg[0], of_tab[j]) == 0 && strcmp(arg[1], "me") == 0;
        to[k++] = mine ? me : arg[i];
        if (!i && (strcmp(arg[0], "panel") == 0 || strcmp(arg[0], "ask") == 0))
            to[k++] = who;
    }
    char how = order_ask(k, to, &text, &len);
    free(to);
    int code = how == ORDER_CODE ? atoi(text) : how == ORDER_WRONG ? 2 : how == ORDER_DONE ? 0 : 1;
    if (how == ORDER_DONE) {
        fwrite(text, 1, len, stdout);
        code = fflush(stdout) == 0 ? 0 : 1;
    } else if (how && how != ORDER_CODE) {
        fprintf(stderr, "dcos: %s\n", text);
    }
    free(text);
    return code;
}

/* ---- the session ------------------------------------------------------- */

/* Its beginning has been read already. */
static bool read_order(int fd, const char *had, size_t got, Order *o)
{
    OrderHead head;
    memcpy(&head, had, sizeof head);
    got -= sizeof head;
    if (!head.size || head.size > ORDER_MAX || got > head.size)
        return false;
    o->text = xmalloc(head.size);
    memcpy(o->text, had + sizeof head, got);
    while (got < head.size) {
        ssize_t n = recv(fd, o->text + got, head.size - got, 0);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        got += (size_t)n;
    }
    if (got == head.size && !o->text[got - 1]) {
        for (size_t at = 0; at < got; at += strlen(o->text + at) + 1) {
            o->arg = xrealloc(o->arg, (size_t)(o->n + 2) * sizeof *o->arg);
            o->arg[o->n++] = o->text + at;
            o->arg[o->n] = NULL;
        }
        return true;
    }
    free(o->text);
    o->text = NULL;
    return false;
}

void order_free(Order *o)
{
    free(o->text);
    free(o->arg);
    *o = (Order){0};
}

void order_answer(int fd, Order *o, char how, const char *text)
{
    struct timeval wait = {1, 0};
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &wait, sizeof wait);
    if (send_all(fd, &how, 1))
        send_all(fd, text, strlen(text));
    close(fd);
    order_free(o);
}

void session_say(int fd, char what)
{
    ssize_t r = send(fd, &what, 1, MSG_NOSIGNAL | MSG_DONTWAIT);
    (void)r;
}

void session_switch(int fd, const char *name)
{
    char s[SESSION_NAME + 1];
    int n = snprintf(s, sizeof s, "%c%s", SAY_SWITCH, name);
    ssize_t r = send(fd, s, (size_t)n, MSG_NOSIGNAL | MSG_DONTWAIT);
    (void)r;
}

int session_accept(int listener, Hello *h, int tty[2], Order *order)
{
    int fd = accept4(listener, NULL, NULL, SOCK_CLOEXEC);
    struct ucred who;
    socklen_t len = sizeof who;
    tty[0] = tty[1] = -1;
    *order = (Order){0};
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
        if (got >= sizeof h->magic && h->magic != MAGIC && (h->magic != ORDER_MAGIC || got >= sizeof(OrderHead)))
            break; /* the rest may be of another size */
    }
    if (got >= sizeof(OrderHead) && h->magic == ORDER_MAGIC) {
        for (int i = 0; i < 2; i++)
            if (tty[i] >= 0)
                close(tty[i]);
        if (read_order(fd, (const char *)h, got, order))
            return fd;
        close(fd);
        return -1;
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
