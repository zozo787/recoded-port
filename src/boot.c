/*
 * Boot: what the DS firmware, the ARM7 and the crt0 entry (Entry_02000800)
 * leave behind before the game's main() runs.
 *
 * - The shared work area at the top of main RAM: the card header copied from
 *   the ROM, the owner settings (language, nickname, touch calibration), the
 *   ARM7 buttons word, the lock ID flags, the boot type.
 * - The crt0 entry: IME off, the data TCM cleared and its initialised
 *   variables copied in (the autoload), palette and OAM reset, the IRQ vector
 *   at the top of the data TCM, the static initialisers, then main().
 */
#include "host.h"

extern int main(void);
extern void RunGlobalConstructors(void);
extern void PanelState_NoOpA(void);
extern void PanelState_NoOpD(void);
extern void OS_IrqHandler(void);

/* The main module's .ctor section is empty (0x02055B94-0x02055B94). */
void (*ARM9_CTOR_START[1])(void) = {0};

extern const struct {
    void *dst;
    const void *src;
    unsigned size;
} kh_dtcm_autoload[];

static void put16(kh_u32 address, kh_u16 v) { KH_REG16(address) = v; }
static void put32(kh_u32 address, kh_u32 v) { KH_REG32(address) = v; }

static void fill_owner_settings(void)
{
    /* NVRAM user settings as the firmware copies them (0x027FFC80, 0x70 bytes). */
    kh_u32 base = 0x027FFC80;
    static const char nickname[] = "Player";
    const char *lang = kh_getenv("KH_LANGUAGE");
    int language = lang && *lang >= '0' && *lang <= '5' ? *lang - '0' : 1;

    kh_memset((void *)KH_HW(base), 0, 0x70);
    KH_REG8(base + 0x00) = 5;          /* version */
    KH_REG8(base + 0x02) = 11;         /* favourite colour */
    KH_REG8(base + 0x03) = 1;          /* birthday month */
    KH_REG8(base + 0x04) = 1;          /* birthday day */
    for (int i = 0; nickname[i]; i++)
        put16(base + 0x06 + 2 * i, (kh_u16)nickname[i]);
    put16(base + 0x1A, sizeof nickname - 1);
    /* Touch calibration: two points, raw ADC and screen pixels. */
    put16(base + 0x58, 0x02DF);
    put16(base + 0x5A, 0x032C);
    KH_REG8(base + 0x5C) = 0x20;
    KH_REG8(base + 0x5D) = 0x20;
    put16(base + 0x5E, 0x0D3B);
    put16(base + 0x60, 0x0CE7);
    KH_REG8(base + 0x62) = 0xE0;
    KH_REG8(base + 0x63) = 0xA0;
    put16(base + 0x64, (kh_u16)(language | 0x0400 /* backlight level */));
}

static void fill_shared_area(void)
{
    if (kh_rom_present()) {
        /* Card header (HW_ROM_HEADER_BUF) and its first copy at 0x027FFA80. */
        kh_rom_read(0, (void *)KH_HW(0x027FFE00), 0x160);
        kh_rom_read(0, (void *)KH_HW(0x027FFA80), 0x160);
    }
    put32(0x027FFC00, 0x00000FC2);     /* card chip ID */
    put32(0x027FFC04, 0x00000FC2);
    put16(0x027FFC40, 1);              /* boot type: ROM */
    put32(0x027FFC20, kh_restart_parameter());
    put32(0x027FFC3C, 0);              /* VBlank counter (ARM7) */
    fill_owner_settings();
    put16(0x027FFCFA, 0x1041);         /* channels the radio may use: 1, 7, 13 */
    put16(0x027FFFA8, 0x6C00);         /* X, Y, debug released, pen up, hinge open */
    put32(0x027FFFB0, 0xFFFFFFFF);     /* free ARM9 lock IDs */
    put32(0x027FFFB4, 0xFFFFFFFF);
    put32(0x027FFFB8, 0xFFFFFFFF);     /* ARM7 lock IDs */
    put32(0x027FFFBC, 0xFFFFFFFF);
    put16(0x04000130, 0x03FF);         /* KEYINPUT: nothing pressed */
    put16(0x04000136, 0x007F);         /* EXTKEYIN (ARM7 view) */
}

static void crt0(void)
{
    put16(0x04000208, 0);                                  /* IME off */
    kh_memset((void *)KH_HW(0x027E0000), 0, 0x4000);       /* data TCM */
    kh_memset((void *)KH_HW(0x05000000), 0, 0x400);        /* palettes */
    for (kh_u32 i = 0; i < 0x400; i += 4)                  /* OAM: hidden */
        put32(0x07000000 + i, 0x200);
    for (int i = 0; kh_dtcm_autoload[i].size; i++)          /* autoload */
        kh_memcpy(kh_dtcm_autoload[i].dst, kh_dtcm_autoload[i].src, kh_dtcm_autoload[i].size);
    put32(0x02FFFF9C, 0);
    /* IRQ vector at the top of the data TCM. */
    put32(0x027E3FFC, (kh_u32)(unsigned long)OS_IrqHandler);
    if (kh_trace("boot"))
        kh_log("[boot] constructors\n");
    PanelState_NoOpD();
    PanelState_NoOpA();
    RunGlobalConstructors();
}

int kh_main(int argc, char **argv)
{
    if (argc > 1) {
        if (kh_rom_open(argv[1]))
            kh_fatal("cannot read the ROM %s", argv[1]);
        kh_backup_set_rom_path(argv[1]);
    } else {
        kh_log("kh_eu: no ROM given; the game stops at the first file it opens.\n"
               "usage: %s <your dump of the EU cartridge (BK9P)>\n", argv[0]);
    }
    kh_io_init();
    kh_vram_init();
    kh_gx_init();
    kh_time_init();
    kh_platform_start_tick();
    fill_shared_area();
    kh_arm7_init();
    kh_overlay_init();
    crt0();
    if (kh_trace("boot"))
        kh_log("[boot] main\n");
    main();
    kh_log("kh_eu: main returned\n");
    return 0;
}

/* Initial arena bounds. The DS values are main RAM, TCM and WRAM addresses
   the SDK returns as numbers; the host gives the same spans in kh_ds_space.
   The ITCM and shared WRAM arenas are empty: the host has no such memory. */
void *OS_GetInitArenaLo(int arena)
{
    switch (arena) {
    case 0: return (void *)KH_HW(0x020D9C40);  /* main */
    case 3: return (void *)KH_HW(0x02000000);  /* ITCM: empty */
    case 4: return (void *)KH_HW(0x027E0280);  /* data TCM */
    case 5: return (void *)KH_HW(0x027FF000);  /* shared */
    case 6: return (void *)KH_HW(0x03800000);  /* WRAM: empty */
    }
    return 0; /* main extended (debugger only) */
}

void *OS_GetInitArenaHi(int arena)
{
    switch (arena) {
    case 0: return (void *)KH_HW(0x023E0000);
    case 3: return (void *)KH_HW(0x02000000);
    case 4: return (void *)KH_HW(0x027E3780);  /* below the IRQ stack */
    case 5: return (void *)KH_HW(0x027FF680);
    case 6: return (void *)KH_HW(0x03800000);
    }
    return 0;
}
