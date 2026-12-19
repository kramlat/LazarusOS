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

#include "efi.h"
#include "rsrcfork.h"
#include "fatkernel.h"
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

static const CHAR16 kDbgName[] = { 'L', 'Z', 'D', 'E', 'B', 'U', 'G', 0 };
static int EFIAPI debug_store(const char *text, uint32_t len) {
    if (!g_rt || len > 8192) return 0;
    return !g_rt->SetVariable(kDbgName, &GUID_LZ_PRAM, 7, len, text);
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
int Hda_Probe(void); int Hda_Play(const void *pcm, uint32_t bytes); void Hda_Drain(void);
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

/* The same chime through the board's High Definition Audio codec (real hardware): 48 kHz 16-bit stereo, from the 22.05 kHz mono FM samples. */
static int hda_chime(EFI_BOOT_SERVICES *BS) {
    if (!Hda_Probe()) return 0;
    uint32_t n = BOOT_CHIME_DATA_SIZE / 2, frames = (uint32_t)((uint64_t)n * 48000 / BOOT_CHIME_SAMPLE_RATE), bytes = frames * 4;
    int16_t *pcm = (int16_t *)(uintptr_t)shim_alloc_pages((bytes + 4095) >> 12);
    if (!pcm) return 0;
    const int16_t *src = (const int16_t *)gBootChimePCM;
    for (uint32_t i = 0; i < frames; i++) { uint32_t s = (uint32_t)((uint64_t)i * BOOT_CHIME_SAMPLE_RATE / 48000); if (s >= n) s = n - 1; pcm[2 * i] = pcm[2 * i + 1] = src[s]; }
    int ok = Hda_Play(pcm, bytes) == 0;
    Hda_Drain();
    shim_free_pages((uint64_t)(uintptr_t)pcm, (bytes + 4095) >> 12);
    (void)BS;
    return ok;
}

static void boot_chime(EFI_BOOT_SERVICES *BS) {
    if (virtio_chime(BS)) return;
    if (hda_chime(BS)) return;          /* the real chord through the board's HD Audio codec */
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
static LoaderServices g_services = { LOADER_SERVICES_MAGIC, 7, sizeof(LoaderServices), 0, sad_sun, lz_pict_start, 0, 0, system_error, pram_load, pram_store, time_get, reset_system, debug_store };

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
#define MB2_TAG_EXTENSIONS  0x4C5A5204u   /* the image arena: see include/ToolboxROM_BootExt.h */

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

/* Memory the loader reserves for the picture decoders (the kernel's heap is small): the one record of the boot extension tag. */
static BootExtension g_ext[BOOT_EXT_MAX]; static uint32_t g_ext_count;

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


/* \LZDEBUG.TXT on the EFI System Partition (FAT: any computer reads it), written by the loader on every boot, while the firmware's disk
 * drivers are still alive: this boot's PCI inventory, then the previous run's kernel log (the kernel left it in NVRAM; once the kernel
 * runs, the firmware's disk access is gone and its own USB/disk drivers may not work yet). */
#include "pci.h"
int pci_scan(pci_device_t *devs, int max);
static const EFI_GUID GUID_LOADED_IMAGE = {0x5B1B31A1, 0x9562, 0x11D2, {0x8E,0x3F,0x00,0xA0,0xC9,0x69,0x72,0x3B}};
static const EFI_GUID GUID_SIMPLE_FS    = {0x964E5B22, 0x6459, 0x11D2, {0x8E,0x39,0x00,0xA0,0xC9,0x69,0x72,0x3B}};
static char g_dbgbuf[8192 + 20000];
static int dbg_cat(int n, const char *t) { while (*t && n < (int)sizeof g_dbgbuf - 1) g_dbgbuf[n++] = *t++; return n; }
static int dbg_hex(int n, uint32_t v, int digits) { for (int i = digits - 1; i >= 0 && n < (int)sizeof g_dbgbuf - 1; i--) g_dbgbuf[n++] = "0123456789abcdef"[(v >> (i * 4)) & 15]; return n; }
static void debug_dump_to_esp(EFI_BOOT_SERVICES *BS, EFI_HANDLE image) {
    int n = 0;
    n = dbg_cat(n, "== LazarusOS loader: PCI functions seen by the firmware stage (bus:slot.func vendor:device class) ==\n");
    static pci_device_t devs[PCI_MAX_SCAN];
    int c = pci_scan(devs, PCI_MAX_SCAN);
    for (int i = 0; i < c && i < PCI_MAX_SCAN; i++) {
        n = dbg_hex(n, devs[i].bus, 2); n = dbg_cat(n, ":"); n = dbg_hex(n, devs[i].slot, 2); n = dbg_cat(n, "."); n = dbg_hex(n, devs[i].func, 1);
        n = dbg_cat(n, " "); n = dbg_hex(n, devs[i].vendor_id, 4); n = dbg_cat(n, ":"); n = dbg_hex(n, devs[i].device_id, 4);
        n = dbg_cat(n, " class "); n = dbg_hex(n, devs[i].class_code, 2); n = dbg_hex(n, devs[i].subclass, 2); n = dbg_hex(n, devs[i].prog_if, 2);
        n = dbg_cat(n, "\n");
    }
    n = dbg_cat(n, "\n== kernel log of the previous run (empty if it never got that far) ==\n");
    static char kl[8192]; UINTN sz = sizeof kl; uint32_t attr = 0;
    if (g_rt && !g_rt->GetVariable(kDbgName, &GUID_LZ_PRAM, &attr, &sz, kl) && sz) {
        for (UINTN i = 0; i < sz && n < (int)sizeof g_dbgbuf - 1; i++) g_dbgbuf[n++] = kl[i];
        g_rt->SetVariable(kDbgName, &GUID_LZ_PRAM, 0, 0, (const void *)0);        /* one report per run */
    }
    EFI_LOADED_IMAGE *li = 0; EFI_SIMPLE_FS *fs = 0; EFI_FILE *root = 0, *f = 0;
    if (BS->HandleProtocol(image, &GUID_LOADED_IMAGE, (void **)&li) || !li) return;
    if (BS->HandleProtocol(li->DeviceHandle, &GUID_SIMPLE_FS, (void **)&fs) || !fs) return;
    if (fs->OpenVolume(fs, &root) || !root) return;
    static const CHAR16 nm[] = { 'L','Z','D','E','B','U','G','.','T','X','T', 0 };
    if (!root->Open(root, &f, nm, 3, 0) && f) f->Delete(f);          /* start from an empty file */
    f = 0;
    if (!root->Open(root, &f, nm, 0x8000000000000003ULL, 0) && f) {
        UINTN w = (UINTN)n; f->Write(f, &w, g_dbgbuf); f->Close(f);
        say("debug report written to \\LZDEBUG.TXT on the EFI System Partition\n");
    }
    root->Close(root);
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
    debug_dump_to_esp(BS, image);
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
     * resource says which system this is, and its 'boot' resource names the ROM; its data fork is the kernel. */
    uint64_t sysfork_addr = 0, sysfork_size = 0;
    char rom_name[64] = "Toolbox ROM";
    HPEntry se;       /* the System file: its data fork is the kernel (Lazarus Kernel), its resource fork the System resources */
    if (!HP_LookupChild(&g_vol, blessed, "System", &se) || se.isFolder || !se.dataFork.logicalSize) die("the System Folder has no System file with a kernel in its data fork", 0);
    {
        if (se.rsrcFork.logicalSize > 0) {
            uint64_t sz = se.rsrcFork.logicalSize;
            uint64_t a = 0xFFFFFFFFULL;
            if ((st = BS->AllocatePages(AllocateMaxAddress, EfiLoaderData, (sz + 0xFFF) >> 12, &a)))
                die("no memory for the System resource fork", st);
            if (HP_ReadFork(&g_vol, &se, true, 0, (void *)a, sz) != (int64_t)sz) die("cannot read the System resource fork", 0);
            sysfork_addr = a; sysfork_size = sz;
            say("System resource fork: "); say_hex(sz); say(" bytes\n");

            /* sysv 0: u16 version, Pascal build string, then 'LZFT' for a fat LazarusOS System (the kernel file holds a slice per CPU) */
            uint32_t vl; const uint8_t *sv = rf_find((const uint8_t *)a, sz, 0x73797376u /* 'sysv' */, 0, &vl);
            uint32_t tag = 0;                                  /* what this System says it is: 'LZFT', 'PPC ', 'M68K', ... */
            if (sv && vl >= 3 && (uint32_t)(3 + sv[2]) + 4 <= vl) tag = rf32(sv + 3 + sv[2]);
            if (tag != 0x4C5A4654u /* 'LZFT' */) {
                /* A System file for another CPU (68k System 6/7, PowerPC Mac OS 9, ...) or with no 'sysv'.
                 * Classic Sad Mac code words: 0F = "System software exception", 03 = "illegal / unsupported
                 * CPU instruction set" - anyone who knows the old codes reads it at a glance. */
                say("\nLAZARUS: the System file is not for this CPU: LazarusOS needs a System with sysv tag 'LZFT'");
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

            /* boot 1: u16 version (2), u16 flags, u32 boot screen colour, Pascal ROM name */
            uint32_t bl; const uint8_t *bt = rf_find((const uint8_t *)a, sz, 0x626F6F74u /* 'boot' */, 1, &bl);
            if (bt && bl > 9 && rf16(bt) == 2) {
                uint8_t rl = bt[8];
                if (rl && 9u + rl <= bl && rl < 63) { memcpy(rom_name, bt + 9, rl); rom_name[rl] = 0; }
            }
        } else {
            say("System file has no resource fork (the ROM will use its built-in resources)\n");
        }
    }

    if (!card_drawn) splash_card(0);          /* no System resource fork: the built-in caption */

    /* 2. Load the kernel from the System file's data fork, segment by segment, straight to its load address. */
    HPEntry ke = se;
    say("System (Lazarus Kernel): "); say_hex(ke.dataFork.logicalSize); say(" bytes\n");
    /* The kernel file is fat: find this CPU's slice (x86_64 = ELF machine 62), whose ELF image the offsets below are relative to. */
    static uint8_t fat[LZ_FAT_HEADER_SIZE];        /* static: a 4 KiB stack frame would call the stack probe, which the loader does not have */
    uint64_t kbase, ksize;
    if (HP_ReadFork(&g_vol, &ke, false, 0, fat, sizeof fat) != (int64_t)sizeof fat) die("cannot read the kernel", 0);
    if (!lz_fat_find(fat, 62, &kbase, &ksize)) die("the System file has no x86_64 kernel slice", 0);
    if (kbase + ksize > ke.dataFork.logicalSize) die("the System file is truncated", 0);
    Elf64_Ehdr ehdr, *eh = &ehdr;
    if (HP_ReadFork(&g_vol, &ke, false, kbase, &ehdr, sizeof ehdr) != (int64_t)sizeof ehdr) die("cannot read the kernel", 0);
    if (eh->ident[0] != 0x7f || eh->ident[1] != 'E' || eh->ident[2] != 'L' || eh->ident[3] != 'F')
        die("the kernel is not an ELF file", 0);
    if (eh->ident[4] != 2 || eh->machine != 62)
        die("the kernel is not x86_64 ELF64", 0);
    if (eh->phnum == 0 || eh->phnum > 16 || eh->phentsize != sizeof(Elf64_Phdr)) die("the kernel has odd program headers", 0);

    Elf64_Phdr ph[16];
    if (HP_ReadFork(&g_vol, &ke, false, kbase + eh->phoff, ph, (uint64_t)eh->phnum * sizeof(Elf64_Phdr)) != (int64_t)(eh->phnum * sizeof(Elf64_Phdr)))
        die("cannot read the kernel's program headers", 0);
    uint64_t lo = ~0ULL, hi = 0;
    for (int i = 0; i < eh->phnum; i++) {
        if (ph[i].type != 1 /*PT_LOAD*/ || ph[i].memsz == 0) continue;
        if (ph[i].paddr < lo) lo = ph[i].paddr;
        if (ph[i].paddr + ph[i].memsz > hi) hi = ph[i].paddr + ph[i].memsz;
    }
    if (lo >= hi) die("the kernel has no loadable segments", 0);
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
        if (HP_ReadFork(&g_vol, &ke, false, kbase + ph[i].offset, (void *)ph[i].paddr, ph[i].filesz) != (int64_t)ph[i].filesz)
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
    /* 2c. Extensions the kernel must know of before it mounts the volume, noted only (it loads them itself): the Compositing Extension
     * decides whether the firmware framebuffer gets a surface, which is settled as the screen is first set up, and the QuickDraw Vulkan
     * Extension whether QuickDraw draws on its Vulkan device, settled at its first drawing; the Polaris Graphics Extension makes that surface
     * big enough for the modes its driver can switch to live. */
    {
        static const char *const kNoted[] = { "Compositing Extension", "QuickDraw Vulkan Extension", "Polaris Graphics Extension" };
        static HPEntry xf, ce;                                     /* static: kept off the stack (the frame is large already) */
        bool haveFolder = HP_LookupChild(&g_vol, blessed, "Extensions", &xf) && xf.isFolder;
        for (unsigned k = 0; haveFolder && k < sizeof kNoted / sizeof kNoted[0]; k++) {
            if (!HP_LookupChild(&g_vol, xf.id, kNoted[k], &ce) || ce.isFolder || ce.type != 0x494E4954u /* 'INIT' */ || g_ext_count >= BOOT_EXT_MAX) continue;
            BootExtension *x = &g_ext[g_ext_count++];
            memset(x, 0, sizeof *x); for (unsigned c = 0; c < sizeof x->name - 1 && kNoted[k][c]; c++) x->name[c] = kNoted[k][c]; x->type = ce.type; x->creator = ce.creator;
            x->folder = BOOT_FOLDER_PRESENT;
            say(kNoted[k]); say(" present\n");
        }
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
    {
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
