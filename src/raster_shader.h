/*
 * The renderer (raster.c) for the graphics chip: the same rules, for one pixel
 * at a time. Each looks at the polygons that touch its tile, in their order,
 * and keeps its two layers to itself; no pixel depends on another.
 *
 * The same text is Metal's language, Direct3D's and C (tests/gpu_test.c, to
 * compare): so it has no pointer, no # and only what the three have in common.
 * What each calls differently is defined ahead of it, in raster_gpu.h.
 * Whoever includes this defines KH_SHADER(...): the text, or a string of it.
 *
 * What it reads: PARAM(i), HEAD(i), POINT(i), TILE(i), TEXEL(i), CUT(i),
 * VRAM(i), all of 32 bits. raster_gpu.h says what is where.
 */
KH_SHADER(

struct Layered { uint color; int alpha; float deep; int id; int trans; };
struct Pair { Layered top; Layered under; int cover; int stencil; };
struct Shade { uint color; int alpha; };
struct Rule { int id; int mode; int update; int equal; int limit; int blending; };

/* --- Textures, from the console's memory --- */

uint byte_at(uint a) { a &= 0x7FFFFu; return VRAM(a >> 2) >> ((a & 3u) * 8u) & 255u; }
uint two_at(uint a) { return byte_at(a) | byte_at(a + 1u) << 8; }
uint tint_at(uint a) { a &= 0x1FFFEu; return VRAM((0x80000u + a) >> 2) >> ((a & 2u) * 8u) & 0xFFFFu; }

/* A texel: its colour in bits 0-14, its opacity in 16-20. */
uint texel_of(uint param, uint palbase, int x, int y)
{
    int format = (int)(param >> 26 & 7u);
    int w = 8 << (int)(param >> 20 & 7u);
    uint base = (param & 0xFFFFu) << 3;
    uint pal = palbase << (format == 2 ? 3 : 4);
    uint i = (uint)(y * w + x);
    uint solid = 31u << 16;
    uint index = 0u;
    uint b;
    if (format == 1) {
        b = byte_at(base + i);
        uint a = b >> 5;
        return (tint_at(pal + (b & 31u) * 2u) & 0x7FFFu) | (a * 4u + a / 2u) << 16;
    }
    if (format == 6) {
        b = byte_at(base + i);
        return (tint_at(pal + (b & 7u) * 2u) & 0x7FFFu) | (b >> 3) << 16;
    }
    if (format == 7) {
        b = two_at(base + i * 2u);
        return (b & 0x7FFFu) | ((b & 0x8000u) != 0u ? solid : 0u);
    }
    if (format == 5) {
        uint block = (uint)((y >> 2) * (w >> 2) + (x >> 2));
        uint addr = base + block * 4u;
        uint t = byte_at(addr + (uint)(y & 3)) >> (uint)((x & 3) * 2) & 3u;
        uint info = two_at(0x20000u + (addr & 0x1FFFFu) / 2u + ((addr >> 17) == 2u ? 0x10000u : 0u));
        uint pa = pal + (info & 0x3FFFu) * 4u;
        uint way = info >> 14;
        if (t == 3u && way < 2u)
            return 0u;
        if (t < 2u || way == 2u)
            return (tint_at(pa + t * 2u) & 0x7FFFu) | solid;
        if (way == 0u)
            return (tint_at(pa + 4u) & 0x7FFFu) | solid;
        uint c0 = tint_at(pa);
        uint c1 = tint_at(pa + 2u);
        uint mixed = 0u;
        for (uint sh = 0u; sh < 15u; sh += 5u) {
            uint a0 = c0 >> sh & 31u;
            uint a1 = c1 >> sh & 31u;
            mixed |= (way == 1u ? (a0 + a1) / 2u : t == 2u ? (a0 * 5u + a1 * 3u) / 8u : (a0 * 3u + a1 * 5u) / 8u) << sh;
        }
        return mixed | solid;
    }
    if (format == 2)
        index = byte_at(base + i / 4u) >> ((i & 3u) * 2u) & 3u;
    if (format == 3)
        index = byte_at(base + i / 2u) >> ((i & 1u) * 4u) & 15u;
    if (format == 4)
        index = byte_at(base + i);
    if ((param >> 29 & 1u) != 0u && index == 0u)
        return 0u;
    return (tint_at(pal + index * 2u) & 0x7FFFu) | solid;
}

int wrapped(int v, int size, bool repeat, bool turned)
{
    if (!repeat)
        return clamp(v, 0, size - 1);
    if (turned) {
        v &= size * 2 - 1;
        return v >= size ? size * 2 - 1 - v : v;
    }
    return v & (size - 1);
}

/* Where a texel is, in a texture that begins at this place. */
int place_of(uint param, int x, int y)
{
    int w = 8 << (int)(param >> 20 & 7u);
    int h = 8 << (int)(param >> 23 & 7u);
    return wrapped(y, h, (param >> 17 & 1u) != 0u, (param >> 19 & 1u) != 0u) * w
           + wrapped(x, w, (param >> 16 & 1u) != 0u, (param >> 18 & 1u) != 0u);
}

/* --- Slanted lines without steps: crisp.h --- */

uint eight_bits(uint c)
{
    uint r = c & 31u;
    uint g = c >> 5 & 31u;
    uint b = c >> 10 & 31u;
    return (r << 3 | r >> 2) | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2) << 16;
}

uint seen_at(uint param, int first, int x, int y)
{
    uint v = TEXEL(first + place_of(param, x, y));
    uint alpha = v >> 16 & 31u;
    return alpha != 0u ? eight_bits(v) | alpha << 24 : 0u;
}

int apart(uint a, uint b)
{
    if (((a ^ b) >> 24) != 0u)
        return 4000 * 2560;
    int r = (int)(a & 255u) - (int)(b & 255u);
    int g = (int)(a >> 8 & 255u) - (int)(b >> 8 & 255u);
    int l = (int)(a >> 16 & 255u) - (int)(b >> 16 & 255u);
    return 40 * abs(77 * r + 150 * g + 29 * l) + 7 * abs(-43 * r - 85 * g + 128 * l) + 6 * abs(128 * r - 107 * g - 21 * l);
}

bool alike(uint a, uint b) { return apart(a, b) < 60 * 2560; }

uint cut_of(uint param, int first, int x, int y, int u, int v)
{
    uint here = seen_at(param, first, x, y);
    uint beside = seen_at(param, first, x + u, y);
    uint below = seen_at(param, first, x, y + v);
    if (alike(here, beside) || alike(here, below))
        return 0u;
    uint up = seen_at(param, first, x + u, y - v);
    uint down = seen_at(param, first, x - u, y + v);
    bool goes_up = alike(here, up);
    bool goes_down = alike(here, down);
    if (!goes_up && !goes_down)
        return 0u;
    uint above = seen_at(param, first, x, y - v);
    uint behind = seen_at(param, first, x - u, y);
    if (alike(beside, above) || alike(below, behind))
        return 0u;
    uint across = seen_at(param, first, x + u, y + v);
    if (alike(across, beside) && alike(across, below) && !(goes_up && alike(beside, seen_at(param, first, x + 2 * u, y - v)))
        && !(goes_down && alike(below, seen_at(param, first, x - u, y + 2 * v))))
        return 0u;
    if (goes_up != goes_down && alike(here, above) && alike(here, behind) && !alike(here, seen_at(param, first, x - u, y - v)))
        return 0u;
    int along = apart(here, up) + apart(here, down) + apart(across, seen_at(param, first, x, y + 2 * v))
                + apart(across, seen_at(param, first, x + 2 * u, y)) + 4 * apart(below, beside);
    int athwart = apart(below, behind) + apart(below, seen_at(param, first, x + u, y + 2 * v))
                  + apart(beside, seen_at(param, first, x + 2 * u, y + v)) + apart(beside, above) + 4 * apart(here, across);
    if (along >= athwart)
        return 0u;
    int even = apart(beside, down);
    int steep = apart(below, up);
    return 1u | (2 * even <= steep && !goes_down && !alike(behind, down) ? 2u : 0u)
           | (even >= 2 * steep && !goes_up && !alike(above, up) ? 4u : 0u) | (apart(here, beside) <= apart(here, below) ? 0u : 8u);
}

/* The four corners of a texel, 4 bits each. */
uint cuts_of(uint param, int first, int x, int y)
{
    return cut_of(param, first, x, y, -1, -1) | cut_of(param, first, x, y, 1, -1) << 4 | cut_of(param, first, x, y, -1, 1) << 8
           | cut_of(param, first, x, y, 1, 1) << 12;
}

bool beyond(uint cut, float p, float q)
{
    return cut != 0u && (p + q > 1.5f || ((cut & 2u) != 0u && q + p / 2.0f > 1.0f) || ((cut & 4u) != 0u && q / 2.0f + p > 1.0f));
}

uint texture_color(uint param, int first, float s, float t, bool close)
{
    int x = (int)(s >= 0.0f ? s : s - 1.0f);
    int y = (int)(t >= 0.0f ? t : t - 1.0f);
    int at = first + place_of(param, x, y);
    uint v = TEXEL(at);
    uint cuts = close ? CUT(at) : 0u;
    if (cuts == 0u)
        return v;
    int w = 8 << (int)(param >> 20 & 7u);
    int h = 8 << (int)(param >> 23 & 7u);
    float p = s - (float)(x);
    float q = t - (float)(y);
    int right = p > 0.5f ? 1 : 0;
    int down = q > 0.5f ? 1 : 0;
    int mirror = ((param & 0x50000u) == 0x50000u && (x & w) != 0 ? 1 : 0) | ((param & 0xA0000u) == 0xA0000u && (y & h) != 0 ? 2 : 0);
    p = right != 0 ? p : 1.0f - p;
    q = down != 0 ? q : 1.0f - q;
    int corner = (right | down << 1) ^ mirror;
    uint cut = cuts >> (uint)(corner * 4) & 15u;
    if (!beyond(cut, p, q)) {
        cut = cuts >> (uint)((corner ^ 1) * 4) & 15u;
        if ((cut & 2u) != 0u && q + (1.0f - p) / 2.0f > 1.0f) {
            right ^= 1;
        } else {
            cut = cuts >> (uint)((corner ^ 2) * 4) & 15u;
            if ((cut & 4u) != 0u && (1.0f - q) / 2.0f + p > 1.0f)
                down ^= 1;
            else
                cut = 0u;
        }
    }
    if (cut == 0u)
        return v;
    if ((cut & 8u) != 0u)
        return TEXEL(first + place_of(param, x, y + (down != 0 ? 1 : -1)));
    return TEXEL(first + place_of(param, x + (right != 0 ? 1 : -1), y));
}

/* --- A pixel --- */

uint weighed(uint c, uint a, uint d, uint b)
{
    if (PARAM(2) != 0u)
        return (((c & 0xFF00FFu) * a + (d & 0xFF00FFu) * b) >> 5 & 0xFF00FFu) | (((c & 0xFF00u) * a + (d & 0xFF00u) * b) >> 5 & 0xFF00u);
    uint mixed = 0u;
    for (uint sh = 0u; sh < 15u; sh += 5u)
        mixed |= ((c >> sh & 31u) * a + (d >> sh & 31u) * b) >> 5 << sh;
    return mixed;
}

/* The three colours in 0-255, or in 0-63 as the DS has them. */
int channel(uint of, int i, bool fine)
{
    if (fine)
        return (int)(of >> (uint)(i * 8) & 255u);
    int five = (int)(of >> (uint)(i * 5) & 31u);
    return five * 2 + (five > 0 ? 1 : 0);
}

Shade shaded(uint attr, uint param, int first, float r, float g, float b, float s, float t, bool close)
{
    bool fine = PARAM(2) != 0u;
    uint control = PARAM(4);
    int most = fine ? 255 : 63;
    float more = fine ? 255.0f / 63.0f : 1.0f;
    float to_near = fine ? 0.5f : 0.0f;
    int c0 = clamp((int)(r * more + to_near), 0, most);
    int c1 = clamp((int)(g * more + to_near), 0, most);
    int c2 = clamp((int)(b * more + to_near), 0, most);
    int alpha = (int)(attr >> 16 & 31u);
    if (alpha == 0)
        alpha = 31;
    int mode = (int)(attr >> 4 & 3u);
    if (mode == 2) {
        uint tone = PARAM(16 + (c0 >> (fine ? 3 : 1)));
        bool added = (control & 2u) != 0u;
        int t0 = fine ? channel(eight_bits(tone), 0, true) : (int)(tone & 31u) * 2;
        int t1 = fine ? channel(eight_bits(tone), 1, true) : (int)(tone >> 5 & 31u) * 2;
        int t2 = fine ? channel(eight_bits(tone), 2, true) : (int)(tone >> 10 & 31u) * 2;
        c0 = min(t0 + (added ? c0 : 0), most);
        c1 = min(t1 + (added ? c1 : 0), most);
        c2 = min(t2 + (added ? c2 : 0), most);
    }
    if ((param >> 26 & 7u) != 0u && (control & 1u) != 0u) {
        uint v = texture_color(param, first, s, t, close);
        int ta = (int)(v >> 16 & 31u);
        uint of = fine ? eight_bits(v) : v;
        int t0 = channel(of, 0, fine);
        int t1 = channel(of, 1, fine);
        int t2 = channel(of, 2, fine);
        if (mode == 1) {
            c0 = (t0 * ta + c0 * (31 - ta)) / 31;
            c1 = (t1 * ta + c1 * (31 - ta)) / 31;
            c2 = (t2 * ta + c2 * (31 - ta)) / 31;
        } else {
            int sh = fine ? 8 : 6;
            c0 = ((t0 + 1) * (c0 + 1) - 1) >> sh;
            c1 = ((t1 + 1) * (c1 + 1) - 1) >> sh;
            c2 = ((t2 + 1) * (c2 + 1) - 1) >> sh;
            alpha = ((ta + 1) * (alpha + 1) - 1) >> 5;
        }
    }
    Shade made;
    made.color = fine ? (uint)(c0 | c1 << 8 | c2 << 16) : (uint)(c0 >> 1 | (c1 >> 1) << 5 | (c2 >> 1) << 10);
    made.alpha = alpha;
    return made;
}

bool passes(Rule u, float deep, float stored)
{
    return u.equal != 0 ? deep <= stored + 512.0f && deep >= stored - 512.0f : deep < stored;
}

Layered blended(Layered l, Rule u, uint color, int alpha, float deep)
{
    if (l.trans == u.id + 1)
        return l;
    l.trans = u.id + 1;
    if (u.blending != 0 && l.alpha != 0) {
        color = weighed(color, (uint)(alpha + 1), l.color, (uint)(31 - alpha));
        alpha = max(alpha, l.alpha);
    }
    l.color = color;
    l.alpha = alpha;
    if (u.update != 0)
        l.deep = deep;
    return l;
}

Layered solid_of(int id, uint color, float deep)
{
    Layered l;
    l.color = color;
    l.alpha = 31;
    l.deep = deep;
    l.id = id;
    l.trans = 0;
    return l;
}

/* A polygon's pixel; covered: how much of it the polygon covers, 0-31. */
Pair laid(Pair on, Rule u, uint color, int alpha, float deep, int covered)
{
    bool first = passes(u, deep, on.top.deep);
    bool second = on.cover < 31 && passes(u, deep, on.under.deep);
    if (u.mode == 3) {
        if (first && (on.stencil & 1) != 0 && on.top.id != u.id)
            on.top = blended(on.top, u, color, alpha, deep);
        if (second && (on.stencil & 2) != 0 && on.under.id != u.id)
            on.under = blended(on.under, u, color, alpha, deep);
        return on;
    }
    if (alpha < 31) {
        if (first)
            on.top = blended(on.top, u, color, alpha, deep);
        if (second)
            on.under = blended(on.under, u, color, alpha, deep);
        return on;
    }
    if (first) {
        if (covered < 31)
            on.under = on.top;
        on.cover = covered;
        on.top = solid_of(u.id, color, deep);
    } else if (second) {
        on.under = solid_of(u.id, color, deep);
    }
    return on;
}

float number(int i) { return AS_FLOAT(POINT(i)); }

/* How much of a pixel lies inside all the sides, from 16 points of it. */
float part_inside(int points, int sides, int x, int y)
{
    int inside = 0;
    for (int k = 0; k < 16; k++) {
        float px = (float)(x) + ((float)(k & 3) + 0.5f) / 4.0f;
        float py = (float)(y) + ((float)(k >> 2) + 0.5f) / 4.0f;
        int in_all = 1;
        for (int i = 0; i < sides; i++)
            if (!(number(points + i * 12 + 9) * px + number(points + i * 12 + 10) * py + number(points + i * 12 + 11) >= 0.5f))
                in_all = 0;
        inside += in_all;
    }
    return (float)(inside) / 16.0f;
}

float between(float a, float b, float f) { return a + (b - a) * f; }

/* The pixel after one more polygon. */
Pair drawn(Pair on, int head, int x, int y)
{
    uint flags = HEAD(head + 2);
    int first_line = (int)(HEAD(head + 4));
    int last_line = (int)(HEAD(head + 5));
    if (y < first_line || y >= last_line)
        return on;
    uint attr = HEAD(head);
    uint param = HEAD(head + 1);
    int points = (int)(HEAD(head + 3));
    int count = (int)(flags & 15u);
    int sides = (int)(flags >> 4 & 15u);
    bool smooth = (flags & 256u) != 0u;
    bool mask = (flags & 512u) != 0u;
    float cx = (float)(x) + 0.5f;
    float cy = (float)(y) + 0.5f;
    float at = cy;
    int covered = 31;
    bool corner = false;
    if (smooth) {
        float part = 1.0f;
        for (int i = 0; i < sides; i++) {
            float nx = number(points + i * 12 + 9);
            float e = nx * cx + (number(points + i * 12 + 10) * cy + number(points + i * 12 + 11));
            if (e < 0.0f || (e <= 0.0f && abs(nx) <= 1e-6f))
                return on;
            if (e < 1.0f)
                part -= 1.0f - e;
        }
        corner = part <= 0.0f;
        if (corner)
            part = part_inside(points, sides, x, y);
        if (part <= 0.0f)
            return on;
        covered = (int)(part * 32.0f) - (part >= 1.0f ? 1 : 0);
        at = clamp(at, AS_FLOAT(HEAD(head + 6)), AS_FLOAT(HEAD(head + 7)));
    }
    /* Where the line enters the polygon and leaves it. */
    float xl = 1e9f;
    float xr = -1e9f;
    float fl = 0.0f;
    float fr = 0.0f;
    int el = -1;
    int er = -1;
    for (int k = 0; k < count; k++) {
        int a = points + k * 12;
        int b = points + (k + 1 == count ? 0 : k + 1) * 12;
        float ay = number(a + 1);
        float by = number(b + 1);
        if ((ay <= at) != (by <= at)) {
            float f = (at - ay) / (by - ay);
            float ax = number(a);
            float to = ax + (number(b) - ax) * f;
            if (to < xl) {
                xl = to;
                el = k;
                fl = f;
            }
            if (to > xr) {
                xr = to;
                er = k;
                fr = f;
            }
        }
    }
    if (el < 0 || er < 0)
        return on;
    if (!smooth) {
        int x0 = max((int)(xl + 0.5f), 0);
        int x1 = min((int)(xr + 0.5f), (int)(PARAM(0)));
        if (x < x0 || x >= x1)
            return on;
        if ((flags & 1024u) != 0u && x != x0 && x != x1 - 1 && y != first_line && y != last_line - 1)
            return on;
    }
    int la = points + el * 12;
    int lb = points + (el + 1 == count ? 0 : el + 1) * 12;
    int ra = points + er * 12;
    int rb = points + (er + 1 == count ? 0 : er + 1) * 12;
    float span = xr - xl;
    float inside = smooth ? 0.01f : 0.0f;
    float f = clamp(span > 0.0f ? (cx - xl) / span : 0.0f, inside, 1.0f - inside);
    float l1 = between(number(la + 3), number(lb + 3), fl);
    float r1 = between(number(ra + 3), number(rb + 3), fr);
    float iw = between(l1, r1, f);
    float deep = (flags & 2048u) != 0u
                     ? 4096.0f / iw
                     : between(between(number(la + 2), number(lb + 2), fl), between(number(ra + 2), number(rb + 2), fr), f);
    Rule u;
    u.id = (int)(attr >> 24 & 63u);
    u.mode = (int)(attr >> 4 & 3u);
    u.equal = (int)(attr >> 14 & 1u);
    u.update = (flags & 4096u) != 0u ? 1 : 0;
    u.blending = (int)(PARAM(4) >> 3 & 1u);
    u.limit = (PARAM(4) >> 2 & 1u) != 0u ? (int)(PARAM(5)) : 0;
    bool first = passes(u, deep, on.top.deep);
    bool second = on.cover < 31 && passes(u, deep, on.under.deep);
    if (mask) {
        if (!first)
            on.stencil |= 1;
        if (on.cover < 31 && !second)
            on.stencil |= 2;
        return on;
    }
    if ((!first && !second) || (u.mode == 3 && on.stencil == 0))
        return on;
    float wv = 1.0f / iw;
    float r = between(between(number(la + 4), number(lb + 4), fl), between(number(ra + 4), number(rb + 4), fr), f) * wv;
    float g = between(between(number(la + 5), number(lb + 5), fl), between(number(ra + 5), number(rb + 5), fr), f) * wv;
    float b = between(between(number(la + 6), number(lb + 6), fl), between(number(ra + 6), number(rb + 6), fr), f) * wv;
    float ls = between(number(la + 7), number(lb + 7), fl);
    float rs = between(number(ra + 7), number(rb + 7), fr);
    float lt = between(number(la + 8), number(lb + 8), fl);
    float rt = between(number(ra + 8), number(rb + 8), fr);
    float s = between(ls, rs, f) * wv;
    float t = between(lt, rt, f) * wv;
    bool close = false;
    if (PARAM(3) != 0u && span > 0.0f) {
        float stride = wv / span;
        close = abs(((rs - ls) - s * (r1 - l1)) * stride) < 1.0f && abs(((rt - lt) - t * (r1 - l1)) * stride) < 1.0f;
    }
    Shade made = shaded(attr, param, (int)(HEAD(head + 8)), r, g, b, s, t, close);
    if (made.alpha <= u.limit || (made.alpha < 31 && covered < 16))
        return on;
    if (corner && on.cover < 31) {
        if (covered * 4 >= 31 - on.cover && second)
            on.under = solid_of(u.id, made.color, deep);
        return on;
    }
    return laid(on, u, made.color, made.alpha, deep, covered);
}

/* A pixel of the frame: its colour, and its opacity in bits 24-28. */
uint draw_at(int x, int y)
{
    int tile = (y / (int)(PARAM(10)) * (int)(PARAM(11)) + x / (int)(PARAM(10))) * 2;
    int from = (int)(TILE(tile));
    int to = from + (int)(TILE(tile + 1));
    Pair on;
    on.top.color = PARAM(6);
    on.top.alpha = (int)(PARAM(7));
    on.top.deep = AS_FLOAT(PARAM(8));
    on.top.id = (int)(PARAM(9));
    on.top.trans = 0;
    on.under = on.top;
    on.cover = 31;
    on.stencil = 0;
    int volume = 0;
    LOOP for (int i = from; i < to; i++) {
        int head = (int)(TILE(i)) * 12;
        /* A shadow volume's mask begins with a clean stencil. */
        int its = (int)(HEAD(head + 9));
        if (its != volume) {
            volume = its;
            on.stencil = 0;
        }
        on = drawn(on, head, x, y);
    }
    if (on.cover == 31)
        return on.top.color | (uint)(on.top.alpha) << 24;
    uint c = (uint)(on.cover);
    if (on.under.alpha != 0)
        on.top.color = weighed(on.top.color, c + 1u, on.under.color, 31u - c);
    return on.top.color | ((uint)(on.top.alpha) * (c + 1u) + (uint)(on.under.alpha) * (31u - c)) >> 5 << 24;
}
)
