/* session.h - dcos in two parts. The session has the files and the programs and
 * goes on when nobody looks. The client lends it a terminal: it sends the open
 * files of the terminal through a socket, waits, and tidies up in the end. */
#ifndef DCOS_SESSION_H
#define DCOS_SESSION_H

#include "util.h"

enum { ENV_KEPT = 5, SESSION_NAME = 24 };

/* The session that this process is about, or is. "" is the one without a name, which is
 * called default. */
extern char session_name[SESSION_NAME];
bool session_choose(const char *name); /* false: it cannot be called that */
const char *session_called(void);

typedef struct {
    uint32_t magic;       /* changes when this does */
    int bits, mouse, ascii, check;
    char dir[PATH_SIZE - 4]; /* a folder to go to, or "" */
    uint16_t cell_w, cell_h; /* pixels, if the terminal shows pictures. They were a part of dir */
    char theme[24], prefix[15];
    char switches;        /* the client can go to another session; it was a part of the prefix */
    char layout[64];      /* a layout to open, or "" */
    char env[ENV_KEPT][600]; /* NAME=value: what is new in the new terminal */
} Hello;

/* What the session tells to the client, one letter. */
enum { SAY_TAKEN = 'T', SAY_DETACHED = 'D', SAY_MOVED = 'M', SAY_ENDED = 'Q', SAY_REFUSED = 'E',
       SAY_OTHER_VERSION = 'V', SAY_SWITCH = 'S' /* and the name of another session */ };
/* And the client to the session. */
enum { SAY_RESIZED = 'w', SAY_LOST = 'l' };

/* Finds the session of the user. Gives a connection to it, or -1; then *listener
 * is the socket for a new one, or -1 too if there cannot be one, and why tells
 * the reason. */
int session_find(int *listener, char *why, size_t size);
int session_connect(void);
void session_remove(void); /* the socket, before the listener is closed */

/* In the program that has come in the place of the session: where its socket is. */
bool session_go_on(void);

/* An order from a command line: dcos --do. arg[0] is the folder it was given in. */
typedef struct { char *text, **arg; int n; } Order;
enum { ORDER_DONE = '+', ORDER_FAILED = '-', ORDER_WRONG = '?',
       ORDER_CODE = '=' /* the exit code is in the text */ };
/* Gives an order to the session and waits for the answer. Returns how it went, one of those
 * above, and its text, for free(). 0: no answer, which has been told to the user. */
char order_ask(int n, char *const *arg, char **answer, size_t *len);
/* The same, but prints the answer and returns the exit code. */
int order_give(int n, char *const *arg);

void hello_init(Hello *h);
/* Lends the terminal until the session gives it back. Returns the exit code, or
 * -1 if the session ended before it took the terminal: then try again. */
int client_run(int connection, const Hello *h);
enum { CLIENT_SWITCH = -2 }; /* what it returns when session_name is now another one, to go to */

/* Names of the sessions that are running, the one without a name first. Free it. */
int session_list(char (**names)[SESSION_NAME]);
/* Gives another session a one-word order without waiting. The answer is read from what it
 * returns, or -1. */
int session_ask(const char *name, const char *order);

/* In the session: takes a client that is waiting. Gives the connection and the
 * input and output of its terminal, or -1. If it has an order instead, the order has
 * arguments, and wants an answer. */
int session_accept(int listener, Hello *h, int tty[2], Order *order);
void order_free(Order *order);
void order_answer(int connection, Order *order, char how, const char *text); /* and that was it */
void session_say(int connection, char what);
void session_switch(int connection, const char *name);

#endif
