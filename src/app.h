/*
 * The application, whatever the system: its commands, the player's files, the
 * device that plays, and the settings' window, which is also what comes before
 * the game (app.c). Each system gives it a window, menus and the parts to put
 * there (mac/main_macos.c, windows/main_windows.c).
 */
#ifndef KHN_APP_H
#define KHN_APP_H

#include "controls.h"
#include "picture.h"
#include "words.h"

#include "journal.h"

#include <stddef.h>

#define KH_VERSION "0.41"
#define TITLE "Kingdom Hearts Re:coded"

/* --- Commands: of the menus and of the settings' window ----------------------- */

enum {
    DO_SETTINGS = 100, DO_KEYS, DO_VOLUME, DO_LAUNCHER, DO_QUIT, DO_ROM, DO_FOLDER, DO_EXPORT, DO_LATEST, DO_FULL, DO_SOUND, DO_LOUDER, DO_SOFTER, DO_STATE,
    DO_SIDE, DO_FINE, DO_CRISP, DO_SMOOTH, DO_WIDE, DO_LOWER, DO_STRETCH, DO_CORNER, DO_HIDDEN, DO_RATE,
    DO_DETAIL = 130, /* + 1, 2 or 4 */
    DO_ENGINE = 135, /* + DRAW_PROCESSOR... of runtime_native.h */
    DO_SIZE = 140,   /* + the size in halves */
    /* the window's only; those with a value give it to app_do */
    DO_PLAY = 150, DO_CLOSE, DO_IMPORT, DO_ORIGINAL, DO_PICK_DETAIL, DO_PICK_ENGINE, DO_PICK_SIZE, DO_LANGUAGE, DO_LEVEL, DO_UPDATES, DO_LOOK, DO_DEVICE, DO_ALONE, DO_DELIVERED, DO_POINTER_SPEED,
    DO_STICK = 170, DO_MOUSE = 180,
    DO_CHOICE = 200 /* + the console's key, + 100 for a controller */
};
void app_do(int command, int value);
const char *app_title(int command); /* in the menus */
int app_is_on(int command);         /* has a tick */
void app_full_is(int yes);          /* the game's window has come to full screen, or left it */

/* --- The game's files ----------------------------------------------------------- */

extern char app_folder[700], app_save[800], app_log[800], app_rom[800];
void app_name_files(const char *folder, const char *between, const char *log);
void app_read_choices(void);
int app_check_rom(const char *path); /* 0: the EU cartridge; 1: cannot be read; 2: something else */
int app_take_rom(const char *path);  /* 1 when it is the game: the one of this time and of the next ones */
int app_offer_rom(const char *path, int again); /* the same, and says it when it is not; -1: the player wants to choose again */
void app_first_save(void);           /* starts from a copy of the save next to the ROM, if any */
void app_before_leaving(void);       /* what is not written yet; a save under way is finished first */

/* --- What plays ------------------------------------------------------------------ */

extern int app_playing;              /* the game has started */
int app_active_pad(void);            /* the controller's place among them, -1 the keyboard and mouse */
int app_play_keys(unsigned others);  /* once a tick: others, the keyboard and mouse; what is held goes to the game. 1 when
                                        the screen must be kept on: a controller alone does not */
void app_play_nothing(void);

/* The controllers: windows/pads_windows.c, or mac/main_macos.c. */
int pads_count(void);
int pads_id(int i); /* a number of its own while it is connected */
const char *pads_name(int i); /* its own, or an English one of words.c */
PadState pads_state(int i);
const char *pads_button_name(int i, int button); /* what is written on it, 0 when that is not known */

/* --- The settings' window ---------------------------------------------------------- */

enum { PAGE_PICTURE, PAGE_SOUND, PAGE_KEYS, PAGES };
enum { SETTINGS_WIDE = 700, SETTINGS_HIGH = 664, PAGE_X = 10, PAGE_Y = 84, PAGE_WIDE = 680, PAGE_HIGH = 524 }; /* the pages, with their tabs */
void app_open_settings(int page); /* before the game: with "Play" */
void app_tick(void);              /* once a tick: controllers coming and going, the choice of a button */
int app_waits(void);              /* a key is being chosen */
void app_waiting_key(int code);   /* controls.h's codes; Escape gives up */
void app_waiting_mouse(int input);

/* What the system gives. A part is something in a window; places are counted
   from the upper left corner, in points. */
typedef void *Part;
enum { PLAIN, STRONG, LARGE }; /* a label's letters */
void ui_make_settings(const char *title, const char *const pages[PAGES], int is_first); /* an empty window with its tabs */
Part ui_page(int page);         /* where to put parts: a page, or -1 the window itself */
Part ui_label(Part in, int x, int y, int w, int h, const char *text, int letters);
Part ui_button(Part in, int x, int y, int w, int h, const char *text, int command);
Part ui_box(Part in, int x, int y, int w, const char *text, int command);
Part ui_menu(Part in, int x, int y, int w, int command);
Part ui_slider(Part in, int x, int y, int w, int command); /* 0 to 100 */
void ui_text(Part part, const char *text);
void ui_add(Part menu, const char *text);
void ui_cut(Part menu, int rows); /* keeps the first ones */
void ui_set(Part part, int value); /* a box's tick, a menu's row, a slider's place */
void ui_show(Part part, int yes);
void ui_enable(Part part, int yes);
void ui_listen(void);           /* the next key is for app_waiting_key, wherever the focus was */
void ui_main_button(Part part, int yes); /* Return presses it */
void ui_show_settings(int page);
void ui_hide_settings(void);
void ui_drop_settings(void); /* that one will not be seen again; the next launcher takes its place */

int sys_language(void);  /* the system's own, 0 when it is none of the five */
void sys_words(void);    /* the menus, again: the language has changed */
void sys_menus(void);    /* ticks and volume have changed */
void sys_play(void);     /* starts the game, in its window */
void sys_fit(void);      /* the game's window takes the size of what it shows */
void sys_full(int yes);
void sys_quit(void);
void sys_start_again(int play); /* the program: straight to the game, or not */
void sys_open_folder(void);
void sys_say_machine(char *text, size_t size); /* for reports: the computer and its system, on a line */
void sys_say_now(char *text, size_t size);     /* and what the system knows: the window, the heat, the memory */
int sys_hidden(void);                          /* nobody can see the game's window */
void sys_look(Around *is);                     /* what surrounds the game (journal.h) */
void sys_open_page(const char *address); /* in the browser */
void sys_place(char *path, size_t size); /* the application itself, which a new version takes the place of; "" when it has none */
enum { FILE_ROM, FILE_SAVE, FILE_COPY }; /* the last one: where to write a copy of the save */
int sys_choose_file(char *path, size_t size, int what);
extern int sys_asking; /* one of these two waits for an answer */
int sys_ask(const char *title, const char *more, const char *yes, const char *no); /* 1 for yes; no: 0 for a mere message */
int sys_key_name(int code, char *out, size_t size); /* what its keyboard writes on a key */

#endif
