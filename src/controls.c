/*
 * The player's choice of keys and buttons, kept in the settings (settings.c): a
 * line for each of the console's keys, with the codes of its keyboard keys, then
 * the names of its controller buttons and of what the mouse has for it.
 */
#include "controls.h"
#include "words.h"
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
int controls_stick[2], controls_pointer_speed = POINTER_USUAL;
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


const char *controls_name(int which)
{
    static const char *const directions[4] = {"Up", "Down", "Left", "Right"};
    return which < 8 ? controls_names[which] : say(directions[which - 8]);
}

const char *controls_place_name(int button)
{
    static const char *const places[PAD_BUTTONS] = {
        "Bottom button", "Right button", "Left button",
        "Top button", "L1", "R1", "L2", "R2", "Menu",
        "Options", "Left stick, pressed", "Right stick, pressed",
        "Left stick ↑", "Left stick ↓", "Left stick ←", "Left stick →",
        "Right stick ↑", "Right stick ↓", "Right stick ←", "Right stick →",
        "Cross ↑", "Cross ↓", "Cross ←", "Cross →"};
    return say(places[button]);
}

const char *controls_mouse_name(int input)
{
    static const char *const names[MOUSE_INPUTS] = {
        "Right click", "Wheel click", "Wheel up",
        "Wheel down", "Button 4", "Button 5"};
    return say(names[input]);
}

int controls_speed_place(void)
{
    int from = controls_pointer_speed - POINTER_USUAL, room = from < 0 ? POINTER_USUAL - POINTER_SLOWEST : POINTER_FASTEST - POINTER_USUAL;
    return 50 + (from * 50 + (from < 0 ? -room : room) / 2) / room;
}

void controls_speed_at(int place)
{
    int from = (place < 0 ? 0 : place > 100 ? 100 : place) - 50, room = from < 0 ? POINTER_USUAL - POINTER_SLOWEST : POINTER_FASTEST - POINTER_USUAL;
    controls_pointer_speed = POINTER_USUAL + from * room / 50;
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
    controls_pointer_speed = POINTER_USUAL;
}

void controls_reset_only(int pad)
{
    signed char keys[CODES], buttons[PAD_BUTTONS], mouse[MOUSE_INPUTS];
    int alone = controls_mouse_alone, speed = controls_pointer_speed, sticks[2] = {controls_stick[0], controls_stick[1]};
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
        controls_pointer_speed = speed;
    }
}

void controls_say(char *out, size_t size)
{
    size_t n = 0;
    *out = 0;
#define SAY(...) (n += n < size ? (size_t)snprintf(out + n, size - n, __VA_ARGS__) : 0)
    for (int which = 0; which < CONTROLS; which++) {
        SAY("%s", controls_names[which]);
        for (int i = 0; i < CODES; i++)
            if (key_owner[i] == which)
                SAY(" %d", i);
        for (int i = 0; i < PAD_BUTTONS; i++)
            if (button_owner[i] == which)
                SAY(" %s", controls_pad[i]);
        for (int i = 0; i < MOUSE_INPUTS; i++)
            if (mouse_owner[i] == which)
                SAY(" %s", mouse_names[i]);
        SAY("\n");
    }
    SAY("TOUCH");
    for (int i = 0; i < PAD_BUTTONS; i++)
        if (button_owner[i] == CONTROLS_TOUCH)
            SAY(" %s", controls_pad[i]);
    SAY("\n");
    for (int i = 0; i < 2; i++)
        SAY("%s %s\n", stick_names[i], stick_uses[controls_stick[i]]);
    SAY("pointerSpeed %d\n", controls_pointer_speed);
    SAY("cross\n"); /* its directions are in the lines above */
    if (controls_mouse_alone)
        SAY("mouseAlone\n");
#undef SAY
}

/* All or nothing: a text that does not give every console key at least one key
   of its own leaves the keys as delivered. */
void controls_read(const char *text)
{
    signed char keys[CODES], buttons[PAD_BUTTONS], mouse[MOUSE_INPUTS];
    int found[CONTROLS] = {0}, alone = 0, touch = 0, cross = 0, speed = POINTER_USUAL, sticks[2] = {controls_stick[0], controls_stick[1]};
    char line[400];
    memset(keys, -1, sizeof keys);
    memset(buttons, -1, sizeof buttons);
    memset(mouse, -1, sizeof mouse);
    while (*text) {
        size_t length = strcspn(text, "\n"), kept = length < sizeof line ? length : sizeof line - 1;
        memcpy(line, text, kept);
        line[kept] = 0;
        text += length + (text[length] != 0);
        char *word = strtok(line, " \t\r\n");
        int which = 0;
        while (word && which < CONTROLS && strcmp(word, controls_names[which]))
            which++;
        if (word && !strcmp(word, "mouseAlone"))
            alone = 1;
        if (word && !strcmp(word, "cross"))
            cross = 1;
        if (word && !strcmp(word, "pointerSpeed") && (word = strtok(0, " \t\r\n"))) {
            char *end;
            long is = strtol(word, &end, 10);
            speed = *end ? POINTER_USUAL : is < POINTER_SLOWEST ? POINTER_SLOWEST : is > POINTER_FASTEST ? POINTER_FASTEST : (int)is;
        }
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
    controls_pointer_speed = speed;
    controls_mouse_alone = alone;
}
