/*
 * The renderer (raster.c), compiled for this machine instead of being
 * converted with the game, and shared between several threads: groups of
 * lines are handed out to whoever is free. The game waits for the frame, so
 * the memory it is drawn from stays still.
 *
 * The other threads ask for little urgency: a Mac then gives them its frugal
 * cores, which do the same work for a fraction of the heat. When two pictures
 * running take long, they ask for as much as the game, until it is calm again.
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
    kh_raster_begin((const Raster *)(ram + at));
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
        clock_gettime(CLOCK_MONOTONIC, &to);
        hurried = pace(hurried, (double)(to.tv_sec - from.tv_sec) + (double)(to.tv_nsec - from.tv_nsec) / 1e9);
    }
}
