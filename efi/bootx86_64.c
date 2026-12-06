/*
 * bootx86_64.c - LazarusOS EFI loader (stage 1)
 *
 * A freestanding UEFI application. It replaces GRUB: it finds kernel.elf on the
 * volume it was started from, loads the ELF64 segments at their physical
 * addresses, picks a GOP video mode, and hands control to the kernel in long
 * mode with a Multiboot2-format boot-information block. The kernel's existing
 * parse_multiboot2() therefore works unchanged; the handoff is the only thing
 * that differs from a GRUB boot (rdi = magic, rsi = info, long mode, no GRUB).
 *
 * Later stages grow this file into the "toolkit ROM": the part of the image
 * that stays resident and is what the Toolbox traps resolve against. Stage 1 is
 * just: load, describe the machine, jump.
 *
 * Deliberately has no libc and no gnu-efi dependency - the few UEFI structures
 * needed are declared below.
 */

#include <stdint.h>
#include <stddef.h>

typedef uint64_t UINTN;
typedef uint16_t CHAR16;
typedef void *EFI_HANDLE;
typedef UINTN EFI_STATUS;
#define EFIAPI __attribute__((ms_abi))
#define EFI_SUCCESS 0
#define EFI_ERR(x) ((UINTN)(x) | (1ULL << 63))
#define EFI_BUFFER_TOO_SMALL EFI_ERR(5)

typedef struct { uint32_t a; uint16_t b, c; uint8_t d[8]; } EFI_GUID;

typedef struct { uint64_t Signature; uint32_t Revision, HeaderSize, CRC32, Reserved; } EFI_TABLE_HEADER;

typedef struct {
    uint32_t Type; uint32_t Pad;
    uint64_t PhysicalStart, VirtualStart, NumberOfPages, Attribute;
} EFI_MEMORY_DESCRIPTOR;

struct EFI_SIMPLE_TEXT_OUTPUT;
typedef struct EFI_SIMPLE_TEXT_OUTPUT {
    void *Reset;
    EFI_STATUS (EFIAPI *OutputString)(struct EFI_SIMPLE_TEXT_OUTPUT *, const CHAR16 *);
    void *rest[8];
} EFI_SIMPLE_TEXT_OUTPUT;

typedef struct {
    EFI_TABLE_HEADER Hdr;
    void *RaiseTPL, *RestoreTPL;
    EFI_STATUS (EFIAPI *AllocatePages)(int type, int memtype, UINTN pages, uint64_t *addr);
    EFI_STATUS (EFIAPI *FreePages)(uint64_t addr, UINTN pages);
    EFI_STATUS (EFIAPI *GetMemoryMap)(UINTN *size, EFI_MEMORY_DESCRIPTOR *map, UINTN *key, UINTN *dsize, uint32_t *dver);
    EFI_STATUS (EFIAPI *AllocatePool)(int memtype, UINTN size, void **buf);
    EFI_STATUS (EFIAPI *FreePool)(void *buf);
    void *CreateEvent, *SetTimer, *WaitForEvent, *SignalEvent, *CloseEvent, *CheckEvent;
    void *InstallProtocolInterface, *ReinstallProtocolInterface, *UninstallProtocolInterface;
    EFI_STATUS (EFIAPI *HandleProtocol)(EFI_HANDLE, const EFI_GUID *, void **);
    void *Reserved, *RegisterProtocolNotify, *LocateHandle, *LocateDevicePath, *InstallConfigurationTable;
    void *LoadImage, *StartImage, *Exit, *UnloadImage;
    EFI_STATUS (EFIAPI *ExitBootServices)(EFI_HANDLE, UINTN key);
    void *GetNextMonotonicCount;
    EFI_STATUS (EFIAPI *Stall)(UINTN us);
    EFI_STATUS (EFIAPI *SetWatchdogTimer)(UINTN timeout, uint64_t code, UINTN dsize, CHAR16 *data);
    void *ConnectController, *DisconnectController, *OpenProtocol, *CloseProtocol, *OpenProtocolInformation;
    void *ProtocolsPerHandle;
    EFI_STATUS (EFIAPI *LocateHandleBuffer)(int searchType, const EFI_GUID *protocol, void *key, UINTN *count, EFI_HANDLE **buf);
    EFI_STATUS (EFIAPI *LocateProtocol)(const EFI_GUID *, void *reg, void **iface);
} EFI_BOOT_SERVICES;

typedef struct { EFI_GUID VendorGuid; void *VendorTable; } EFI_CONFIGURATION_TABLE;

typedef struct {
    EFI_TABLE_HEADER Hdr;
    CHAR16 *FirmwareVendor; uint32_t FirmwareRevision;
    EFI_HANDLE ConsoleInHandle; void *ConIn;
    EFI_HANDLE ConsoleOutHandle; EFI_SIMPLE_TEXT_OUTPUT *ConOut;
    EFI_HANDLE StandardErrorHandle; EFI_SIMPLE_TEXT_OUTPUT *StdErr;
    void *RuntimeServices; EFI_BOOT_SERVICES *BootServices;
    UINTN NumberOfTableEntries; EFI_CONFIGURATION_TABLE *ConfigurationTable;
} EFI_SYSTEM_TABLE;

typedef struct { uint32_t Revision; EFI_HANDLE ParentHandle; EFI_SYSTEM_TABLE *SystemTable; EFI_HANDLE DeviceHandle; } EFI_LOADED_IMAGE;

struct EFI_FILE;
typedef struct EFI_FILE {
    uint64_t Revision;
    EFI_STATUS (EFIAPI *Open)(struct EFI_FILE *, struct EFI_FILE **, const CHAR16 *, uint64_t mode, uint64_t attr);
    EFI_STATUS (EFIAPI *Close)(struct EFI_FILE *);
    void *Delete;
    EFI_STATUS (EFIAPI *Read)(struct EFI_FILE *, UINTN *size, void *buf);
    void *Write, *GetPosition, *SetPosition;
    EFI_STATUS (EFIAPI *GetInfo)(struct EFI_FILE *, const EFI_GUID *, UINTN *size, void *buf);
} EFI_FILE;

typedef struct {
    uint64_t Revision;
    EFI_STATUS (EFIAPI *OpenVolume)(void *, EFI_FILE **);
} EFI_SIMPLE_FS;

typedef struct { uint32_t R, G, B, X; } EFI_PIXEL_BITMASK;
typedef struct {
    uint32_t Version, HRes, VRes, PixelFormat;
    EFI_PIXEL_BITMASK Mask; uint32_t PixelsPerScanLine;
} EFI_GOP_INFO;
typedef struct {
    uint32_t MaxMode, Mode; EFI_GOP_INFO *Info; UINTN InfoSize;
    uint64_t FrameBufferBase; UINTN FrameBufferSize;
} EFI_GOP_MODE;
typedef struct EFI_GOP {
    EFI_STATUS (EFIAPI *QueryMode)(struct EFI_GOP *, uint32_t, UINTN *, EFI_GOP_INFO **);
    EFI_STATUS (EFIAPI *SetMode)(struct EFI_GOP *, uint32_t);
    void *Blt;
    EFI_GOP_MODE *Mode;
} EFI_GOP;

static const EFI_GUID GUID_BLOCK_IO    = {0x964E5B21, 0x6459, 0x11D2, {0x8E,0x39,0x00,0xA0,0xC9,0x69,0x72,0x3B}};
static const EFI_GUID GUID_GOP          = {0x9042a9de, 0x23dc, 0x4a38, {0x96,0xfb,0x7a,0xde,0xd0,0x80,0x51,0x6a}};
static const EFI_GUID GUID_ACPI20       = {0x8868e871, 0xe4f1, 0x11d3, {0xbc,0x22,0x00,0x80,0xc7,0x3c,0x50,0x81}};
static const EFI_GUID GUID_ACPI10       = {0xeb9d2d30, 0x2d88, 0x11d3, {0x9a,0x16,0x00,0x90,0x27,0x3f,0xc1,0x4d}};

typedef struct { uint32_t MediaId; uint8_t RemovableMedia, MediaPresent, LogicalPartition, ReadOnly, WriteCaching;
                 uint32_t BlockSize, IoAlign; uint64_t LastBlock; } EFI_BLOCK_IO_MEDIA;
typedef struct EFI_BLOCK_IO {
    uint64_t Revision; EFI_BLOCK_IO_MEDIA *Media; void *Reset;
    EFI_STATUS (EFIAPI *ReadBlocks)(struct EFI_BLOCK_IO *, uint32_t mediaId, uint64_t lba, UINTN size, void *buf);
} EFI_BLOCK_IO;

#ifndef LZ_GOP_W
#define LZ_GOP_W 1024              /* preferred video mode; override with -DLZ_GOP_W=.. -DLZ_GOP_H=.. */
#define LZ_GOP_H 768
#endif
#define AllocateMaxAddress 1
#define AllocateAddress    2
#define EfiLoaderData      2
#define EfiBootServicesData 4

/* ---- freestanding helpers (gcc may emit calls to these) ---- */
void *memcpy(void *d, const void *s, size_t n) { uint8_t *a = d; const uint8_t *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, size_t n) { uint8_t *a = d; while (n--) *a++ = (uint8_t)c; return d; }

static int guid_eq(const EFI_GUID *a, const EFI_GUID *b) {
    const uint8_t *x = (const uint8_t *)a, *y = (const uint8_t *)b;
    for (size_t i = 0; i < sizeof *a; i++) if (x[i] != y[i]) return 0;
    return 1;
}
static unsigned bits_set(uint32_t v) { unsigned n = 0; for (; v; v &= v - 1) n++; return n; }

/* ---- output: firmware console plus COM1, so a headless boot is observable ---- */
static EFI_SYSTEM_TABLE *ST;
/* ---- PRAM: the parameter RAM as an EFI variable (runtime services stay callable after ExitBootServices) ---- */
typedef struct {
    EFI_TABLE_HEADER Hdr;
    EFI_STATUS (EFIAPI *GetTime)(void *time, void *caps);
    void *SetTime, *GetWakeupTime, *SetWakeupTime, *SetVirtualAddressMap, *ConvertPointer;
    EFI_STATUS (EFIAPI *GetVariable)(const CHAR16 *name, const EFI_GUID *vendor, uint32_t *attrs, UINTN *size, void *data);
    void *GetNextVariableName;
    EFI_STATUS (EFIAPI *SetVariable)(const CHAR16 *name, const EFI_GUID *vendor, uint32_t attrs, UINTN size, const void *data);
    void *GetNextHighMonotonicCount;
    void (EFIAPI *ResetSystem)(int type, EFI_STATUS status, UINTN dataSize, void *data);
} EFI_RUNTIME_SERVICES;
static EFI_RUNTIME_SERVICES *g_rt;
static void EFIAPI reset_system(int type) { if (g_rt && g_rt->ResetSystem) g_rt->ResetSystem(type, 0, 0, 0); }   /* 0 cold, 1 warm, 2 shutdown */
static const EFI_GUID GUID_LZ_PRAM = {0x4C617A61, 0x7275, 0x734F, {0x50, 0x52, 0x41, 0x4D, 0x30, 0x30, 0x30, 0x31}};
static const CHAR16 kPramName[] = { 'P', 'R', 'A', 'M', 0 };
static int EFIAPI pram_load(uint8_t *buf) {
    if (!g_rt) return 0;
    UINTN sz = 256; uint32_t attr = 0;
    return !g_rt->GetVariable(kPramName, &GUID_LZ_PRAM, &attr, &sz, buf) && sz == 256;
}
typedef struct { uint16_t Year; uint8_t Month, Day, Hour, Minute, Second, Pad1; uint32_t Nanosecond; int16_t TimeZone; uint8_t Daylight, Pad2; } EFI_TIME;
static int EFIAPI time_get(uint16_t *y, uint8_t *mo, uint8_t *d, uint8_t *h, uint8_t *mi, uint8_t *s) {
    EFI_TIME t;
    if (!g_rt || g_rt->GetTime(&t, 0)) return 0;
    if (t.Year < 2000 || t.Month < 1 || t.Month > 12 || t.Day < 1 || t.Day > 31 || t.Hour > 23 || t.Minute > 59 || t.Second > 59) return 0;
    *y = t.Year; *mo = t.Month; *d = t.Day; *h = t.Hour; *mi = t.Minute; *s = t.Second;
    return 1;
}
static int pram_zap(void) {                       /* delete the variable: the next load finds none, so the defaults apply */
    if (!g_rt) return 0;
    return !g_rt->SetVariable(kPramName, &GUID_LZ_PRAM, 7, 0, (const void *)0);
}
static int EFIAPI pram_store(const uint8_t *buf) {
    if (!g_rt) return 0;
    return !g_rt->SetVariable(kPramName, &GUID_LZ_PRAM, 7 /* NV | BS | RT */, 256, buf);
}

static int g_quiet;     /* the startup card is on screen: messages go to the serial port only, not over it */
static int g_bs_gone;   /* firmware console mirrors to COM1 itself while boot services live */

static inline void outb(uint16_t p, uint8_t v) { __asm__ volatile("outb %0,%1" :: "a"(v), "Nd"(p)); }
static inline uint8_t inb(uint16_t p) { uint8_t v; __asm__ volatile("inb %1,%0" : "=a"(v) : "Nd"(p)); return v; }

static void serial_putc(char c) {
    for (int i = 0; i < 100000 && !(inb(0x3FD) & 0x20); i++) {}
    outb(0x3F8, (uint8_t)c);
}

static void say(const char *s) {
    CHAR16 buf[2] = {0, 0};
    for (; *s; s++) {
        if (g_bs_gone || g_quiet) { if (*s == '\n') serial_putc('\r'); serial_putc(*s); continue; }
        if (*s == '\n') { buf[0] = '\r'; ST->ConOut->OutputString(ST->ConOut, buf); }
        buf[0] = (CHAR16)(unsigned char)*s;
        ST->ConOut->OutputString(ST->ConOut, buf);
    }
}

static void say_hex(uint64_t v) {
    char b[19] = "0x0000000000000000";
    for (int i = 0; i < 16; i++) b[17 - i] = "0123456789abcdef"[(v >> (i * 4)) & 15];
    say(b);
}

/* ---- the boot chime: a G major chord, arpeggiated (the PC speaker is one voice), played just before the video mode is set ---- */
static void speaker_note(EFI_BOOT_SERVICES *BS, uint32_t hz, UINTN us) {
    uint32_t div = 1193182u / hz;
    outb(0x43, 0xB6); outb(0x42, (uint8_t)div); outb(0x42, (uint8_t)(div >> 8));
    outb(0x61, inb(0x61) | 3);
    BS->Stall(us);
    outb(0x61, inb(0x61) & ~3);
}
/* The real chime, through a Sound Blaster 16 if there is one (QEMU's -device sb16 at the usual 0x220): the
 * synthesized G major chord from boot_chime_data.h (22.05 kHz, 16-bit mono). ISA DMA reaches only the first
 * 16 MiB and must not cross a 128 KiB boundary, so the samples are copied into a page-aligned window the
 * firmware allocates below 16 MiB. Polled, no interrupts. Returns 1 if it played. */
#include "../src/SoundManager/boot_chime_data.h"
#define SB_BASE 0x220
static int sb_wait_write(void) { for (int i = 0; i < 100000; i++) if (!(inb(SB_BASE + 0xC) & 0x80)) return 1; return 0; }
static int sb_write(uint8_t v) { if (!sb_wait_write()) return 0; outb(SB_BASE + 0xC, v); return 1; }
static int sb16_chime(EFI_BOOT_SERVICES *BS) {
    outb(SB_BASE + 0x6, 1); BS->Stall(10); outb(SB_BASE + 0x6, 0);                            /* reset the DSP */
    int ready = 0; for (int i = 0; i < 20000 && !ready; i++) { if (inb(SB_BASE + 0xE) & 0x80) ready = (inb(SB_BASE + 0xA) == 0xAA); else BS->Stall(10); }
    if (!ready) return 0;
    uint64_t raw = 0xFFFFFF;                                                                    /* anywhere at or below 16 MiB - 1 */
    if (BS->AllocatePages(AllocateMaxAddress, EfiBootServicesData, 64, &raw)) return 0;         /* 256 KiB, so a 128 KiB-aligned window fits */
    uint64_t buf = (raw + 0x1FFFF) & ~0x1FFFFull;
    if (buf + BOOT_CHIME_DATA_SIZE > 0x1000000 || buf + BOOT_CHIME_DATA_SIZE > raw + 64 * 4096) { BS->FreePages(raw, 64); return 0; }
    for (uint32_t k = 0; k < BOOT_CHIME_DATA_SIZE; k++) ((volatile uint8_t *)buf)[k] = gBootChimePCM[k];
    /* 16-bit DMA, channel 5 (the second controller's channel 1): addresses and counts are in words */
    uint32_t words = BOOT_CHIME_DATA_SIZE / 2;
    outb(0xD4, 0x05);                                                                           /* mask channel 5 */
    outb(0xD8, 0xFF);                                                                           /* clear the flip-flop */
    outb(0xD6, 0x49);                                                                           /* single, read (memory to device), channel 1 of DMA2 */
    outb(0xC4, (uint8_t)((buf >> 1) & 0xFF)); outb(0xC4, (uint8_t)((buf >> 9) & 0xFF));         /* word address */
    outb(0x8B, (uint8_t)((buf >> 16) & 0xFF));                                                  /* page */
    outb(0xC6, (uint8_t)((words - 1) & 0xFF)); outb(0xC6, (uint8_t)(((words - 1) >> 8) & 0xFF)); /* word count - 1 */
    outb(0xD4, 0x01);                                                                           /* unmask channel 5 */
    int ok = sb_write(0xD1)                                                                     /* speaker on */
          && sb_write(0x41) && sb_write((uint8_t)(BOOT_CHIME_SAMPLE_RATE >> 8)) && sb_write((uint8_t)BOOT_CHIME_SAMPLE_RATE)
          && sb_write(0xB0) && sb_write(0x10)                                                   /* 16-bit, single cycle, signed mono */
          && sb_write((uint8_t)((words - 1) & 0xFF)) && sb_write((uint8_t)(((words - 1) >> 8) & 0xFF));
    if (ok) BS->Stall((UINTN)((uint64_t)words * 1000000 / BOOT_CHIME_SAMPLE_RATE) + 60000);    /* the length of the chime */
    (void)inb(SB_BASE + 0xF);                                                                   /* acknowledge the 16-bit interrupt */
    sb_write(0xD3);                                                                             /* speaker off */
    outb(0xD4, 0x05);                                                                           /* mask channel 5 again */
    BS->FreePages(raw, 64);
    return ok;
}

/* Cmd+Opt+P+R (Win+Alt+P+R): the keys held through the chime are still queued in the firmware's console input;
 * if both P and R arrive with Alt and the logo key down, the parameter RAM is zapped. */
typedef struct { uint16_t ScanCode, UnicodeChar; } EFI_INPUT_KEY;
typedef struct { EFI_INPUT_KEY Key; uint32_t KeyShiftState; uint8_t KeyToggleState; } EFI_KEY_DATA;
typedef struct EFI_TEXT_INPUT_EX {
    EFI_STATUS (EFIAPI *Reset)(struct EFI_TEXT_INPUT_EX *, uint8_t);
    EFI_STATUS (EFIAPI *ReadKeyStrokeEx)(struct EFI_TEXT_INPUT_EX *, EFI_KEY_DATA *);
} EFI_TEXT_INPUT_EX;
static const EFI_GUID GUID_TEXT_INPUT_EX = {0xdd9e7534, 0x7762, 0x4698, {0x8c, 0x14, 0xf5, 0x85, 0x17, 0xa6, 0x25, 0xaa}};
static void check_pram_zap(EFI_BOOT_SERVICES *BS) {
    EFI_TEXT_INPUT_EX *ex = 0;
    if (BS->HandleProtocol(ST->ConsoleInHandle, &GUID_TEXT_INPUT_EX, (void **)&ex) || !ex) return;
    int p = 0, r = 0;
    for (int i = 0; i < 400; i++) {                                    /* what is queued now, then 200 ms more */
        EFI_KEY_DATA k;
        if (ex->ReadKeyStrokeEx(ex, &k)) { BS->Stall(500); continue; }
        int alt = (k.KeyShiftState & 0x30) != 0, logo = (k.KeyShiftState & 0xC0) != 0;
        uint16_t c = k.Key.UnicodeChar | 0x20;                          /* fold to lower case */
        if (alt && logo && c == 'p') p = 1;
        if (alt && logo && c == 'r') r = 1;
        if (p && r) break;
    }
    if (p && r && pram_zap()) say("PRAM zapped (Win+Alt+P+R)\n");
}

#include "Platform/PRAM.h"
/* ---- virtio, in the loader: the same drivers the kernel uses (src/Platform/x86_64/virtio_*.c), on the firmware's memory ---- */
extern uint64_t (*shim_alloc)(size_t pages);
extern void (*shim_free)(uint64_t addr, size_t pages);
extern void (*shim_say)(const char *s);
int VirtioSnd_Probe(void); int VirtioSnd_Play(const void *pcm, uint32_t bytes); void VirtioSnd_Drain(void);
static EFI_BOOT_SERVICES *g_vbs;
static uint64_t shim_alloc_pages(size_t pages) { uint64_t a = 0; if (g_vbs->AllocatePages(0, EfiBootServicesData, pages, &a)) return 0; memset((void *)a, 0, pages << 12); return a; }
static void shim_free_pages(uint64_t a, size_t pages) { g_vbs->FreePages(a, pages); }
static void virtio_loader_init(EFI_BOOT_SERVICES *BS) { g_vbs = BS; shim_alloc = shim_alloc_pages; shim_free = shim_free_pages; shim_say = say; }

/* The chime through virtio-sound: 44.1 kHz 16-bit stereo is what the driver plays, so the 22.05 kHz mono samples are doubled and duplicated. */
static int virtio_chime(EFI_BOOT_SERVICES *BS) {
    (void)BS;
    if (!VirtioSnd_Probe()) return 0;
    uint32_t n = BOOT_CHIME_DATA_SIZE / 2, bytes = n * 8;
    int16_t *pcm = (int16_t *)(uintptr_t)shim_alloc_pages((bytes + 4095) >> 12);
    if (!pcm) return 0;
    const int16_t *src = (const int16_t *)gBootChimePCM;
    for (uint32_t i = 0; i < n; i++) for (int k = 0; k < 4; k++) pcm[i * 4 + k] = src[i];
    int ok = VirtioSnd_Play(pcm, bytes) == 0;
    VirtioSnd_Drain();
    shim_free_pages((uint64_t)(uintptr_t)pcm, (bytes + 4095) >> 12);
    return ok;
}

static void boot_chime(EFI_BOOT_SERVICES *BS) {
    if (virtio_chime(BS)) return;       /* virtio-sound, the same chord: QEMU and other virtual machines */
    if (sb16_chime(BS)) return;         /* the real chord, through a Sound Blaster 16 */
    speaker_note(BS, 392, 110000);      /* G4 - the PC speaker's version: the chord as an arpeggio */
    speaker_note(BS, 494, 110000);      /* B4 */
    speaker_note(BS, 587, 110000);      /* D5 */
    speaker_note(BS, 784, 450000);      /* G5, held */
}

/* ---- video: set up first, so the screen shows life while the volume is read ---- */
static struct { uint64_t addr; uint32_t w, h, pitch, fmt; EFI_PIXEL_BITMASK mask; int ok; } g_fb = { 0, 0, 0, 0, 3, {0, 0, 0, 0}, 0 };
static EFI_GOP *g_gop;

/* Any other display the firmware drives (OVMF's virtio-gpu GOP is the second monitor): PRAM's remembered size for it if the
 * firmware offers that mode, then the classic 50% grey, so every screen has life before the kernel starts. The kernel
 * then takes the device over with its own driver. (Blit-only: no framebuffer to hand on, so this is a splash only.) */
typedef EFI_STATUS (EFIAPI *EFI_LOCATE_HANDLE)(int type, const EFI_GUID *guid, void *key, UINTN *size, EFI_HANDLE *buf);
typedef EFI_STATUS (EFIAPI *EFI_GOP_BLT)(EFI_GOP *, void *, int op, UINTN sx, UINTN sy, UINTN dx, UINTN dy, UINTN w, UINTN h, UINTN delta);
static void second_monitors(EFI_BOOT_SERVICES *BS) {
    EFI_HANDLE hs[16]; UINTN sz = sizeof hs;
    if (((EFI_LOCATE_HANDLE)BS->LocateHandle)(2, &GUID_GOP, 0, &sz, hs)) return;
    uint32_t w2 = 0, h2 = 0;
    { uint8_t pr[256]; uint8_t sum = 0;
      if (pram_load(pr) && pr[0] == 'L' && pr[1] == 'Z' && pr[2] == 'P' && pr[3] == 'R') {
          for (int i = 0; i < 256; i++) if (i != kPramChecksum) sum = (uint8_t)(sum + pr[i]);
          if ((uint8_t)(0 - sum) == pr[kPramChecksum]) { w2 = pr[kPramMonitor2W] | (uint32_t)pr[kPramMonitor2W + 1] << 8; h2 = pr[kPramMonitor2H] | (uint32_t)pr[kPramMonitor2H + 1] << 8; }
      } }
    for (UINTN i = 0; i < sz / sizeof(EFI_HANDLE); i++) {
        EFI_GOP *g = 0;
        if (BS->HandleProtocol(hs[i], &GUID_GOP, (void **)&g) || !g || g == g_gop || (g->Mode->FrameBufferBase && g->Mode->FrameBufferBase == g_fb.addr)) continue;
        if (g->Mode->Info->PixelFormat != 3) continue;                /* a blit-only display is a virtio-gpu; the console splitter mirrors the main screen */
        for (uint32_t m = 0; w2 && m < g->Mode->MaxMode; m++) {
            UINTN isz; EFI_GOP_INFO *inf;
            if (!g->QueryMode(g, m, &isz, &inf) && inf->HRes == w2 && inf->VRes == h2) { if (m != g->Mode->Mode) g->SetMode(g, m); break; }
        }
        uint32_t grey = 0x00808080;
        ((EFI_GOP_BLT)g->Blt)(g, &grey, 0, 0, 0, 0, 0, g->Mode->Info->HRes, g->Mode->Info->VRes, 0);
        say("second display "); say_hex(g->Mode->Info->HRes); say("x"); say_hex(g->Mode->Info->VRes); say("\n");
    }
}

/* Whatever the firmware supports. The kernel draws into a linear 32-bit framebuffer at any size, so
 * the mode is chosen from what the firmware offers: the design size (1024x768) if it is there,
 * otherwise the firmware's own current mode (usually the panel's native one), and only if that
 * cannot be drawn into directly (blit-only), the largest mode that can. */
#include "Platform/PRAM.h"
static void video_init(EFI_BOOT_SERVICES *BS) {
    EFI_GOP *gop = 0;
    virtio_loader_init(BS);
    boot_chime(BS);
    check_pram_zap(BS);                  /* the keys held through the chime */
    uint64_t fb_addr = 0; uint32_t fb_w = 0, fb_h = 0, fb_pitch = 0, fb_fmt = 3;
    EFI_PIXEL_BITMASK fb_mask = {0, 0, 0, 0};
    if (!BS->LocateProtocol(&GUID_GOP, 0, (void **)&gop) && gop) {
        /* PRAM remembers the resolution: the main screen's size chosen last time wins over the built-in default */
        uint32_t want_w = LZ_GOP_W, want_h = LZ_GOP_H;
        { uint8_t pr[256]; uint8_t sum = 0;
          if (pram_load(pr) && pr[0] == 'L' && pr[1] == 'Z' && pr[2] == 'P' && pr[3] == 'R') {
              for (int i = 0; i < 256; i++) if (i != kPramChecksum) sum = (uint8_t)(sum + pr[i]);
              uint32_t pw = pr[kPramMainW] | (uint32_t)pr[kPramMainW + 1] << 8, ph = pr[kPramMainH] | (uint32_t)pr[kPramMainH + 1] << 8;
              if ((uint8_t)(0 - sum) == pr[kPramChecksum] && pw && ph) { want_w = pw; want_h = ph; say("PRAM: main screen "); say_hex(pw); say("x"); say_hex(ph); say("\n"); }
          } }
        uint32_t cur = gop->Mode->Mode, best = cur, bigMode = cur; int found = 0;
        uint64_t bigArea = 0;
        say("GOP modes ("); say_hex(gop->Mode->MaxMode); say("), current "); say_hex(cur); say(":\n");
        for (uint32_t m = 0; m < gop->Mode->MaxMode; m++) {
            UINTN isz; EFI_GOP_INFO *inf;
            if (gop->QueryMode(gop, m, &isz, &inf)) continue;
            say("  "); say_hex(m); say(": "); say_hex(inf->HRes); say("x"); say_hex(inf->VRes); say(" fmt "); say_hex(inf->PixelFormat); say("\n");
            if (inf->PixelFormat >= 3) continue;                 /* blit-only: no framebuffer to draw into */
            if (inf->HRes == want_w && inf->VRes == want_h && !found) { best = m; found = 1; }
            uint64_t area = (uint64_t)inf->HRes * inf->VRes;
            if (area > bigArea) { bigArea = area; bigMode = m; }
        }
        if (!found) {
            UINTN isz; EFI_GOP_INFO *cinf;
            if (!gop->QueryMode(gop, cur, &isz, &cinf) && cinf->PixelFormat < 3) best = cur;   /* keep the firmware's mode */
            else best = bigMode;                                                                /* else the largest usable one */
        }
        if (best != gop->Mode->Mode) gop->SetMode(gop, best);
        EFI_GOP_INFO *gi = gop->Mode->Info;
        fb_addr = gop->Mode->FrameBufferBase; fb_w = gi->HRes; fb_h = gi->VRes;
        fb_pitch = gi->PixelsPerScanLine * 4; fb_fmt = gi->PixelFormat; fb_mask = gi->Mask;
        say("GOP "); say_hex(fb_w); say("x"); say_hex(fb_h); say(" fb "); say_hex(fb_addr); say("\n");
    } else {
        say("no GOP - kernel will run without a framebuffer\n");
    }
    g_gop = gop;
    g_fb.addr = fb_addr; g_fb.w = fb_w; g_fb.h = fb_h; g_fb.pitch = fb_pitch; g_fb.fmt = fb_fmt; g_fb.mask = fb_mask;
    g_fb.ok = (fb_addr && fb_fmt < 3);
    second_monitors(BS);
}

/* The boot splash: the classic 50% grey (a one-pixel black/white checkerboard) with a sun in the
 * middle - the smiling sun once the System is found and valid, the sad sun if loading fails. */
#include "LoaderServices.h"
#include "BootCard.h"
extern const uint8_t lz_pict_start[], lz_pict_end[];            /* PICT -16506 (pict_blob.S) */

static uint32_t fb_pack(uint8_t r, uint8_t g, uint8_t b) {
    if (g_fb.fmt == 0) return r | (uint32_t)g << 8 | (uint32_t)b << 16;               /* RGBX */
    if (g_fb.fmt == 1) return b | (uint32_t)g << 8 | (uint32_t)r << 16;               /* BGRX */
    uint32_t v = 0;                                                                    /* bitmask */
    if (g_fb.mask.R) v |= ((uint32_t)r * ((1u << bits_set(g_fb.mask.R)) - 1) / 255) << __builtin_ctz(g_fb.mask.R);
    if (g_fb.mask.G) v |= ((uint32_t)g * ((1u << bits_set(g_fb.mask.G)) - 1) / 255) << __builtin_ctz(g_fb.mask.G);
    if (g_fb.mask.B) v |= ((uint32_t)b * ((1u << bits_set(g_fb.mask.B)) - 1) / 255) << __builtin_ctz(g_fb.mask.B);
    return v;
}

static void splash_field(int black) {
    if (!g_fb.ok) return;
    uint32_t w = fb_pack(255, 255, 255), k = fb_pack(0, 0, 0);
    for (uint32_t y = 0; y < g_fb.h; y++) {
        uint32_t *row = (uint32_t *)(g_fb.addr + (uint64_t)y * g_fb.pitch);
        for (uint32_t x = 0; x < g_fb.w; x++) row[x] = black ? k : (((x ^ y) & 1) ? w : k);
    }
}

/* The grey checkerboard, right away: the screen is alive while the volume is read, and the loader's messages go to
 * the serial port only (failures show the Sad Sun). The card follows once the System file has been read. */
static void splash_backdrop(void) {
    if (!g_fb.ok) return;
    BootCardFB f = { (uint8_t *)g_fb.addr, g_fb.pitch, g_fb.w, g_fb.h, fb_pack, 0, 0 };
    bc_checker(&f);
    g_quiet = 1;
}

/* Stage 1 of the startup screen: the card with its caption on the grey checkerboard. The caption comes from the
 * System file (STR -20242); NULL draws the built-in "Welcome to LazarusOS" (a System with no such string). */
static void splash_card(const char *caption) {
    if (!g_fb.ok) return;
    BootCardFB f = { (uint8_t *)g_fb.addr, g_fb.pitch, g_fb.w, g_fb.h, fb_pack, 0, 0 };
    bc_checker(&f);
    bc_card(&f, lz_pict_start, (uint32_t)(lz_pict_end - lz_pict_start), caption ? caption : "Welcome to LazarusOS", 1, -1);
    g_quiet = 1;
}

#include "sadsun.c"
#include "syserror.c"
static LoaderServices g_services = { LOADER_SERVICES_MAGIC, 6, sizeof(LoaderServices), 0, sad_sun, lz_pict_start, 0, 0, system_error, pram_load, pram_store, time_get, reset_system };

static void die(const char *msg, EFI_STATUS st) {
    say("\nLAZARUS: FATAL: "); say(msg);
    if (st) { say(" (status "); say_hex(st); say(")"); }
    say("\n");
    /* the Sad Sun: row one is the firmware status (or 0xDEAD0000), row two identifies the failure
     * (a hash of the message, so each failure shows its own code) */
    uint32_t h = 2166136261u;
    for (const char *p = msg; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
    sad_sun(st ? (uint32_t)st : 0xDEAD0000u, h);
}

/* ---- ELF64 ---- */
typedef struct { uint8_t ident[16]; uint16_t type, machine; uint32_t version; uint64_t entry, phoff, shoff;
                 uint32_t flags; uint16_t ehsize, phentsize, phnum, shentsize, shnum, shstrndx; } Elf64_Ehdr;
typedef struct { uint32_t type, flags; uint64_t offset, vaddr, paddr, filesz, memsz, align; } Elf64_Phdr;

/* ---- Toolbox ROM: a flat image (the "Toolbox ROM" file in the System Folder) ---- */
typedef struct { uint32_t magic, version; uint64_t base, file_end, mem_end, table; } RomImageHeader;
#include "ToolboxROM_BootExt.h"
#define TOOLBOX_ROM_MAGIC   0x4D525A4Cu
#define MB2_TAG_TOOLBOX_ROM 0x4C5A5201u
#define MB2_TAG_SYSTEM_FORK 0x4C5A5202u
#define MB2_TAG_EXTENSIONS  0x4C5A5204u   /* shared-library files from System Folder:Extensions, both forks: see include/ToolboxROM.h */

/* ---- Multiboot2 info builder ---- */
#define MB2_MAGIC 0x36d76289u
typedef struct { uint8_t *base, *p; } MB2;

static void *mb2_tag(MB2 *m, uint32_t type, uint32_t size) {
    uint32_t *t = (uint32_t *)m->p;
    t[0] = type; t[1] = size;
    m->p += (size + 7) & ~7u;
    return t;
}

typedef struct { uint64_t base, len; uint32_t type, zero; } MB2_MMAP_ENTRY;

static uint8_t g_unused;

/* ---- the Volume partition: HFS+ (Mac OS Extended), read with the shared driver ---- */
#include "FS/hfsplus.h"
static HPVol g_vol;
static uint8_t g_bounce[256 * 1024] __attribute__((aligned(4096)));

/* The 'shlb' and 'INIT' files of System Folder:Extensions, collected for the kernel (see 1c in efi_main). */
static BootExtension g_ext[BOOT_EXT_MAX]; static uint32_t g_ext_count;
static size_t cstrlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
static bool ext_cb(void *u, const HPEntry *e) {
    (void)u;
    if (e->isFolder || (e->type != 0x73686C62u /* 'shlb' */ && e->type != 0x494E4954u /* 'INIT' */) || g_ext_count >= BOOT_EXT_MAX || cstrlen(e->name) > 31) return true;
    BootExtension *x = &g_ext[g_ext_count];
    memset(x, 0, sizeof *x); memcpy(x->name, e->name, cstrlen(e->name) + 1);
    x->type = e->type; x->creator = e->creator; x->folder = BOOT_FOLDER_EXTENSIONS;
    for (int fork = 0; fork < 2; fork++) {
        uint64_t sz = fork ? e->rsrcFork.logicalSize : e->dataFork.logicalSize;
        if (!sz || sz > (16u << 20)) continue;
        uint64_t a = 0xFFFFFFFFULL;
        if (ST->BootServices->AllocatePages(AllocateMaxAddress, EfiLoaderData, (sz + 0xFFF) >> 12, &a)) return true;
        if (HP_ReadFork(&g_vol, e, fork == 1, 0, (void *)a, sz) != (int64_t)sz) return true;
        if (fork) { x->rsrc_addr = a; x->rsrc_size = sz; } else { x->data_addr = a; x->data_size = sz; }
    }
    g_ext_count++;
    return true;
}

/* The pictures of System Folder:Appearance:Desktop Pictures: any file up to 16 MB, handed over like the libraries (data fork only). */
static bool pic_cb(void *u, const HPEntry *e) {
    (void)u;
    if (e->isFolder || e->name[0] == '.' || g_ext_count >= BOOT_EXT_MAX || cstrlen(e->name) > 31) return true;
    uint64_t sz = e->dataFork.logicalSize;
    if (!sz || sz > (16u << 20)) return true;
    BootExtension *x = &g_ext[g_ext_count];
    memset(x, 0, sizeof *x); memcpy(x->name, e->name, cstrlen(e->name) + 1);
    x->type = e->type; x->creator = e->creator; x->folder = BOOT_FOLDER_PICTURES;
    uint64_t a = 0xFFFFFFFFULL;
    if (ST->BootServices->AllocatePages(AllocateMaxAddress, EfiLoaderData, (sz + 0xFFF) >> 12, &a)) return true;
    if (HP_ReadFork(&g_vol, e, false, 0, (void *)a, sz) != (int64_t)sz) return true;
    x->data_addr = a; x->data_size = sz;
    g_ext_count++;
    return true;
}

/* Block-read callback over a UEFI BlockIo handle: any byte offset/length, bounced through aligned blocks. */
static int bio_read(void *ctx, uint64_t off, void *buf, uint32_t len) {
    EFI_BLOCK_IO *b = ctx;
    uint32_t bs = b->Media->BlockSize;
    uint8_t *dst = buf;
    if (bs == 0 || bs > sizeof g_bounce) return -1;
    while (len) {
        uint64_t lba = off / bs; uint32_t within = (uint32_t)(off % bs);
        uint32_t nblocks = (within + len + bs - 1) / bs, maxb = (uint32_t)(sizeof g_bounce / bs);
        if (nblocks > maxb) nblocks = maxb;
        if (lba + nblocks > b->Media->LastBlock + 1) return -1;
        if (b->ReadBlocks(b, b->Media->MediaId, lba, (UINTN)nblocks * bs, g_bounce)) return -1;
        uint32_t avail = nblocks * bs - within, n = len < avail ? len : avail;
        memcpy(dst, g_bounce + within, n);
        dst += n; off += n; len -= n;
    }
    return 0;
}

/* Finds the first block device holding an HFS+ volume. */
static int find_hfsplus_volume(EFI_BOOT_SERVICES *BS) {
    UINTN count = 0; EFI_HANDLE *handles = 0;
    if (BS->LocateHandleBuffer(2 /*ByProtocol*/, &GUID_BLOCK_IO, 0, &count, &handles) || !handles) return 0;
    for (UINTN i = 0; i < count; i++) {
        EFI_BLOCK_IO *bio;
        if (BS->HandleProtocol(handles[i], &GUID_BLOCK_IO, (void **)&bio) || !bio || !bio->Media) continue;
        if (!bio->Media->MediaPresent) continue;
        if (HP_Mount(&g_vol, bio_read, bio, 0)) return 1;
    }
    return 0;
}

static void dump_free(void) {
    UINTN sz = 0, key, ds; uint32_t dv; EFI_MEMORY_DESCRIPTOR *m;
    ST->BootServices->GetMemoryMap(&sz, 0, &key, &ds, &dv);
    sz += 8 * ds;
    if (ST->BootServices->AllocatePool(EfiLoaderData, sz, (void **)&m)) return;
    if (ST->BootServices->GetMemoryMap(&sz, m, &key, &ds, &dv)) return;
    for (UINTN i = 0; i < sz / ds; i++) {
        EFI_MEMORY_DESCRIPTOR *d = (EFI_MEMORY_DESCRIPTOR *)((uint8_t *)m + i * ds);
        if (d->Type != 7 || d->PhysicalStart >= 0x40000000ULL) continue;
        say("  "); say_hex(d->PhysicalStart); say(" +"); say_hex(d->NumberOfPages << 12); say("\n");
    }
}

/* ---- reading the System file's resource fork (the classic format) ---- */
static uint32_t rf32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint16_t rf16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }

/* Finds resource (type, id) in a resource fork; returns its data and length, or 0. */
static const uint8_t *rf_find(const uint8_t *f, uint64_t n, uint32_t type, int16_t id, uint32_t *len) {
    if (n < 256) return 0;
    uint32_t dOff = rf32(f), mOff = rf32(f + 4), mLen = rf32(f + 12);
    if ((uint64_t)mOff + mLen > n || mLen < 30) return 0;
    const uint8_t *m = f + mOff, *t = m + rf16(m + 24);
    int nt = (int16_t)rf16(t) + 1;
    for (int i = 0; i < nt; i++) {
        const uint8_t *te = t + 2 + 8 * i;
        if (rf32(te) != type) continue;
        int cnt = rf16(te + 4) + 1;
        for (int j = 0; j < cnt; j++) {
            const uint8_t *re = t + rf16(te + 6) + 12 * j;
            if ((int16_t)rf16(re) != id) continue;
            uint32_t off = rf32(re + 4) & 0xFFFFFF;
            if ((uint64_t)dOff + off + 4 > n) return 0;
            *len = rf32(f + dOff + off);
            return f + dOff + off + 4;
        }
    }
    return 0;
}

EFI_STATUS EFIAPI efi_main(EFI_HANDLE image, EFI_SYSTEM_TABLE *st_)
{
    ST = st_; g_rt = (EFI_RUNTIME_SERVICES *)st_->RuntimeServices;
    EFI_BOOT_SERVICES *BS = ST->BootServices;
    EFI_STATUS st;
    (void)g_unused;

    BS->SetWatchdogTimer(0, 0, 0, 0);   /* firmware resets us after 5 min otherwise */
    outb(0x3F9, 0); outb(0x3FB, 0x80); outb(0x3F8, 3); outb(0x3F9, 0); outb(0x3FB, 3);   /* COM1 38400 8N1 */

    say("LazarusOS EFI loader (bootx86_64)\n");
    video_init(BS);
    splash_backdrop();
    int card_drawn = 0;                       /* the startup card is drawn once the System file is read: its caption is a System string */

    /* 1. Find the Volume partition (HFS+) and its blessed System Folder. The EFI System Partition
     * we were started from is FAT and holds only this loader; the OS lives on the HFS+ volume. */
    if (!find_hfsplus_volume(BS)) die("no HFS+ (Mac OS Extended) volume found", 0);
    uint32_t blessed = HP_BlessedFolderID(&g_vol);
    HPEntry vroot;
    HP_GetByID(&g_vol, HP_ROOT_FOLDER, &vroot);
    say("HFS+ volume \""); say(vroot.name); say("\", blessed System Folder CNID "); say_hex(blessed); say("\n");
    if (!blessed) die("the HFS+ volume has no blessed System Folder", 0);

    /* 1b. The System file: a suitcase whose resource fork is the System resource file. Its 'sysv'
     * resource says which system this is, and its 'boot' resource names the kernel and the ROM. */
    uint64_t sysfork_addr = 0, sysfork_size = 0;
    char kernel_name[64] = "Lazarus Kernel", rom_name[64] = "Toolbox ROM";
    {
        HPEntry se;
        if (HP_LookupChild(&g_vol, blessed, "System", &se) && !se.isFolder && se.rsrcFork.logicalSize > 0) {
            uint64_t sz = se.rsrcFork.logicalSize;
            uint64_t a = 0xFFFFFFFFULL;
            if ((st = BS->AllocatePages(AllocateMaxAddress, EfiLoaderData, (sz + 0xFFF) >> 12, &a)))
                die("no memory for the System resource fork", st);
            if (HP_ReadFork(&g_vol, &se, true, 0, (void *)a, sz) != (int64_t)sz) die("cannot read the System resource fork", 0);
            sysfork_addr = a; sysfork_size = sz;
            say("System resource fork: "); say_hex(sz); say(" bytes\n");

            /* sysv 0: u16 version, Pascal build string, then 'LZ64' for a LazarusOS x86_64 System */
            uint32_t vl; const uint8_t *sv = rf_find((const uint8_t *)a, sz, 0x73797376u /* 'sysv' */, 0, &vl);
            uint32_t tag = 0;                                  /* what this System says it is: 'LZ64', 'PPC ', 'M68K', ... */
            if (sv && vl >= 3 && (uint32_t)(3 + sv[2]) + 4 <= vl) tag = rf32(sv + 3 + sv[2]);
            if (tag != 0x4C5A3634u /* 'LZ64' */) {
                /* A System file for another CPU (68k System 6/7, PowerPC Mac OS 9, ...) or with no 'sysv'.
                 * Classic Sad Mac code words: 0F = "System software exception", 03 = "illegal / unsupported
                 * CPU instruction set" - anyone who knows the old codes reads it at a glance. */
                say("\nLAZARUS: the System file is not for this CPU: LazarusOS x86_64 needs a System with sysv tag 'LZ64'");
                if (sv) { char t[5] = { (char)(tag >> 24), (char)(tag >> 16), (char)(tag >> 8), (char)tag, 0 }; say(" (found '"); say(t); say("')"); }
                say("\n");
                sad_sun(0x0000000Fu, 0x00000003u);
            }
            say("System version: "); { char b2[40]; uint32_t k = sv[2] < 39 ? sv[2] : 39; memcpy(b2, sv + 3, k); b2[k] = 0; say(b2); } say("\n");

            /* STR -20242: the stage 1 caption, read straight from the System file */
            {
                uint32_t cl; const uint8_t *cs = rf_find((const uint8_t *)a, sz, 0x53545220u /* 'STR ' */, -20242, &cl);
                char cap[96];
                if (cs && cl >= 1 && cs[0] && cs[0] < sizeof cap && (uint32_t)cs[0] + 1 <= cl) { memcpy(cap, cs + 1, cs[0]); cap[cs[0]] = 0; say("startup caption (STR -20242): "); say(cap); say("\n"); splash_card(cap); }
                else splash_card(0);
                card_drawn = 1;
            }

            /* boot 1: u16 version, u16 flags, u32 boot screen colour, Pascal kernel name, Pascal ROM name */
            uint32_t bl; const uint8_t *bt = rf_find((const uint8_t *)a, sz, 0x626F6F74u /* 'boot' */, 1, &bl);
            if (bt && bl > 9 && rf16(bt) == 1) {
                uint32_t o = 8; uint8_t kl = bt[o];
                if (o + 1 + kl < bl && kl < 63) {
                    memcpy(kernel_name, bt + o + 1, kl); kernel_name[kl] = 0; o += 1 + kl;
                    uint8_t rl = o < bl ? bt[o] : 0;
                    if (rl && o + 1 + rl <= bl && rl < 63) { memcpy(rom_name, bt + o + 1, rl); rom_name[rl] = 0; }
                }
            }
        } else {
            say("System file has no resource fork (the ROM will use its built-in resources)\n");
        }
    }

    if (!card_drawn) splash_card(0);          /* no System resource fork: the built-in caption */

    /* 1c. The shared libraries ('shlb' files in System Folder:Extensions): both forks of each go to memory,
     * and the kernel (whose file system is still in RAM) seeds its Extensions folder with them. */
    {
        HPEntry ef;
        if (HP_LookupChild(&g_vol, blessed, "Extensions", &ef) && ef.isFolder) {
            HP_Enumerate(&g_vol, ef.id, ext_cb, NULL);
            say("shared libraries: "); say_hex(g_ext_count); say("\n");
        }
        HPEntry ap, dp;
        if (HP_LookupChild(&g_vol, blessed, "Appearance", &ap) && ap.isFolder && HP_LookupChild(&g_vol, ap.id, "Desktop Pictures", &dp) && dp.isFolder) {
            HP_Enumerate(&g_vol, dp.id, pic_cb, NULL);
            say("wallpapers on the volume: "); say_hex(g_ext_count);  say("\n");
        }
    }

    /* 2. Load the kernel from the System Folder, segment by segment, straight to its load address. */
    HPEntry ke;
    if (!HP_LookupChild(&g_vol, blessed, kernel_name, &ke) || ke.isFolder) die("System Folder has no kernel file (see the System file's boot resource)", 0);
    say(kernel_name); say(": "); say_hex(ke.dataFork.logicalSize); say(" bytes\n");
    Elf64_Ehdr ehdr, *eh = &ehdr;
    if (HP_ReadFork(&g_vol, &ke, false, 0, &ehdr, sizeof ehdr) != (int64_t)sizeof ehdr) die("cannot read the kernel", 0);
    if (eh->ident[0] != 0x7f || eh->ident[1] != 'E' || eh->ident[2] != 'L' || eh->ident[3] != 'F')
        die("Lazarus Kernel is not an ELF file", 0);
    if (eh->ident[4] != 2 || eh->machine != 62)
        die("Lazarus Kernel is not x86_64 ELF64", 0);
    if (eh->phnum == 0 || eh->phnum > 16 || eh->phentsize != sizeof(Elf64_Phdr)) die("Lazarus Kernel has odd program headers", 0);

    Elf64_Phdr ph[16];
    if (HP_ReadFork(&g_vol, &ke, false, eh->phoff, ph, (uint64_t)eh->phnum * sizeof(Elf64_Phdr)) != (int64_t)(eh->phnum * sizeof(Elf64_Phdr)))
        die("cannot read the kernel's program headers", 0);
    uint64_t lo = ~0ULL, hi = 0;
    for (int i = 0; i < eh->phnum; i++) {
        if (ph[i].type != 1 /*PT_LOAD*/ || ph[i].memsz == 0) continue;
        if (ph[i].paddr < lo) lo = ph[i].paddr;
        if (ph[i].paddr + ph[i].memsz > hi) hi = ph[i].paddr + ph[i].memsz;
    }
    if (lo >= hi) die("Lazarus Kernel has no loadable segments", 0);
    lo &= ~0xFFFULL; hi = (hi + 0xFFF) & ~0xFFFULL;
    /* One contiguous claim: the image is a single identity-mapped span. */
    uint64_t claim = lo;
    if ((st = BS->AllocatePages(AllocateAddress, EfiLoaderData, (hi - lo) >> 12, &claim))) {
        say("kernel span "); say_hex(lo); say(" - "); say_hex(hi); say("\nfree conventional memory:\n");
        dump_free();
        die("cannot claim the kernel's load address (firmware owns part of that range)", st);
    }
    for (int i = 0; i < eh->phnum; i++) {
        if (ph[i].type != 1 || ph[i].memsz == 0) continue;
        memset((void *)ph[i].paddr, 0, ph[i].memsz);
        if (HP_ReadFork(&g_vol, &ke, false, ph[i].offset, (void *)ph[i].paddr, ph[i].filesz) != (int64_t)ph[i].filesz)
            die("cannot read a kernel segment", 0);
    }

    /* 2b. The Toolbox ROM, also from the System Folder, to the address it was linked for. */
    HPEntry re;
    if (!HP_LookupChild(&g_vol, blessed, rom_name, &re) || re.isFolder) die("System Folder has no ROM file (see the System file's boot resource)", 0);
    RomImageHeader rhdr;
    if (HP_ReadFork(&g_vol, &re, false, 0, &rhdr, sizeof rhdr) != (int64_t)sizeof rhdr || rhdr.magic != TOOLBOX_ROM_MAGIC)
        die("\"Toolbox ROM\" is missing or corrupt", 0);
    const RomImageHeader *rh = &rhdr;
    {
        uint64_t rbase = rh->base & ~0xFFFULL;
        uint64_t rend = (rh->mem_end + 0xFFF) & ~0xFFFULL;
        uint64_t rclaim = rbase;
        if ((st = BS->AllocatePages(AllocateAddress, EfiLoaderData, (rend - rbase) >> 12, &rclaim)))
            die("cannot claim the Toolbox ROM's load address", st);
        memset((void *)rh->base, 0, rh->mem_end - rh->base);
        uint64_t want = rh->file_end - rh->base;
        if (want > re.dataFork.logicalSize) want = re.dataFork.logicalSize;
        if (HP_ReadFork(&g_vol, &re, false, 0, (void *)rh->base, want) != (int64_t)want) die("cannot read the Toolbox ROM", 0);
        say("Toolbox ROM: "); say_hex(rh->base); say(" +"); say_hex(rh->mem_end - rh->base); say("\n");
    }
    uint64_t entry = eh->entry;
    say("entry "); say_hex(entry); say("\n");

    /* 3. Video was set up at the start (see video_init). */
    EFI_GOP *gop = g_gop;
    (void)gop;
    uint64_t fb_addr = g_fb.addr; uint32_t fb_w = g_fb.w, fb_h = g_fb.h, fb_pitch = g_fb.pitch, fb_fmt = g_fb.fmt;
    EFI_PIXEL_BITMASK fb_mask = g_fb.mask;

    /* 4. Boot-info block, below 4 GiB so a 32-bit-clean kernel can reach it. */
    uint64_t info_addr = 0xFFFFFFFFULL;
    const UINTN INFO_PAGES = 16;
    if ((st = BS->AllocatePages(AllocateMaxAddress, EfiLoaderData, INFO_PAGES, &info_addr))) die("no memory for boot info", st);
    memset((void *)info_addr, 0, INFO_PAGES << 12);
    MB2 mb = { (uint8_t *)info_addr, (uint8_t *)info_addr + 8 };

    { const char name[] = "LazarusOS EFI"; char *t = mb2_tag(&mb, 2, 8 + sizeof name); memcpy(t + 8, name, sizeof name); }
    { const char cmd[] = ""; char *t = mb2_tag(&mb, 1, 8 + sizeof cmd); memcpy(t + 8, cmd, sizeof cmd); }
    { uint8_t *t = mb2_tag(&mb, MB2_TAG_TOOLBOX_ROM, 16); *(uint64_t *)(t + 8) = rh->base; }
    g_services.startup_pict_size = (uint32_t)(lz_pict_end - lz_pict_start);
    if ((uint64_t)&g_services < 0x100000000ULL) {          /* the kernel maps the low 4 GiB: the loader's routines must live there */
        uint8_t *t = mb2_tag(&mb, MB2_TAG_LOADER_SERVICES, 16); *(uint64_t *)(t + 8) = (uint64_t)&g_services;
    }
    if (g_ext_count) {
        /* the arena the picture decoders work in (claimed after the kernel's fixed address): up to 128 MB, down to 24 */
        for (uint64_t mb = 128; mb >= 24 && g_ext_count < BOOT_EXT_MAX; mb /= 2) {
            uint64_t a = 0xFFFFFFFFULL;
            if (ST->BootServices->AllocatePages(AllocateMaxAddress, EfiLoaderData, (mb << 20) >> 12, &a)) continue;
            BootExtension *ax = &g_ext[g_ext_count++];
            memset(ax, 0, sizeof *ax); memcpy(ax->name, "Image Arena", 12); ax->folder = BOOT_FOLDER_ARENA; ax->data_addr = a; ax->data_size = mb << 20;
            break;
        }
        uint8_t *t = mb2_tag(&mb, MB2_TAG_EXTENSIONS, 8 + 8 + g_ext_count * sizeof(BootExtension));
        *(uint32_t *)(t + 8) = g_ext_count;
        memcpy(t + 16, g_ext, g_ext_count * sizeof(BootExtension));
    }
    if (sysfork_addr) { uint8_t *t = mb2_tag(&mb, MB2_TAG_SYSTEM_FORK, 24); *(uint64_t *)(t + 8) = sysfork_addr; *(uint64_t *)(t + 16) = sysfork_size; }

    if (fb_addr && fb_fmt < 3) {
        uint8_t *t = mb2_tag(&mb, 8, 38);
        *(uint64_t *)(t + 8) = fb_addr; *(uint32_t *)(t + 16) = fb_pitch;
        *(uint32_t *)(t + 20) = fb_w; *(uint32_t *)(t + 24) = fb_h;
        t[28] = 32; t[29] = 1;               /* bpp, type 1 = direct RGB */
        uint8_t rp, rs, gp, gs, bp, bs;
        if (fb_fmt == 0)      { rp = 0;  rs = 8; gp = 8; gs = 8; bp = 16; bs = 8; }   /* RGBX */
        else if (fb_fmt == 1) { rp = 16; rs = 8; gp = 8; gs = 8; bp = 0;  bs = 8; }   /* BGRX */
        else {
            rp = (uint8_t)__builtin_ctz(fb_mask.R); rs = (uint8_t)bits_set(fb_mask.R);
            gp = (uint8_t)__builtin_ctz(fb_mask.G); gs = (uint8_t)bits_set(fb_mask.G);
            bp = (uint8_t)__builtin_ctz(fb_mask.B); bs = (uint8_t)bits_set(fb_mask.B);
        }
        t[32] = rp; t[33] = rs; t[34] = gp; t[35] = gs; t[36] = bp; t[37] = bs;
    }

    for (UINTN i = 0; i < ST->NumberOfTableEntries; i++) {
        EFI_CONFIGURATION_TABLE *c = &ST->ConfigurationTable[i];
        if (guid_eq(&c->VendorGuid, &GUID_ACPI20) || guid_eq(&c->VendorGuid, &GUID_ACPI10)) {
            uint8_t *rsdp = c->VendorTable;
            uint32_t len = rsdp[15] >= 2 ? *(uint32_t *)(rsdp + 20) : 20;
            uint8_t *t = mb2_tag(&mb, rsdp[15] >= 2 ? 15 : 14, 8 + len);
            memcpy(t + 8, rsdp, len);
            if (rsdp[15] >= 2) break;        /* prefer ACPI 2.0 */
        }
    }

    /* Reserve the slots whose contents depend on the final memory map. */
    uint32_t *meminfo = mb2_tag(&mb, 4, 16);
    uint8_t *mmap_tag = mb.p;

    /* 5. Memory map + ExitBootServices. Nothing may allocate between GetMemoryMap and Exit. */
    UINTN msize = 0, mkey, dsize; uint32_t dver;
    BS->GetMemoryMap(&msize, 0, &mkey, &dsize, &dver);
    msize += 64 * dsize;                            /* room for the map to grow between the calls below */
    UINTN mcap = msize;                             /* what the buffer really holds; every call is offered all of it */
    EFI_MEMORY_DESCRIPTOR *map;
    if ((st = BS->AllocatePool(EfiLoaderData, mcap, (void **)&map))) die("no memory for memory map", st);
    for (int tries = 0; ; tries++) {
        UINTN sz = mcap;
        if ((st = BS->GetMemoryMap(&sz, map, &mkey, &dsize, &dver))) die("GetMemoryMap failed", st);
        msize = sz;
        st = BS->ExitBootServices(image, mkey);
        if (!st) break;                             /* a stale key just means the map changed: fetch it again */
        if (tries > 4) die("ExitBootServices failed", st);
    }
    g_bs_gone = 1;   /* boot services are gone: no firmware calls, no console. COM1 only from here. */

    UINTN n = msize / dsize;
    MB2_MMAP_ENTRY *me = (MB2_MMAP_ENTRY *)(mmap_tag + 16);
    uint32_t count = 0; uint64_t upper_kb = 0;
    for (UINTN i = 0; i < n; i++) {
        EFI_MEMORY_DESCRIPTOR *d = (EFI_MEMORY_DESCRIPTOR *)((uint8_t *)map + i * dsize);
        uint32_t t;
        switch (d->Type) {
            case 7: case 3: case 4: t = 1; break;       /* conventional, boot services code/data */
            case 9:                  t = 3; break;       /* ACPI reclaim */
            case 10:                 t = 4; break;       /* ACPI NVS */
            default:                 t = 2; break;       /* loader (our kernel + info), runtime, MMIO... */
        }
        uint64_t base = d->PhysicalStart, len = d->NumberOfPages << 12;
        if (count && me[count - 1].type == t && me[count - 1].base + me[count - 1].len == base) {
            me[count - 1].len += len;                    /* coalesce neighbours */
        } else {
            me[count].base = base; me[count].len = len; me[count].type = t; me[count].zero = 0;
            count++;
        }
        if (t == 1 && base >= 0x100000 && base < 0x100000000ULL) {
            uint64_t e = base + len; if (e > 0x100000000ULL) e = 0x100000000ULL;
            upper_kb += (e - base) >> 10;
        }
    }
    uint32_t msz = 16 + count * 24;
    ((uint32_t *)mmap_tag)[0] = 6; ((uint32_t *)mmap_tag)[1] = msz;
    ((uint32_t *)mmap_tag)[2] = 24; ((uint32_t *)mmap_tag)[3] = 0;
    mb.p = mmap_tag + ((msz + 7) & ~7u);
    meminfo[2] = 640; meminfo[3] = upper_kb > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)upper_kb;

    mb2_tag(&mb, 0, 8);                                  /* END */
    *(uint32_t *)info_addr = (uint32_t)(mb.p - mb.base);
    *(uint32_t *)(info_addr + 4) = 0;

    say("JMP\n");

    __asm__ volatile(
        "cli\n\t"
        "cld\n\t"
        "jmp *%%rax\n\t"
        :: "D"((uint64_t)MB2_MAGIC), "S"(info_addr), "a"(entry)
        : "memory");
    __builtin_unreachable();
}

#include "../src/FS/hfsplus/hfsplus.c"
