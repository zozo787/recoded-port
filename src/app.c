/*
 * What the applications do, whatever the system: see app.h.
 */
#include "app.h"

#include "files.h"
#include "gpu.h"
#include "journal.h"
#include "runtime_native.h"
#include "saved_game.h"
#include "update.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int app_playing;
char app_folder[700], app_save[800], app_log[800], app_rom[800];
static char log_before[810]; /* the log that was full */
static char rom_chosen[800]; /* app_rom, also when it is not there this time */

#define THE_END "the end"
static int old_choices, ended_badly, language_chosen; /* the settings were in several files; the last time did not end well; 0: the system's */
static int settings_made; /* the window */
static void begin_journal(void), keep_journal(void), say_what_went_on(void), say_all(void), show_state(void);

/* A part of the settings (settings.h). */
static int keep(const char *part, const char *lines)
{
    char was[SETTINGS_PART], changed[600] = "";
    size_t said = 0;
    settings_part(part, was);
    for (const char *line = lines; *line;) { /* what changes, but not where the ROM is: its folder may bear the player's name */
        size_t n = strcspn(line, "\n");
        int same = 0;
        for (const char *old = was; *old && !same; old += strcspn(old, "\n"), old += *old != 0)
            same = strcspn(old, "\n") == n && !strncmp(old, line, n);
        if (n && !same && strncmp(line, "rom ", 4) && said + n + 3 < sizeof changed)
            said += (size_t)snprintf(changed + said, sizeof changed - said, " %.*s;", (int)n, line);
        line += n;
        line += *line != 0;
    }
    if (said)
        journal_note("now [%s]%s", part, changed);
    int kept = settings_keep(part, lines);
    if (!kept)
        journal_note("the settings cannot be written");
    return kept;
}

static void show_settings(void), choose_control(int command, int value), chosen(void);

/* --- Files ---------------------------------------------------------------------- */

/* The log of the times before: whether the last one came to its end, and 0.37 let
   the system write there where the player's folder is. Gives its size. */
static long look_at_log(const char *path)
{
    FILE *f = khn_fopen(path, "rb");
    if (!f)
        return 0;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    rewind(f);
    char *all = size > 0 && size < 16 << 20 ? malloc((size_t)size + 1) : 0;
    size_t n = all ? fread(all, 1, (size_t)size, f) : 0;
    fclose(f);
    if (!all)
        return size;
    all[n] = 0;
    const char *start = 0; /* of the last time: a log from before 0.37 says neither */
    for (const char *at = all; (at = strstr(at, "\n======== ")); at++)
        start = at;
    ended_badly = start && !strstr(start, THE_END);
    if (strlen(all) == n && journal_clean(all))
        files_write(path, all, strlen(all));
    free(all);
    return size;
}

void app_name_files(const char *folder, const char *between, const char *log)
{
    snprintf(app_folder, sizeof app_folder, "%s", folder);
    snprintf(app_save, sizeof app_save, "%s%srecoded.sav", folder, between);
    snprintf(app_log, sizeof app_log, "%s", log);
    snprintf(log_before, sizeof log_before, "%.*s-before.log", (int)strlen(log) - 4, log);
    old_choices = settings_open(folder, between);
    look_at_log(log_before);
    if (look_at_log(app_log) > 3 << 20) /* it goes on from one start to the next, up to a size */
        khn_put_in_place(app_log, log_before);
}

/* What the player chose about the ROM and the language, together. */
static void keep_game(void)
{
    char lines[SETTINGS_PART];
    snprintf(lines, sizeof lines, "%s%s%slanguage %s\n", *rom_chosen ? "rom " : "", rom_chosen, *rom_chosen ? "\n" : "", language_chosen ? language_codes[language_chosen] : "system");
    keep("game", lines);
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

/* The whole ROM is read beside the rest: the launcher does not wait for it. */
enum { ROM_UNREAD, ROM_READING, ROM_ORIGINAL, ROM_OTHER, ROM_TURN };
static _Atomic int rom_read; /* one of these, and ROM_TURN for each one before: only the last one's result counts */
static int rom_shown;        /* what the window says of it */

static int rom_is(void)
{
    return rom_read % ROM_TURN;
}

typedef struct {
    int turn;
    char path[sizeof app_rom];
} RomToRead;

static void *read_rom(void *given)
{
    RomToRead *rom = given;
    int is = files_rom_is_original(rom->path) ? ROM_ORIGINAL : ROM_OTHER, reading = rom->turn + ROM_READING;
    atomic_compare_exchange_strong(&rom_read, &reading, rom->turn + is);
    free(rom);
    return 0;
}

static void start_reading_rom(void)
{
    pthread_t thread;
    RomToRead *rom = malloc(sizeof *rom);
    if (!rom)
        return;
    rom->turn = rom_read - rom_is() + ROM_TURN;
    memcpy(rom->path, app_rom, sizeof app_rom);
    rom_read = rom->turn + ROM_READING;
    if (pthread_create(&thread, 0, read_rom, rom)) {
        rom_read = rom->turn + ROM_UNREAD;
        free(rom);
        return;
    }
    pthread_detach(thread);
}

int app_take_rom(const char *path)
{
    if (strlen(path) >= sizeof app_rom || app_check_rom(path))
        return 0;
    memmove(app_rom, path, strlen(path) + 1);
    strcpy(rom_chosen, app_rom);
    keep_game();
    start_reading_rom();
    show_settings();
    return 1;
}

int app_offer_rom(const char *path, int again)
{
    if (app_take_rom(path))
        return 1;
    int next = sys_ask(app_check_rom(path) == 2 ? say("This is not the right game.")
                                                : say("This file cannot be read."),
                       say("The European cartridge of Kingdom Hearts Re:coded is needed (code BK9P), as an unpacked .nds file."),
                       again ? say("Choose another file") : "OK", again ? say("Cancel") : 0);
    return again && next ? -1 : 0;
}

/* Ask for the ROM; 0 when the player gives up. */
static int choose_rom(void)
{
    char path[sizeof app_rom];
    while (sys_choose_file(path, sizeof path, FILE_ROM)) {
        int is = app_offer_rom(path, 1);
        if (is >= 0)
            return is;
    }
    return 0;
}

/* What there is to go on with: SAVE_EMPTY also when there is no file. */
static int own_save(unsigned char save[SAVE_SIZE])
{
    int is = files_read_save(app_save, save);
    return is == 1 ? SAVE_EMPTY : is ? SAVE_DAMAGED : files_judge_save(save);
}

void app_first_save(void)
{
    static unsigned char save[SAVE_SIZE];
    char beside[sizeof app_rom + 8];
    size_t n = strlen(app_rom);
    FILE *there = khn_fopen(app_save, "rb");
    if (there)
        fclose(there);
    if (there || getenv("KH_SAVE") || n < 4 || (strcmp(app_rom + n - 4, ".nds") && strcmp(app_rom + n - 4, ".NDS")))
        return;
    snprintf(beside, sizeof beside, "%.*s.sav", (int)n - 4, app_rom);
    if (!files_read_save(beside, save) && files_write(app_save, save, sizeof save))
        journal_note("the save starts as a copy of the one beside the ROM");
}

/* A game of a save, in three lines. */
static void say_game(const unsigned char save[SAVE_SIZE], int game, char lines[3][240])
{
    static const char *const difficulties[] = {"Beginner", "Standard", "Proud", "Critical"};
    SavedGame is;
    char level[40] = "", munny[40];
    saved_games_name(app_rom, language);
    saved_game_look(save, game, &is);
    lines[1][0] = lines[2][0] = 0;
    if (is.is == SAVE_EMPTY || is.is == SAVE_DAMAGED) {
        snprintf(lines[0], 240, "%d. %s", game + 1, is.is == SAVE_EMPTY ? say("No game") : say("Damaged game"));
        return;
    }
    if (is.level) {
        snprintf(level, sizeof level, say("Level %d"), is.level);
        strcat(level, " · ");
    }
    snprintf(munny, sizeof munny, say("%d munny"), (int)is.munny);
    snprintf(lines[0], 240, "%d. %s", game + 1, *is.place ? is.place : say("Saved game"));
    snprintf(lines[1], 240, "%s%u:%02u:%02u · %s", level, is.seconds / 3600, is.seconds / 60 % 60, is.seconds % 60, munny);
    snprintf(lines[2], 240, "%s%s%s", say(difficulties[is.difficulty]), is.finished ? " · " : "", is.finished ? say("Story finished") : "");
}

/* The launcher's only: the game holds its own save from its beginning on. */
static void import_save(void)
{
    static unsigned char save[SAVE_SIZE], now[SAVE_SIZE];
    char path[sizeof app_save];
    for (;;) {
        if (!sys_choose_file(path, sizeof path, FILE_SAVE))
            return;
        int is = files_read_save(path, save), judged = is ? SAVE_EMPTY : files_judge_save(save);
        if (judged == SAVE_GOOD || judged == SAVE_ONE_COPY)
            break;
        if (judged == SAVE_DAMAGED) {
            if (!sys_ask(say("This save is damaged."), say("The game cannot read all that it holds."), say("Import it anyway"), say("Cancel")))
                return;
            break;
        }
        if (!sys_ask(is == 1 ? say("This file cannot be read.") : is ? say("This is not a save of this game.") : say("There is no game in this save."),
                     say("A .sav file of 64 KB is needed, from the European cartridge or from an emulator (not a save state)."),
                     say("Choose another file"), say("Cancel")))
            return;
    }
    if (own_save(now) != SAVE_EMPTY) {
        char more[1200], lines[3][240];
        int n = snprintf(more, sizeof more, "%s\n\n%s", say("The one you have in Re:coded will be lost. To keep it, export it first."), say("The one to import:"));
        for (int game = 0; game < 2; game++) {
            say_game(save, game, lines);
            n += snprintf(more + n, sizeof more - (size_t)n, "\n%s%s%s", lines[0], *lines[1] ? " · " : "", lines[1]);
        }
        if (!sys_ask(say("Replace your save?"), more, say("Replace it"), say("Cancel")))
            return;
    }
    if (files_write(app_save, save, sizeof save))
        sys_ask(say("The save is imported."), say("It will be there when you click Play."), "OK", 0);
    else
        sys_ask(say("The save cannot be written."), say("Nothing has changed. The disk may be full, or the folder protected."), "OK", 0);
    show_settings();
}

static void export_save(void)
{
    static unsigned char save[SAVE_SIZE];
    char path[sizeof app_save];
    khn_wait_for_save();
    int is = own_save(save);
    if (is == SAVE_EMPTY) {
        sys_ask(say("There is no save yet."), say("Save in the game first, or import one."), "OK", 0);
        return;
    }
    if (is == SAVE_DAMAGED
        && !sys_ask(say("This save is damaged."), say("The game cannot read all that it holds."), say("Export it anyway"), say("Cancel")))
        return;
    if (!sys_choose_file(path, sizeof path, FILE_COPY))
        return;
    khn_wait_for_save(); /* the game has gone on meanwhile */
    if (files_read_save(app_save, save) != 1 && files_write(path, save, sizeof save))
        sys_ask(say("The save is exported."), path, "OK", 0);
    else
        sys_ask(say("The save cannot be written."), say("Nothing has changed. The disk may be full, or the folder protected."), "OK", 0);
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
    char lines[SETTINGS_PART];
    settings_part("device", lines);
    if (settings_line(lines, "name", chosen_pad, sizeof chosen_pad)) {
        const char *english = unsay(chosen_pad); /* until 0.28 it was noted in the player's language */
        if (english != chosen_pad)
            snprintf(chosen_pad, sizeof chosen_pad, "%s", english);
    }
}

static void keep_device(void)
{
    char line[120];
    snprintf(line, sizeof line, "name %s\n", chosen_pad);
    keep("device", line);
}

static void choose_device(int i) /* -1 the keyboard and mouse */
{
    playing_pad = i < 0 ? -1 : pads_id(i);
    snprintf(chosen_pad, sizeof chosen_pad, "%s", i < 0 ? "" : pads_name(i));
    keep_device();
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

/* --- The language ------------------------------------------------------------------- */

/* One for the application and for the game, which the console told which
   (boot.c): KH_LANGUAGE when it is given, the player's choice, the system's. */
static void take_language(int which)
{
    char number[2] = {(char)('0' + which), 0};
    language = which;
    khn_setenv("KH_LANGUAGE", number);
}

static void read_language(void)
{
    char code[8] = "", lines[SETTINGS_PART];
    const char *given = getenv("KH_LANGUAGE");
    int which = given && *given > '0' && *given <= '0' + LANGUAGES ? *given - '0' : 0;
    settings_part("game", lines);
    language_chosen = settings_line(lines, "language", code, sizeof code) ? language_of(code) : 0;
    which = which ? which : language_chosen;
    which = which ? which : sys_language();
    take_language(which ? which : ENGLISH);
}

/* The launcher is made again in it; the game reads it when it starts. */
static void choose_language(int which)
{
    if (which < ENGLISH || which > LANGUAGES || which == language)
        return;
    if (app_playing && !sys_ask(say("Change the language?"), say("The game starts again in the new language. What was not saved in the game is lost."),
                                say("Change it"), say("Go on playing"))) {
        show_settings();
        return;
    }
    take_language(which);
    language_chosen = which;
    keep_game();
    if (app_playing) {
        sys_start_again(1);
        return;
    }
    sys_words();
    settings_made = 0;
    ui_drop_settings();
    app_open_settings(PAGE_PICTURE);
}

/* --- New versions --------------------------------------------------------------------- */

/* The launcher asks GitHub for the last release when it opens, beside the rest, and
   whenever the player asks. It puts it in the place of this one, unless the player
   wants no automatic updates, and opens again when nobody plays; else the next start
   is the new one. A version is only put there once: if this one is still here after
   it, the player is given the page.
   Only the window's thread starts a search, when none goes on: until its end, that
   search alone writes to "update" and to update_is. */
static int updates_on = 1;
static char put_version[16];
enum { UPDATE_NONE, UPDATE_LOOKING, UPDATE_LATEST, UPDATE_UNREACHED, UPDATE_COMING, UPDATE_THERE, UPDATE_BY_HAND };
static _Atomic int update_is, update_asked; /* asked by the player, who is then told what comes of it in any case */
static int update_shown, update_seen; /* what the window says of it, and for how many ticks */
static Update update;

static int note_updates(void)
{
    char line[60];
    snprintf(line, sizeof line, "install %s%s%s\n", updates_on ? "on" : "off", *put_version ? " " : "", put_version);
    return keep("updates", line);
}

static void read_updates(void)
{
    char word[8] = "", is[40] = "", lines[SETTINGS_PART];
    settings_part("updates", lines);
    settings_line(lines, "install", is, sizeof is);
    sscanf(is, "%7s %15s", word, put_version);
    updates_on = strcmp(word, "off") != 0;
    if (*put_version && !update_is_newer(put_version, KH_VERSION)) { /* it is there: an older one put back later may be replaced again */
        *put_version = 0;
        note_updates();
    }
}

static int find_update(void)
{
    char path[800], place[1000];
    sys_place(place, sizeof place);
    if (*place)
        update_tidy(place);
    if (!updates_on && !update_asked)
        return UPDATE_NONE;
    snprintf(path, sizeof path, "%s/update%s", app_folder, strrchr(update_ending, '.'));
    int found = update_search(path, update_ask, &update);
    if (found == UPDATE_NOT_KNOWN)
        return UPDATE_UNREACHED;
    if (!update_is_newer(update.version, KH_VERSION))
        return UPDATE_LATEST;
    int again = !strcmp(update.version, put_version);
    if (again)
        journal_note("version %s was put there already, but this is %s", update.version, KH_VERSION);
    if (found != UPDATE_PACKAGE || !updates_on || (update_asked && app_playing) || !*place || again || !update_can_put(place))
        return UPDATE_BY_HAND;
    update_is = UPDATE_COMING;
    int put = 0;
    if (update_fetch(update.address, path, update.size) && update_is_whole(path, &update)) {
        put = update_put(path, place);
        if (put)
            strcpy(put_version, update.version);
        note_updates();
    }
    khn_put_in_place(path, 0);
    journal_note("version %s: %s", update.version, put ? "installed" : "not installed");
    return put ? UPDATE_THERE : UPDATE_BY_HAND;
}

static void *look_for_update(void *unused)
{
    update_is = find_update();
    return 0;
}

static void start_looking(void)
{
    pthread_t thread;
    update_is = UPDATE_LOOKING;
    if (pthread_create(&thread, 0, look_for_update, 0))
        update_is = UPDATE_UNREACHED;
    else
        pthread_detach(thread);
}

static int can_look(void)
{
    return update_is != UPDATE_COMING && update_is != UPDATE_THERE && !(update_is == UPDATE_LOOKING && update_asked);
}

static void ask_for_update(void)
{
    if (app_playing || !can_look())
        return;
    journal_note("a new version is looked for, as the player asks");
    update_asked = 1;
    if (update_is != UPDATE_LOOKING) /* else the one that goes on answers */
        start_looking();
}

static void say_update(char *text, size_t size)
{
    *text = 0;
    if (update_shown >= UPDATE_COMING)
        snprintf(text, size, update_shown == UPDATE_COMING ? say("Version %s: downloading…")
                 : update_shown == UPDATE_THERE ? say("Version %s installed: opening it…") : say("Version %s is out."), update.version);
    else if (update_asked && update_shown != UPDATE_NONE)
        snprintf(text, size, "%s", update_shown == UPDATE_LOOKING ? say("Looking for a new version…")
                 : update_shown == UPDATE_LATEST ? say("You have the latest version.") : say("GitHub could not be reached: try again later."));
}

/* --- The choices ---------------------------------------------------------------------- */

static int sound_unwritten, keys_unwritten; /* a slider moves */

static void note_sound(void)
{
    char lines[SETTINGS_PART];
    write_sound(lines);
    if (sound_unwritten)
        keep("sound", lines);
    sound_unwritten = 0;
}

static void note_detail(void)
{
    char lines[SETTINGS_PART];
    write_detail(lines);
    keep("picture", lines);
}

static void note_keys(void)
{
    char lines[SETTINGS_PART];
    controls_say(lines, sizeof lines);
    keep("keys", lines);
    keys_unwritten = 0;
}

void app_read_choices(void)
{
    char lines[SETTINGS_PART];
    settings_part("game", lines);
    settings_line(lines, "rom", rom_chosen, sizeof rom_chosen);
    strcpy(app_rom, rom_chosen);
    read_language();
    read_updates();
    controls_reset();
    settings_part("keys", lines);
    controls_read(lines);
    read_device();
    settings_part("picture", lines);
    read_detail(lines);
    settings_part("sound", lines);
    read_sound(lines);
    set_detail();
    set_volume();
    if (old_choices) { /* a file for each, until 0.36 */
        keep_game();
        note_updates();
        note_keys();
        keep_device();
        note_detail();
        sound_unwritten = 1;
        note_sound();
        settings_drop_old();
    }
    if (*app_rom && app_check_rom(app_rom))
        app_rom[0] = 0;
    begin_journal();
}

void app_before_leaving(void)
{
    note_sound();
    if (keys_unwritten)
        note_keys();
    khn_wait_for_save();
    say_what_went_on();
    say_all();
    journal_note(THE_END);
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
    const char *name;
} switches[] = {
    {DO_FINE, &fine_colors, "24-bit Colours"},
    {DO_CRISP, &crisp_lines, "Texture and Text Smoothing"},
    {DO_SMOOTH, &smooth_moves, "60 FPS"},
    {DO_SIDE, &side_by_side, "Screens Side by Side"},
    {DO_WIDE, &wide_view, "Upper Screen in 16:9"},
    {DO_LOWER, &wide_lower, "Lower Screen in 16:9"},
    {DO_STRETCH, &stretch_flat, "In 16:9, Stretch Menus and Dialogues"},
    {DO_CORNER, &lower_in_corner, "Upper in 16:9: Lower Screen in its Corner"},
    {DO_HIDDEN, &lower_hidden, "Upper in 16:9: Hide the Lower Screen"},
    {DO_RATE, &show_rate, "Show the FPS"},
    {DO_FULL, &full_view, "Full Screen"},
    {DO_SOUND, &sound_on, "Sound On"}};
enum { SWITCHES = sizeof switches / sizeof switches[0], PICTURE_SWITCHES = 10, LEFT_SWITCHES = 3 };
static const int engines[3] = {DRAW_SYSTEM, DRAW_VULKAN, DRAW_PROCESSOR}; /* as the lists have them */
static const int details[3] = {1, 2, 4}, sizes[4] = {2, 3, 4, 6};

static const struct {
    int command;
    const char *name;
} titles[] = {{DO_DETAIL + 1, "3D Resolution: Native (DS)"}, {DO_DETAIL + 2, "3D Resolution × 2"},
              {DO_DETAIL + 4, "3D Resolution × 4"},
              {DO_SIZE + 2, "Normal Size"}, {DO_SIZE + 3, "Size × 1.5"},
              {DO_SIZE + 4, "Size × 2"}, {DO_SIZE + 6, "Size × 3"},
              {DO_SETTINGS, "Settings…"}, {DO_KEYS, "Controls…"}, {DO_VOLUME, "Volume…"},
              {DO_LAUNCHER, "Back to the Launcher…"}, {DO_QUIT, "Quit Re:coded"}, {DO_ROM, "Choose another ROM…"},
              {DO_FOLDER, "Folder of the Save"}, {DO_EXPORT, "Export the Save…"}, {DO_LATEST, "Latest Version…"},
              {DO_LOUDER, "Louder"},
              {DO_SOFTER, "Softer"}, {DO_STATE, "Diagnosis"}};

static const char *engine_name(int engine)
{
    return engine == DRAW_SYSTEM ? gpu_system.name : engine == DRAW_VULKAN ? "Vulkan" : say("Software Rendering");
}

const char *app_title(int command)
{
    static char engine[80];
    if (command >= DO_ENGINE && command <= DO_ENGINE + DRAW_VULKAN) {
        snprintf(engine, sizeof engine, say("3D Engine: %s"), engine_name(command - DO_ENGINE));
        return engine;
    }
    for (int i = 0; i < SWITCHES; i++)
        if (switches[i].command == command)
            return say(switches[i].name);
    for (unsigned i = 0; i < sizeof titles / sizeof titles[0]; i++)
        if (titles[i].command == command)
            return say(titles[i].name);
    return "";
}

int app_is_on(int command)
{
    for (int i = 0; i < SWITCHES; i++)
        if (switches[i].command == command)
            return *switches[i].value;
    return command == DO_DETAIL + chosen_detail || command == DO_ENGINE + chosen_engine; /* the window can have any size: none has a tick */
}

/* Whether a choice changes anything with the others as they are. */
static int matters(int command)
{
    switch (command) {
    case DO_FINE: case DO_CRISP: case DO_SMOOTH: case DO_PICK_ENGINE: return chosen_detail > 1;
    case DO_SIDE: return !is_wide() || (!lower_in_corner && !lower_hidden);
    case DO_STRETCH: return is_wide() || wide_lower;
    case DO_CORNER: return is_wide() && !lower_hidden;
    case DO_HIDDEN: return is_wide();
    }
    return 1;
}

static void original_settings(void)
{
    if (!sys_ask(say("Put every setting back as it was at first?"), say("Picture, window, sound, keys and controllers. The ROM, the save and the language stay."),
                 say("Put them back"), say("Cancel")))
        return;
    read_detail(""); /* what they are without a choice */
    read_sound("");
    sound_unwritten = 1;
    note_sound();
    updates_on = 1;
    note_updates();
    controls_reset();
    chosen();
    if (app_playing)
        sys_full(0);
}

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
        else if (sys_ask(say("Back to the launcher?"),
                         say("The game stops. What was not saved in the game is lost."),
                         say("Back to the launcher"), say("Go on playing")))
            sys_start_again(0);
        return;
    case DO_FOLDER: sys_open_folder(); return;
    case DO_IMPORT:
        if (!app_playing)
            import_save();
        return;
    case DO_EXPORT: export_save(); return;
    case DO_LATEST: sys_open_page(UPDATE_PAGE); return;
    case DO_STATE: show_state(); return;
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
    case DO_UPDATES:
        updates_on = !updates_on;
        note_updates();
        show_settings();
        return;
    case DO_LOOK:
        ask_for_update();
        show_settings();
        return;
    case DO_SOUND: sound_on = !sound_on; sound_unwritten = 1; note_sound(); break;
    case DO_LOUDER: set_level((sound_on ? sound_level : 0) + 10); break;
    case DO_SOFTER: set_level((sound_on ? sound_level : 0) - 10); break;
    case DO_LEVEL: set_level(value); break;
    case DO_ORIGINAL: original_settings(); fit = 1; break;
    case DO_LANGUAGE: choose_language(value + 1); return;
    case DO_PICK_DETAIL: chosen_detail = details[value > 0 && value < 3 ? value : 0]; break;
    case DO_PICK_ENGINE: chosen_engine = engines[value > 0 && value < 3 ? value : 0]; break;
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
        } else if (command >= DO_ENGINE) {
            chosen_engine = command - DO_ENGINE;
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
        note_detail();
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
    note_detail();
    sys_menus();
    show_settings();
}

/* --- The settings' window: the game, the picture, the sound ------------------------------ */

static Part update_line, update_button, updates_box, look_button;
static Part rom_line, rom_state, rom_button, save_state, game_lines[2][3], play_button;
static Part detail_menu, engine_menu, size_menu, language_menu, switch_boxes[SWITCHES], level_label, level_slider;

static void make_first_pages(int first)
{
    Part in = ui_page(-1);
    ui_label(in, 92, 12, 420, 28, TITLE, LARGE);
    rom_line = ui_label(in, 92, 42, 410, 20, "", PLAIN);
    rom_state = ui_label(in, 92, 61, 410, 20, "", PLAIN);
    rom_button = ui_button(in, 520, 43, 164, 28, "", DO_ROM);
    ui_label(in, 606, 16, 80, 18, "version " KH_VERSION, PLAIN);
    if (first) {
        ui_button(in, 14, 622, 130, 30, say("Quit"), DO_QUIT);
        play_button = ui_button(in, 524, 618, 162, 36, say("Play"), DO_PLAY);
        update_line = ui_label(in, 160, 628, 350, 20, "", PLAIN);
        update_button = ui_button(in, 390, 622, 120, 30, say("Download…"), DO_LATEST);
    } else {
        ui_label(in, 20, 628, 480, 20, say("The game goes on; a change is seen at once."), PLAIN);
        play_button = ui_button(in, 554, 622, 132, 30, say("Close"), DO_CLOSE);
    }
    ui_main_button(play_button, 1);

    in = ui_page(PAGE_PICTURE);
    ui_label(in, 18, 16, 120, 20, say("3D resolution"), STRONG);
    detail_menu = ui_menu(in, 18, 42, 116, DO_PICK_DETAIL);
    ui_label(in, 144, 16, 164, 20, say("3D engine"), STRONG);
    engine_menu = ui_menu(in, 144, 42, 164, DO_PICK_ENGINE);
    for (int i = 0; i < 3; i++)
        ui_add(engine_menu, engine_name(engines[i]));
    for (int i = 0; i < 3; i++)
        ui_add(detail_menu, i == 0 ? say("Native (DS)") : i == 1 ? "× 2" : "× 4");
    ui_label(in, 18, 188, 300, 20, say("Window"), STRONG);
    size_menu = ui_menu(in, 18, 214, 290, DO_PICK_SIZE);
    for (int i = 0; i < 4; i++)
        ui_add(size_menu, app_title(DO_SIZE + sizes[i]));
    ui_label(in, 345, 16, 300, 20, say("Screens"), STRONG);
    for (int i = 0; i < PICTURE_SWITCHES; i++)
        switch_boxes[i] = ui_box(in, i < LEFT_SWITCHES ? 18 : 345, i < LEFT_SWITCHES ? 76 + i * 26 : 42 + (i - LEFT_SWITCHES) * 28,
                                 i < LEFT_SWITCHES ? 310 : 320,
                                 app_title(switches[i].command), switches[i].command);
    switch_boxes[PICTURE_SWITCHES] = ui_box(in, 18, 252, 310, app_title(DO_FULL), DO_FULL);
    ui_label(in, 345, 246, 320, 20, say("Greyed: no effect with the current choices."), PLAIN);

    ui_label(in, 18, 300, 300, 20, say("Language"), STRONG);
    language_menu = ui_menu(in, 18, 326, 290, DO_LANGUAGE);
    for (int i = ENGLISH; i <= LANGUAGES; i++)
        ui_add(language_menu, language_names[i]);
    ui_label(in, 18, 360, 310, 20, first ? say("For the launcher and the game.") : say("To change it, the game starts again."), PLAIN);

    updates_box = ui_box(in, 18, first ? 388 : 396, 310, say("Automatic Updates"), DO_UPDATES);
    if (first)
        look_button = ui_button(in, 16, 412, 220, 28, say("Check for Updates"), DO_LOOK);

    ui_label(in, 345, 300, 300, 20, say("Save"), STRONG);
    if (first)
        ui_button(in, 345, 324, 150, 28, say("Import…"), DO_IMPORT);
    ui_button(in, first ? 505 : 345, 324, 150, 28, say("Export…"), DO_EXPORT);
    if (first)
        save_state = ui_label(in, 345, 358, 325, 20, "", PLAIN);
    for (int i = 0; first && i < 6; i++)
        game_lines[i / 3][i % 3] = ui_label(in, i % 3 ? 361 : 345, 382 + i * 18 + i / 3 * 8, i % 3 ? 309 : 325, 18, "", PLAIN);
    if (!first)
        ui_label(in, 345, 360, 325, 20, say("To import one, go back to the launcher."), PLAIN);
    ui_button(in, 16, 444, 220, 28, say("Original Settings…"), DO_ORIGINAL);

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
        snprintf(text, sizeof text, say("Game: %s"), name);
    else
        snprintf(text, sizeof text, "%s", say("Choose your copy of the European game (.nds) to begin."));
    ui_text(rom_line, text);
    rom_shown = rom_is();
    ui_text(rom_state, !*name || rom_shown == ROM_UNREAD ? "" : rom_shown == ROM_READING ? say("Checking the ROM…")
                       : rom_shown == ROM_ORIGINAL ? say("ROM intact") : say("ROM damaged or modified: the game may stop"));
    ui_text(rom_button, *name ? say("Change ROM…") : say("Choose the ROM…"));
    if (!app_playing) { /* the game writes to it as it goes */
        static unsigned char save[SAVE_SIZE];
        app_first_save();
        int is = own_save(save);
        ui_text(save_state, is == SAVE_EMPTY ? say("There is no save yet.") : is == SAVE_GOOD ? say("Your save is intact.")
                            : is == SAVE_ONE_COPY ? say("One copy is damaged: the other one is used.") : say("Your save is damaged."));
        for (int game = 0; game < 2; game++) {
            char lines[3][240];
            say_game(save, game, lines);
            for (int i = 0; i < 3; i++)
                ui_text(game_lines[game][i], is == SAVE_EMPTY ? "" : lines[i]);
        }
        ui_enable(play_button, *name != 0);
        update_shown = update_is;
        say_update(text, sizeof text);
        ui_text(update_line, text);
        ui_enable(look_button, can_look());
        ui_show(update_button, update_shown == UPDATE_BY_HAND);
    }
    for (int i = 0; i < 3; i++)
        if (details[i] == chosen_detail)
            ui_set(detail_menu, i);
    for (int i = 0; i < 3; i++)
        if (engines[i] == chosen_engine)
            ui_set(engine_menu, i);
    ui_enable(engine_menu, matters(DO_PICK_ENGINE));
    for (int i = 0; i < 4; i++)
        if (sizes[i] == chosen_size)
            ui_set(size_menu, i);
    ui_set(language_menu, language - 1);
    ui_set(updates_box, updates_on);
    for (int i = 0; i < SWITCHES; i++) {
        ui_set(switch_boxes[i], *switches[i].value);
        ui_enable(switch_boxes[i], matters(switches[i].command));
    }
    snprintf(text, sizeof text, say("Volume: %d%%"), sound_on ? sound_level : 0);
    ui_text(level_label, text);
    ui_set(level_slider, sound_on ? sound_level : 0);
}

/* --- The controls ---------------------------------------------------------------------- */

static Part keys_line, keys_buttons[2][CONTROLS + 1]; /* keyboard and mouse, controller */
static Part mouse_menus[MOUSE_INPUTS], alone_box, stick_menus[2], speed_label, speed_slider;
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
        snprintf(out, size, say("key %d"), code);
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
                snprintf(text, sizeof text, "%s", pad ? say("Press a button…")
                         : off ? say("Click or wheel…")
                               : say("Press a key or click…"));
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
    snprintf(text, sizeof text, say("Sensitivity: %d%%"), controls_pointer_speed);
    ui_text(speed_label, text);
    ui_set(speed_slider, controls_speed_place());
    ui_enable(speed_slider, controls_stick[0] == STICK_POINTER || controls_stick[1] == STICK_POINTER);
}

static void say_usual_line(void)
{
    char text[400];
    if (!side)
        snprintf(text, sizeof text, "%s%s", say("Click a box, then press the key you want, or click, or turn the wheel."),
                 !listed_count ? "" : say("\nOnly the device chosen above plays: not the controller now."));
    else
        snprintf(text, sizeof text, "%s%s", say("Click a box, then press a button of the controller."),
                 say("\nOnly the device chosen above plays: not the keyboard and mouse now."));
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
    note_keys();
    stop_waiting();
}

static void begin_choice(int number)
{
    waiting_for = number % 100;
    waiting_pad = number / 100;
    held_before = seen_buttons();
    show_controls();
    ui_text(keys_line, waiting_pad
        ? say("A button or a direction of the cross; of a stick when it is set to \"Buttons\".\nEscape: leave it as it is.")
        : controls_off_keyboard(waiting_for)
            ? say("This one is on the mouse, no longer on the keyboard: right click, wheel click or the wheel.\nEscape: leave it as it is.")
            : say("A key, right click, wheel click or the wheel. A click is added to the key.\nEscape: leave it as it is."));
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
        int length = snprintf(title, 90, "%s", say(pads_name(i))), like = 1;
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
    if (command == DO_POINTER_SPEED) {
        controls_speed_at(value);
        keys_unwritten = 1; /* as the sound's: once the slider rests */
        stop_waiting();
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
    ui_label(in, 18, 14, 95, 20, say("Device"), PLAIN);
    device_menu = ui_menu(in, 112, 11, 292, DO_DEVICE);
    ui_add(device_menu, say("Keyboard and mouse"));
    on_side(0, ui_label(in, RIGHT_X, 14, 230, 20, say("Mouse buttons"), PLAIN));
    on_side(1, ui_label(in, RIGHT_X, 14, 230, 20, say("Sticks"), PLAIN));
    for (int which = 0; which < CONTROLS; which++) {
        int y = TOP + which * ROW;
        ui_label(in, 18, y, 80, 20, controls_name(which), PLAIN);
        for (int pad = 0; pad < 2; pad++)
            keys_buttons[pad][which] = on_side(pad, ui_button(in, 104, y - 4, 300, 27, "", DO_CHOICE + 100 * pad + which));
        if (which < 2) {
            static const char *const uses[STICK_USES] = {"Directions", "Pointer", "Buttons"};
            on_side(1, ui_label(in, RIGHT_X, y, 100, 20, which ? say("Right stick") : say("Left stick"), PLAIN));
            stick_menus[which] = on_side(1, ui_menu(in, 532, y - 3, 126, DO_STICK + which));
            for (int i = 0; i < STICK_USES; i++)
                ui_add(stick_menus[which], say(uses[i]));
        } else if (which == 3) {
            on_side(1, ui_label(in, RIGHT_X, y, 230, 20, say("Pointer on the lower screen"), PLAIN));
        } else if (which == 4) {
            on_side(1, ui_label(in, RIGHT_X, y, 70, 20, say("Touch"), PLAIN));
            keys_buttons[1][CONTROLS_TOUCH] = on_side(1, ui_button(in, 498, y - 4, 160, 27, "", DO_CHOICE + 100 + CONTROLS_TOUCH));
        } else if (which == 5) {
            speed_label = on_side(1, ui_label(in, RIGHT_X, y, 230, 20, "", PLAIN));
        } else if (which == 6) {
            speed_slider = on_side(1, ui_slider(in, RIGHT_X, y - 6, 234, DO_POINTER_SPEED));
        }
        if (which < MOUSE_INPUTS) {
            on_side(0, ui_label(in, RIGHT_X, y, 105, 20, controls_mouse_name(which), PLAIN));
            mouse_menus[which] = on_side(0, ui_menu(in, 532, y - 3, 126, DO_MOUSE + which));
            ui_add(mouse_menus[which], "—");
            for (int i = 0; i < CONTROLS; i++)
                ui_add(mouse_menus[which], controls_name(i));
        }
    }
    on_side(0, ui_label(in, 18, 384, 640, 18, say("Stylus: the mouse's left button, on the lower screen"),
                        PLAIN));
    keys_line = ui_label(in, 18, 404, 640, 36, "", PLAIN);
    ui_button(in, 16, 444, 160, 28, say("As Delivered"), DO_DELIVERED);
    alone_box = on_side(0, ui_box(in, 192, 447, 470, say("A DS key given to the mouse is no longer on the keyboard"), DO_ALONE));
}

/* --- The window as a whole ------------------------------------------------------------- */

static void show_settings(void)
{
    if (settings_made)
        show_first_pages();
}

void app_open_settings(int page)
{
    static int looked;
    if (!settings_made) {
        const char *const names[PAGES] = {say("View"), say("Sound"), say("Controls")};
        ui_make_settings(app_playing ? say("Settings") : "Re:coded", names, !app_playing);
        make_first_pages(!app_playing);
        make_controls_page();
        settings_made = 1;
        waiting_for = -1;
        list_devices(1);
        if (*app_rom && rom_is() == ROM_UNREAD)
            start_reading_rom();
        if (!app_playing && !looked++)
            start_looking();
        show_settings();
    }
    ui_show_settings(page);
}

/* Many times a second. */
void app_tick(void)
{
    keep_journal();
    if (sound_unwritten && ++sound_unwritten > 60)
        note_sound();
    if (keys_unwritten && ++keys_unwritten > 60)
        note_keys();
    if (!settings_made)
        return;
    list_devices(0);
    if (rom_shown != rom_is())
        show_settings();
    if (!app_playing) {
        if (update_asked && update_is == UPDATE_NONE) /* asked while this start's was ending without one */
            start_looking();
        if (update_shown != update_is)
            show_settings();
        if (update_shown == UPDATE_THERE && waiting_for < 0 && !sys_asking && ++update_seen > 200) { /* the time to read it */
            sys_start_again(0);
            return;
        }
    }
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

/* --- Reports: the journal (journal.h) and Diagnosis --------------------------------------- */

static const char *rom_word(void)
{
    static const char *const words[] = {"not read", "being read", "original", "not like the original"};
    return *app_rom ? words[rom_is()] : "none";
}

static const char *save_word(void)
{
    static unsigned char save[SAVE_SIZE];
    static const char *const words[] = {"none", "good", "one copy damaged", "damaged"};
    return khn_writing() ? "being written" : words[own_save(save)];
}

static int say_view(char *text, size_t size)
{
    const char *const names[] = {"software rendering", gpu_system.name, "Vulkan"}; /* DRAW_PROCESSOR... */
    int more = chosen_detail > 1;
    return snprintf(text, size, "3D x %d%s%s%s%s by %s", chosen_detail, more && fine_colors ? " 24-bit" : "", more && crisp_lines ? " smoothing" : "",
                    more && smooth_moves ? " 60fps" : "", is_wide() ? " wide" : "", names[chosen_engine]);
}

/* How things are now. */
static int say_state(char *text, size_t size)
{
    char sound[160], beat[120], view[100], drawing[800];
    int pad = app_active_pad(), n;
    say_view(view, sizeof view);
    front_sound_state(sound, sizeof sound);
    front_beat_state(beat, sizeof beat);
    raster_say(drawing, sizeof drawing);
    n = snprintf(text, size, "%s, %d pictures/s, %d on screen, processor %d%%\n%s\n%srom: %s; save: %s\nsound: %s; volume %d%s\nkeys: %03x; plays: %.60s\n", view,
                 front_rate(), front_shown(), front_load(), beat, drawing, rom_word(), save_word(), sound, sound_level, sound_on ? "" : " (off)", held_now,
                 pad >= 0 ? pads_name(pad) : *chosen_pad ? "the keyboard, for its controller is not there" : "the keyboard");
    n = n < (int)size ? n : (int)size - 1;
    sys_say_now(text + n, size - (size_t)n);
    return n + (int)strlen(text + n);
}

static void show_state(void)
{
    char text[2600];
    int n = snprintf(text, sizeof text, "version %s, ", KH_VERSION);
    sys_say_machine(text + n, sizeof text - (size_t)n);
    n += (int)strlen(text + n);
    n += snprintf(text + n, sizeof text - (size_t)n, "\n");
    say_state(text + n, sizeof text - (size_t)n);
    journal_note("%s", text);
    sys_ask(say("Diagnosis"), text, "OK", 0);
}

static void say_what_went_on(void)
{
    char text[6800];
    if (!app_playing)
        return;
    int n = journal_say(text, sizeof text - 200, journal_now());
    say_state(text + n, sizeof text - (size_t)n);
    journal_note("%s", text);
}

static void say_all(void)
{
    char text[400];
    if (app_playing && journal_say_all(text, sizeof text, journal_now()))
        journal_note("%s", text);
}

/* What surrounds the game: first whether anybody sees it, which decides what counts. */
static void look_around(double now)
{
    static double looked;
    unsigned kept, missed, asked, gaps;
    journal_hidden(sys_hidden(), now);
    front_beat_counts(&kept, &missed);
    front_sound_counts(&asked, &gaps);
    journal_counts(kept, missed, asked, gaps, sound_on && sound_level > 0, now);
    if (!looked)
        looked = now + 1; /* the sound output has begun then */
    if (now - looked < 0.25)
        return;
    looked = now;
    Around is = {.battery = -1};
    sys_look(&is);
    journal_around(&is, now);
}

/* When the application starts. */
static void begin_journal(void)
{
    char machine[400], settings[1600], date[40] = "";
    time_t now = time(0);
    const struct tm *is = localtime(&now);
    if (is)
        strftime(date, sizeof date, "%Y-%m-%d %H:%M:%S", is);
    sys_say_machine(machine, sizeof machine);
    settings_say(settings, sizeof settings);
    journal_clean(settings);
    fprintf(stderr, "\n======== %s, version %s\n%s\n%s\nsave: %s\n", date, KH_VERSION, machine, settings, save_word());
    if (ended_badly)
        fprintf(stderr, "the time before did not come to its end: what is above says until when\n");
    if (old_choices)
        fprintf(stderr, "the settings of the version before are now in settings.txt\n");
}

/* Many times a second: what has changed, at once, and what went on, every ten
   seconds; every minute while nobody plays. */
static void keep_journal(void)
{
    static int rom = -1, writing, pads = -1, update_was;
    static char view_was[100];
    static double before;
    static const char *const updates[] = {"not looked for", "", "none", "not known", "coming", "there", "to be put there by the player"};
    double now = journal_now();
    char view[100];
    if (rom != rom_is()) {
        rom = rom_is();
        journal_note("rom: %s", rom_word());
    }
    if (writing != khn_writing()) {
        writing = !writing;
        journal_note(writing ? "the save is being written" : "the save is written: %s", save_word());
    }
    int update_now = update_is;
    if (update_was != update_now && update_now != UPDATE_LOOKING) {
        update_was = update_now;
        journal_note("new version: %s", updates[update_was]);
    }
    if (pads != pads_count()) {
        pads = pads_count();
        journal_note("controllers: %d", pads);
        for (int i = 0; i < pads; i++)
            journal_note("- %s", pads_name(i));
    }
    if (!app_playing)
        return;
    say_view(view, sizeof view);
    if (strcmp(view, view_was)) {
        strcpy(view_was, view);
        journal_note("now %s", view);
    }
    journal_watch(now);
    look_around(now);
    if (now - before < (journal_away() ? 60 : 10))
        return;
    before = now;
    say_what_went_on();
}
