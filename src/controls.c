/*
 * The player's choice of keys and buttons, kept in a small text file: a line
 * for each of the console's keys, with the codes of its keyboard keys, then
 * the names of its controller buttons and of what the mouse has for it.
 */
#include "controls.h"
#include "runtime_native.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const controls_names[CONTROLS] = {"A", "B", "X", "Y", "L", "R", "START", "SELECT", "UP", "DOWN", "LEFT", "RIGHT"};
static const unsigned bits[CONTROLS + 1] = {A, B, X, Y, L, R, START, SELECT, UP, DOWN, LEFT, RIGHT, TOUCH};
const char *const controls_pad[PAD_BUTTONS] = {"buttonA", "buttonB", "buttonX", "buttonY", "leftShoulder", "rightShoulder",
                                               "leftTrigger", "rightTrigger", "buttonMenu", "buttonOptions",
                                               "leftThumbstickButton", "rightThumbstickButton",
                                               "leftStickUp", "leftStickDown", "leftStickLeft", "leftStickRight",
                                               "rightStickUp", "rightStickDown", "rightStickLeft", "rightStickRight",
                                               "crossUp", "crossDown", "crossLeft", "crossRight"};
int controls_stick[2];
static const char *const stick_names[2] = {"leftStick", "rightStick"}, *const stick_uses[STICK_USES] = {"directions", "pointer", "buttons"};

static const char *const mouse_names[MOUSE_INPUTS] = {"mouseRight", "mouseMiddle", "wheelUp", "wheelDown", "mouse4", "mouse5"};

#define CODES 128
static signed char key_owner[CODES], button_owner[PAD_BUTTONS], mouse_owner[MOUSE_INPUTS]; /* which console key, -1 none */

/* One key may stand for one console key only, one console key may have
   several. The new one replaces those it had; if it was another's, and that
   one is left with none, that one takes the old one in exchange. */
static void choose(signed char *owner, int count, int which, int chosen)
{
    int old = -1, other = owner[chosen], left = 0;
    for (int i = count - 1; i >= 0; i--)
        if (owner[i] == which) {
            old = i;
            owner[i] = -1;
        }
    owner[chosen] = (signed char)which;
    if (other < 0 || other == which)
        return;
    for (int i = 0; i < count; i++)
        left += owner[i] == other;
    if (!left && old >= 0)
        owner[old] = (signed char)other;
}

static int owned(const signed char *owner, int count, int which, int *out, int room)
{
    int n = 0;
    for (int i = 0; i < count; i++)
        if (owner[i] == which && n < room)
            out[n++] = i;
    return n;
}

int controls_mouse_alone;

int controls_off_keyboard(int which)
{
    for (int i = 0; i < MOUSE_INPUTS; i++)
        if (controls_mouse_alone && mouse_owner[i] == which)
            return 1;
    return 0;
}

unsigned controls_key(int code)
{
    return code >= 0 && code < CODES && key_owner[code] >= 0 && !controls_off_keyboard(key_owner[code]) ? bits[key_owner[code]] : 0;
}

int controls_key_allowed(int code)
{
    /* Escape gives up a choice; Command makes the menus' shortcuts; Caps Lock
       and Fn do not say when they are released. */
    return code >= 0 && code < CODES && code != 53 && code != 54 && code != 55 && code != 57 && code != 63;
}

void controls_choose_key(int which, int code)
{
    if (which >= 0 && which < CONTROLS && controls_key_allowed(code) && !controls_off_keyboard(which))
        choose(key_owner, CODES, which, code);
}

int controls_keys_of(int which, int *codes, int room)
{
    return owned(key_owner, CODES, which, codes, room);
}

unsigned controls_button(int button)
{
    return button >= 0 && button < PAD_BUTTONS && button_owner[button] >= 0 ? bits[button_owner[button]] : 0;
}

void controls_choose_button(int which, int button)
{
    if (((which >= 0 && which < CONTROLS) || which == CONTROLS_TOUCH) && button >= 0 && button < PAD_BUTTONS)
        choose(button_owner, PAD_BUTTONS, which, button);
}

int controls_buttons_of(int which, int *buttons, int room)
{
    return owned(button_owner, PAD_BUTTONS, which, buttons, room);
}

unsigned controls_mouse(int input)
{
    return input >= 0 && input < MOUSE_INPUTS && mouse_owner[input] >= 0 ? bits[mouse_owner[input]] : 0;
}

void controls_set_mouse(int input, int which)
{
    if (input >= 0 && input < MOUSE_INPUTS && which >= -1 && which < CONTROLS)
        mouse_owner[input] = (signed char)which;
}

void controls_choose_mouse(int which, int input)
{
    if (which < 0 || which >= CONTROLS || input < 0 || input >= MOUSE_INPUTS)
        return;
    for (int i = 0; i < MOUSE_INPUTS; i++)
        if (mouse_owner[i] == which)
            mouse_owner[i] = -1;
    mouse_owner[input] = (signed char)which;
}

int controls_mouse_of(int which, int *inputs, int room)
{
    return owned(mouse_owner, MOUSE_INPUTS, which, inputs, room);
}

/* The way a stick is held, one or two of eight directions. */
static unsigned stick_directions(PadState pad, int s)
{
    double x = pad.x[s], y = pad.y[s], ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
    if (x * x + y * y <= 0.16)
        return 0;
    return (ax > 0.414 * ay ? x > 0 ? RIGHT : LEFT : 0) | (ay > 0.414 * ax ? y > 0 ? UP : DOWN : 0);
}

unsigned controls_pad_buttons(PadState pad)
{
    unsigned held = pad.buttons;
    for (int s = 0; s < 2; s++)
        if (controls_stick[s] == STICK_BUTTONS) {
            unsigned on = stick_directions(pad, s);
            held |= ((on & UP ? 1u : 0) | (on & DOWN ? 2u : 0) | (on & LEFT ? 4u : 0) | (on & RIGHT ? 8u : 0)) << (PAD_REAL_BUTTONS + 4 * s);
        }
    return held;
}

unsigned controls_pad_keys(PadState pad)
{
    unsigned keys = 0, held = controls_pad_buttons(pad);
    for (int i = 0; i < PAD_BUTTONS; i++)
        if (held >> i & 1)
            keys |= controls_button(i);
    for (int s = 0; s < 2; s++)
        if (controls_stick[s] == STICK_DIRECTIONS)
            keys |= stick_directions(pad, s);
    return keys;
}

int french;

const char *controls_name(int which)
{
    static const char *const directions[4][2] = {{"Up", "Haut"}, {"Down", "Bas"}, {"Left", "Gauche"}, {"Right", "Droite"}};
    return which < 8 ? controls_names[which] : SAY(directions[which - 8][0], directions[which - 8][1]);
}

const char *controls_place_name(int button)
{
    static const char *const places[PAD_BUTTONS][2] = {
        {"Bottom button", "Bouton du bas"}, {"Right button", "Bouton de droite"}, {"Left button", "Bouton de gauche"},
        {"Top button", "Bouton du haut"}, {"L1", "L1"}, {"R1", "R1"}, {"L2", "L2"}, {"R2", "R2"}, {"Menu", "Menu"},
        {"Options", "Options"}, {"Left stick, pressed", "Stick gauche enfoncé"}, {"Right stick, pressed", "Stick droit enfoncé"},
        {"Left stick ↑", "Stick gauche ↑"}, {"Left stick ↓", "Stick gauche ↓"}, {"Left stick ←", "Stick gauche ←"}, {"Left stick →", "Stick gauche →"},
        {"Right stick ↑", "Stick droit ↑"}, {"Right stick ↓", "Stick droit ↓"}, {"Right stick ←", "Stick droit ←"}, {"Right stick →", "Stick droit →"},
        {"Cross ↑", "Croix ↑"}, {"Cross ↓", "Croix ↓"}, {"Cross ←", "Croix ←"}, {"Cross →", "Croix →"}};
    return SAY(places[button][0], places[button][1]);
}

const char *controls_mouse_name(int input)
{
    static const char *const names[MOUSE_INPUTS][2] = {
        {"Right click", "Clic droit"}, {"Wheel click", "Clic molette"}, {"Wheel up", "Molette haut"},
        {"Wheel down", "Molette bas"}, {"Button 4", "Bouton 4"}, {"Button 5", "Bouton 5"}};
    return SAY(names[input][0], names[input][1]);
}

void controls_reset(void)
{
    /* On a US keyboard: X Z S A Q W, Return and Enter, Tab, Backspace and
       right Shift, the arrows. */
    static const struct {
        signed char code, which;
    } keys[] = {{7, 0}, {6, 1}, {1, 2}, {0, 3}, {12, 4}, {13, 5}, {36, 6}, {76, 6}, {48, 7}, {51, 7}, {60, 7},
                {126, 8}, {125, 9}, {123, 10}, {124, 11}};
    /* By place, as on the console: A right, B below, X above, Y left. */
    static const signed char buttons[PAD_BUTTONS] = {1, 0, 3, 2, 4, 5, 4, 5, 6, 7, -1, CONTROLS_TOUCH, -1, -1, -1, -1, -1, -1, -1, -1,
                                                      8, 9, 10, 11};
    memset(key_owner, -1, sizeof key_owner);
    for (unsigned i = 0; i < sizeof keys / sizeof keys[0]; i++)
        key_owner[(int)keys[i].code] = keys[i].which;
    memcpy(button_owner, buttons, sizeof button_owner);
    memset(mouse_owner, -1, sizeof mouse_owner);
    controls_mouse_alone = 0;
    controls_stick[0] = STICK_DIRECTIONS;
    controls_stick[1] = STICK_POINTER;
}

void controls_reset_only(int pad)
{
    signed char keys[CODES], buttons[PAD_BUTTONS], mouse[MOUSE_INPUTS];
    int alone = controls_mouse_alone, sticks[2] = {controls_stick[0], controls_stick[1]};
    memcpy(keys, key_owner, sizeof keys);
    memcpy(buttons, button_owner, sizeof buttons);
    memcpy(mouse, mouse_owner, sizeof mouse);
    controls_reset();
    if (pad) {
        memcpy(key_owner, keys, sizeof keys);
        memcpy(mouse_owner, mouse, sizeof mouse);
        controls_mouse_alone = alone;
    } else {
        memcpy(button_owner, buttons, sizeof buttons);
        memcpy(controls_stick, sticks, sizeof sticks);
    }
}

int controls_save(const char *path)
{
    FILE *f = khn_fopen(path, "w");
    if (!f)
        return 0;
    for (int which = 0; which < CONTROLS; which++) {
        fputs(controls_names[which], f);
        for (int i = 0; i < CODES; i++)
            if (key_owner[i] == which)
                fprintf(f, " %d", i);
        for (int i = 0; i < PAD_BUTTONS; i++)
            if (button_owner[i] == which)
                fprintf(f, " %s", controls_pad[i]);
        for (int i = 0; i < MOUSE_INPUTS; i++)
            if (mouse_owner[i] == which)
                fprintf(f, " %s", mouse_names[i]);
        fputc('\n', f);
    }
    fputs("TOUCH", f);
    for (int i = 0; i < PAD_BUTTONS; i++)
        if (button_owner[i] == CONTROLS_TOUCH)
            fprintf(f, " %s", controls_pad[i]);
    fputc('\n', f);
    for (int i = 0; i < 2; i++)
        fprintf(f, "%s %s\n", stick_names[i], stick_uses[controls_stick[i]]);
    fputs("cross\n", f); /* its directions are in the lines above */
    if (controls_mouse_alone)
        fputs("mouseAlone\n", f);
    return !fclose(f);
}

/* All or nothing: a file that does not give every console key at least one key
   of its own leaves the keys as delivered. */
void controls_load(const char *path)
{
    signed char keys[CODES], buttons[PAD_BUTTONS], mouse[MOUSE_INPUTS];
    int found[CONTROLS] = {0}, alone = 0, touch = 0, cross = 0, sticks[2] = {controls_stick[0], controls_stick[1]};
    char line[400];
    FILE *f = khn_fopen(path, "r");
    if (!f)
        return;
    memset(keys, -1, sizeof keys);
    memset(buttons, -1, sizeof buttons);
    memset(mouse, -1, sizeof mouse);
    while (fgets(line, sizeof line, f)) {
        char *word = strtok(line, " \t\r\n");
        int which = 0;
        while (word && which < CONTROLS && strcmp(word, controls_names[which]))
            which++;
        if (word && !strcmp(word, "mouseAlone"))
            alone = 1;
        if (word && !strcmp(word, "cross"))
            cross = 1;
        for (int i = 0; word && i < 2; i++)
            if (!strcmp(word, stick_names[i]) && (word = strtok(0, " \t\r\n")))
                for (int use = 0; use < STICK_USES; use++)
                    if (!strcmp(word, stick_uses[use]))
                        sticks[i] = use;
        if (word && !strcmp(word, "TOUCH")) {
            touch = 1;
            while ((word = strtok(0, " \t\r\n")))
                for (int i = 0; i < PAD_BUTTONS; i++)
                    if (!strcmp(word, controls_pad[i]))
                        buttons[i] = CONTROLS_TOUCH;
        }
        if (!word || which == CONTROLS)
            continue;
        while ((word = strtok(0, " \t\r\n"))) {
            char *end;
            long code = strtol(word, &end, 10);
            if (!*end && code >= 0 && code < CODES && controls_key_allowed((int)code)) {
                keys[code] = (signed char)which;
            } else {
                for (int i = 0; i < PAD_BUTTONS && which < CONTROLS; i++)
                    if (!strcmp(word, controls_pad[i]))
                        buttons[i] = (signed char)which;
                for (int i = 0; i < MOUSE_INPUTS; i++)
                    if (!strcmp(word, mouse_names[i]))
                        mouse[i] = (signed char)which;
            }
        }
    }
    fclose(f);
    for (int i = 0; i < CODES; i++)
        if (keys[i] >= 0)
            found[(int)keys[i]]++;
    for (int i = 0; i < CONTROLS; i++)
        if (!found[i])
            return;
    /* A file from before the pointer: its button is as delivered, if free. And
       from before the cross had a choice. */
    for (int i = PAD_CROSS; !cross && i < PAD_BUTTONS; i++)
        buttons[i] = button_owner[i];
    for (int i = 0; !touch && i < PAD_BUTTONS; i++)
        if (button_owner[i] == CONTROLS_TOUCH && buttons[i] < 0)
            buttons[i] = CONTROLS_TOUCH;
    memcpy(key_owner, keys, sizeof keys);
    memcpy(button_owner, buttons, sizeof buttons);
    memcpy(mouse_owner, mouse, sizeof mouse);
    memcpy(controls_stick, sticks, sizeof sticks);
    controls_mouse_alone = alone;
}
