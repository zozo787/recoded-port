/*
 * Traces of game state for debugging the port (KH_TRACE=...), through
 * wrappers around game functions.
 */
#include "host.h"

/* KH_TRACE=script: the script VM's command cursor and the function a frame
   waits on, whenever they change (addresses: addr2line -e kh_eu.elf). */
extern int kh_game_ScriptVm_RunFrame(void *vm);

int ScriptVm_RunFrame(void *vm)
{
    int r = kh_game_ScriptVm_RunFrame(vm);
    if (kh_trace("script")) {
        static void *last_vm, *last_cursor, *last_wait;
        int depth = *(int *)((char *)vm + 4 + 4 * 0x70);
        char *frame = (char *)vm + 4 + depth * 0x70;
        void *cursor = *(void **)(frame + 0x10);
        void *wait = *(void **)(frame + 0x18);
        if (vm != last_vm || cursor != last_cursor || wait != last_wait) {
            kh_log("[script] vm %p depth %d cursor %p (cmd %02x) wait %p -> %d\n", vm, depth, cursor,
                   cursor ? *(kh_u8 *)cursor : 0, wait, r);
            last_vm = vm;
            last_cursor = cursor;
            last_wait = wait;
        }
    }
    return r;
}

/* The field, once per pass of the main loop and from the game's own thread (its
   functions use the divider): where the player is and where the camera
   looks, for KH_INPUT's walks and KH_TRACE=pos. */
extern kh_s32 *GetManagedActorPosition(int index);
extern int GetManagedActorCount(void);
extern int QuerySubModeStatus(void);
extern void *gManagedActorGlobals, *gActiveSubModeState;
static int field[3], field_seen;

typedef struct {
    kh_u8 pad_00[4];
    void *next;
    kh_u8 *info; /* +0x7d: category */
} FieldObject;
extern FieldObject *GetFieldObjectListHead(void);
extern kh_s32 *CallFieldObjectHook13IfPresent(FieldObject *object);
extern void **GetFieldEntryListHead(void);
extern kh_s32 *GetEntryPoolTargetPosition(void *entry);

static int thousandths(kh_s32 v)
{
    return (int)((kh_s64)v * 1000 / 4096);
}

/* KH_TRACE=objects: every 300 frames, the field's objects by category, its
   enemies and the other characters, with their places. */
static void log_objects(void)
{
    static kh_u32 last;
    kh_u32 frame = kh_frame_count();
    if (!kh_trace("objects") || frame / 300 == last / 300)
        return;
    last = frame;
    int n = 0;
    for (FieldObject *o = GetFieldObjectListHead(); o && n < 200; o = o->next, n++) {
        const kh_s32 *p = CallFieldObjectHook13IfPresent(o);
        if (p)
            kh_log("[objects] frame %u: object %08x category %d at %d %d %d\n", frame,
                   kh_ds_address(o), o->info ? o->info[0x7D] : -1, thousandths(p[0]), thousandths(p[1]),
                   thousandths(p[2]));
    }
    n = 0;
    for (void **e = GetFieldEntryListHead(); e && n < 1000; e = *e, n++) {
        const kh_s32 *p = GetEntryPoolTargetPosition(e);
        if (p)
            kh_log("[objects] frame %u: target at %d %d %d\n", frame, thousandths(p[0]), thousandths(p[1]),
                   thousandths(p[2]));
    }
    for (int i = 1; i < GetManagedActorCount(); i++) {
        const kh_s32 *p = GetManagedActorPosition(i);
        if (p)
            kh_log("[objects] frame %u: character %d at %d %d %d\n", frame, i, thousandths(p[0]),
                   thousandths(p[1]), thousandths(p[2]));
    }
}

/* The answer an open choice is on (OpenMessageWindow: the list's count, its
   windows and the cursor), 0 the first; -1 if none is open. */
extern kh_u8 *gMessageWindowWork;

static int open_answer(void)
{
    const kh_u8 *w = gMessageWindowWork;
    if (!w || *(const kh_s32 *)(w + 0x58) != 2 || !*(void *const *)(w + 0x68))
        return -1;
    return *(const kh_u16 *)(w + 0x7E);
}

/* The enemies: the stage's active events and the points of each one that can
   be aimed at, as the game's own targeting goes through them
   (FindBestEventSlotTarget). The nearest is for KH_INPUT's F*. */
extern kh_s32 ForwardToActiveServiceWithResult(void);
extern kh_s32 FindNextActiveStageEventIfActive(kh_s32 id);
extern int GetStageEventTargetInfo(kh_s32 id, void *info);
extern int StageRecord_GetSlotPosition(kh_s32 id, kh_u32 slot, void *out);

static void find_enemies(int log)
{
    double best = 0;
    int known = 0, x = 0, z = 0;
    for (kh_s32 id = ForwardToActiveServiceWithResult(); id; id = FindNextActiveStageEventIfActive(id)) {
        struct {
            kh_u16 item, flags;
            kh_u8 rest[0x3C];
        } info;
        if (GetStageEventTargetInfo(id, &info) && (info.flags & 8))
            continue; /* hidden */
        struct {
            kh_s32 at[3], pad;
            kh_u16 next, pad2;
        } point;
        point.next = 0;
        for (int n = 0; n < 16; n++) {
            if (!StageRecord_GetSlotPosition(id, point.next, &point))
                break;
            int px = thousandths(point.at[0]), pz = thousandths(point.at[2]);
            double dx = px - field[0], dz = pz - field[2], d = dx * dx + dz * dz;
            if (!known || d < best) {
                known = 1;
                best = d;
                x = px;
                z = pz;
            }
            if (log)
                kh_log("[objects] frame %u: enemy %d at %d %d %d\n", kh_frame_count(), id, px,
                       thousandths(point.at[1]), pz);
            if (!point.next)
                break;
        }
    }
    kh_input_enemy(known, x, z);
}

/* KH_INPUT's J and H. The player's place is kept three times (now, before and
   for collisions); the status holds HP, HP at most, then strength, magic and
   defence. */
static void help_player(void)
{
    kh_u8 *player = *(kh_u8 **)((kh_u8 *)gManagedActorGlobals + 8);
    int at[3];
    if (!player)
        return;
    if (kh_input_jump(at)) {
        static const int places[3] = {0xBC, 0x138, 0x32C};
        for (int n = 0; n < 3; n++)
            for (int i = 0; i < 3; i++)
                ((kh_s32 *)(player + places[n]))[i] = (kh_s32)((kh_s64)at[i] * 4096 / 1000);
    }
    kh_u8 *status = *(kh_u8 **)(player + 0x1D4);
    if (kh_input_strong() && status) {
        kh_u16 *v = (kh_u16 *)(status + 2);
        if (v[1] && v[1] <= 400 && v[0]) {
            v[0] = v[1];
            v[2] = v[3] = v[4] = 250;
        }
    }
}

static void sample_field(void)
{
    if (!gManagedActorGlobals || !gActiveSubModeState)
        return;
    const kh_s32 *p = GetManagedActorPosition(0);
    if (!p)
        return;
    help_player();
    for (int i = 0; i < 3; i++)
        field[i] = thousandths(p[i]);
    field_seen = 1;
    kh_input_field(field[0], field[2], QuerySubModeStatus(), open_answer());
    /* Not "% 300 == 0": the field runs every other frame, odd ones at times. */
    static kh_u32 last;
    kh_u32 part = kh_frame_count() / 60;
    find_enemies(kh_trace("objects") && part != last);
    last = part;
    log_objects();
}

/* KH_TRACE=objects: the zones that start scenes and doors, as the field
   sets them up. */
extern void kh_game_InitRangeTriggerNode(void *node, const kh_s32 *params);

void InitRangeTriggerNode(void *node, const kh_s32 *params)
{
    kh_game_InitRangeTriggerNode(node, params);
    if (kh_trace("objects"))
        kh_log("[objects] frame %u: zone %d shape %d at %d %d %d, size %d %d %d\n", kh_frame_count(), params[0],
               params[4], thousandths(params[1]), thousandths(params[2]), thousandths(params[3]),
               thousandths(params[5]), thousandths(params[6]), thousandths(params[7]));
}

extern void kh_game_Obj_UpdateAll(int paused);

void Obj_UpdateAll(int paused)
{
    kh_game_Obj_UpdateAll(paused);
    sample_field();
}

/* Where the player is, for the journal. */
extern kh_u8 *gFieldSessionWork;
extern kh_u8 *gFieldSceneEntryContext;

extern int ReadSessionPackedBits(int bitOffset, kh_u32 bitCount);
extern kh_u16 *GetOverlaySelectionRecord(kh_u32 index); /* of the party: health and its most follow the first */
extern int kh_game_RestoreSavedPlacement(void);
static int rift;

/* Back from a rift: how it went is there for a moment only, for the room's script. */
int RestoreSavedPlacement(void)
{
    int r = kh_game_RestoreSavedPlacement(), went = ReadSessionPackedBits(0x3534, 2);
    rift = went ? went : rift;
    return r;
}

void kh_trace_place(Told *is)
{
    const kh_u8 *work = gFieldSessionWork, *scene = gFieldSceneEntryContext;
    is->mission = is->entry = is->world = is->room = is->progress = is->objective = -1;
    is->health = is->full_health = 0;
    is->rift = rift;
    if (work && gManagedActorGlobals && gActiveSubModeState) {
        is->mission = *(const kh_s16 *)(work + 0x208);
        is->entry = *(const kh_s16 *)(work + 0x20A);
        is->progress = ReadSessionPackedBits(0x3300, 8);
        is->objective = ReadSessionPackedBits(0x360D, 7) - 1;
        if (is->mission == 900)
            rift = 0;
        const kh_u16 *record = GetOverlaySelectionRecord(0);
        is->health = record ? record[1] : 0;
        is->full_health = record ? record[2] : 0;
        if (scene) {
            is->world = (kh_s8)scene[0xC];
            is->room = (kh_s8)scene[0xD];
        }
    }
    kh_memcpy(is->place, field, sizeof field);
}

/* The game's own pause, for the journal: the main loop asks each time whether it is
   on, before all the rest, and runs nothing else meanwhile. */
typedef struct {
    kh_u8 to_choice[0xB4];
    int skips; /* the scene: chosen in the box; 0 again once it closes */
} PauseBox;
extern PauseBox *gPanelState;
extern int kh_game_UpdatePanelActivation(void);

int UpdatePanelActivation(void)
{
    static int told = -1;
    int is = kh_game_UpdatePanelActivation(), how = !is ? PAUSE_NONE : gPanelState->skips ? PAUSE_SKIPS : PAUSE_ON;
    if (how != told)
        kh_paused(told = how);
    return is;
}

/* The game's menu, for the journal: each of its pages is an overlay of its own, which
   it loads as it turns to it; the title and the save points use the same. */
extern int kh_game_LoadPrimarySubOverlay(int page);
extern void kh_game_ShutdownOverlay(void);

int LoadPrimarySubOverlay(int page)
{
    if (page >= MENU_MAIN)
        kh_menu(page);
    return kh_game_LoadPrimarySubOverlay(page);
}

void ShutdownOverlay(void)
{
    kh_menu(MENU_CLOSED); /* before: it does not come back when it resets the console */
    kh_game_ShutdownOverlay();
}

/* KH_TRACE=pos: the player's place (units, thousandths), every tenth frame
   it changes. */
void kh_trace_frame(kh_u32 frame)
{
    static int last[3];
    if (frame % 10 || !field_seen || !kh_trace("pos"))
        return;
    if (field[0] == last[0] && field[1] == last[1] && field[2] == last[2])
        return;
    kh_log("[pos] frame %u: %d %d %d\n", frame, field[0], field[1], field[2]);
    kh_memcpy(last, field, sizeof last);
}
