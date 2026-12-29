/*
 * The player's choices, in one file (settings.txt, beside the save): a part for
 * each kind, "[picture]" then lines of a name and what it is.
 */
#ifndef KHN_SETTINGS_H
#define KHN_SETTINGS_H

#include <stddef.h>

enum { SETTINGS_ROOM = 16384, SETTINGS_PART = 6000 }; /* bytes: the file's, a part's */

/* Reads the file. Where there is none, takes what the versions before 0.37 kept
   in a file for each kind (rom.txt, 3d.txt...) and gives 1: once each part is
   kept again, settings_drop_old removes those. */
int settings_open(const char *folder, const char *between);
void settings_drop_old(void);
void settings_part(const char *name, char out[SETTINGS_PART]); /* its lines, "" when there is none */
int settings_keep(const char *name, const char *lines); /* 0 when it cannot be written: it counts for this time only */
int settings_line(const char *lines, const char *name, char *out, size_t size); /* what follows the name; 0 when it is not there */
int settings_number(const char *lines, const char *name, int otherwise);
void settings_say(char *text, size_t size); /* for the journal: all but where the ROM is */

#endif
