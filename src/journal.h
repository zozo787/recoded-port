/*
 * The journal: what the application writes in Recoded.log while it runs, so
 * that a report says what went on without anyone looking on. Any thread.
 */
#ifndef KHN_JOURNAL_H
#define KHN_JOURNAL_H

#include "told.h"

#include <stddef.h>

double journal_now(void); /* seconds, from any beginning */
void journal_note(const char *format, ...); /* a line, with the time */

/* From the game's thread. */
enum { SPENT_WAITING, SPENT_DRAWING, SPENT_COPYING, SPENT_READING, SPENT };
void journal_spent(int what, double seconds); /* on the picture that comes next */
void journal_picture(double now);             /* it is ready */
void journal_told(const Told *is);

/* From the window's. */
void journal_shown(double now); /* it has a new picture */
void journal_watch(double now); /* often: notes when no picture comes */
int journal_say(char *text, size_t size, double now); /* what went on since the last time; gives the length */
void journal_last_words(void);  /* when all goes wrong: the same, in the file, whoever holds what */

#endif
