/*
 * What went on, counted between two calls of journal_say (every ten seconds:
 * app.c), and a line at once for what a player may have seen: a picture that
 * came late, and pieces of the scene that went and came back.
 */
#include "journal.h"

#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define LATE 0.025   /* seconds from one picture to the next: they come every 0.0167 */
#define LATE_SHOWN 0.030 /* without the display's beat, the window looks every 0.0083 */
#define MOST_LINES 8 /* of each kind, between two calls */

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

double journal_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static void write_line(const char *words)
{
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    time_t second = t.tv_sec;
    const struct tm *is = localtime(&second);
    if (is)
        fprintf(stderr, "%02d:%02d:%02d.%d %s\n", is->tm_hour, is->tm_min, is->tm_sec, (int)(t.tv_nsec / 100000000), words);
}

void journal_note(const char *format, ...)
{
    char words[4000];
    va_list more;
    va_start(more, format);
    vsnprintf(words, sizeof words, format, more);
    va_end(more);
    write_line(words);
}

/* --- Pictures ----------------------------------------------------------------- */

static double spent[SPENT]; /* on the picture being made: the game's thread only */
static double picture_at, shown_at; /* the last ones */
static int stopped; /* said already that no picture comes */

static struct {
    double from; /* when these began */
    int pictures, late, shown, shown_late;
    double longest, longest_shown;
    double work, most_work; /* without the waiting */
    double all[SPENT], most[SPENT];
    int frames;
    unsigned least_polygons, most_polygons, most_vertices;
    double turned; /* the most, from one frame to the next, in degrees */
    int gone;
} since;
static Told last, reported; /* the last frame, and that of the last call */

void journal_spent(int what, double seconds)
{
    spent[what] += seconds;
}

static void say_place(char *text, size_t size)
{
    if (last.mission < 0)
        snprintf(text, size, "in no mission");
    else
        snprintf(text, size, "mission %d entry %d world %d room %d at %d %d %d", last.mission, last.entry, last.world, last.room, last.place[0],
                 last.place[1], last.place[2]);
}

void journal_picture(double now)
{
    char words[400] = "", place[120];
    pthread_mutex_lock(&lock);
    double took = now - picture_at, work = took - spent[SPENT_WAITING];
    if (picture_at > 0) {
        since.pictures++;
        since.longest = fmax(since.longest, took);
        since.work += work;
        since.most_work = fmax(since.most_work, work);
        for (int i = 0; i < SPENT; i++) {
            since.all[i] += spent[i];
            since.most[i] = fmax(since.most[i], spent[i]);
        }
        if (took > LATE && since.late++ < MOST_LINES) {
            say_place(place, sizeof place);
            snprintf(words, sizeof words, "late picture: %.0f ms: the game %.1f, 3D %.1f, copying %.1f, reading %.1f, waiting %.1f; %u polygons, %s", took * 1000,
                     (work - spent[SPENT_DRAWING] - spent[SPENT_COPYING] - spent[SPENT_READING]) * 1000, spent[SPENT_DRAWING] * 1000,
                     spent[SPENT_COPYING] * 1000, spent[SPENT_READING] * 1000, spent[SPENT_WAITING] * 1000, last.polygons, place);
        }
    }
    int again = stopped;
    stopped = 0;
    picture_at = now;
    memset(spent, 0, sizeof spent);
    pthread_mutex_unlock(&lock);
    if (again)
        journal_note("pictures come again");
    if (*words)
        write_line(words);
}

void journal_shown(double now)
{
    pthread_mutex_lock(&lock);
    if (shown_at > 0) {
        since.shown++;
        since.shown_late += now - shown_at > LATE_SHOWN;
        since.longest_shown = fmax(since.longest_shown, now - shown_at);
    }
    shown_at = now;
    pthread_mutex_unlock(&lock);
}

void journal_watch(double now)
{
    char place[120];
    pthread_mutex_lock(&lock);
    int stops = picture_at > 0 && now - picture_at > 2 && !stopped;
    stopped |= stops;
    say_place(place, sizeof place);
    pthread_mutex_unlock(&lock);
    if (stops)
        journal_note("no picture for two seconds: %s", place);
}

/* --- The game's frames -------------------------------------------------------- */

static double turn_between(const int *a, const int *b)
{
    double along = 0, x = 0, y = 0;
    for (int i = 0; i < 3; i++) {
        along += (double)a[i] * b[i];
        x += (double)a[i] * a[i];
        y += (double)b[i] * b[i];
    }
    double c = x > 0 && y > 0 ? along / sqrt(x * y) : 1;
    return acos(c > 1 ? 1 : c < -1 ? -1 : c) * 57.29577951308232;
}

/* Pieces of the scene that go and come back: a fifth of the polygons at least,
   for twenty frames at most. The camera may have looked elsewhere meanwhile: how
   much it turned is in the line. */
static struct {
    unsigned before, least;
    int frames; /* 0: nothing is gone */
    double turned;
} gone;

static int look_for_gone(const Told *is, double turned, char *words, size_t size)
{
    char place[120];
    if (!gone.frames) {
        if (is->polygons * 5 <= last.polygons * 4 && last.polygons - is->polygons >= 60) {
            gone.before = last.polygons;
            gone.least = is->polygons;
            gone.frames = 1;
            gone.turned = turned;
        }
        return 0;
    }
    gone.turned += turned;
    if (is->polygons * 10 < gone.before * 9) {
        gone.least = is->polygons < gone.least ? is->polygons : gone.least;
        if (++gone.frames > 20) /* another view, or another place */
            gone.frames = 0;
        return 0;
    }
    if (since.gone++ < MOST_LINES) {
        say_place(place, sizeof place);
        snprintf(words, size, "pieces gone for %d frames: %u polygons, then %u, then %u; the camera turned %.0f degrees; %s", gone.frames, gone.before,
                 gone.least, is->polygons, gone.turned, place);
    }
    gone.frames = 0;
    return 1;
}

void journal_told(const Told *is)
{
    char words[400] = "", moved[200] = "", place[120];
    pthread_mutex_lock(&lock);
    double turned = last.frame ? turn_between(last.sight, is->sight) : 0;
    int elsewhere = is->mission != last.mission || is->entry != last.entry || is->room != last.room;
    if (elsewhere || !last.frame)
        gone.frames = 0;
    else
        look_for_gone(is, turned, words, sizeof words);
    since.least_polygons = since.frames && since.least_polygons < is->polygons ? since.least_polygons : is->polygons;
    since.most_polygons = since.most_polygons > is->polygons ? since.most_polygons : is->polygons;
    since.most_vertices = since.most_vertices > is->vertices ? since.most_vertices : is->vertices;
    since.turned = fmax(since.turned, turned);
    since.frames++;
    last = *is;
    if (elsewhere) {
        say_place(place, sizeof place);
        snprintf(moved, sizeof moved, "the player is %s", place);
    }
    pthread_mutex_unlock(&lock);
    if (*moved)
        write_line(moved);
    if (*words)
        write_line(words);
}

/* --- The account of a while ---------------------------------------------------- */

static int say(char *text, size_t size, double now)
{
    char place[120];
    double passed = now - since.from, count = since.pictures ? since.pictures : 1;
    say_place(place, sizeof place);
    int n = snprintf(text, size,
                     "%.0f seconds: %.1f pictures/s, longest %.0f ms, %d late; on screen %.1f/s, longest %.0f ms, %d late\n"
                     "work: %.1f ms a picture, most %.1f; 3D %.1f, most %.1f; copying %.1f, most %.1f; reading %.1f, most %.1f\n"
                     "scene: %.1f frames/s, %u to %u polygons, most %u vertices, %u refused, %u unseen, gone %d times; the camera turned %.0f degrees at most\n"
                     "between: %u made, %u not, %u of %u shapes known\n"
                     "%s\n",
                     passed, since.pictures / (passed > 0 ? passed : 1), since.longest * 1000, since.late, since.shown / (passed > 0 ? passed : 1),
                     since.longest_shown * 1000, since.shown_late, since.work / count * 1000, since.most_work * 1000, since.all[SPENT_DRAWING] / count * 1000,
                     since.most[SPENT_DRAWING] * 1000, since.all[SPENT_COPYING] / count * 1000, since.most[SPENT_COPYING] * 1000,
                     since.all[SPENT_READING] / count * 1000, since.most[SPENT_READING] * 1000, since.frames / (passed > 0 ? passed : 1), since.least_polygons,
                     since.most_polygons, since.most_vertices, last.refused - reported.refused, last.unseen - reported.unseen, since.gone, since.turned,
                     last.made - reported.made, last.cuts - reported.cuts, last.pairs - reported.pairs, last.shapes - reported.shapes, place);
    return n < 0 ? 0 : (size_t)n < size ? n : (int)size - 1;
}

int journal_say(char *text, size_t size, double now)
{
    pthread_mutex_lock(&lock);
    int n = since.from > 0 ? say(text, size, now) : 0;
    memset(&since, 0, sizeof since);
    since.from = now;
    reported = last;
    pthread_mutex_unlock(&lock);
    if (!n && size)
        *text = 0;
    return n;
}

void journal_last_words(void)
{
    char text[1200];
    int held = !pthread_mutex_trylock(&lock); /* the one who holds it may be the one who fell */
    if (since.from > 0) {
        say(text, sizeof text, journal_now());
        journal_note("%s", text);
    }
    if (held)
        pthread_mutex_unlock(&lock);
}
