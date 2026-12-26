/*
 * The buttons, from a script: KH_INPUT="frame:keys,frame:keys,...".
 *
 * From each listed frame on, the keys named there are held (joined by '+'),
 * until the next entry; an entry with no keys releases them all. Names: A B
 * SELECT START RIGHT LEFT UP DOWN R L X Y. Example, Start for six frames:
 * KH_INPUT="2000:START,2006:".
 *
 * The stylus is a word T<x>.<y>: it touches pixel (x, y) of the lower screen
 * (0-255, 0-191) for as long as the entry lasts, alone or with keys, as in
 * KH_INPUT="5000:T128.96,5010:" or "5000:T30.170+L,5004:". The ARM7 model
 * (arm7.c) samples it; the pen bit (14, active low) at 0x027FFFA8 follows it.
 *
 * Two more words are for tests in the field. G<x>/<z> walks to that place, in
 * units (KH_TRACE=pos and objects give places): the directions follow the
 * camera, with a jump or a side step when something is in the way. A*
 * presses A four frames in forty, to go through dialogues; Y* does too, but
 * moves to the first answer, Yes, when a choice is open. F* fights: it goes
 * to the nearest enemy and attacks it, or does as Y* when there is none. As in
 * KH_INPUT="7010:G30.5/-12+A*,8000:".
 *
 * And two that change the game, to reach a place soon and the same way in two
 * builds: J<x>/<y>/<z> puts the player there, a little above the floor to
 * fall on it; from H on the player's HP stay full and the player hits hard.
 * Z resets the console as the game itself does to go back to its title (once:
 * the script goes on from its start then, without it).
 *
 * Without a script, a program with a window (common) takes what the
 * player holds.
 *
 * A to L are KEYINPUT (0x04000130, active low). X and Y reach the ARM9
 * through the word the ARM7 keeps at 0x027FFFA8 (bits 10 and 11, active
 * low, with debug at 13, pen at 14 and the hinge at 15).
 */
#include "host.h"

#define MAX_ENTRIES 4096

static struct {
    kh_u32 frame;
    kh_u32 keys; /* bits 0-9 KEYINPUT order, 10 X, 11 Y */
    int touch;
    int x, y;
    int walk;    /* to walk_x, walk_z (thousandths) */
    int walk_x, walk_z;
    int pulse;   /* A now and then */
    int jump;    /* to jump_at (thousandths) */
    int jump_at[3];
    int strong;
    int reset;
} entries[MAX_ENTRIES];
static int count, next, parsed;
static int touching, touch_x, touch_y;

/* T<x>.<y>: the stylus on a lower-screen pixel. */
static int parse_touch(const char *s, int n, int *x, int *y)
{
    int i = 1, a = 0, b = 0, digits = 0;
    if (n < 4 || s[0] != 'T')
        return 0;
    for (; i < n && s[i] >= '0' && s[i] <= '9'; i++, digits++)
        a = a * 10 + (s[i] - '0');
    if (!digits || i >= n || s[i] != '.')
        return 0;
    digits = 0;
    for (i++; i < n && s[i] >= '0' && s[i] <= '9'; i++, digits++)
        b = b * 10 + (s[i] - '0');
    if (!digits || i != n || a > 255 || b > 191)
        return 0;
    *x = a;
    *y = b;
    return 1;
}

static const char *const names[12] = {
    "A", "B", "SELECT", "START", "RIGHT", "LEFT", "UP", "DOWN", "R", "L", "X", "Y",
};

/* A decimal number, in thousandths; *s goes past it. */
static int milli(const char **s, const char *end)
{
    int sign = 1, v = 0, scale = 1000, point = 0;
    if (*s < end && **s == '-') {
        sign = -1;
        (*s)++;
    }
    for (; *s < end && ((**s >= '0' && **s <= '9') || **s == '.'); (*s)++) {
        if (**s == '.') {
            point = 1;
        } else if (!point) {
            v = v * 10 + (**s - '0') * 1000;
        } else {
            scale /= 10;
            v += (**s - '0') * scale;
        }
    }
    return sign * v;
}

/* G<x>/<z>: a place in the field. */
static int parse_walk(const char *s, int n, int *x, int *z)
{
    const char *end = s + n;
    if (n < 4 || *s++ != 'G')
        return 0;
    *x = milli(&s, end);
    if (s >= end || *s++ != '/')
        return 0;
    *z = milli(&s, end);
    return s == end;
}

/* J<x>/<y>/<z>: a place to be put at. */
static int parse_jump(const char *s, int n, int at[3])
{
    const char *end = s + n;
    if (n < 6 || *s != 'J')
        return 0;
    for (int i = 0; i < 3; i++) {
        if (s >= end || (i && *s != '/'))
            return 0;
        s++;
        at[i] = milli(&s, end);
    }
    return s == end;
}

static int name_is(const char *s, int n, const char *name)
{
    int i = 0;
    while (i < n && name[i] && s[i] == name[i])
        i++;
    return i == n && !name[i];
}

static void parse(void)
{
    parsed = 1;
    const char *s = kh_getenv("KH_INPUT");
    while (s && *s && count < MAX_ENTRIES) {
        kh_u32 frame = 0, keys = 0;
        int touch = 0, x = 0, y = 0, walk = 0, walk_x = 0, walk_z = 0, pulse = 0;
        int jump = 0, jump_at[3] = {0, 0, 0}, strong = 0, reset = 0;
        while (*s >= '0' && *s <= '9')
            frame = frame * 10 + (kh_u32)(*s++ - '0');
        if (*s == ':')
            s++;
        while (*s && *s != ',') {
            const char *word = s;
            while (*s && *s != '+' && *s != ',')
                s++;
            int k;
            for (k = 0; k < 12; k++)
                if (name_is(word, (int)(s - word), names[k]))
                    break;
            if (k < 12)
                keys |= 1u << k;
            else if (parse_touch(word, (int)(s - word), &x, &y))
                touch = 1;
            else if (parse_walk(word, (int)(s - word), &walk_x, &walk_z))
                walk = 1;
            else if (parse_jump(word, (int)(s - word), jump_at))
                jump = 1;
            else if (name_is(word, (int)(s - word), "H"))
                strong = 1;
            else if (name_is(word, (int)(s - word), "Z"))
                reset = !kh_restart_parameter();
            else if (name_is(word, (int)(s - word), "A*"))
                pulse = 1;
            else if (name_is(word, (int)(s - word), "Y*"))
                pulse = 2;
            else if (name_is(word, (int)(s - word), "F*"))
                pulse = 3;
            else if (s > word)
                kh_log("kh_eu: KH_INPUT: unknown key at '%s'\n", word);
            if (*s == '+')
                s++;
        }
        if (*s == ',')
            s++;
        entries[count].frame = frame;
        entries[count].keys = keys;
        entries[count].touch = touch;
        entries[count].x = x;
        entries[count].y = y;
        entries[count].walk = walk;
        entries[count].walk_x = walk_x;
        entries[count].walk_z = walk_z;
        entries[count].pulse = pulse;
        entries[count].jump = jump;
        for (int i = 0; i < 3; i++)
            entries[count].jump_at[i] = jump_at[i];
        entries[count].strong = strong;
        entries[count].reset = reset;
        count++;
    }
    if (s && *s)
        kh_log("kh_eu: KH_INPUT: only the first %d entries are used\n", MAX_ENTRIES);
}

static int jump_due, jump_to[3], strong_on;

/* A J not done yet: its place, once. */
int kh_input_jump(int at[3])
{
    if (!jump_due)
        return 0;
    jump_due = 0;
    for (int i = 0; i < 3; i++)
        at[i] = jump_to[i];
    return 1;
}

/* Whether H was given. */
int kh_input_strong(void)
{
    return strong_on;
}

/* Read KH_INPUT again (checkpoint.c). */
void kh_input_reset(void)
{
    parsed = count = next = 0;
}

/* The field as the game last ran it (trace.c, from the main loop). */
static int field_known, field_x, field_z, field_yaw, field_answer;

void kh_input_field(int x, int z, int yaw, int answer)
{
    field_answer = answer;
    field_known = 1;
    field_x = x;
    field_z = z;
    field_yaw = yaw;
}

static int enemy_known, enemy_x, enemy_z;

/* The nearest enemy, if there is one (trace.c). */
void kh_input_enemy(int known, int x, int z)
{
    enemy_known = known;
    enemy_x = x;
    enemy_z = z;
}

/* The keys that walk towards a place: the camera looks along
   (-sin yaw, -cos yaw), which is UP on the D-pad. */
static kh_u32 walk_keys(int x, int z, kh_u32 frame)
{
    enum { RIGHT = 1 << 4, LEFT = 1 << 5, UP = 1 << 6, DOWN = 1 << 7, B = 1 << 1 };
    static int last_x, last_z;
    static kh_u32 since, detour;
    static int side;
    if (!field_known)
        return 0;
    double dx = x - field_x, dz = z - field_z;
    if (dx * dx + dz * dz < 500.0 * 500.0)
        return 0;
    int mx = field_x - last_x, mz = field_z - last_z;
    if (mx * mx + mz * mz > 400 * 400) {
        last_x = field_x;
        last_z = field_z;
        since = frame;
    } else if (frame - since > 25) {
        detour = frame + 30;
        side = !side;
        since = frame + 30;
    }
    double s, c, a = (field_yaw & 0xFFFF) * 3.14159265358979 / 32768.0;
#if defined(__wasm__)
    /* Half-angle steps down to where the series is exact enough. */
    double h = a / 256, h2 = h * h;
    s = h * (1 - h2 / 6);
    c = 1 - h2 / 2 + h2 * h2 / 24;
    for (int i = 0; i < 8; i++) {
        double t = 2 * s * c;
        c = c * c - s * s;
        s = t;
    }
#else
    __asm__("fsincos" : "=t"(c), "=u"(s) : "0"(a));
#endif
    double ahead = -dx * s - dz * c, right = dx * c - dz * s;
    if (frame < detour) { /* jump, a quarter turn aside */
        double t = ahead;
        ahead = side ? ahead + right : ahead - right;
        right = side ? right - t : right + t;
    }
    double aa = ahead < 0 ? -ahead : ahead, ar = right < 0 ? -right : right;
    kh_u32 keys = 0;
    if (aa > 0.414 * ar)
        keys |= ahead > 0 ? UP : DOWN;
    if (ar > 0.414 * aa)
        keys |= right > 0 ? RIGHT : LEFT;
    if (frame < detour && detour - frame > 18)
        keys |= B;
    return keys;
}

void kh_input_frame(kh_u32 frame)
{
    if (!parsed)
        parse();
    if (!count && kh_window_open()) {
        kh_u32 held = kh_window_input();
        KH_REG16(0x04000130) = (kh_u16)(~held & 0x3FF);
        touching = (held >> 12) & 1;
        touch_x = (held >> 16) & 0xFF;
        touch_y = held >> 24;
        KH_REG16(0x027FFFA8) = (kh_u16)((KH_REG16(0x027FFFA8) & ~0x4C00) | (~held & 0x0C00) | (touching ? 0 : 0x4000));
        return;
    }
    if (next && next <= count && (entries[next - 1].walk || entries[next - 1].pulse)) {
        kh_u32 keys = entries[next - 1].keys;
        if (entries[next - 1].walk)
            keys |= walk_keys(entries[next - 1].walk_x, entries[next - 1].walk_z, frame);
        if (entries[next - 1].pulse == 3 && enemy_known && field_answer < 0) {
            double dx = enemy_x - field_x, dz = enemy_z - field_z;
            if (dx * dx + dz * dz > 1500.0 * 1500.0)
                keys |= walk_keys(enemy_x, enemy_z, frame);
            else if (frame % 14 < 3)
                keys |= 1;
        } else if (entries[next - 1].pulse && frame % 40 < 4)
            keys |= entries[next - 1].pulse >= 2 && field_answer > 0 ? 1 << 6 /* UP */ : 1;
        KH_REG16(0x04000130) = (kh_u16)(~keys & 0x3FF);
    }
    while (next < count && entries[next].frame <= frame) {
        kh_u32 keys = entries[next].keys;
        KH_REG16(0x04000130) = (kh_u16)(~keys & 0x3FF);
        kh_u16 xy = KH_REG16(0x027FFFA8);
        touching = entries[next].touch;
        touch_x = entries[next].x;
        touch_y = entries[next].y;
        xy = (kh_u16)((xy & ~0x4C00) | (~keys & 0x0C00) | (touching ? 0 : 0x4000));
        KH_REG16(0x027FFFA8) = xy;
        if (entries[next].jump) {
            jump_due = 1;
            for (int i = 0; i < 3; i++)
                jump_to[i] = entries[next].jump_at[i];
        }
        strong_on |= entries[next].strong;
        if (kh_trace("input"))
            kh_log("[input] frame %u: keys 0x%03x%s\n", frame, keys, touching ? " and the stylus" : "");
        if (entries[next].reset)
            kh_restart(-2);
        next++;
    }
}

/* Where the stylus is, if it touches the lower screen. */
int kh_input_touch(int *x, int *y)
{
    if (!parsed)
        parse();
    *x = touch_x;
    *y = touch_y;
    return touching;
}
