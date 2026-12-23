/* session.h - dcos in two parts. The session has the files and the programs and
 * goes on when nobody looks. The client lends it a terminal: it sends the open
 * files of the terminal through a socket, waits, and tidies up in the end. */
#ifndef DCOS_SESSION_H
#define DCOS_SESSION_H

#include "util.h"

enum { ENV_KEPT = 5 };

typedef struct {
    uint32_t magic;       /* changes when this does */
    int bits, mouse, ascii, check;
    char dir[PATH_SIZE];  /* a folder to go to, or "" */
    char theme[24], prefix[16];
    char layout[64];      /* a layout to open, or "" */
    char env[ENV_KEPT][600]; /* NAME=value: what is new in the new terminal */
} Hello;

/* What the session tells to the client, one letter. */
enum { SAY_TAKEN = 'T', SAY_DETACHED = 'D', SAY_MOVED = 'M', SAY_ENDED = 'Q', SAY_REFUSED = 'E',
       SAY_OTHER_VERSION = 'V' };
/* And the client to the session. */
enum { SAY_RESIZED = 'w', SAY_LOST = 'l' };

/* Finds the session of the user. Gives a connection to it, or -1; then *listener
 * is the socket for a new one, or -1 too if there cannot be one, and why tells
 * the reason. */
int session_find(int *listener, char *why, size_t size);
int session_connect(void);
void session_remove(void); /* the socket, before the listener is closed */

void hello_init(Hello *h);
/* Lends the terminal until the session gives it back. Returns the exit code, or
 * -1 if the session ended before it took the terminal: then try again. */
int client_run(int connection, const Hello *h);

/* In the session: takes a client that is waiting. Gives the connection and the
 * input and output of its terminal, or -1. */
int session_accept(int listener, Hello *h, int tty[2]);
void session_say(int connection, char what);

#endif
