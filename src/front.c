/*
 * What passes between the game, which runs on its own thread, and the window
 * and the sound output of the native program (mac, windows): the pictures,
 * the player's keys and stylus, the sound.
 */
#include "journal.h"
#include "runtime_native.h"

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int started;

void front_start(void)
{
    started = 1;
}

int front_open(void)
{
    return started;
}

/* --- The display's beat ------------------------------------------------------- */

/* The DS's display makes 59.83 pictures a second and the computer's 60, or 120:
   left alone, one is regularly shown twice, and around that moment some are
   missed, for the time it takes to draw them varies. So the game's clock follows
   the display's, a little faster or slower, and a picture is ready in the middle
   between two beats. The sound follows by itself (front_listen). Where the
   display is nothing like it (75, 144 a second), each goes its own way. */
#define DS_PICTURE 0.0167148 /* seconds: 263 lines of 2130 cycles, of 33513982 a second */
#define MOST_OFF 0.012       /* between the two clocks */

static pthread_mutex_t beat_lock = PTHREAD_MUTEX_INITIALIZER;
static double beat_at, beat_long; /* the last beat a picture is taken at, and from one to the next: 0 when they do not go together */
static double beat_display;       /* the display's own beat, in seconds */
static double mean_late;          /* how far from the middle pictures come, in beats: a mean */
static _Atomic double clock_rate = 1;     /* of the game's clock */
static _Atomic unsigned twice, lost; /* pictures kept for two beats, and never shown, since they go together */

static double seconds_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* The display begins a refresh, one of so many seconds. Returns whether a new
   picture is to be taken for it: at 120 a second, every other time. */
int front_beat(double now, double period)
{
    pthread_mutex_lock(&beat_lock);
    double times = period > 0 ? floor(DS_PICTURE / period + 0.5) : 0, every = times * period;
    int take = 1;
    beat_display = period;
    if (times < 1 || fabs(DS_PICTURE / every - 1) > MOST_OFF) {
        beat_long = 0;
        clock_rate = 1;
    } else if (beat_long != every || now - beat_at > 5 * every || now < beat_at) {
        beat_long = every;
        beat_at = now;
        mean_late = 0;
        clock_rate = DS_PICTURE / every;
    } else if (now - beat_at < every - period / 2) {
        take = 0;
    } else { /* the message of a beat may come a little late */
        double early = fmod(now - beat_at + every / 2, every) - every / 2;
        beat_at = now - early + early * 0.1;
    }
    pthread_mutex_unlock(&beat_lock);
    return take;
}

/* The window has not heard of the display for a while. */
void front_no_beat(void)
{
    pthread_mutex_lock(&beat_lock);
    beat_long = beat_display = 0;
    clock_rate = 1;
    pthread_mutex_unlock(&beat_lock);
}

/* A picture is ready, and so many wait to be shown before it: the clock goes
   faster when they come late, and slower while they wait too long. */
static void keep_pace(double now, int before)
{
    pthread_mutex_lock(&beat_lock);
    if (beat_long > 0) {
        double place = (now - beat_at) / beat_long;
        mean_late += (place - floor(place) - 0.5 - before - mean_late) * 0.05;
        double most = mean_late < -0.5 ? -0.5 : mean_late > 0.5 ? 0.5 : mean_late;
        clock_rate = DS_PICTURE / beat_long * (1 + most * 0.016);
    }
    pthread_mutex_unlock(&beat_lock);
}

/* The game's clock, from the computer's: both in nanoseconds. */
unsigned long long front_clock(unsigned long long now)
{
    static unsigned long long last, made;
    static double part;
    if (!last)
        made = last = now;
    part += (double)(now - last) * clock_rate;
    last = now;
    made += (unsigned long long)part;
    part -= floor(part);
    return made;
}

void front_beat_counts(unsigned *kept, unsigned *missed)
{
    *kept = twice;
    *missed = lost;
}

void front_beat_state(char *out, unsigned size)
{
    pthread_mutex_lock(&beat_lock);
    if (beat_display > 0)
        snprintf(out, size, "display: %.1f a second, %s; %u pictures shown twice, %u not shown", 1 / beat_display,
                 beat_long > 0 ? "together" : "on its own", twice, lost);
    else
        snprintf(out, size, "display: not heard");
    pthread_mutex_unlock(&beat_lock);
}

/* --- Pictures --------------------------------------------------------------- */

/* Five of each, 0x00RRGGBB, that change hands and are not copied: the one the
   game fills, those complete that wait for the window, its own and the one it had
   before. Where the game follows the display two may wait: after one that took
   long the next comes soon, and each has its beat. Else only the last one does. */
static struct {
    unsigned colors[2][FRONT_ROOM];
    int scales[2], widths[2];
    int still; /* its 3D is that of the picture before */
    double at; /* when it was made, in seconds */
} store[5];
static int filled = 0, waiting[2] = {1, 4}, taken_now = 2, taken_before = 3;
static int fresh; /* how many wait, the first one first */
static _Atomic int picture_rate; /* pictures in the last whole second: 60 at the DS's speed */
static _Atomic int load; /* of the processor in that second: 100 is one core all the time */
static _Atomic int wanted_scale;

int front_scale(void)
{
    return wanted_scale;
}

void front_set_scale(int scale)
{
    wanted_scale = scale;
}

int front_rate(void)
{
    return picture_rate;
}

/* What the player sees, unlike front_rate: a picture whose 3D has not moved is no
   new one, nor is one the window had no time for. Where nothing moves at all, or
   without 3D, every picture counts. The time is that of the window, from one
   picture it took to another: when they were made changes with the work they took,
   and nobody sees it. */
static _Atomic int shown_rate;

int front_shown(void)
{
    return shown_rate;
}

/* How far from its moment a picture may be taken: nothing where the game follows
   the display, else a refresh, which a picture then waits for more or less. */
static double least_step(void)
{
    pthread_mutex_lock(&beat_lock);
    double step = beat_long > 0 ? 0 : beat_display > 0 ? beat_display : 0.0084; /* not heard: as often as the window looks */
    pthread_mutex_unlock(&beat_lock);
    return step;
}

static void count_shown(int still, double now)
{
    static double since;
    static int all, moved;
    double took = now - since;
    all++;
    moved += !still;
    if (fabs(took - all * DS_PICTURE) < least_step())
        took = all * DS_PICTURE;
    if (took < 1 - DS_PICTURE / 2) /* halfway between two pictures: the same number each time */
        return;
    shown_rate = took < 3 ? (int)((moved ? moved : all) / took + 0.5) : 0; /* longer: the first one, or the computer was asleep */
    if (shown_rate)
        journal_counter(shown_rate, since, now);
    since = now;
    all = moved = 0;
}

int front_load(void)
{
    return load;
}

static void count_picture(void)
{
    static time_t second;
    static int count;
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    if (t.tv_sec != second) {
        picture_rate = t.tv_sec == second + 1 ? count : 0;
        static double worked, at;
        struct timespec used;
        clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &used);
        double work = used.tv_sec + used.tv_nsec / 1e9, now = t.tv_sec + t.tv_nsec / 1e9;
        load = (int)((work - worked) / (now - at) * 100 + 0.5);
        worked = work, at = now;
        second = t.tv_sec;
        count = 0;
    }
    count++;
}

static void convert(const void *from, int scale, int which, int screen)
{
    static unsigned colors[0x8000];
    if (!colors[1])
        for (unsigned c = 0; c < 0x8000; c++) {
            unsigned r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31;
            colors[c] = (r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2);
        }
    int times = scale & (FRONT_FINE - 1), width = scale & FRONT_WIDE ? FRONT_WIDTH : 256, count = 192 * width * times * times;
    unsigned *restrict to = store[which].colors[screen];
    if (scale & FRONT_FINE) {
        const unsigned *restrict all = from;
        for (int i = 0; i < count; i++)
            to[i] = (all[i] & 255) << 16 | (all[i] & 0xFF00) | (all[i] >> 16 & 255);
    } else {
        const unsigned short *restrict few = from;
        for (int i = 0; i < count; i++)
            to[i] = colors[few[i] & 0x7FFF];
    }
    store[which].scales[screen] = times;
    store[which].widths[screen] = width;
}

/* The picture filled, ready at this time, waits for the window. */
static void put_picture(double now)
{
    pthread_mutex_lock(&lock);
    int together = beat_long > 0;
    keep_pace(now, fresh < 2 ? fresh : 1);
    while (fresh > together) { /* no room: the first one is never shown */
        int was = waiting[0], next = fresh > 1 ? waiting[1] : filled;
        store[next].still &= store[was].still; /* since the one the window has */
        waiting[0] = waiting[1];
        waiting[1] = was;
        fresh--;
        lost += together;
    }
    int free = waiting[fresh];
    waiting[fresh++] = filled;
    filled = free;
    pthread_mutex_unlock(&lock);
}

/* The window takes the next one: 0 when there is none, and it keeps its own. */
static int take_picture(void)
{
    int is = fresh > 0;
    if (is) {
        int was = taken_before;
        taken_before = taken_now;
        taken_now = waiting[0];
        waiting[0] = waiting[1];
        waiting[1] = was;
        fresh--;
    }
    twice += !is && beat_long > 0;
    return is;
}

void front_picture(const void *top, int top_scale, const void *bottom, int bottom_scale)
{
    count_picture();
    double from = seconds_now();
    convert(top, top_scale, filled, 0);
    convert(bottom, bottom_scale, filled, 1);
    int still = ((top_scale | bottom_scale) & (FRONT_SEEN | FRONT_MOVED)) == FRONT_SEEN;
    store[filled].at = seconds_now();
    journal_spent(SPENT_COPYING, store[filled].at - from);
    journal_picture(store[filled].at);
    store[filled].still = still;
    put_picture(store[filled].at);
}

int front_take(unsigned *now[2], unsigned *before[2], int scales[2], int widths[2])
{
    pthread_mutex_lock(&lock);
    int is = take_picture();
    pthread_mutex_unlock(&lock);
    if (is) {
        double at = seconds_now();
        journal_shown(at);
        count_shown(store[taken_now].still, at);
    }
    for (int s = 0; s < 2; s++) {
        now[s] = store[taken_now].colors[s];
        before[s] = store[taken_before].colors[s];
        scales[s] = store[taken_now].scales[s];
        widths[s] = store[taken_now].widths[s];
    }
    return is;
}

/* --- Keys and stylus -------------------------------------------------------- */

#define SHORTEST 3 /* frames: a press is seen that long at least */
static unsigned held;        /* bits 0-11 the keys, 12 the stylus */
static int pen_x, pen_y;
static int left[13];         /* frames a press still lasts */

static void press(unsigned bits, unsigned mask)
{
    pthread_mutex_lock(&lock);
    for (int i = 0; i < 13; i++)
        if ((bits & ~held) >> i & 1)
            left[i] = SHORTEST;
    held = (held & ~mask) | bits;
    pthread_mutex_unlock(&lock);
}

void front_hold(unsigned keys)
{
    press(keys & 0xFFF, 0xFFF);
}

/* A wheel's notch is no press that lasts: it makes one, long enough to be
   seen, then a pause as long, so that each notch counts. Those waiting are few,
   so that the game stops with the wheel; the other way forgets them. */
#define MOST_TAPS 4
static unsigned tap;          /* the key */
static int tap_left, tap_more; /* frames of this one, presses after it */

void front_tap(unsigned key)
{
    pthread_mutex_lock(&lock);
    if (key != tap || !tap_left) {
        tap = key & 0xFFF;
        tap_left = 2 * SHORTEST;
        tap_more = 0;
    } else if (tap_more < MOST_TAPS - 1) {
        tap_more++;
    }
    pthread_mutex_unlock(&lock);
}

void front_pen(int down, int x, int y)
{
    if (down) {
        pthread_mutex_lock(&lock);
        pen_x = x < 0 ? 0 : x > 255 ? 255 : x;
        pen_y = y < 0 ? 0 : y > 191 ? 191 : y;
        pthread_mutex_unlock(&lock);
    }
    press(down ? 1u << FRONT_PEN : 0, 1u << FRONT_PEN);
}

/* Once a frame. */
unsigned front_input(void)
{
    pthread_mutex_lock(&lock);
    unsigned bits = held;
    for (int i = 0; i < 13; i++)
        if (left[i]) {
            left[i]--;
            bits |= 1u << i;
        }
    if (tap_left) {
        if (tap_left > SHORTEST)
            bits |= tap;
        if (!--tap_left && tap_more) {
            tap_more--;
            tap_left = 2 * SHORTEST;
        }
    }
    bits |= (unsigned)pen_x << 16 | (unsigned)pen_y << 24;
    pthread_mutex_unlock(&lock);
    return bits;
}

/* --- Sound ------------------------------------------------------------------ */

/* The game makes 32768 samples a second of its clock; the output takes them
   by its own. The output reads a little faster or slower to keep WANTED
   samples waiting. */
#define ROOM 16384u /* a power of two */
#define WANTED 2000 /* 61 ms */
static short ring[ROOM][2];
static _Atomic unsigned written, taken;

/* For reports: what came in and went out. */
static _Atomic unsigned made, asked, gaps;
static _Atomic int loudest;

void front_sound(const short *samples, unsigned frames)
{
    if (!started)
        return;
    made += frames;
    for (unsigned i = 0; i < frames * 2; i += 16)
        if (samples[i] > loudest)
            loudest = samples[i];
    unsigned at = atomic_load_explicit(&written, memory_order_relaxed);
    unsigned room = ROOM - 8 - (at - atomic_load_explicit(&taken, memory_order_acquire));
    if (frames > room)
        frames = room; /* nobody listens */
    for (unsigned i = 0; i < frames; i++)
        memcpy(ring[(at + i) % ROOM], samples + i * 2, 4);
    atomic_store_explicit(&written, at + frames, memory_order_release);
}

static _Atomic float wanted_volume = 1;

void front_set_volume(double volume)
{
    wanted_volume = volume < 0 ? 0 : volume > 1 ? 1 : (float)volume;
}

void front_sound_state(char *out, unsigned size)
{
    snprintf(out, size, "made %u, asked %u, waiting %d, gaps %u, loudest %d", made, asked, (int)(written - taken), gaps, loudest);
}

void front_sound_counts(unsigned *asked_for, unsigned *stopped)
{
    *asked_for = asked;
    *stopped = gaps;
}

void front_listen(short *out, unsigned frames, double rate)
{
    static double part;      /* of a sample, past `taken` */
    static double level = WANTED;
    static int flowing;
    unsigned at = atomic_load_explicit(&taken, memory_order_relaxed);
    int waiting = (int)(atomic_load_explicit(&written, memory_order_acquire) - at);
    /* Old sound is left out: when it begins, and after the start-up, where the
       game is ahead of its clock for a moment. */
    if (waiting > (flowing ? WANTED * 4 : WANTED * 2)) {
        at += (unsigned)(waiting - WANTED);
        waiting = WANTED;
        level = WANTED;
    }
    if (!flowing && waiting >= WANTED) {
        flowing = 1;
        level = WANTED;
    }
    level += (waiting - level) * 0.02;
    double off = (level - WANTED) / WANTED;
    double step = (1 + (off > 1 ? 1 : off) * 0.01) * 32768 / rate;
    asked += frames;
    unsigned i = 0;
    for (; flowing && i < frames; i++) {
        if (waiting < 4) {
            flowing = 0;
            gaps++;
            break;
        }
        double t = part;
        for (int side = 0; side < 2; side++) { /* a cubic through four samples */
            double a = ring[at % ROOM][side], b = ring[(at + 1) % ROOM][side];
            double c = ring[(at + 2) % ROOM][side], d = ring[(at + 3) % ROOM][side];
            double v = b + 0.5 * t * (c - a + t * (2 * a - 5 * b + 4 * c - d + t * (3 * (b - c) + d - a)));
            out[i * 2 + side] = (short)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
        part += step;
        int whole = (int)part;
        part -= whole;
        at += (unsigned)whole;
        waiting -= whole;
    }
    memset(out + i * 2, 0, (frames - i) * 4);
    /* The game goes on at its own pace whatever the volume. A change is spread
       over a hundredth of a second: at once, it would click. */
    static float volume = 1;
    float wanted = wanted_volume, step_by = (float)(100 / rate);
    for (unsigned k = 0; k < frames && (volume != 1 || wanted != 1); k++) {
        volume = volume < wanted - step_by ? volume + step_by : volume > wanted + step_by ? volume - step_by : wanted;
        for (int side = 0; side < 2; side++)
            out[k * 2 + side] = (short)((float)out[k * 2 + side] * volume);
    }
    atomic_store_explicit(&taken, at, memory_order_release);
}
