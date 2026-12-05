/* DisplayManager.c - see DisplayManager.h. Backends: the firmware framebuffer (main, fixed mode) and
 * virtio-gpu (a second monitor with a mode list). */
#include <stdint.h>
#include <string.h>
extern int snprintf(char*, unsigned long, const char*, ...);
#include "Display/DisplayManager.h"
#include "QuickDraw/ColorQuickDraw.h"
#include "Platform/include/serial.h"
#include "bootfont8x16.h"
#include "Platform/PRAM.h"

extern uint32_t fb_width, fb_height, fb_pitch;
extern uint8_t fb_bpp;
extern int VirtioGpu_PciPresent(void);
extern void MemoryPool_Ensure(void);
#include "MemoryMgr/PhysicalPages.h"
extern void* framebuffer;
extern int       VirtioGpu_Present_Ready(void);
extern uint32_t* VirtioGpu_SetMode(uint32_t sc, uint32_t w, uint32_t h);
extern void      VirtioGpu_Present(uint32_t sc);
extern int       VirtioGpu_DisplayInfo(uint32_t sc, uint32_t* w, uint32_t* h);
extern GDHandle  AddScreenDevice(const Rect* r, Ptr base, SInt16 rowBytes, SInt16 depth);
extern void      UpdateScreenDevice(GDHandle gd, const Rect* r, Ptr base, SInt16 rowBytes);

typedef struct { int w, h; } Mode;
static const Mode kVirtioModes[] = { {640,480}, {800,600}, {1024,768}, {1152,864}, {1280,720}, {1280,800}, {1280,1024},
                                     {1440,900}, {1600,900}, {1680,1050}, {1920,1080} };
#define NVMODES ((int)(sizeof kVirtioModes / sizeof kVirtioModes[0]))

static struct { int present; int backend; DMDisplayInfo info; uint32_t* fb; uint32_t hostW, hostH; } g_d[DM_MAX_DISPLAYS];
static int set_mode(int d, int w, int h);
static int g_n;
static int g_mirror;

void DM_PresentMain(void);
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
extern uint32_t g_surface_pitch; static int g_surface;
static int g_primary; static uint32_t g_m2sc;
int DM_GetMirror(void) { return g_mirror; }
static void pull_windows_to_main(void);
void DM_SetMirror(int on) {
    g_mirror = on ? 1 : 0; if (on) pull_windows_to_main(); PRAM_SetByte(kPramMirror, (uint8_t)g_mirror);
    for (int i = 1; i < g_n; i++) { if (g_d[i].backend != BE_VIRTIO || !g_d[i].fb) continue; if (g_mirror) fill_grey(i); else if (!g_surface) paint_virtio(i); VirtioGpu_Present(g_m2sc); }
    update_extent();
}

void DM_Init(void) {
    g_n = 0;
    /* display 0: the firmware framebuffer */
    strcpy(g_d[0].info.name, "Main Display (at restart)");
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
        for (int m = 0; m < NVMODES && pw; m++) if (kVirtioModes[m].w == pw && kVirtioModes[m].h == ph) { w = pw; h = ph; }
        g_mirror = PRAM_GetByte(kPramMirror) ? 1 : 0;
        if (set_mode(1, w, h) != 0 && g_primary) g_n = 1;       /* the gpu has no second scanout */
    }
}

int DM_Count(void) { return g_n; }
int DM_GetInfo(int d, DMDisplayInfo* out) { if (d < 0 || d >= g_n) return -1; *out = g_d[d].info; return 0; }
int DM_CountModes(int d) { if (d < 0 || d >= g_n) return 0; return NVMODES; }
int DM_GetMode(int d, int m, int* w, int* h) {
    if (d < 0 || d >= g_n || m < 0 || m >= DM_CountModes(d)) return -1;
    *w = kVirtioModes[m].w; *h = kVirtioModes[m].h;
    return 0;
}

static void update_extent(void); static int g_ticked;
static int set_mode(int d, int w, int h) {
    if (d < 0 || d >= g_n || !g_d[d].info.canSwitch) return -1;
    uint32_t* fb = VirtioGpu_SetMode(g_m2sc, (uint32_t)w, (uint32_t)h);
    if (!fb) return -1;
    g_d[d].fb = fb; g_d[d].info.width = w; g_d[d].info.height = h;
    /* to the right of the main screen */
    SetRect(&g_d[d].info.rect, (short)fb_width, 0, (short)(fb_width + w), (short)h);
    if (!g_d[d].info.device) g_d[d].info.device = AddScreenDevice(&g_d[d].info.rect, g_surface ? (Ptr)((uint8_t*)framebuffer + fb_width * 4) : (Ptr)fb, (SInt16)(g_surface ? g_surface_pitch : w * 4), 32);
    else UpdateScreenDevice(g_d[d].info.device, &g_d[d].info.rect, g_surface ? (Ptr)((uint8_t*)framebuffer + fb_width * 4) : (Ptr)fb, (SInt16)(g_surface ? g_surface_pitch : w * 4));
    { char b[64]; snprintf(b, sizeof b, "DM: monitor %d %dx%d on scanout %u\n", d + 1, w, h, (unsigned)g_m2sc); serial_puts(b); }
    update_extent();
    if (g_mirror) fill_grey(d); else if (!g_surface) paint_virtio(d);
    VirtioGpu_Present(g_m2sc);
    return 0;
}

/* The user's choice: switch, and remember it in PRAM. */
int DM_SetMode(int d, int w, int h) {
    if (d == 0) { PRAM_SetWord(kPramMainW, (uint16_t)w); PRAM_SetWord(kPramMainH, (uint16_t)h); return 0; }   /* the loader applies it next start */
    int r = set_mode(d, w, h);
    if (r == 0 && d == 1) { PRAM_SetWord(kPramMonitor2W, (uint16_t)w); PRAM_SetWord(kPramMonitor2H, (uint16_t)h); }
    return r;
}

static void present_monitor2(void);
void DM_Tick(void) {
    static uint32_t n;
    g_ticked = 1;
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

static uint8_t* g_hw; static uint32_t g_hwPitch;
uint32_t g_surface_pitch;
static int g_dirty; static uint32_t g_lastPresent;
extern int VirtioGpu_Probe(void);
extern uint32_t TickCount(void);
extern uint8_t fb_bpp, fb_red_pos, fb_red_size, fb_green_pos, fb_green_size, fb_blue_pos, fb_blue_size;

/* A virtio-gpu is the display whenever the machine has one; the firmware's VGA/GOP framebuffer is the fallback for
 * machines without (it works on almost anything). The main screen is scanout 0 at the size PRAM remembers (1024x768
 * the first time), and QuickDraw draws into the RAM surface that DM_PresentMain copies to it. */
void DM_SurfaceSetup(void) {
    if (g_surface) return;
    { extern void BootKeys_LatchExtensions(void); extern bool BootKeys_ExtensionsOff(void);       /* Shift held: Extensions Off, so no virtio display - the firmware framebuffer (VGA) */
      BootKeys_LatchExtensions();
      if (BootKeys_ExtensionsOff() && framebuffer && fb_bpp == 32) { serial_puts("DM: Shift held, virtio display off - firmware framebuffer\n"); return; } }   /* with no firmware framebuffer the virtio driver is the only way to boot, Shift or not */
    if (!VirtioGpu_PciPresent()) return;
    MemoryPool_Ensure();
    if (!PhysPages_IsReady()) return;
    if (!VirtioGpu_Probe()) return;
    uint32_t mw = PRAM_GetWord(kPramMainW), mh = PRAM_GetWord(kPramMainH);
    int ok = 0; for (int m = 0; m < NVMODES; m++) if (kVirtioModes[m].w == (int)mw && kVirtioModes[m].h == (int)mh) ok = 1;
    if (!ok) { mw = 1024; mh = 768; }
    uint32_t* gfb = VirtioGpu_SetMode(0, mw, mh);
    if (!gfb) return;
    uint32_t w = mw + 1920, h = mh > 1080 ? mh : 1080;
    uint64_t bytes = (uint64_t)w * h * 4, pages = (bytes + 4095) / 4096;
    uint64_t mem = PhysPages_Alloc(pages);
    if (!mem) { serial_puts("DM: no memory for the desktop surface\n"); return; }
    g_hw = (uint8_t*)gfb; g_hwPitch = mw * 4;
    framebuffer = (void*)(uintptr_t)mem; fb_pitch = w * 4; g_surface_pitch = w * 4;
    fb_width = mw; fb_height = mh; fb_bpp = 32;
    fb_red_pos = 16; fb_red_size = 8; fb_green_pos = 8; fb_green_size = 8; fb_blue_pos = 0; fb_blue_size = 8;
    g_primary = 1; g_m2sc = 1; g_surface = 1;
    { extern uint32_t desk_width, desk_height; desk_width = w; desk_height = h; }      /* the room it has; update_extent narrows it to the monitors actually present */
    serial_puts("DM: virtio-gpu is the main display\n");
}

/* Show the main screen's part of the surface on the main display. The cursor and modal loops ask often, so the
 * copy-and-flush is rate-limited to once a tick; DM_Tick flushes whatever was skipped. */
static void present_main_now(void) {
    for (uint32_t y = 0; y < fb_height; y++) {
        const uint32_t* src = (const uint32_t*)((const uint8_t*)framebuffer + (uint64_t)y * fb_pitch);
        uint32_t* dst = (uint32_t*)(g_hw + (uint64_t)y * g_hwPitch);
        for (uint32_t x = 0; x < fb_width; x++) dst[x] = src[x] | 0xFF000000u;
    }
    VirtioGpu_Present(0);
    g_dirty = 0; g_lastPresent = TickCount();
}
void DM_PresentMain(void) {
    if (!g_surface) return;

    present_main_now();
}

/* ---- the extended desktop ---------------------------------------------------------------------------------
 * The desktop is the main screen plus the extra monitor to its right (not while mirroring). QuickDraw, the cursor
 * and the Window Manager clip to this extent; the menu bar and desktop icons stay on the main screen. */
extern uint32_t desk_width, desk_height;
extern void rom_client_sync_display(void);
static void update_extent(void) {
    uint32_t w = fb_width, h = fb_height;
    if (g_surface && !g_mirror && g_n > 1 && g_d[1].info.width > 0) {
        w = fb_width + (uint32_t)g_d[1].info.width;
        if ((uint32_t)g_d[1].info.height > h) h = (uint32_t)g_d[1].info.height;
    }
    desk_width = w; desk_height = h;
    rom_client_sync_display();
    if (g_ticked) { extern void DrawDesktop(void); DrawDesktop(); }      /* paint the new area */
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
extern WindowPtr FrontWindow(void);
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
    if (!g_surface) return;
    uint32_t t = TickCount();
    if (t - g_lastPresent >= 2) present_main_now();
}
