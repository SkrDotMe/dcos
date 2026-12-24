/* settings.h - the settings file as it is given to the user, with every setting told */
#ifndef DCOS_SETTINGS_H
#define DCOS_SETTINGS_H

#include <stdio.h>

#include "util.h"

void settings_print(FILE *f);
/* Makes the file if it is not there. One without any comments, as dcos writes it
 * when it saves something, gets them and keeps its values. Others are left as they
 * are. False and errno if it cannot be written. */
bool settings_document(const char *path);

#endif
