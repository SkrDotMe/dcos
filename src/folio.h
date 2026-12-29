/* folio.h - the coins that somebody owns, and how they do, asked from dcfolio */
#ifndef DCOS_FOLIO_H
#define DCOS_FOLIO_H

#include "util.h"

typedef struct {
    char symbol[24], currency[12]; /* NIGHT, USDT */
    double price, change;          /* the latter in 24 hours, per cent */
    bool known;                    /* the change is */
    double value, gain;            /* of what is owned. These are never shown */
} Coin;

typedef struct {
    Coin *of;       /* the most valuable ones first */
    int n;
    double change;  /* of them all together in 24 hours, per cent */
    bool known;     /* the change is */
} Folio;

enum { FOLIO_EVERY = 60000 }; /* milliseconds. The prices come from the network, so not too often */

/* Runs dcfolio --json, if its settings have a coin that is owned. path: the program.
 * changed is called when the answer has come. */
void folio_ask(const char *path, void (*changed)(void));
const Folio *folio_get(void);
bool folio_old(void); /* no prices have come for a while */

#endif
