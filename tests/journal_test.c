/* What the journal notes (../src/journal.c), with a made-up game: what a report
   needs is there, an ordinary game gives no line of its own, what nobody looks at
   is not late, and no folder of the player's is in it. */
#include <stdio.h>

static char written[200000];
static size_t length;
static int note(const char *format, ...);
#define fprintf(where, ...) note(__VA_ARGS__)
#include "../src/journal.c"
#undef fprintf
#include "check.h"

static int note(const char *format, ...)
{
    va_list more;
    va_start(more, format);
    length += (size_t)vsnprintf(written + length, sizeof written - length, format, more);
    va_end(more);
    return 0;
}

static int lines_with(const char *words)
{
    int n = 0;
    for (const char *at = written; (at = strstr(at, words)); at++)
        n++;
    return n;
}

static double now = 100;
static Told game = {.polygons = 1000, .vertices = 3000, .sight = {0, 0, 4096}, .mission = 101, .entry = 1, .world = 1, .room = 2, .progress = 8, .objective = 3, .health = 54, .full_health = 60};
static Drawn chip; /* the 3D of each picture */
static int frozen; /* the scene is not drawn */

static void pictures(int count, double took, double drawing)
{
    for (int i = 0; i < count; i++) {
        now += took;
        journal_spent(SPENT_DRAWING, drawing);
        journal_drawn(&chip);
        journal_spent(SPENT_WAITING, took > 0.005 + drawing ? took - 0.005 - drawing : 0);
        journal_picture(now);
        journal_shown(now);
        journal_watch(now);
        if (i % 2 == 0 && !frozen) {
            game.frame += 2;
            journal_told(&game);
        }
    }
}

static void clean(const char *from, const char *to)
{
    char text[300];
    snprintf(text, sizeof text, "%s", from);
    T(journal_clean(text) == (strcmp(from, to) != 0) && !strcmp(text, to));
}

/* The player's folder, their name in it, as the systems write it. */
static void folders(void)
{
    clean("a file in /Users/ann/Library: no", "a file in ~/Library: no");
    clean("/dev/disk5s1\t/Users/ann b/Library/x.disk\n/Users/bob\n", "/dev/disk5s1\t~/Library/x.disk\n~\n");
    clean("C:\\Users\\Ann\\Downloads\\Re.exe and D:/users/ann/x", "~\\Downloads\\Re.exe and ~/x");
    clean("/System/Library/x, /Applications/Recoded.app, /Users/", "/System/Library/x, /Applications/Recoded.app, /Users/");
    clean("/mnt/ann/x", "/mnt/ann/x");
    journal_home("/mnt/ann/");
    clean("/mnt/ann/x /mnt/ann: no /mnt/anna/x \"/MNT/ann\"", "~/x ~: no /mnt/anna/x \"~\"");
    journal_home("D:\\Profiles\\Ann Lee");
    clean("at d:\\profiles\\ann lee\\AppData", "at ~\\AppData");
    journal_home("/");
    clean("/x/y", "/x/y");
    T(!strcmp(journal_path("/Applications/Recoded.app"), "/Applications/Recoded.app"));
    T(!strcmp(journal_path("/Users/ann/Downloads/Recoded.app"), "~/Downloads/Recoded.app"));
    T(!strcmp(journal_path("/Users/ann/Ann Lee/Recoded.app"), "~/...") && !strcmp(journal_path("/Users/ann"), "~"));
    T(!strcmp(journal_path("/Users/ann/Downloads/Ann Lee/Recoded.app"), "~/Downloads/..."));
    T(!strcmp(journal_path("/Volumes/Ann's/games/Recoded.app"), "/Volumes/..."));
    length = 0, *written = 0;
    journal_note("the disk is %s", "/Users/ann/x");
    T(lines_with("the disk is ~/x\n") == 1 && !lines_with("ann"));
}

static void begin(void)
{
    char text[2000];
    journal_say(text, sizeof text, now);
    length = 0;
    *written = 0;
}

static const char *account(void)
{
    static char text[9000];
    journal_say(text, sizeof text, now);
    return text;
}

/* Paused, or hidden: counted apart; the picture that comes after is not late. */
static void away(void)
{
    begin();
    pictures(120, 0.0167, 0.002);
    journal_paused(PAUSE_ON, now);
    frozen = 1;
    pictures(100, 0.0167, 0.002);
    T(!*written && journal_away()); /* it may be to skip a scene */
    pictures(50, 0.0167, 0.002);
    T(lines_with("the game is paused, by Start\n") == 1 && lines_with("\n") == 1 && journal_away());
    pictures(5, 0.050, 0.030);
    const char *said = account();
    T(strstr(said, "5 seconds, 2.0 of them in view (hidden 0.0, paused 2.8): 59.9 pictures/s") && strstr(said, "longest 17 ms, 0 late; on screen") && !strstr(said, "seen late"));
    T(strstr(said, "out of view: ") && strstr(said, " of work each, most 35.0\n") && strstr(said, "; health 54 of 60, least 54, hit 0 times"));
    pictures(300, 0.0167, 0.002);
    said = account();
    T(strstr(said, "5 seconds, 0.0 of them in view (hidden 0.0, paused 5.0)\nout of view: 59.9 pictures/s, 7.0 ms of work each, most 7.0\nmission 101"));
    T(!strstr(said, "work: ") && !strstr(said, "scene: ") && strstr(said, "health 54 of 60, least 54, hit 0 times"));
    now += 0.4; /* the first one after takes long */
    frozen = 0;
    length = 0, *written = 0;
    journal_paused(PAUSE_NONE, now);
    pictures(1, 0.0167, 0.002);
    T(lines_with("the game goes on, after 8 s\n") == 1 && !journal_away());
    pictures(60, 0.0167, 0.002);
    said = account();
    T(strstr(said, ", 0 late; on screen") && !strstr(said, "seen late") && lines_with("\n") == 1);
    pictures(1, 0.060, 0.002); /* and those that follow count again */
    pictures(60, 0.0167, 0.002);
    said = account();
    T(strstr(said, "seen late: 60 ms") && !strstr(said, "in view (") && !strstr(said, "out of view"));

    /* A short one is said once, at its end; a scene skipped is no pause, however long
       its box was open; the menu of the field and a film, where the game says nothing,
       are none: what is late there is late. */
    now += 61;
    pictures(1, 0.0167, 0.002);
    begin();
    journal_paused(PAUSE_NONE, now);
    journal_paused(PAUSE_ON, now);
    pictures(48, 0.0167, 0.002);
    journal_paused(PAUSE_NONE, now);
    T(lines_with("the game was paused for 0.8 s, by Start\n") == 1 && lines_with("\n") == 1 && !journal_away());
    length = 0, *written = 0;
    journal_paused(PAUSE_ON, now);
    pictures(40, 0.0167, 0.002);
    journal_paused(PAUSE_SKIPS, now);
    pictures(200, 0.0167, 0.002);
    journal_paused(PAUSE_NONE, now);
    T(lines_with("a scene is skipped, with Start\n") == 1 && lines_with("\n") == 1 && !lines_with("paused"));
    length = 0, *written = 0;
    journal_paused(PAUSE_ON, now);
    pictures(200, 0.0167, 0.002);
    journal_paused(PAUSE_SKIPS, now);
    journal_paused(PAUSE_NONE, now);
    T(lines_with("the game is paused, by Start\n") == 1 && lines_with("the game goes on, after 3 s; the scene is skipped\n") == 1 && lines_with("\n") == 2);
    begin();
    frozen = 1;
    pictures(100, 0.0167, 0.002);
    pictures(1, 0.060, 0.002);
    T(!journal_away() && !*written && strstr(account(), "seen late: 60 ms"));
    frozen = 0;
    pictures(4, 0.0167, 0.002);

    /* The FPS counter: its lowest, of the seconds in view from end to end. */
    begin();
    journal_counter(60, now - 1, now);
    journal_counter(57, now - 1, now);
    journal_counter(59, now - 1, now);
    journal_paused(PAUSE_ON, now);
    pictures(60, 0.0167, 0.002);
    journal_counter(30, now - 1, now);
    journal_paused(PAUSE_NONE, now);
    pictures(30, 0.0167, 0.002);
    journal_counter(31, now - 1, now);
    pictures(60, 0.0167, 0.002);
    said = account();
    T(strstr(said, " late, the FPS counter at 57 at least (") && strstr(said, "), below 60 for 2 s\nwork: "));
    pictures(60, 0.0167, 0.002);
    T(!strstr(account(), "FPS counter"));
    game.mission = -1;
    pictures(2, 0.0167, 0.002);
    journal_counter(3, now - 1, now); /* at the title */
    T(!strstr(account(), "FPS counter"));
    game.mission = 101;
    pictures(2, 0.0167, 0.002);

    /* The window goes and comes back: the time it takes is not the game's. */
    begin();
    pictures(120, 0.0167, 0.002);
    now += 0.565;
    journal_hidden(1, now);
    journal_shown(now);
    pictures(180, 0.0167, 0.002);
    pictures(3, 0.200, 0.190);
    now += 0.530;
    journal_hidden(0, now);
    journal_shown(now);
    pictures(1, 0.300, 0.002);
    pictures(100, 0.0167, 0.002);
    T(lines_with("the window is hidden; the game goes on\n") == 1 && lines_with("the window is seen again, after 4 s\n") == 1 && lines_with("\n") == 2);
    said = account();
    T(strstr(said, "9 seconds, 3.0 of them in view (hidden 4.1, paused 0.0): 59.9 pictures/s, longest 17 ms, 0 late; on screen 59.9/s, longest 17 ms, 0 late\n") && !strstr(said, "seen late"));
    journal_hidden(1, now);
    T(lines_with("hidden; the game goes on") == 2);
    for (int i = 0; i < 20; i++) /* it flickers */
        journal_hidden(i & 1, now += 0.5);
    T(lines_with("the window is") == 5 && lines_with("it changes often") == 1);
    journal_hidden(0, now);
    now += 61;
    journal_hidden(1, now);
    T(lines_with("the window is") == 6);
    journal_hidden(0, now);
    now += 1.1;
    pictures(60, 0.0167, 0.002);

    /* A life that comes to its end is 0. */
    begin();
    game.health = 0;
    pictures(2, 0.0167, 0.002);
    game.health = 60;
    pictures(2, 0.0167, 0.002);
    T(strstr(account(), "health 60 of 60, least 0, hit 1 times"));
    pictures(2, 0.0167, 0.002);
    T(strstr(account(), "health 60 of 60, least 60, hit 0 times"));
    game.health = 54;
    pictures(2, 0.0167, 0.002);

    /* The computer slept: no picture is late for it. */
    journal_watch(now);
    begin();
    now += 600;
    journal_watch(now);
    pictures(100, 0.0167, 0.002);
    said = account();
    T(lines_with("nothing ran for 600 s: the computer slept") == 1 && lines_with("\n") == 1 && strstr(said, "0 late; on screen") && !strstr(said, "seen late"));
}

/* The menu: when it opened, how long and at which pages; it is no pause. At the title it
   is said, but not counted. */
static void menus(void)
{
    now += 61;
    game.mission = -1;
    pictures(1, 0.0167, 0.002);
    begin();
    journal_menu(6, now);
    pictures(120, 0.0167, 0.002);
    journal_menu(MENU_CLOSED, now);
    journal_menu(MENU_CLOSED, now);
    T(lines_with("the menu opens: saves\n") == 1 && lines_with("the menu was open for 2.0 s: saves 2.0\n") == 1 && lines_with("\n") == 2);
    T(!strstr(account(), "in the menu"));
    game.mission = 101;
    pictures(2, 0.0167, 0.002);
    begin();
    journal_menu(MENU_MAIN, now);
    pictures(60, 0.0167, 0.002);
    journal_menu(MENU_MAIN, now);
    journal_menu(1, now);
    pictures(118, 0.0167, 0.002);
    pictures(1, 0.060, 0.002);
    T(lines_with("the menu opens: main\n") == 1 && lines_with("\n") == 1 && !journal_away());
    const char *said = account();
    T(strstr(said, "hit 0 times; in the menu for 3.0 s, now at Stat Matrix\n") && strstr(said, "seen late: 60 ms") && strstr(said, ", in the menu (Stat Matrix)\n"));
    journal_menu(MENU_MAIN, now);
    pictures(60, 0.0167, 0.002);
    journal_menu(100, now); /* there is none */
    journal_menu(MENU_CLOSED, now);
    pictures(60, 0.0167, 0.002);
    pictures(1, 0.060, 0.002);
    T(lines_with("the menu was open for 4.0 s: main 2.0, Stat Matrix 2.0\n") == 1 && lines_with("\n") == 2);
    said = account();
    T(strstr(said, "; in the menu for 1.0 s\n") && strstr(said, "seen late: 60 ms") && !strstr(said, "in the menu ("));
    now += 61;
    for (int i = 0; i < 20; i++) /* it flickers */
        journal_menu(i & 1 ? MENU_CLOSED : 3, now += 0.1);
    T(lines_with("the menu opens") == 6 && lines_with("the menu was open") == 6);
    account();
    T(in_all.menus == 11 && !strstr(account(), "in the menu"));
}

/* The output: its gaps, those the player heard and the others; when it stops. */
static void sound(void)
{
    unsigned asked = 480;
    begin();
    journal_counts(3, 4, asked, 7, 1, now);
    account();
    T(!strcmp(journal_sound("playing"), "playing"));
    for (int i = 0; i < 100; i++) {
        pictures(1, 0.0167, 0.002);
        journal_counts(3 + (i > 50), 4 + 2 * (i > 50), asked += 480, 7 + (i > 20) + (i > 60), i < 40, now);
    }
    T(!*written && strstr(account(), "in view: 1 pictures shown twice, 2 not shown; sound gaps: 1 heard, 1 not\n"));
    journal_hidden(1, now);
    journal_counts(50, 60, asked += 480, 20, 1, now);
    pictures(10, 0.0167, 0.002);
    T(strstr(account(), "sound gaps: 0 heard, 11 not\n"));
    journal_hidden(0, now);
    now += 1.1;
    length = 0, *written = 0;
    for (int i = 0; i < 300; i++) {
        pictures(1, 0.0167, 0.002);
        journal_counts(50, 60, asked, 20, 1, now);
    }
    T(lines_with("the sound output asks for nothing any more\n") == 1 && lines_with("\n") == 1 && strstr(journal_sound("playing"), "asks for nothing since"));
    journal_counts(50, 60, asked += 480, 21, 1, now += 0.1);
    T(lines_with("the sound output asks again, after 6 s\n") == 1 && !strcmp(journal_sound("playing"), "playing"));
}

static Around round_it;
static void look(double seconds)
{
    for (double t = 0; t < seconds; t += 0.25)
        journal_around(&round_it, now += 0.25);
}

/* The window, the display, the power: each change once, a size once it stays. */
static void around(void)
{
    length = 0, *written = 0;
    round_it = (Around){.wide = 684, .high = 776, .display_wide = 1920, .display_high = 1080, .beat = 60, .scale = 1, .heat = "none", .sound = "playing", .output = "DisplayPort, 48000 a second"};
    look(5);
    T(lines_with("window 684 x 776; display 1920 x 1080 at 1, 60 a second at most; power: mains; heat: none; sound output: playing, DisplayPort, 48000 a second\n") == 1 && lines_with("\n") == 1);
    length = 0, *written = 0;
    for (int i = 0; i < 40; i++) {
        round_it.wide++;
        look(0.25);
    }
    T(!*written);
    look(3);
    T(lines_with("the window's size: 724 x 776\n") == 1 && lines_with("\n") == 1);
    round_it.full = 1, round_it.wide = 1470, round_it.high = 923;
    look(3);
    round_it.settings = 1;
    look(3);
    round_it.settings = 0;
    look(3);
    T(lines_with(" full screen\n") == 1 && lines_with("the window's size: 1470 x 923\n") == 1 && lines_with("the settings are open; the game goes on\n") == 1 && lines_with("the settings are closed\n") == 1
      && lines_with("\n") == 5);
    length = 0, *written = 0;
    round_it.display_wide = 1470, round_it.display_high = 956, round_it.scale = 2;
    round_it.battery = round_it.frugal = 1;
    round_it.heat = "fair";
    round_it.sound = "stopped: error 6";
    strcpy(round_it.output, "built in, 44100 a second");
    look(3);
    T(lines_with("the window is on another display, or it has changed: 1470 x 956 at 2, 60 a second at most\n") == 1 && lines_with("power: battery, the computer saves it\n") == 1);
    T(lines_with("heat: fair\n") == 1 && lines_with("sound output: stopped: error 6\n") == 1 && lines_with("the sound goes to another output: built in, 44100 a second\n") == 1 && lines_with("\n") == 5);
    round_it.frugal = 0, round_it.battery = -1;
    look(1);
    T(lines_with("power: not known\n") == 1);

    /* Another application in front: once it lasts; not the settings, nor a window that is hidden. */
    length = 0, *written = 0;
    round_it.behind = 1;
    look(0.75);
    round_it.behind = 0;
    look(3);
    T(!*written);
    round_it.behind = 1;
    look(12);
    T(lines_with("the window has not been in front for 1 s; the game goes on\n") == 1 && lines_with("\n") == 1);
    round_it.behind = 0;
    look(3);
    T(lines_with("the window is in front again, after 12 s\n") == 1 && lines_with("\n") == 2);
    length = 0, *written = 0;
    round_it.behind = round_it.settings = 1;
    look(5);
    round_it.behind = round_it.settings = 0;
    look(3);
    T(lines_with("the settings are") == 2 && lines_with("\n") == 2);
    length = 0, *written = 0; /* the settings opened on the way back */
    look(61);
    round_it.behind = 1;
    look(5);
    round_it.settings = 1;
    look(3);
    T(lines_with("the window has not been in front for 1 s; the game goes on\n") == 1 && lines_with("the window is in front again, after 5 s\n") == 1);
    round_it.behind = round_it.settings = 0;
    look(3);
    T(lines_with("in front") == 2);
    length = 0, *written = 0;
    journal_hidden(1, now);
    round_it.behind = 1;
    look(5);
    round_it.behind = 0;
    journal_hidden(0, now);
    look(3);
    T(!lines_with("in front"));
}

int main(void)
{
    static char text[9000];
    folders();
    length = 0, *written = 0;
    T(journal_say(text, sizeof text, now) == 0 && !*text);
    pictures(600, 0.0167, 0.002);
    T(lines_with("the player is mission 101 entry 1 world 1 room 2") == 1 && lines_with("the story of this world is at 8, with objective 3") == 1
      && lines_with("\n") == 2 && written[2] == ':' && written[5] == ':');
    T(journal_say(text, sizeof text, now) > 0);
    T(strstr(text, "10 seconds: 59.8 pictures/s, longest 17 ms, 0 late; on screen 59.8/s, longest 17 ms, 0 late")
      || strstr(text, "10 seconds: 59.9 pictures/s, longest 17 ms, 0 late; on screen 59.9/s, longest 17 ms, 0 late"));
    T(strstr(text, "work: 7.0 ms a picture, most 7.0; 3D 2.0, most 2.0;") && strstr(text, "1000 to 1000 polygons, most 3000 vertices, 0 refused") && strstr(text, "gone 0 times"));
    T(strstr(text, "; the story at 8, objective 3; health 54 of 60, least 54, hit 0 times\n") && !strstr(text, "seen late") && !strstr(text, "chip:"));

    /* Pictures that take long: the account has them, the worst when they are many. */
    begin();
    pictures(1, 0.048, 0.030);
    pictures(100, 0.0167, 0.002);
    T(!*written);
    journal_say(text, sizeof text, now);
    T(strstr(text, " seen late: 48 ms; made in 48 ms: the game 5.0, 3D 30.0, copying 0.0, reading 0.0, waiting 13.0; 1000 polygons, mission 101") && strstr(text, " 1 late;"));
    chip = (Drawn){.waited = 0.028, .chip = 0.026, .begun = 1, .textures = 3, .texels = 3072, .tiles = 44000};
    pictures(40, 0.040, 0.030);
    pictures(30, 0.0167, 0.002);
    chip = (Drawn){.waited = 0.018, .chip = 0.016, .begun = 2, .tiles = 20000};
    game.health = 40;
    pictures(1, 0.055, 0.030);
    game.health = 54; /* better again */
    pictures(40, 0.040, 0.030);
    chip = (Drawn){0};
    for (int i = 0; i < 10; i++) {
        pictures(30, 0.0167, 0.002);
        pictures(1, 0.032 + 0.001 * i, 0.004);
    }
    journal_say(text, sizeof text, now);
    T(strstr(text, "91 late") && strstr(text, "longest 55 ms") && strstr(text, "least 40, hit 1 times"));
    int n = 0;
    for (const char *at = text; (at = strstr(at, "seen late")); at++)
        n++;
    T(n == MOST_LINES);
    T(strstr(text, "seen late: 40 pictures in 1.6 s, the worst 40 ms; made") && strstr(text, "seen late: 41 pictures in 1.7 s, the worst 55 ms; made"));
    T(!strstr(text, "seen late: 35 ms") && strstr(text, "seen late: 36 ms") && strstr(text, "seen late: 41 ms"));
    T(strstr(text, "the worst 55 ms; made in 55 ms: the game 5.0, 3D 30.0 (prepared 12.0, waited 18.0, the chip 16.0, drawn twice; 0 textures of 0 texels; tiles 20000), copying"));
    T(strstr(text, "the worst 40 ms; made in 40 ms: the game 5.0, 3D 30.0 (prepared 2.0, waited 28.0, the chip 26.0; 3 textures of 3072 texels; tiles 44000), copying"));
    T(strstr(text, "chip: prepared ") && strstr(text, "most 12.0; waited ") && strstr(text, "most 26.0; 210 textures made, of 215040 texels; tiles ") && strstr(text, ", most 44000; 41 drawn twice"));

    /* Late, but not on the screen: a number, no line. Late there, and made in time: said. */
    begin();
    journal_shown(now);
    for (int i = 0; i < 10; i++) {
        journal_picture(now + 0.006);
        journal_shown(now + 0.017);
        journal_picture(now += 0.034);
        journal_shown(now);
    }
    journal_say(text, sizeof text, now);
    T(strstr(text, "10 late; on screen") && !strstr(text, "seen late") && !strstr(text, "ms, 10 late\n"));
    journal_shown(now);
    for (int i = 0; i < 4; i++)
        journal_picture(now += 0.0167);
    journal_shown(now);
    journal_say(text, sizeof text, now);
    T(strstr(text, "seen late: 67 ms; but made in 17 ms"));

    /* Pieces that go and come back; then those that are really gone, and few. */
    begin();
    static const struct {
        int frames;
        unsigned less;
        int noted;
    } goes[] = {{1, 400, 1}, {3, 250, 1}, {20, 999, 1}, {40, 500, 0}, {3, 100, 0}};
    for (int i = 0; i < 5; i++) {
        length = 0, *written = 0;
        game.polygons = 1000;
        pictures(10, 0.0167, 0.002);
        game.polygons = 1000 - goes[i].less;
        game.sight[0] = 1500;
        game.eye[0] = 3000, game.eye[2] = -4000;
        pictures(goes[i].frames * 2, 0.0167, 0.002);
        game.polygons = 990;
        game.sight[0] = game.eye[0] = game.eye[2] = 0;
        pictures(4, 0.0167, 0.002);
        T(lines_with("pieces gone") == goes[i].noted && lines_with("\n") == goes[i].noted);
        if (goes[i].noted) {
            snprintf(text, sizeof text, "gone for %d frames: 1000 polygons, then %u, then 990; the camera turned 40 degrees; as they left, it went 5.0 and the player 0.0; mission 101 entry 1 world 1 room 2 at 0 0 0, looking to 200 and 0", goes[i].frames, 1000 - goes[i].less);
            T(strstr(written, text) != 0);
        }
    }
    game.polygons = 1000;
    pictures(2, 0.0167, 0.002);
    length = 0, *written = 0;
    game.polygons = 300, game.room = 3; /* another room is no hole */
    pictures(4, 0.0167, 0.002);
    game.polygons = 1000;
    pictures(4, 0.0167, 0.002);
    T(!lines_with("pieces gone") && lines_with("room 3") == 1);

    /* The story goes on; a rift and how it ends. */
    begin();
    game.progress = 11, game.objective = 2;
    pictures(4, 0.0167, 0.002);
    T(lines_with("the story of this world is at 11, after 8, with objective 2") == 1 && lines_with("\n") == 1);
    for (int rift = 0; rift < 3; rift++) {
        game.mission = 900, game.rift = 0;
        pictures(4, 0.0167, 0.002);
        game.mission = -1;
        pictures(4, 0.0167, 0.002);
        length = 0, *written = 0;
        game.mission = 101, game.rift = rift;
        pictures(4, 0.0167, 0.002);
        T(lines_with(rift == 1 ? "a rift ends: to its end (1)" : "a rift ends: left before its end") == 1 && lines_with("\n") == 2);
    }

    /* Where the camera looks. */
    static const int sights[][3] = {{0, 0, -4096}, {-4096, 0, 0}, {4096, 0, 0}, {0, 2896, -2896}, {0, 4096, 0}};
    static const char *const said[] = {"looking to 0 and 0", "looking to 90 and 0", "looking to 270 and 0", "looking to 0 and -45", "looking to 0 and -90"};
    for (int i = 0; i < 5; i++) {
        memcpy(game.sight, sights[i], sizeof game.sight);
        pictures(2, 0.0167, 0.002);
        journal_say(text, sizeof text, now);
        T(strstr(text, said[i]) != 0);
    }

    /* It stops, once, and goes on. */
    begin();
    for (int i = 0; i < 1000; i++)
        journal_watch(now += 0.0083);
    T(lines_with("no picture for two seconds: mission 101") == 1 && lines_with("\n") == 1);
    pictures(3, 0.0167, 0.002);
    T(lines_with("pictures come again") == 1);

    /* What is counted is what is new since the last time. */
    game.refused = 7, game.unseen = 2, game.made = 50, game.cuts = 5, game.jumps = 1, game.shapes = 900, game.pairs = 880;
    pictures(2, 0.0167, 0.002);
    begin();
    game.refused = 9, game.unseen = 3, game.made = 80, game.cuts = 9, game.jumps = 3, game.shapes = 1900, game.pairs = 1870;
    pictures(60, 0.0167, 0.002);
    journal_say(text, sizeof text, now);
    T(strstr(text, "2 refused, 1 unseen") && strstr(text, "between: 30 made, 4 not (2 for the camera's jump), 990 of 1000 shapes known"));

    away();
    sound();
    around();
    menus();
    pictures(60, 0.0167, 0.002);
    account();
    T(journal_say_all(text, sizeof text, now) > 0 && strstr(text, " of them in view (hidden 14, paused 17): on screen ") && strstr(text, " late, the FPS counter at 57 at least (") && strstr(text, "), below 60 for 2 s, ") && strstr(text, "pieces gone 3 times; the menu opened 11 times, 5 s; sound gaps: 9 heard, 12 not"));

    /* When all goes wrong, whoever holds what; and no room. */
    begin();
    pictures(30, 0.0167, 0.002);
    pthread_mutex_lock(&lock);
    journal_last_words();
    pthread_mutex_unlock(&lock);
    T(lines_with("pictures/s") == 1);
    pictures(3, 0.0167, 0.002);
    char few[20];
    T(journal_say(few, sizeof few, now) == 19 && strlen(few) == 19);
    game.mission = -1;
    pictures(2, 0.0167, 0.002);
    T(lines_with("in no mission") >= 1);
    return result();
}
