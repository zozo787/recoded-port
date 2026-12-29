/* What the applications have in common: the picture in the window, and the
   player's choices about it and the sound (picture.c). */
#ifndef KHN_PICTURE_H
#define KHN_PICTURE_H

#include "controls.h"
#include "settings.h"

typedef struct {
    double x, y;
} Point;
typedef struct {
    double x, y, w, h;
} Rect;

extern Rect places[2]; /* the upper and the lower screen in the window, from its lower left corner */
/* The choices: picture.c says what each one is. */
extern int side_by_side, chosen_detail, fine_colors, crisp_lines, smooth_moves, wide_view, wide_lower, stretch_flat;
extern int lower_in_corner, lower_hidden, full_view;
extern int show_rate, chosen_engine;
extern long chosen_size;
extern int pointer_time, pointer_down;

int is_wide(void);
Point whole_size(void);     /* of all that is shown, in pixels of the DS */
int place_screens(Rect in); /* 1 when a screen's place has changed */

#define SHARP 4 /* each pixel is drawn that large, then smoothed to the window's size */
void look_at_pictures(unsigned *const picture[2], const int scales[2], const int widths[2]); /* new ones */
int is_new(const unsigned *in, const unsigned *last, int scale, int wide, int screen);
void draw_screen(const unsigned *in, int scale, int wide, unsigned *out, int screen); /* wide * SHARP x 192 * SHARP */
void write_view(const char *path, Rect window, unsigned *const picture[2], const int scales[2], const int widths[2]);
void move_pointer(PadState pad, unsigned keys);

void set_detail(void); /* says the choices to the game */
void read_detail(const char *text); /* the part of the settings; "": as they are at first */
void write_detail(char out[SETTINGS_PART]);

extern int sound_on, sound_level; /* in hundredths */
void set_volume(void);
void read_sound(const char *text);
void write_sound(char out[SETTINGS_PART]);

#endif
