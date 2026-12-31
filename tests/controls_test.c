/*
 * Tests of the keys, the mouse's buttons and the controller's (../src/controls.c).
 */
#include "controls.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define T(x)                                                                                                           \
    do {                                                                                                               \
        if (!(x))                                                                                                      \
            printf("FAILED line %d: %s\n", __LINE__, #x), bad++;                                                       \
        else                                                                                                           \
            ok++;                                                                                                      \
    } while (0)
int main(int c, char **v) {
    int o[128], ok = 0, bad = 0;
    char p[6000];
    controls_reset();
    T(controls_key(7) == A);
    T(controls_key(36) == START && controls_key(76) == START);
    T(controls_key(60) == SELECT);
    T(!controls_key(8));
    T(!controls_key(-1) && !controls_key(128) && !controls_key(70000));
    /* the 0.9 table */
    int code[] = {123, 124, 125, 126, 7, 6, 1, 0, 12, 13, 36, 76, 48, 51, 60};
    unsigned want[] = {LEFT, RIGHT, DOWN, UP, A, B, X, Y, L, R, START, START, SELECT, SELECT, SELECT};
    int n = 0;
    for (int i = 0; i < 128; i++)
        n += controls_key(i) != 0;
    T(n == 15);
    for (int i = 0; i < 15; i++)
        T(controls_key(code[i]) == want[i]);
    unsigned pw[] = {B, A, Y, X, L, R, L, R, START, SELECT, 0, TOUCH};
    for (int i = 0; i < 12; i++)
        T(controls_button(i) == pw[i]);
    controls_choose_key(0, 49);
    T(controls_key(49) == A && !controls_key(7));
    T(controls_keys_of(0, o, 9) == 1 && o[0] == 49);
    controls_choose_key(0, 6);
    T(controls_key(6) == A && controls_key(49) == B); /* exchange */
    controls_choose_key(1, 76);
    T(controls_key(76) == B && controls_key(36) == START && !controls_key(49)); /* START keeps one */
    controls_choose_key(1, 76);
    T(controls_key(76) == B);
    controls_choose_key(1, 53);
    controls_choose_key(1, 55);
    T(!controls_key(53) && controls_key(76) == B);
    controls_choose_button(0, 10);
    T(controls_button(10) == A && !controls_button(1));
    controls_choose_button(4, 5);
    T(controls_button(5) == L && controls_button(7) == R && !controls_button(4));
    T(controls_button(20) == UP && controls_button(21) == DOWN && controls_button(22) == LEFT &&
      controls_button(23) == RIGHT);
    controls_choose_button(9, 3);
    T(controls_button(3) == DOWN && controls_button(21) == X);
    controls_choose_button(2, 3);
    T(controls_button(3) == X && controls_button(21) == DOWN);
    unsigned k[128], b[12];
    for (int i = 0; i < 128; i++)
        k[i] = controls_key(i);
    for (int i = 0; i < 12; i++)
        b[i] = controls_button(i);
    controls_say(p, sizeof p);
    controls_reset();
    controls_read(p);
    for (int i = 0; i < 128; i++)
        T(k[i] == controls_key(i));
    for (int i = 0; i < 12; i++)
        T(b[i] == controls_button(i));
    /* the mouse */
    controls_reset();
    for (int i = -1; i < 7; i++)
        T(!controls_mouse(i));
    controls_choose_mouse(0, MOUSE_RIGHT);
    controls_choose_mouse(4, WHEEL_UP);
    controls_choose_mouse(11, WHEEL_DOWN);
    T(controls_mouse(0) == A && controls_mouse(2) == L && controls_mouse(3) == RIGHT && controls_key(7) == A);
    controls_choose_mouse(4, WHEEL_DOWN);
    T(controls_mouse(3) == L && !controls_mouse(2));
    controls_set_mouse(WHEEL_UP, 11);
    controls_set_mouse(MOUSE_4, 11);
    T(controls_mouse(2) == RIGHT && controls_mouse(4) == RIGHT && controls_mouse_of(11, o, 9) == 2);
    controls_set_mouse(MOUSE_4, -1);
    controls_set_mouse(6, 1);
    controls_set_mouse(0, 12);
    T(!controls_mouse(4) && controls_mouse(0) == A);
    controls_choose_mouse(1, WHEEL_DOWN);
    T(controls_mouse(3) == B && controls_mouse_of(4, o, 9) == 0);
    controls_choose_mouse(1, 6);
    controls_choose_mouse(12, 0);
    T(controls_mouse(3) == B && controls_mouse(0) == A);
    controls_say(p, sizeof p);
    controls_reset();
    T(!controls_mouse(0));
    controls_read(p);
    T(controls_mouse(0) == A && controls_mouse(2) == RIGHT && controls_mouse(3) == B && !controls_mouse(1) &&
      controls_key(7) == A);
    controls_choose_mouse(1, -1);
    T(controls_mouse(3) == B);
    controls_set_mouse(3, -1);
    T(!controls_mouse(3) && controls_mouse(0) == A);
    {
        strcpy(p, "A 49 buttonB\nB 6 buttonA\nX 1 buttonY\nY 0 buttonX\nL 12\nR 13\nSTART 36\nSELECT 48\nUP 126\nDOWN "
              "125\nLEFT 123\nRIGHT 124\n");
        controls_read(p);
        T(controls_key(49) == A && !controls_mouse(0));
    } /* a 0.10 file */
    /* one device at a time */
    controls_reset();
    controls_choose_key(0, 49);
    controls_choose_button(0, 10);
    controls_set_mouse(0, 3);
    controls_mouse_alone = 1;
    controls_reset_only(1);
    T(controls_key(49) == A && controls_button(1) == A && !controls_button(10) && controls_mouse(0) == Y &&
      controls_mouse_alone);
    controls_choose_button(0, 10);
    controls_reset_only(0);
    T(controls_key(7) == A && !controls_key(49) && controls_button(10) == A && !controls_mouse(0) &&
      !controls_mouse_alone);
    /* the mouse alone */
    controls_reset();
    controls_set_mouse(MOUSE_RIGHT, 0);
    T(controls_key(7) == A && !controls_off_keyboard(0));
    controls_mouse_alone = 1;
    T(!controls_key(7) && controls_mouse(MOUSE_RIGHT) == A && controls_off_keyboard(0) && !controls_off_keyboard(1) &&
      controls_key(6) == B);
    controls_choose_key(0, 49);
    T(!controls_key(49));
    controls_say(p, sizeof p);
    controls_reset();
    T(!controls_mouse_alone && controls_key(7) == A);
    controls_read(p);
    T(controls_mouse_alone && !controls_key(7) && controls_mouse(0) == A);
    controls_choose_key(1, 7);
    T(controls_key(7) == B);
    controls_set_mouse(MOUSE_RIGHT, -1);
    T(controls_key(6) == A && controls_key(7) == B); /* A took B's old one, comes back with it */
    controls_mouse_alone = 0;
    controls_say(p, sizeof p);
    controls_mouse_alone = 1;
    controls_read(p);
    T(!controls_mouse_alone);
    /* random choices never leave a key out */
    srand(1);
    controls_reset();
    for (int i = 0; i < 500; i++) {
        controls_choose_key(rand() % 14 - 1, rand() % 140 - 5);
        controls_choose_button(rand() % 14 - 1, rand() % 14 - 1);
        int least = 9;
        for (int w = 0; w < 12; w++) {
            int m = controls_keys_of(w, o, 128);
            if (m < least)
                least = m;
            if (w < 8) {
                m = controls_buttons_of(w, o, 12);
                if (m < least)
                    least = m;
            }
        }
        if (least < 1) {
            T(!"one is left out");
            break;
        }
    }
    const char *wrong[] = {"", "A 7\n", "garbage\n\xff\xfe\n", "A 999 -4 53\nB 6\nX\n", 0};
    for (int i = 0; wrong[i]; i++) {
        strcpy(p, wrong[i]);
        controls_reset();
        controls_read(p);
        T(controls_key(7) == A && controls_button(8) == START);
    }
    controls_reset();
    controls_read("");
    T(controls_key(7) == A);
    /* sticks and the pointer */
    controls_reset();
    T(controls_stick[0] == STICK_DIRECTIONS && controls_stick[1] == STICK_POINTER && controls_button(11) == TOUCH &&
      !controls_button(12) && controls_button(20) == UP);
    controls_choose_button(CONTROLS_TOUCH, 5);
    T(controls_button(5) == TOUCH && controls_button(7) == R && !controls_button(11)); /* R keeps R2 */
    controls_choose_button(2, 13);
    controls_stick[0] = STICK_BUTTONS;
    controls_stick[1] = STICK_DIRECTIONS;
    T(controls_button(13) == X);
    controls_say(p, sizeof p);
    controls_reset();
    controls_read(p);
    T(controls_stick[0] == STICK_BUTTONS && controls_stick[1] == STICK_DIRECTIONS && controls_button(5) == TOUCH &&
      controls_button(13) == X && !controls_button(11));
    controls_reset_only(0);
    T(controls_stick[0] == STICK_BUTTONS && controls_button(5) == TOUCH);
    controls_reset_only(1);
    T(controls_stick[0] == STICK_DIRECTIONS && controls_button(11) == TOUCH && controls_button(5) == R);
    controls_choose_button(0, 11);
    T(controls_button(11) == A && controls_button(1) == TOUCH); /* exchange */
    {
        strcpy(p, "A 49 buttonB\nB 6 buttonA\nX 1 buttonY\nY 0 buttonX\nL 12\nR 13 rightThumbstickButton\nSTART 36\nSELECT "
              "48\nUP 126\nDOWN 125\nLEFT 123\nRIGHT 124\n");
        controls_reset();
        controls_read(p);
        T(controls_button(11) == R && controls_buttons_of(CONTROLS_TOUCH, o, 9) == 0 &&
          controls_stick[1] == STICK_POINTER);
    }
    controls_reset();
    controls_choose_button(8, 0);
    controls_choose_button(0, 20);
    T(controls_button(0) == UP && controls_button(20) == A);
    controls_say(p, sizeof p);
    controls_reset();
    controls_read(p);
    T(controls_button(0) == UP && controls_button(20) == A && controls_button(21) == DOWN);
    controls_choose_button(CONTROLS_TOUCH, 23);
    controls_say(p, sizeof p);
    controls_reset();
    controls_read(p);
    T(controls_button(23) == TOUCH && controls_button(11) == RIGHT);
    {
        strcpy(p, "A 49 buttonB\nB 6 buttonA\nX 1 buttonY\nY 0 buttonX\nL 12\nR 13\nSTART 36\nSELECT 48\nUP 126\nDOWN "
              "125\nLEFT 123\nRIGHT 124\n");
        controls_reset();
        controls_read(p);
        T(controls_button(11) == TOUCH && controls_button(20) == UP && controls_button(23) == RIGHT);
    } /* from before the cross had a choice */
    /* how fast the pointer goes: 100 in the middle of the slider, and each place comes back */
    controls_reset();
    T(controls_pointer_speed == 100 && controls_speed_place() == 50);
    int last = 0;
    for (int i = 0; i <= 100; i++) {
        controls_speed_at(i);
        T(controls_pointer_speed > last && controls_speed_place() == i);
        last = controls_pointer_speed;
        controls_say(p, sizeof p);
        controls_reset();
        T(controls_pointer_speed == 100);
        controls_read(p);
        T(controls_pointer_speed == last);
    }
    T(last == 300);
    controls_speed_at(-7);
    T(controls_pointer_speed == 25);
    controls_speed_at(900);
    T(controls_pointer_speed == 300);
    controls_reset_only(0); /* the keyboard and the mouse */
    T(controls_pointer_speed == 300);
    controls_reset_only(1);
    T(controls_pointer_speed == 100);
    {
        static const struct { const char *is; int then; } speeds[] = {{"pointerSpeed 40", 40}, {"pointerSpeed 0", 25}, {"pointerSpeed -90", 25},
            {"pointerSpeed 5000", 300}, {"pointerSpeed 99999999999999999999", 300}, {"pointerSpeed", 100}, {"pointerSpeed fast", 100},
            {"pointerSpeed 80%", 100}, {"", 100}}; /* the last one: a file from before 0.41 */
        for (int i = 0; i < 9; i++) {
            controls_reset();
            controls_pointer_speed = 77;
            snprintf(p, sizeof p, "A 49\nB 6\nX 1\nY 0\nL 12\nR 13\nSTART 36\n%s\nSELECT 48\nUP 126\nDOWN 125\nLEFT 123\nRIGHT 124\n", speeds[i].is);
            controls_read(p);
            T(controls_pointer_speed == speeds[i].then && controls_key(49) == A && controls_key(124) == RIGHT);
        }
    }
    printf("%d right, %d wrong\n", ok, bad);
    return bad;
}
FILE *khn_fopen(const char *p, const char *m) { return fopen(p, m); }
