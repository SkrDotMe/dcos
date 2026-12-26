#include "sound.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "apps.h"
#include "term.h"

enum { PATIENCE = 3000 }; /* milliseconds; a sound server that is stuck does not answer */

/* The default output is another one when headphones are plugged in, so it is always
 * asked by that name. wpctl belongs to PipeWire, and pactl knows PulseAudio too. */
static const char get[] =
    "wpctl get-volume @DEFAULT_AUDIO_SINK@ || {"
    " pactl get-sink-volume @DEFAULT_SINK@ && pactl get-sink-mute @DEFAULT_SINK@; }";
/* $1 is as 0.75, $2 as 75%, and $3 is there to take the mute away. */
static const char put[] =
    "wpctl set-volume @DEFAULT_AUDIO_SINK@ \"$1\" || pactl set-sink-volume @DEFAULT_SINK@ \"$2\";"
    "[ -z \"$3\" ] || wpctl set-mute @DEFAULT_AUDIO_SINK@ 0 || pactl set-sink-mute @DEFAULT_SINK@ 0";

static int volume = SOUND_ASKED;
static bool muted;
static int fd = -1;
static pid_t pid;
static uint64_t since;
static char answer[1024];
static size_t len;
static int want = -1; /* a volume to set when the program on its way has ended */
static bool unmute, setting;
static void (*tell)(void);
static pid_t *ended;
static int nended;

int sound_volume(bool *off)
{
    *off = muted;
    return volume;
}

void sound_reap(void)
{
    for (int i = 0; i < nended; i++)
        if (waitpid(ended[i], NULL, WNOHANG) != 0)
            ended[i--] = ended[--nended];
}

static void hang_up(void)
{
    term_unwatch(fd);
    close(fd);
    fd = -1;
    ended = xrealloc(ended, (size_t)(nended + 1) * sizeof *ended);
    ended[nended++] = pid;
}

void sound_stop(void)
{
    if (fd < 0)
        return;
    kill(-pid, SIGTERM); /* it has not been waited for, so the number is still its own */
    hang_up();
}

static void set(int to, bool off)
{
    if (to == volume && off == muted)
        return;
    volume = to;
    muted = off;
    tell();
}

/* "Volume: 0.70 [MUTED]" from wpctl. From pactl "Volume: front-left: 45875 /  70% /
 * -9.29 dB, front-right: ..." and "Mute: no"; the loudest channel is the volume. */
static void read_answer(void)
{
    int v = SOUND_UNKNOWN;
    const char *s = strstr(answer, "Volume: ");
    if (s && s[8] >= '0' && s[8] <= '9') {
        char *dot; /* not strtod, which follows the language */
        v = iclamp((int)strtol(s + 8, &dot, 10), 0, 9) * 100;
        if (*dot == '.' && dot[1] >= '0' && dot[1] <= '9')
            v += (dot[1] - '0') * 10 + (dot[2] >= '0' && dot[2] <= '9' ? dot[2] - '0' : 0);
    } else if (s) {
        for (const char *p = s; (p = strchr(p, '%')); p++) {
            const char *n = p;
            while (n > s && n[-1] >= '0' && n[-1] <= '9')
                n--;
            if (n < p)
                v = imax(v, iclamp(atoi(n), 0, 999));
        }
    }
    set(v, v >= 0 && (strstr(answer, "[MUTED]") || strstr(answer, "Mute: yes")));
}

static void start(void);

static void readable(void *ctx)
{
    (void)ctx;
    ssize_t n = read(fd, answer + len, sizeof answer - 1 - len);
    if (n < 0 && (errno == EAGAIN || errno == EINTR))
        return;
    if (n > 0 && (len += (size_t)n) < sizeof answer - 1)
        return;
    hang_up();
    answer[len] = 0;
    if (!setting && want < 0) /* otherwise it is older than what was set */
        read_answer();
    if (want >= 0)
        start();
}

/* Sets the volume that is wanted, or asks what it is. */
static void start(void)
{
    char part[16], cent[16];
    int p[2];
    bool on = unmute;
    snprintf(part, sizeof part, "%d.%02d", want / 100, want % 100);
    snprintf(cent, sizeof cent, "%d%%", want);
    setting = want >= 0;
    want = -1;
    unmute = false;
    len = 0;
    since = now_ms();
    if (pipe2(p, O_CLOEXEC) != 0)
        return;
    pid = fork();
    if (pid == 0) {
        int null = open("/dev/null", O_RDWR);
        setpgid(0, 0);
        dup2(null, 0);
        dup2(p[1], 1);
        dup2(null, 2);
        signal(SIGPIPE, SIG_DFL);
        signal(SIGTERM, SIG_DFL);
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        setenv("LC_ALL", "C", 1);
        if (setting)
            execl("/bin/sh", "sh", "-c", put, "sh", part, cent, on ? "on" : "", (char *)NULL);
        else
            execl("/bin/sh", "sh", "-c", get, (char *)NULL);
        _exit(127);
    }
    close(p[1]);
    if (pid < 0) {
        close(p[0]);
        return;
    }
    fd = p[0];
    if (fcntl(fd, F_SETFL, O_NONBLOCK) != 0 || !term_watch(fd, readable, NULL))
        sound_stop();
}

void sound_ask(void (*changed)(void))
{
    char where[PATH_SIZE];
    tell = changed;
    if (fd >= 0) {
        if (now_ms() - since < PATIENCE)
            return;
        sound_stop();
        want = -1;
        set(SOUND_UNKNOWN, false);
        return;
    }
    if (in_path("wpctl", where, sizeof where) || in_path("pactl", where, sizeof where))
        start();
    else
        set(SOUND_UNKNOWN, false);
}

bool sound_change(int step, void (*changed)(void))
{
    tell = changed;
    if (volume == SOUND_UNKNOWN)
        return false;
    if (volume == SOUND_ASKED)
        return true; /* in a moment */
    /* Never over 100, but what is there already stays. */
    int to = step > 0 ? imax(volume, imin(volume + step, 100)) : imax(volume + step, 0);
    if (to == volume && !(muted && step > 0))
        return true;
    want = to;
    unmute |= muted && step > 0;
    set(to, muted && step < 0);
    if (fd < 0)
        start();
    return true;
}
