/* screen.h - the picture of the whole window. It is drawn from the beginning
 * every time, and only the cells that differ are sent to the terminal. */
#ifndef DCOS_SCREEN_H
#define DCOS_SCREEN_H

#include "dckit.h"
#include "picture.h"
#include "vt.h"

typedef struct {
    uint32_t fg, bg; /* as in VCell */
    uint8_t attr;
} Style;

/* bits: 0 no colours, 4, 8 or 24. paint: use the background of the theme. */
void scr_theme(const struct dk_theme *t, int bits, bool paint);
void scr_ascii(bool on);
bool scr_ascii_only(void);
/* A style from the roles of dckit, DK_TEXT and so on. */
Style scr_style(int fg, int bg, int attr);
Style scr_selected(void);

void scr_size(int w, int h);
void scr_clear(void);
void scr_fill(int x, int y, int w, int h, Style s);
/* Text cut to w columns. Control characters show as dots. Returns the columns used. */
int scr_text(int x, int y, int w, Style s, const char *text);
/* The same, but it is the beginning that is cut. */
int scr_tail(int x, int y, int w, Style s, const char *text);
/* The same without the first columns of the text. */
int scr_from(int x, int y, int w, Style s, const char *text, int skip);
int scr_width(const char *text);
/* A window with a border, and one that is the border alone. */
void scr_frame(int x, int y, int w, int h, Style s);
void scr_box(int x, int y, int w, int h, const char *title);
void scr_vline(int x, int y, int h, Style s);
void scr_hline(int x, int y, int w, Style s);
/* A line that ends beside this place goes on into the line that is here, if there is one. */
enum { MEET_UP = 1, MEET_DOWN = 2, MEET_LEFT = 4, MEET_RIGHT = 8 }; /* from where it comes */
void scr_meet(int x, int y, int from);
/* Shows on a line of h rows which part of a list is seen, if it is not all. */
void scr_bar(int x, int y, int h, int total, int first, int page, Style s);
/* A cell of a program, with its colours fitted to the theme. */
void scr_cell(int x, int y, const VCell *c);
/* Shapes the ends of something that has a background of its own, such as a tab.
 * Its first and last cell become these characters. outside: the role beside it. */
void scr_ends(int x, int y, int w, uint32_t left, uint32_t right, int outside);
/* Moves what has been drawn towards the background. */
void scr_dim(int x, int y, int w, int h);
/* Moves the background towards a color. */
/* Cells that are chosen, or that have what was looked for. */
void scr_mark(int x, int y, int w, bool chosen);
void scr_tint(int x, int y, int w, int to);
bool scr_plain(void); /* there are no colors */
bool scr_fine(void);  /* there are so many that a panel differs from the background */
/* Gives text that has been drawn the accent colors of the theme, from one to the
 * other. at: the column under a gleam that moves over it, or a negative number. */
void scr_shine(int x, int y, int w, bool selected, double at);
/* A picture with its corner on cell x, y, of which w x h cells from left, top are seen. What is
 * drawn on it later covers it. The picture has to be there until scr_flush. */
void scr_picture(Picture *p, int x, int y, int left, int top, int w, int h);
void scr_picture_cell(int w, int h); /* pixels */
void scr_no_pictures(void);          /* the terminal forgets them */
int scr_picture_wait(void);          /* ms until scr_flush can give one that it could not, or -1 */
void scr_cursor(int x, int y, bool on);
void scr_no_cursor(int x, int y, int w, int h); /* something is over it there */
void scr_redraw(void); /* send everything the next time */
void scr_flush(void);

#endif
