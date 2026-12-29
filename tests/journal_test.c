/* What the journal notes (../src/journal.c), with a made-up game: what a report
   needs is there, and an ordinary game gives no line of its own. */
#include <stdio.h>

static char written[60000];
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
static Told game = {.polygons = 1000, .vertices = 3000, .sight = {0, 0, 4096}, .mission = 101, .entry = 1, .world = 1, .room = 2};

static void pictures(int count, double took, double drawing)
{
    for (int i = 0; i < count; i++) {
        now += took;
        journal_spent(SPENT_DRAWING, drawing);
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

static void begin(void)
{
    char text[2000];
    journal_say(text, sizeof text, now);
    length = 0;
    *written = 0;
}

int main(void)
{
    char text[2000];
    T(journal_say(text, sizeof text, now) == 0 && !*text);
    pictures(600, 0.0167, 0.002);
    T(lines_with("the player is mission 101 entry 1 world 1 room 2") == 1 && lines_with("\n") == 1 && written[2] == ':' && written[5] == ':');
    T(journal_say(text, sizeof text, now) > 0);
    T(strstr(text, "10 seconds: 59.8 pictures/s, longest 17 ms, 0 late; on screen 59.8/s, longest 17 ms, 0 late")
      || strstr(text, "10 seconds: 59.9 pictures/s, longest 17 ms, 0 late; on screen 59.9/s, longest 17 ms, 0 late"));
    T(strstr(text, "work: 7.0 ms a picture, most 7.0; 3D 2.0, most 2.0;") && strstr(text, "1000 to 1000 polygons, most 3000 vertices, 0 refused") && strstr(text, "gone 0 times"));

    /* One that takes long, then many: each has its line, up to a number. */
    begin();
    pictures(1, 0.048, 0.030);
    T(lines_with("late picture: 48 ms: the game 5.0, 3D 30.0, copying 0.0, reading 0.0, waiting 13.0; 1000 polygons, mission 101") == 1 && lines_with("\n") == 1);
    pictures(100, 0.040, 0.030);
    T(lines_with("late picture") == MOST_LINES);
    journal_say(text, sizeof text, now);
    T(strstr(text, "101 late") && strstr(text, "longest 48 ms"));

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
        pictures(goes[i].frames * 2, 0.0167, 0.002);
        game.polygons = 990;
        game.sight[0] = 0;
        pictures(4, 0.0167, 0.002);
        T(lines_with("pieces gone") == goes[i].noted && lines_with("\n") == goes[i].noted);
        if (goes[i].noted) {
            snprintf(text, sizeof text, "gone for %d frames: 1000 polygons, then %u, then 990; the camera turned 40 degrees", goes[i].frames, 1000 - goes[i].less);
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

    /* It stops, once, and goes on. */
    begin();
    for (int i = 0; i < 1000; i++)
        journal_watch(now += 0.0083);
    T(lines_with("no picture for two seconds: mission 101") == 1 && lines_with("\n") == 1);
    pictures(3, 0.0167, 0.002);
    T(lines_with("pictures come again") == 1);

    /* What is counted is what is new since the last time. */
    game.refused = 7, game.unseen = 2, game.made = 50, game.cuts = 5, game.shapes = 900, game.pairs = 880;
    pictures(2, 0.0167, 0.002);
    begin();
    game.refused = 9, game.unseen = 3, game.made = 80, game.cuts = 6, game.shapes = 1900, game.pairs = 1870;
    pictures(60, 0.0167, 0.002);
    journal_say(text, sizeof text, now);
    T(strstr(text, "2 refused, 1 unseen") && strstr(text, "between: 30 made, 1 not, 990 of 1000 shapes known"));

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
