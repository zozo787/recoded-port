/*
 * The player's own files: whether the ROM is the cartridge as it was sold, and
 * the save that comes from elsewhere or goes there.
 */
#ifndef KHN_FILES_H
#define KHN_FILES_H

#include <stddef.h>

enum { SAVE_SIZE = 65536 }; /* the cartridge's backup memory */

int files_rom_is_original(const char *path); /* also when the empty end was cut off */
int files_read_save(const char *path, unsigned char save[SAVE_SIZE]); /* 0: read; 1: cannot be read; 2: not a save of this game */
/* What the game will find in it, by its own test. It keeps two games, each in two
   copies, and reads the second copy when the first is damaged. */
enum { SAVE_EMPTY, SAVE_GOOD, SAVE_ONE_COPY, SAVE_DAMAGED }; /* the last one: a game that cannot be read */
int files_judge_save(const unsigned char save[SAVE_SIZE]);
int files_write(const char *path, const void *data, size_t size); /* 1 when all is there; if not, what was there stays */

#endif
