/* icons.h - pictures for files, programs and actions, from the private characters
 * of a Nerd Font, version 3.2 or newer. All of them are one column wide. */
#ifndef DCOS_ICONS_H
#define DCOS_ICONS_H

#include "files.h"

#define I_SHELL       "\uf120" /* fa-terminal */
#define I_WINDOW      "\uf2d0" /* fa-window_maximize */
#define I_VIEW        "\uf06e" /* fa-eye */
#define I_CLOSE       "\uf00d" /* fa-times */
#define I_CHECK       "\uf00c" /* fa-check */
#define I_GOOD        "\uf058" /* fa-check_circle */
#define I_BAD         "\uf057" /* fa-times_circle */
#define I_INFO        "\uf05a" /* fa-info_circle */
#define I_WARN        "\uf071" /* fa-exclamation_triangle */
#define I_ASK         "\uf059" /* fa-question_circle */
#define I_BELL        "\uf0f3" /* fa-bell */
#define I_QUIET       "\uf186" /* fa-moon_o */
#define I_ENDED       "\uf011" /* fa-power_off */
#define I_BRANCH      "\ue0a0" /* pl-branch */
#define I_EDIT        "\uf040" /* fa-pencil */
#define I_PLUS        "\uf067" /* fa-plus */
#define I_UNKNOWN     "\uf128" /* fa-question */
#define I_LINK        "\uf0c1" /* fa-link */
#define I_CPU         "\uf2db" /* fa-microchip */
#define I_MEMORY      "\uefc5" /* fa-memory */
#define I_DISK        "\uf0a0" /* fa-hdd_o */
#define I_CLOCK       "\uf017" /* fa-clock_o */
#define I_BOLT        "\uf0e7" /* fa-bolt */
#define I_SONG        "\uf001" /* fa-music */
#define I_SEARCH      "\uf002" /* fa-search */
#define I_FILTER      "\uf0b0" /* fa-filter */
#define I_HOME        "\uf015" /* fa-home */
#define I_FOLDER      "\uf07b" /* fa-folder */
#define I_OPENED      "\uf07c" /* fa-folder_open */
#define I_FILE        "\uf15b" /* fa-file */
#define I_FILES       "\uf03a" /* fa-list */
#define I_UP          "\uf062" /* fa-arrow_up */
#define I_LEFT        "\uf060" /* fa-arrow_left */
#define I_RIGHT       "\uf061" /* fa-arrow_right */
#define I_BOOKMARK    "\uf02e" /* fa-bookmark */
#define I_HISTORY     "\uf1da" /* fa-history */
#define I_MODULE      "\uf12e" /* fa-puzzle_piece */
#define I_LAYOUT      "\uf009" /* fa-th_large */
#define I_START       "\uf135" /* fa-rocket */
#define I_THEME       "\uf1fc" /* fa-paint_brush */
#define I_SETTINGS    "\uf013" /* fa-gear */
#define I_COPY        "\uf0c5" /* fa-copy */
#define I_CUT         "\uf0c4" /* fa-cut */
#define I_PASTE       "\uf0ea" /* fa-paste */
#define I_TRASH       "\uf1f8" /* fa-trash */
#define I_UNDO        "\uf0e2" /* fa-undo */
#define I_SORT        "\uf0dc" /* fa-sort */
#define I_HIDDEN      "\uf070" /* fa-eye_slash */
#define I_AGAIN       "\uf021" /* fa-refresh */
#define I_CHANGES     "\ue728" /* dev-git_compare */
#define I_SWAP        "\uf0ec" /* fa-exchange */
#define I_SAVE        "\uf0c7" /* fa-save */
#define I_LOAD        "\uf0e4" /* fa-tachometer */
#define I_PLAY        "\uf04b" /* fa-play */
#define I_PICTURE     "\uf03e" /* fa-picture_o */
#define I_ZOOM        "\uf065" /* fa-expand */
#define I_SPLIT       "\uf0db" /* fa-columns */
#define I_DETACH      "\uf08b" /* fa-sign_out */
#define I_HEIGHT      "\uf07d" /* fa-arrows_v */
#define I_WIDTH       "\uf07e" /* fa-arrows_h */
#define I_MOVE        "\uf047" /* fa-arrows */
#define I_PREVIOUS    "\uf048" /* fa-step_backward */
#define I_PAUSE       "\uf04c" /* fa-pause */
#define I_NEXT        "\uf051" /* fa-step_forward */
#define I_VOLUME      "\uf028" /* fa-volume_up */
#define I_MUTED       "\uf026" /* fa-volume_off */
#define I_NETWORK     "\uf0ac" /* fa-globe */
#define I_DOCKER      "\ue7b0" /* dev-docker */
#define I_COINS       "\uf201" /* fa-line-chart, that of dcfolio */
#define I_WAR         "\uf0ac" /* fa-globe, that of dcwar */
#define I_RSS         "\uf09e" /* fa-rss */
#define I_TASK        "\uf0ae" /* fa-tasks */
#define I_ZEN         "\uf252" /* fa-hourglass_half, that of dczen */
#define I_KEYS        "\uf11c" /* fa-keyboard_o */

/* Whether they are drawn. Without a font that has them they are empty boxes. */
void icons_use(bool on);
bool icons_on(void);
/* The icon, or what is shown without them. */
const char *icon_or(const char *icon, const char *plain);

/* role: the color of the icon. */
const char *icon_for(const Entry *e, int *role);
/* Of a program, by its name. NULL if it is not known. */
const char *icon_app(const char *name, int *role);
/* 0-100 per cent. */
const char *icon_battery(int left);

/* The ends of the tab that is chosen: the left one and the right one. */
typedef enum { ENDS_ROUND, ENDS_SLANT, ENDS_ARROW, ENDS_PLAIN, ENDS } Ends;
extern const char *const ends_name[ENDS];
extern const uint32_t ends_icon[ENDS][2];

#endif
