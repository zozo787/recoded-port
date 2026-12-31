/*
 * What the applications have in common (mac, windows): where
 * the two screens go in the window, how they are enlarged, the controller's
 * pointer, and the player's choices about the picture and the sound.
 *
 * Places are counted from the lower left corner, as on a Mac.
 */
#include "picture.h"

#include "crisp.h"
#include "runtime_native.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* --- The screens ------------------------------------------------------------ */

Rect places[2]; /* where they are in the window */
int side_by_side;

/* How the 3D is drawn. detail: its resolution. fine: 24-bit colours, no steps
   in light and shade; crisp: textures and texts smoothed, no steps along what is
   slanted; smooth: 60 FPS where the game makes 30; wide: the view goes on to the left and right,
   to a picture of 16:9. The DS's own size keeps the DS's picture. The lower
   screen has nothing more to show: it is stretched, and so are the upper one's
   flat pictures (menus, dialogues, films) unless the player prefers borders. */
int chosen_detail = 2, fine_colors = 1, crisp_lines = 1, smooth_moves = 1, wide_view;
int wide_lower, stretch_flat = 1;
int full_view;                          /* the window fills the monitor */
int lower_in_corner = 1, lower_hidden; /* where the lower screen is beside a wide one */
int show_rate;                         /* the FPS, in a corner of the upper screen */
int chosen_engine = DRAW_SYSTEM;       /* the 3D larger than the DS's: runtime_native.h */
long chosen_size = 4;                  /* the window's, in halves of the DS's */
int upper_width = 256;                 /* the upper picture's now: the game has flat ones too */
int lower_empty;                       /* nothing on the lower screen, as in the films and dialogues */
int pointer_time;                      /* how long the controller's pointer is still seen, in ticks */

int is_wide(void)
{
    return wide_view && chosen_detail > 1;
}

/* Each screen's place across, in pixels of the DS. */
static double upper_place(void)
{
    return is_wide() ? FRONT_WIDTH : 256;
}

static double lower_place(void)
{
    return wide_lower ? FRONT_WIDTH : 256;
}

/* The size of all that is shown, in pixels of the DS. */
Point whole_size(void)
{
    double gap = 4, upper = upper_place(), lower = lower_place();
    if (is_wide() && (lower_in_corner || lower_hidden))
        return (Point){upper, 192};
    return side_by_side ? (Point){upper + gap + lower, 192} : (Point){upper > lower ? upper : lower, 384 + gap};
}

static int cornered; /* the lower screen is in front of the upper one */

int place_screens(Rect in)
{
    /* One screen alone: the lower one in its corner, unless it is hidden or
       empty; it still comes for the controller's pointer. Beside a flat picture
       (menus) there is room for both, of the same size: as on the DS, they are
       larger so than stretched. */
    int alone = is_wide() && (lower_in_corner || lower_hidden), both = alone && upper_width == 256 && !lower_empty;
    int seen = !alone || both || pointer_time > 0 || (!lower_hidden && !lower_empty);
    struct {
        Rect in;
        int side, wide, lower, stretch, alone, both, width, seen;
    } now;
    static __typeof__(now) before;
    memset(&now, 0, sizeof now);
    now.in = in;
    now.side = side_by_side, now.wide = is_wide(), now.lower = wide_lower, now.stretch = stretch_flat, now.alone = alone, now.both = both;
    now.width = upper_width, now.seen = seen;
    cornered = alone && !both;
    if (!memcmp(&now, &before, sizeof now))
        return 0;
    before = now;
    Rect b = now.in;
    Point whole = whole_size();
    double scale = b.w / whole.x < b.h / whole.y ? b.w / whole.x : b.h / whole.y;
    double x = (b.w - whole.x * scale) / 2, y = (b.h - whole.y * scale) / 2, high = 192 * scale;
    Rect upper = {x, y + whole.y * scale - high, upper_place() * scale, high}, lower = {x, y, lower_place() * scale, high};
    if (both) {
        double part = FRONT_WIDTH / 516.0 * scale;
        lower.w = 256 * part, lower.h = 192 * part;
        lower.x = x + 260 * part, lower.y = y + (high - lower.h) / 2;
        upper = lower;
        upper.x = x;
    } else if (alone) {
        /* On the right, between an enemy's name and the companion's face. */
        lower.w = (wide_lower ? 128 : 107) * scale;
        lower.h = wide_lower ? 72 * scale : lower.w * 3 / 4;
        lower.x = x + upper.w - lower.w - 4 * scale;
        lower.y = upper.y + high - 18 * scale - lower.h;
    } else if (side_by_side) {
        lower.x = x + upper.w + 4 * scale;
    } else { /* the narrower one in the middle */
        upper.x += (whole.x * scale - upper.w) / 2;
        lower.x += (whole.x * scale - lower.w) / 2;
    }
    /* A picture as wide as the DS's in the middle of a wide place. */
    if (!both && !stretch_flat && upper_width * scale < upper.w) {
        upper.x += (upper.w - upper_width * scale) / 2;
        upper.w = upper_width * scale;
    }
    if (!seen)
        lower.w = lower.h = 0;
    places[0] = upper;
    places[1] = lower;
    return 1;
}

static unsigned dot(const void *in, int x, int y)
{
    x = x < 0 ? 0 : x > 255 ? 255 : x;
    y = y < 0 ? 0 : y > 191 ? 191 : y;
    return ((const unsigned *)in)[y * 256 + x];
}

/* A screen of the DS's size, SHARP times as large, without steps along its
   slanted lines (crisp.h). Only the lines that changed since the last
   time are looked at again. */
static void enlarge_crisp(const unsigned *in, unsigned *out, int screen)
{
    static struct {
        unsigned in[192 * 256], out[192 * SHARP * 256 * SHARP];
        int is;
    } last[2];
    char changed[192 + 4] = {0};
    for (int y = 0; y < 192; y++)
        if (!last[screen].is || memcmp(in + y * 256, last[screen].in + y * 256, 256 * 4))
            memset(changed + y, 1, 5); /* those two lines above and below too */
    memcpy(last[screen].in, in, sizeof last[screen].in);
    last[screen].is = 1;
    for (int y = 0; y < 192; y++) {
        if (!changed[y + 2])
            continue;
        for (int x = 0; x < 256; x++) {
            unsigned here = dot(in, x, y), *to = last[screen].out + y * SHARP * 256 * SHARP + x * SHARP;
            for (int j = 0; j < SHARP; j++)
                for (int i = 0; i < SHARP; i++)
                    to[j * 256 * SHARP + i] = here;
            if ((here == dot(in, x - 1, y) && here == dot(in, x + 1, y)) || (here == dot(in, x, y - 1) && here == dot(in, x, y + 1)))
                continue;
            for (int c = 0; c < 4; c++) {
                int u = c & 1 ? 1 : -1, v = c & 2 ? 1 : -1, cut = kh_cut(dot, in, x, y, u, v);
                if (!cut)
                    continue;
                unsigned there = cut & KH_CUT_BELOW ? dot(in, x, y + v) : dot(in, x + u, y);
                for (int j = 0; j < SHARP; j++)
                    for (int i = 0; i < SHARP; i++) {
                        float p = (i + 0.5f) / SHARP, q = (j + 0.5f) / SHARP;
                        if (kh_beyond(cut, u > 0 ? p : 1 - p, v > 0 ? q : 1 - q))
                            to[j * 256 * SHARP + i] = there;
                    }
            }
        }
    }
    memcpy(out, last[screen].out, sizeof last[screen].out);
}

static void enlarge(const unsigned *in, int scale, int wide, unsigned *out, int screen)
{
    size_t row = (size_t)wide * SHARP * 4;
    if (scale == 1 && crisp_lines && chosen_detail > 1) {
        enlarge_crisp(in, out, screen);
        return;
    }
    int width = wide * scale, sharp = SHARP / scale;
    for (int y = 0; y < 192 * scale; y++) {
        unsigned *line = out + y * sharp * wide * SHARP;
        for (int x = 0; x < width; x++)
            for (int k = 0; k < sharp; k++)
                line[x * sharp + k] = in[y * width + x];
        for (int k = 1; k < sharp; k++)
            memcpy(line + k * wide * SHARP, line, row);
    }
}

/* The controller's pointer on the lower screen: a thin light ring with a dark
   border, about as large whatever the screen's size, filled while it presses. */
static double pointer_x = 128, pointer_y = 96;
int pointer_down;
enum { POINTER_STAYS = 300, POINTER_FADES = 60 }; /* ticks */

static void draw_pointer(unsigned *out)
{
    if (pointer_time <= 0 || !(places[1].w > 0))
        return;
    double point = 192 * SHARP / places[1].h; /* of the window, in pixels of the picture */
    double stretched = places[1].w * 3 / (places[1].h * 4);
    point = point > 4 ? 4 : point;
    double radius = (pointer_down ? 6 : 8) * point, light = pointer_time < POINTER_FADES ? (double)pointer_time / POINTER_FADES : 1;
    double cx = (pointer_x + 0.5) * SHARP, cy = (pointer_y + 0.5) * SHARP;
    int reach = (int)(radius + 3 * point) + 1;
    for (int y = (int)cy - reach; y <= (int)cy + reach; y++)
        for (int x = (int)cx - reach; x <= (int)cx + reach; x++) {
            if (x < 0 || y < 0 || x >= 256 * SHARP || y >= 192 * SHARP)
                continue;
            double dx = (x + 0.5 - cx) * stretched, dy = y + 0.5 - cy, square = dx * dx + dy * dy;
            double far = 0; /* the distance from the middle, by a few of Newton's steps */
            if (square > 0)
                for (far = radius + 1; far * far - square > 0.01 * far || square - far * far > 0.01 * far;)
                    far = (far + square / far) / 2;
            double off = (far > radius ? far - radius : radius - far) / point;
            double white = off < 0.8 ? 0.85 : off < 1.3 ? 0.85 * (1.3 - off) / 0.5 : 0;
            double dark = off < 1.3 ? 0.5 : off < 2.3 ? 0.5 * (2.3 - off) : 0;
            if (pointer_down && far < radius && white < 0.5)
                white = 0.5;
            unsigned *p = &out[y * 256 * SHARP + x], made = 0;
            for (int k = 0; k < 24; k += 8) {
                double c = *p >> k & 255;
                c = c * (1 - dark * light);
                c += (255 - c) * white * light;
                made |= (unsigned)c << k;
            }
            *p = made;
        }
}

/* In the corner of the upper one, the lower screen has a dark border. */
static void draw_border(unsigned *out)
{
    enum { LINE = 6 };
    for (int y = 0; y < 192 * SHARP; y++)
        for (int x = 0; x < 256 * SHARP; x++) {
            if (x == LINE && y >= LINE && y < 192 * SHARP - LINE)
                x = 256 * SHARP - LINE;
            out[y * 256 * SHARP + x] = 0x181820;
        }
}

/* The FPS in the upper screen's corner: small letters of 5 x 7 points on a dark
   plate. A point of theirs is that many pixels of the picture: fewer in a large
   window, where the text would be larger than needed. */
static int rate_point(void)
{
    return places[0].h >= 900 ? 2 : places[0].h >= 550 ? 3 : 4;
}

static void draw_rate(unsigned *out, int wide)
{
    static const unsigned char letters[13][7] = { /* a line of points each, from the left: 16 8 4 2 1 */
        {14, 17, 19, 21, 25, 17, 14}, {4, 12, 4, 4, 4, 4, 14}, {14, 17, 1, 2, 4, 8, 31}, {31, 2, 4, 2, 1, 17, 14},
        {2, 6, 10, 18, 31, 2, 2}, {31, 16, 30, 1, 1, 17, 14}, {6, 8, 16, 30, 17, 17, 14}, {31, 1, 2, 4, 8, 8, 8},
        {14, 17, 17, 14, 17, 17, 14}, {14, 17, 17, 15, 1, 2, 12},
        {31, 16, 16, 30, 16, 16, 16}, {30, 17, 17, 30, 16, 16, 16}, {15, 16, 16, 14, 1, 1, 30}}; /* 0 to 9, F, P, S */
    int rate = front_shown(), text[8], count = 0;
    if (rate <= 0)
        return;
    rate = rate > 999 ? 999 : rate;
    if (rate > 99)
        text[count++] = rate / 100;
    if (rate > 9)
        text[count++] = rate / 10 % 10;
    text[count++] = rate % 10;
    text[count++] = -1;
    for (int i = 10; i < 13; i++)
        text[count++] = i;
    int point = rate_point(), edge = 8, points = 2 + 6 * count + 1;
    /* A flat picture may be stretched in the window: not these letters. */
    double stretched = places[0].h > 0 && places[0].w > 0 ? places[0].w * 192 / (places[0].h * wide) : 1;
    int w = (int)(points * point / stretched + 0.5), h = 11 * point;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int lit = 0, row = y / point - 2;
            for (int k = 0; k < 4 && row >= 0 && row < 7; k++) { /* four looks across a pixel, for even edges */
                int at = (int)((x + (k + 0.5) / 4) * stretched / point) - 2, which = at >= 0 ? at / 6 : count;
                lit += which < count && text[which] >= 0 && at % 6 < 5 && letters[text[which]][row] >> (4 - at % 6) & 1;
            }
            unsigned *p = &out[(edge + y) * wide * SHARP + edge + x], made = 0;
            for (int k = 0; k < 24; k += 8) {
                unsigned c = (*p >> k & 255) * 2 / 5;
                made |= (c + (240 - c) * (unsigned)lit / 4) << k;
            }
            *p = made;
        }
}

void draw_screen(const unsigned *in, int scale, int wide, unsigned *out, int screen)
{
    enlarge(in, scale, wide, out, screen);
    if (screen) {
        draw_pointer(out);
        if (cornered)
            draw_border(out);
    } else if (show_rate) {
        draw_rate(out, wide);
    }
}

/* To see without a screen what the window would show: a file of its size. */
void write_view(const char *path, Rect b, unsigned *const picture[2], const int scales[2], const int widths[2])
{
    int w = (int)b.w, h = (int)b.h;
    unsigned *all = calloc((size_t)(w * h), 4), *one = malloc(FRONT_ROOM * 4);
    for (int s = 0; s < 2; s++) {
        Rect r = places[s];
        draw_screen(picture[s], scales[s], widths[s], one, s);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                double u = (x + 0.5 - r.x) / r.w, v = 1 - (h - 1 - y + 0.5 - r.y) / r.h;
                if (r.w > 0 && u >= 0 && u < 1 && v >= 0 && v < 1)
                    all[y * w + x] = one[(int)(v * 192 * SHARP) * widths[s] * SHARP + (int)(u * widths[s] * SHARP)];
            }
    }
    FILE *f = khn_fopen("window.tmp", "wb");
    if (f) {
        fprintf(f, "P6 %d %d 255\n", w, h);
        for (int i = 0; i < w * h; i++)
            fputc(all[i] >> 16, f), fputc(all[i] >> 8 & 255, f), fputc(all[i] & 255, f);
        fclose(f);
        remove(path);
        rename("window.tmp", path);
    }
    free(all);
    free(one);
}

/* Whether a screen's picture would be another one than the last time: many stay
   the same, the lower one above all, and to make and send one costs. */
int is_new(const unsigned *in, const unsigned *last, int scale, int wide, int screen)
{
    static struct { int scale, wide, crisp, border, pointer, x, y, size, down, rate; } before[2];
    __typeof__(before[0]) now = {scale, wide, crisp_lines && chosen_detail > 1, screen && cornered,
                                 0, 0, 0, 0, 0, 0};
    if (!screen && show_rate)
        now.rate = front_shown(), now.size = (int)places[0].w * 4096 + (int)places[0].h;
    if (screen && pointer_time > 0)
        now.pointer = pointer_time < POINTER_FADES ? pointer_time : POINTER_FADES, now.x = (int)(pointer_x * 8), now.y = (int)(pointer_y * 8),
        now.size = (int)places[1].w * 4096 + (int)places[1].h, now.down = pointer_down;
    size_t size = (size_t)(192 * wide * scale * scale) * 4;
    int same = !memcmp(&now, &before[screen], sizeof now) && !memcmp(last, in, size);
    before[screen] = now;
    return !same;
}

void look_at_pictures(unsigned *const picture[2], const int scales[2], const int widths[2])
{
    upper_width = widths[0];
    lower_empty = 1;
    for (int i = 1; lower_empty && i < 192 * 256 * scales[1] * scales[1]; i++)
        lower_empty = picture[1][i] == picture[1][0];
}

/* Once a tick: a stick moves the pointer, the faster the farther it is held,
   and a button (TOUCH) puts the stylus down there. */
void move_pointer(PadState pad, unsigned keys)
{
    static struct timespec before;
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    double took = (double)(now.tv_sec - before.tv_sec) + (double)(now.tv_nsec - before.tv_nsec) / 1e9;
    before = now;
    took = took > 0.05 ? 0.05 : took;
    double pace = 260 * controls_pointer_speed / 100.0; /* pixels a second, the stick held to its end */
    int down = (keys & TOUCH) != 0, moved = 0;
    for (int s = 0; s < 2; s++) {
        double x = pad.x[s], y = pad.y[s];
        double far = x * x + y * y; /* squared: slow and exact near the middle */
        if (controls_stick[s] != STICK_POINTER || far < 0.03)
            continue;
        pointer_x += x * far * pace * took;
        pointer_y -= y * far * pace * took;
        moved = 1;
    }
    pointer_x = pointer_x < 0 ? 0 : pointer_x > 255 ? 255 : pointer_x;
    pointer_y = pointer_y < 0 ? 0 : pointer_y > 191 ? 191 : pointer_y;
    if (moved || down)
        pointer_time = POINTER_STAYS;
    else if (pointer_time > 0)
        pointer_time--;
    if (down || pointer_down)
        front_pen(down, (int)pointer_x, (int)pointer_y);
    pointer_down = down;
}

/* --- The player's choices (settings.h) --------------------------------------- */

void set_detail(void)
{
    front_set_scale(chosen_detail + (fine_colors ? FRONT_FINE : 0) + (crisp_lines ? FRONT_CRISP : 0)
                    + (smooth_moves ? FRONT_SMOOTH : 0) + (wide_view ? FRONT_WIDE : 0));
    raster_use(chosen_engine);
}

static const char *const engine_names[] = {[DRAW_PROCESSOR] = "processor", [DRAW_SYSTEM] = "system", [DRAW_VULKAN] = "vulkan"};
static const struct {
    const char *name;
    int *value, usual;
} picture_switches[] = {
    {"24-bit-colours", &fine_colors, 1},   {"smoothing", &crisp_lines, 1},   {"60-fps", &smooth_moves, 1},     {"upper-16:9", &wide_view, 0},
    {"lower-in-corner", &lower_in_corner, 1}, {"lower-hidden", &lower_hidden, 0}, {"lower-16:9", &wide_lower, 0}, {"stretch", &stretch_flat, 1},
    {"side-by-side", &side_by_side, 0},    {"full-screen", &full_view, 0},   {"show-fps", &show_rate, 0}};
enum { PICTURE_CHOICES = sizeof picture_switches / sizeof picture_switches[0] };

void write_detail(char out[SETTINGS_PART])
{
    int n = snprintf(out, SETTINGS_PART, "resolution %d\nengine %s\nwindow-size %d%%\n", chosen_detail, engine_names[chosen_engine], (int)chosen_size * 50);
    for (int i = 0; i < PICTURE_CHOICES; i++)
        n += snprintf(out + n, SETTINGS_PART - (size_t)n, "%s %s\n", picture_switches[i].name, *picture_switches[i].value ? "on" : "off");
}

/* The numbers of 3d.txt, before 0.37; an older one has the first ones only. Its
   engines: the processor, an automatic choice that is no more, the system's, Vulkan. */
static void read_old_detail(const char *text)
{
    static const int engines[] = {DRAW_PROCESSOR, DRAW_SYSTEM, DRAW_SYSTEM, DRAW_VULKAN};
    int detail = 0, engine = 1;
    long size = 4;
    sscanf(text, "%d %d %d %d %d %d %d %d %d %d %ld %d %d %d", &detail, &fine_colors, &crisp_lines, &smooth_moves, &wide_view, &lower_in_corner, &lower_hidden,
           &wide_lower, &stretch_flat, &side_by_side, &size, &full_view, &show_rate, &engine);
    for (int i = 0; i < PICTURE_CHOICES; i++)
        *picture_switches[i].value = *picture_switches[i].value != 0;
    chosen_detail = detail;
    chosen_size = size;
    chosen_engine = engine >= 0 && engine < 4 ? engines[engine] : DRAW_SYSTEM;
}

void read_detail(const char *text)
{
    char word[40];
    for (int i = 0; i < PICTURE_CHOICES; i++)
        *picture_switches[i].value = picture_switches[i].usual;
    chosen_engine = DRAW_SYSTEM; /* also for the "automatic" of 0.37 to 0.40 */
    if (*text >= '0' && *text <= '9' && !strstr(text, "resolution")) {
        read_old_detail(text);
    } else {
        for (int i = 0; i < PICTURE_CHOICES; i++)
            if (settings_line(text, picture_switches[i].name, word, sizeof word) && (!strcmp(word, "on") || !strcmp(word, "off")))
                *picture_switches[i].value = word[1] == 'n';
        for (int i = DRAW_PROCESSOR; settings_line(text, "engine", word, sizeof word) && i <= DRAW_VULKAN; i++)
            if (!strcmp(word, engine_names[i]))
                chosen_engine = i;
        chosen_detail = settings_number(text, "resolution", 2);
        chosen_size = settings_number(text, "window-size", 200) / 50;
    }
    chosen_detail = chosen_detail == 1 || chosen_detail == 4 ? chosen_detail : 2;
    chosen_size = chosen_size >= 2 && chosen_size <= 6 ? chosen_size : 4;
}

int sound_on = 1, sound_level = 100;

void set_volume(void)
{
    double part = sound_level / 100.0;
    front_set_volume(sound_on ? part * part : 0); /* so that the ear hears an even slope */
}

void write_sound(char out[SETTINGS_PART])
{
    snprintf(out, SETTINGS_PART, "sound %s\nvolume %d\n", sound_on ? "on" : "off", sound_level);
}

void read_sound(const char *text)
{
    int on = 1, level = 100;
    char word[8];
    if (*text >= '0' && *text <= '9') { /* sound.txt, before 0.37 */
        if (sscanf(text, "%d %d", &on, &level) != 2)
            level = 0;
    } else {
        on = !settings_line(text, "sound", word, sizeof word) || strcmp(word, "off");
        level = settings_number(text, "volume", 100);
    }
    if (level < 1 || level > 100)
        on = 1, level = 100;
    sound_on = on != 0;
    sound_level = level;
}
