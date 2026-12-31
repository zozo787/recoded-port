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
/* The log is there to be sent: no folder of the player, which bears their name.
   What is noted goes through journal_clean; the lines written another way must
   have no path. */
void journal_home(const char *folder);         /* the player's own */
int journal_clean(char *text);                 /* "~" for it; whether there was one */
const char *journal_path(const char *path);    /* where something is, but not the names of the folders in it */

/* From the game's thread. */
enum { SPENT_WAITING, SPENT_DRAWING, SPENT_COPYING, SPENT_READING, SPENT };
void journal_spent(int what, double seconds); /* on the picture that comes next */
typedef struct {              /* what its 3D was, when the chip drew it */
    double waited, chip;      /* seconds: the chip was waited for; its own work, 0 when it does not say */
    unsigned begun;           /* times: twice when what was drawn ahead was not what was asked for */
    unsigned textures, texels; /* made again */
    unsigned tiles;           /* the length of the tiles' lists: how much lies over how much */
} Drawn;
void journal_drawn(const Drawn *is);
void journal_picture(double now);             /* it is ready */
void journal_told(const Told *is);
void journal_paused(int how, double now);     /* the game's own pause: PAUSE_... in told.h */
void journal_menu(int page, double now);      /* the game's menu: its page, or MENU_CLOSED */

/* From the window's. */
void journal_shown(double now); /* it has a new picture */
void journal_counter(int rate, double from, double to); /* what the FPS counter says of that second */
void journal_watch(double now); /* often: notes when no picture comes */
int journal_say(char *text, size_t size, double now); /* what went on since the last time; gives the length */
void journal_last_words(void);  /* when all goes wrong: the same, in the file, whoever holds what */
int journal_say_all(char *text, size_t size, double now); /* the whole game, in a line; after the last journal_say */

/* What surrounds the game. Each change is a line; what flickers is said a few times
   a minute at most. While the window is hidden or the game paused, no picture is late. */
typedef struct {
    int wide, high, full;         /* the window's inside; in full screen */
    int display_wide, display_high, beat; /* beat: pictures a second at most, 0 when it is not known */
    double scale;                 /* of the display: 2 where a point has 2 x 2 pixels */
    int settings;                 /* they are open */
    int behind;                   /* another window is in front, the settings' or an application's */
    int battery, frugal;          /* 1, or 0; battery: -1 when it is not known */
    const char *heat;             /* a word, 0 when the system has none */
    const char *sound;            /* how the output is */
    char output[60];              /* what kind it is, never its name: it may bear the player's */
} Around;
void journal_hidden(int is, double now);        /* often, and before journal_shown: nobody can see the window */
void journal_around(const Around *is, double now); /* now and then */
int journal_away(void);                         /* hidden or paused */
/* Often: counts since the start. Pictures shown twice, and not shown; samples the
   output asked for, and its gaps; whether the sound is on. */
void journal_counts(unsigned kept, unsigned missed, unsigned asked, unsigned gaps, int loud, double now);
const char *journal_sound(const char *is);      /* the same, or that the output asks for nothing any more */

#endif
