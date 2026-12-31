/*
 * What went on, counted between two calls of journal_say (every ten seconds:
 * app.c), with the worst of the moments when the player saw pictures come late; and a line at
 * once for pieces of the scene that went and came back, and for what changes round
 * the game: the window, the display, the power, the sound output, a pause.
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
#define SETTLES 1.0 /* seconds: a window that comes back, a size that is being changed */
#define SAID_AFTER 2.0 /* seconds: a pause is said while it lasts, else once it is over */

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
    int menu; /* the page */
} Picture;

static double spent[SPENT]; /* on the picture being made: the game's thread only */
static Drawn drawn;
static double picture_at, shown_at; /* the last ones */
static int stopped; /* said already that no picture comes */
static Picture recent[8]; /* the last ones, one after the other */
static unsigned recent_count;

typedef struct { /* what the FPS counter said, second after second, in a mission */
    int least, below; /* 0: it said nothing; how many times it was not at 60 */
    char at[12];      /* the time of the least */
} Counter;

static struct {
    double from; /* when these began */
    double viewed, made_in;        /* seconds: from one picture to the next, of those that count */
    double hidden, paused;         /* it may be both */
    double in_menu;                /* in a mission; the game goes on being looked at */
    int menus;                     /* times it opened there */
    int others;                    /* pictures nobody looked at: not in what follows */
    double other_work, most_other;
    unsigned kept, missed, gaps, other_gaps;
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
    Counter counter;
} since;
static struct {
    double from, viewed, hidden, paused, in_menu, longest_shown;
    int menus, shown, shown_late, late, gone;
    unsigned gaps, other_gaps;
    Counter counter;
} in_all;
static double hit_at;
static Told last, reported; /* the last frame, and that of the last call */

/* --- Whether somebody looks on ------------------------------------------------- */

static int hidden, paused;
static int skips, pause_said;                /* of this pause: it ends with the scene, it was noted */
static double hidden_at, paused_at, settled; /* the last one: from when pictures count again */
static int first_picture, first_shown;       /* the next one follows a time that does not count */
static double counted_to;

/* The game's menu. Its pages have the names of the English game; two were never met. */
static const char *const menu_pages[] = {"main", "Stat Matrix", "Command Matrix", "Gear Matrix", "Quests", "Config", "saves", "shop", "shop, its goods",
                                         "page 9", "page 10", "Debug Reports", "Trophies", "Collection", "Story", "Enemy Profiles", "Character Files",
                                         "theater", "Tutorials"};
enum { MENU_PAGES = sizeof menu_pages / sizeof *menu_pages };
static struct {
    int page, in_play; /* opened in a mission, not at the title */
    double opened, turned;
    double at[MENU_PAGES]; /* the time spent there */
} menu = {.page = MENU_CLOSED};

static int is_away(double now)
{
    return hidden || paused || now < settled;
}

/* The time up to now, as things were. */
static void count_time(double now)
{
    double time = counted_to > 0 && now > counted_to ? now - counted_to : 0;
    since.hidden += hidden ? time : 0;
    since.paused += paused ? time : 0;
    since.in_menu += menu.page != MENU_CLOSED && menu.in_play ? time : 0;
    counted_to = fmax(counted_to, now);
}

static void begin_again(double from)
{
    settled = from;
    first_picture = first_shown = 1;
    recent_count = 0;
}

/* What may change many times is said five times a minute. 0: not this time. */
enum { SAY_HIDDEN, SAY_PAUSED, SAY_WINDOW, SAY_FULL, SAY_DISPLAY, SAY_SETTINGS, SAY_BEHIND, SAY_POWER, SAY_HEAT, SAY_SOUND, SAY_OUTPUT, SAY_ASKING, SAY_MENU, SAY_MENU_ENDS, SAY_KINDS };
static int may_say(int kind, double now)
{
    static struct {
        double at[5];
        unsigned count;
        int silent;
    } said[SAY_KINDS];
    double *first = &said[kind].at[said[kind].count % 5];
    int may = said[kind].count < 5 || now - *first > 60;
    if (may) {
        *first = now;
        said[kind].count++;
    } else if (!said[kind].silent) {
        journal_note("(it changes often: what follows is not all said)");
    }
    said[kind].silent = !may;
    return may;
}

void journal_hidden(int is, double now)
{
    pthread_mutex_lock(&lock);
    int changed = hidden != (is != 0), stands = paused;
    double time = now - hidden_at;
    if (changed) {
        count_time(now);
        hidden = is != 0;
        hidden_at = now;
        begin_again(hidden ? now : now + SETTLES);
    }
    pthread_mutex_unlock(&lock);
    if (!changed || !may_say(SAY_HIDDEN, now))
        return;
    if (is)
        journal_note("the window is hidden; the game %s", stands ? "is paused" : "goes on");
    else
        journal_note("the window is seen again, after %.0f s", time);
}

int journal_away(void)
{
    pthread_mutex_lock(&lock);
    int is = hidden || paused;
    pthread_mutex_unlock(&lock);
    return is;
}

/* The game says it itself (trace.c). A scene skipped is no pause in the log, though
   the game's box has to be opened for it: what it was is known at its end. */
void journal_paused(int how, double now)
{
    pthread_mutex_lock(&lock);
    int ends = paused && !how, said = pause_said, scene = skips;
    double stood = now - paused_at;
    count_time(now);
    if (how && !paused) {
        paused = 1;
        paused_at = now;
        skips = pause_said = 0;
        begin_again(now);
    } else if (ends) {
        paused = 0;
        if (!hidden)
            begin_again(fmax(settled, now));
    }
    skips |= how == PAUSE_SKIPS;
    pthread_mutex_unlock(&lock);
    if (!ends || !may_say(SAY_PAUSED, now))
        return;
    if (said)
        journal_note("the game goes on, after %.0f s%s", stood, scene ? "; the scene is skipped" : "");
    else if (scene)
        journal_note("a scene is skipped, with Start");
    else
        journal_note("the game was paused for %.1f s, by Start", stood);
}

/* The game says this itself too. What the player often calls a pause: the menu that Start
   opens in the field, or a save point's. It goes on being looked at: its pictures count. */
void journal_menu(int page, double now)
{
    char pages[400] = "";
    if (page < MENU_CLOSED || page >= MENU_PAGES)
        return;
    pthread_mutex_lock(&lock);
    int before = menu.page;
    count_time(now);
    if (before == page) {
        pthread_mutex_unlock(&lock);
        return;
    }
    if (before == MENU_CLOSED) {
        memset(&menu, 0, sizeof menu);
        menu.opened = now;
        menu.in_play = last.mission >= 0;
        since.menus += menu.in_play;
    } else {
        menu.at[before] += now - menu.turned;
    }
    menu.page = page;
    menu.turned = now;
    double stood = now - menu.opened;
    for (int i = 0, n = 0; i < MENU_PAGES && page == MENU_CLOSED && n < (int)sizeof pages; i++)
        if (menu.at[i] > 0)
            n += snprintf(pages + n, sizeof pages - (size_t)n, "%s %s %.1f", n ? "," : ":", menu_pages[i], menu.at[i]);
    pthread_mutex_unlock(&lock);
    if (before == MENU_CLOSED && may_say(SAY_MENU, now))
        journal_note("the menu opens: %s", menu_pages[page]);
    else if (page == MENU_CLOSED && may_say(SAY_MENU_ENDS, now))
        journal_note("the menu was open for %.1f s%s", stood, pages);
}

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
    count_time(now);
    double took = now - picture_at, work = took - spent[SPENT_WAITING];
    int is_first = first_picture;
    if (picture_at > 0 && is_away(now)) {
        since.others++;
        since.other_work += work;
        most(&since.most_other, work);
    } else if (picture_at > 0 && !is_first) {
        since.pictures++;
        since.made_in += took;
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
        *p = (Picture){.at = now, .took = took, .drawn = drawn, .scene = last, .menu = menu.page, .hit = hit_at > 0 && now - hit_at < 1 ? now - hit_at : -1};
        memcpy(p->spent, spent, sizeof spent);
        if (is)
            p->hour = is->tm_hour, p->minute = is->tm_min, p->second = is->tm_sec + (double)(t.tv_nsec / 100000000) / 10;
    }
    first_picture = is_away(now);
    int again = stopped, stands = paused && !pause_said && !skips && now - paused_at > SAID_AFTER;
    pause_said |= stands;
    stopped = 0;
    picture_at = now;
    memset(spent, 0, sizeof spent);
    drawn = (Drawn){0};
    pthread_mutex_unlock(&lock);
    if (again)
        journal_note("pictures come again");
    if (stands && may_say(SAY_PAUSED, now))
        journal_note("the game is paused, by Start");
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
    char where[200], more[200] = "", chip[40] = "", many[80] = "", hit[40] = "", in_menu[60] = "";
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
    if (p->menu != MENU_CLOSED)
        snprintf(in_menu, sizeof in_menu, ", in the menu (%s)", menu_pages[p->menu]);
    int n = snprintf(text, size, "  %02d:%02d:%04.1f seen late: %s%.0f ms; %s %.0f ms: the game %.1f, 3D %.1f%s, copying %.1f, reading %.1f, waiting %.1f; %u polygons, %s%s%s\n",
                     run->hour, run->minute, run->second, many, p->seen * 1000, p->took > LATE ? "made in" : "but made in", p->took * 1000, work * 1000,
                     p->spent[SPENT_DRAWING] * 1000, more, p->spent[SPENT_COPYING] * 1000, p->spent[SPENT_READING] * 1000, p->spent[SPENT_WAITING] * 1000,
                     p->scene.polygons, where, in_menu, hit);
    return n < 0 ? 0 : (size_t)n < size ? n : size ? (int)size - 1 : 0;
}

void journal_shown(double now)
{
    pthread_mutex_lock(&lock);
    count_time(now);
    if (shown_at > 0 && !first_shown && !is_away(now)) {
        double seen = now - shown_at;
        since.shown++;
        since.viewed += seen;
        most(&since.longest_shown, seen);
        if (seen > LATE_SHOWN) {
            since.shown_late++;
            keep_worst(seen);
        }
    }
    first_shown = is_away(now);
    shown_at = now;
    pthread_mutex_unlock(&lock);
}

static void add_counter(Counter *to, const Counter *more)
{
    int below = to->below + more->below;
    if (more->least && (!to->least || more->least < to->least))
        *to = *more;
    to->below = below;
}

/* Only a second that was in view from its beginning to its end: the title and the
   first pictures of all are not the game's pace. */
void journal_counter(int rate, double from, double to)
{
    Counter is = {.least = rate, .below = rate < 60};
    time_t second = time(0);
    const struct tm *t = localtime(&second);
    if (t)
        strftime(is.at, sizeof is.at, "%H:%M:%S", t);
    pthread_mutex_lock(&lock);
    if (!is_away(to) && from >= settled && last.frame && last.mission >= 0)
        add_counter(&since.counter, &is);
    pthread_mutex_unlock(&lock);
}

void journal_watch(double now)
{
    static double before, date_before;
    char place[160];
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t); /* the other clock may stop while the computer sleeps */
    double date = (double)t.tv_sec + (double)t.tv_nsec / 1e9, slept = fmax(now - before, date - date_before);
    int woke = before > 0 && slept > 5;
    before = now, date_before = date;
    if (woke)
        journal_note("nothing ran for %.0f s: the computer slept, or the date was changed, or it had no time for the game", slept);
    pthread_mutex_lock(&lock);
    if (woke) {
        counted_to = now;
        begin_again(now + SETTLES);
        picture_at = picture_at > 0 ? now : 0;
    }
    count_time(now);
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
    if (is->full_health) /* it may be 0 */
        since.least_health = last.full_health && is->mission == last.mission && since.least_health < is->health ? since.least_health : is->health;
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

/* --- What surrounds the game ---------------------------------------------------- */

static double asked_at; /* when the output last asked for sound, 0 before the first time */
static int silent;      /* said already that it does not */

void journal_counts(unsigned kept, unsigned missed, unsigned asked, unsigned gaps, int loud, double now)
{
    static unsigned kept_before, missed_before, asked_before, gaps_before;
    double time = 0;
    pthread_mutex_lock(&lock);
    int away = is_away(now);
    if (!away)
        since.kept += kept - kept_before, since.missed += missed - missed_before;
    *(away || !loud ? &since.other_gaps : &since.gaps) += gaps - gaps_before;
    int stops = 0, again = silent && asked != asked_before;
    if (asked != asked_before) {
        time = now - asked_at;
        asked_at = now;
        silent = 0;
    } else if (asked_at > 0 && now - asked_at > 1 && !silent) {
        stops = silent = 1;
    }
    kept_before = kept, missed_before = missed, asked_before = asked, gaps_before = gaps;
    pthread_mutex_unlock(&lock);
    if ((stops || again) && !may_say(SAY_ASKING, now))
        return;
    if (stops)
        journal_note("the sound output asks for nothing any more");
    if (again)
        journal_note("the sound output asks again, after %.0f s", time);
}

const char *journal_sound(const char *is)
{
    static char text[80]; /* the window's thread only */
    pthread_mutex_lock(&lock);
    int stops = silent;
    snprintf(text, sizeof text, "it asks for nothing since %.0f s", journal_now() - asked_at);
    pthread_mutex_unlock(&lock);
    return stops ? text : is;
}

static void say_display(const Around *is, char *text, size_t size)
{
    char beat[40] = "";
    if (is->beat)
        snprintf(beat, sizeof beat, ", %d a second at most", is->beat);
    snprintf(text, size, "%d x %d at %.2g%s", is->display_wide, is->display_high, is->scale, beat);
}

static void say_power(const Around *is, char *text, size_t size)
{
    snprintf(text, size, "%s%s", is->battery < 0 ? "not known" : is->battery ? "battery" : "mains", is->frugal ? ", the computer saves it" : "");
}

/* What is being changed, a size with the mouse, is said once it stays. */
static int stays(int same_as_said, int same_as_before, double *from, double now)
{
    if (same_as_said || !same_as_before)
        *from = now;
    return !same_as_said && now - *from >= SETTLES;
}

/* Another application is in front, but the game can be seen: hidden, or behind its own
   settings, other lines say it. */
static void look_in_front(const Around *is, double now)
{
    static int said;
    static double from;
    pthread_mutex_lock(&lock);
    int unseen = hidden;
    pthread_mutex_unlock(&lock);
    if (!is->behind || is->settings || unseen) {
        if (said && (!is->behind || is->settings) && may_say(SAY_BEHIND, now)) /* the player is back to open them */
            journal_note("the window is in front again, after %.0f s", now - from);
        said = 0;
        from = now;
    } else if (!said && now - from >= SETTLES) {
        said = 1;
        if (may_say(SAY_BEHIND, now))
            journal_note("the window has not been in front for %.0f s; the game goes on", now - from);
    }
}

void journal_around(const Around *is, double now)
{
    static Around said, before;
    static char sound[200];
    static double window_from, display_from;
    static int any;
    char display[100], power[60];
    look_in_front(is, now);
    say_display(is, display, sizeof display);
    say_power(is, power, sizeof power);
    if (!any++) {
        journal_note("window %d x %d%s; display %s; power: %s; heat: %s; sound output: %s%s%s", is->wide, is->high, is->full ? ", full screen" : "", display, power,
                     is->heat ? is->heat : "not known", is->sound, *is->output ? ", " : "", is->output);
        said = before = *is;
        snprintf(sound, sizeof sound, "%s", is->sound);
        return;
    }
#define SAME(a, b, what) ((a)->what == (b)->what)
#define SAME_DISPLAY(a, b) (SAME(a, b, display_wide) && SAME(a, b, display_high) && SAME(a, b, beat) && SAME(a, b, scale))
#define SAME_WINDOW(a, b) (SAME(a, b, wide) && SAME(a, b, high))
    if (!SAME(is, &said, full) && may_say(SAY_FULL, now))
        journal_note(is->full ? "full screen" : "no longer full screen");
    said.full = is->full;
    if (stays(SAME_DISPLAY(is, &said), SAME_DISPLAY(is, &before), &display_from, now)) {
        said.display_wide = is->display_wide, said.display_high = is->display_high, said.beat = is->beat, said.scale = is->scale;
        if (may_say(SAY_DISPLAY, now))
            journal_note("the window is on another display, or it has changed: %s", display);
    }
    if (stays(SAME_WINDOW(is, &said), SAME_WINDOW(is, &before), &window_from, now)) {
        said.wide = is->wide, said.high = is->high;
        if (may_say(SAY_WINDOW, now))
            journal_note("the window's size: %d x %d", is->wide, is->high);
    }
    if (!SAME(is, &said, settings) && may_say(SAY_SETTINGS, now))
        journal_note(is->settings ? "the settings are open; the game goes on" : "the settings are closed");
    said.settings = is->settings;
    if ((!SAME(is, &said, battery) || !SAME(is, &said, frugal)) && may_say(SAY_POWER, now))
        journal_note("power: %s", power);
    said.battery = is->battery, said.frugal = is->frugal;
    if (is->heat && said.heat && strcmp(is->heat, said.heat) && may_say(SAY_HEAT, now))
        journal_note("heat: %s", is->heat);
    said.heat = is->heat;
    if (strcmp(is->sound, sound)) {
        snprintf(sound, sizeof sound, "%s", is->sound);
        if (may_say(SAY_SOUND, now))
            journal_note("sound output: %s", is->sound);
    }
    if (strcmp(is->output, said.output) && may_say(SAY_OUTPUT, now))
        journal_note("the sound goes to another output: %s", *is->output ? is->output : "none");
    memcpy(said.output, is->output, sizeof said.output);
    before = *is;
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

static const char *say_counter(const Counter *is)
{
    static char text[90];
    *text = 0;
    if (is->least)
        snprintf(text, sizeof text, ", the FPS counter at %d at least (%s), below 60 for %d s", is->least, is->at, is->below);
    return text;
}

static int say(char *text, size_t size, double now)
{
    char place[160];
    count_time(now);
    double passed = now - since.from, count = since.pictures ? since.pictures : 1;
    int whole = !since.others && since.viewed > passed * 0.9;
    double viewed = whole ? passed : since.viewed, by = viewed > 0 ? viewed : 1, made_by = whole || since.made_in <= 0 ? by : since.made_in;
    int n = more(text, size, "%.0f seconds", passed);
#define SAY(...) (n += more(text + n, size - (size_t)n, __VA_ARGS__))
    if (!whole)
        SAY(", %.1f of them in view (hidden %.1f, paused %.1f)", viewed, since.hidden, since.paused);
    if (since.pictures || whole)
        SAY(": %.1f pictures/s, longest %.0f ms, %d late; on screen %.1f/s, longest %.0f ms, %d late%s\n"
            "work: %.1f ms a picture, most %.1f; 3D %.1f, most %.1f; copying %.1f, most %.1f; reading %.1f, most %.1f",
            since.pictures / made_by, since.longest * 1000, since.late, since.shown / by, since.longest_shown * 1000, since.shown_late, say_counter(&since.counter), since.work / count * 1000,
            since.most_work * 1000, since.all[SPENT_DRAWING] / count * 1000, since.most[SPENT_DRAWING] * 1000, since.all[SPENT_COPYING] / count * 1000,
            since.most[SPENT_COPYING] * 1000, since.all[SPENT_READING] / count * 1000, since.most[SPENT_READING] * 1000);
    SAY("\n");
    if (since.others)
        SAY("out of view: %.1f pictures/s, %.1f ms of work each, most %.1f\n", since.others / (passed - viewed > 0 ? passed - viewed : 1),
            since.other_work / since.others * 1000, since.most_other * 1000);
    if (since.frames || whole)
        SAY("scene: %.1f frames/s, %u to %u polygons, most %u vertices, %u refused, %u unseen, gone %d times; the camera turned %.0f degrees at most\n"
            "between: %u made, %u not (%u for the camera's jump), %u of %u shapes known\n",
            since.frames / (passed - since.paused > 0.1 ? passed - since.paused : 1), since.least_polygons, since.most_polygons, since.most_vertices, last.refused - reported.refused,
            last.unseen - reported.unseen, since.gone, since.turned, last.made - reported.made, last.cuts - reported.cuts, last.jumps - reported.jumps,
            last.pairs - reported.pairs, last.shapes - reported.shapes);
    say_place(place, sizeof place);
    SAY("%s", place);
    if (last.mission >= 0)
        SAY("; the story at %d, objective %d; health %d of %d, least %d, hit %d times", last.progress, last.objective, last.health, last.full_health,
            since.least_health, since.hits);
    if (since.in_menu > 0)
        SAY("; in the menu for %.1f s%s%s", since.in_menu, menu.page == MENU_CLOSED ? "" : ", now at ", menu.page == MENU_CLOSED ? "" : menu_pages[menu.page]);
    SAY("\n");
    double by_chip = since.by_chip ? since.by_chip : 1;
    if (since.by_chip) {
        SAY("chip: prepared %.1f ms, most %.1f; waited %.1f, most %.1f; ", since.prepared / by_chip * 1000, since.most_prepared * 1000,
            since.waited / by_chip * 1000, since.most_waited * 1000);
        if (since.chip > 0)
            SAY("the chip itself %.1f, most %.1f; ", since.chip / by_chip * 1000, since.most_chip * 1000);
        SAY("%u textures made, of %u texels; tiles %.0f, most %u; %u drawn twice\n", since.textures, since.texels, since.tiles / by_chip, since.most_tiles, since.again);
    }
    for (int i = 0; i < since.run_count; i++)
        n += say_late(&since.runs[i], text + n, size - (size_t)n);
    if (since.pictures)
        SAY("in view: %u pictures shown twice, %u not shown; sound gaps: %u heard, %u not\n", since.kept, since.missed, since.gaps, since.other_gaps);
    else if (since.gaps + since.other_gaps)
        SAY("sound gaps: %u heard, %u not\n", since.gaps, since.other_gaps);
    return n;
}

/* To what the whole game was. */
static void add_up(void)
{
    in_all.viewed += since.viewed, in_all.hidden += since.hidden, in_all.paused += since.paused;
    in_all.in_menu += since.in_menu, in_all.menus += since.menus;
    in_all.shown += since.shown, in_all.shown_late += since.shown_late, in_all.late += since.late, in_all.gone += since.gone;
    in_all.gaps += since.gaps, in_all.other_gaps += since.other_gaps;
    most(&in_all.longest_shown, since.longest_shown);
    add_counter(&in_all.counter, &since.counter);
}

int journal_say_all(char *text, size_t size, double now)
{
    pthread_mutex_lock(&lock);
    int n = in_all.from > 0 ? more(text, size, "in all: %.0f seconds, %.0f of them in view (hidden %.0f, paused %.0f): on screen %.1f/s, longest %.0f ms, %d late%s, %d made late; "
                                              "pieces gone %d times; the menu opened %d times, %.0f s; sound gaps: %u heard, %u not", now - in_all.from, in_all.viewed, in_all.hidden, in_all.paused,
                                   in_all.shown / (in_all.viewed > 0 ? in_all.viewed : 1), in_all.longest_shown * 1000, in_all.shown_late, say_counter(&in_all.counter), in_all.late, in_all.gone, in_all.menus, in_all.in_menu, in_all.gaps,
                                   in_all.other_gaps) : 0;
    pthread_mutex_unlock(&lock);
    return n;
}

int journal_say(char *text, size_t size, double now)
{
    pthread_mutex_lock(&lock);
    int n = since.from > 0 ? say(text, size, now) : 0;
    if (n)
        add_up();
    else
        in_all.from = now;
    memset(&since, 0, sizeof since);
    since.from = counted_to = now;
    since.least_health = last.health;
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
