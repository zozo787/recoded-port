/* Between the native program's files. */
#ifndef KHN_RUNTIME_H
#define KHN_RUNTIME_H

#include <stdio.h>

int khn_run(int argc, char **argv); /* runtime_native.c: the game, until it ends */
unsigned char *khn_memory(void);    /* the game's memory: a game address is an offset in it */
void khn_wait_for_save(void);       /* until then, three seconds at most */
int khn_writing(void);              /* the save was written to less than a moment ago */
FILE *khn_fopen(const char *path, const char *mode); /* names of files are UTF-8, on Windows too */
int khn_put_in_place(const char *from, const char *to); /* a file takes the other one's name and place: 1; to: 0 removes it, and gives 0 */
void khn_setenv(const char *name, const char *value); /* what the game reads with kh_getenv */
void khn_finish(int code);          /* the front end's last word before the program ends (main_*.c) */

/* raster_native.c */
void raster_draw(unsigned char *ram, unsigned frame); /* a 3D frame (raster.h) */
int raster_ahead(unsigned char *ram, unsigned frame); /* kh_raster_ahead */
/* What draws the frames larger than the DS's: this processor (Software
   Rendering), as until raster_use, or the graphics chip, by Metal or Direct3D
   11 (the system's own way, the player's usual choice) or by Vulkan. */
enum { DRAW_PROCESSOR, DRAW_SYSTEM, DRAW_VULKAN };
void raster_use(int engine);
int raster_say(char *text, int size); /* for Diagnosis: each one that was used, and what it takes; gives the length */

/* front.c: what passes between the game's thread and the window's. */
enum { FRONT_PEN = 12 }; /* key bits 0-11: A B SELECT START RIGHT LEFT UP DOWN R L X Y */
/* the game's side */
int front_open(void);
unsigned front_input(void);
/* How much larger than the DS to draw the 3D, 0 when nobody said; FRONT_FINE is
   added for colours of 8 bits a channel (KH_FINE of raster.h). */
enum { FRONT_FINE = 16, FRONT_CRISP = 32, FRONT_SMOOTH = 64, FRONT_WIDE = 128 }; /* the last ones: KH_CRISP, KH_SMOOTH, KH_WIDE */
enum { FRONT_SEEN = 256, FRONT_MOVED = 512 }; /* KH_SEEN, KH_MOVED */
enum { FRONT_WIDTH = 342 }; /* KH_WIDTH: the upper picture's, in pixels of the DS, where FRONT_WIDE is added */
int front_scale(void);
/* 256 (or FRONT_WIDTH) x 192 times each one's scale: BGR555, or 0x00BBGGRR of 32 bits where FRONT_FINE is added */
void front_picture(const void *top, int top_scale, const void *bottom, int bottom_scale);
void front_sound(const short *samples, unsigned frames);
/* the window's side */
void front_start(void);
void front_hold(unsigned keys);            /* everything held now */
void front_tap(unsigned key); /* one short press, for a notch of the mouse's wheel */
void front_pen(int down, int x, int y);    /* on the lower screen, 0-255 and 0-191 */
void front_set_scale(int scale);
int front_rate(void); /* pictures a second */
int front_shown(void); /* moments of the game the window had in the last second: 30 or 60 in 3D; 0 at first */
int front_load(void); /* the processor's work in the last second, 100 for one core */
#define FRONT_ROOM (FRONT_WIDTH * 4 * 192 * 4)
/* The last pictures, 0x00RRGGBB, and those of the time before: they stay as they
   are until the second call that brings new ones. 0 when there is none. */
int front_take(unsigned *now[2], unsigned *before[2], int scales[2], int widths[2]);
void front_listen(short *out, unsigned frames, double rate); /* stereo, from the sound thread */
void front_set_volume(double volume); /* 0 none, 1 as the game makes it */
void front_sound_state(char *out, unsigned size); /* a line for reports */
void front_sound_counts(unsigned *asked_for, unsigned *stopped); /* samples the output asked for, and its gaps, since the start */
int front_beat(double now, double period); /* the display begins a refresh: 1 when it is one to take a picture for */
void front_no_beat(void);
void front_beat_state(char *out, unsigned size); /* a line for reports */
void front_beat_counts(unsigned *kept, unsigned *missed); /* pictures shown twice, and not shown, since the start */
unsigned long long front_clock(unsigned long long now); /* nanoseconds: the game's, which follows the display */

#endif
