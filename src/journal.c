/*
 * What went on, counted between two calls of journal_say (every ten seconds:
 * app.c), with the worst of the moments when the player saw pictures come late; and a line at
 * once for pieces of the scene that went and came back.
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
#define RIFT 900 /* the mission a rift is */

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

double journal_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* --- What must not be in it --------------------------------------------------- */

static char home[700];

void journal_home(const char *folder)
{
    size_t n = strlen(folder);
    while (n && strchr("/\\", folder[n - 1]))
        n--;
    snprintf(home, sizeof home, "%.*s", n > 1 ? (int)n : 0, folder);
}

static int same_letter(char a, char b)
{
    a = a == '\\' ? '/' : a >= 'A' && a <= 'Z' ? (char)(a + 32) : a;
    b = b == '\\' ? '/' : b >= 'A' && b <= 'Z' ? (char)(b + 32) : b;
    return a == b;
}

static size_t begins(const char *at, const char *with)
{
    size_t n = 0;
    while (with[n] && same_letter(at[n], with[n]))
        n++;
    return with[n] ? 0 : n;
}

/* The length of a player's folder that begins there: this one's, or whoever's is
   where the systems keep them. */
static size_t is_home(const char *at)
{
    static const char *const kept_in[] = {"/Users/", "/home/", "/Documents and Settings/"};
    size_t n = *home ? begins(at, home) : 0;
    if (n && (!at[n] || strchr("/\\\"' \n\r\t:;,)", at[n])))
        return n;
    for (int i = 0; i < 3; i++)
        if ((n = begins(at, kept_in[i])) != 0 && !strchr("/\\\"'\n\r", at[n]))
            return n + strcspn(at + n, "/\\\"'\n\r:");
    return 0;
}

int journal_clean(char *text)
{
    char *to = text;
    int some = 0;
    for (const char *at = text; *at;) {
        size_t n = is_home(at);
        if (n) {
            if (to - text >= 2 && to[-1] == ':') /* a drive's letter */
                to -= 2;
            *to++ = '~';
            at += n;
            some = 1;
        } else {
            *to++ = *at++;
        }
    }
    *to = 0;
    return some;
}

const char *journal_path(const char *path)
{
    static _Thread_local char is[1200];
    static const char *const known[] = {"Downloads", "Desktop", "Documents", "Applications"};
    snprintf(is, sizeof is, "%s", path);
    journal_clean(is);
    int deep = 1;
    for (int i = 0; i < 4 && *is == '~' && is[1]; i++)
        deep += begins(is + 2, known[i]) && strchr("/\\", is[2 + strlen(known[i])]);
    for (char *p = is + 1; *is && *p; p++)
        if (strchr("/\\", *p) && !--deep) {
            if (p[1 + strcspn(p + 1, "/\\")]) /* deeper: folders with names of the player's own */
                snprintf(p + 1, 4, "...");
            break;
        }
    return is;
}

/* ------------------------------------------------------------------------------ */

static void write_line(char *words)
{
    journal_clean(words);
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    time_t second = t.tv_sec;
    const struct tm *is = localtime(&second);
    if (is)
        fprintf(stderr, "%02d:%02d:%02d.%d %s\n", is->tm_hour, is->tm_min, is->tm_sec, (int)(t.tv_nsec / 100000000), words);
}

void journal_note(const char *format, ...)
{
    char words[7000];
    va_list more;
    va_start(more, format);
    vsnprintf(words, sizeof words, format, more);
    va_end(more);
    write_line(words);
}

/* --- Pictures ----------------------------------------------------------------- */

typedef struct {
    double at, took, spent[SPENT]; /* when it was ready, and since the one before */
    double seen;                   /* how long the one before had to stay on the screen */
    double hit;                    /* seconds since the player was hit, -1: long ago */
    int hour, minute;
    double second;
    Drawn drawn;
    Told scene;
} Picture;

static double spent[SPENT]; /* on the picture being made: the game's thread only */
static Drawn drawn;
static double picture_at, shown_at; /* the last ones */
static int stopped; /* said already that no picture comes */
static Picture recent[8]; /* the last ones, one after the other */
static unsigned recent_count;

static struct {
    double from; /* when these began */
    int pictures, late, shown, shown_late, by_chip;
    double longest, longest_shown;
    double work, most_work; /* without the waiting */
    double all[SPENT], most[SPENT];
    double waited, most_waited, prepared, most_prepared, chip, most_chip;
    unsigned textures, texels, most_tiles, again;
    double tiles;
    struct Run { /* pictures seen late, one soon after the other */
        Picture worst;
        int hour, minute, count;
        double second, from, to;
    } runs[MOST_LINES]; /* the worst ones, by their time */
    int run_count;
    int frames;
    unsigned least_polygons, most_polygons, most_vertices;
    double turned; /* the most, from one frame to the next, in degrees */
    int gone;
    int hits, least_health;
} since;
static double hit_at;
static Told last, reported; /* the last frame, and that of the last call */

void journal_spent(int what, double seconds)
{
    spent[what] += seconds;
}

void journal_drawn(const Drawn *is)
{
    drawn = *is;
}

/* Where the player is, and where the camera looks: 0 to the south (z), 90 to the
   east (x), from above when it is less than 0. */
static void say_where(const Told *is, char *text, size_t size)
{
    const double degrees = 57.29577951308232;
    double x = -is->sight[0], y = -is->sight[1], z = -is->sight[2], flat = sqrt(x * x + z * z);
    double heading = flat > 0 ? atan2(x, z) * degrees : 0, up = y != 0 ? atan2(y, flat) * degrees : 0;
    heading = fmod(rint(heading) + 360, 360);
    if (is->mission < 0)
        snprintf(text, size, "in no mission");
    else
        snprintf(text, size, "mission %d entry %d world %d room %d at %d %d %d, looking to %.0f and %.0f", is->mission, is->entry, is->world, is->room,
                 is->place[0], is->place[1], is->place[2], heading, rint(up) + 0.0);
}

static void say_place(char *text, size_t size)
{
    say_where(&last, text, size);
}

static double most(double *of, double is)
{
    return *of = fmax(*of, is);
}

static void count_drawn(double drawing)
{
    since.by_chip += drawn.begun != 0;
    if (!drawn.begun)
        return;
    double prepared = fmax(drawing - drawn.waited, 0);
    since.waited += drawn.waited, most(&since.most_waited, drawn.waited);
    since.prepared += prepared, most(&since.most_prepared, prepared);
    since.chip += drawn.chip, most(&since.most_chip, drawn.chip);
    since.textures += drawn.textures, since.texels += drawn.texels;
    since.tiles += drawn.tiles;
    since.most_tiles = drawn.tiles > since.most_tiles ? drawn.tiles : since.most_tiles;
    since.again += drawn.begun > 1;
}

void journal_picture(double now)
{
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    time_t second = t.tv_sec;
    const struct tm *is = localtime(&second);
    pthread_mutex_lock(&lock);
    double took = now - picture_at, work = took - spent[SPENT_WAITING];
    if (picture_at > 0) {
        since.pictures++;
        since.late += took > LATE;
        most(&since.longest, took);
        since.work += work;
        most(&since.most_work, work);
        for (int i = 0; i < SPENT; i++) {
            since.all[i] += spent[i];
            most(&since.most[i], spent[i]);
        }
        count_drawn(spent[SPENT_DRAWING]);
        Picture *p = &recent[recent_count++ % 8];
        *p = (Picture){.at = now, .took = took, .drawn = drawn, .scene = last, .hit = hit_at > 0 && now - hit_at < 1 ? now - hit_at : -1};
        memcpy(p->spent, spent, sizeof spent);
        if (is)
            p->hour = is->tm_hour, p->minute = is->tm_min, p->second = is->tm_sec + (double)(t.tv_nsec / 100000000) / 10;
    }
    int again = stopped;
    stopped = 0;
    picture_at = now;
    memset(spent, 0, sizeof spent);
    drawn = (Drawn){0};
    pthread_mutex_unlock(&lock);
    if (again)
        journal_note("pictures come again");
}

static double weight(const struct Run *run)
{
    return run->count * 0.02 + run->worst.took;
}

/* The screen had to wait: of the pictures that were being made meanwhile, the one
   that took the longest is why. */
static void keep_worst(double seen)
{
    const Picture *why = 0;
    for (unsigned i = 0; i < 8 && i < recent_count; i++)
        if (recent[i].at > shown_at && (!why || recent[i].took > why->took))
            why = &recent[i];
    if (!why)
        return;
    Picture is = *why;
    is.seen = seen;
    struct Run *run = since.run_count ? &since.runs[since.run_count - 1] : 0;
    if (run && is.at - run->to < 0.3) {
        run->count++;
        run->to = is.at;
        if (is.took > run->worst.took)
            run->worst = is;
        return;
    }
    if (since.run_count == MOST_LINES) { /* the least of them goes, this one or another */
        int least = 0;
        for (int i = 1; i < MOST_LINES; i++)
            if (weight(&since.runs[i]) < weight(&since.runs[least]))
                least = i;
        memmove(&since.runs[least], &since.runs[least + 1], (size_t)(MOST_LINES - 1 - least) * sizeof since.runs[0]);
        since.run_count--;
    }
    since.runs[since.run_count++] = (struct Run){.worst = is, .hour = is.hour, .minute = is.minute, .second = is.second, .count = 1, .from = is.at, .to = is.at};
}

static int say_late(const struct Run *run, char *text, size_t size)
{
    const Picture *p = &run->worst;
    char where[200], more[200] = "", chip[40] = "", many[80] = "", hit[40] = "";
    double work = p->took;
    for (int i = 0; i < SPENT; i++)
        work -= p->spent[i];
    say_where(&p->scene, where, sizeof where);
    if (p->drawn.chip > 0) /* not every engine tells */
        snprintf(chip, sizeof chip, ", the chip %.1f", p->drawn.chip * 1000);
    if (p->drawn.begun)
        snprintf(more, sizeof more, " (prepared %.1f, waited %.1f%s%s; %u textures of %u texels; tiles %u)",
                 fmax(p->spent[SPENT_DRAWING] - p->drawn.waited, 0) * 1000, p->drawn.waited * 1000, chip, p->drawn.begun > 1 ? ", drawn twice" : "",
                 p->drawn.textures, p->drawn.texels, p->drawn.tiles);
    if (run->count > 1)
        snprintf(many, sizeof many, "%d pictures in %.1f s, the worst ", run->count, run->to - run->from + p->took);
    if (p->hit >= 0)
        snprintf(hit, sizeof hit, ", hit %.1f s before", p->hit);
    int n = snprintf(text, size, "  %02d:%02d:%04.1f seen late: %s%.0f ms; %s %.0f ms: the game %.1f, 3D %.1f%s, copying %.1f, reading %.1f, waiting %.1f; %u polygons, %s%s\n",
                     run->hour, run->minute, run->second, many, p->seen * 1000, p->took > LATE ? "made in" : "but made in", p->took * 1000, work * 1000,
                     p->spent[SPENT_DRAWING] * 1000, more, p->spent[SPENT_COPYING] * 1000, p->spent[SPENT_READING] * 1000, p->spent[SPENT_WAITING] * 1000,
                     p->scene.polygons, where, hit);
    return n < 0 ? 0 : (size_t)n < size ? n : size ? (int)size - 1 : 0;
}

void journal_shown(double now)
{
    pthread_mutex_lock(&lock);
    if (shown_at > 0) {
        double seen = now - shown_at;
        since.shown++;
        most(&since.longest_shown, seen);
        if (seen > LATE_SHOWN) {
            since.shown_late++;
            keep_worst(seen);
        }
    }
    shown_at = now;
    pthread_mutex_unlock(&lock);
}

void journal_watch(double now)
{
    char place[160];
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
    double turned, went, walked; /* the camera, and the player, as they left */
    Told scene; /* the first without them */
} gone;

static double between(const int *a, const int *b)
{
    double x = (double)a[0] - b[0], y = (double)a[1] - b[1], z = (double)a[2] - b[2];
    return sqrt(x * x + y * y + z * z) / 1000;
}

static int look_for_gone(const Told *is, double turned, char *words, size_t size)
{
    char place[160];
    if (!gone.frames) {
        if (is->polygons * 5 <= last.polygons * 4 && last.polygons - is->polygons >= 60) {
            gone.before = last.polygons;
            gone.least = is->polygons;
            gone.frames = 1;
            gone.turned = turned;
            gone.scene = *is;
            gone.went = between(last.eye, is->eye);
            gone.walked = between(last.place, is->place);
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
        say_where(&gone.scene, place, sizeof place);
        snprintf(words, size, "pieces gone for %d frames: %u polygons, then %u, then %u; the camera turned %.0f degrees; as they left, it went %.1f and the player %.1f; %s",
                 gone.frames, gone.before, gone.least, is->polygons, gone.turned, gone.went, gone.walked, place);
    }
    gone.frames = 0;
    return 1;
}

void journal_told(const Told *is)
{
    char words[500] = "", moved[250] = "", story[250] = "", place[160];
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
    static int in_rift; /* its floors are the entries of mission 900 */
    static int said_of = -1, progress, objective; /* what was said last: each world has its own story, a rift none */
    int left = in_rift && is->mission >= 0 && is->mission != RIFT;
    int goes_on = is->mission >= 0 && is->mission != RIFT && (is->mission != said_of || is->progress != progress || is->objective != objective);
    if (is->mission >= 0 && is->mission == last.mission && is->health < last.health && is->full_health == last.full_health) {
        since.hits++;
        hit_at = picture_at;
    }
    if (is->full_health)
        since.least_health = since.least_health && since.least_health < is->health ? since.least_health : is->health;
    int before = is->mission == said_of ? progress : -1;
    in_rift = is->mission >= 0 ? is->mission == RIFT : in_rift;
    last = *is;
    if (goes_on)
        said_of = is->mission, progress = is->progress, objective = is->objective;
    if (left || goes_on) {
        int n = left ? snprintf(story, sizeof story, "a rift ends: %s (%d)", is->rift == 1 ? "to its end" : "left before its end", is->rift) : 0;
        if (goes_on)
            n += snprintf(story + n, sizeof story - (size_t)n, "%sthe story of this world is at %d", n ? "; " : "", is->progress);
        if (goes_on && before >= 0 && before != is->progress)
            n += snprintf(story + n, sizeof story - (size_t)n, ", after %d", before);
        if (goes_on)
            n += snprintf(story + n, sizeof story - (size_t)n, is->objective < 0 ? ", without an objective" : ", with objective %d", is->objective);
    }
    if (elsewhere) {
        say_place(place, sizeof place);
        snprintf(moved, sizeof moved, "the player is %s", place);
    }
    pthread_mutex_unlock(&lock);
    if (*moved)
        write_line(moved);
    if (*story)
        write_line(story);
    if (*words)
        write_line(words);
}

/* --- The account of a while ---------------------------------------------------- */

static int more(char *text, size_t size, const char *format, ...)
{
    va_list with;
    va_start(with, format);
    int n = vsnprintf(text, size, format, with);
    va_end(with);
    return n < 0 ? 0 : (size_t)n < size ? n : size ? (int)size - 1 : 0;
}

static int say(char *text, size_t size, double now)
{
    char place[160];
    double passed = now - since.from, count = since.pictures ? since.pictures : 1;
    say_place(place, sizeof place);
    int n = snprintf(text, size,
                     "%.0f seconds: %.1f pictures/s, longest %.0f ms, %d late; on screen %.1f/s, longest %.0f ms, %d late\n"
                     "work: %.1f ms a picture, most %.1f; 3D %.1f, most %.1f; copying %.1f, most %.1f; reading %.1f, most %.1f\n"
                     "scene: %.1f frames/s, %u to %u polygons, most %u vertices, %u refused, %u unseen, gone %d times; the camera turned %.0f degrees at most\n"
                     "between: %u made, %u not (%u for the camera's jump), %u of %u shapes known\n"
                     "%s",
                     passed, since.pictures / (passed > 0 ? passed : 1), since.longest * 1000, since.late, since.shown / (passed > 0 ? passed : 1),
                     since.longest_shown * 1000, since.shown_late, since.work / count * 1000, since.most_work * 1000, since.all[SPENT_DRAWING] / count * 1000,
                     since.most[SPENT_DRAWING] * 1000, since.all[SPENT_COPYING] / count * 1000, since.most[SPENT_COPYING] * 1000,
                     since.all[SPENT_READING] / count * 1000, since.most[SPENT_READING] * 1000, since.frames / (passed > 0 ? passed : 1), since.least_polygons,
                     since.most_polygons, since.most_vertices, last.refused - reported.refused, last.unseen - reported.unseen, since.gone, since.turned,
                     last.made - reported.made, last.cuts - reported.cuts, last.jumps - reported.jumps, last.pairs - reported.pairs, last.shapes - reported.shapes, place);
    n = n < 0 ? 0 : (size_t)n < size ? n : (int)size - 1;
    if (last.mission >= 0)
        n += more(text + n, size - (size_t)n, "; the story at %d, objective %d; health %d of %d, least %d, hit %d times", last.progress, last.objective, last.health,
                  last.full_health, since.least_health, since.hits);
    n += more(text + n, size - (size_t)n, "\n");
    double by_chip = since.by_chip ? since.by_chip : 1;
    if (since.by_chip) {
        n += more(text + n, size - (size_t)n, "chip: prepared %.1f ms, most %.1f; waited %.1f, most %.1f; ", since.prepared / by_chip * 1000, since.most_prepared * 1000,
                  since.waited / by_chip * 1000, since.most_waited * 1000);
        if (since.chip > 0)
            n += more(text + n, size - (size_t)n, "the chip itself %.1f, most %.1f; ", since.chip / by_chip * 1000, since.most_chip * 1000);
        n += more(text + n, size - (size_t)n, "%u textures made, of %u texels; tiles %.0f, most %u; %u drawn twice\n", since.textures, since.texels, since.tiles / by_chip, since.most_tiles, since.again);
    }
    for (int i = 0; i < since.run_count; i++)
        n += say_late(&since.runs[i], text + n, size - (size_t)n);
    return n;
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
    char text[5000];
    int held = !pthread_mutex_trylock(&lock); /* the one who holds it may be the one who fell */
    if (since.from > 0) {
        say(text, sizeof text, journal_now());
        journal_note("%s", text);
    }
    if (held)
        pthread_mutex_unlock(&lock);
}
