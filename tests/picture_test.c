/*
 * Tests of ../src/picture.c: where the two screens go in every arrangement and
 * every shape of window, how they are drawn, and the files that keep the choices.
 *
 *   picture_test FILE     (a file it may write)
 */
#include "check.h"

#include <time.h>

static double clock_is; /* seconds */
static int a_clock(struct timespec *out)
{
    out->tv_sec = (time_t)clock_is, out->tv_nsec = (long)((clock_is - (double)out->tv_sec) * 1e9);
    return 0;
}
#define clock_gettime(which, out) a_clock(out)
#include "../src/picture.c"

static double volume;
static int asked_scale;
void front_set_scale(int scale) { asked_scale = scale; }
static int asked_chip;
void raster_use(int engine) { asked_chip = engine; }
void front_set_volume(double v) { volume = v; }
void front_pen(int down, int x, int y) { (void)down, (void)x, (void)y; }
static int shown;
int front_shown(void) { return shown; }
int khn_put_in_place(const char *from, const char *to) { return to ? !rename(from, to) : remove(from), 0; }
FILE *khn_fopen(const char *path, const char *mode) { return fopen(path, mode); }

static int near_to(double a, double b) { return a - b < 0.01 && b - a < 0.01; }

static void places_in(double w, double h)
{
    Rect window = {0, 0, w, h}, u, l;
    window.x = -1; /* another window: the places are counted again */
    place_screens(window);
    window.x = 0;
    T(place_screens(window) == 1);
    T(place_screens(window) == 0);
    u = places[0], l = places[1];
    T(u.w > 0 && u.h > 0);
    T(u.x > -0.01 && u.y > -0.01 && u.x + u.w < w + 0.01 && u.y + u.h < h + 0.01);
    T(l.x > -0.01 && l.y > -0.01 && l.x + l.w < w + 0.01 && l.y + l.h < h + 0.01);
    int over = l.w > 0 && u.x < l.x + l.w - 0.01 && l.x < u.x + u.w - 0.01 && u.y < l.y + l.h - 0.01 && l.y < u.y + u.h - 0.01;
    int alone = is_wide() && (lower_in_corner || lower_hidden), flat = upper_width == 256;
    int both = alone && flat && !lower_empty;
    /* The shapes: a DS screen's, or 16:9. */
    double shape = u.w / u.h, narrow = 256 / 192.0, wide = FRONT_WIDTH / 192.0;
    T(near_to(shape, both || !is_wide() || (flat && !stretch_flat) ? narrow : wide));
    if (l.w > 0)
        T(near_to(l.w / l.h, both || !wide_lower ? narrow : 128 / 72.0) || near_to(l.w / l.h, wide));
    /* One is over the other only in its corner; it is not there only when it was to be hidden, or is empty. */
    T(over == (alone && !both && l.w > 0));
    T((l.w > 0) == (!alone || both || pointer_time > 0 || (!lower_hidden && !lower_empty)));
    /* What is shown reaches two sides of the window. */
    double left = l.w > 0 && l.x < u.x ? l.x : u.x, low = l.w > 0 && l.y < u.y ? l.y : u.y;
    double far = l.x + l.w > u.x + u.w ? l.x + l.w : u.x + u.w, high = l.y + l.h > u.y + u.h ? l.y + l.h : u.y + u.h;
    if (!both && (stretch_flat || !flat || !is_wide()))
        T((near_to(left, 0) && near_to(far, w)) || (near_to(low, 0) && near_to(high, h)));
}

static void every_arrangement(void)
{
    static const double windows[][2] = {{512, 776}, {1032, 384}, {1920, 1080}, {1470, 956}, {3440, 1440}, {300, 900}};
    static const int details[] = {1, 2, 4};
    for (int d = 0; d < 3; d++)
        for (int bits = 0; bits < 1024; bits++) {
            chosen_detail = details[d];
            wide_view = bits & 1, wide_lower = bits >> 1 & 1, stretch_flat = bits >> 2 & 1, side_by_side = bits >> 3 & 1;
            lower_in_corner = bits >> 4 & 1, lower_hidden = bits >> 5 & 1, lower_empty = bits >> 6 & 1;
            upper_width = bits >> 7 & 1 && is_wide() ? FRONT_WIDTH : 256;
            pointer_time = bits >> 8 & 1;
            for (int w = bits >> 9; w < 6; w += 2)
                places_in(windows[w][0], windows[w][1]);
        }
    pointer_time = 0;
}

static unsigned small[2][FRONT_ROOM], big[FRONT_WIDTH * SHARP * 192 * SHARP];

static void drawing(const char *path)
{
    for (int crisp = 0; crisp < 2; crisp++)
        for (int scale = 1; scale <= 4; scale *= 2)
            for (int wide = 256; wide <= FRONT_WIDTH; wide += FRONT_WIDTH - 256) {
                int w = wide * scale, h = 192 * scale, out = wide * SHARP, ok = 1;
                crisp_lines = crisp, chosen_detail = scale;
                /* One colour stays one colour. */
                for (int i = 0; i < w * h; i++)
                    small[0][i] = 0x204080;
                draw_screen(small[0], scale, wide, big, 0);
                for (int i = 0; i < out * 192 * SHARP; i++)
                    ok &= (big[i] & 0xFFFFFF) == 0x204080;
                T(ok);
                /* Four quarters stay where they are. */
                static const unsigned four[4] = {0xFF0000, 0x00FF00, 0x0000FF, 0xFFFFFF};
                for (int y = 0; y < h; y++)
                    for (int x = 0; x < w; x++)
                        small[0][y * w + x] = four[(y >= h / 2) * 2 + (x >= w / 2)];
                draw_screen(small[0], scale, wide, big, 0);
                for (int q = 0; q < 4; q++)
                    T((big[(q / 2 * 96 + 48) * SHARP * out + (q % 2 * wide / 2 + wide / 4) * SHARP] & 0xFFFFFF) == four[q]);
            }
    /* A picture is new when a pixel of it is. */
    memset(small, 0, sizeof small);
    is_new(small[0], small[1], 1, 256, 0);
    T(!is_new(small[0], small[1], 1, 256, 0));
    small[0][192 * 256 - 1] = 1;
    T(is_new(small[0], small[1], 1, 256, 0));
    unsigned *const two[2] = {small[0], small[1]};
    const int scales[2] = {1, 1}, widths[2] = {256, 256};
    look_at_pictures(two, scales, widths);
    T(lower_empty && upper_width == 256);
    small[1][100] = 5;
    look_at_pictures(two, scales, widths);
    T(!lower_empty);
    /* The FPS: in the corner only, whole, and only when asked for. */
    static unsigned plain[FRONT_ROOM];
    static const double sizes[][2] = {{256, 192}, {512, 384}, {1024, 576}, {1920, 1080}, {0, 0}};
    for (int wide = 256; wide <= FRONT_WIDTH; wide += FRONT_WIDTH - 256)
        for (int i = 0; i < 5; i++)
            for (int rate = 0; rate < 1200; rate += rate < 12 ? 1 : 97) {
                size_t out = (size_t)wide * SHARP, count = out * 192 * SHARP;
                int scale = wide > 256 ? 2 : 1; /* the DS's own size is never wide */
                places[0].w = sizes[i][0], places[0].h = sizes[i][1];
                shown = rate, show_rate = 0;
                draw_screen(small[0], scale, wide, plain, 0);
                show_rate = 1;
                draw_screen(small[0], scale, wide, big, 0);
                int inside = 1, bright = 0;
                for (size_t k = 0; k < count; k++)
                    if (big[k] != plain[k]) {
                        inside &= k / out < 60 && k % out < 260;
                        bright += (big[k] & 255) > 200;
                    }
                T(inside && (bright > 50) == (rate > 0));
            }
    shown = 60;
    is_new(small[0], small[0], 1, 256, 0);
    T(!is_new(small[0], small[0], 1, 256, 0));
    shown = 59;
    T(is_new(small[0], small[0], 1, 256, 0));
    show_rate = 0;
    T(is_new(small[0], small[0], 1, 256, 0) && !is_new(small[0], small[0], 1, 256, 0));
    /* The window's picture as a file. */
    char head[32] = "";
    Rect window = {0, 0, 320, 200};
    place_screens(window);
    write_view(path, window, two, scales, widths);
    FILE *f = fopen(path, "rb");
    T(f != 0);
    if (f) {
        T(fgets(head, sizeof head, f) && !strcmp(head, "P6 320 200 255\n"));
        fseek(f, 0, SEEK_END);
        T(ftell(f) == 15 + 320 * 200 * 3);
        fclose(f);
    }
}

static void choices(void)
{
    char part[SETTINGS_PART];
    int *const flags[] = {&fine_colors, &crisp_lines, &smooth_moves, &wide_view, &lower_in_corner, &lower_hidden, &wide_lower,
                          &stretch_flat, &side_by_side, &full_view, &show_rate};
    static const int details[] = {1, 2, 4};
    for (int n = 0; n < 300; n++) {
        int kept[11], detail = chosen_detail = details[any(3)];
        long size = chosen_size = 2 + any(5);
        int engine = chosen_engine = any(3);
        for (int i = 0; i < 11; i++)
            kept[i] = *flags[i] = any(2);
        write_detail(part);
        chosen_detail = 0, chosen_size = 0, chosen_engine = 9;
        for (int i = 0; i < 11; i++)
            *flags[i] = !kept[i];
        read_detail(part);
        int same = chosen_detail == detail && chosen_engine == engine && chosen_size == size;
        for (int i = 0; i < 11; i++)
            same &= *flags[i] == kept[i];
        T(same);
        set_detail();
        T((asked_scale & 15) == detail && !(asked_scale & FRONT_FINE) == !kept[0] && !(asked_scale & FRONT_CRISP) == !kept[1]
          && asked_chip == engine && !(asked_scale & FRONT_SMOOTH) == !kept[2] && !(asked_scale & FRONT_WIDE) == !kept[3]);
    }
    /* A part that is empty, damaged, or the file of an older version. */
    static const char *const texts[] = {"resolution", "", "\n", "x y z", "\xff\xfe\x01", "9 9 9", "-1", "99999999999999 1", "3 1 1 1 1 1 1 1 1 1 77 1"};
    for (int i = 0; i < 9; i++) {
        read_detail(texts[i]);
        T(chosen_detail == 2 && chosen_size == 4 && chosen_engine == DRAW_SYSTEM);
        for (int k = 0; k < 11; k++)
            T(*flags[k] == 0 || *flags[k] == 1);
    }
    read_detail("4 0 1");
    T(chosen_detail == 4 && !fine_colors && crisp_lines && smooth_moves && !wide_view && lower_in_corner && stretch_flat && !full_view && !show_rate && chosen_engine == DRAW_SYSTEM);
    read_detail("2 1 1 1 0 1 0 0 1 0 4 1"); /* 0.33 had no FPS to show */
    T(full_view && !show_rate);
    static const int engines[] = {DRAW_PROCESSOR, DRAW_SYSTEM /* the automatic choice of then */, DRAW_SYSTEM, DRAW_VULKAN};
    for (int i = -1; i < 6; i++) { /* 0.35 had 0 and 1 only: the processor, or the chip */
        char text[60];
        snprintf(text, sizeof text, "4 1 1 1 0 1 0 0 1 0 4 0 1 %d", i);
        read_detail(text);
        T(chosen_engine == (i < 0 || i > 3 ? DRAW_SYSTEM : engines[i]));
    }

    read_detail("smoothing off\nengine vulkan\nsomething else\nresolution 4\nshow-fps perhaps\nwindow-size 150%"); /* by hand, in any order */
    T(chosen_detail == 4 && !crisp_lines && fine_colors && !show_rate && chosen_engine == DRAW_VULKAN && chosen_size == 3);
    read_detail("engine processor"); /* Software Rendering, whose name in the file stays that of 0.37 */
    write_detail(part);
    T(chosen_engine == DRAW_PROCESSOR && strstr(part, "engine processor\n"));
    read_detail("resolution 3\nengine steam\nwindow-size 5000\n");
    T(chosen_detail == 2 && chosen_engine == DRAW_SYSTEM && chosen_size == 4);
    static const struct { const char *word; int is; } words[] = {{"automatic", DRAW_SYSTEM}, {"system", DRAW_SYSTEM}, {"vulkan", DRAW_VULKAN}, {"processor", DRAW_PROCESSOR}, {"", DRAW_SYSTEM}, {"1", DRAW_SYSTEM}};
    for (int i = 0; i < 6; i++) { /* "automatic": until 0.40; written again as what it is now */
        char text[60];
        chosen_engine = i % 3;
        snprintf(text, sizeof text, "resolution 4\nengine %s\nwindow-size 200%%\n", words[i].word);
        read_detail(text);
        write_detail(part);
        T(chosen_engine == words[i].is && chosen_detail == 4 && !strstr(part, "automatic"));
    }
    read_sound("volume 30");
    T(sound_on && sound_level == 30);

    for (int on = 0; on < 2; on++)
        for (int level = 1; level <= 100; level++) {
            sound_on = on, sound_level = level;
            write_sound(part);
            sound_on = !on, sound_level = 0;
            read_sound(part);
            set_volume();
            T(sound_on == on && sound_level == level && (on ? volume > 0 && volume <= 1 : volume == 0));
        }
    static const char *const sounds[] = {"sound", "", "volume", "1", "1 0", "1 101", "0 -5", "loud"};
    for (int i = 0; i < 8; i++) {
        read_sound(sounds[i]);
        T(sound_on == 1 && sound_level == 100);
    }
}

/* Half a second of a stick held to its end, at each speed. */
static void pointer(void)
{
    static const struct { int speed; double goes; } speeds[] = {{25, 32.5}, {50, 65}, {100, 130}, {150, 195}, {300, 255}}; /* no farther than the screen */
    PadState none = {0}, held[4] = {{.x = {1, 1}}, {.x = {-1, -1}}, {.y = {-1, -1}}, {.y = {1, 1}}};
    for (int i = 0; i < 5; i++)
        for (int way = 0; way < 4; way++)
            for (int s = 0; s < 2; s++) {
                double *at = way < 2 ? &pointer_x : &pointer_y, goes = speeds[i].goes, end = way < 2 ? 255 : 191;
                controls_stick[s] = STICK_POINTER, controls_stick[!s] = STICK_DIRECTIONS;
                controls_pointer_speed = speeds[i].speed;
                pointer_x = way == 0 ? 0 : 255, pointer_y = way == 2 ? 0 : 191;
                clock_is += 1;
                move_pointer(none, 0);
                for (int k = 0; k < 30; k++)
                    clock_is += 1 / 60.0, move_pointer(held[way], 0);
                goes = goes > end ? end : goes;
                T(near_to(way == 0 || way == 2 ? *at : end - *at, goes));
            }
    controls_reset();
    pointer_time = 0;
}

int main(int argc, char **argv)
{
    if (argc < 2)
        return 2;
    every_arrangement();
    drawing(argv[1]);
    pointer();
    choices();
    return result();
}
