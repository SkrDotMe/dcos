/* picture.h - real pictures in a program, such as the video of mpv (--experimental-graphics).
 *
 * A program sends them with the graphics protocol of kitty. They do not go through to the
 * terminal: dcos takes the picture, and the screen shows the parts of it that are not under
 * something else. A picture is a file in the shared memory, so that it is never copied when it
 * goes from the program to the terminal: only its name does.
 *
 * Experimental: a program has one picture at a time, which is enough for a video. */
#ifndef DCOS_PICTURE_H
#define DCOS_PICTURE_H

#include "vt.h"

enum { PIC_NAME = 48 };

typedef struct Picture {
    int fd;
    char name[PIC_NAME]; /* in the shared memory, or "": it has been given away */
    size_t size;         /* of the file */
    int format, w, h;    /* 24, 32 or 100, which is PNG; pixels */
    bool packed;         /* with zlib */
    uint32_t id;         /* what the program calls it, or 0 */
    uint64_t serial;     /* no two pictures have the same */
    const void *owner;   /* the program */
    bool shown, alt;     /* alt: it is on that screen */
    int x;
    int64_t line;        /* of the alternate screen, or else of all that was ever written */
    int cols, rows;      /* it is made to fill these, or 0: it has its own size */
    int from_x, from_y, from_w, from_h; /* the part of it that is used */
    struct { int cols, rows, cell_w, cell_h, x, y; } made; /* for this window, if it is for a whole one */
} Picture;

/* An order of a program, which is in v->str. True if the cursor has to go past a picture of
 * so many cells. */
bool pic_order(Vt *v, int *cols, int *rows);
void pic_drop(Vt *v);
/* The window has another size. mpv makes no new picture for it when it is paused, so the one that
 * is there is made larger or smaller. */
void pic_fit(Vt *v);
/* The cells that it takes. */
void pic_cells(const Picture *p, int cell_w, int cell_h, int *cols, int *rows);

/* Gives it to the terminal, which removes the file when it has read it. False if it cannot. */
bool pic_give(Picture *p, char name[PIC_NAME]);
/* Has the terminal still to read those that it has got? */
bool pic_busy(void);
void pic_forget(void); /* removes those that it did not read */
/* One pixel, for asking whether the terminal can do this at all. */
bool pic_try(char name[PIC_NAME]);
void pic_try_end(const char *name);

#endif
