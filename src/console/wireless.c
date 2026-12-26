/*
 * The console's radio, as the game's wireless library sees it: one that works
 * and hears nobody.
 *
 * The avatar menu's Tag Mode looks for other consoles in turn as a parent and as
 * a child. Each command of the library is carried out on its status (the state
 * it is in, the sizes of a parent) and answered on the next frame; a scan ends
 * without a parent and a parent gets no child, so that the mode can be entered,
 * waited in and left.
 */
#include "host.h"

enum { /* the library's commands */
    INITIALIZE = 0, RESET, END, SET_PARENT_PARAMETER = 7, START_PARENT, END_PARENT,
    END_SCAN = 11, START_MP = 14, END_MP = 16, SET_WEP_KEY = 20, SET_GAME_INFO = 24,
    SET_BEACON_INDICATION, SET_LIFETIME = 29, MEASURE_CHANNEL, START_SCAN_EX = 38, COMMANDS = 44
};
enum { READY = 0, IDLE = 2, SCANNING = 5, PARENT = 7, MP_PARENT = 9 }; /* the library's states */
enum { PARENT_START = 0, NO_PARENT_FOUND = 4, MP_START = 10 };         /* what an answer tells */
enum { FAILED = 1, DONE = 0x8000 };

/* Places in the library's status. */
#define STATE 0x00
#define MP_ON 0x0C
#define MAX_SEND_SIZE 0x3C
#define MAX_RECEIVE_SIZE 0x3E
#define PARENT_PARAMETER 0xE8
#define PARENT_PARAMETER_SIZE 0x40
#define PARENT_SIZE (PARENT_PARAMETER + 0x34)
#define CHILD_SIZE (PARENT_PARAMETER + 0x36)

#define ANSWER_IN_USE KH_REG16(0x027FFF96) /* bit 0: the game has not read the last one yet */
#define SCAN_FRAMES 6

static kh_u8 *status;
static kh_u16 *answer;

/* Commands in the order they came, each with the frame of its answer. */
#define PENDING 16
static struct {
    kh_u16 command, channel;
    kh_u32 frame;
} pending[PENDING];
static int count;

static kh_u16 *half(int place) { return (kh_u16 *)(status + place); }

/* 0, or why it cannot be done. */
static int carry_out(int command, const kh_u32 *argument)
{
    switch (command) {
    case INITIALIZE:
        status = (kh_u8 *)argument[1];
        answer = (kh_u16 *)argument[2];
        count = 0;
        *half(STATE) = IDLE;
        return 0;
    case RESET:
    case END_PARENT:
    case END_SCAN:
        count = 0; /* a scan that was going on tells nothing more */
        *(kh_u32 *)(status + MP_ON) = 0;
        *half(STATE) = IDLE;
        return 0;
    case END:
        *half(STATE) = READY;
        return 0;
    case SET_PARENT_PARAMETER:
        kh_memcpy(status + PARENT_PARAMETER, (const void *)argument[0], PARENT_PARAMETER_SIZE);
        return 0;
    case START_PARENT:
        *half(MAX_SEND_SIZE) = *half(PARENT_SIZE);
        *half(MAX_RECEIVE_SIZE) = *half(CHILD_SIZE);
        *half(STATE) = PARENT;
        return 0;
    case START_MP:
        *(kh_u32 *)(status + MP_ON) = 1;
        *half(STATE) = MP_PARENT;
        return 0;
    case END_MP:
        *(kh_u32 *)(status + MP_ON) = 0;
        *half(STATE) = PARENT;
        return 0;
    case START_SCAN_EX:
        *half(STATE) = SCANNING;
        return 0;
    case SET_WEP_KEY:
    case SET_GAME_INFO:
    case SET_BEACON_INDICATION:
    case SET_LIFETIME:
    case MEASURE_CHANNEL:
        return 0;
    default: /* what needs another console */
        return FAILED;
    }
}

void kh_wireless_receive(kh_u32 address)
{
    kh_u16 *request = (kh_u16 *)address;
    int command = request[0];
    if (command >= COMMANDS || (command != INITIALIZE && !status) || count == PENDING) {
        kh_log("kh_eu: wireless: command %d cannot be taken\n", command);
        request[0] |= DONE;
        return;
    }
    if (kh_trace("wireless"))
        kh_log("[wireless] frame %u: command %d in state %d\n", kh_frame_count(), command,
               status ? *half(STATE) : 0);
    int error = carry_out(command, (const kh_u32 *)(request + 2));
    pending[count].command = (kh_u16)(command | (error ? DONE : 0));
    pending[count].channel = request[3];
    pending[count].frame = kh_frame_count() + (command == START_SCAN_EX ? SCAN_FRAMES : 1);
    count++;
    request[0] |= DONE;
}

/* The oldest answer, once its frame has come and the last one has been read. */
void kh_wireless_update(void (*reply)(int tag, kh_u32 data, int err))
{
    if (!count || (int)(kh_frame_count() - pending[0].frame) < 0 || (ANSWER_IN_USE & 1))
        return;
    int command = pending[0].command & ~DONE;
    kh_memset(answer, 0, 256);
    answer[0] = (kh_u16)command;
    answer[1] = pending[0].command & DONE ? FAILED : 0;
    if (command == START_SCAN_EX)
        answer[4] = NO_PARENT_FOUND;
    else if (command == START_PARENT)
        answer[4] = PARENT_START;
    else if (command == START_MP)
        answer[2] = MP_START;
    else if (command == MEASURE_CHANNEL)
        answer[4] = pending[0].channel; /* and nothing heard on it */
    count--;
    for (int i = 0; i < count; i++)
        pending[i] = pending[i + 1];
    ANSWER_IN_USE |= 1;
    reply(10, (kh_u32)answer, 0);
}
