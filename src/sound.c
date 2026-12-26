/*
 * The ARM7 sound driver: what the ARM9 sound library talks to, and the
 * sound it makes.
 *
 * The ARM9 sends the address of a list of commands (SNDCommand: next, id,
 * four arguments) on the SOUND FIFO tag. The driver carries them out at once
 * and counts the list as done in the shared work area (finishCommandTag),
 * which the library polls.
 *
 * Time is the DS clock (kh_cycles), so KH_FAST and real time give the same
 * sound. The driver works in frames of 64 * 2728 bus cycles (about 5.2 ms),
 * as on the ARM7: each frame steps the sequence players by their tempo,
 * moves envelopes, modulation and sweeps, and rewrites the shared work
 * (player and channel status, tick counters). Between frames the sixteen
 * channels are mixed at 32768 Hz.
 *
 * - Channels behave as the hardware does: PCM8, PCM16, IMA-ADPCM (state kept
 *   at the loop start), PSG squares on channels 8-13 and noise on 14-15;
 *   loop or one-shot; rate 16756991 / timer; volume, data shift, pan. No
 *   interpolation, as on the DS.
 * - The ARM9 drives locked channels itself (the stream player:
 *   SETUP_CHANNEL_PCM, START_TIMER, volume and pan), and the eight alarms
 *   with which it refills stream buffers: each fires after its first delay
 *   and then every period, answered on the SOUND tag as alarmNo | id << 8.
 * - The sequence players read SSEQ data with the bank (SBNK) and wave
 *   archives (SWAR) the ARM9 linked to it: notes with their instrument
 *   (PCM, PSG, noise, drum sets, key splits), rests, tracks, jumps, calls,
 *   loops, the random, variable and conditional prefixes, variables, pan,
 *   volume, transposition, pitch bend, tie, portamento, sweep, modulation,
 *   ADSR envelopes, priorities, tempo. Volumes are in tenths of a decibel,
 *   with the library's square law for velocities and volume levels.
 *
 * Output: KH_AUDIO_WAV=file writes a 16-bit stereo WAV at 32768 Hz;
 * KH_AUDIO_CMD="command" pipes the same samples to a player, for example
 * `aplay -q -f S16_LE -c 2 -r 32768`. KH_TRACE=sound lists the commands,
 * KH_TRACE=seq the players that start and stop, KH_TRACE=note each note.
 */
#include "host.h"

enum {
    CMD_START_SEQ, CMD_STOP_SEQ, CMD_PREPARE_SEQ, CMD_START_PREPARED_SEQ, CMD_PAUSE_SEQ,
    CMD_SKIP_SEQ, CMD_PLAYER_PARAM, CMD_TRACK_PARAM, CMD_MUTE_TRACK, CMD_ALLOCATABLE_CHANNEL,
    CMD_PLAYER_LOCAL_VAR, CMD_PLAYER_GLOBAL_VAR, CMD_START_TIMER, CMD_STOP_TIMER,
    CMD_SETUP_CHANNEL_PCM, CMD_SETUP_CHANNEL_PSG, CMD_SETUP_CHANNEL_NOISE, CMD_SETUP_CAPTURE,
    CMD_SETUP_ALARM, CMD_CHANNEL_TIMER, CMD_CHANNEL_VOLUME, CMD_CHANNEL_PAN, CMD_SURROUND_DECAY,
    CMD_MASTER_VOLUME, CMD_MASTER_PAN, CMD_OUTPUT_SELECTOR, CMD_LOCK_CHANNEL, CMD_UNLOCK_CHANNEL,
    CMD_STOP_UNLOCKED_CHANNEL, CMD_SHARED_WORK, CMD_INVALIDATE_SEQ, CMD_INVALIDATE_BANK,
    CMD_INVALIDATE_WAVE,
};

typedef struct Command {
    kh_u32 next;
    kh_u32 id;
    kh_u32 arg[4];
} Command;

/* SNDSharedWork */
typedef struct {
    volatile kh_u32 finishCommandTag;
    volatile kh_u32 playerStatus;
    volatile kh_u16 channelStatus;
    volatile kh_u16 captureStatus;
    volatile kh_u32 padding[5];
    struct {
        volatile kh_s16 variable[16];
        volatile kh_u32 tickCounter;
    } player[16];
    volatile kh_s16 globalVariable[16];
} SharedWork;

#define BUS_HZ 33513982ull
#define FRAME_CYCLES (64ull * 2728) /* one driver frame, about 5.2 ms */
#define ALARM_UNIT 64ull            /* alarm times count 64 bus cycles */
#define OUT_HZ 32768ull
#define CHANNEL_CLOCK 16756991ull   /* sample rate = CHANNEL_CLOCK / timer */
#define PSG_TIMER 8006              /* PSG and noise timer at the original key */
#define DB_MIN (-723)
#define ENV_MIN (DB_MIN * 128)

/* ------------------------------------------------------------------ */
/* Arithmetic for the tables (no C library here) */

#define LN2 0.69314718055994530942
#define LN10 2.30258509299404568402
#define PI 3.14159265358979323846

static double f_exp(double x)
{
    int halvings = 0;
    while (x > 0.25 || x < -0.25) {
        x *= 0.5;
        halvings++;
    }
    double term = 1, sum = 1;
    for (int i = 1; i < 16; i++) {
        term *= x / i;
        sum += term;
    }
    while (halvings--)
        sum *= sum;
    return sum;
}

static double f_ln(double x)
{
    int k = 0;
    while (x >= 2) {
        x *= 0.5;
        k++;
    }
    while (x < 1) {
        x *= 2;
        k--;
    }
    double z = (x - 1) / (x + 1), z2 = z * z, term = z, sum = 0;
    for (int i = 1; i < 40; i += 2) {
        sum += term / i;
        term *= z2;
    }
    return 2 * sum + k * LN2;
}

static double f_sin(double x) /* x in [-pi, pi] */
{
    double term = x, sum = x;
    for (int i = 1; i < 12; i++) {
        term *= -x * x / ((2 * i) * (2 * i + 1));
        sum += term;
    }
    return sum;
}

static int round_int(double x)
{
    return x < 0 ? -(int)(-x + 0.5) : (int)(x + 0.5);
}

static kh_s16 db_square[128];      /* 20 log10((v / 127)^2), tenths of a dB */
static kh_u16 db_amp[-DB_MIN + 1]; /* gain from -72.3 dB to 0 dB (127/128) */
static kh_s8 sine[128];
static int tables_ready;

static void make_tables(void)
{
    db_square[0] = DB_MIN;
    for (int v = 1; v < 128; v++) {
        int db = round_int(400.0 * f_ln(v / 127.0) / LN10);
        db_square[v] = (kh_s16)(db < DB_MIN ? DB_MIN : db);
    }
    for (int i = 0; i <= -DB_MIN; i++)
        db_amp[i] = (kh_u16)round_int(32512.0 * f_exp((i + DB_MIN) * LN10 / 200.0));
    for (int i = 0; i < 128; i++) {
        double a = 2 * PI * i / 128;
        if (a > PI)
            a -= 2 * PI;
        sine[i] = (kh_s8)round_int(127 * f_sin(a));
    }
    tables_ready = 1;
}

/* The timer for a pitch in 1/64 semitones above the original key. */
static kh_u32 pitch_timer(kh_u32 base, int pitch)
{
    double t = base * f_exp(-pitch * (LN2 / 768.0));
    if (t < 16)
        return 16;
    if (t > 0xFFFF)
        return 0xFFFF;
    return (kh_u32)(int)t;
}

static kh_u32 random_state = 0x12345678;
static int random_u16(void)
{
    random_state = random_state * 1664525u + 1013904223u;
    return (int)(random_state >> 16);
}

/* ------------------------------------------------------------------ */
/* Memory: sound data lives in main RAM. Every address the ARM9 passes is
   checked, so a stale pointer gives silence instead of a fault. */

static kh_u32 norm(kh_u32 a)
{
    return a ? kh_ds_address(kh_ptr(a)) : 0;
}

static const kh_u8 *mem(kh_u32 a, kh_u32 len)
{
    if (!a)
        return 0;
    kh_u32 offset = norm(a) - 0x02000000u;
    if (offset >= 0x00400000u || 0x00400000u - offset < len)
        return 0;
    return (const kh_u8 *)kh_ds_space + offset;
}

static int rd8(kh_u32 a)
{
    const kh_u8 *p = mem(a, 1);
    return p ? *p : -1;
}

static kh_u32 rd16(kh_u32 a)
{
    const kh_u8 *p = mem(a, 2);
    return p ? (kh_u32)(p[0] | p[1] << 8) : 0;
}

static kh_u32 rd32(kh_u32 a)
{
    const kh_u8 *p = mem(a, 4);
    return p ? (kh_u32)p[0] | (kh_u32)p[1] << 8 | (kh_u32)p[2] << 16 | (kh_u32)p[3] << 24 : 0;
}

/* ------------------------------------------------------------------ */
/* State */

enum { F_PCM8, F_PCM16, F_ADPCM, F_PSG, F_NOISE };
enum { ENV_ATTACK, ENV_DECAY, ENV_SUSTAIN, ENV_RELEASE };

typedef struct Track Track;

typedef struct {
    /* the hardware channel */
    int running;
    int format;
    const kh_u8 *data;
    kh_u32 data_addr;       /* DS address, for INVALIDATE_WAVE */
    kh_u32 loop_start, end; /* in samples */
    int repeat;             /* 0 manual, 1 loop, 2 one-shot */
    kh_u32 timer;
    int amp;                /* gain, 32768 = 1 */
    int pan;                /* 0 left .. 127 right */
    int duty;
    kh_u64 pos, step;       /* 32.32 sample position, and its step per output sample */
    int decoded;            /* ADPCM and noise: index of the sample in `value` */
    int value, index, loop_value, loop_index;
    kh_u32 lfsr;
    /* set by the ARM9 for a channel it drives itself */
    int volume, shift;
    /* a note of a sequence */
    int note;
    Track *track;
    int player;
    int prio;
    int key, original_key, velocity, init_pan;
    int length; /* ticks left, -1 for no end */
    int env, env_phase, attack, decay, sustain, release;
    kh_u32 base_timer;
    int sweep_pitch, sweep_length, sweep_counter, auto_sweep;
    int mod_target, mod_speed, mod_depth, mod_range, mod_delay, lfo_delay, lfo_counter;
    int user_vol, user_pitch, user_pan;
} Channel;

struct Track {
    int allocated, active;
    kh_u32 base, cur;
    kh_u32 stack[3];
    int loops[3];
    int depth;
    int wait;
    int note_wait, note_finish_wait, tie, porta, cmp, mute, bad;
    int pan_range, program;
    int volume, volume2, pitch_bend, bend_range, pan, ext_pan, ext_fader, ext_pitch;
    int attack, decay, sustain, release, prio, transpose, porta_key, porta_time, sweep_pitch;
    int mod_target, mod_speed, mod_depth, mod_range, mod_delay;
    int channel_mask;
};

typedef struct {
    int active, prepared, paused;
    int prio, volume, ext_fader, tempo, tempo_ratio, tempo_counter;
    kh_u32 seq, bank; /* DS addresses */
    Track tracks[16];
} Player;

static SharedWork *shared;
static Channel channels[16];
static Player players[16];
static kh_u32 locked;
static int master_volume = 127;
static kh_s16 local_vars[16][16], global_vars[16];

static struct {
    kh_u32 delay, period; /* alarm units */
    kh_u8 id;
    int armed;
    kh_u64 next; /* bus cycle */
} alarms[8];

static int started;
static kh_u64 origin;  /* bus cycle of the first update */
static kh_u64 frames;  /* driver frames done */
static kh_u64 samples; /* output samples mixed */
static void (*reply_to)(int tag, kh_u32 data, int err);

/* ------------------------------------------------------------------ */
/* Output */

#define OUT_FRAMES 2048
static kh_s16 out_buf[OUT_FRAMES * 2];
static int out_len;
static int wav_fd = -1, pipe_fd = -1;
static kh_u32 wav_bytes;

static void put32(kh_u8 *p, kh_u32 v)
{
    p[0] = (kh_u8)v;
    p[1] = (kh_u8)(v >> 8);
    p[2] = (kh_u8)(v >> 16);
    p[3] = (kh_u8)(v >> 24);
}

/* Rewritten at each flush, so the file is whole whenever the game stops. */
static void wav_header(void)
{
    static const kh_u8 tmpl[44] = {
        'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0,
        1, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4, 0, 16, 0, 'd', 'a', 't', 'a', 0, 0, 0, 0,
    };
    kh_u8 h[44];
    kh_memcpy(h, tmpl, 44);
    put32(h + 4, 36 + wav_bytes);
    put32(h + 24, (kh_u32)OUT_HZ);
    put32(h + 28, (kh_u32)OUT_HZ * 4);
    put32(h + 40, wav_bytes);
    kh_file_write(wav_fd, 0, h, 44);
}

static void output_init(void)
{
    const char *path = kh_getenv("KH_AUDIO_WAV");
    if (path && *path) {
        wav_fd = kh_file_open(path, 1);
        if (wav_fd < 0)
            kh_log("[sound] cannot write %s\n", path);
        else {
            kh_file_truncate(wav_fd, 0);
            wav_header();
        }
    }
    const char *cmd = kh_getenv("KH_AUDIO_CMD");
    if (cmd && *cmd) {
        pipe_fd = kh_spawn_writer(cmd);
        if (pipe_fd < 0)
            kh_log("[sound] cannot start %s\n", cmd);
    }
}

/* A copy of the program (checkpoint.c) writes its sound from there on, to its
   own KH_AUDIO_WAV or KH_AUDIO_CMD. */
void kh_sound_reset(void)
{
    if (wav_fd >= 0)
        kh_file_close(wav_fd);
    if (pipe_fd >= 0)
        kh_file_close(pipe_fd);
    wav_fd = pipe_fd = -1;
    wav_bytes = 0;
    out_len = 0;
    output_init();
}

static void flush(void)
{
    kh_u32 bytes = (kh_u32)out_len * 4;
    out_len = 0;
    if (!bytes)
        return;
    if (wav_fd >= 0 && kh_file_write(wav_fd, 44 + (kh_u64)wav_bytes, out_buf, bytes) == 0) {
        wav_bytes += bytes;
        wav_header();
    }
    if (pipe_fd >= 0 && kh_stream_write(pipe_fd, out_buf, bytes) < 0) {
        kh_log("[sound] the audio player went away\n");
        kh_file_close(pipe_fd);
        pipe_fd = -1;
    }
}

/* ------------------------------------------------------------------ */
/* Channels */

static const kh_s8 adpcm_index_step[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
static const kh_u16 adpcm_steps[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66,
    73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408,
    449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
    2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630,
    9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794,
    32767,
};

static void set_timer(Channel *c, kh_u32 timer)
{
    c->timer = timer;
    c->step = timer ? (CHANNEL_CLOCK << 32) / ((kh_u64)timer * OUT_HZ) : 0;
}

static void hw_stop(Channel *c)
{
    c->running = 0;
}

/* Start the hardware channel from its set-up. */
static void hw_start(Channel *c)
{
    c->pos = 0;
    c->decoded = -1;
    c->lfsr = 0x7FFF;
    c->value = 0;
    if (c->format == F_ADPCM && c->data) {
        c->value = (kh_s16)(c->data[0] | c->data[1] << 8);
        c->index = c->data[2] > 88 ? 88 : c->data[2];
        c->loop_value = c->value;
        c->loop_index = c->index;
    }
    c->running = c->format >= F_PSG || c->data;
}

/* The channel's data, from the loop start and loop length in words (the
   ADPCM header word counts in the loop start, as on the hardware). */
static void hw_data(Channel *c, int format, kh_u32 addr, kh_u32 loop_words, kh_u32 len_words, int repeat)
{
    kh_u32 bytes = (loop_words + len_words) * 4;
    c->format = format;
    c->repeat = repeat;
    c->data_addr = norm(addr);
    c->data = format < F_PSG ? mem(addr, bytes) : 0;
    switch (format) {
    case F_PCM8:
        c->loop_start = loop_words * 4;
        c->end = bytes;
        break;
    case F_PCM16:
        c->loop_start = loop_words * 2;
        c->end = bytes / 2;
        break;
    case F_ADPCM:
        c->loop_start = loop_words ? (loop_words * 4 - 4) * 2 : 0;
        c->end = bytes > 4 ? (bytes - 4) * 2 : 0;
        break;
    default:
        c->loop_start = 0;
        c->end = 0xFFFFFFFFu;
        break;
    }
}

static int sample_at(Channel *c, kh_u32 i)
{
    switch (c->format) {
    case F_PCM8:
        return (kh_s8)c->data[i] << 8;
    case F_PCM16:
        return (kh_s16)(c->data[i * 2] | c->data[i * 2 + 1] << 8);
    case F_ADPCM:
        while (c->decoded < (int)i) {
            int n = c->decoded + 1;
            if ((kh_u32)n == c->loop_start) {
                c->loop_value = c->value;
                c->loop_index = c->index;
            }
            int nibble = c->data[4 + n / 2] >> ((n & 1) * 4) & 15;
            int s = adpcm_steps[c->index];
            int diff = s >> 3;
            if (nibble & 1)
                diff += s >> 2;
            if (nibble & 2)
                diff += s >> 1;
            if (nibble & 4)
                diff += s;
            c->value += nibble & 8 ? -diff : diff;
            if (c->value > 0x7FFF)
                c->value = 0x7FFF;
            if (c->value < -0x7FFF)
                c->value = -0x7FFF;
            c->index += adpcm_index_step[nibble & 7];
            if (c->index < 0)
                c->index = 0;
            if (c->index > 88)
                c->index = 88;
            c->decoded = n;
        }
        return c->value;
    case F_PSG:
        return c->duty < 7 && (int)(i & 7) <= c->duty ? 0x7FFF : -0x7FFF;
    default: /* noise: one shift of the 15-bit register per step */
        while (c->decoded < (int)i) {
            if (c->lfsr & 1) {
                c->lfsr = (c->lfsr >> 1) ^ 0x6000;
                c->value = -0x7FFF;
            } else {
                c->lfsr >>= 1;
                c->value = 0x7FFF;
            }
            c->decoded++;
        }
        return c->value;
    }
}

static void mix_channel(Channel *c, kh_s32 *acc, int n)
{
    int left = c->amp * (128 - c->pan) >> 7, right = c->amp * c->pan >> 7;
    for (int k = 0; k < n; k++) {
        kh_u32 i = (kh_u32)(c->pos >> 32);
        if (i >= c->end) {
            if (c->repeat == 2 || c->end <= c->loop_start) {
                hw_stop(c);
                return;
            }
            i = c->loop_start + (i - c->loop_start) % (c->end - c->loop_start);
            c->pos = (kh_u64)i << 32 | (kh_u32)c->pos;
            if (c->format == F_ADPCM) {
                c->decoded = (int)c->loop_start - 1;
                c->value = c->loop_value;
                c->index = c->loop_index;
            }
        }
        int s = sample_at(c, i);
        acc[2 * k] += s * left >> 15;
        acc[2 * k + 1] += s * right >> 15;
        c->pos += c->step;
    }
    if (c->format >= F_PSG && c->pos >> 62) { /* keep the step count small */
        c->pos -= 1ull << 62;
        c->decoded -= 1 << 30;
    }
}

static void mix(int n)
{
    static kh_s32 acc[OUT_FRAMES * 2];
    while (n > 0) {
        int chunk = n < OUT_FRAMES - out_len ? n : OUT_FRAMES - out_len;
        kh_memset(acc, 0, (kh_u32)chunk * 8);
        for (int ch = 0; ch < 16; ch++)
            if (channels[ch].running && channels[ch].step)
                mix_channel(&channels[ch], acc, chunk);
        kh_s16 *out = out_buf + out_len * 2;
        for (int k = 0; k < chunk * 2; k++) {
            kh_s32 v = acc[k] * master_volume >> 7;
            out[k] = (kh_s16)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
        kh_window_sound(out, (kh_u32)chunk);
        out_len += chunk;
        n -= chunk;
        if (out_len == OUT_FRAMES)
            flush();
    }
}

/* ------------------------------------------------------------------ */
/* Notes */

static int attack_rate(int a)
{
    static const kh_u8 fast[19] = {0, 1, 5, 14, 26, 38, 51, 63, 73, 84, 92, 100, 109, 116, 123, 127, 132, 137, 143};
    a &= 127;
    return a >= 109 ? fast[127 - a] : 255 - a;
}

static int fall_rate(int v)
{
    v &= 127;
    if (v == 127)
        return 0xFFFF;
    if (v == 126)
        return 0x3C00;
    if (v < 50)
        return v * 2 + 1;
    return 0x1E00 / (126 - v);
}

static void note_free(Channel *c)
{
    c->note = 0;
    c->track = 0;
}

static void note_kill(Channel *c)
{
    hw_stop(c);
    note_free(c);
}

static void note_release(Channel *c)
{
    if (c->env_phase != ENV_RELEASE) {
        c->env_phase = ENV_RELEASE;
        c->prio = 1;
    }
}

/* Let the track's notes go (release) or cut them (kill). */
static void track_release(Track *t, int kill)
{
    for (int ch = 0; ch < 16; ch++) {
        Channel *c = &channels[ch];
        if (c->note && c->track == t) {
            if (kill)
                note_kill(c);
            else {
                note_release(c);
                c->track = 0;
            }
        }
    }
}

static int track_sounding(const Track *t)
{
    for (int ch = 0; ch < 16; ch++)
        if (channels[ch].note && channels[ch].track == t)
            return 1;
    return 0;
}

typedef struct {
    int type;
    kh_u32 wave0, wave1;
    int key, attack, decay, sustain, release, pan;
} Inst;

/* SNDBankData: instrument count at 0x38, then one word per program: type
   in the low byte, offset from the bank above it. */
static int read_inst(kh_u32 bank, int program, int key, Inst *inst)
{
    if (!mem(bank, 0x3C) || program < 0 || (kh_u32)program >= rd32(bank + 0x38))
        return 0;
    kh_u32 off = rd32(bank + 0x3C + 4 * (kh_u32)program);
    int type = (int)(off & 0xFF);
    kh_u32 at = bank + (off >> 8);
    if (type == 16) { /* drum set: min key, max key, one entry per key */
        int lo = rd8(at), hi = rd8(at + 1);
        if (key < lo || key > hi)
            return 0;
        at += 2 + (kh_u32)(key - lo) * 12;
        type = rd8(at);
        at += 2;
    } else if (type == 17) { /* key split: eight upper keys, then entries */
        int i = 0;
        while (i < 8 && rd8(at + i) > 0 && key > rd8(at + i))
            i++;
        if (i == 8 || rd8(at + i) <= 0)
            return 0;
        at += 8 + (kh_u32)i * 12;
        type = rd8(at);
        at += 2;
    }
    if (type < 1 || type > 4 || !mem(at, 10))
        return 0;
    inst->type = type;
    inst->wave0 = rd16(at);
    inst->wave1 = rd16(at + 2);
    inst->key = rd8(at + 4);
    inst->attack = rd8(at + 5);
    inst->decay = rd8(at + 6);
    inst->sustain = rd8(at + 7);
    inst->release = rd8(at + 8);
    inst->pan = rd8(at + 9);
    return 1;
}

/* The wave of a PCM instrument: in a wave archive linked to the bank, or
   (direct PCM) at its own address. */
static kh_u32 inst_wave(kh_u32 bank, const Inst *inst)
{
    if (inst->type == 4)
        return inst->wave0 | inst->wave1 << 16;
    if (inst->wave1 > 3)
        return 0;
    kh_u32 arc = rd32(bank + 0x18 + 8 * inst->wave1);
    if (!mem(arc, 0x3C) || inst->wave0 >= rd32(arc + 0x38))
        return 0;
    kh_u32 off = rd32(arc + 0x3C + 4 * inst->wave0);
    if (!off)
        return 0;
    return off < 0x02000000u ? arc + off : off;
}

static Channel *alloc_channel(int type, kh_u32 mask, int prio)
{
    static const kh_u8 pcm_order[16] = {4, 5, 6, 7, 2, 0, 3, 1, 8, 9, 10, 11, 14, 12, 15, 13};
    static const kh_u8 psg_order[6] = {13, 12, 11, 10, 9, 8};
    static const kh_u8 noise_order[2] = {15, 14};
    const kh_u8 *order = pcm_order;
    int count = 16;
    if (type == 2) {
        order = psg_order;
        count = 6;
    } else if (type == 3) {
        order = noise_order;
        count = 2;
    }
    mask &= ~locked;
    Channel *best = 0;
    for (int i = 0; i < count; i++) {
        int ch = order[i];
        if (!(mask >> ch & 1))
            continue;
        Channel *c = &channels[ch];
        if (!c->running && !c->note)
            return c;
        if (!c->note)
            continue;
        if (!best || c->prio < best->prio || (c->prio == best->prio && c->env < best->env))
            best = c;
    }
    if (!best || best->prio > prio)
        return 0;
    note_kill(best);
    return best;
}

static void note_on(int pn, Player *p, Track *t, int key, int velocity, int length)
{
    Channel *c = 0;
    if (t->tie)
        for (int ch = 0; ch < 16 && !c; ch++)
            if (channels[ch].note && channels[ch].track == t) {
                c = &channels[ch];
                c->key = key;
                c->velocity = velocity;
            }
    if (!c) {
        Inst inst;
        if (!read_inst(p->bank, t->program, key, &inst)) {
            if (kh_trace("note"))
                kh_log("[note] player %d program %d key %d: no instrument\n", pn, t->program, key);
            return;
        }
        int prio = t->prio + p->prio;
        if (prio > 255)
            prio = 255;
        c = alloc_channel(inst.type, (kh_u32)t->channel_mask, prio);
        if (!c) {
            if (kh_trace("note"))
                kh_log("[note] player %d program %d key %d: no channel (type %d, mask %04x, prio %d)\n",
                       pn, t->program, key, inst.type, t->channel_mask, prio);
            return;
        }
        if (inst.type == 2 || inst.type == 3) {
            hw_data(c, inst.type == 2 ? F_PSG : F_NOISE, 0, 0, 0, 1);
            c->duty = (int)(inst.wave0 & 7);
            c->base_timer = PSG_TIMER;
        } else {
            /* SNDWaveData: format, loop flag, rate, timer, loop start
               (words), loop length (words), then the samples. */
            kh_u32 wave = inst_wave(p->bank, &inst);
            const kh_u8 *w = mem(wave, 12);
            if (!w || w[0] > 2) {
                if (kh_trace("note"))
                    kh_log("[note] player %d program %d: no wave (%08x)\n", pn, t->program, wave);
                return;
            }
            hw_data(c, w[0], wave + 12, (kh_u32)(w[6] | w[7] << 8),
                    (kh_u32)w[8] | (kh_u32)w[9] << 8 | (kh_u32)w[10] << 16 | (kh_u32)w[11] << 24,
                    w[1] ? 1 : 2);
            if (!c->data)
                return;
            c->base_timer = (kh_u32)(w[4] | w[5] << 8);
        }
        c->note = 1;
        c->player = pn;
        c->prio = prio;
        c->key = key;
        c->original_key = inst.key;
        c->velocity = velocity;
        c->init_pan = inst.pan - 64;
        c->attack = attack_rate(t->attack != 0xFF ? t->attack : inst.attack);
        c->decay = fall_rate(t->decay != 0xFF ? t->decay : inst.decay);
        c->sustain = db_square[(t->sustain != 0xFF ? t->sustain : inst.sustain) & 127] * 128;
        c->release = fall_rate(t->release != 0xFF ? t->release : inst.release);
        c->env = ENV_MIN;
        c->env_phase = ENV_ATTACK;
        c->mod_target = t->mod_target;
        c->mod_speed = t->mod_speed;
        c->mod_depth = t->mod_depth;
        c->mod_range = t->mod_range;
        c->mod_delay = t->mod_delay;
        c->lfo_delay = 0;
        c->lfo_counter = 0;
        c->user_vol = c->user_pitch = c->user_pan = 0;
        c->amp = 0;
        c->pan = 64;
        set_timer(c, c->base_timer);
        hw_start(c);
        if (kh_trace("note"))
            kh_log("[note] frame %u: player %d program %d key %d vel %d len %d on channel %d (type %d, format %d, timer %u)\n",
                   kh_frame_count(), pn, t->program, key, velocity, length, (int)(c - channels), inst.type,
                   c->format, c->base_timer);
    }
    c->track = t;
    c->length = t->tie ? -1 : length;
    int sweep = t->sweep_pitch;
    if (t->porta)
        sweep += (t->porta_key - key) * 64;
    c->sweep_pitch = sweep;
    c->sweep_counter = 0;
    if (t->porta_time == 0) {
        c->sweep_length = length;
        c->auto_sweep = 0;
    } else {
        int abs_sweep = sweep < 0 ? -sweep : sweep;
        c->sweep_length = (int)((kh_s64)t->porta_time * t->porta_time * abs_sweep >> 11);
        c->auto_sweep = 1;
    }
}

/* ------------------------------------------------------------------ */
/* Sequences */

/* Variables 0-15 belong to the player, 16-31 are global. */
static volatile kh_s16 *variable(int pn, int n)
{
    if (n < 16)
        return shared ? &shared->player[pn].variable[n] : &local_vars[pn][n];
    if (n < 32)
        return shared ? &shared->globalVariable[n - 16] : &global_vars[n - 16];
    return 0;
}

static void track_init(Track *t)
{
    kh_memset(t, 0, sizeof *t);
    t->allocated = 1;
    t->note_wait = 1;
    t->pan_range = 127;
    t->volume = t->volume2 = 127;
    t->bend_range = 2;
    t->attack = t->decay = t->sustain = t->release = 0xFF;
    t->prio = 64;
    t->porta_key = 60;
    t->mod_speed = 16;
    t->mod_range = 1;
    t->channel_mask = 0xFFFF;
}

static void track_start(Track *t, kh_u32 base, kh_u32 cur)
{
    if (!t->allocated)
        track_init(t);
    t->active = 1;
    t->base = base;
    t->cur = cur;
    t->depth = 0;
    t->wait = 0;
}

static void track_close(Track *t)
{
    track_release(t, 0);
    t->active = 0;
}

static int next_byte(Track *t)
{
    int b = rd8(t->cur);
    if (b < 0) {
        t->bad = 1;
        return 0xFF;
    }
    t->cur++;
    return b;
}

enum { ARG_U8, ARG_S16, ARG_VLV, ARG_RANDOM, ARG_VARIABLE };

static int read_arg(int pn, Track *t, int type)
{
    switch (type) {
    case ARG_U8:
        return next_byte(t);
    case ARG_S16: {
        int lo = next_byte(t);
        return (kh_s16)(lo | next_byte(t) << 8);
    }
    case ARG_VLV: {
        int v = 0;
        for (int i = 0; i < 4; i++) {
            int b = next_byte(t);
            v = v << 7 | (b & 0x7F);
            if (!(b & 0x80))
                break;
        }
        return v;
    }
    case ARG_RANDOM: {
        int lo = read_arg(pn, t, ARG_S16);
        int hi = read_arg(pn, t, ARG_S16);
        return lo + (random_u16() * (hi - lo + 1) >> 16);
    }
    default: {
        volatile kh_s16 *v = variable(pn, next_byte(t));
        return v ? *v : 0;
    }
    }
}

static kh_u32 read_u24(Track *t)
{
    kh_u32 v = (kh_u32)next_byte(t);
    v |= (kh_u32)next_byte(t) << 8;
    return v | (kh_u32)next_byte(t) << 16;
}

/* One command of a track; -1 when the track ends. */
static int track_command(int pn, Player *p, Track *t, int silent)
{
    int cmd = next_byte(t), run = 1, mode = -1;
    for (;;) { /* prefixes: if, random argument, variable argument */
        if (cmd == 0xA2)
            run = t->cmp;
        else if (cmd == 0xA0)
            mode = ARG_RANDOM;
        else if (cmd == 0xA1)
            mode = ARG_VARIABLE;
        else
            break;
        cmd = next_byte(t);
    }
#define LAST(type) read_arg(pn, t, mode >= 0 ? mode : (type))
    if (cmd < 0x80) {
        int velocity = next_byte(t) & 0x7F;
        int length = LAST(ARG_VLV);
        int key = cmd + t->transpose;
        key = key < 0 ? 0 : key > 127 ? 127 : key;
        if (!run)
            return 0;
        if (!t->mute && !silent)
            note_on(pn, p, t, key, velocity, length);
        t->porta_key = key;
        if (t->note_wait) {
            t->wait = length;
            if (length == 0)
                t->note_finish_wait = 1;
        }
        return 0;
    }
    int arg = 0;
    kh_u32 offset = 0;
    if (cmd == 0x80 || cmd == 0x81)
        arg = LAST(ARG_VLV);
    else if (cmd == 0x93) {
        arg = next_byte(t);
        offset = read_u24(t);
    } else if (cmd == 0x94 || cmd == 0x95)
        offset = read_u24(t);
    else if (cmd >= 0xB0 && cmd <= 0xBD) {
        offset = (kh_u32)next_byte(t);
        arg = LAST(ARG_S16);
    } else if (cmd >= 0xC0 && cmd <= 0xDF)
        arg = LAST(ARG_U8);
    else if (cmd >= 0xE0 && cmd <= 0xEF)
        arg = LAST(ARG_S16);
    else if (cmd == 0xFE)
        arg = read_arg(pn, t, ARG_S16);
#undef LAST
    if (!run)
        return 0;
    switch (cmd) {
    case 0x80: t->wait = arg; break;
    case 0x81: if (arg < 0x10000) t->program = arg; break;
    case 0x93:
        if (arg < 16 && &p->tracks[arg] != t)
            track_start(&p->tracks[arg], t->base, t->base + offset);
        break;
    case 0x94: t->cur = t->base + offset; break;
    case 0x95:
        if (t->depth < 3) {
            t->stack[t->depth] = t->cur;
            t->loops[t->depth] = 0;
            t->depth++;
            t->cur = t->base + offset;
        }
        break;
    case 0xC0: t->pan = arg - 64; break;
    case 0xC1: t->volume = arg; break;
    case 0xC2: p->volume = arg; break;
    case 0xC3: t->transpose = (kh_s8)arg; break;
    case 0xC4: t->pitch_bend = (kh_s8)arg; break;
    case 0xC5: t->bend_range = arg; break;
    case 0xC6: t->prio = arg; break;
    case 0xC7: t->note_wait = arg & 1; break;
    case 0xC8:
        t->tie = arg & 1;
        track_release(t, 0);
        break;
    case 0xC9:
        t->porta_key = arg + t->transpose;
        t->porta = 1;
        break;
    case 0xCA: t->mod_depth = arg; break;
    case 0xCB: t->mod_speed = arg; break;
    case 0xCC: t->mod_target = arg; break;
    case 0xCD: t->mod_range = arg; break;
    case 0xCE: t->porta = arg & 1; break;
    case 0xCF: t->porta_time = arg; break;
    case 0xD0: t->attack = arg; break;
    case 0xD1: t->decay = arg; break;
    case 0xD2: t->sustain = arg; break;
    case 0xD3: t->release = arg; break;
    case 0xD4: /* loop start, with its count (0: for ever) */
        if (t->depth < 3) {
            t->stack[t->depth] = t->cur;
            t->loops[t->depth] = arg;
            t->depth++;
        }
        break;
    case 0xD5: t->volume2 = arg; break;
    case 0xE0: t->mod_delay = arg & 0xFFFF; break;
    case 0xE1: p->tempo = arg & 0xFFFF; break;
    case 0xE3: t->sweep_pitch = arg; break;
    case 0xFC: /* loop end */
        if (t->depth > 0) {
            int n = t->loops[t->depth - 1];
            if (n == 1)
                t->depth--;
            else {
                if (n)
                    t->loops[t->depth - 1] = n - 1;
                t->cur = t->stack[t->depth - 1];
            }
        }
        break;
    case 0xFD: /* return */
        if (t->depth > 0)
            t->cur = t->stack[--t->depth];
        break;
    case 0xFF:
        return -1;
    default:
        if (cmd >= 0xB0 && cmd <= 0xBD) {
            volatile kh_s16 *v = variable(pn, (int)offset);
            if (!v)
                break;
            int x = *v;
            switch (cmd) {
            case 0xB0: x = arg; break;
            case 0xB1: x += arg; break;
            case 0xB2: x -= arg; break;
            case 0xB3: x *= arg; break;
            case 0xB4: if (arg) x /= arg; break;
            case 0xB5: x = arg >= 0 ? x << arg : x >> -arg; break;
            case 0xB6:
                x = arg >= 0 ? random_u16() * (arg + 1) >> 16 : -(random_u16() * (-arg + 1) >> 16);
                break;
            case 0xB8: t->cmp = x == arg; break;
            case 0xB9: t->cmp = x >= arg; break;
            case 0xBA: t->cmp = x > arg; break;
            case 0xBB: t->cmp = x <= arg; break;
            case 0xBC: t->cmp = x < arg; break;
            case 0xBD: t->cmp = x != arg; break;
            }
            if (cmd <= 0xB7)
                *v = (kh_s16)x;
        }
        break;
    }
    return 0;
}

/* One tick of a track; -1 when it ends. */
static int track_tick(int pn, Player *p, Track *t, int silent)
{
    for (int ch = 0; ch < 16; ch++) {
        Channel *c = &channels[ch];
        if (!c->note || c->track != t)
            continue;
        if (c->length > 0 && --c->length == 0)
            note_release(c);
        if (!c->auto_sweep && c->sweep_counter < c->sweep_length)
            c->sweep_counter++;
    }
    if (t->note_finish_wait) {
        if (track_sounding(t))
            return 0;
        t->note_finish_wait = 0;
    }
    if (t->wait > 0 && --t->wait > 0)
        return 0;
    for (int guard = 0; t->wait == 0 && !t->note_finish_wait; guard++)
        if (track_command(pn, p, t, silent) < 0 || t->bad || guard > 10000)
            return -1;
    return 0;
}

static void player_stop(int pn)
{
    Player *p = &players[pn];
    for (int i = 0; i < 16; i++)
        if (p->tracks[i].active)
            track_close(&p->tracks[i]);
    if (p->active && kh_trace("seq"))
        kh_log("[seq] frame %u: player %d stops\n", kh_frame_count(), pn);
    p->active = p->prepared = p->paused = 0;
    if (shared)
        shared->playerStatus &= ~(1u << pn);
}

/* One tick of a player; 1 when every track has ended. */
static int player_tick(int pn, Player *p, int silent)
{
    int alive = 0;
    for (int i = 0; i < 16; i++) {
        Track *t = &p->tracks[i];
        if (t->active && track_tick(pn, p, t, silent) < 0)
            track_close(t);
    }
    for (int i = 0; i < 16; i++)
        alive |= p->tracks[i].active;
    return !alive;
}

static void player_prepare(int pn, kh_u32 seq, kh_u32 offset, kh_u32 bank)
{
    player_stop(pn);
    Player *p = &players[pn];
    kh_memset(p, 0, sizeof *p);
    p->prepared = 1;
    p->prio = 64;
    p->volume = 127;
    p->tempo = 120;
    p->tempo_ratio = 256;
    p->tempo_counter = 240;
    p->seq = norm(seq);
    p->bank = norm(bank);
    for (int i = 0; i < 16; i++)
        *variable(pn, i) = -1;
    kh_u32 cur = p->seq + offset;
    /* An opening "allocate tracks" names the tracks the sequence uses: they
       take parameters before it starts. */
    if (rd8(cur) == 0xFE) {
        kh_u32 mask = rd16(cur + 1);
        cur += 3;
        for (int i = 0; i < 16; i++)
            if (mask >> i & 1)
                track_init(&p->tracks[i]);
    }
    track_start(&p->tracks[0], p->seq, cur);
    if (kh_trace("seq"))
        kh_log("[seq] frame %u: player %d, sequence %08x+%x, bank %08x\n", kh_frame_count(), pn, p->seq, offset, p->bank);
}

static void player_activate(int pn)
{
    Player *p = &players[pn];
    if (!p->prepared)
        return;
    p->active = 1;
    if (shared)
        shared->playerStatus |= 1u << pn;
}

/* PLAYER_PARAM and TRACK_PARAM write fields of the ARM7's SNDPlayer and
   SNDTrack by offset. */
static void set_player_param(Player *p, kh_u32 offset, kh_u32 value, kh_u32 size)
{
    switch (offset) {
    case 4: p->prio = (int)(value & 0xFF); break;
    case 5: p->volume = (int)(value & 0xFF); break;
    case 6: p->ext_fader = (kh_s16)value; break;
    case 0x18: p->tempo = (int)(value & 0xFFFF); break;
    case 0x1A: p->tempo_ratio = (int)(value & 0xFFFF); break;
    default:
        if (kh_trace("sound"))
            kh_log("[sound] player parameter %x (%u bytes) ignored\n", offset, size);
        break;
    }
}

static void set_track_param(Track *t, kh_u32 offset, kh_u32 value, kh_u32 size)
{
    switch (offset) {
    case 1: t->pan_range = (int)(value & 0xFF); break;
    case 2: t->program = (int)(value & 0xFFFF); break;
    case 4: t->volume = (int)(value & 0xFF); break;
    case 5: t->volume2 = (int)(value & 0xFF); break;
    case 6: t->pitch_bend = (kh_s8)value; break;
    case 7: t->bend_range = (int)(value & 0xFF); break;
    case 8: t->pan = (kh_s8)value; break;
    case 9: t->ext_pan = (kh_s8)value; break;
    case 0xA: t->ext_fader = (kh_s16)value; break;
    case 0xC: t->ext_pitch = (kh_s16)value; break;
    case 0xE: t->attack = (int)(value & 0xFF); break;
    case 0xF: t->decay = (int)(value & 0xFF); break;
    case 0x10: t->sustain = (int)(value & 0xFF); break;
    case 0x11: t->release = (int)(value & 0xFF); break;
    case 0x12: t->prio = (int)(value & 0xFF); break;
    case 0x13: t->transpose = (kh_s8)value; break;
    case 0x14: t->porta_key = (int)(value & 0xFF); break;
    case 0x15: t->porta_time = (int)(value & 0xFF); break;
    case 0x16: t->sweep_pitch = (kh_s16)value; break;
    case 0x18: t->mod_target = (int)(value & 0xFF); break;
    case 0x19: t->mod_speed = (int)(value & 0xFF); break;
    case 0x1A: t->mod_depth = (int)(value & 0xFF); break;
    case 0x1B: t->mod_range = (int)(value & 0xFF); break;
    case 0x1C: t->mod_delay = (int)(value & 0xFFFF); break;
    case 0x1E: t->channel_mask = (int)(value & 0xFFFF); break;
    default:
        if (kh_trace("sound"))
            kh_log("[sound] track parameter %x (%u bytes) ignored\n", offset, size);
        break;
    }
}

/* ------------------------------------------------------------------ */
/* Driver frame */

static void seq_frame(void)
{
    for (int pn = 0; pn < 16; pn++) {
        Player *p = &players[pn];
        if (!p->active || p->paused)
            continue;
        while (p->tempo_counter >= 240) {
            p->tempo_counter -= 240;
            if (player_tick(pn, p, 0)) {
                player_stop(pn);
                break;
            }
            if (shared)
                shared->player[pn].tickCounter++;
        }
        p->tempo_counter += p->tempo * p->tempo_ratio >> 8;
    }
}

static void note_frame(Channel *c)
{
    if (!c->running) { /* a one-shot wave reached its end */
        note_free(c);
        return;
    }
    switch (c->env_phase) {
    case ENV_ATTACK:
        c->env = -((-c->env * c->attack) >> 8);
        if (c->env == 0)
            c->env_phase = ENV_DECAY;
        break;
    case ENV_DECAY:
        c->env -= c->decay;
        if (c->env <= c->sustain) {
            c->env = c->sustain;
            c->env_phase = ENV_SUSTAIN;
        }
        break;
    case ENV_RELEASE:
        c->env -= c->release;
        if (c->env <= ENV_MIN) {
            note_kill(c);
            return;
        }
        break;
    }
    Track *t = c->track;
    if (t) {
        Player *p = &players[c->player];
        int vol = db_square[t->volume & 127] + db_square[t->volume2 & 127] + db_square[p->volume & 127];
        vol += t->ext_fader + p->ext_fader;
        c->user_vol = vol < -0x8000 ? -0x8000 : vol;
        c->user_pitch = (t->pitch_bend * t->bend_range >> 1) + t->ext_pitch;
        int pan = t->pan;
        if (t->pan_range != 127)
            pan = (pan * t->pan_range + 64) >> 7;
        c->user_pan = pan + t->ext_pan;
    }
    int lfo = 0;
    if (c->mod_depth) {
        if (c->lfo_delay < c->mod_delay)
            c->lfo_delay++;
        else {
            c->lfo_counter = (c->lfo_counter + (c->mod_speed << 6)) & 0x7FFF;
            lfo = sine[c->lfo_counter >> 8] * c->mod_depth * c->mod_range;
        }
    }
    int sweep = 0;
    if (c->sweep_pitch && c->sweep_counter < c->sweep_length) {
        sweep = (int)((kh_s64)c->sweep_pitch * (c->sweep_length - c->sweep_counter) / c->sweep_length);
        if (c->auto_sweep)
            c->sweep_counter++;
    }
    int vol = c->user_vol + db_square[c->velocity & 127] + (c->env >> 7);
    int pitch = (c->key - c->original_key) * 64 + c->user_pitch + sweep;
    int pan = c->init_pan + c->user_pan;
    switch (c->mod_target) {
    case 0: pitch += (int)((kh_s64)lfo * 64 >> 14); break;
    case 1: vol += (int)((kh_s64)lfo * 60 >> 14); break;
    default: pan += (int)((kh_s64)lfo * 64 >> 14); break;
    }
    if (vol < DB_MIN)
        vol = DB_MIN;
    if (vol > 0)
        vol = 0;
    pan += 64;
    c->pan = pan < 0 ? 0 : pan > 127 ? 127 : pan;
    c->amp = db_amp[vol - DB_MIN];
    kh_u32 timer = pitch_timer(c->base_timer, pitch);
    if (timer != c->timer)
        set_timer(c, timer);
}

static void frame(void)
{
    seq_frame();
    for (int ch = 0; ch < 16; ch++)
        if (channels[ch].note)
            note_frame(&channels[ch]);
    if (shared) {
        kh_u32 status = 0, playing = 0;
        for (int ch = 0; ch < 16; ch++)
            status |= (kh_u32)(channels[ch].running != 0) << ch;
        for (int pn = 0; pn < 16; pn++)
            playing |= (kh_u32)(players[pn].active != 0) << pn;
        shared->channelStatus = (kh_u16)status;
        shared->playerStatus = playing;
    }
}

/* ------------------------------------------------------------------ */
/* Time */

static void mix_until(kh_u64 cycle)
{
    kh_u64 target = (cycle - origin) * OUT_HZ / BUS_HZ;
    if (target > samples) {
        mix((int)(target - samples));
        samples = target;
    }
}

/* Run the driver up to the bus cycle `now`: frames and alarms in their
   order, the sound mixed between them. */
static void advance(kh_u64 now)
{
    if (!started) {
        if (!tables_ready)
            make_tables();
        started = 1;
        origin = now;
        output_init();
    }
    int fired = 0;
    for (;;) {
        kh_u64 next_frame = origin + (frames + 1) * FRAME_CYCLES;
        int alarm = -1;
        for (int n = 0; n < 8; n++)
            if (alarms[n].armed && (alarm < 0 || alarms[n].next < alarms[alarm].next))
                alarm = n;
        kh_u64 t = next_frame;
        if (alarm >= 0 && alarms[alarm].next < t)
            t = alarms[alarm].next;
        if (t > now)
            break;
        mix_until(t);
        if (alarm >= 0 && alarms[alarm].next == t) {
            if (reply_to)
                reply_to(7, (kh_u32)alarm | (kh_u32)alarms[alarm].id << 8, 0);
            if (alarms[alarm].period) {
                kh_u64 period = alarms[alarm].period * ALARM_UNIT;
                alarms[alarm].next += period;
                /* Far behind (no halt for a long time): drop what was missed. */
                if (++fired > 32 && alarms[alarm].next < now)
                    alarms[alarm].next = now + period;
            } else {
                alarms[alarm].armed = 0;
            }
        } else {
            frame();
            frames++;
        }
    }
    mix_until(now);
}

/* ------------------------------------------------------------------ */
/* Commands */

static void channel_amp(Channel *c)
{
    static const int shift_bits[4] = {0, 1, 2, 4};
    c->amp = c->volume * 256 >> shift_bits[c->shift & 3];
}

static void run(const Command *c)
{
    const kh_u32 *a = c->arg;
    if (kh_trace("sound"))
        kh_log("[sound] command %u %08x %08x %08x %08x\n", c->id, a[0], a[1], a[2], a[3]);
    switch (c->id) {
    case CMD_SHARED_WORK:
        shared = (SharedWork *)kh_ptr(a[0]);
        break;
    case CMD_START_SEQ:
    case CMD_PREPARE_SEQ:
        if (a[0] < 16) {
            player_prepare((int)a[0], a[1], a[2], a[3]);
            if (c->id == CMD_START_SEQ)
                player_activate((int)a[0]);
            if (shared)
                shared->player[a[0]].tickCounter = 0;
        }
        break;
    case CMD_START_PREPARED_SEQ:
        if (a[0] < 16)
            player_activate((int)a[0]);
        break;
    case CMD_STOP_SEQ:
        if (a[0] < 16)
            player_stop((int)a[0]);
        break;
    case CMD_PAUSE_SEQ:
        if (a[0] < 16 && players[a[0]].active) {
            Player *p = &players[a[0]];
            p->paused = a[1] != 0;
            if (p->paused)
                for (int i = 0; i < 16; i++)
                    track_release(&p->tracks[i], 0);
        }
        break;
    case CMD_SKIP_SEQ:
        for (kh_u32 i = 0; a[0] < 16 && i < a[1] && players[a[0]].active; i++)
            if (player_tick((int)a[0], &players[a[0]], 1))
                player_stop((int)a[0]);
        break;
    case CMD_PLAYER_PARAM:
        if (a[0] < 16)
            set_player_param(&players[a[0]], a[1], a[2], a[3]);
        break;
    case CMD_TRACK_PARAM:
    case CMD_MUTE_TRACK:
    case CMD_ALLOCATABLE_CHANNEL: {
        kh_u32 pn = a[0] & 0xFFFFFF;
        for (int i = 0; pn < 16 && i < 16; i++) {
            Track *t = &players[pn].tracks[i];
            if (!(a[1] >> i & 1))
                continue;
            if (c->id == CMD_TRACK_PARAM)
                set_track_param(t, a[2], a[3], a[0] >> 24);
            else if (c->id == CMD_ALLOCATABLE_CHANNEL)
                t->channel_mask = (int)(a[2] & 0xFFFF);
            else { /* 0 sound, 1 mute, 2 mute and release, 3 mute and cut */
                t->mute = a[2] != 0;
                if (a[2] == 2 || a[2] == 3)
                    track_release(t, a[2] == 3);
            }
        }
        break;
    }
    case CMD_PLAYER_LOCAL_VAR:
        if (a[0] < 16 && a[1] < 16)
            *variable((int)a[0], (int)a[1]) = (kh_s16)a[2];
        break;
    case CMD_PLAYER_GLOBAL_VAR:
        if (a[0] < 16)
            *variable(0, 16 + (int)a[0]) = (kh_s16)a[1];
        break;
    case CMD_START_TIMER: {
        kh_u64 now = kh_cycles();
        for (int ch = 0; ch < 16; ch++)
            if (a[0] >> ch & 1)
                hw_start(&channels[ch]);
        for (int n = 0; n < 8; n++)
            if (a[2] >> n & 1) {
                alarms[n].armed = 1;
                alarms[n].next = now + alarms[n].delay * ALARM_UNIT;
            }
        if (shared)
            shared->channelStatus |= (kh_u16)a[0];
        break;
    }
    case CMD_STOP_TIMER:
        for (int ch = 0; ch < 16; ch++)
            if (a[0] >> ch & 1)
                note_kill(&channels[ch]);
        for (int n = 0; n < 8; n++)
            if (a[2] >> n & 1)
                alarms[n].armed = 0;
        if (shared)
            shared->channelStatus &= (kh_u16)~a[0];
        break;
    case CMD_SETUP_CHANNEL_PCM: {
        /* ch | timer << 16; data; loop length | shift << 22 | volume << 24;
           loop start | pan << 16 | format << 24 | repeat << 26 */
        Channel *ch = &channels[a[0] & 15];
        note_kill(ch);
        hw_data(ch, (int)(a[3] >> 24 & 3), a[1], a[3] & 0xFFFF, a[2] & 0x3FFFFF, (int)(a[3] >> 26 & 3));
        ch->volume = (int)(a[2] >> 24 & 0x7F);
        ch->shift = (int)(a[2] >> 22 & 3);
        ch->pan = (int)(a[3] >> 16 & 0x7F);
        channel_amp(ch);
        set_timer(ch, a[0] >> 16);
        break;
    }
    case CMD_SETUP_ALARM: {
        int n = (int)(a[0] & 7);
        alarms[n].delay = a[1];
        alarms[n].period = a[2];
        alarms[n].id = (kh_u8)a[3];
        alarms[n].armed = 0;
        break;
    }
    case CMD_CHANNEL_TIMER:
        for (int ch = 0; ch < 16; ch++)
            if (a[0] >> ch & 1)
                set_timer(&channels[ch], a[1] & 0xFFFF);
        break;
    case CMD_CHANNEL_VOLUME:
        for (int ch = 0; ch < 16; ch++)
            if (a[0] >> ch & 1) {
                channels[ch].volume = (int)(a[1] & 0x7F);
                channels[ch].shift = (int)(a[2] & 3);
                channel_amp(&channels[ch]);
            }
        break;
    case CMD_CHANNEL_PAN:
        for (int ch = 0; ch < 16; ch++)
            if (a[0] >> ch & 1)
                channels[ch].pan = (int)(a[1] & 0x7F);
        break;
    case CMD_MASTER_VOLUME:
        master_volume = (int)(a[0] & 0x7F);
        break;
    case CMD_LOCK_CHANNEL:
        for (int ch = 0; ch < 16; ch++)
            if ((a[0] >> ch & 1) && channels[ch].note)
                note_kill(&channels[ch]);
        locked |= a[0] & 0xFFFF;
        break;
    case CMD_UNLOCK_CHANNEL:
        locked &= ~a[0];
        break;
    case CMD_STOP_UNLOCKED_CHANNEL:
        for (int ch = 0; ch < 16; ch++)
            if ((a[0] >> ch & 1) && !(locked >> ch & 1))
                note_kill(&channels[ch]);
        break;
    case CMD_INVALIDATE_SEQ:
    case CMD_INVALIDATE_BANK: {
        kh_u32 lo = norm(a[0]), hi = norm(a[1]);
        for (int pn = 0; pn < 16; pn++) {
            kh_u32 at = c->id == CMD_INVALIDATE_SEQ ? players[pn].seq : players[pn].bank;
            if ((players[pn].active || players[pn].prepared) && at >= lo && at < hi)
                player_stop(pn);
        }
        break;
    }
    case CMD_INVALIDATE_WAVE: {
        kh_u32 lo = norm(a[0]), hi = norm(a[1]);
        for (int ch = 0; ch < 16; ch++)
            if (channels[ch].note && channels[ch].data_addr >= lo && channels[ch].data_addr < hi)
                note_kill(&channels[ch]);
        break;
    }
    default:
        /* PSG and noise set-up by the ARM9, capture, surround, master pan,
           output selector: not used by this game. */
        if (kh_trace("sound"))
            kh_log("[sound] command %u ignored\n", c->id);
        break;
    }
}

void kh_sound_receive(kh_u32 data)
{
    /* The sound up to now was made with the settings before these commands. */
    advance(kh_cycles());
    for (kh_u32 a = data; a;) {
        const Command *c = (const Command *)kh_ptr(a);
        run(c);
        a = c->next;
    }
    if (shared)
        shared->finishCommandTag++;
}

/* Time passes on the ARM7: frames run, alarms fire (answered through the
   callback), the sound is mixed and written. */
void kh_sound_update(void (*reply)(int tag, kh_u32 data, int err))
{
    reply_to = reply;
    advance(kh_cycles());
}

/* The bus cycle of the next alarm, for KH_FAST's clock jumps; ~0 if none. */
kh_u64 kh_sound_next_event(void)
{
    kh_u64 next = ~0ull;
    for (int n = 0; n < 8; n++)
        if (alarms[n].armed && alarms[n].next < next)
            next = alarms[n].next;
    return next;
}
