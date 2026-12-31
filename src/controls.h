/* Which key of the keyboard, of the mouse and of a controller is which of
   the console's (controls.c). */
#ifndef KHN_CONTROLS_H
#define KHN_CONTROLS_H

#include <stddef.h>

/* The console's keys, as the game's side takes them (front_hold). */
enum { A = 1, B = 2, SELECT = 4, START = 8, RIGHT = 16, LEFT = 32, UP = 64, DOWN = 128, R = 256, L = 512, X = 1024, Y = 2048 };

/* In the order of the settings. */
enum { CONTROLS = 12 };
extern const char *const controls_names[CONTROLS];

/* A keyboard's keys go by their place: macOS's virtual key codes. */
unsigned controls_key(int code);           /* what it is on the console, 0 nothing */
int controls_key_allowed(int code);        /* not Command, Escape... */
void controls_choose_key(int which, int code);
int controls_keys_of(int which, int *codes, int room); /* how many */

/* A controller's buttons, by GameController's names, then the directions of its
   two sticks (left up, down, left, right, then right), which are buttons only
   for a stick set to STICK_BUTTONS, then those of the cross. */
enum { PAD_REAL_BUTTONS = 12, PAD_CROSS = 20, PAD_BUTTONS = 24 };
extern const char *const controls_pad[PAD_BUTTONS];
unsigned controls_button(int button);
void controls_choose_button(int which, int button);
int controls_buttons_of(int which, int *buttons, int room);

/* A controller moves a pointer on the lower screen, in place of the stylus:
   with a stick, and a button to press. As a "which" of controls_choose_button
   and controls_buttons_of, and the bit controls_button gives. */
enum { CONTROLS_TOUCH = CONTROLS, TOUCH = 4096 };
/* What each stick does, 0 the left one and 1 the right. */
enum { STICK_DIRECTIONS, STICK_POINTER, STICK_BUTTONS, STICK_USES };
extern int controls_stick[2];
/* How fast that pointer goes, in hundredths of its usual pace, and where that is
   on a slider from 0 to 100: the usual pace is in the middle. */
enum { POINTER_SLOWEST = 25, POINTER_USUAL = 100, POINTER_FASTEST = 300 };
extern int controls_pointer_speed;
int controls_speed_place(void);
void controls_speed_at(int place);

/* What a controller holds: a bit for each of its real buttons and of the
   cross's directions; its sticks each way from -1 to 1, right and up. */
typedef struct {
    unsigned buttons;
    double x[2], y[2];
} PadState;
unsigned controls_pad_buttons(PadState pad); /* and those the sticks make */
unsigned controls_pad_keys(PadState pad);    /* the console's keys, and TOUCH */

/* The mouse's: it has none as delivered, and may have none (its left button
   is the stylus). */
enum { MOUSE_RIGHT, MOUSE_MIDDLE, WHEEL_UP, WHEEL_DOWN, MOUSE_4, MOUSE_5, MOUSE_INPUTS };
unsigned controls_mouse(int input);
void controls_choose_mouse(int which, int input); /* in place of what the mouse had for it */
void controls_set_mouse(int input, int which);    /* which -1: nothing */
int controls_mouse_of(int which, int *inputs, int room);

/* When set, what the mouse has is no longer on the keyboard. Its keys are kept
   and come back when this is cleared. */
extern int controls_mouse_alone;
int controls_off_keyboard(int which);

/* Their names, in the player's language. */
const char *controls_name(int which);
const char *controls_place_name(int button);
const char *controls_mouse_name(int input);

void controls_reset(void); /* as delivered; to be called first */
void controls_reset_only(int pad); /* the controller, or the keyboard and the mouse */
void controls_read(const char *text); /* the part of the settings */
void controls_say(char *out, size_t size);

#endif
