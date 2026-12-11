/*
 * rom_main.c - Toolbox ROM: image header, export table, host glue
 *
 * Everything the ROM needs from the kernel arrives through RomHost; the
 * Memory Manager sources are compiled unmodified and see ordinary functions
 * (serial_puts, LMGetSysZone, ...) that forward to the host here.
 */
#include "ToolboxROM.h"
#include "math.h"
#include "FileManager.h"
#include "PS2Controller.h"
#include "rom/rom_main.h"
#include "stdio.h"

static const RomHost *g_host __attribute__((used));
_Static_assert(offsetof(RomHost, serial_logf) == 24, "serial_logf shim hard-codes this offset");

/* ---- host forwarders: the names the Memory Manager sources expect ---- */
void serial_puts(const char *s)        { if (g_host) g_host->serial_puts(s); }
void serial_putchar(char c)            { if (g_host) g_host->serial_putchar(c); }

/* The kernel's serial_logf is variadic and SysV like us, so forward the call
 * through the host's function pointer with a va_list-free tail call shim. */
__attribute__((naked)) void serial_logf([[maybe_unused]] SystemLogModule m, [[maybe_unused]] SystemLogLevel l, [[maybe_unused]] const char *fmt, ...)
{
    /* g_host->serial_logf lives at a fixed offset; jump with the original args untouched. */
    __asm__ volatile(
        "movq g_host(%rip), %rax\n\t"
        "testq %rax, %rax\n\t"
        "jz 1f\n\t"
        "movq 24(%rax), %rax\n\t"
        "jmp *%rax\n"
        "1: ret\n\t");
}

UInt32 LMGetApplZone(void)        { return g_host->LMGetApplZone(); }
UInt32 LMGetMemTop(void)          { return g_host->LMGetMemTop(); }
UInt32 LMGetSysZone(void)         { return g_host->LMGetSysZone(); }
void   LMSetApplZone(UInt32 v)    { g_host->LMSetApplZone(v); }
void   LMSetMemTop(UInt32 v)      { g_host->LMSetMemTop(v); }
void   LMSetSysZone(UInt32 v)     { g_host->LMSetSysZone(v); }

/* File Manager forwarders for the Resource Manager. */
OSErr FSClose(FileRefNum r)                                  { return g_host->FSClose(r); }
OSErr FSOpenRF(ConstStr255Param n, VolumeRefNum v, FileRefNum* r) { return g_host->FSOpenRF(n, v, r); }
OSErr FSRead(FileRefNum r, UInt32* c, void* b)               { return g_host->FSRead(r, c, b); }
OSErr FSSetFPos(FileRefNum r, UInt16 m, SInt32 o)            { return g_host->FSSetFPos(r, m, o); }


void BlockMove(const void* src, void* dst, long n)           { if (n > 0) memmove(dst, src, (size_t)n); }

void RegisterControlType(SInt16 procID, ControlDefProcPtr defProc) { g_host->RegisterControlType(procID, defProc); }
uint32_t pack_color(uint8_t r, uint8_t g, uint8_t b) { return g_host->pack_color(r, g, b); }

/* Kernel services QuickDraw reaches for. */
void GetMouse(Point* p)                 { g_host->GetMouse(p); }
void InvalidateCursor(void)             { g_host->InvalidateCursor(); }
Boolean IsMenuTrackingNew(void)         { return g_host->IsMenuTrackingNew(); }
double atan2(double y, double x)        { return g_host->atan2(y, x); }
double cos(double x)                    { return g_host->cos(x); }
double sin(double x)                    { return g_host->sin(x); }
double sqrt(double x)                   { double r; __asm__("sqrtsd %1, %0" : "=x"(r) : "x"(x)); return r; }
int abs(int v)                          { return v < 0 ? -v : v; }

/* The display, as the loader reported it. QuickDraw draws through these. */
void*    framebuffer;
uint32_t fb_width, fb_height, fb_pitch;
uint32_t desk_width, desk_height;
static void rom_set_framebuffer(void* base, uint32_t w, uint32_t h, uint32_t pitch, uint32_t dw, uint32_t dh) {
    framebuffer = base; fb_width = w; fb_height = h; fb_pitch = pitch; desk_width = dw; desk_height = dh;
}

/* QuickDraw's globals live here: the ROM owns them and the kernel links to them. */
QDGlobals qd;

void uart_flush(void)                            { }   /* the serial path is synchronous */

void serial_printf(const char* fmt, ...) {
    char buf[256];
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    g_host->vsnprintf(buf, sizeof buf, fmt, ap);
    __builtin_va_end(ap);
    if (g_host) g_host->serial_puts(buf);
}

int snprintf(char* str, size_t size, const char* fmt, ...) {
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    int n = g_host->vsnprintf(str, size, fmt, ap);
    __builtin_va_end(ap);
    return n;
}
uint8_t hal_inb(uint16_t port)         { return g_host->hal_inb(port); }
void hal_outb(uint16_t port, uint8_t v) { g_host->hal_outb(port, v); }

uint32_t g_total_memory_kb;       /* set by the kernel before InitMemoryManager */

static void rom_init(const RomHost *host) { g_host = host; }

/* The System file's resource fork handed over by the loader (see ToolboxROM.h), or NULL. */
const void *rom_boot_system_fork(uint32_t *size) {
    if (!g_host || !g_host->system_fork) return 0;
    *size = g_host->system_fork_size;
    return g_host->system_fork;
}

/* ---- the table ---- */
static const ToolboxROM rom_table = {
    .magic = TOOLBOX_ROM_MAGIC,
    .version = TOOLBOX_ROM_VERSION,
    .table_size = sizeof(ToolboxROM),
    .rom_init = rom_init,
    .total_memory_kb = &g_total_memory_kb,
    .memory_init = InitMemoryManager,
    .set_framebuffer = rom_set_framebuffer,
#define ROM_INIT(ret, name, params, args) .name = name,
    ROM_EXPORTS(ROM_INIT)
#undef ROM_INIT
};

/* ---- image header: first bytes of the flat binary ---- */
extern char __rom_base[], __rom_file_end[], __rom_mem_end[];

__attribute__((section(".rom_header"), used))
const RomImageHeader rom_image_header = {
    .magic = TOOLBOX_ROM_MAGIC,
    .version = TOOLBOX_ROM_VERSION,
    .base = (uint64_t)(uintptr_t)__rom_base,
    .file_end = (uint64_t)(uintptr_t)__rom_file_end,
    .mem_end = (uint64_t)(uintptr_t)__rom_mem_end,
    .table = &rom_table,
};
