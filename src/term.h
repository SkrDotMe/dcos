/* term.h - raw terminal: input decoding, mouse, start-up and shutdown */
#ifndef DCOS_TERM_H
#define DCOS_TERM_H

#include "util.h"

enum { MOD_SHIFT = 1, MOD_ALT = 2, MOD_CTRL = 4 };

enum { /* keys without a character live above the Unicode range */
    K_ENTER = 0x110000, K_TAB, K_BACKSPACE, K_ESC, K_UP, K_DOWN, K_LEFT, K_RIGHT,
    K_HOME, K_END, K_PGUP, K_PGDN, K_INS, K_DEL,
    K_F1, K_F2, K_F3, K_F4, K_F5, K_F6, K_F7, K_F8, K_F9, K_F10, K_F11, K_F12
};

typedef enum { EV_NONE, EV_KEY, EV_MOUSE, EV_PASTE, EV_RESIZE, EV_QUIT } EventType;
typedef enum { MA_DOWN, MA_UP, MA_MOVE, MA_WHEEL } MouseAction;

typedef struct Event {
    EventType type;
    int key, mods;     /* EV_KEY; Ctrl+letter is the lower-case letter + MOD_CTRL */
    int x, y;          /* EV_MOUSE: cell under the pointer */
    MouseAction act;
    int btn;           /* 1 left, 2 middle, 3 right, 0 none; held button on MA_MOVE */
    int wheel;         /* -1 up, +1 down */
    int clicks;        /* 2 on the second press of a double click */
    const char *text;  /* EV_PASTE: valid until the next term_poll */
    size_t len;
} Event;

void term_mouse(bool on); /* before term_init */
bool term_init(void);
void term_shutdown(void);
void term_size(int *w, int *h);
void term_write(const char *s, size_t n);
/* Waits up to timeout ms (-1 = forever). Returns false if nothing happened, and
 * true with EV_NONE when a watched file was read or a child process ended. */
bool term_poll(Event *ev, int timeout);
void term_set_clipboard(const char *s, size_t n); /* OSC 52 */

/* While fd is watched, term_poll calls ready(ctx) when it can be read (or has
 * closed) and then returns true with an EV_NONE event. */
bool term_watch(int fd, void (*ready)(void *ctx), void *ctx);
void term_unwatch(int fd);

#endif
