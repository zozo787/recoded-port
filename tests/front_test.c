/* The game's clock and the display's (front_beat in ../src/front.c): where they
   can go together, each refresh of the display has its new picture, though some
   take long to draw. The time is simulated. */
#include "../src/front.c"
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
    while (game.now < end) {
        game.now += step;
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
            missed += fresh > (beat_long > 0);
            put_picture(game.now);
        }
        if (game.now >= game.next_beat + at) { /* the message comes a little late */
            game.next_beat += 1 / refreshes;
            at = a_little();
            if (!heard || front_beat(game.now, 1 / refreshes)) {
                int is = take_picture();
                doubled += !is;
                double waited = game.now - store[taken_now].at;
                longest_wait = is && waited > longest_wait ? waited : longest_wait;
            }
        }
    }
    pace = (double)(before - clock_begun) / 1e9 / (game.now - begun);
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
