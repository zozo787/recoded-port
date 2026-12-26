/*
 * Movies (MobiClip, overlay 22).
 *
 * The game's player is C, and the host runs it as compiled: it reads the
 * MODS file, keeps the frame ring, feeds the audio and hands frames to the
 * display. Its kernels are hand-written ARM with no C counterpart: the video
 * decoder (a position-independent block the player copies to ITCM and calls
 * through a pointer), the deblocking filter, the YUV-to-RGB row blitter and
 * the two audio decoders. Those run in the ARM interpreter (arm.c), from the
 * overlay image the game loaded from the ROM into kh_ds_space, so the host
 * decodes exactly what the DS does.
 *
 * The decoder's two tables are read from the same image (the host has no
 * copy of them), and the decoder is called in place instead of from the
 * ITCM copy. KH_MOVIES=0 skips movies as before: the stream fails to open
 * and the scene scripts that wait for a frame find it already shown.
 */
#include "host.h"

kh_u32 kh_arm_call(kh_u32 entry, kh_u32 a0, kh_u32 a1, kh_u32 a2, kh_u32 a3);

/* Overlay 22 (EU) */
#define BLIT_ROWS 0x020aa300u
#define AUDIO_TRANSFORM 0x020aac54u
#define FAST_AUDIO 0x020ab614u
#define LOOKUP_TABLE 0x020ac9c0u
#define DECODE_TABLE 0x020aeac0u
#define VIDEO_DECODER 0x020b0bc0u
#define DEBLOCK 0x020b715cu

static kh_u32 image(kh_u32 ds)
{
    return (kh_u32)KH_HW(ds);
}

static int skip_movies(void)
{
    const char *v = kh_getenv("KH_MOVIES");
    return v && v[0] == '0';
}

/* The decoder, called with the frame state; returns the bytes it read. */
static int decode_frame(int frame_state)
{
    kh_u32 *state = (kh_u32 *)(unsigned long)(kh_u32)frame_state;
    state[0xf] = image(DECODE_TABLE);
    state[0x10] = image(LOOKUP_TABLE);
    int used = (int)kh_arm_call(image(VIDEO_DECODER), (kh_u32)frame_state, 0, 0, 0);
    if (kh_trace("movie"))
        kh_log("[movie] frame %u: decoded a picture from %d bytes\n", kh_frame_count(), used);
    return used;
}

void *GetCachedMovieDecoderCode(void)
{
    return (void *)decode_frame;
}

void *GetCachedMovieDecodeTable(void)
{
    return (void *)(unsigned long)image(DECODE_TABLE);
}

void MobiClip_BlitRows(kh_u32 *args)
{
    if (kh_trace("movie"))
        kh_log("[movie] frame %u: rows to %08x\n", kh_frame_count(), args[2]);
    kh_arm_call(image(BLIT_ROWS), (kh_u32)(unsigned long)args, 0, 0, 0);
}

void MobiClip_DeblockFrame(void *request)
{
    kh_arm_call(image(DEBLOCK), (kh_u32)(unsigned long)request, 0, 0, 0);
}

int MobiClip_AudioTransformDecode(int record)
{
    return (int)kh_arm_call(image(AUDIO_TRANSFORM), (kh_u32)record, 0, 0, 0);
}

void MobiClip_FastAudioDecode(int record)
{
    kh_arm_call(image(FAST_AUDIO), (kh_u32)record, 0, 0, 0);
}

extern int kh_game_OpenMoviePlayback(void *request);
extern int kh_game_GetMoviePresentedFrameCount(void);

int OpenMoviePlayback(void *request)
{
    static int reported;
    if (!skip_movies())
        return kh_game_OpenMoviePlayback(request);
    if (!reported++)
        kh_log("kh_eu: movies skipped (KH_MOVIES=0)\n");
    return 0;
}

int GetMoviePresentedFrameCount(void)
{
    if (!skip_movies())
        return kh_game_GetMoviePresentedFrameCount();
    return 0x7FFFFFFF;
}

/* A film's loop waits for the display interrupt without halting once it is
   being skipped: it is let in here. */
extern int kh_game_TickSubtitleTimer(void);

int TickSubtitleTimer(void)
{
    kh_irq_poll();
    return kh_game_TickSubtitleTimer();
}

/* The scene's stop request (byte 0x8b9 of its work) is cleared by the
   player once the movie has stopped; a skipped movie stops at once. */
extern int kh_game_MovieScriptPoll_StopRequestClear(void);
extern kh_u8 *gMovieSceneWork;

int MovieScriptPoll_StopRequestClear(void)
{
    if (skip_movies() && gMovieSceneWork)
        gMovieSceneWork[0x8b9] = 0;
    return kh_game_MovieScriptPoll_StopRequestClear();
}
