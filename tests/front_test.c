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
    double next_beat, refreshes; /* the display */
    int fresh;
} game;
static int doubled, missed;
static double pace; /* the mean one of the game's clock */

/* So many seconds with a display of this many refreshes a second. Every other
   picture takes `more` to draw; `heard`: the window knows of the refreshes. */
static void play(double seconds, double refreshes, double work, double more, int heard)
{
    double step = 0.0001, end = game.now + seconds, at = 0, begun = game.now;
    unsigned long long clock_begun = front_clock((unsigned long long)(game.now * 1e9)), before = clock_begun;
    if (refreshes != game.refreshes)
        game.refreshes = refreshes, game.next_beat = game.now;
    doubled = missed = 0;
    while (game.now < end) {
        game.now += step;
        unsigned long long clock = front_clock((unsigned long long)(game.now * 1e9));
        T(clock >= before);
        before = clock;
        if ((double)clock / 1e9 - game.last_picture >= DS_PICTURE) {
            game.last_picture += DS_PICTURE;
            game.ready = game.now + work + (++game.pictures & 1 ? more : 0) + a_little();
        }
        if (game.ready && game.now >= game.ready) {
            game.ready = 0;
            keep_pace(game.now);
            missed += game.fresh;
            game.fresh = 1;
        }
        if (game.now >= game.next_beat + at) { /* the message comes a little late */
            game.next_beat += 1 / refreshes;
            at = a_little();
            if (!heard || front_beat(game.now, 1 / refreshes)) {
                doubled += !game.fresh;
                game.fresh = 0;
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
    /* No common beat: the DS's own pace. So too when the display is not heard. */
    play(5, 75, 0.002, 0, 1);
    play(20, 75, 0.002, 0, 1);
    T(fabs(pace - 1) < 1e-6);
    play(5, 60, 0.002, 0, 1);
    front_no_beat();
    play(20, 60, 0.002, 0, 0);
    T(fabs(pace - 1) < 1e-6);
    char text[120];
    front_beat_state(text, sizeof text);
    T(strstr(text, "not heard"));
    front_beat(game.now, 1 / 60.0);
    front_beat_state(text, sizeof text);
    T(strstr(text, "60.0") && strstr(text, "together"));
    return result();
}
