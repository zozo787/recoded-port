/* The game controllers on Windows (pads_windows.c); the rest is in app.h. */
#ifndef KHN_PADS_H
#define KHN_PADS_H

#include "app.h"

void pads_changed(void); /* something was plugged in or out: look again */
void pads_read(void); /* once a tick */
int pads_say(int i, char *out, unsigned size); /* a line for reports */

#endif
