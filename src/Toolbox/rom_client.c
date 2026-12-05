/*
 * rom_client.c - kernel side of the Toolbox ROM (x86_64 EFI boot)
 *
 * Finds the ROM through the loader's boot-info tag, hands it its host
 * services, and defines the ROM-resident routines under their original names
 * as thunks through the table - so no caller changes when a manager moves
 * into the ROM.
 */
#include "LoaderServices.h"
#include "ToolboxROM.h"
#include "ToolboxROM_BootExt.h"
#include "CPU/LowMemGlobals.h"
#include "multiboot.h"

extern void serial_puts(const char *s);
extern void serial_putchar(char c);
extern void serial_logf(SystemLogModule module, SystemLogLevel level, const char *fmt, ...);
extern uint32_t g_total_memory_kb;

extern OSErr FSClose(FileRefNum refNum);
extern OSErr FSOpenRF(ConstStr255Param fileName, VolumeRefNum vRefNum, FileRefNum* refNum);
extern OSErr FSRead(FileRefNum refNum, UInt32* count, void* buffer);
extern OSErr FSSetFPos(FileRefNum refNum, UInt16 posMode, SInt32 posOffset);
extern void RegisterControlType(SInt16 procID, ControlDefProcPtr defProc);
extern uint8_t hal_inb(uint16_t port);
extern void hal_outb(uint16_t port, uint8_t value);
extern uint32_t pack_color(uint8_t r, uint8_t g, uint8_t b);
extern void GetMouse(Point* mouseLoc);
extern void InvalidateCursor(void);
extern Boolean IsMenuTrackingNew(void);
extern Boolean Appearance_IsMonochrome(void);
extern double atan2(double y, double x);
extern double cos(double x);
extern double sin(double x);

static const ToolboxROM *g_rom;

static void rom_panic(const char *why) {
    serial_puts("\nTOOLBOX ROM: FATAL: ");
    serial_puts(why);
    serial_puts("\n");
    for (;;) __asm__ volatile("cli; hlt");
}

static RomHost g_host = {
    .version = TOOLBOX_ROM_VERSION,
    .serial_puts = serial_puts,
    .serial_putchar = serial_putchar,
    .serial_logf = serial_logf,
    .LMGetApplZone = LMGetApplZone, .LMGetMemTop = LMGetMemTop, .LMGetSysZone = LMGetSysZone,
    .LMSetApplZone = LMSetApplZone, .LMSetMemTop = LMSetMemTop, .LMSetSysZone = LMSetSysZone,
    .FSClose = FSClose, .FSOpenRF = FSOpenRF, .FSRead = FSRead, .FSSetFPos = FSSetFPos,
    .RegisterControlType = RegisterControlType,
    .hal_inb = hal_inb, .hal_outb = hal_outb,
    .pack_color = pack_color,
    .vsnprintf = vsnprintf,
    .GetMouse = GetMouse, .InvalidateCursor = InvalidateCursor, .IsMenuTrackingNew = IsMenuTrackingNew, .IsMonochrome = Appearance_IsMonochrome,
    .atan2 = atan2, .cos = cos, .sin = sin,
};

const BootExtension *g_boot_extensions; uint32_t g_boot_extension_count;

/* Called first thing from boot_main, before anything can allocate. */
void rom_client_boot(uint32_t magic, uint32_t *mb2_info) {
    if (magic != MULTIBOOT2_BOOTLOADER_MAGIC || !mb2_info) rom_panic("not booted by the LazarusOS loader");
    struct multiboot_tag *tag = (struct multiboot_tag *)((uint8_t *)mb2_info + 8);
    /* The loader's resident routines (the Sad Sun) for SadSun_Crash. */
    for (struct multiboot_tag *t = tag; t->type != 0; t = (struct multiboot_tag *)((uint8_t *)t + ((t->size + 7) & ~7u))) {
        if (t->type == MB2_TAG_LOADER_SERVICES) {
            extern const LoaderServices *g_loader_services;
            const LoaderServices *ls = (const LoaderServices *)(uintptr_t)*(uint64_t *)((uint8_t *)t + 8);
            if (ls && ls->magic == LOADER_SERVICES_MAGIC && ls->size >= sizeof *ls) g_loader_services = ls;
        }
    }

    /* The shared-library files the loader read from System Folder:Extensions. */
    for (struct multiboot_tag *t = tag; t->type != 0; t = (struct multiboot_tag *)((uint8_t *)t + ((t->size + 7) & ~7u))) {
        if (t->type == 0x4C5A5204u /* MB2_TAG_EXTENSIONS */) {
            extern const BootExtension *g_boot_extensions; extern uint32_t g_boot_extension_count;
            g_boot_extension_count = *(uint32_t *)((uint8_t *)t + 8);
            g_boot_extensions = (const BootExtension *)((uint8_t *)t + 16);
        }
    }

    /* The System file's resource fork, if the loader found one, goes to the ROM before it starts. */
    for (struct multiboot_tag *t = tag; t->type != 0; t = (struct multiboot_tag *)((uint8_t *)t + ((t->size + 7) & ~7u))) {
        if (t->type == MB2_TAG_SYSTEM_FORK) {
            g_host.system_fork = (const void *)(uintptr_t)*(uint64_t *)((uint8_t *)t + 8);
            g_host.system_fork_size = (uint32_t)*(uint64_t *)((uint8_t *)t + 16);
        }
    }
    while (tag->type != 0 /* END */) {
        if (tag->type == MB2_TAG_TOOLBOX_ROM) {
            const RomImageHeader *h = (const RomImageHeader *)(uintptr_t)*(uint64_t *)((uint8_t *)tag + 8);
            if (h->magic != TOOLBOX_ROM_MAGIC || h->version != TOOLBOX_ROM_VERSION) rom_panic("bad ROM header");
            g_rom = h->table;
            if (g_rom->magic != TOOLBOX_ROM_MAGIC || g_rom->table_size != sizeof(ToolboxROM)) rom_panic("ROM table mismatch");
            extern void rom_imports_install(void);
            rom_imports_install();   /* the ROM's calls back into kernel services */
            g_rom->rom_init(&g_host);
            serial_puts("ROM: Toolbox ROM v1 attached\n");
            return;
        }
        tag = (struct multiboot_tag *)((uint8_t *)tag + ((tag->size + 7) & ~7u));
    }
    rom_panic("loader supplied no Toolbox ROM");
}

#define ROM_THUNK(ret, name, params, args) \
    ret name params { return g_rom->name args; }
ROM_EXPORTS(ROM_THUNK)
#undef ROM_THUNK

void InitMemoryManager(void) {
    *g_rom->total_memory_kb = g_total_memory_kb;   /* the ROM only logs it, but keep it truthful */
    g_rom->memory_init();
}

/* Tell the ROM where the display is (QuickDraw draws through it). Call after the
 * boot-info has been parsed and before anything draws. */
void rom_client_sync_display(void) {
    extern void* framebuffer;
    extern uint32_t fb_width, fb_height, fb_pitch, desk_width, desk_height;
    if (!desk_width || !desk_height) { desk_width = fb_width; desk_height = fb_height; }
    if (g_rom && g_rom->set_framebuffer) g_rom->set_framebuffer(framebuffer, fb_width, fb_height, fb_pitch, desk_width, desk_height);
}
