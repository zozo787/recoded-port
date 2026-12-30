/*
 * A new version, the part that is the same on every system: see update.h.
 */
#include "update.h"

#include "journal.h"
#include "runtime_native.h"

#include <ctype.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* --- What GitHub answers ------------------------------------------------------------ */

static const char *blank(const char *s)
{
    return s + strspn(s, " \t\r\n");
}

/* s is at a string: gives what comes after it, 0 when it has no end. The names and
   addresses looked for here have no escapes: one that has is cut there. */
static const char *read_string(const char *s, char *out, size_t size)
{
    size_t n = 0;
    int plain = 1;
    for (s++; *s && *s != '"'; s++) {
        if (*s == '\\') {
            plain = 0;
            if (!*++s)
                return 0;
        }
        if (plain && n + 1 < size)
            out[n++] = *s;
    }
    if (size)
        out[n] = 0;
    return *s ? s + 1 : 0;
}

static const char *skip_value(const char *s)
{
    int depth = 0;
    do {
        s = blank(s);
        if (*s == '"') {
            if (!(s = read_string(s, 0, 0)))
                return 0;
        } else if (*s == '{' || *s == '[') {
            depth++, s++;
        } else if (*s == '}' || *s == ']') {
            depth--, s++;
        } else if ((*s == ',' || *s == ':') && depth) {
            s++;
        } else {
            size_t n = strcspn(s, ",:{}[]\" \t\r\n");
            if (!n)
                return 0;
            s += n;
        }
    } while (depth > 0);
    return depth ? 0 : s;
}

/* The next member of an object: s is after its "{" or after the last value.
   Gives the value's place, 0 at the end. */
static const char *next_member(const char *s, char *name, size_t size)
{
    s = blank(s);
    if (*s == ',')
        s = blank(s + 1);
    if (*s != '"' || !(s = read_string(s, name, size)))
        return 0;
    s = blank(s);
    return *s == ':' ? blank(s + 1) : 0;
}

static int read_digest(const char *text, unsigned char out[32])
{
    if (strncmp(text, "sha256:", 7) || strlen(text) != 7 + 64 || strspn(text + 7, "0123456789abcdef") != 64)
        return 0;
    for (int i = 0; i < 64; i++) {
        char c = text[7 + i];
        int four = c <= '9' ? c - '0' : c - 'a' + 10;
        out[i / 2] = (unsigned char)(i & 1 ? out[i / 2] | four : four << 4);
    }
    return 1;
}

static int is_version(const char *s)
{
    return *s >= '0' && *s <= '9' && strspn(s, "0123456789.") == strlen(s);
}

int update_read(const char *news, const char *ending, Update *out)
{
    static const char from[] = "https://github.com/zozo787/recoded-port/releases/download/";
    char name[40], text[300];
    int has_version = 0, has_package = 0;
    memset(out, 0, sizeof *out);
    const char *s = blank(news);
    if (*s != '{')
        return 0;
    for (s = next_member(s + 1, name, sizeof name); s; s = next_member(s, name, sizeof name)) {
        if (!strcmp(name, "tag_name") && *s == '"') {
            if (!read_string(s, text, sizeof text))
                return 0;
            has_version = *text == 'v' && strlen(text) < sizeof out->version && is_version(text + 1);
            if (has_version)
                strcpy(out->version, text + 1);
        } else if (!strcmp(name, "assets") && *s == '[') {
            for (const char *a = blank(s + 1); *a == '{'; a = blank(a)) {
                char file[100] = "", address[sizeof out->address] = "", digest[80] = "";
                long size = 0;
                for (const char *m = next_member(a + 1, name, sizeof name); m; m = next_member(m, name, sizeof name)) {
                    if (*m == '"' && !strcmp(name, "name"))
                        read_string(m, file, sizeof file);
                    else if (*m == '"' && !strcmp(name, "browser_download_url"))
                        read_string(m, address, sizeof address);
                    else if (*m == '"' && !strcmp(name, "digest"))
                        read_string(m, digest, sizeof digest);
                    else if (!strcmp(name, "size"))
                        size = strtol(m, 0, 10);
                    if (!(m = skip_value(m)))
                        return 0;
                }
                size_t n = strlen(file), e = strlen(ending);
                if (n > e && !strcmp(file + n - e, ending) && !strncmp(address, from, sizeof from - 1) && size > 0
                    && size < 200000000 && read_digest(digest, out->digest)) {
                    strcpy(out->address, address);
                    out->size = size;
                    has_package = 1;
                }
                if (!(a = skip_value(a)))
                    return 0;
                a = blank(a);
                if (*a == ',')
                    a++;
            }
        }
        if (!(s = skip_value(s)))
            return 0;
    }
    return has_version && has_package;
}

int update_read_page(const char *address, char version[16])
{
    static const char from[] = "https://github.com/zozo787/recoded-port/releases/tag/v";
    const char *is = address + sizeof from - 1;
    if (strncmp(address, from, sizeof from - 1) || strlen(is) > 15 || !is_version(is))
        return 0;
    strcpy(version, is);
    return 1;
}

/* What comes after "name:" at the start of a line; its letters' size does not matter. */
static const char *head_is(const char *line, const char *name)
{
    for (; *name; name++, line++)
        if (tolower((unsigned char)*line) != *name)
            return 0;
    return *line == ':' ? line + 1 + strspn(line + 1, " \t") : 0;
}

static void keep_head(const char *is, char *out, size_t size)
{
    size_t n = strcspn(is, "\r\n");
    snprintf(out, size, "%.*s", n < size ? (int)n : 0, is); /* cut, it would be another one */
}

void update_heads(const char *heads, Answer *out)
{
    memset(out, 0, sizeof *out);
    for (const char *s = heads, *is; *s; s += strcspn(s, "\n"), s += *s != 0) {
        if (!strncmp(s, "HTTP/", 5)) { /* another answer */
            memset(out, 0, sizeof *out);
            out->code = atoi(s + strcspn(s, " \r\n"));
        } else if ((is = head_is(s, "location")) != 0) {
            keep_head(is, out->to, sizeof out->to);
        } else if ((is = head_is(s, "x-ratelimit-limit")) != 0) {
            keep_head(is, out->limit, sizeof out->limit);
        } else if ((is = head_is(s, "x-ratelimit-remaining")) != 0) {
            keep_head(is, out->left, sizeof out->left);
        } else if ((is = head_is(s, "x-ratelimit-reset")) != 0) {
            out->again = strtoll(is, 0, 10);
        }
    }
}

/* Why it refuses, in GitHub's words, but not the player's Internet address, which it
   writes there: the log is there to be sent. */
static void read_refusal(const char *news, char *out, size_t size)
{
    char name[40], text[160] = "";
    size_t n = 0;
    const char *s = blank(news);
    *out = 0;
    if (*s != '{')
        return;
    for (s = next_member(s + 1, name, sizeof name); s; s = next_member(s, name, sizeof name)) {
        if (!strcmp(name, "message") && *s == '"')
            read_string(s, text, sizeof text);
        if (!(s = skip_value(s)))
            break;
    }
    for (s = text; *s;) {
        size_t word = strcspn(s, " "), marks = 0;
        for (size_t i = 0; i < word; i++)
            marks += s[i] == '.' || s[i] == ':';
        int is_address = marks > 1 && word > 3 && strspn(s, "0123456789abcdefABCDEF.:[]()") >= word - 1;
        n += (size_t)snprintf(out + n, size - n, "%.*s%s", is_address ? 3 : (int)word, is_address ? "..." : s, s[word] ? " " : "");
        if (n >= size)
            return;
        s += word + (s[word] != 0);
    }
}

static void note_answer(const Answer *is, const char *news)
{
    char limit[120] = "", again[60] = "", why[200] = "";
    if (is->again)
        snprintf(again, sizeof again, ", all again in %lld s", is->again - (long long)time(0));
    if (*is->left)
        snprintf(limit, sizeof limit, " (requests left: %s of %s%s)", is->left, is->limit, again);
    if (is->code != 200)
        read_refusal(news, why, sizeof why);
    journal_note(is->code ? "GitHub's API answered %d%s%s%s" : "GitHub's API: no answer", is->code, limit, *why ? ": " : "", why);
}

int update_search(const char *path, Ask ask, Update *out)
{
    static char news[400000];
    size_t n = 0;
    Answer is;
    ask(UPDATE_NEWS, path, sizeof news - 1, 1, &is);
    FILE *f = khn_fopen(path, "rb");
    if (f) {
        n = fread(news, 1, sizeof news - 1, f);
        fclose(f);
    }
    news[n] = 0;
    khn_put_in_place(path, 0);
    note_answer(&is, news);
    if (is.code == 200 && update_read(news, update_ending, out))
        return UPDATE_PACKAGE;
    if (is.code == 200)
        journal_note("its answer has no package for this system");
    memset(out, 0, sizeof *out); /* nothing of what was not understood */
    ask(UPDATE_PAGE, path, sizeof news - 1, 0, &is);
    khn_put_in_place(path, 0);
    int found = is.code >= 300 && is.code < 400 && update_read_page(is.to, out->version);
    journal_note(is.code ? "GitHub's page answered %d: %s%s" : "GitHub's page: no answer", is.code, found ? "version " : "no version in it", out->version);
    return found ? UPDATE_VERSION : UPDATE_NOT_KNOWN;
}

int update_is_newer(const char *version, const char *than)
{
    while (*version || *than) {
        char *after, *after_than;
        long a = strtol(version, &after, 10), b = strtol(than, &after_than, 10);
        if (a != b)
            return a > b;
        if ((*after && *after != '.') || (*after_than && *after_than != '.')) /* not a version */
            return 0;
        version = *after ? after + 1 : after;
        than = *after_than ? after_than + 1 : after_than;
    }
    return 0;
}

/* --- Its package: SHA-256 (FIPS 180-4) ----------------------------------------------- */

static uint32_t turn(uint32_t x, int n)
{
    return x >> n | x << (32 - n);
}

static void sha256_block(uint32_t h[8], const unsigned char *p)
{
    static const uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
        0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
        0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
        0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
        0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
        0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t w[64], v[8];
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (int i = 16; i < 64; i++)
        w[i] = w[i - 16] + (turn(w[i - 15], 7) ^ turn(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7]
             + (turn(w[i - 2], 17) ^ turn(w[i - 2], 19) ^ w[i - 2] >> 10);
    memcpy(v, h, sizeof v);
    for (int i = 0; i < 64; i++) {
        uint32_t a = v[7] + (turn(v[4], 6) ^ turn(v[4], 11) ^ turn(v[4], 25)) + (v[4] & v[5] ^ ~v[4] & v[6]) + k[i] + w[i];
        uint32_t b = (turn(v[0], 2) ^ turn(v[0], 13) ^ turn(v[0], 22)) + (v[0] & v[1] ^ v[0] & v[2] ^ v[1] & v[2]);
        memmove(v + 1, v, 7 * sizeof v[0]);
        v[4] += a;
        v[0] = a + b;
    }
    for (int i = 0; i < 8; i++)
        h[i] += v[i];
}

int update_is_whole(const char *path, const Update *update)
{
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    unsigned char block[128];
    uint64_t size = 0;
    size_t n;
    FILE *f = khn_fopen(path, "rb");
    if (!f)
        return 0;
    while ((n = fread(block, 1, 64, f)) == 64) {
        sha256_block(h, block);
        size += 64;
    }
    int failed = ferror(f);
    fclose(f);
    size += n;
    memset(block + n, 0, sizeof block - n); /* a 1, zeros and the length in bits */
    block[n] = 0x80;
    int end = n < 56 ? 64 : 128;
    for (int i = 0; i < 8; i++)
        block[end - 1 - i] = (unsigned char)(size * 8 >> i * 8);
    for (int at = 0; at < end; at += 64)
        sha256_block(h, block + at);
    for (int i = 0; i < 32; i++)
        failed |= update->digest[i] != (unsigned char)(h[i / 4] >> (24 - i % 4 * 8));
    return !failed && size == (uint64_t)update->size;
}

/* --- A zip: the "deflate" format (RFC 1951) ------------------------------------------- */

typedef struct {
    const unsigned char *in, *end;
    unsigned char *out;
    size_t at, size; /* of what comes out: its size is known */
    uint32_t held;   /* bits read and not used yet */
    int count, wrong;
} Inflate;

static unsigned bits(Inflate *z, int n)
{
    while (z->count < n) {
        if (z->in == z->end) {
            z->wrong = 1;
            return 0;
        }
        z->held |= (uint32_t)*z->in++ << z->count;
        z->count += 8;
    }
    unsigned is = z->held & ((1u << n) - 1);
    z->held >>= n;
    z->count -= n;
    return is;
}

typedef struct {
    unsigned short count[16], symbol[288]; /* how many codes of each length; the symbols in the order of their codes */
} Codes;

static int make_codes(Codes *c, const unsigned char *lengths, int n) /* 0 when there are too many */
{
    int place[16] = {0}, left = 1;
    memset(c->count, 0, sizeof c->count);
    for (int i = 0; i < n; i++)
        c->count[lengths[i]]++;
    c->count[0] = 0;
    for (int i = 1; i < 16; i++) {
        left = left * 2 - c->count[i];
        if (left < 0)
            return 0;
        place[i] = i > 1 ? place[i - 1] + c->count[i - 1] : 0;
    }
    for (int i = 0; i < n; i++)
        if (lengths[i])
            c->symbol[place[lengths[i]]++] = (unsigned short)i;
    return 1;
}

static int symbol(Inflate *z, const Codes *c)
{
    int code = 0, first = 0, at = 0;
    for (int i = 1; i < 16 && !z->wrong; i++) {
        code |= (int)bits(z, 1);
        if (code - first < c->count[i])
            return c->symbol[at + code - first];
        at += c->count[i];
        first = (first + c->count[i]) * 2;
        code *= 2;
    }
    z->wrong = 1;
    return 0;
}

static void read_codes(Inflate *z, Codes *text, Codes *far)
{
    static const unsigned char order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    unsigned char lengths[320] = {0};
    int texts = (int)bits(z, 5) + 257, fars = (int)bits(z, 5) + 1, n = (int)bits(z, 4) + 4, at = 0;
    for (int i = 0; i < n; i++)
        lengths[order[i]] = (unsigned char)bits(z, 3);
    if (texts > 286 || fars > 30 || !make_codes(text, lengths, 19)) {
        z->wrong = 1;
        return;
    }
    memset(lengths, 0, sizeof lengths);
    while (at < texts + fars && !z->wrong) {
        int is = symbol(z, text), times = 1, length = is;
        if (is == 16) {
            if (!at) {
                z->wrong = 1;
                return;
            }
            length = lengths[at - 1];
            times = 3 + (int)bits(z, 2);
        } else if (is > 16) {
            length = 0;
            times = is == 17 ? 3 + (int)bits(z, 3) : 11 + (int)bits(z, 7);
        }
        if (at + times > texts + fars) {
            z->wrong = 1;
            return;
        }
        while (times--)
            lengths[at++] = (unsigned char)length;
    }
    if (!make_codes(text, lengths, texts) || !make_codes(far, lengths + texts, fars))
        z->wrong = 1;
}

static void usual_codes(Codes *text, Codes *far)
{
    unsigned char lengths[288];
    for (int i = 0; i < 288; i++)
        lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
    make_codes(text, lengths, 288);
    memset(lengths, 5, 30);
    make_codes(far, lengths, 30);
}

static int inflate(Inflate *z)
{
    static const unsigned short long_from[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const unsigned char long_bits[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const unsigned short far_from[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073,
                                                4097, 6145, 8193, 12289, 16385, 24577};
    Codes text, far;
    int last = 0;
    while (!last && !z->wrong) {
        last = (int)bits(z, 1);
        int kind = (int)bits(z, 2);
        if (kind == 0) { /* as it is */
            z->held = 0, z->count = 0;
            unsigned n = bits(z, 16), not_n = bits(z, 16);
            if (z->wrong || (n ^ not_n) != 0xFFFF || (size_t)(z->end - z->in) < n || z->size - z->at < n)
                return 0;
            memcpy(z->out + z->at, z->in, n);
            z->in += n, z->at += n;
            continue;
        }
        if (kind == 3)
            return 0;
        if (kind == 2)
            read_codes(z, &text, &far);
        else
            usual_codes(&text, &far);
        while (!z->wrong) {
            int is = symbol(z, &text);
            if (z->wrong || is == 256)
                break;
            if (is < 256) {
                if (z->at == z->size)
                    return 0;
                z->out[z->at++] = (unsigned char)is;
                continue;
            }
            if (is > 285)
                return 0;
            size_t n = long_from[is - 257] + bits(z, long_bits[is - 257]);
            int f = symbol(z, &far);
            if (f > 29)
                return 0;
            size_t back = far_from[f] + bits(z, f < 4 ? 0 : f / 2 - 1);
            if (z->wrong || back > z->at || z->size - z->at < n)
                return 0;
            for (; n; n--, z->at++)
                z->out[z->at] = z->out[z->at - back];
        }
    }
    return !z->wrong && z->at == z->size;
}

static uint32_t crc_of(const unsigned char *p, size_t n)
{
    uint32_t crc = 0xFFFFFFFFu;
    while (n--) {
        crc ^= *p++;
        for (int bit = 0; bit < 8; bit++)
            crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320u : 0);
    }
    return ~crc;
}

static uint32_t word(const unsigned char *p, int bytes)
{
    uint32_t is = 0;
    while (bytes--)
        is = is << 8 | p[bytes];
    return is;
}

static int unzip(const unsigned char *zip, size_t size, int (*take)(void *, const char *, const void *, size_t), void *user)
{
    size_t end = size;
    if (size < 22)
        return 0;
    for (end = size - 22; word(zip + end, 4) != 0x06054b50; end--) /* its table's place is at the end, before a comment */
        if (!end || size - end > 66000)
            return 0;
    size_t at = word(zip + end + 16, 4);
    for (unsigned i = word(zip + end + 10, 2); i; i--) {
        if (at > end || end - at < 46 || word(zip + at, 4) != 0x02014b50)
            return 0;
        const unsigned char *e = zip + at;
        size_t packed = word(e + 20, 4), whole = word(e + 24, 4), name_size = word(e + 28, 2), from = word(e + 42, 4);
        unsigned how = word(e + 10, 2);
        char name[260];
        if (end - at < 46 + name_size || name_size >= sizeof name || whole > 200000000 || from > size || size - from < 30)
            return 0;
        memcpy(name, e + 46, name_size);
        name[name_size] = 0;
        at += 46 + name_size + word(e + 30, 2) + word(e + 32, 2);
        from += 30 + word(zip + from + 26, 2) + word(zip + from + 28, 2);
        if (from > size || size - from < packed || (how != 8 && (how || packed != whole)))
            return 0;
        unsigned char *data = malloc(whole + 1);
        if (!data)
            return 0;
        Inflate z = {.in = zip + from, .end = zip + from + packed, .out = data, .size = whole};
        int right = how ? inflate(&z) : (memcpy(data, zip + from, whole), 1);
        right = right && crc_of(data, whole) == word(e + 16, 4) && take(user, name, data, whole);
        free(data);
        if (!right)
            return 0;
    }
    return 1;
}

int update_unzip(const char *path, int (*take)(void *, const char *, const void *, size_t), void *user)
{
    FILE *f = khn_fopen(path, "rb");
    unsigned char *zip = 0;
    long size = 0;
    int right = 0;
    if (f && !fseek(f, 0, SEEK_END) && (size = ftell(f)) > 0 && size < 200000000 && !fseek(f, 0, SEEK_SET) && (zip = malloc((size_t)size)))
        right = fread(zip, 1, (size_t)size, f) == (size_t)size && unzip(zip, (size_t)size, take, user);
    free(zip);
    if (f)
        fclose(f);
    return right;
}
