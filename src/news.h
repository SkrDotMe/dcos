/* news.h - what dcwar knows of the war in Ukraine, and what is not read yet in dcrss */
#ifndef DCOS_NEWS_H
#define DCOS_NEWS_H

#include "util.h"

typedef struct {
    bool on;
    char date[12];     /* 2026-12-29: that of the losses */
    int alerts;        /* regions under air alert, or -1 if there is no fresh number */
    int day, average;  /* losses of personnel on that day, and in 30 days; or -1 */
    double km2, part;  /* occupied, and per cent of the country; or 0 */
} War;

enum { HEADLINES = 9 };
typedef struct {
    int unread;
    int n; /* of these: the newest ones first */
    struct { char feed[48], title[200]; } of[HEADLINES];
} Rss;

enum { NEWS_EVERY = 30000 }; /* milliseconds */

/* Run dcwar and dcrss, if they have something. They tell what they have fetched before, so
 * the network is not used. path: the program. changed is called when the answer has come. */
void war_ask(const char *path, void (*changed)(void));
void rss_ask(const char *path, void (*changed)(void));
const War *war_get(void);
const Rss *rss_get(void);

#endif
