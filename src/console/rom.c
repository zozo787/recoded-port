/*
 * The player's own ROM file: the only source of game data. Nothing of it is
 * part of this repository.
 */
#include "host.h"

static int rom_fd = -1;
static kh_u32 rom_bytes;

int kh_rom_open(const char *path)
{
    char header[0x10];
    rom_fd = kh_file_open(path, 0);
    if (rom_fd < 0)
        return -1;
    rom_bytes = (kh_u32)kh_file_size(rom_fd);
    if (kh_file_read(rom_fd, 0, header, sizeof header))
        return -1;
    if (header[0xC] != 'B' || header[0xD] != 'K' || header[0xE] != '9' || header[0xF] != 'P')
        kh_log("kh_eu: warning: the ROM's game code is %c%c%c%c, not BK9P (EU)\n",
               header[0xC], header[0xD], header[0xE], header[0xF]);
    return 0;
}

int kh_rom_present(void)
{
    return rom_fd >= 0;
}

int kh_rom_read(kh_u32 offset, void *dst, kh_u32 size)
{
    if (rom_fd < 0)
        kh_fatal("the game reads its ROM (offset 0x%08x, 0x%x bytes) and none was given", offset, size);
    if (kh_trace("rom"))
        kh_log("[rom] read 0x%08x +0x%x -> %p\n", offset, size, dst);
    if (offset >= rom_bytes) {
        kh_memset(dst, 0xFF, size);
        return 0;
    }
    if (offset + size > rom_bytes) {
        kh_u32 inside = rom_bytes - offset;
        kh_memset((char *)dst + inside, 0xFF, size - inside);
        size = inside;
    }
    return kh_file_read(rom_fd, offset, dst, size);
}
