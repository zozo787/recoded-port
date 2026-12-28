/*
 * The renderer (raster.c), compiled for this machine instead of being
 * converted with the game, and shared between several threads: groups of
 * lines are handed out to whoever is free. The game waits for the frame, so
 * the memory it is drawn from stays still.
 *
 * The other threads ask for little urgency: a Mac then gives them its frugal
 * cores, which do the same work for a fraction of the heat. When two pictures
 * running take long, they ask for as much as the game, until it is calm again.
 *
 * Drawn larger than the DS does, a frame goes to the graphics chip instead, if
 * there is one that can (raster_gpu.h): the same picture, for less.
 */
#include "runtime_native.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <dlfcn.h>
#endif

typedef unsigned char kh_u8;
typedef unsigned short kh_u16;
typedef unsigned int kh_u32;
#define kh_memset memset
#define kh_memcpy memcpy
static unsigned char *memory;
#define KH_AT(a) ((void *)(memory + (a)))
#define KH_RASTER_NATIVE
#include "raster.c"
#include "raster_gpu.h"

#define GROUPS 24 /* of 8 DS lines */
#define MOST 5    /* threads: the game's and four more, as many as a Mac has frugal cores */
#define LONG 6e-3 /* seconds to draw: a little more, with the rest of the game, and pictures are missed */

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t begun = PTHREAD_COND_INITIALIZER, done = PTHREAD_COND_INITIALIZER;
static unsigned turn; /* counts the frames shared out */
static int helpers;
static _Atomic int next_group, drawn_groups, hurried;

static void take_groups(void)
{
    int g;
    while ((g = next_group++) < GROUPS) {
        int lines = height / GROUPS; /* of the frame that this group is of */
        kh_raster_lines(g * lines, (g + 1) * lines);
        if (++drawn_groups == GROUPS) {
            pthread_mutex_lock(&lock);
            pthread_cond_signal(&done);
            pthread_mutex_unlock(&lock);
        }
    }
}

/* Whether the helpers are to hurry, from what the last picture took. They begin
   at the second long one: a fight does not wait. They stop when the frugal
   cores, about three times slower, would do for five seconds running; if that
   soon proves wrong, the next time they wait longer. */
static int pace(int hurry, double took)
{
    enum { REST = 300, MOST_REST = 3600 }; /* pictures */
    static int strain, calm, rest = REST;
    if (hurry) {
        calm = took < LONG / 3 ? calm + 1 : 0;
        if (calm < rest)
            return 1;
        calm = strain = 0;
        return 0;
    }
    calm++; /* pictures since then */
    strain = took > LONG ? strain + 4 : strain > 0 ? strain - 1 : 0;
    if (strain < 7)
        return 0;
    rest = calm >= 2 * REST ? REST : rest < MOST_REST ? rest * 2 : rest;
    calm = 0;
    return 1;
}

static void *help(void *unused)
{
    unsigned seen = 0;
#if defined(__APPLE__)
    int (*urgency)(unsigned, int) = dlsym(RTLD_DEFAULT, "pthread_set_qos_class_self_np");
    unsigned asked = 0x11;
    if (urgency)
        urgency(asked, 0);
#endif
    pthread_mutex_lock(&lock);
    for (;;) {
        while (seen == turn)
            pthread_cond_wait(&begun, &lock);
        seen = turn;
        pthread_mutex_unlock(&lock);
#if defined(__APPLE__)
        unsigned now = hurried ? 0x21 /* as the game's own thread */ : 0x11;
        if (now != asked && urgency)
            urgency(asked = now, 0);
#endif
        take_groups();
        pthread_mutex_lock(&lock);
    }
    return 0;
}

static long processors(void)
{
#if defined(_WIN32)
    return pthread_num_processors_np(); /* <windows.h> has names of raster.c's */
#else
    return sysconf(_SC_NPROCESSORS_ONLN);
#endif
}

static void start_helpers(void)
{
    const char *asked = getenv("KH_3D_THREADS"), *slow = getenv("KH_3D_SLOW");
    one_by_one = slow && *slow == '1';
    long threads = asked ? atoi(asked) : processors() - 1; /* one is left to the sound and the window */
    threads = threads > MOST ? MOST : threads;
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
    for (long i = 1; i < threads; i++) {
        pthread_t thread;
        if (!pthread_create(&thread, &attributes, help, 0))
            helpers++;
    }
}

/* The chip: whether it is wanted, and what is known of it. */
static _Atomic int chip_wanted;
enum { CHIP_UNKNOWN, CHIP_OPENING, CHIP_READY, CHIP_NONE };
static _Atomic int chip;
static char chip_name[200];

void raster_use_chip(int on)
{
    chip_wanted = on;
}

const char *raster_chip(void)
{
    return chip_name;
}

/* Its program is made for it when it is first needed, which takes a moment: the
   processor draws until then. */
static void *open_chip(void *unused)
{
    int ready = gpu_open(chip_name, sizeof chip_name);
    fprintf(stderr, "kh_eu: 3D drawn by %s%s\n", ready ? "" : "the processor: ", chip_name);
    chip = ready ? CHIP_READY : CHIP_NONE;
    return 0;
}

/* An old chip may be slower than the processor. Told what each frame took and
   who drew it, says who is to draw the next one: 1 the chip. When it takes long
   for a while, the processor tries as many, and the quicker of the two stays. */
static int choose_drawer(int by_chip, double took)
{
    enum { TRIAL = 90 };
    static double chip_time, own_time;
    static int chip_count, own_count, long_for, chosen = 1, settled;
    if (settled)
        return chosen;
    if (by_chip) {
        chip_time = chip_time * chip_count + took;
        chip_time /= ++chip_count;
        if (chip_count < TRIAL)
            return 1;
        chip_count = TRIAL - 1; /* from here on, a mean of the last ones */
        long_for = chip_time > 0.011 ? long_for + 1 : 0;
        return chosen = long_for < 2 * TRIAL;
    }
    own_time += took;
    if (++own_count < TRIAL)
        return 0;
    settled = 1;
    chosen = chip_time < own_time / TRIAL;
    size_t end = strlen(chip_name);
    snprintf(chip_name + end, sizeof chip_name - end, ", %.1f ms; the processor, %.1f ms", chip_time * 1000, own_time / TRIAL * 1000);
    fprintf(stderr, "kh_eu: %s\n", chip_name);
    return chosen;
}

/* 1 when the chip has drawn the frame begun. */
static int draw_on_chip(void)
{
    static int before;
    GpuFrame g;
    if (frame.scale == 1 || !chip_wanted || chip == CHIP_NONE)
        return 0;
    if (chip == CHIP_UNKNOWN) {
        pthread_t thread;
        const char *asked = getenv("KH_GPU"); /* for tests */
        chip = CHIP_OPENING;
        if (asked && *asked == '0')
            chip = CHIP_NONE;
        else if (asked)
            open_chip(0);
        else if (pthread_create(&thread, 0, open_chip, 0))
            chip = CHIP_NONE;
        else
            pthread_detach(thread);
    }
    if (chip != CHIP_READY)
        return 0;
    if (!gpu_prepare(&g)) { /* never seen: too many shapes or textures */
        if (!before++)
            fprintf(stderr, "kh_eu: a frame is too much for the graphics chip\n");
        return 0;
    }
    const unsigned *picture = gpu_draw(&g);
    if (!picture) {
        chip = CHIP_NONE;
        snprintf(chip_name, sizeof chip_name, "it has failed");
        fprintf(stderr, "kh_eu: the graphics chip has failed: the processor draws\n");
        return 0;
    }
    gpu_take(picture);
    return 1;
}

/* The frame begun, by this thread and the helpers. */
static void draw_here(void)
{
    drawn_groups = 0;
    next_group = 0; /* from here on, whoever is free may begin, even one late from the last frame */
    if (helpers) {
        pthread_mutex_lock(&lock);
        turn++;
        pthread_cond_broadcast(&begun);
        pthread_mutex_unlock(&lock);
    }
    take_groups();
    if (helpers) {
        pthread_mutex_lock(&lock);
        while (drawn_groups < GROUPS)
            pthread_cond_wait(&done, &lock);
        pthread_mutex_unlock(&lock);
    }
}

void raster_draw(unsigned char *ram, unsigned at)
{
    static int started;
    memory = ram;
    if (!started) {
        started = 1;
        start_helpers();
    }
    struct timespec from, to;
    clock_gettime(CLOCK_MONOTONIC, &from);
    static int chip_better = 1;
    kh_raster_begin((const Raster *)(ram + at));
    int by_chip = chip_better && draw_on_chip();
    if (!by_chip)
        draw_here();
    clock_gettime(CLOCK_MONOTONIC, &to);
    double took = (double)(to.tv_sec - from.tv_sec) + (double)(to.tv_nsec - from.tv_nsec) / 1e9;
    if (!by_chip && helpers)
        hurried = pace(hurried, took);
    if (chip == CHIP_READY && chip_wanted && frame.scale > 1 && by_chip == chip_better && !getenv("KH_GPU"))
        chip_better = choose_drawer(by_chip, took);
}
