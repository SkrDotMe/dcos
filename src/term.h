/* term.h - raw terminal: input decoding, mouse, start-up and shutdown */
#ifndef DCOS_TERM_H
#define DCOS_TERM_H

#include "state.h"
#include "util.h"

enum { MOD_SHIFT = 1, MOD_ALT = 2, MOD_CTRL = 4 };

enum { /* keys without a character live above the Unicode range */
    K_ENTER = 0x110000, K_TAB, K_BACKSPACE, K_ESC, K_UP, K_DOWN, K_LEFT, K_RIGHT,
    K_HOME, K_END, K_PGUP, K_PGDN, K_INS, K_DEL,
    K_F1, K_F2, K_F3, K_F4, K_F5, K_F6, K_F7, K_F8, K_F9, K_F10, K_F11, K_F12
};

typedef enum { EV_NONE, EV_KEY, EV_MOUSE, EV_PASTE, EV_RESIZE, EV_CELL, EV_GONE, EV_QUIT } EventType;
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

/* Signals. A background process does not end when a terminal does. */
bool term_init(bool background);
/* Asks the terminal whether it has all the colors, before it is taken into use. */
bool term_all_colors(void);
/* The same about pictures: can it show one from the shared memory? Tells the pixels of a cell. */
bool term_pictures(int *cell_w, int *cell_h);
/* Is it worth asking? Not over ssh, where there is no shared memory, nor from those that would
 * take the question for something else. */
bool term_may_show_pictures(void);
/* Asks for the pixels of a cell again, because the letters may be of another size now. When the
 * answer comes, there is an EV_CELL with them in x and y. */
void term_ask_cell(void);
/* Takes a terminal into use, and gives it back as it was. In between there may be
 * none: then nothing is read and what is written is thrown away. */
bool term_attach(int from, int to, bool mouse);
void term_detach(void);
bool term_attached(void);
bool term_pending(void); /* the terminal has not taken everything yet */
void term_resized(void);
void term_reset_screen(int fd);
void term_size(int *w, int *h);
void term_write(const char *s, size_t n);
/* Waits up to timeout ms (-1 = forever). Returns false if nothing happened, and
 * true with EV_NONE when a watched file was read or a child process ended. */
bool term_poll(Event *ev, int timeout);
void term_mouse(bool on); /* off: the terminal has it for a while */
enum { CLIPBOARD_MAX = 74994 }; /* the limit xterm puts on one sequence */
void term_set_clipboard(const char *s, size_t n); /* OSC 52 */

/* While fd is watched, term_poll calls ready(ctx) when it can be read (or has
 * closed) and then returns true with an EV_NONE event. */
bool term_watch(int fd, void (*ready)(void *ctx), void *ctx);
void term_unwatch(int fd);

/* The terminal to another version of dcos, as it is. */
void term_save(State *s);
bool term_load(const Field *f);  /* false if the field is not about the terminal */
void term_inherit(bool yes);     /* may the program that comes in the place of this one use it? */
void term_go_on(void);           /* after term_init */

#endif
