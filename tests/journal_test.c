/* What the journal notes (../src/journal.c), with a made-up game: what a report
   needs is there, an ordinary game gives no line of its own, and no folder of the
   player's is in it. */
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
        if (i % 2 == 0) {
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
