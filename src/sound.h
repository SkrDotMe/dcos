/* sound.h - the volume of the output in use: speakers, headphones or what there is */
#ifndef DCOS_SOUND_H
#define DCOS_SOUND_H

#include "util.h"

enum { SOUND_UNKNOWN = -1, SOUND_ASKED = -2 };

/* Per cent, or SOUND_UNKNOWN if the system does not tell it, or SOUND_ASKED before
 * the first answer. */
int sound_volume(bool *muted);
/* Asks PipeWire or PulseAudio in the background, with their own programs wpctl and
 * pactl. changed is called when the answer is another one. */
void sound_ask(void (*changed)(void));
/* A step up also takes the mute away. False if the volume is not known. */
bool sound_change(int step, void (*changed)(void));
void sound_stop(void); /* no question on its way */
void sound_reap(void); /* waits for a program that has ended */

#endif
