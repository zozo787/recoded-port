/*
 * What the applications do, whatever the system: see app.h.
 */
#include "app.h"

#include "runtime_native.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int app_playing;
char app_folder[700], app_save[800], app_log[800], app_rom[800];
static char rom_note[800], detail_note[800], keys_note[800], device_note[800], sound_note[800]; /* the player's choices */

static int settings_made; /* the window */
static void show_settings(void);

/* --- Files ---------------------------------------------------------------------- */

void app_name_files(const char *folder, const char *between, const char *log)
{
    static const struct {
        char *to;
        const char *name;
    } all[] = {{app_save, "recoded.sav"}, {rom_note, "rom.txt"}, {detail_note, "3d.txt"}, {keys_note, "keys.txt"},
               {device_note, "device.txt"}, {sound_note, "sound.txt"}};
    snprintf(app_folder, sizeof app_folder, "%s", folder);
    for (unsigned i = 0; i < sizeof all / sizeof all[0]; i++)
        snprintf(all[i].to, 800, "%s%s%s", folder, between, all[i].name);
    snprintf(app_log, sizeof app_log, "%s", log);
}

int app_check_rom(const char *path)
{
    char header[16];
    FILE *f = khn_fopen(path, "rb");
    if (!f)
        return 1;
    size_t n = fread(header, 1, sizeof header, f);
    fclose(f);
    return n != sizeof header || memcmp(header + 12, "BK9P", 4) ? 2 : 0;
}

int app_take_rom(const char *path)
{
    if (strlen(path) >= sizeof app_rom || app_check_rom(path))
        return 0;
    memmove(app_rom, path, strlen(path) + 1);
    FILE *f = khn_fopen(rom_note, "wb");
    if (f) {
        fputs(app_rom, f);
        fclose(f);
    }
    show_settings();
    return 1;
}

int app_offer_rom(const char *path, int again)
{
    if (app_take_rom(path))
        return 1;
    int next = sys_ask(app_check_rom(path) == 2 ? SAY("This is not the right game.", "Ce n'est pas le bon jeu.")
                                                : SAY("This file cannot be read.", "Ce fichier ne peut pas être lu."),
                       SAY("The European cartridge of Kingdom Hearts Re:coded is needed (code BK9P), as an unpacked .nds file.",
                           "Il faut la cartouche européenne de Kingdom Hearts Re:coded (code BK9P), en fichier .nds décompressé."),
                       again ? SAY("Choose another file", "Choisir un autre fichier") : "OK", again ? SAY("Cancel", "Annuler") : 0);
    return again && next ? -1 : 0;
}

/* Ask for the ROM; 0 when the player gives up. */
static int choose_rom(void)
{
    char path[sizeof app_rom];
    while (sys_choose_file(path, sizeof path)) {
        int is = app_offer_rom(path, 1);
        if (is >= 0)
            return is;
    }
    return 0;
}

void app_first_save(void)
{
    char beside[sizeof app_rom + 8], data[4096];
    size_t n = strlen(app_rom);
    FILE *from = khn_fopen(app_save, "rb"), *to;
    if (from)
        fclose(from);
    if (from || n < 4 || (strcmp(app_rom + n - 4, ".nds") && strcmp(app_rom + n - 4, ".NDS")))
        return;
    snprintf(beside, sizeof beside, "%.*s.sav", (int)n - 4, app_rom);
    from = khn_fopen(beside, "rb");
    to = from ? khn_fopen(app_save, "wb") : 0;
    while (to && (n = fread(data, 1, sizeof data, from)))
        fwrite(data, 1, n, to);
    if (to) {
        fclose(to);
        fprintf(stderr, "kh_eu: the save starts as a copy of %s\n", beside);
    }
    if (from)
        fclose(from);
}

/* --- The device that plays --------------------------------------------------------- */

/* One at a time, the one chosen in the settings: the keyboard and mouse, or a
   controller, known by its name from one time to the next. While that
   controller is not connected, the keyboard and mouse play. */
static char chosen_pad[100]; /* "" the keyboard and mouse */
static int playing_pad = -1; /* its pads_id */

int app_active_pad(void)
{
    int like = -1;
    if (!*chosen_pad)
        return -1;
    for (int i = 0; i < pads_count(); i++) {
        if (pads_id(i) == playing_pad)
            return i;
        if (like < 0 && !strncmp(pads_name(i), chosen_pad, sizeof chosen_pad - 1))
            like = i;
    }
    playing_pad = like < 0 ? -1 : pads_id(like);
    return like;
}

static void read_device(void)
{
    FILE *f = khn_fopen(device_note, "rb");
    if (f) {
        if (fgets(chosen_pad, sizeof chosen_pad, f))
            chosen_pad[strcspn(chosen_pad, "\r\n")] = 0;
        fclose(f);
    }
}

static void choose_device(int i) /* -1 the keyboard and mouse */
{
    playing_pad = i < 0 ? -1 : pads_id(i);
    snprintf(chosen_pad, sizeof chosen_pad, "%s", i < 0 ? "" : pads_name(i));
    FILE *f = khn_fopen(device_note, "wb");
    if (f) {
        fprintf(f, "%s\n", chosen_pad);
        fclose(f);
    }
}

static unsigned held_now;

int app_play_keys(unsigned others)
{
    static int ticks, used;
    int pad = app_active_pad();
    PadState held = {0};
    if (pad >= 0)
        held = pads_state(pad);
    held_now = pad >= 0 ? controls_pad_keys(held) : others;
    front_hold(held_now & ~(unsigned)TOUCH);
    move_pointer(held, held_now);
    ticks++;
    used = held_now || pointer_time > 0 ? ticks : used;
    return ticks % 3600 == 0 && ticks - used < 5 * 60 * 120;
}

void app_play_nothing(void)
{
    held_now = 0;
    front_pen(0, 0, 0);
    pointer_down = 0;
    front_hold(0);
}

/* --- The choices ---------------------------------------------------------------------- */

static int sound_unwritten;

static void note_sound(void)
{
    if (sound_unwritten)
        write_sound(sound_note);
    sound_unwritten = 0;
}

void app_read_choices(void)
{
    controls_reset();
    controls_load(keys_note);
    read_device();
    read_detail(detail_note);
    read_sound(sound_note);
    set_detail();
    set_volume();
    FILE *f = khn_fopen(rom_note, "rb");
    if (f) {
        size_t n = fread(app_rom, 1, sizeof app_rom - 1, f);
        app_rom[n] = 0;
        fclose(f);
        if (app_check_rom(app_rom))
            app_rom[0] = 0;
    }
}

void app_before_leaving(void)
{
    note_sound();
    khn_wait_for_save();
    fflush(stderr);
}

/* At its lower end the sound is off, and comes back as loud as it was; to move
   it turns the sound on. */
static void set_level(int level)
{
    sound_on = level > 0;
    if (level > 0)
        sound_level = level > 100 ? 100 : level;
    sound_unwritten = 1; /* written once the slider rests: app_tick, app_before_leaving */
}

static const struct {
    int command, *value;
    const char *english, *french;
} switches[] = {
    {DO_FINE, &fine_colors, "24-bit Colours", "Couleurs 24 bits"},
    {DO_CRISP, &crisp_lines, "Texture and Text Smoothing", "Lissage des textures et textes"},
    {DO_SMOOTH, &smooth_moves, "60 FPS", "60 FPS"},
    {DO_SIDE, &side_by_side, "Screens Side by Side", "Écrans côte à côte"},
    {DO_WIDE, &wide_view, "Upper Screen in 16:9", "Écran du haut en 16:9"},
    {DO_LOWER, &wide_lower, "Lower Screen in 16:9", "Écran du bas en 16:9"},
    {DO_STRETCH, &stretch_flat, "In 16:9, Stretch Menus and Dialogues", "En 16:9, étirer les menus et dialogues"},
    {DO_CORNER, &lower_in_corner, "Upper in 16:9: Lower Screen in its Corner", "Haut en 16:9 : écran du bas dans un coin"},
    {DO_HIDDEN, &lower_hidden, "Upper in 16:9: Hide the Lower Screen", "Haut en 16:9 : cacher l'écran du bas"},
    {DO_FULL, &full_view, "Full Screen", "Plein écran"},
    {DO_SOUND, &sound_on, "Sound On", "Son activé"}};
enum { SWITCHES = sizeof switches / sizeof switches[0], PICTURE_SWITCHES = 9 };
static const int details[3] = {1, 2, 4}, sizes[4] = {2, 3, 4, 6};

static const struct {
    int command;
    const char *english, *french;
} titles[] = {{DO_DETAIL + 1, "3D Resolution: Native (DS)", "Résolution 3D : native (DS)"}, {DO_DETAIL + 2, "3D Resolution × 2", "Résolution 3D × 2"},
              {DO_DETAIL + 4, "3D Resolution × 4", "Résolution 3D × 4"},
              {DO_SIZE + 2, "Normal Size", "Taille normale"}, {DO_SIZE + 3, "Size × 1.5", "Taille × 1,5"},
              {DO_SIZE + 4, "Size × 2", "Taille × 2"}, {DO_SIZE + 6, "Size × 3", "Taille × 3"},
              {DO_SETTINGS, "Settings…", "Réglages…"}, {DO_KEYS, "Controls…", "Commandes…"}, {DO_VOLUME, "Volume…", "Volume…"},
              {DO_LAUNCHER, "Back to the Launcher…", "Retour au lanceur…"}, {DO_QUIT, "Quit Re:coded", "Quitter Re:coded"}, {DO_ROM, "Choose another ROM…", "Choisir une autre ROM…"},
              {DO_FOLDER, "Folder of the Save", "Dossier de la sauvegarde"}, {DO_LOUDER, "Louder", "Plus fort"},
              {DO_SOFTER, "Softer", "Moins fort"}, {DO_STATE, "Diagnosis", "Diagnostic"}};

const char *app_title(int command)
{
    for (int i = 0; i < SWITCHES; i++)
        if (switches[i].command == command)
            return SAY(switches[i].english, switches[i].french);
    for (unsigned i = 0; i < sizeof titles / sizeof titles[0]; i++)
        if (titles[i].command == command)
            return SAY(titles[i].english, titles[i].french);
    return "";
}

int app_is_on(int command)
{
    for (int i = 0; i < SWITCHES; i++)
        if (switches[i].command == command)
            return *switches[i].value;
    return command == DO_DETAIL + chosen_detail; /* the window can have any size: none has a tick */
}

/* Whether a choice changes anything with the others as they are. */
static int matters(int command)
{
    switch (command) {
    case DO_FINE: case DO_CRISP: case DO_SMOOTH: return chosen_detail > 1;
    case DO_SIDE: return !is_wide() || (!lower_in_corner && !lower_hidden);
    case DO_STRETCH: return is_wide() || wide_lower;
    case DO_CORNER: return is_wide() && !lower_hidden;
    case DO_HIDDEN: return is_wide();
    }
    return 1;
}

static void choose_control(int command, int value);
static int waiting_for = -1, waiting_pad; /* the row whose key is being chosen, in which column */

void app_do(int command, int value)
{
    Point before = whole_size();
    int fit = 0;
    switch (command) {
    case DO_SETTINGS: app_open_settings(PAGE_PICTURE); return;
    case DO_KEYS: app_open_settings(PAGE_KEYS); return;
    case DO_VOLUME: app_open_settings(PAGE_SOUND); return;
    case DO_QUIT: sys_quit(); return;
    case DO_LAUNCHER:
        if (!app_playing)
            app_open_settings(PAGE_PICTURE);
        else if (sys_ask(SAY("Back to the launcher?", "Retourner au lanceur ?"),
                         SAY("The game stops. What was not saved in the game is lost.", "La partie s'arrête. Ce qui n'a pas été sauvegardé dans le jeu est perdu."),
                         SAY("Back to the launcher", "Retour au lanceur"), SAY("Go on playing", "Continuer à jouer")))
            sys_start_again(0);
        return;
    case DO_FOLDER: sys_open_folder(); return;
    case DO_STATE: sys_state(); return;
    case DO_ROM:
        if (choose_rom() && app_playing)
            sys_start_again(1);
        show_settings();
        return;
    case DO_PLAY:
        if (app_playing || app_check_rom(app_rom))
            return;
        app_playing = 1;
        settings_made = 0; /* another one during the game */
        waiting_for = -1;
        ui_drop_settings();
        sys_play();
        if (full_view)
            sys_full(1);
        return;
    case DO_CLOSE:
        app_waiting_key(53);
        ui_hide_settings();
        return;
    case DO_FULL:
        if (app_playing) { /* the system tells when it is done: app_full_is */
            sys_full(!full_view);
            show_settings();
            return;
        }
        full_view = !full_view;
        break;
    case DO_SOUND: sound_on = !sound_on; sound_unwritten = 1; note_sound(); break;
    case DO_LOUDER: set_level((sound_on ? sound_level : 0) + 10); break;
    case DO_SOFTER: set_level((sound_on ? sound_level : 0) - 10); break;
    case DO_LEVEL: set_level(value); break;
    case DO_PICK_DETAIL: chosen_detail = details[value > 0 && value < 3 ? value : 0]; break;
    case DO_PICK_SIZE: chosen_size = sizes[value > 0 && value < 4 ? value : 0]; fit = 1; break;
    case DO_WIDE:
        wide_view = !wide_view;
        if (wide_view && chosen_detail == 1)
            chosen_detail = 2; /* the DS's own size has the DS's picture */
        break;
    default:
        if (command >= DO_DEVICE) {
            choose_control(command, value);
            return;
        }
        if (command > DO_SIZE) {
            chosen_size = command - DO_SIZE;
            fit = 1;
        } else if (command > DO_DETAIL) {
            chosen_detail = command - DO_DETAIL;
        }
        for (int i = 0; i < PICTURE_SWITCHES; i++)
            if (switches[i].command == command)
                *switches[i].value = !*switches[i].value;
    }
    set_volume();
    if (command < DO_SOUND || (command > DO_STATE && command != DO_LEVEL)) {
        set_detail();
        write_detail(detail_note);
        Point now = whole_size();
        if (app_playing && (fit || now.x != before.x || now.y != before.y))
            sys_fit();
    }
    sys_menus();
    show_settings();
}

void app_full_is(int yes)
{
    if (full_view == yes)
        return;
    full_view = yes;
    write_detail(detail_note);
    sys_menus();
    show_settings();
}

/* --- The settings' window: the game, the picture, the sound ------------------------------ */

static Part rom_line, rom_button, play_button;
static Part detail_menu, size_menu, switch_boxes[SWITCHES], level_label, level_slider;

static void make_first_pages(int first)
{
    Part in = ui_page(-1);
    ui_label(in, 92, 12, 420, 28, TITLE, LARGE);
    rom_line = ui_label(in, 92, 48, 410, 20, "", PLAIN);
    rom_button = ui_button(in, 520, 43, 164, 28, "", DO_ROM);
    ui_label(in, 606, 16, 80, 18, "version " KH_VERSION, PLAIN);
    if (first) {
        ui_button(in, 14, 622, 130, 30, SAY("Quit", "Quitter"), DO_QUIT);
        play_button = ui_button(in, 524, 618, 162, 36, SAY("Play", "Jouer"), DO_PLAY);
    } else {
        ui_label(in, 20, 628, 480, 20, SAY("The game goes on; a change is seen at once.", "Le jeu continue ; un changement se voit tout de suite."), PLAIN);
        play_button = ui_button(in, 554, 622, 132, 30, SAY("Close", "Fermer"), DO_CLOSE);
    }
    ui_main_button(play_button, 1);

    in = ui_page(PAGE_PICTURE);
    ui_label(in, 18, 16, 300, 20, SAY("3D resolution", "Résolution 3D"), STRONG);
    detail_menu = ui_menu(in, 18, 42, 290, DO_PICK_DETAIL);
    for (int i = 0; i < 3; i++)
        ui_add(detail_menu, i == 0 ? "Native (DS)" : i == 1 ? "× 2" : "× 4");
    ui_label(in, 18, 188, 300, 20, SAY("Window", "Fenêtre"), STRONG);
    size_menu = ui_menu(in, 18, 214, 290, DO_PICK_SIZE);
    for (int i = 0; i < 4; i++)
        ui_add(size_menu, app_title(DO_SIZE + sizes[i]));
    ui_label(in, 345, 16, 300, 20, SAY("Screens", "Écrans"), STRONG);
    for (int i = 0; i < PICTURE_SWITCHES; i++)
        switch_boxes[i] = ui_box(in, i < 3 ? 18 : 345, i < 3 ? 80 + i * 28 : 42 + (i - 3) * 28, i < 3 ? 310 : 320,
                                 app_title(switches[i].command), switches[i].command);
    switch_boxes[PICTURE_SWITCHES] = ui_box(in, 18, 252, 310, app_title(DO_FULL), DO_FULL);
    ui_label(in, 345, 218, 320, 20, SAY("Greyed: no effect with the current choices.",
                                       "En gris : sans effet avec les autres choix actuels."), PLAIN);

    in = ui_page(PAGE_SOUND);
    switch_boxes[PICTURE_SWITCHES + 1] = ui_box(in, 18, 18, 300, app_title(DO_SOUND), DO_SOUND);
    level_label = ui_label(in, 18, 60, 300, 20, "", PLAIN);
    level_slider = ui_slider(in, 18, 84, 360, DO_LEVEL);
}

static void show_first_pages(void)
{
    char text[900];
    const char *name = app_rom;
    for (const char *s = app_rom; *s; s++)
        if (*s == '/' || *s == '\\')
            name = s + 1;
    if (*name)
        snprintf(text, sizeof text, SAY("Game: %s", "Jeu : %s"), name);
    else
        snprintf(text, sizeof text, "%s", SAY("Choose your copy of the European game (.nds) to begin.", "Choisis ta copie du jeu européen (.nds) pour commencer."));
    ui_text(rom_line, text);
    ui_text(rom_button, *name ? SAY("Change ROM…", "Changer de ROM…") : SAY("Choose the ROM…", "Choisir la ROM…"));
    if (!app_playing)
        ui_enable(play_button, *name != 0);
    for (int i = 0; i < 3; i++)
        if (details[i] == chosen_detail)
            ui_set(detail_menu, i);
    for (int i = 0; i < 4; i++)
        if (sizes[i] == chosen_size)
            ui_set(size_menu, i);
    for (int i = 0; i < SWITCHES; i++) {
        ui_set(switch_boxes[i], *switches[i].value);
        ui_enable(switch_boxes[i], matters(switches[i].command));
    }
    snprintf(text, sizeof text, SAY("Volume: %d%%", "Volume : %d %%"), sound_on ? sound_level : 0);
    ui_text(level_label, text);
    ui_set(level_slider, sound_on ? sound_level : 0);
}

/* --- The controls ---------------------------------------------------------------------- */

static Part keys_line, keys_buttons[2][CONTROLS + 1]; /* keyboard and mouse, controller */
static Part mouse_menus[MOUSE_INPUTS], alone_box, stick_menus[2];
static Part device_menu, side_parts[2][40]; /* what is seen for the keyboard and mouse, for a controller */
static int side, side_count[2];
enum { MOST_PADS = 8 };
static int listed[MOST_PADS], shown_pad = -1; /* the controllers in the menu, the one whose buttons are seen: their pads_id */
static int listed_count;
static unsigned held_before;              /* buttons already held when the choice began */

int app_waits(void)
{
    return waiting_for >= 0;
}

static int seen_pad(void) /* its place, -1 when it is gone */
{
    for (int i = 0; i < pads_count(); i++)
        if (pads_id(i) == shown_pad)
            return i;
    return -1;
}

static unsigned seen_buttons(void)
{
    int i = seen_pad();
    return i < 0 ? 0 : controls_pad_buttons(pads_state(i));
}

static void name_of(int is_pad, int code, char *out, size_t size)
{
    const char *own = is_pad && seen_pad() >= 0 ? pads_button_name(seen_pad(), code) : 0;
    if (is_pad)
        snprintf(out, size, "%s", own ? own : controls_place_name(code));
    else if (!sys_key_name(code, out, size))
        snprintf(out, size, SAY("key %d", "touche %d"), code);
}

static void show_controls(void)
{
    char text[300], one[80];
    for (int pad = 0; pad < 2; pad++)
        for (int which = 0; which <= CONTROLS; which++) {
            if (!keys_buttons[pad][which])
                continue;
            int all[4], off = !pad && controls_off_keyboard(which), at = 0;
            int n = pad ? controls_buttons_of(which, all, 4) : off ? 0 : controls_keys_of(which, all, 4);
            text[0] = 0;
            for (int i = 0; i < n && at < 150; i++) {
                name_of(pad, all[i], one, sizeof one);
                at += snprintf(text + at, sizeof text - (size_t)at, "%s%s", at ? ", " : "", one);
            }
            n = pad ? 0 : controls_mouse_of(which, all, 4);
            for (int i = 0; i < n && at < 200; i++)
                at += snprintf(text + at, sizeof text - (size_t)at, "%s%s", at ? ", " : "", controls_mouse_name(all[i]));
            if (which == waiting_for && pad == waiting_pad)
                snprintf(text, sizeof text, "%s", pad ? SAY("Press a button…", "Appuie sur un bouton…")
                         : off ? SAY("Click or wheel…", "Clique ou tourne la molette…")
                               : SAY("Press a key or click…", "Appuie sur une touche ou clique…"));
            ui_text(keys_buttons[pad][which], text[0] ? text : "—");
        }
    for (int i = 0; i < MOUSE_INPUTS; i++) {
        int row = 0;
        for (int which = 0; which < CONTROLS; which++) {
            int all[MOUSE_INPUTS], n = controls_mouse_of(which, all, MOUSE_INPUTS);
            while (n--)
                if (all[n] == i)
                    row = which + 1;
        }
        ui_set(mouse_menus[i], row);
    }
    ui_set(alone_box, controls_mouse_alone);
    for (int i = 0; i < 2; i++)
        ui_set(stick_menus[i], controls_stick[i]);
}

static void say_usual_line(void)
{
    char text[400];
    if (!side)
        snprintf(text, sizeof text, "%s%s", SAY("Click a box, then press the key you want, or click, or turn the wheel.",
                                                "Clique sur une case, puis appuie sur la touche voulue, ou clique, ou tourne la molette."),
                 !listed_count ? "" : SAY("\nOnly the device chosen above plays: not the controller now.",
                                          "\nSeul le périphérique choisi en haut joue : pas la manette pour l'instant."));
    else
        snprintf(text, sizeof text, "%s%s", SAY("Click a box, then press a button of the controller.",
                                                "Clique sur une case, puis appuie sur un bouton de la manette."),
                 SAY("\nOnly the device chosen above plays: not the keyboard and mouse now.",
                     "\nSeul le périphérique choisi en haut joue : pas le clavier ni la souris pour l'instant."));
    ui_text(keys_line, text);
}

static void stop_waiting(void)
{
    if (waiting_for >= 0)
        ui_main_button(play_button, 1);
    waiting_for = -1;
    show_controls();
    say_usual_line();
}

static void chosen(void)
{
    if (!controls_save(keys_note))
        fprintf(stderr, "kh_eu: cannot write %s\n", keys_note);
    stop_waiting();
}

static void begin_choice(int number)
{
    waiting_for = number % 100;
    waiting_pad = number / 100;
    held_before = seen_buttons();
    show_controls();
    ui_text(keys_line, waiting_pad
        ? SAY("A button or a direction of the cross; of a stick when it is set to \"Buttons\".\nEscape: leave it as it is.",
              "Un bouton ou une direction de la croix ; d'un stick s'il est réglé sur « Touches ».\nÉchap : ne rien changer.")
        : controls_off_keyboard(waiting_for)
            ? SAY("This one is on the mouse, no longer on the keyboard: right click, wheel click or the wheel.\nEscape: leave it as it is.",
                  "Celle-ci est sur la souris, plus au clavier : clic droit, clic molette ou molette.\nÉchap : ne rien changer.")
            : SAY("A key, right click, wheel click or the wheel. A click is added to the key.\nEscape: leave it as it is.",
                  "Une touche, clic droit, clic molette ou molette. Un clic s'ajoute à la touche.\nÉchap : ne rien changer."));
    ui_main_button(play_button, 0); /* Return can be chosen too */
    ui_listen();
}

void app_waiting_key(int code)
{
    if (waiting_for < 0)
        return;
    if (code == 53) {
        stop_waiting();
    } else if (!waiting_pad && controls_key_allowed(code) && !controls_off_keyboard(waiting_for)) {
        controls_choose_key(waiting_for, code);
        chosen();
    }
}

void app_waiting_mouse(int input)
{
    if (waiting_for < 0 || waiting_pad || input < 0)
        return;
    controls_choose_mouse(waiting_for, input);
    chosen();
}

/* By its place in the menu: 0 the keyboard and mouse, then the controllers. */
static void show_side(int at)
{
    side = at > 0;
    shown_pad = side ? listed[at - 1] : -1;
    for (int i = 0; i < 2; i++)
        for (int k = 0; k < side_count[i]; k++)
            ui_show(side_parts[i][k], i == side);
    ui_set(device_menu, at);
    stop_waiting();
}

/* The menu: the keyboard and mouse always, then each controller connected, by
   its name. */
static void list_devices(int again)
{
    int n = pads_count() < MOST_PADS ? pads_count() : MOST_PADS, same = !again && n == listed_count, at = 0;
    for (int i = 0; i < n; i++)
        same &= listed[i] == pads_id(i);
    app_active_pad();
    if (same)
        return;
    ui_cut(device_menu, 1);
    for (int i = 0; i < n; i++) {
        char title[110];
        int length = snprintf(title, 90, "%s", pads_name(i)), like = 1;
        for (int k = 0; k < i; k++)
            like += !strcmp(pads_name(k), pads_name(i));
        if (like > 1)
            snprintf(title + (length < 89 ? length : 89), 10, " (%d)", like);
        ui_add(device_menu, title);
        listed[i] = pads_id(i);
        if (listed[i] == playing_pad)
            at = i + 1;
    }
    listed_count = n;
    show_side(at); /* the keyboard and mouse again when that one is gone */
}

static void choose_control(int command, int value)
{
    if (command >= DO_CHOICE) {
        begin_choice(command - DO_CHOICE);
        return;
    }
    if (command == DO_DEVICE) {
        value = value > 0 && value <= listed_count ? value : 0;
        choose_device(-1);
        for (int i = 0; value && i < pads_count(); i++)
            if (pads_id(i) == listed[value - 1])
                choose_device(i);
        show_side(value);
        return;
    }
    if (command == DO_ALONE)
        controls_mouse_alone = !controls_mouse_alone;
    else if (command == DO_DELIVERED)
        controls_reset_only(side);
    else if (command >= DO_MOUSE)
        controls_set_mouse(command - DO_MOUSE, value - 1);
    else
        controls_stick[(command - DO_STICK) & 1] = value >= 0 && value < STICK_USES ? value : STICK_DIRECTIONS;
    chosen();
}

static Part on_side(int is, Part part)
{
    if (side_count[is] < 40)
        side_parts[is][side_count[is]++] = part;
    return part;
}

static void make_controls_page(void)
{
    enum { ROW = 28, TOP = 48, RIGHT_X = 424 };
    Part in = ui_page(PAGE_KEYS);
    side_count[0] = side_count[1] = 0;
    ui_label(in, 18, 14, 95, 20, SAY("Device", "Périphérique"), PLAIN);
    device_menu = ui_menu(in, 112, 11, 292, DO_DEVICE);
    ui_add(device_menu, SAY("Keyboard and mouse", "Clavier et souris"));
    on_side(0, ui_label(in, RIGHT_X, 14, 230, 20, SAY("Mouse buttons", "Boutons de la souris"), PLAIN));
    on_side(1, ui_label(in, RIGHT_X, 14, 230, 20, "Sticks", PLAIN));
    for (int which = 0; which < CONTROLS; which++) {
        int y = TOP + which * ROW;
        ui_label(in, 18, y, 80, 20, controls_name(which), PLAIN);
        for (int pad = 0; pad < 2; pad++)
            keys_buttons[pad][which] = on_side(pad, ui_button(in, 104, y - 4, 300, 27, "", DO_CHOICE + 100 * pad + which));
        if (which < 2) {
            static const char *const uses[STICK_USES][2] = {{"Directions", "Directions"}, {"Pointer", "Curseur"}, {"Buttons", "Touches"}};
            on_side(1, ui_label(in, RIGHT_X, y, 100, 20, which ? SAY("Right stick", "Stick droit") : SAY("Left stick", "Stick gauche"), PLAIN));
            stick_menus[which] = on_side(1, ui_menu(in, 532, y - 3, 126, DO_STICK + which));
            for (int i = 0; i < STICK_USES; i++)
                ui_add(stick_menus[which], SAY(uses[i][0], uses[i][1]));
        } else if (which == 3) {
            on_side(1, ui_label(in, RIGHT_X, y, 230, 20, SAY("Pointer on the lower screen", "Curseur sur l'écran du bas"), PLAIN));
        } else if (which == 4) {
            on_side(1, ui_label(in, RIGHT_X, y, 70, 20, SAY("Touch", "Toucher"), PLAIN));
            keys_buttons[1][CONTROLS_TOUCH] = on_side(1, ui_button(in, 498, y - 4, 160, 27, "", DO_CHOICE + 100 + CONTROLS_TOUCH));
        }
        if (which < MOUSE_INPUTS) {
            on_side(0, ui_label(in, RIGHT_X, y, 105, 20, controls_mouse_name(which), PLAIN));
            mouse_menus[which] = on_side(0, ui_menu(in, 532, y - 3, 126, DO_MOUSE + which));
            ui_add(mouse_menus[which], "—");
            for (int i = 0; i < CONTROLS; i++)
                ui_add(mouse_menus[which], controls_name(i));
        }
    }
    on_side(0, ui_label(in, 18, 384, 640, 18, SAY("Stylus: the mouse's left button, on the lower screen", "Stylet : le clic gauche, sur l'écran du bas"),
                        PLAIN));
    keys_line = ui_label(in, 18, 404, 640, 36, "", PLAIN);
    ui_button(in, 16, 444, 160, 28, SAY("As Delivered", "Touches d'origine"), DO_DELIVERED);
    alone_box = on_side(0, ui_box(in, 192, 447, 470, SAY("A DS key given to the mouse is no longer on the keyboard",
                                                         "Une touche DS mise sur la souris n'est plus utilisable au clavier"), DO_ALONE));
}

/* --- The window as a whole ------------------------------------------------------------- */

static void show_settings(void)
{
    if (settings_made)
        show_first_pages();
}

void app_open_settings(int page)
{
    if (!settings_made) {
        const char *const names[PAGES] = {SAY("View", "Présentation"), SAY("Sound", "Son"), SAY("Controls", "Commandes")};
        ui_make_settings(app_playing ? SAY("Settings", "Réglages") : "Re:coded", names, !app_playing);
        make_first_pages(!app_playing);
        make_controls_page();
        settings_made = 1;
        waiting_for = -1;
        list_devices(1);
        show_settings();
    }
    ui_show_settings(page);
}

/* Many times a second. */
void app_tick(void)
{
    if (sound_unwritten && ++sound_unwritten > 60)
        note_sound();
    if (!settings_made)
        return;
    list_devices(0);
    if (waiting_for < 0 || !waiting_pad)
        return;
    unsigned held = seen_buttons(), fresh = held & ~held_before;
    held_before &= held;
    for (int i = 0; i < PAD_BUTTONS; i++)
        if (fresh >> i & 1) {
            controls_choose_button(waiting_for, i);
            chosen();
            return;
        }
}

/* --- Reports ---------------------------------------------------------------------------- */

int app_say_state(char *text, size_t size)
{
    char sound[160], detail[60] = "";
    int more = chosen_detail > 1;
    front_sound_state(sound, sizeof sound);
    snprintf(detail, sizeof detail, "%s%s%s%s", more && fine_colors ? " 24-bit" : "", more && crisp_lines ? " smoothing" : "",
             more && smooth_moves ? " 60fps" : "", is_wide() ? " wide" : "");
    return snprintf(text, size, "3D x %d%s, %d pictures/s, processor %d%%\nsound: %s; volume %d%s\nlower screen %.0f,%.0f %.0fx%.0f\nkeys: %03x\n",
                    chosen_detail, detail, front_rate(), front_load(), sound, sound_level, sound_on ? "" : " (off)", places[1].x, places[1].y,
                    places[1].w, places[1].h, held_now);
}
