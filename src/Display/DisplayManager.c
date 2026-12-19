/* DisplayManager.c - see DisplayManager.h. Backends: the firmware framebuffer (main, fixed mode) and
 * virtio-gpu (a second monitor with a mode list). */
#include <stdint.h>
#include "Finder/desktop_manager.h"
#include "Toolbox/rom_client.h"
#include "main.h"
#include "Platform/x86_64/usermode.h"
#include "StartupScreen/BootKeys.h"
#include "Platform/x86_64/virtio_gpu.h"
#include "Platform/x86_64/venus.h"
#include "Platform/x86_64/polaris.h"
#include "rom/rom_main.h"
#include <string.h>
#include "Display/DisplayManager.h"
#include "QuickDraw/ColorQuickDraw.h"
#include "Platform/include/serial.h"
#include "bootfont8x16.h"
#include "Platform/PRAM.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDraw/QDVulkan.h"
#include "CodeFragmentManager/CFMDisk.h"
#include "WindowManager/WindowManager.h"
#include "WindowManager/WindowManagerInternal.h"



#include "MemoryMgr/PhysicalPages.h"
#include "MenuManager/MenuManagerCore.h"
#include "System71StdLib.h"
#include "TimeManager/TimeBase.h"
#include "stdio.h"







typedef struct { int w, h; } Mode;
/* The modes the desktop offers: this catalogue (4:3, 16:9 and 16:10 families, 1440p, 4K, 5K, 8K) plus whatever the
 * monitor's EDID lists, limited to what the desktop surface has room for. */
static const Mode kCatalog[] = { {640,480}, {800,600}, {1024,768}, {1152,864}, {1280,720}, {1280,800}, {1280,1024}, {1366,768},
                                 {1440,900}, {1600,900}, {1600,1200}, {1680,1050}, {1920,1080}, {1920,1200}, {2560,1080}, {2560,1440},
                                 {2560,1600}, {2880,1800}, {3440,1440}, {3840,2160}, {3840,2400}, {5120,2880}, {7680,4320} };
#define MAXMODES 48
#define kSurfW 4095                                     /* the desktop surface's width in pixels: its pitch must fit QuickDraw's 14-bit rowBytes */
static int g_surfW = kSurfW;                            /* the surface in use: narrower when the host's GPU holds it (its row pitch) */
static Mode g_modes[MAXMODES]; static int g_nmodes;
static int g_capW = 1920, g_capH = 1200;               /* the largest mode: sets the desktop surface's size */
static int g_edidMaxW, g_edidMaxH, g_prefW, g_prefH;   /* what the EDID says */
static Mode g_edidModes[MAXMODES]; static int g_nEdid;
#define NVMODES g_nmodes
static int g_polaris;                                   /* the Polaris driver shows the main screen: its modes, its flips */

static void add_mode(int w, int h) {
    if (w < 640 || h < 480 || w > g_capW || h > g_capH || g_nmodes >= MAXMODES) return;
    int i = 0;
    for (; i < g_nmodes; i++) {
        if (g_modes[i].w == w && g_modes[i].h == h) return;
        if ((long)g_modes[i].w * g_modes[i].h > (long)w * h || ((long)g_modes[i].w * g_modes[i].h == (long)w * h && g_modes[i].w > w)) break;
    }
    for (int k = g_nmodes; k > i; k--) g_modes[k] = g_modes[k - 1];
    g_modes[i].w = w; g_modes[i].h = h; g_nmodes++;
}
static void note_edid_mode(int w, int h) {
    if (w < 320 || h < 200 || w > 16384 || h > 16384 || g_nEdid >= MAXMODES) return;
    for (int i = 0; i < g_nEdid; i++) if (g_edidModes[i].w == w && g_edidModes[i].h == h) return;
    g_edidModes[g_nEdid].w = w; g_edidModes[g_nEdid].h = h; g_nEdid++;
    if (w * (long)h > g_edidMaxW * (long)g_edidMaxH) { g_edidMaxW = w; g_edidMaxH = h; }
}
/* One 18-byte detailed timing descriptor: pixel clock (bytes 0-1) non-zero means a timing, not a monitor descriptor. */
static void edid_dtd(const uint8_t* d, int first) {
    if (!d[0] && !d[1]) return;
    int w = d[2] | ((d[4] & 0xF0) << 4), h = d[5] | ((d[7] & 0xF0) << 4);
    note_edid_mode(w, h);
    if (first && !g_prefW) { g_prefW = w; g_prefH = h; }
}
/* Read the monitor's EDID from the adapter: its timings (detailed, standard, and the CEA extension's detailed ones). */

static void read_edid(void) {
    static uint8_t e[1024];
    int n = VirtioGpu_GetEdid(0, e, sizeof e);
    if (n < 128 || e[0] != 0 || e[1] != 0xFF || e[7] != 0) { serial_puts("DM: no EDID from the adapter\n"); return; }
    for (int k = 0; k < 4; k++) edid_dtd(e + 54 + 18 * k, k == 0);
    for (int k = 0; k < 8; k++) {                                                      /* standard timings */
        int b0 = e[38 + 2 * k], b1 = e[39 + 2 * k]; if (b0 == 0x01 || !b0) continue;
        int w = (b0 + 31) * 8, h = 0;
        switch (b1 >> 6) { case 0: h = w * 10 / 16; break; case 1: h = w * 3 / 4; break; case 2: h = w * 4 / 5; break; default: h = w * 9 / 16; break; }
        note_edid_mode(w, h);
    }
    for (int x = 1; x <= e[126] && (x + 1) * 128 <= n; x++) {                          /* extension blocks */
        const uint8_t* b = e + 128 * x;
        if (b[0] != 0x02) continue;                                                    /* CEA-861: detailed timings from b[2] on */
        for (int o = b[2]; o && o + 18 <= 127; o += 18) edid_dtd(b + o, 0);
    }
    char t[96]; snprintf(t, sizeof t, "DM: EDID %d bytes, preferred %dx%d, largest %dx%d, %d timings\n", n, g_prefW, g_prefH, g_edidMaxW, g_edidMaxH, g_nEdid); serial_puts(t);
}
static void build_modes(void) {
    g_nmodes = 0;
    for (int i = 0; i < (int)(sizeof kCatalog / sizeof kCatalog[0]); i++) add_mode(kCatalog[i].w, kCatalog[i].h);
    for (int i = 0; i < g_nEdid; i++) add_mode(g_edidModes[i].w, g_edidModes[i].h);
}

static struct { int present; int backend; DMDisplayInfo info; uint32_t* fb; uint32_t hostW, hostH; } g_d[DM_MAX_DISPLAYS];
static int set_mode(int d, int w, int h);
static int g_n;
static int g_mirror;

enum { BE_FIRMWARE, BE_VIRTIO };

/* The extra monitor's desktop: a flat colour with the mode written on it, so a switch is visible. */
static void paint_virtio(int i) {
    uint32_t* fb = g_d[i].fb; int w = g_d[i].info.width, h = g_d[i].info.height;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) fb[y * w + x] = ((x ^ y) & 1) ? 0xFF5E7A9A : 0xFF58748F;
    char t[40]; int n = 0; t[n++] = 'M'; t[n++] = 'o'; t[n++] = 'n'; t[n++] = 'i'; t[n++] = 't'; t[n++] = 'o'; t[n++] = 'r'; t[n++] = ' '; t[n++] = '2'; t[n++] = ' '; t[n++] = '-'; t[n++] = ' ';
    int v[2] = { w, h };
    for (int k = 0; k < 2; k++) { char d[8]; int m = 0, x = v[k]; do { d[m++] = (char)('0' + x % 10); x /= 10; } while (x); while (m) t[n++] = d[--m]; if (!k) t[n++] = 'x'; }
    t[n] = 0;
    int tx = (w - n * 8) / 2, ty = h / 2 - 8;
    for (int c = 0; c < n; c++) {
        const uint8_t* g = kBootFont8x16[(unsigned char)t[c] - 32];
        for (int r = 0; r < 16; r++) for (int b = 0; b < 8; b++) fb[(ty + r) * w + tx + c * 8 + b] = (g[r] & (0x80 >> b)) ? 0xFFFFFFFF : fb[(ty + r) * w + tx + c * 8 + b];
    }
}

static void fill_grey(int i) {
    uint32_t* fb = g_d[i].fb; uint32_t n = (uint32_t)g_d[i].info.width * (uint32_t)g_d[i].info.height;
    for (uint32_t k = 0; k < n; k++) fb[k] = 0xFF202020;
}

/* Mirroring: the main screen, centred 1:1 on the extra monitor (cropped if it is smaller). */
static void mirror_copy(int i) {
    int w2 = g_d[i].info.width, h2 = g_d[i].info.height, w1 = (int)fb_width, h1 = (int)fb_height;
    int cw = w1 < w2 ? w1 : w2, ch = h1 < h2 ? h1 : h2;
    int sx = w1 > w2 ? (w1 - w2) / 2 : 0, sy = h1 > h2 ? (h1 - h2) / 2 : 0;       /* crop a larger source */
    int dx = w2 > w1 ? (w2 - w1) / 2 : 0, dy = h2 > h1 ? (h2 - h1) / 2 : 0;       /* centre a smaller one */
    for (int y = 0; y < ch; y++) {
        const uint32_t* src = (const uint32_t*)((const uint8_t*)framebuffer + (uint64_t)(y + sy) * fb_pitch) + sx;
        uint32_t* dst = g_d[i].fb + (uint64_t)(y + dy) * w2 + dx;
        for (int x = 0; x < cw; x++) dst[x] = src[x] | 0xFF000000u;
    }
}

static void update_extent(void); static int g_ticked;
static int g_primary; static uint32_t g_m2sc; static int g_surface;
static int g_fwSurface;                                 /* the surface is in front of the firmware framebuffer (no virtio-gpu) */
int DM_GetMirror(void) { return g_mirror; }
static void pull_windows_to_main(void);
void DM_SetMirror(int on) {
    g_mirror = on ? 1 : 0; if (on) pull_windows_to_main(); PRAM_SetByte(kPramMirror, (uint8_t)g_mirror);
    for (int i = 1; i < g_n; i++) { if (g_d[i].backend != BE_VIRTIO || !g_d[i].fb) continue; if (g_mirror) fill_grey(i); else if (!g_surface) paint_virtio(i); VirtioGpu_Present(g_m2sc); }
    update_extent();
}

void DM_Init(void) {
    g_n = 0;
    if (!g_nmodes) build_modes();
    /* display 0: the firmware framebuffer */
    strcpy(g_d[0].info.name, g_surface && !g_fwSurface ? "Main Display" : "Main Display (at restart)");
    SetRect(&g_d[0].info.rect, 0, 0, (short)fb_width, (short)fb_height);
    g_d[0].info.width = (int)fb_width; g_d[0].info.height = (int)fb_height; g_d[0].info.depth = 32;
    g_d[0].info.isMain = 1; g_d[0].info.canSwitch = 1;      /* a change is saved in PRAM and applied by the EFI loader at the next start */ g_d[0].backend = BE_FIRMWARE; g_d[0].present = 1; g_n = 1;
    /* a virtio-gpu, if the driver found one: a second monitor to the right of the main screen */
    uint32_t hw = 0, hh = 0;
    if (VirtioGpu_Present_Ready() && (g_primary || VirtioGpu_DisplayInfo(g_m2sc, &hw, &hh))) {
        int w = (int)hw, h = (int)hh;
        if (w < 640 || h < 480) { w = 1024; h = 768; }
        g_d[1].hostW = hw; g_d[1].hostH = hh;
        strcpy(g_d[1].info.name, "Virtio Monitor");
        g_d[1].backend = BE_VIRTIO; g_d[1].present = 1; g_d[1].info.canSwitch = 1; g_d[1].info.depth = 32; g_n = 2;
        uint16_t pw = PRAM_GetWord(kPramMonitor2W), ph = PRAM_GetWord(kPramMonitor2H);       /* last session's choice */
        for (int m = 0; m < NVMODES && pw; m++) if (g_modes[m].w == pw && g_modes[m].h == ph) { w = pw; h = ph; }
        g_mirror = PRAM_GetByte(kPramMirror) ? 1 : 0;
        if (set_mode(1, w, h) != 0 && g_primary) g_n = 1;       /* the gpu has no second scanout */
    }
    if (g_surface) update_extent();                             /* the desktop is the monitors there are, not the whole surface: every repaint covers it */
}

int DM_Count(void) { return g_n; }
int DM_GetInfo(int d, DMDisplayInfo* out) { if (d < 0 || d >= g_n) return -1; *out = g_d[d].info; return 0; }
int DM_CountModes(int d) { if (d < 0 || d >= g_n) return 0; return d == 0 && g_polaris ? Polaris_ModeCount() : NVMODES; }
int DM_GetMode(int d, int m, int* w, int* h) {
    if (d < 0 || d >= g_n || m < 0 || m >= DM_CountModes(d)) return -1;
    if (d == 0 && g_polaris) return Polaris_GetMode(m, w, h) ? 0 : -1;    /* the monitor's own timings (EDID), as the card can drive them */
    *w = g_modes[m].w; *h = g_modes[m].h;
    return 0;
}

static int set_mode(int d, int w, int h) {
    if (d < 0 || d >= g_n || !g_d[d].info.canSwitch) return -1;
    if (g_surface && (int)fb_width + w > g_surfW) return -1;                        /* no room beside the main screen */
    uint32_t* fb = VirtioGpu_SetMode(g_m2sc, (uint32_t)w, (uint32_t)h);
    if (!fb) return -1;
    g_d[d].fb = fb; g_d[d].info.width = w; g_d[d].info.height = h;
    /* to the right of the main screen */
    SetRect(&g_d[d].info.rect, (short)fb_width, 0, (short)(fb_width + w), (short)h);
    if (!g_d[d].info.device) g_d[d].info.device = AddScreenDevice(&g_d[d].info.rect, g_surface ? (Ptr)((uint8_t*)framebuffer + fb_width * 4) : (Ptr)fb, (SInt16)(g_surface ? g_surface_pitch : (uint32_t)(w * 4)), 32);
    else UpdateScreenDevice(g_d[d].info.device, &g_d[d].info.rect, g_surface ? (Ptr)((uint8_t*)framebuffer + fb_width * 4) : (Ptr)fb, (SInt16)(g_surface ? g_surface_pitch : (uint32_t)(w * 4)));
    { char b[64]; snprintf(b, sizeof b, "DM: monitor %d %dx%d on scanout %u\n", d + 1, w, h, (unsigned)g_m2sc); serial_puts(b); }
    update_extent();
    if (g_mirror) fill_grey(d); else if (!g_surface) paint_virtio(d);
    VirtioGpu_Present(g_m2sc);
    return 0;
}

static int main_choice(int w, int h);
int DM_SetMode(int d, int w, int h) {
    if (d == 0) return main_choice(w, h);
    int r = set_mode(d, w, h);
    if (r == 0 && d == 1) { PRAM_SetWord(kPramMonitor2W, (uint16_t)w); PRAM_SetWord(kPramMonitor2H, (uint16_t)h); }
    return r;
}

static void present_monitor2(void);
void DM_Tick(void) {
    static uint32_t n;
    g_ticked = 1;
    WM_FlushWindows();                                              /* what windows drew outside updates, onto the screen first */
    if (g_surface && (n & 1) == 0) DM_PresentMain();               /* the main screen's part of the surface, to the display */
    if (g_n < 2) { n++; return; }
    if (g_mirror) { if ((++n & 0x7) == 0) { for (int i = 1; i < g_n; i++) if (g_d[i].fb) mirror_copy(i); VirtioGpu_Present(g_m2sc); } return; }
    if ((++n & 0x7) == 0) { present_monitor2(); VirtioGpu_Present(g_m2sc); }   /* the extra monitor shows its part of the desktop */
}


/* ---- the desktop surface ----------------------------------------------------------------------------------
 * With a second monitor possible, QuickDraw draws into one RAM surface wide enough for every screen (the main
 * screen at the left, the extra monitor to its right), and each display shows its part of it. Decided once, early
 * (windows keep the base address): the surface exists when a virtio-gpu is on the bus. Without one, QuickDraw
 * draws straight into the firmware framebuffer as before. */

static uint8_t* g_hw; static uint32_t g_hwPitch;              /* what the monitor shows (the firmware framebuffer, or virtio scanout 0) */
static uint8_t* g_back; static uint32_t g_backPitch;          /* firmware framebuffer: the frame is finished here, then copied up whole */
uint32_t g_surface_pitch;
static int g_dirty; static uint32_t g_lastPresent;


/* No virtio-gpu, but the Compositing Extension: the firmware framebuffer gets a surface too, the size of the screen, so the extension can
 * present it with the outlines over it (they never go into what QuickDraw draws). The mode stays the firmware's. With the Polaris Graphics
 * Extension the surface is as wide as QuickDraw allows and as tall as memory allows, so the Polaris driver can change the mode live.
 * Without either, or with extensions off, QuickDraw draws straight into the framebuffer as before. */
static uint64_t g_fwPhys; static uint32_t g_fwW, g_fwH, g_fwPitch, g_surfRows;
static void surface_on_firmware(void) {
    if (!framebuffer || fb_bpp != 32 || !fb_width || !fb_height || fb_width * 4u > 0x3FFFu) return;   /* QuickDraw's 14-bit rowBytes */
    bool polaris = CFM_ExtensionAtBoot("Polaris Graphics Extension", 0x494E4954u /* INIT */);
    if (!CFM_ExtensionAtBoot("Compositing Extension", 0x494E4954u /* INIT */) && !polaris) return;     /* the volume is not mounted yet: the loader saw it */
    MemoryPool_Ensure();
    if (!PhysPages_IsReady()) return;
    uint32_t pitch = fb_width * 4u, rows = fb_height;
    g_fwPhys = (uint64_t)(uintptr_t)framebuffer; g_fwW = fb_width; g_fwH = fb_height; g_fwPitch = fb_pitch;
    if (polaris) {      /* the Polaris driver can change the mode live: room for the largest one memory allows (as for virtio-gpu) */
        static const Mode tiers[] = { {1920,1200}, {2560,1600}, {3840,2400} };
        size_t freePg = PhysPages_FreeCount();
        int t = 2;
        while (t > 0 && (size_t)(2L * kSurfW * tiers[t].h * 4 / 4096) > freePg / 2) t--;                /* surface + back buffer within half */
        if ((uint32_t)tiers[t].h >= fb_height && (uint32_t)kSurfW >= fb_width) { pitch = (uint32_t)kSurfW * 4u; rows = (uint32_t)tiers[t].h; g_capW = tiers[t].w; g_capH = tiers[t].h; }
    }
    g_surfRows = rows;
    uint64_t pages = ((uint64_t)pitch * rows + 4095) / 4096;
    uint64_t mem = PhysPages_Alloc(pages);
    if (!mem) { serial_puts("DM: no memory for a surface in front of the firmware framebuffer\n"); return; }
    for (uint32_t y = 0; y < fb_height; y++)                                    /* what is on the screen now (the startup card) */
        memcpy((uint8_t*)(uintptr_t)mem + (uint64_t)y * pitch, (const uint8_t*)framebuffer + (uint64_t)y * fb_pitch, (size_t)fb_width * 4u);
    g_hw = (uint8_t*)framebuffer; g_hwPitch = fb_pitch;
    framebuffer = (void*)(uintptr_t)mem; fb_pitch = pitch; g_surface_pitch = pitch;
    uint64_t back = PhysPages_Alloc(pages);                                    /* the frame being built: the firmware cannot flip */
    if (back) { g_back = (uint8_t*)(uintptr_t)back; g_backPitch = pitch; }
    g_surface = 1; g_fwSurface = 1;
    rom_client_sync_display();
    char b[128]; snprintf(b, sizeof b, "DM: firmware framebuffer %ux%u behind a %ux%u surface (%s)\n", (unsigned)fb_width, (unsigned)fb_height,
                          (unsigned)(pitch / 4), (unsigned)rows, polaris ? "room for the Polaris driver's modes" : "the Compositing Extension presents it");
    serial_puts(b);
}

/* A virtio-gpu is the display whenever the machine has one; the firmware's VGA/GOP framebuffer is the fallback for
 * machines without (it works on almost anything). The main screen is scanout 0 at the size PRAM remembers (1024x768
 * the first time), and QuickDraw draws into the RAM surface that DM_PresentMain copies to it. */
void DM_SurfaceSetup(void) {
    if (g_surface) return;
    { /* Shift held: Extensions Off, so no virtio display - the firmware framebuffer (VGA) */
      BootKeys_LatchExtensions();
      if (BootKeys_ExtensionsOff() && framebuffer && fb_bpp == 32) { serial_puts("DM: Shift held, virtio display off - firmware framebuffer\n"); return; } }   /* with no firmware framebuffer the virtio driver is the only way to boot, Shift or not */
    if (!VirtioGpu_PciPresent()) { surface_on_firmware(); return; }
    MemoryPool_Ensure();
    if (!PhysPages_IsReady()) return;
    if (!VirtioGpu_Probe()) return;
    read_edid();
    /* The surface holds the main screen plus an extra monitor of the largest size, so its size is fixed here. 4K (and 16:10
     * 3840x2400) always fits; 5K/8K only when the monitor's EDID asks for them and memory allows. */
    /* QuickDraw keeps a bitmap's rowBytes in 14 bits (0x3FFF), so the surface is at most 4095 pixels wide: a 4K
     * (3840) main screen fills it, a smaller one leaves room for an extra monitor beside it. Wider than that (5K, 8K)
     * needs QuickDraw's rowBytes widened first. The height covers the tallest mode: 16:10 4K (3840x2400) is the cap. */
    {   static const Mode tiers[] = { {1920,1200}, {2560,1600}, {3840,2400} };                                  /* smallest first */
        long want = (long)g_edidMaxW * g_edidMaxH; if (want < 3840L * 2160) want = 3840L * 2160;
        int t = 0; while (t < 2 && (long)tiers[t].w * tiers[t].h < want) t++;
        size_t freePg = PhysPages_FreeCount();
        while (t > 0 && (size_t)((4095L * tiers[t].h + 2L * tiers[t].w * tiers[t].h) * 4 / 4096) > freePg / 2) t--;    /* surface + two scanouts within half the free memory */
        g_capW = tiers[t].w; g_capH = tiers[t].h;
        char bb[96]; snprintf(bb, sizeof bb, "DM: surface cap %dx%d (free pages %lu)\n", g_capW, g_capH, (unsigned long)freePg); serial_puts(bb);
    }
    build_modes();
    uint32_t mw = PRAM_GetWord(kPramMainW), mh = PRAM_GetWord(kPramMainH);
    int ok = 0; for (int m = 0; m < NVMODES; m++) if (g_modes[m].w == (int)mw && g_modes[m].h == (int)mh) ok = 1;
    if (!ok) { mw = 1024; mh = 768; }
    uint32_t* gfb = VirtioGpu_SetMode(0, mw, mh);
    if (!gfb) return;
    uint32_t w = (uint32_t)kSurfW, h = (uint32_t)g_capH;     /* room for the largest main mode plus the largest extra monitor: the main screen can change size live */
    uint64_t mem = 0;
    /* With QuickDraw on Vulkan and the host's GPU through Venus, the surface is host memory: QuickDraw's screen is then the GPU's too */
    if (CFM_ExtensionAtBoot("QuickDraw Vulkan Extension", 0x494E4954u /* INIT */) && !BootKeys_ExtensionsOff()) {
        uint32_t pitch = 0;
        void* host = Venus_SurfaceMemory(w, h, &pitch);
        if (host) { mem = (uint64_t)(uintptr_t)host; w = pitch / 4u; g_surfW = (int)w; }
    }
    if (!mem) mem = PhysPages_Alloc(((uint64_t)w * h * 4 + 4095) / 4096);
    if (!mem) { serial_puts("DM: no memory for the desktop surface\n"); return; }
    g_hw = (uint8_t*)gfb; g_hwPitch = mw * 4;
    VirtioGpu_EnableFlip(0);                                                      /* frames are built in a second resource, then flipped to */
    framebuffer = (void*)(uintptr_t)mem; fb_pitch = w * 4; g_surface_pitch = w * 4;
    fb_width = mw; fb_height = mh; fb_bpp = 32;
    fb_red_pos = 16; fb_red_size = 8; fb_green_pos = 8; fb_green_size = 8; fb_blue_pos = 0; fb_blue_size = 8;
    g_primary = 1; g_m2sc = 1; g_surface = 1;
    {  desk_width = w; desk_height = h; }      /* the room it has; update_extent narrows it to the monitors actually present */
    serial_puts("DM: virtio-gpu is the main display\n");
}

/* Show the main screen's part of the surface on the main display. The cursor and modal loops ask often, so the
 * copy-and-flush is rate-limited to once a tick; DM_Tick flushes whatever was skipped. */
int DM_SurfaceInUse(void) { return g_surface; }

/* Vertical retrace, read from the VGA input status register (0x3DA, bit 3) where the card still decodes it: the start of the next one.
 * A card that does not decode it reads 0xFF there, and the copy goes at once; either way never more than about two frames' wait. */
static void wait_retrace(void) {
    if (hal_inb(0x3DA) == 0xFF) return;
    for (int i = 0; i < 40000 && (hal_inb(0x3DA) & 8); i++) { }                   /* out of the current retrace, if in one */
    for (int i = 0; i < 40000 && !(hal_inb(0x3DA) & 8); i++) { }                  /* into the next */
}

/* Page flipping: the whole frame - the surface, then everything the compositor puts over it, then the pointer - is built where the
 * monitor is not looking, and only then shown. On a virtio-gpu that is the second resource of scanout 0, flipped to (VirtioGpu_Flip);
 * on the firmware framebuffer, which cannot flip, a RAM buffer copied up in one pass at vertical retrace. The monitor never shows a
 * frame half-built (the surface without its shadows, a menu without what is under it). */
static void present_main_now(void) {
    uint8_t* target = g_fwSurface ? (g_back ? g_back : g_hw) : (uint8_t*)VirtioGpu_BackBuffer(0);
    uint32_t pitch = g_fwSurface && g_back ? g_backPitch : g_hwPitch;
    if (g_polaris) target = Polaris_BackBuffer(&pitch);                           /* the Polaris driver's buffer not on screen */
    if (!target) return;
    QDVKPresent pr = { (Ptr)framebuffer, fb_pitch, (Ptr)target, pitch, fb_width, fb_height, kQDVKPathAuto };
    if (!QDVK_Present(&pr)) {                                                       /* no Compositing Extension: copied here */
        for (uint32_t y = 0; y < fb_height; y++) {
            const uint32_t* src = (const uint32_t*)((const uint8_t*)framebuffer + (uint64_t)y * fb_pitch);
            uint32_t* dst = (uint32_t*)(target + (uint64_t)y * pitch);
            for (uint32_t x = 0; x < fb_width; x++) dst[x] = src[x] | 0xFF000000u;
        }
    }
    Pointer_Composite((uint32_t*)target, pitch / 4, fb_width, fb_height);        /* the pointer goes on the display copy only, never into the surface */
    if (g_polaris) Polaris_Flip();                                                  /* shown from the next vertical blank */
    else if (!g_fwSurface) { VirtioGpu_Flip(0); }
    else if (g_back) {
        wait_retrace();
        for (uint32_t y = 0; y < fb_height; y++) memcpy(g_hw + (uint64_t)y * g_hwPitch, g_back + (uint64_t)y * g_backPitch, (size_t)fb_width * 4u);
    }
    g_dirty = 0; g_lastPresent = TickCount();
}
void DM_PresentMain(void) {
    WM_FlushWindows();
    if (!g_surface) return;

    present_main_now();
}

/* ---- the extended desktop ---------------------------------------------------------------------------------
 * The desktop is the main screen plus the extra monitor to its right (not while mirroring). QuickDraw, the cursor
 * and the Window Manager clip to this extent; the menu bar and desktop icons stay on the main screen. */

static void update_extent(void) {
    uint32_t w = fb_width, h = fb_height;
    if (g_surface && !g_mirror && g_n > 1 && g_d[1].info.width > 0) {
        w = fb_width + (uint32_t)g_d[1].info.width;
        if ((uint32_t)g_d[1].info.height > h) h = (uint32_t)g_d[1].info.height;
    }
    desk_width = w; desk_height = h;
    rom_client_sync_display();
    if (g_ticked) {  DrawDesktop(); }      /* paint the new area */
}

/* Show monitor 2's part of the surface on the virtio-gpu. */
static void present_monitor2(void) {
    if (!g_surface || g_mirror || g_n < 2 || !g_d[1].fb) return;
    uint32_t w = (uint32_t)g_d[1].info.width, h = (uint32_t)g_d[1].info.height;
    for (uint32_t y = 0; y < h; y++) {
        const uint32_t* src = (const uint32_t*)((const uint8_t*)framebuffer + (uint64_t)y * fb_pitch) + fb_width;
        uint32_t* dst = g_d[1].fb + (uint64_t)y * w;
        for (uint32_t x = 0; x < w; x++) dst[x] = src[x] | 0xFF000000u;
    }
    /* The menu-bar band: the main screen's empty menu bar, one pixel per row from its blank middle, repeated across. */
    for (uint32_t y = 0; y < 20 && y < h; y++) {
        const uint32_t* row = (const uint32_t*)((const uint8_t*)framebuffer + (uint64_t)y * fb_pitch);
        uint32_t px = row[fb_width * 5 / 8] | 0xFF000000u;
        uint32_t* dst = g_d[1].fb + (uint64_t)y * w;
        for (uint32_t x = 0; x < w; x++) dst[x] = px;
    }
}

/* Mirroring leaves only the main screen: bring any window that is (partly) on the extra monitor back onto it. */
#include "WindowManager/WindowManager.h"
static void pull_windows_to_main(void) {
    if (!g_ticked) return;
    for (WindowPtr w = FrontWindow(); w; w = (WindowPtr)w->nextWindow) {
        if (!w->strucRgn || !*w->strucRgn || !w->contRgn || !*w->contRgn) continue;
        Rect f = (*w->strucRgn)->rgnBBox, c = (*w->contRgn)->rgnBBox;
        int fw = f.right - f.left, fh = f.bottom - f.top, dh = 0, dv = 0;
        if (f.right > (int)fb_width) { int nl = (int)fb_width - fw; if (nl < 0) nl = 0; dh = nl - f.left; }
        if (f.bottom > (int)fb_height) { int nt = (int)fb_height - fh; if (nt < 22) nt = 22; dv = nt - f.top; }
        if (dh || dv) MoveWindow(w, (short)(c.left + dh), (short)(c.top + dv), 0);
    }
}

/* Modal loops (menus, drags) draw straight into the surface and only pump input: this keeps the screen current. */
void DM_PresentIfDue(void) {
    WM_FlushWindows();                                              /* modal loops draw into windows too: their buffers, flushed here */
    if (!g_surface) return;
    uint32_t t = TickCount();
    if (t - g_lastPresent >= 2) present_main_now();
}


/* ---- live modesetting of the main screen ------------------------------------------------------------------
 * With the virtio-gpu as the main display the mode changes on the spot: scanout 0 gets a new resource, the screen
 * bitmap, main GDevice, desktop extent and menu bar follow, windows keep their place (windows on the extra
 * monitor move with it; any that no longer fit on the main screen are pulled back in). */
static void relayout_windows(int oldW, int oldH) {
    if (!g_ticked) return;
    int dW = (int)fb_width - oldW;
    for (WindowPtr w = FrontWindow(); w; w = (WindowPtr)w->nextWindow) {
        if (!w->strucRgn || !*w->strucRgn || !w->contRgn || !*w->contRgn) continue;
        Rect f = (*w->strucRgn)->rgnBBox, c = (*w->contRgn)->rgnBBox;
        int dh = 0, dv = 0, fw = f.right - f.left, fh = f.bottom - f.top;
        if (f.left >= oldW && g_n > 1 && !g_mirror) { dh = dW; }                      /* on the extra monitor: it moves with it */
        else {
            if (f.right > (int)fb_width) { int nl = (int)fb_width - fw; if (nl < 0) nl = 0; dh = nl - f.left; }
            if (f.bottom > (int)fb_height) { int nt = (int)fb_height - fh; if (nt < 22) nt = 22; dv = nt - f.top; }
        }
        (void)oldH;
        if (dh || dv) MoveWindow(w, (short)(c.left + dh), (short)(c.top + dv), 0);
    }
}

static int set_main_mode(int w, int h) {
    if ((int)fb_width == w && (int)fb_height == h) return 0;
    int oldW = (int)fb_width, oldH = (int)fb_height;
    if (g_polaris) {                                                                  /* the card's display engine reprogrammed for it */
        if ((uint32_t)w > g_surface_pitch / 4 || (uint32_t)h > g_surfRows || !Polaris_SetMode(w, h)) return -1;
    } else {
        uint32_t* gfb = VirtioGpu_SetMode(0, (uint32_t)w, (uint32_t)h);
        if (!gfb) return -1;
        g_hw = (uint8_t*)gfb; g_hwPitch = (uint32_t)w * 4;
        VirtioGpu_EnableFlip(0);
    }
    fb_width = (uint32_t)w; fb_height = (uint32_t)h;
    SetRect(&g_d[0].info.rect, 0, 0, (short)w, (short)h); g_d[0].info.width = w; g_d[0].info.height = h;
    if (g_ticked) { qd.screenBits.bounds = g_d[0].info.rect; }
    GDHandle md = GetMainDevice();
    if (md) UpdateScreenDevice(md, &g_d[0].info.rect, (Ptr)framebuffer, (SInt16)fb_pitch);
    if (g_n > 1 && g_d[1].present && w + g_d[1].info.width > g_surfW) {               /* the extra monitor no longer fits beside it: the largest mode that does, or none */
        int bw = 0, bh = 0;
        for (int m = 0; m < NVMODES; m++) if (w + g_modes[m].w <= g_surfW && (long)g_modes[m].w * g_modes[m].h > (long)bw * bh) { bw = g_modes[m].w; bh = g_modes[m].h; }
        if (bw && set_mode(1, bw, bh) == 0) { } else g_d[1].info.width = 0;
    }
    if (g_n > 1 && g_d[1].present) {                                                  /* the extra monitor sits right of the main screen */
        SetRect(&g_d[1].info.rect, (short)w, 0, (short)(w + g_d[1].info.width), (short)g_d[1].info.height);
        if (g_d[1].info.device) UpdateScreenDevice(g_d[1].info.device, &g_d[1].info.rect, (Ptr)((uint8_t*)framebuffer + (uint64_t)w * 4), (SInt16)g_surface_pitch);
    }
    { char b[64]; snprintf(b, sizeof b, "DM: main display %dx%d (was %dx%d)\n", w, h, oldW, oldH); serial_puts(b); }
    { if (g_ticked) Desktop_ScreenResized(oldW, oldH, w, h); }
    update_extent();                                                                  /* desk size, ROM, desktop repaint */
    relayout_windows(oldW, oldH);
    if (g_ticked) DrawMenuBar();
    present_main_now();
    return 0;
}

/* The user's choice for the main screen: remember it in PRAM, and apply it now when the virtio-gpu or the Polaris driver drives it. */
static int main_choice(int w, int h) {
    int ok = 0;
    for (int m = 0; m < DM_CountModes(0); m++) { int mw = 0, mh = 0; if (DM_GetMode(0, m, &mw, &mh) == 0 && mw == w && mh == h) ok = 1; }
    if (!ok) return -1;
    if (g_polaris || (g_surface && !g_fwSurface)) { if (set_main_mode(w, h) != 0) return -1; }
    PRAM_SetWord(kPramMainW, (uint16_t)w); PRAM_SetWord(kPramMainH, (uint16_t)h);   /* without either, the loader applies it next start */
    return 0;
}

/* ---- the Polaris driver --------------------------------------------------------------------------------------------------- */
int DM_FirmwareScanout(DMScanout* out) {
    if (!g_fwSurface || !g_fwPhys) return 0;
    out->phys = g_fwPhys; out->width = g_fwW; out->height = g_fwH; out->pitch = g_fwPitch;
    out->roomW = g_surface_pitch / 4; out->roomH = g_surfRows;
    return 1;
}

/* From here on frames go to the Polaris driver's buffers and flip at vertical blank; the main screen offers the monitor's modes,
 * switched live. The mode the user chose last time is put back if the firmware did not (its GOP offers few modes). */
void DM_AttachPolaris(void) {
    g_polaris = 1;
    g_d[0].info.canSwitch = 1;
    strcpy(g_d[0].info.name, "Main Display");
    serial_puts("DM: the Polaris driver shows the main screen (page flips at vertical blank)\n");
    uint32_t pw = PRAM_GetWord(kPramMainW), ph = PRAM_GetWord(kPramMainH);
    if (pw && ph && (pw != fb_width || ph != fb_height)) {
        for (int m = 0; m < DM_CountModes(0); m++) {
            int mw = 0, mh = 0;
            if (DM_GetMode(0, m, &mw, &mh) == 0 && (uint32_t)mw == pw && (uint32_t)mh == ph) { set_main_mode(mw, mh); break; }
        }
    }
    present_main_now();
}
