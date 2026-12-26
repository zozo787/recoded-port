/*
 * Checkpoint, for tests: KH_CHECKPOINT=<frame>:<fifo> stops the program at
 * the start of that frame and keeps it as a server. Each line written to the
 * FIFO names a file of NAME=VALUE lines (KH_INPUT, KH_EXIT_FRAME,
 * KH_SHOT_DIR, KH_LOG, KH_TRACE...) and starts a copy of the program that
 * goes on from there with them, so a test far into the game does not replay
 * everything before it, and every test starts from the same state.
 * tools/checkpoint.py drives it. A request may name a KH_CHECKPOINT of its
 * own: the copy then stops there in turn.
 *
 * A copy writes the cartridge save and the sound only where its request says
 * (KH_SAVE, KH_AUDIO_WAV, KH_AUDIO_CMD).
 */
#include "host.h"

void kh_checkpoint_frame(kh_u32 frame)
{
    static int state; /* 0: not read, 1: armed, 2: done or off */
    static kh_u32 at;
    static const char *fifo, *spec; /* spec: the one already served */
    if (state == 2)
        return;
    if (!state) {
        const char *s = kh_getenv("KH_CHECKPOINT");
        state = 2;
        if (!s || s == spec)
            return;
        spec = s;
        at = 0;
        while (*s >= '0' && *s <= '9')
            at = at * 10 + (kh_u32)(*s++ - '0');
        if (*s != ':' || !s[1]) {
            kh_log("kh_eu: KH_CHECKPOINT is <frame>:<fifo>\n");
            return;
        }
        fifo = s + 1;
        state = 1;
    }
    if (frame < at)
        return;
    state = 2;
    kh_log("kh_eu: checkpoint at frame %u\n", frame);
    kh_u64 stopped = kh_now_ns();
    kh_platform_serve(fifo);
    /* A copy, some time later. */
    kh_trace_reset();
    kh_input_reset();
    kh_video_reset();
    kh_backup_reset();
    kh_sound_reset();
    kh_time_stopped(kh_now_ns() - stopped);
    state = 0;
}
