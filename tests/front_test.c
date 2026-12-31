/* The game's clock and the display's (front_beat in ../src/front.c): where they
   can go together, each refresh of the display has its new picture, though some
   take long to draw; and what the FPS counter says of it. The time is simulated. */
#include <pthread.h>
#include <time.h>

static double clock_now;
static int simulated_clock(clockid_t which, struct timespec *t)
{
    (void)which;
    t->tv_sec = (time_t)clock_now;
    t->tv_nsec = (long)((clock_now - (double)t->tv_sec) * 1e9);
    return 0;
}
#define clock_gettime simulated_clock
#include "../src/front.c"
#undef clock_gettime
#include "check.h"

/* Seconds, a thousandth at most. */
static double a_little(void)
{
    return any(1000) / 1e6;
}

static struct {
    double last_picture; /* of the game's clock, in seconds */
    double now;
    int pictures;
    double ready;                /* when the picture being drawn will be */
    int to_draw;                 /* those after it */
    double next_beat, refreshes; /* the display */
} game;
static int doubled, missed;
static double longest_wait; /* of a picture, before it is shown */
static double pace; /* the mean one of the game's clock */
static int stills;                 /* one picture in so many whose 3D has not moved, 0: none */
static int least_count, most_count; /* what the counter said, once these have lasted two seconds */

/* So many seconds with a display of this many refreshes a second. Every other
   picture takes `more` to draw, which begins once the one before is drawn;
   `heard`: the window knows of the refreshes. */
static void play(double seconds, double refreshes, double work, double more, int heard)
{
    double step = 0.0001, end = game.now + seconds, at = 0, begun = game.now;
    unsigned long long clock_begun = front_clock((unsigned long long)(game.now * 1e9)), before = clock_begun;
    if (refreshes != game.refreshes)
        game.refreshes = refreshes, game.next_beat = game.now;
    doubled = missed = 0, longest_wait = 0;
    least_count = 1000, most_count = 0;
    while (game.now < end) {
        game.now += step;
        clock_now = game.now;
        unsigned long long clock = front_clock((unsigned long long)(game.now * 1e9));
        T(clock >= before);
        before = clock;
        if ((double)clock / 1e9 - game.last_picture >= DS_PICTURE) {
            game.last_picture += DS_PICTURE;
            game.to_draw++;
        }
        if (!game.ready && game.to_draw)
            game.ready = game.now + work + (++game.pictures & 1 ? more : 0) + a_little(), game.to_draw--;
        if (game.ready && game.now >= game.ready) {
            game.ready = 0;
            store[filled].at = game.now;
            store[filled].still = stills && game.pictures % stills == 0;
            missed += fresh > (beat_long > 0);
            put_picture(game.now);
        }
        if (game.now >= game.next_beat + at) { /* the message comes a little late */
            game.next_beat += 1 / refreshes;
            at = a_little();
            if (!heard || front_beat(game.now, 1 / refreshes)) {
                unsigned *picture[2], *last[2];
                int scales[2], widths[2], is = front_take(picture, last, scales, widths), count = front_shown();
                if (game.now > begun + 2.1) {
                    least_count = count < least_count ? count : least_count;
                    most_count = count > most_count ? count : most_count;
                }
                doubled += !is;
                double waited = game.now - store[taken_now].at;
                longest_wait = is && waited > longest_wait ? waited : longest_wait;
            }
        }
    }
    pace = (double)(before - clock_begun) / 1e9 / (game.now - begun);
}

/* The counter: steady where the screen is, however unevenly the pictures are
   made; and what the player really sees less of is not hidden. */
static void counter(void)
{
    static const double displays[] = {60, 59.94, 60.3, 120, 180, 240, 75, 100, 144, 165}; /* the last four on their own: what takes longer is missed there */
    for (unsigned i = 0; i < sizeof displays / sizeof *displays; i++) {
        play(8, displays[i], 0.006, 0, 1);
        play(60, displays[i], 0.003, i < 6 ? 0.011 : 0.002, 1); /* every other one takes much longer */
        printf("a display of %.2f, pictures made unevenly: %d twice, %d missed, the counter from %d to %d\n", displays[i], doubled, missed, least_count, most_count);
        T((missed ? least_count >= 58 : least_count == 60) && most_count == 60);
    }
    front_no_beat();
    play(20, 60, 0.006, 0, 0); /* the display is not heard */
    printf("not heard: %d missed, the counter from %d to %d\n", missed, least_count, most_count);
    play(8, 60, 0.006, 0, 1);
    stills = 2; /* the game's own 30, nothing between */
    play(10, 60, 0.003, 0.011, 1);
    printf("30: %d to %d\n", least_count, most_count);
    T(least_count == 30 && most_count == 30);
    stills = 4; /* one in two of those between cannot be made */
    play(10, 60, 0.003, 0.011, 1);
    printf("45: %d to %d\n", least_count, most_count);
    T(least_count == 45 && most_count == 45);
    stills = 60; /* one in a second */
    play(10, 60, 0.003, 0.011, 1);
    T(least_count == 59 && most_count == 59);
    stills = 0;
    play(10, 60, 0.0222, 0, 1); /* too much for the chip */
    printf("22 ms a picture: the counter from %d to %d\n", least_count, most_count);
    T(least_count >= 43 && most_count <= 45);
    play(8, 60, 0.006, 0, 1);
    play(0.02, 60, 0.110, 0, 1); /* one that takes six beats */
    play(3, 60, 0.006, 0, 1);
    int before = front_shown();
    T(before == 60);
    /* The window was not seen, or the computer slept: the next second is not known. */
    game.now += 20, game.next_beat = game.now, game.last_picture = (double)front_clock((unsigned long long)(game.now * 1e9)) / 1e9;
    play(0.5, 60, 0.006, 0, 1);
    T(front_shown() == 0);
    play(2.5, 60, 0.006, 0, 1);
    T(front_shown() == 60);
}

int main(void)
{
    static const double together[] = {60, 59.94, 59.95, 120, 119.88, 60.3, 180, 240};
    game.now = 1000;
    game.last_picture = 1000;
    play(60, 60, 0.002, 0.007, 0);
    T(doubled > 5); /* that is what it is for */
    T(fabs(pace - 1) < 1e-6);
    for (unsigned i = 0; i < sizeof together / sizeof *together; i++) {
        double refreshes = together[i], times = floor(refreshes / 59.83 + 0.5);
        play(12, refreshes, 0.002, 0.007, 1); /* it takes its place */
        play(60, refreshes, 0.002, 0.007, 1);
        printf("%.2f a second: %d twice, %d missed, the clock at %.4f\n", refreshes, doubled, missed, pace);
        T(doubled + missed == 0);
        T(fabs(pace - refreshes / times * DS_PICTURE) < 0.0005);
        play(12, refreshes, 0.011, 0, 1); /* another place in the picture, more work */
        play(20, refreshes, 0.011, 0, 1);
        T(doubled + missed == 0);
    }
    /* Some take long for a while, on a chip that wakes up or in a fight: the first
       one late is waited for once, then each has its beat; and soon after, none
       waits more than it did. */
    static const double lasts[] = {0.05, 0.3, 0.6, 1.5}, works[][2] = {{0.012, 0.006}, {0.004, 0.018}, {0.014, 0.003}, {0.016, 0}};
    play(20, 60, 0.008, 0.003, 1);
    T(doubled + missed == 0);
    double calm = longest_wait;
    for (unsigned i = 0; i < 16; i++) {
        int all = 0;
        for (int k = 0; k < 5; k++) {
            play(lasts[i % 4], 60, works[i / 4][0], works[i / 4][1], 1);
            all += doubled + missed;
            play(6 + any(100) / 100.0, 60, 0.008, 0.003, 1);
            all += doubled + missed;
            play(1, 60, 0.008, 0.003, 1);
            T(doubled + missed == 0);
            T(longest_wait < calm + 0.004);
        }
        printf("%.0f and %.0f ms for %.2f s: %.1f twice or missed\n", works[i / 4][0] * 1000, (works[i / 4][0] + works[i / 4][1]) * 1000, lasts[i % 4], all / 5.0);
        T(all <= 10);
    }
    /* The game stops for a moment: what it makes up for at once is not all shown. */
    play(0.03, 60, 0.080, 0, 1);
    play(8, 60, 0.008, 0.003, 1);
    T(doubled <= 6 && missed <= 6);
    play(1, 60, 0.008, 0.003, 1);
    T(doubled + missed == 0 && longest_wait < calm + 0.004);
    counter();
    /* No common beat: the DS's own pace. So too when the display is not heard. */
    play(5, 75, 0.002, 0, 1);
    play(20, 75, 0.002, 0, 1);
    T(fabs(pace - 1) < 1e-6);
    play(5, 60, 0.002, 0, 1);
    front_no_beat();
    play(20, 60, 0.002, 0, 0);
    T(fabs(pace - 1) < 1e-6);
    char text[120];
    unsigned kept = 0, missed = 0;
    front_beat_counts(&kept, &missed);
    T(kept == twice && missed == lost);
    front_beat_state(text, sizeof text);
    T(strstr(text, "not heard"));
    front_beat(game.now, 1 / 60.0);
    front_beat_state(text, sizeof text);
    T(strstr(text, "60.0") && strstr(text, "together"));
    return result();
}
