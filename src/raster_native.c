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
#include "journal.h"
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

static double seconds(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* Who draws what is larger than the DS's: a way to the graphics chip, or this
   processor. The two ways and what is known of each. */
enum { SYSTEM, VULKAN, ENGINES, HERE = ENGINES };
enum { CHIP_UNKNOWN, CHIP_OPENING, CHIP_READY, CHIP_NONE };
static struct {
    const GpuEngine *is;
    _Atomic int state;
    char what[200]; /* the chip, or why there is none */
} engines[ENGINES] = {{&gpu_system}, {&gpu_vulkan}};
static _Atomic int wanted; /* runtime_native.h: DRAW_PROCESSOR at first */
static double times[ENGINES + 1]; /* what each takes for a picture lately, in seconds; 0 when it has not drawn */
static int chip_better = 1;       /* than the processor: choose_drawer */

void raster_use(int engine)
{
    wanted = engine;
}

/* Its program is made for it when it is first needed, which takes a moment: the
   processor draws until then. */
static void *open_chip(void *which)
{
    __typeof__(&engines[0]) e = which;
    int ready = e->is->open(e->what, sizeof e->what);
    fprintf(stderr, ready ? "kh_eu: 3D drawn by %s (%s)\n" : "kh_eu: no 3D by the graphics chip: %s (%s)\n", e->what, e->is->name);
    e->state = ready ? CHIP_READY : CHIP_NONE;
    return 0;
}

static void ask_for(int engine)
{
    pthread_t thread;
    const char *asked = getenv("KH_GPU"); /* for tests */
    engines[engine].state = CHIP_OPENING;
    if (asked && *asked == '0')
        engines[engine].state = CHIP_NONE;
    else if (asked)
        open_chip(&engines[engine]);
    else if (pthread_create(&thread, 0, open_chip, &engines[engine]))
        engines[engine].state = CHIP_NONE;
    else
        pthread_detach(thread);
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
    return chosen = chip_time < own_time / TRIAL;
}

/* The one asked for. Without Vulkan, and when it is automatic, the system's own
   way, as long as it is quicker than the processor. */
static int who_draws(void)
{
    int asked = wanted;
    if (frame.scale < 2 || asked == DRAW_PROCESSOR)
        return HERE;
    int engine = asked == DRAW_VULKAN && engines[VULKAN].state != CHIP_NONE ? VULKAN : SYSTEM;
    if (engines[engine].state == CHIP_UNKNOWN)
        ask_for(engine);
    if (engines[engine].state != CHIP_READY || (asked != engine + DRAW_SYSTEM && !chip_better))
        return HERE;
    return engine;
}

static void has_failed(int engine)
{
    engines[engine].state = CHIP_NONE;
    snprintf(engines[engine].what, sizeof engines[engine].what, "it has failed");
    fprintf(stderr, "kh_eu: %s has failed\n", engines[engine].is->name);
}

static Drawn chip_work; /* for the journal: the picture being made */

/* Gives the frame begun to the chip; 0 when it does not take it. */
static int begin_on_chip(int engine)
{
    static int before, last = SYSTEM;
    GpuFrame g;
    if (last != engine)
        gpu_forget();
    last = engine;
    if (!gpu_prepare(&g)) { /* never seen: too many shapes or textures */
        if (!before++)
            fprintf(stderr, "kh_eu: a frame is too much for the graphics chip\n");
        return 0;
    }
    chip_work.begun++;
    chip_work.tiles = g.tile_count;
    chip_work.textures += (unsigned)g.texture_count;
    for (int i = 0; i < g.texture_count; i++)
        chip_work.texels += g.textures[i].width * g.textures[i].height;
    if (!engines[engine].is->begin(&g)) {
        has_failed(engine);
        return 0;
    }
    return 1;
}

/* Waits for it; 0 when the chip has failed. */
static int end_on_chip(int engine, int kept)
{
    double from = seconds();
    const unsigned *picture = engines[engine].is->end();
    chip_work.waited += seconds() - from;
    chip_work.chip += engines[engine].is->took ? engines[engine].is->took() : 0;
    if (!picture)
        has_failed(engine);
    else if (kept)
        gpu_take(picture);
    return picture != 0;
}

/* A frame the chip has begun before it is asked for (raster.h). When those are
   not the ones asked for next, as when a texture moves all the time, they are
   work for nothing: none for a while. */
static Raster ahead;           /* number 0: none */
static int ahead_engine;
static double ahead_took;      /* to begin it */
static int luck = 8;           /* 0-8 */
static unsigned aheads, by_chip_all; /* used, and all the chip's: raster_say */

int raster_ahead(unsigned char *ram, unsigned at)
{
    int engine = who_draws();
    if (!at || engine == HERE)
        return engine != HERE && luck > 0;
    double from = seconds();
    memory = ram;
    if (ahead.number)
        end_on_chip(ahead_engine, 0);
    ahead.number = 0;
    kh_raster_begin((const Raster *)(ram + at));
    engine = who_draws(); /* at its size */
    if (engine != HERE && begin_on_chip(engine)) {
        ahead = frame;
        ahead_engine = engine;
    }
    ahead_took = seconds() - from;
    return 1;
}

/* Whether the frame asked for is that one: then it is taken. */
static int take_ahead(const Raster *asked)
{
    if (!ahead.number)
        return 0;
    int same = !memcmp(asked, &ahead, sizeof ahead) && who_draws() == ahead_engine;
    ahead.number = 0;
    int went = end_on_chip(ahead_engine, same) && same;
    luck = !went ? luck - 4 : luck < 8 ? luck + 1 : 8;
    luck = luck < 0 ? -60 : luck;
    aheads += went;
    return went;
}

/* For each, a mean of its last pictures at this size: to compare them. */
static void note_time(int engine, double took)
{
    static int counts[ENGINES + 1], pixels, last, fresh;
    if (last != engine) { /* its first pictures take longer: the textures are made again */
        last = engine;
        fresh = 10;
    }
    if (fresh) {
        fresh--;
        return;
    }
    if (pixels != width * height) {
        pixels = width * height;
        memset(counts, 0, sizeof counts);
        memset(times, 0, sizeof times);
    }
    if (counts[engine] < 120)
        counts[engine]++;
    times[engine] += (took - times[engine]) / counts[engine];
}

static _Atomic int drawn_by = -1; /* the last frame; SYSTEM... or HERE */

/* This processor draws ("software rendering", for the player): why. */
static const char *why_here(void)
{
    int asked = wanted, engine = asked == DRAW_VULKAN && engines[VULKAN].state != CHIP_NONE ? VULKAN : SYSTEM, state = engines[engine].state;
    return frame.scale < 2 ? "at the DS's own resolution" : asked == DRAW_PROCESSOR ? "as chosen" : state == CHIP_NONE ? "no graphics chip that can"
           : state != CHIP_READY ? "the graphics chip gets ready" : asked != engine + DRAW_SYSTEM && !chip_better ? "quicker here than the graphics chip"
           : "a frame too much for the graphics chip";
}

int raster_say(char *text, int size)
{
    static const char *const asked[] = {"software rendering", "automatic", "", "Vulkan"};
    int engine = wanted, n = snprintf(text, size, "3D engine: %s\n", engine == DRAW_SYSTEM ? gpu_system.name : asked[engine & 3]);
    for (int i = 0; i <= ENGINES && n < size; i++) {
        int state = i < ENGINES ? engines[i].state : CHIP_READY;
        const char *name = i < ENGINES ? engines[i].is->name : "software rendering", *what = i < ENGINES ? engines[i].what : "";
        if (state == CHIP_READY && times[i] > 0)
            n += snprintf(text + n, size - n, "- %s: %.1f ms a picture%s%s\n", name, times[i] * 1000, *what ? ", " : "", what);
        else if (state == CHIP_READY || state == CHIP_NONE)
            n += i < ENGINES ? snprintf(text + n, size - n, "- %s: %s\n", name, what) : 0;
    }
    if (drawn_by == HERE && n < size)
        n += snprintf(text + n, size - n, "- now: software rendering, %s\n", why_here());
    if (aheads && n < size)
        n += snprintf(text + n, size - n, "- begun ahead: %u%%\n", (unsigned)(aheads * 100ull / by_chip_all));
    return n < size ? n : size - 1;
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
    double from = seconds() - ahead_took;
    ahead_took = 0;
    luck += luck <= 0;
    int engine = ahead_engine;
    if (!take_ahead((const Raster *)(ram + at))) {
        kh_raster_begin((const Raster *)(ram + at));
        engine = who_draws();
        if (engine == HERE || !begin_on_chip(engine) || !end_on_chip(engine, 1)) {
            draw_here();
            engine = HERE;
        }
    }
    by_chip_all += engine != HERE;
    drawn_by = engine;
    double took = seconds() - from;
    journal_spent(SPENT_DRAWING, took);
    journal_drawn(&chip_work);
    chip_work = (Drawn){0};
    if (frame.scale > 1)
        note_time(engine, took);
    if (engine == HERE && helpers)
        hurried = pace(hurried, took);
    int automatic = wanted == DRAW_AUTOMATIC || (wanted == DRAW_VULKAN && engines[VULKAN].state == CHIP_NONE);
    if (automatic && frame.scale > 1 && engines[SYSTEM].state == CHIP_READY && (engine == SYSTEM) == chip_better)
        chip_better = choose_drawer(engine == SYSTEM, took);
}
