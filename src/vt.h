/* vt.h - a terminal emulator without a screen: it reads what a program writes
 * (xterm control sequences, UTF-8) into a grid of cells with a history, and
 * turns keys and mouse clicks into the bytes the program expects. */
#ifndef DCOS_VT_H
#define DCOS_VT_H

#include "state.h"
#include "util.h"

/* Colours: VC_DEFAULT, VC_INDEX | 0..255, or 0xRRGGBB. */
enum { VC_DEFAULT = 0x1000000, VC_INDEX = 0x2000000 };
enum {
    VA_BOLD = 1, VA_UNDERLINE = 2, VA_REVERSE = 4, VA_DIM = 8, VA_HIDDEN = 16,
    VA_ITALIC = 32, VA_STRIKE = 64,
    VA_RIGHT = 128 /* right half of a wide character; ch is 0 */
};

typedef struct {
    uint32_t ch;
    uint32_t fg, bg;
    uint8_t attr;
} VCell;

typedef struct {
    VCell *c;
    int n;        /* cells */
    bool wrapped; /* the text goes on in the next line */
    uint16_t at;  /* the column where the prompt begins, if there is one */
    uint32_t prompt, output; /* the number of the command whose prompt, or first output, is here; or 0 */
} VLine;

/* A command of the shell, for a shell that tells (OSC 133). */
typedef struct {
    uint64_t began, took; /* milliseconds */
    int status;           /* -1 if the shell did not tell */
    enum { VT_ASKED, VT_RUNS, VT_DONE } state;
} VCommand;
enum { VT_COMMANDS = 256 }; /* that are remembered */

enum { VM_NONE, VM_CLICK = 1000, VM_DRAG = 1002, VM_MOVE = 1003 };

typedef struct Vt {
    int cols, rows;
    VLine *main, *alt, *lines; /* lines: the screen that is shown */
    bool on_alt, had_alt;      /* had_alt: it has been a full-screen program */
    int x, y;
    bool wrapnext;             /* the last column is written: the next letter wraps */
    VCell pen;
    int top, bot;              /* scrolling region */
    bool origin, autowrap, insert, newline_mode, app_cursor, show_cursor, paste_mode;
    int mouse;                 /* VM_* */
    bool mouse_sgr, focus_events;
    uint8_t *tabs;
    int charset[2], gl;        /* 'B' ASCII or '0' line drawing */
    struct { int x, y, charset[2], gl; VCell pen; bool origin, wrapnext; } saved[2];
    uint32_t last;             /* for REP */

    /* history of the main screen, oldest first in a ring */
    VLine *hist;
    int hmax, hn, hfirst;
    uint64_t pushed;           /* lines that ever went into the history */

    /* parser */
    int state;
    int p[32], np;
    uint32_t colon;            /* bit i: parameter i came after ':' */
    char priv, inter;
    char *str;                 /* OSC text */
    bool asks;                 /* a DCS is coming, which may be a question */
    size_t slen, scap;
    bool order;                /* an APC is coming, which may be about a picture */
    uint32_t cp;
    int need;                  /* UTF-8 bytes still to come */

    char title[256];
    bool title_changed, bell, cleared;
    bool prompt_told;          /* OSC 133;D: the shell told how a command ended */
    int prompt_status;
    uint32_t prompts;          /* the number of the last prompt */
    bool tells_prompt;         /* OSC 133;A is used, and D does not stand for it */
    VCommand commands[VT_COMMANDS];
    char cwd[1024];            /* from OSC 7, "" if the shell does not tell */

    /* Pictures, see picture.h. cell_w and cell_h are the pixels of a cell, or 0: then there are
     * none, and what is said of them is skipped. */
    int cell_w, cell_h;
    int full;                  /* it asked for the full screen: 1, or to leave it: -1. 0: nothing new */
    struct Picture *picture;   /* or NULL */
    struct PicParts *parts;    /* one that has not come as a whole */

    /* answers to the program (reports) */
    void (*reply)(void *ctx, const char *s, size_t n);
    /* OSC 52: the program puts text on the clipboard */
    void (*clipboard)(void *ctx, const char *s, size_t n);
    void *ctx;
} Vt;

Vt *vt_new(int cols, int rows, int history);
void vt_free(Vt *v);
void vt_write(Vt *v, const char *s, size_t n);
void vt_resize(Vt *v, int cols, int rows);
void vt_reset(Vt *v);
/* Line y of the screen; negative y reaches back into the history (main screen). */
const VLine *vt_line(const Vt *v, int y);
int vt_history(const Vt *v); /* lines above the screen */
void vt_clear_history(Vt *v);
/* NULL if it is not remembered any more. */
const VCommand *vt_command(const Vt *v, uint32_t id);
/* The line with the prompt of a command, or with the beginning of its output. */
bool vt_find(const Vt *v, uint32_t id, bool output, int *y);
/* Adds a finished line above the screen, as if it had scrolled off. */
void vt_push_history(Vt *v, const VCell *c, int n, bool wrapped);

/* Bytes for a key (see term.h), or 0 if the key has none. */
int vt_key(const Vt *v, int key, int mods, char out[32]);
/* Bytes for a mouse event on cell x, y, or 0 if the program does not want it.
 * act and btn as in term.h; wheel -1 up, +1 down. */
int vt_mouse(const Vt *v, int act, int btn, int wheel, int mods, int x, int y, char out[32]);
/* Text pasted into the program, in brackets if it asked for them. */
char *vt_paste(const Vt *v, const char *s, size_t n, size_t *len);

/* All of it for another version of dcos, and back again: each field that begins with "vt." is
 * given to vt_load, and in the end vt_loaded tells whether it is a whole one. */
void vt_save(const Vt *v, State *s);
typedef struct { Vt *vt; int cols, rows, main, alt, p, command; } VtLoad; /* all 0 in the beginning */
bool vt_load(VtLoad *to, const Field *f);
bool vt_loaded(VtLoad *to);

/* Columns a code point takes in the terminal: 0, 1 or 2. */
int vt_width(uint32_t cp);
/* RGB of colour 0-255 of a palette. */
uint32_t vt_palette(int i);
/* What programs are told when they ask for the default colours (OSC 10, 11).
 * Without known colours the question is left unanswered. */
void vt_defaults(bool known, uint32_t fg, uint32_t bg);
void vt_colors(int bits); /* what can be shown really: told to a program that asks */

#endif
