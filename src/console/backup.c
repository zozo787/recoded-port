/*
 * The cartridge's backup memory (the save), as the ARM7 serves it.
 *
 * The ARM9 card library leaves a request in a 0x60-byte command block that
 * it shares with the ARM7 (CARDiCommandArg), then sends the request number
 * on the FS FIFO tag; the first request, INIT, is followed by the block's
 * address. The ARM7 carries the request out on the backup chip, stores the
 * result in the block and answers with a word that has the error bit set,
 * which wakes the waiting thread (CARDi_OnFifoRecv).
 *
 * The chip is a file next to the ROM: <rom without .nds>.sav, or the path
 * in KH_SAVE. It is created on the first write; until then the backup reads
 * as erased (0xFF), like a new cartridge.
 */
#include "host.h"

enum {
    REQ_INIT, REQ_ACK, REQ_IDENTIFY, REQ_READ_ID, REQ_READ_ROM, REQ_WRITE_ROM,
    REQ_READ_BACKUP, REQ_WRITE_BACKUP, REQ_PROGRAM_BACKUP, REQ_VERIFY_BACKUP,
    REQ_ERASE_PAGE_BACKUP, REQ_ERASE_SECTOR_BACKUP, REQ_ERASE_CHIP_BACKUP,
    REQ_READ_STATUS, REQ_WRITE_STATUS, REQ_ERASE_SUBSECTOR_BACKUP,
};

enum { RESULT_SUCCESS, RESULT_FAILURE, RESULT_INVALID_PARAM, RESULT_UNSUPPORTED };

/* CARDiCommandArg */
typedef struct {
    kh_s32 result;
    kh_u32 type;
    kh_u32 cardId;
    kh_u32 source;
    kh_u32 destination;
    kh_u32 length;
    kh_u32 totalSize; /* CARDBackupSpec follows; only its first word is read */
} CommandArg;

#define MAX_BACKUP (8u << 20)

static kh_u8 chip[MAX_BACKUP];
static kh_u32 chip_size;
static char save_path[512];
static int save_fd = -1;
static int loaded;
static kh_u32 command_block;
static int await_block;

void kh_backup_set_rom_path(const char *rom)
{
    const char *env = kh_getenv("KH_SAVE");
    unsigned n = 0;
    if (env) {
        while (env[n] && n < sizeof save_path - 1) {
            save_path[n] = env[n];
            n++;
        }
        save_path[n] = 0;
        return;
    }
    while (rom[n] && n < sizeof save_path - 5) {
        save_path[n] = rom[n];
        n++;
    }
    if (n >= 4 && save_path[n - 4] == '.' && save_path[n - 3] == 'n' && save_path[n - 2] == 'd'
        && save_path[n - 1] == 's')
        n -= 4;
    save_path[n++] = '.';
    save_path[n++] = 's';
    save_path[n++] = 'a';
    save_path[n++] = 'v';
    save_path[n] = 0;
}

/* The chip's contents: the save file if there is one, erased otherwise. */
static void load(void)
{
    if (loaded)
        return;
    loaded = 1;
    kh_memset(chip, 0xFF, sizeof chip);
    if (!save_path[0])
        return;
    int fd = kh_file_open(save_path, 0);
    if (fd < 0)
        return;
    kh_u64 size = kh_file_size(fd);
    if (size > MAX_BACKUP)
        size = MAX_BACKUP;
    /* Not an empty chip instead: the next save would take the old one's place. */
    if (kh_file_read(fd, 0, chip, (kh_u32)size))
        kh_fatal("cannot read the save %s", save_path);
    if (kh_trace("backup"))
        kh_log("[backup] %s: 0x%x bytes\n", save_path, (kh_u32)size);
    kh_file_close(fd);
}

/* What the game is told: it says itself when it cannot save. */
static kh_s32 store(kh_u32 offset, kh_u32 length)
{
    static int whole; /* the file has the whole chip, so that it has its full size */
    if (!save_path[0])
        return RESULT_SUCCESS;
    if (save_fd < 0) {
        save_fd = kh_file_open(save_path, 1);
        whole = 0;
    }
    if (save_fd < 0 || kh_file_write(save_fd, whole ? offset : 0, whole ? chip + offset : chip, whole ? length : chip_size)) {
        kh_log("kh_eu: cannot write the save %s\n", save_path);
        return RESULT_FAILURE;
    }
    whole = 1;
    return RESULT_SUCCESS;
}

/* A copy of the program (checkpoint.c) keeps the chip as it is and writes it
   to its own KH_SAVE, or nowhere. */
void kh_backup_reset(void)
{
    load();
    if (save_fd >= 0)
        kh_file_close(save_fd);
    save_fd = -1;
    save_path[0] = 0;
    if (kh_getenv("KH_SAVE"))
        kh_backup_set_rom_path("");
}

/* An access to [offset, offset + length) of the chip, or 0 if it is outside. */
static int inside(kh_u32 offset, kh_u32 length)
{
    return offset <= chip_size && length <= chip_size - offset;
}

static kh_s32 run(int request, CommandArg *arg)
{
    kh_u32 len = arg->length;
    switch (request) {
    case REQ_INIT:
    case REQ_ACK:
    case REQ_READ_STATUS:
    case REQ_WRITE_STATUS:
        return RESULT_SUCCESS;
    case REQ_IDENTIFY:
        load();
        chip_size = arg->type ? arg->totalSize : 0;
        if (chip_size > MAX_BACKUP)
            return RESULT_UNSUPPORTED;
        if (kh_trace("backup"))
            kh_log("[backup] type 0x%06x, 0x%x bytes\n", arg->type, chip_size);
        return RESULT_SUCCESS;
    case REQ_READ_BACKUP:
        if (!inside(arg->source, len))
            return RESULT_INVALID_PARAM;
        kh_memcpy(kh_ptr(arg->destination), chip + arg->source, len);
        return RESULT_SUCCESS;
    case REQ_WRITE_BACKUP:
    case REQ_PROGRAM_BACKUP:
        if (!inside(arg->destination, len))
            return RESULT_INVALID_PARAM;
        kh_memcpy(chip + arg->destination, kh_ptr(arg->source), len);
        return store(arg->destination, len);
    case REQ_VERIFY_BACKUP: {
        if (!inside(arg->destination, len))
            return RESULT_INVALID_PARAM;
        const kh_u8 *src = (const kh_u8 *)kh_ptr(arg->source);
        for (kh_u32 i = 0; i < len; i++)
            if (chip[arg->destination + i] != src[i])
                return RESULT_FAILURE;
        return RESULT_SUCCESS;
    }
    case REQ_ERASE_PAGE_BACKUP:
    case REQ_ERASE_SECTOR_BACKUP:
    case REQ_ERASE_SUBSECTOR_BACKUP:
        if (!inside(arg->destination, len))
            return RESULT_INVALID_PARAM;
        kh_memset(chip + arg->destination, 0xFF, len);
        return store(arg->destination, len);
    case REQ_ERASE_CHIP_BACKUP:
        kh_memset(chip, 0xFF, chip_size);
        return store(0, chip_size);
    default:
        kh_log("kh_eu: card backup request %d not modeled\n", request);
        return RESULT_UNSUPPORTED;
    }
}

/* One word on the FS tag. Returns 1 when the ARM7 answers. */
int kh_backup_receive(kh_u32 data)
{
    int request = (int)data;
    if (await_block) {
        await_block = 0;
        command_block = data;
        request = REQ_INIT;
    } else if (data == REQ_INIT) {
        await_block = 1;
        return 0;
    }
    CommandArg *arg = (CommandArg *)kh_ptr(command_block);
    arg->result = run(request, arg);
    if (kh_trace("backup"))
        kh_log("[backup] request %d src 0x%08x dst 0x%08x len 0x%x -> %d\n", request, arg->source,
               arg->destination, arg->length, arg->result);
    return 1;
}
