/* polaris_dce.c - Polaris stage 2: the display engine (DCE 11.2) - vertical blank, page flips and modesetting.
 *
 * The firmware (GOP) has already lit a monitor: a CRTC scans its framebuffer through a DIG encoder and a UNIPHY transmitter. This
 * driver takes that over without first tearing it down, as a ladder - each rung runs only when the one before it checked out, and a
 * rung that does not stops the driver there, with the firmware framebuffer still showing what the Display Manager copies into it:
 *
 *   1  ATOM     the card's video BIOS parses and has the command tables (and the revisions) this driver speaks
 *   2  state    the CRTC scanning the firmware framebuffer is found: 32-bit linear, the size and pitch GOP reported, its address in
 *               VRAM the framebuffer's; its encoder, its transmitter and what kind of link (DisplayPort, HDMI, DVI)
 *   3  vblank   the CRTC's frame counter runs at a plausible refresh; that rate and its timing give the pixel clock
 *   4  monitor  the connector from the BIOS's object table; the monitor's EDID over its DDC line or DisplayPort AUX; the mode list
 *   5  flip     a second buffer in VRAM after the first; a flip to it, completed at vertical blank, and back
 *   6  modeset  the mode on the screen is set again by this driver from scratch (clock, timing, surface, encoder, link): the
 *               whole path a mode change takes, checked on a mode the monitor is known to show
 *
 * The log is put in NVRAM before the rungs that can leave the screen dark (5, 6), so a board that hangs there still says where.
 *
 * Modesetting follows AMD's way for these chips: the board's own video BIOS programs the pixel clock, CRTC timing, encoder and
 * transmitter (its ATOM command tables, run by atom.c); the driver programs the surface, line buffer and watermarks, and trains
 * DisplayPort links over AUX. Register offsets and table layouts are AMD's public ones (the DCE 11.2 register headers, atombios.h);
 * Linux's amdgpu is a behavioural reference only. One CRTC is driven; a GOP that lit several outputs gets flips on all of them but no
 * mode changes. Deferred: HDMI 2.0 rates (above 340 MHz: TMDS scrambling), DisplayPort HBR3 and MST, deep colour, audio. */
#include <stdint.h>
#include <string.h>
#include "pci.h"
#include "Platform/x86_64/atom.h"
#include "Platform/x86_64/polaris.h"
#include "Platform/x86_64/polaris_fw.h"
#include "Platform/x86_64/mmio.h"
#include "Platform/x86_64/diaglog.h"
#include "Platform/include/serial.h"
#include "Display/DisplayManager.h"
#include "stdio.h"

/* ---- registers (dword indices) ---- */
#define mmMM_INDEX                 0x0000
#define mmMM_DATA                  0x0001
#define mmVGA_RENDER_CONTROL       0x00C0
#define mmVGA_HDP_CONTROL          0x00CA
#define mmPIPE0_DMIF_BUFFER_CONTROL 0x0321   /* + pipe */
#define mmBIOS_SCRATCH_2           0x05CB
#define mmBIOS_SCRATCH_6           0x05CF
#define mmMC_SHARED_CHMAP          0x0801
#define mmMC_VM_FB_LOCATION        0x0809
#define mmCONFIG_MEMSIZE           0x150A
#define mmDC_GPIO_HPD_A            0x488D
/* per CRTC (+ kCrtcOff[n]) */
#define mmGRPH_ENABLE              0x1A00
#define mmGRPH_CONTROL             0x1A01
#define mmGRPH_PRIMARY_SURFACE_ADDRESS 0x1A04
#define mmGRPH_SECONDARY_SURFACE_ADDRESS 0x1A05
#define mmGRPH_PITCH               0x1A06
#define mmGRPH_PRIMARY_SURFACE_ADDRESS_HIGH 0x1A07
#define mmGRPH_SECONDARY_SURFACE_ADDRESS_HIGH 0x1A08
#define mmGRPH_SURFACE_OFFSET_X    0x1A09
#define mmGRPH_SURFACE_OFFSET_Y    0x1A0A
#define mmGRPH_X_START             0x1A0B
#define mmGRPH_Y_START             0x1A0C
#define mmGRPH_X_END               0x1A0D
#define mmGRPH_Y_END               0x1A0E
#define mmGRPH_UPDATE              0x1A11
#define mmGRPH_FLIP_CONTROL        0x1A12
#define mmLB_DATA_FORMAT           0x1AC0
#define mmLB_MEMORY_CTRL           0x1AC1
#define mmLB_DESKTOP_HEIGHT        0x1AC3
#define mmDPG_WATERMARK_MASK_CONTROL 0x1B32
#define mmDPG_PIPE_URGENCY_CONTROL 0x1B33
#define mmVIEWPORT_START           0x1B5C
#define mmVIEWPORT_SIZE            0x1B5D
#define mmCRTC_H_TOTAL             0x1B80
#define mmCRTC_H_BLANK_START_END   0x1B81
#define mmCRTC_H_SYNC_A            0x1B82
#define mmCRTC_H_SYNC_A_CNTL       0x1B83
#define mmCRTC_V_TOTAL             0x1B87
#define mmCRTC_V_BLANK_START_END   0x1B8D
#define mmCRTC_V_SYNC_A            0x1B8E
#define mmCRTC_V_SYNC_A_CNTL       0x1B8F
#define mmCRTC_CONTROL             0x1B9C
#define mmCRTC_INTERLACE_CONTROL   0x1B9E
#define mmCRTC_STATUS_POSITION     0x1BA4
#define mmCRTC_STATUS_FRAME_COUNT  0x1BA6
#define mmCRTC_MASTER_UPDATE_MODE  0x1BBE
/* per DIG (+ kDigOff[n]) */
#define mmDIG_FE_CNTL              0x4A00
#define mmDIG_BE_CNTL              0x4A47

static const uint32_t kCrtcOff[6] = { 0x0000, 0x0200, 0x0400, 0x2600, 0x2800, 0x2A00 };
static const uint32_t kDigOff[7]  = { 0x0000, 0x0100, 0x0200, 0x0300, 0x0400, 0x0500, 0x0A00 };
static const uint32_t kVgaControl[6] = { 0x00CC, 0x00CE, 0x00F8, 0x00F9, 0x00FA, 0x00FB };

enum { MODE_DP = 0, MODE_DVI = 2, MODE_HDMI = 3 };                     /* DIG_MODE and ATOM's encoder modes agree */
#define kMaxModes 48

typedef struct { uint32_t clock; uint16_t hd, hss, hse, ht, vd, vss, vse, vt; uint8_t nh, nv; } Timing;   /* clock in kHz */

static struct {
    volatile uint32_t* regs; uint32_t regBytes;
    AtomBios atom; bool atomOk;
    int ncrtc, crtc; uint32_t crtcMask;                     /* the CRTC driven, and every CRTC scanning the same buffer */
    uint64_t fbBase;                                        /* VRAM's address on the card (the memory controller's view) */
    uint64_t vramPhys; uint64_t barSize; uint64_t vramBytes;
    int dig, digMode, hpd, i2cLine, connId; uint16_t encObj; bool dualLinkOk;
    uint8_t dpcd[16]; int dpLanes, dpRate;                  /* the link trained or to be trained: lanes, rate in kHz (162000...) */
    uint8_t edid[256]; int edidLen;
    Timing modes[kMaxModes]; int nmodes;
    Timing cur; bool curClockKnown;
    uint32_t roomW, roomH;                                  /* the largest mode the desktop surface has room for */
    uint64_t off[2]; uint8_t* cpu[2]; uint32_t bufBytes;    /* the two scanout buffers: offsets in VRAM, CPU addresses */
    uint32_t pitch;                                         /* bytes per row of the current mode */
    int front; bool flipDue;
    uint32_t defaultDispclk, defaultSclk, defaultMclk;      /* FirmwareInfo, 10 kHz units */
    bool ready;
} g;

static uint32_t g_scratch[16384];                            /* 64 KiB: the ATOM tables' scratch area */

static void log_line(const char* s) { serial_puts(s); }

/* ---- register access: BAR 5, or the index/data pair for what lies past it ---- */
static uint32_t rd(uint32_t r) {
    if ((uint64_t)r * 4 < g.regBytes) return g.regs[r];
    g.regs[mmMM_INDEX] = r * 4; return g.regs[mmMM_DATA];
}
static void wr(uint32_t r, uint32_t v) {
    if ((uint64_t)r * 4 < g.regBytes) { g.regs[r] = v; return; }
    g.regs[mmMM_INDEX] = r * 4; g.regs[mmMM_DATA] = v;
}
static uint32_t cb_rd(void* c, uint32_t r) { (void)c; return rd(r); }
static void cb_wr(void* c, uint32_t r, uint32_t v) { (void)c; wr(r, v); }
/* ---- time: the TSC, its rate measured once against PIT channel 2 (the kernel's own timer is channel 0) ---- */
static uint64_t g_tscPerUs;
static inline uint64_t rdtsc(void) { uint32_t lo, hi; __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi)); return ((uint64_t)hi << 32) | lo; }
static inline uint8_t inb(uint16_t p) { uint8_t v; __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(p)); return v; }
static inline void outb(uint16_t p, uint8_t v) { __asm__ volatile("outb %0, %1" :: "a"(v), "Nd"(p)); }
static bool calibrate_tsc(void) {
    uint8_t p61 = inb(0x61);
    outb(0x61, (uint8_t)((p61 & ~0x02) | 0x01));                               /* channel 2's gate on, the speaker off */
    outb(0x43, 0xB0);                                                          /* channel 2, both bytes, mode 0: out goes high at zero */
    outb(0x42, 11932 & 0xFF); outb(0x42, 11932 >> 8);                         /* 10 ms at 1.193182 MHz */
    uint64_t t0 = rdtsc(), t1 = t0;
    bool ok = false;
    for (uint32_t i = 0; i < 50000000u; i++) if (inb(0x61) & 0x20) { t1 = rdtsc(); ok = true; break; }
    outb(0x61, p61);
    if (ok && t1 - t0 > 10000) g_tscPerUs = (t1 - t0) / 10000;
    return g_tscPerUs != 0;
}
static uint64_t now_us(void) { return g_tscPerUs ? rdtsc() / g_tscPerUs : 0; }
static void udelay(uint32_t us) {
    if (!g_tscPerUs) { for (uint32_t i = 0; i < us; i++) outb(0x80, 0); return; }   /* a write to port 0x80: about a microsecond */
    uint64_t end = rdtsc() + (uint64_t)us * g_tscPerUs;
    while (rdtsc() < end) __asm__ volatile("pause");
}
static void cb_delay(void* c, uint32_t us) { (void)c; udelay(us); }

static uint32_t crtc_rd(int c, uint32_t r) { return rd(r + kCrtcOff[c]); }
static void crtc_wr(int c, uint32_t r, uint32_t v) { wr(r + kCrtcOff[c], v); }
static uint32_t frame_count(int c) { return crtc_rd(c, mmCRTC_STATUS_FRAME_COUNT) & 0xFFFFFF; }

static bool run(int table, void* p, uint32_t n, const char* what) {
    if (Atom_Execute(&g.atom, table, p, n)) return true;
    char b[176]; snprintf(b, sizeof b, "[GPU] Polaris: ATOM %s failed: %s\n", what, g.atom.error); log_line(b);
    return false;
}
static void put16(uint8_t* p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t* p, uint32_t v) { put16(p, v & 0xFFFF); put16(p + 2, v >> 16); }
static uint16_t get16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t get32(const uint8_t* p) { return (uint32_t)get16(p) | ((uint32_t)get16(p + 2) << 16); }

static bool rung(int n, const char* name, bool ok, const char* detail) {
    char b[200]; snprintf(b, sizeof b, "[GPU] Polaris display rung %d (%s): %s%s%s\n", n, name, ok ? "ok" : "FAILED - stopping, the firmware framebuffer stays",
                          detail && *detail ? " - " : "", detail ? detail : "");
    log_line(b);
    return ok;
}

/* ================================================================================================================================
 * Rung 1: the video BIOS */
static bool need_table(int index, int frev, int crev, char* why, size_t n, const char* name) {
    uint8_t f = 0, c = 0;
    if (!Atom_CmdRevision(&g.atom, index, &f, &c)) { snprintf(why, n, "no %s table", name); return false; }
    if (f != frev || c != crev) { snprintf(why, n, "%s is revision %u.%u, this driver speaks %d.%d", name, f, c, frev, crev); return false; }
    return true;
}

static bool rung_atom(const uint8_t* rom, uint32_t len) {
    char why[96] = "";
    uint16_t off = 0, sz = 0;
    uint32_t scratchBytes = 20 * 1024;
    AtomCard card = { cb_rd, cb_wr, cb_delay, 0 };
    if (!Atom_Init(&g.atom, rom, len, card, g_scratch, sizeof g_scratch)) return rung(1, "ATOM", false, "the VBIOS does not parse");
    if (Atom_DataTable(&g.atom, kAtomDataVRAM_UsageByFirmware, &off, &sz, 0, 0) && sz >= 12) {
        uint32_t kb = get16(rom + off + 8);
        if (kb && kb * 1024u <= sizeof g_scratch) scratchBytes = kb * 1024u;
    }
    g.atom.scratchBytes = scratchBytes;
    uint8_t fr = 0, cr = 0;
    if (Atom_DataTable(&g.atom, kAtomDataFirmwareInfo, &off, &sz, &fr, &cr) && fr == 2 && sz >= 44) {
        g.defaultSclk = get32(rom + off + 8); g.defaultMclk = get32(rom + off + 12); g.defaultDispclk = get32(rom + off + 40);
    }
    bool ok = need_table(kAtomSetPixelClock, 1, 7, why, sizeof why, "SetPixelClock")
           && need_table(kAtomDIGxEncoderControl, 1, 5, why, sizeof why, "DIGxEncoderControl")
           && need_table(kAtomUNIPHYTransmitterControl, 1, 6, why, sizeof why, "UNIPHYTransmitterControl")
           && need_table(kAtomSelectCRTC_Source, 1, 3, why, sizeof why, "SelectCRTC_Source")
           && need_table(kAtomProcessAuxChannelTransaction, 1, 2, why, sizeof why, "ProcessAuxChannelTransaction")
           && need_table(kAtomProcessI2cChannelTransaction, 1, 1, why, sizeof why, "ProcessI2cChannelTransaction");
    static const int plain[] = { kAtomSetCRTC_UsingDTDTiming, kAtomEnableCRTC, kAtomBlankCRTC, kAtomEnableDispPowerGating,
                                 kAtomUpdateCRTC_DoubleBufferRegisters, kAtomEnableScaler, kAtomSetCRTC_OverScan };
    for (unsigned i = 0; ok && i < sizeof plain / sizeof plain[0]; i++)
        if (!Atom_CmdRevision(&g.atom, plain[i], &fr, &cr)) { snprintf(why, sizeof why, "command table %d missing", plain[i]); ok = false; }
    g.atomOk = ok;
    if (ok) snprintf(why, sizeof why, "scratch %u KiB, default clocks: engine %u MHz, memory %u MHz, display %u MHz", (unsigned)(scratchBytes / 1024),
                     (unsigned)(g.defaultSclk / 100), (unsigned)(g.defaultMclk / 100), (unsigned)(g.defaultDispclk / 100));
    return rung(1, "ATOM", ok, why);
}

/* ================================================================================================================================
 * Rung 2: what GOP left running */

/* DCE counts a line from the start of sync: sync [0, end), back porch, active [blank end, blank start), front porch to the total. */
static Timing read_timing(int c) {
    Timing t; memset(&t, 0, sizeof t);
    uint32_t ht = (crtc_rd(c, mmCRTC_H_TOTAL) & 0x3FFF) + 1, hb = crtc_rd(c, mmCRTC_H_BLANK_START_END), hs = crtc_rd(c, mmCRTC_H_SYNC_A);
    uint32_t vt = (crtc_rd(c, mmCRTC_V_TOTAL) & 0x3FFF) + 1, vb = crtc_rd(c, mmCRTC_V_BLANK_START_END), vs = crtc_rd(c, mmCRTC_V_SYNC_A);
    uint32_t hbs = hb & 0x3FFF, hbe = (hb >> 16) & 0x3FFF, hsw = ((hs >> 16) & 0x3FFF) - (hs & 0x3FFF);
    uint32_t vbs = vb & 0x3FFF, vbe = (vb >> 16) & 0x3FFF, vsw = ((vs >> 16) & 0x3FFF) - (vs & 0x3FFF);
    t.hd = (uint16_t)(hbs - hbe); t.ht = (uint16_t)ht; t.hss = (uint16_t)(t.hd + (ht - hbs)); t.hse = (uint16_t)(t.hss + hsw);
    t.vd = (uint16_t)(vbs - vbe); t.vt = (uint16_t)vt; t.vss = (uint16_t)(t.vd + (vt - vbs)); t.vse = (uint16_t)(t.vss + vsw);
    t.nh = (uint8_t)(crtc_rd(c, mmCRTC_H_SYNC_A_CNTL) & 1); t.nv = (uint8_t)(crtc_rd(c, mmCRTC_V_SYNC_A_CNTL) & 1);
    return t;
}

static bool rung_state(uint64_t gopPhys, uint32_t gopW, uint32_t gopH, uint32_t gopPitch, uint16_t device) {
    char why[160] = "";
    g.ncrtc = (device >= 0x67E0 && device <= 0x67FF) || (device >= 0x6980 && device <= 0x699F) ? 5 : 6;   /* Polaris 11/12: five */
    uint32_t loc = rd(mmMC_VM_FB_LOCATION);
    g.fbBase = (uint64_t)(loc & 0xFFFF) << 24;
    g.vramBytes = (uint64_t)rd(mmCONFIG_MEMSIZE) << 20;
    g.crtc = -1; g.crtcMask = 0;
    int active = 0;
    for (int c = 0; c < g.ncrtc; c++) {
        if (!(crtc_rd(c, mmCRTC_CONTROL) & 1)) continue;
        active++;
        uint64_t mc = ((uint64_t)crtc_rd(c, mmGRPH_PRIMARY_SURFACE_ADDRESS_HIGH) << 32) | (crtc_rd(c, mmGRPH_PRIMARY_SURFACE_ADDRESS) & ~0xFFu);
        uint64_t phys = g.vramPhys + (mc - g.fbBase);
        uint32_t ctl = crtc_rd(c, mmGRPH_CONTROL), pitchPx = crtc_rd(c, mmGRPH_PITCH) & 0x7FFF;
        uint32_t xe = crtc_rd(c, mmGRPH_X_END) & 0x7FFF, ye = crtc_rd(c, mmGRPH_Y_END) & 0x7FFF;
        char b[200];
        snprintf(b, sizeof b, "[GPU] Polaris: CRTC %d on: surface 0x%llx (CPU 0x%llx), %ux%u, pitch %u px, GRPH_CONTROL 0x%08x, enabled %u\n", c,
                 (unsigned long long)mc, (unsigned long long)phys, (unsigned)xe, (unsigned)ye, (unsigned)pitchPx, (unsigned)ctl,
                 (unsigned)(crtc_rd(c, mmGRPH_ENABLE) & 1));
        log_line(b);
        if (phys != gopPhys) continue;
        if ((ctl & 3) != 2 || ((ctl >> 8) & 7) != 0) { snprintf(why, sizeof why, "CRTC %d's surface is not 32-bit ARGB8888", c); continue; }
        if (((ctl >> 20) & 0xF) > 1) { snprintf(why, sizeof why, "CRTC %d's surface is tiled", c); continue; }
        if (pitchPx * 4 != gopPitch || xe != gopW || ye != gopH) { snprintf(why, sizeof why, "CRTC %d's surface is not GOP's %ux%u/%u", c, (unsigned)gopW, (unsigned)gopH, (unsigned)gopPitch); continue; }
        g.crtcMask |= 1u << c;
        if (g.crtc < 0) g.crtc = c;
    }
    if (g.crtc < 0) {
        if (!why[0]) snprintf(why, sizeof why, "%d CRTCs on, none scanning the firmware framebuffer at 0x%llx", active, (unsigned long long)gopPhys);
        return rung(2, "state", false, why);
    }
    g.cur = read_timing(g.crtc);
    g.off[0] = gopPhys - g.vramPhys; g.pitch = gopPitch;
    /* its encoder: the DIG front end fed by this CRTC (clock on), and the back end that front end drives */
    g.dig = -1; g.digMode = -1; int hpdSel = 7;
    for (int fe = 0; fe < 7 && g.dig < 0; fe++) {
        uint32_t f = rd(mmDIG_FE_CNTL + kDigOff[fe]);
        if ((int)(f & 7) != g.crtc || !(f & 0x1000000)) continue;
        for (int be = 0; be < 7; be++) {
            uint32_t b = rd(mmDIG_BE_CNTL + kDigOff[be]);
            if (((b >> 8) & 0x7F) & (1u << fe)) { g.dig = be; g.digMode = (int)((b >> 16) & 7); hpdSel = (int)((b >> 28) & 7); break; }
        }
    }
    if (g.dig < 0) return rung(2, "state", false, "no DIG encoder feeds the CRTC");
    if (g.digMode != MODE_DP && g.digMode != MODE_DVI && g.digMode != MODE_HDMI) {
        snprintf(why, sizeof why, "DIG %d is in mode %d (not DisplayPort, DVI or HDMI)", g.dig, g.digMode); return rung(2, "state", false, why);
    }
    g.hpd = hpdSel < 6 ? hpdSel : -1;
    snprintf(why, sizeof why, "CRTC %d (of %d, %d on), %ux%u total %ux%u, DIG %d in %s mode, HPD %d, VRAM %u MiB at 0x%llx on the card",
             g.crtc, g.ncrtc, active, g.cur.hd, g.cur.vd, g.cur.ht, g.cur.vt, g.dig,
             g.digMode == MODE_DP ? "DisplayPort" : g.digMode == MODE_HDMI ? "HDMI" : "DVI", g.hpd + 1,
             (unsigned)(g.vramBytes >> 20), (unsigned long long)g.fbBase);
    return rung(2, "state", true, why);
}

/* ================================================================================================================================
 * Rung 3: vertical blank */

/* The time n frames take, from one frame-counter step to the n-th after it; 0 when the counter does not move. */
static uint64_t time_frames(int c, uint32_t n) {
    uint64_t t0 = now_us(), lim = t0 + 100000;
    uint32_t f0 = frame_count(c);
    while (frame_count(c) == f0) if (now_us() > lim) return 0;
    uint64_t start = now_us();
    uint32_t f1 = frame_count(c);
    lim = start + (uint64_t)n * 60000 + 100000;
    while (((frame_count(c) - f1) & 0xFFFFFF) < n) if (now_us() > lim) return 0;
    return now_us() - start;
}

static bool rung_vblank(void) {
    char why[128];
    if (!calibrate_tsc()) return rung(3, "vblank", false, "no clock: PIT channel 2 does not count");
    uint64_t us = time_frames(g.crtc, 20);
    if (!us) return rung(3, "vblank", false, "the frame counter does not count");
    uint32_t mhz100 = (uint32_t)(2000000000ull / us);                      /* refresh in 1/100 Hz */
    if (mhz100 < 2000 || mhz100 > 25000) { snprintf(why, sizeof why, "refresh %u.%02u Hz is implausible", (unsigned)(mhz100 / 100), (unsigned)(mhz100 % 100)); return rung(3, "vblank", false, why); }
    g.cur.clock = (uint32_t)((uint64_t)g.cur.ht * g.cur.vt * 20 * 1000 / us);   /* kHz, from 20 frames */
    snprintf(why, sizeof why, "%u.%02u Hz, so a pixel clock of about %u kHz (TSC %u MHz)", (unsigned)(mhz100 / 100), (unsigned)(mhz100 % 100),
             (unsigned)g.cur.clock, (unsigned)g_tscPerUs);
    return rung(3, "vblank", true, why);
}

/* ================================================================================================================================
 * Rung 4: the connector and the monitor */

/* The display path whose encoder is our DIG: its connector, DDC/AUX line and hot-plug pin, from the BIOS's object table. */
static bool find_connector(char* why, size_t n) {
    uint16_t off = 0, sz = 0; uint8_t fr = 0, cr = 0;
    const uint8_t* rom = g.atom.rom;
    if (!Atom_DataTable(&g.atom, kAtomDataObject_Header, &off, &sz, &fr, &cr) || cr < 2) { snprintf(why, n, "no object table"); return false; }
    uint16_t support = get16(rom + off + 4), conTab = off + get16(rom + off + 6), encTab = off + get16(rom + off + 10), pathTab = off + get16(rom + off + 14);
    (void)encTab;
    int npaths = rom[pathTab];
    uint32_t p = pathTab + 4;
    g.connId = -1; g.i2cLine = -1;
    int hpdGpio = -1;
    for (int i = 0; i < npaths && p + 8 <= g.atom.len; i++) {
        uint16_t tag = get16(rom + p), size = get16(rom + p + 2), conn = get16(rom + p + 4);
        if (size < 8) break;
        if (tag & support) {
            for (uint32_t k = 8; k + 2 <= size; k += 2) {
                uint16_t obj = get16(rom + p + k);
                if (((obj >> 12) & 7) != 2) continue;                               /* an encoder */
                int id = obj & 0xFF, link = (obj >> 8) & 7, uniphy = id == 0x1E ? 0 : id == 0x20 ? 1 : id == 0x21 ? 2 : id == 0x25 ? 3 : -1;
                if (uniphy < 0) continue;
                int dig = uniphy == 3 ? 6 : uniphy * 2 + (link == 2);
                if (dig != g.dig) continue;
                g.encObj = obj; g.connId = conn & 0xFF;
                /* the connector's records: its DDC line, its hot-plug GPIO */
                int nc = rom[conTab];
                for (int j = 0; j < nc; j++) {
                    uint32_t o = conTab + 4 + (uint32_t)j * 8;
                    if (get16(rom + o) != conn) continue;
                    uint32_t r = off + get16(rom + o + 4);
                    for (int guard = 0; guard < 32 && r + 2 <= g.atom.len && rom[r] && rom[r + 1] && rom[r] <= 22; guard++) {
                        if (rom[r] == 1) g.i2cLine = rom[r + 2];                    /* I2C record: the line's id */
                        if (rom[r] == 2) hpdGpio = rom[r + 2];                      /* HPD record: a GPIO id */
                        r += rom[r + 1];
                    }
                }
                break;
            }
        }
        if (g.connId >= 0) break;
        p += size;
    }
    if (g.connId < 0) { snprintf(why, n, "no display path in the object table uses DIG %d", g.dig); return false; }
    if (hpdGpio >= 0 && Atom_DataTable(&g.atom, kAtomDataGPIO_Pin_LUT, &off, &sz, 0, 0)) {   /* the GPIO's pin: an HPD pin is a bit of DC_GPIO_HPD_A */
        for (uint32_t e = off + 4; e + 4 <= (uint32_t)off + sz; e += 4) {
            if (rom[e + 3] != hpdGpio || get16(rom + e) != mmDC_GPIO_HPD_A) continue;
            static const uint8_t bits[6] = { 0, 8, 16, 24, 26, 28 };
            for (int h = 0; h < 6; h++) if (rom[e + 2] == bits[h] && h != g.hpd) {
                char b[96]; snprintf(b, sizeof b, "[GPU] Polaris: object table says HPD %d, the encoder was set up with HPD %d\n", h + 1, g.hpd + 1); log_line(b);
                g.hpd = h;
            }
        }
    }
    g.dualLinkOk = g.connId == 0x02 || g.connId == 0x04;                    /* dual-link DVI-I / DVI-D */
    return true;
}

/* DisplayPort AUX through the BIOS: the request staged in the scratch area, the reply after it. Returns the reply's data length, or
 * -1; *reply gets the AUX reply code (native in bits 0-1, I2C in bits 2-3: 0 ack, 1 nack, 2 defer). */
static int aux_once(uint8_t req, uint32_t addr, const uint8_t* out, int size, uint8_t* in, uint8_t* reply) {
    uint8_t* s = (uint8_t*)g_scratch;
    uint8_t tx[20]; int txLen = 4;
    tx[0] = (uint8_t)addr; tx[1] = (uint8_t)(addr >> 8); tx[2] = (uint8_t)((req << 4) | ((addr >> 16) & 0xF));
    tx[3] = (uint8_t)(size ? size - 1 : 0);
    bool write = !(req & 1);
    if (write) { txLen = 4 + size; if (size) memcpy(tx + 4, out, (size_t)size); }
    tx[3] |= (uint8_t)((size == 0 ? 3 : txLen) << 4);
    memcpy(s + 4, tx, (size_t)txLen);
    uint8_t p[8] = { 0 };
    put16(p, 4); put16(p + 2, 20); p[4] = (uint8_t)g.i2cLine; p[5] = 0; p[7] = (uint8_t)(g.hpd < 0 ? 0 : g.hpd);
    if (!Atom_Execute(&g.atom, kAtomProcessAuxChannelTransaction, p, 8)) return -1;
    if (p[5] == 1 || p[5] == 2 || p[5] == 3) return -1;                    /* timeout, flags, error */
    *reply = p[5] >> 4;
    int got = p[6];
    if (!write && in) { if (got > size) got = size; memcpy(in, s + 20, (size_t)got); }
    return write ? size : got;
}
static int aux(uint8_t req, uint32_t addr, const uint8_t* out, int size, uint8_t* in) {
    for (int tries = 0; tries < 8; tries++) {
        uint8_t reply = 0;
        int r = aux_once(req, addr, out, size, in, &reply);
        if (r < 0) { udelay(400); continue; }
        if ((reply & 3) == 1) return -1;                                    /* native NACK */
        if ((reply & 3) == 2) { udelay(500); continue; }                    /* native DEFER */
        if (req < 8) {                                                      /* I2C over AUX */
            if (((reply >> 2) & 3) == 1) return -1;
            if (((reply >> 2) & 3) == 2) { udelay(500); continue; }
        }
        return r;
    }
    return -1;
}
static bool dpcd_read(uint32_t addr, uint8_t* buf, int n) { return aux(0x9, addr, 0, n, buf) == n; }
static bool dpcd_write(uint32_t addr, const uint8_t* buf, int n) { return aux(0x8, addr, buf, n, 0) == n; }
static bool dpcd_write1(uint32_t addr, uint8_t v) { return dpcd_write(addr, &v, 1); }

/* 128 bytes of EDID from offset `at` over I2C-over-AUX (16 at a time) */
static bool edid_block_aux(uint8_t at, uint8_t* out) {
    if (aux(0x4 /* I2C write, MOT */, 0x50, &at, 1, 0) != 1) return false;
    int got = 0;
    for (int guard = 0; got < 128 && guard < 32; guard++) {
        int r = aux(0x5 /* I2C read, MOT */, 0x50, 0, 16 < 128 - got ? 16 : 128 - got, out + got);
        if (r < 0) return false;
        got += r;
    }
    aux(0x1, 0x50, 0, 0, 0);                                                 /* the stop */
    return got == 128;
}

/* 128 bytes of EDID from offset `at` with the board's I2C engine on the connector's DDC line */
static bool hw_i2c(bool write, uint8_t reg, uint8_t* buf, int num) {
    uint8_t p[8] = { 0 };
    p[0] = 50; p[1] = reg; p[4] = write ? 1 : 0; p[5] = (uint8_t)num; p[6] = 0x50 << 1; p[7] = (uint8_t)g.i2cLine;
    if (!Atom_Execute(&g.atom, kAtomProcessI2cChannelTransaction, p, 8) || p[1] != 1) return false;
    if (!write && buf) memcpy(buf, g_scratch, (size_t)num);
    return true;
}
static bool edid_block_i2c(uint8_t at, uint8_t* out) { return hw_i2c(true, at, 0, 0) && hw_i2c(false, 0, out, 128); }

static bool edid_ok(const uint8_t* b) { uint8_t s = 0; for (int i = 0; i < 128; i++) s = (uint8_t)(s + b[i]); return s == 0; }

static void add_mode(const Timing* t) {
    if (g.nmodes >= kMaxModes || t->hd < 640 || t->vd < 480 || !t->clock) return;
    for (int i = 0; i < g.nmodes; i++) if (g.modes[i].hd == t->hd && g.modes[i].vd == t->vd) return;   /* the first of a size wins */
    g.modes[g.nmodes++] = *t;
}
static void dtd(const uint8_t* d) {
    uint32_t clk = get16(d) * 10u; if (!clk) return;
    if (d[17] & 0x80) return;                                                 /* interlaced */
    Timing t; memset(&t, 0, sizeof t);
    uint32_t ha = d[2] | ((d[4] & 0xF0u) << 4), hb = d[3] | ((d[4] & 0x0Fu) << 8), va = d[5] | ((d[7] & 0xF0u) << 4), vb = d[6] | ((d[7] & 0x0Fu) << 8);
    uint32_t hso = d[8] | ((d[11] & 0xC0u) << 2), hsw = d[9] | ((d[11] & 0x30u) << 4), vso = (d[10] >> 4) | ((d[11] & 0x0Cu) << 2), vsw = (d[10] & 0x0Fu) | ((d[11] & 0x03u) << 4);
    t.clock = clk; t.hd = (uint16_t)ha; t.ht = (uint16_t)(ha + hb); t.hss = (uint16_t)(ha + hso); t.hse = (uint16_t)(ha + hso + hsw);
    t.vd = (uint16_t)va; t.vt = (uint16_t)(va + vb); t.vss = (uint16_t)(va + vso); t.vse = (uint16_t)(va + vso + vsw);
    bool digitalSeparate = ((d[17] >> 3) & 3) == 3;
    t.nh = (uint8_t)!(d[17] & 0x02); t.nv = (uint8_t)(digitalSeparate ? !(d[17] & 0x04) : 1);
    add_mode(&t);
}
/* CVT with reduced blanking (VESA CVT 1.1): for standard timings the EDID gives by size and refresh only. */
static void cvt_rb(uint32_t w, uint32_t h, uint32_t hz, uint32_t vsync) {
    Timing t; memset(&t, 0, sizeof t);
    uint32_t hPeriodNs = (uint32_t)((1000000000ull / hz - 460000) / h);       /* estimated line time, ns */
    uint32_t vbi = 460000 / hPeriodNs + 1, minVbi = 3 + vsync + 6;
    if (vbi < minVbi) vbi = minVbi;
    t.hd = (uint16_t)w; t.ht = (uint16_t)(w + 160); t.hss = (uint16_t)(w + 48); t.hse = (uint16_t)(w + 80);
    t.vd = (uint16_t)h; t.vt = (uint16_t)(h + vbi); t.vss = (uint16_t)(h + 3); t.vse = (uint16_t)(h + 3 + vsync);
    t.clock = (uint32_t)((uint64_t)hz * t.ht * t.vt / 1000 / 250 * 250);       /* kHz, in 0.25 MHz steps */
    t.nh = 0; t.nv = 1;
    add_mode(&t);
}
static void fixed(uint32_t clk, int hd, int hfp, int hs, int hbp, int vd, int vfp, int vs, int vbp, int nh, int nv) {
    Timing t = { clk, (uint16_t)hd, (uint16_t)(hd + hfp), (uint16_t)(hd + hfp + hs), (uint16_t)(hd + hfp + hs + hbp),
                 (uint16_t)vd, (uint16_t)(vd + vfp), (uint16_t)(vd + vfp + vs), (uint16_t)(vd + vfp + vs + vbp), (uint8_t)nh, (uint8_t)nv };
    add_mode(&t);
}

static void build_modes(void) {
    const uint8_t* e = g.edid;
    for (int k = 0; k < 4; k++) dtd(e + 54 + 18 * k);                         /* the preferred timing first */
    if (g.edidLen >= 256 && e[128] == 0x02) {                                 /* CEA-861 extension: its detailed timings, then its video codes */
        const uint8_t* x = e + 128;
        for (int o = x[2]; o >= 4 && o + 18 <= 127; o += 18) dtd(x + o);
        for (int o = 4; o < x[2] && o < 127; ) {
            int tag = x[o] >> 5, len = x[o] & 31;
            if (tag == 2) for (int i = 1; i <= len && o + i < 127; i++) {
                switch (x[o + i] & 0x7F) {
                case 1:  fixed(25175, 640, 16, 96, 48, 480, 10, 2, 33, 1, 1); break;
                case 4:  fixed(74250, 1280, 110, 40, 220, 720, 5, 5, 20, 0, 0); break;
                case 16: fixed(148500, 1920, 88, 44, 148, 1080, 4, 5, 36, 0, 0); break;
                case 95: fixed(297000, 3840, 176, 88, 296, 2160, 8, 10, 72, 0, 0); break;
                default: break;
                }
            }
            o += len + 1;
        }
    }
    for (int k = 0; k < 8; k++) {                                             /* standard timings */
        int b0 = e[38 + 2 * k], b1 = e[39 + 2 * k];
        if (b0 == 0x01 || !b0) continue;
        uint32_t w = (uint32_t)(b0 + 31) * 8, h, vs;
        switch (b1 >> 6) { case 0: h = w * 10 / 16; vs = 6; break; case 1: h = w * 3 / 4; vs = 4; break; case 2: h = w * 4 / 5; vs = 7; break; default: h = w * 9 / 16; vs = 5; break; }
        cvt_rb(w, h, (uint32_t)(b1 & 0x3F) + 60, vs);
    }
    if (e[35] & 0x20) fixed(25175, 640, 16, 96, 48, 480, 10, 2, 33, 1, 1);  /* established: 640x480, 800x600, 1024x768 at 60 */
    if (e[35] & 0x01) fixed(40000, 800, 40, 128, 88, 600, 1, 4, 23, 0, 0);
    if (e[36] & 0x08) fixed(65000, 1024, 24, 136, 160, 768, 3, 6, 29, 1, 1);
}

/* What the link carries: DisplayPort by lanes and rate, TMDS up to 340 MHz (HDMI 1.4; HDMI 2.0's scrambling is deferred) or 165 MHz
 * per DVI link. And what the line buffer and the surface hold. */
static uint32_t max_clock(void) {
    if (g.digMode == MODE_DP) {
        uint32_t rate = g.dpcd[1] >= 0x14 ? 540000 : g.dpcd[1] >= 0x0A ? 270000 : 162000, lanes = g.dpcd[2] & 0x1F;
        if (lanes > 4) lanes = 4;
        return rate * lanes * 8 / 24;
    }
    if (g.digMode == MODE_HDMI) return 340000;
    return g.dualLinkOk ? 330000 : 165000;
}
static bool usable(const Timing* t) {
    return t->hd < 4096 && t->hd <= g.roomW && t->vd <= g.roomH && t->clock <= max_clock() && t->clock >= 20000 && t->ht > t->hse && t->vt > t->vse;
}

static bool rung_monitor(void) {
    char why[160];
    if (!find_connector(why, sizeof why)) return rung(4, "monitor", false, why);
    bool got = false;
    if (g.digMode == MODE_DP) {
        if (!dpcd_read(0x000, g.dpcd, 16)) { snprintf(why, sizeof why, "no DPCD over AUX line %d", g.i2cLine); return rung(4, "monitor", false, why); }
        char b[128]; snprintf(b, sizeof b, "[GPU] Polaris: DisplayPort %u.%u sink, %u lanes at up to %u.%02u Gb/s\n", g.dpcd[0] >> 4, g.dpcd[0] & 15,
                              g.dpcd[2] & 0x1F, (unsigned)(g.dpcd[1] * 27 / 100), (unsigned)(g.dpcd[1] * 27 % 100)); log_line(b);
        got = edid_block_aux(0, g.edid);
        if (got && g.edid[126] && edid_block_aux(128, g.edid + 128) && edid_ok(g.edid + 128)) g.edidLen = 256; else g.edidLen = 128;
    } else {
        got = edid_block_i2c(0, g.edid);
        if (got && g.edid[126] && edid_block_i2c(128, g.edid + 128) && edid_ok(g.edid + 128) && g.edid[128] != 0) g.edidLen = 256; else g.edidLen = 128;
    }
    if (!got || !edid_ok(g.edid) || g.edid[0] != 0 || g.edid[1] != 0xFF) {
        snprintf(why, sizeof why, "no valid EDID on line %d (connector type 0x%02x)", g.i2cLine, (unsigned)g.connId);
        return rung(4, "monitor", false, why);
    }
    build_modes();
    /* the mode on the screen: its clock from the EDID when one of its timings is the same, else the one measured */
    g.curClockKnown = false;
    for (int i = 0; i < g.nmodes; i++) {
        const Timing* m = &g.modes[i];
        if (m->hd == g.cur.hd && m->vd == g.cur.vd && m->ht == g.cur.ht && m->vt == g.cur.vt) { g.cur.clock = m->clock; g.cur.nh = m->nh; g.cur.nv = m->nv; g.curClockKnown = true; break; }
    }
    if (!g.curClockKnown) { add_mode(&g.cur); }
    int n = 0; for (int i = 0; i < g.nmodes; i++) if (usable(&g.modes[i])) n++;
    snprintf(why, sizeof why, "connector 0x%02x, line %d, EDID %d bytes, %d timings, %d usable (up to %u kHz); the mode on screen is %s at %u kHz",
             (unsigned)g.connId, g.i2cLine, g.edidLen, g.nmodes, n, (unsigned)max_clock(), g.curClockKnown ? "the EDID's" : "not in the EDID",
             (unsigned)g.cur.clock);
    return rung(4, "monitor", true, why);
}

/* ================================================================================================================================
 * Rung 5: two buffers and a flip */

static uint32_t mode_pitch(uint32_t w) { return ((w + 63) & ~63u) * 4; }

static void set_scanout(uint64_t off, uint32_t pitch) {
    uint64_t mc = g.fbBase + off;
    for (int c = 0; c < g.ncrtc; c++) {
        if (!(g.crtcMask & (1u << c))) continue;
        crtc_wr(c, mmGRPH_FLIP_CONTROL, crtc_rd(c, mmGRPH_FLIP_CONTROL) & ~0x11u);   /* at vertical blank, not horizontal, not at once */
        crtc_wr(c, mmGRPH_PITCH, pitch / 4);
        crtc_wr(c, mmGRPH_PRIMARY_SURFACE_ADDRESS_HIGH, (uint32_t)(mc >> 32));
        crtc_wr(c, mmGRPH_PRIMARY_SURFACE_ADDRESS, (uint32_t)mc & ~0xFFu);          /* the low half's write starts the update */
        (void)crtc_rd(c, mmGRPH_PRIMARY_SURFACE_ADDRESS);
    }
}
static bool flip_done(uint32_t timeoutUs) {
    uint64_t lim = now_us() + timeoutUs;
    while (now_us() < lim) {
        bool pending = false;
        for (int c = 0; c < g.ncrtc; c++) if ((g.crtcMask & (1u << c)) && (crtc_rd(c, mmGRPH_UPDATE) & 0x4)) pending = true;
        if (!pending) return true;
    }
    return false;
}
static uint8_t* map_vram(uint64_t off, uint64_t bytes) {
    uint64_t phys = g.vramPhys + off;
    if (phys + bytes <= 0x100000000ull) return (uint8_t*)(uintptr_t)phys;   /* under 4 GiB: the boot tables map it, like GOP's buffer */
    return (uint8_t*)Mmio_Map(phys, bytes);
}

static bool rung_flip(void) {
    char why[160];
    uint64_t biggest = (uint64_t)g.pitch * g.cur.vd;
    for (int i = 0; i < g.nmodes; i++) if (usable(&g.modes[i])) { uint64_t b = (uint64_t)mode_pitch(g.modes[i].hd) * g.modes[i].vd; if (b > biggest) biggest = b; }
    g.bufBytes = (uint32_t)((biggest + 0xFFFFF) & ~0xFFFFFull);
    g.off[1] = (g.off[0] + g.bufBytes + 0xFFFFF) & ~0xFFFFFull;
    uint64_t end = g.off[1] + g.bufBytes;
    if (end > g.barSize || end > g.vramBytes) {
        snprintf(why, sizeof why, "two %u MiB buffers from VRAM offset 0x%llx do not fit the %llu MiB aperture", (unsigned)(g.bufBytes >> 20),
                 (unsigned long long)g.off[0], (unsigned long long)(g.barSize >> 20));
        return rung(5, "flip", false, why);
    }
    g.cpu[0] = map_vram(g.off[0], g.bufBytes); g.cpu[1] = map_vram(g.off[1], g.bufBytes);
    if (!g.cpu[0] || !g.cpu[1]) return rung(5, "flip", false, "no mapping for the second buffer");
    for (uint32_t y = 0; y < g.cur.vd; y++) memcpy(g.cpu[1] + (uint64_t)y * g.pitch, g.cpu[0] + (uint64_t)y * g.pitch, (size_t)g.cur.hd * 4);   /* the same picture */
    for (int c = 0; c < g.ncrtc; c++) if (g.crtcMask & (1u << c)) crtc_wr(c, mmCRTC_MASTER_UPDATE_MODE, 0);   /* anywhere in vertical blank */
    uint32_t frameUs = (uint32_t)((uint64_t)g.cur.ht * g.cur.vt * 1000 / (g.cur.clock ? g.cur.clock : 60000));
    DiagLog_FlushNow();
    uint32_t f0 = frame_count(g.crtc);
    set_scanout(g.off[1], g.pitch);
    bool ok = flip_done(frameUs * 3 + 20000);
    uint64_t mc = ((uint64_t)crtc_rd(g.crtc, mmGRPH_PRIMARY_SURFACE_ADDRESS_HIGH) << 32) | (crtc_rd(g.crtc, mmGRPH_PRIMARY_SURFACE_ADDRESS) & ~0xFFu);
    uint32_t f1 = frame_count(g.crtc);
    set_scanout(g.off[0], g.pitch);
    bool back = flip_done(frameUs * 3 + 20000);
    if (!ok || !back) { snprintf(why, sizeof why, "the flip did not complete within three frames (%s)", ok ? "back" : "there"); return rung(5, "flip", false, why); }
    if (mc != g.fbBase + g.off[1]) { snprintf(why, sizeof why, "the surface address reads 0x%llx after the flip", (unsigned long long)mc); return rung(5, "flip", false, why); }
    if (f1 == f0) return rung(5, "flip", false, "the frame counter stopped");
    g.front = 0; g.flipDue = false;
    snprintf(why, sizeof why, "buffers at VRAM 0x%llx and 0x%llx, %u MiB each, %s; flip there and back in vertical blank", (unsigned long long)g.off[0],
             (unsigned long long)g.off[1], (unsigned)(g.bufBytes >> 20), g.vramPhys + end <= 0x100000000ull ? "mapped as GOP's" : "mapped uncached");
    return rung(5, "flip", true, why);
}

/* ================================================================================================================================
 * Rung 6 and later mode changes: modesetting */

static void scratch_lock(bool lock) {
    uint32_t s6 = rd(mmBIOS_SCRATCH_6);
    if (lock) { s6 |= 0x100; s6 &= ~0x10u; } else { s6 &= ~0x100u; s6 |= 0x10; }   /* CRITICAL_STATE, ACC_MODE */
    wr(mmBIOS_SCRATCH_6, s6);
}
static void vga_enable(bool on) { uint32_t v = rd(kVgaControl[g.crtc]) & ~1u; wr(kVgaControl[g.crtc], v | (on ? 1u : 0u)); }

static bool crtc_cmd(int table, uint8_t enable, const char* what) {
    uint8_t p[12] = { 0 }; p[0] = (uint8_t)g.crtc; p[1] = enable;
    return run(table, p, table == kAtomBlankCRTC ? 12 : 4, what);
}

static int enc_mode(void) { return g.digMode; }
static bool dual_link(uint32_t clock) { return g.digMode == MODE_DVI && g.dualLinkOk && clock > 165000; }

static bool dig_encoder(uint8_t action, uint32_t clock) {
    uint8_t p[16] = { 0 };
    p[0] = (uint8_t)g.dig; p[1] = action;
    if (action == 0x0F) {                                                    /* stream setup */
        p[2] = (uint8_t)enc_mode();
        p[3] = (uint8_t)(g.digMode == MODE_DP ? g.dpLanes : dual_link(clock) ? 8 : 4);
        put32(p + 4, clock / 10); p[8] = 2 /* 8 bits per colour */; p[9] = (uint8_t)(g.digMode == MODE_DP ? g.dpRate / 27000 : 0);
    } else if (action == 0x10) p[2] = 0;                                    /* panel mode: external DisplayPort */
    return run(kAtomDIGxEncoderControl, p, 16, "DIGxEncoderControl");
}

static bool transmitter(uint8_t action, uint32_t clock, uint8_t laneSet) {
    uint8_t p[16] = { 0 };
    int uniphy = (g.encObj & 0xFF) == 0x1E ? 0 : (g.encObj & 0xFF) == 0x20 ? 1 : (g.encObj & 0xFF) == 0x21 ? 2 : 3;
    bool linkB = ((g.encObj >> 8) & 7) == 2;
    p[0] = (uint8_t)(uniphy == 3 ? 6 : uniphy * 2 + linkB);                  /* PHY A..G */
    p[1] = action;
    p[2] = action == 11 ? laneSet : (uint8_t)enc_mode();
    p[3] = (uint8_t)(g.digMode == MODE_DP ? g.dpLanes : dual_link(clock) ? 8 : 4);
    put32(p + 4, g.digMode == MODE_DP ? (uint32_t)g.dpRate / 10 : clock / 10);
    p[8] = (uint8_t)(g.hpd < 0 ? 0 : g.hpd + 1); p[9] = (uint8_t)(1u << g.dig); p[10] = (uint8_t)g.connId;
    return run(kAtomUNIPHYTransmitterControl, p, 16, "UNIPHYTransmitterControl");
}

/* ---- DisplayPort link training: clock recovery, then channel equalization, each driven by what the sink asks for ---- */
static uint8_t g_train[4];
static void dp_vs_emph(void) {
    transmitter(11 /* SETUP_VSEMPH */, 0, g_train[0]);
    dpcd_write(0x103, g_train, g.dpLanes);
}
static void dp_adjust(const uint8_t* st) {
    uint8_t v = 0, pe = 0;
    for (int l = 0; l < g.dpLanes; l++) {
        uint8_t b = st[4 + l / 2] >> ((l & 1) * 4);
        if ((b & 3) > v) v = b & 3;
        if (((b >> 2) & 3) > pe) pe = (b >> 2) & 3;
    }
    uint8_t t = (uint8_t)(v | (pe << 3));
    if (v >= 3) t |= 0x04;
    if (pe >= 3) t |= 0x20;
    for (int l = 0; l < 4; l++) g_train[l] = t;
}
static bool dp_cr_ok(const uint8_t* st) { for (int l = 0; l < g.dpLanes; l++) if (!((st[l / 2] >> ((l & 1) * 4)) & 1)) return false; return true; }
static bool dp_eq_ok(const uint8_t* st) {
    if (!(st[2] & 1)) return false;                                         /* interlane align done */
    for (int l = 0; l < g.dpLanes; l++) if (((st[l / 2] >> ((l & 1) * 4)) & 7) != 7) return false;
    return true;
}
static void dp_delay(bool cr) {
    uint8_t interval = g.dpcd[0x0E] & 0x7F;
    udelay(interval ? interval * 4000u : cr ? 100u : 400u);
}

static bool dp_train(char* why, size_t n) {
    uint8_t st[6];
    if (g.dpcd[0] >= 0x11) { dpcd_write1(0x600, 1); udelay(1000); }       /* sink power D0 */
    dpcd_write1(0x107, (g.dpcd[3] & 1) ? 0x10 : 0);                         /* downspread */
    dpcd_write1(0x101, (uint8_t)(g.dpLanes | ((g.dpcd[2] & 0x80) ? 0x80 : 0)));   /* lane count, enhanced framing */
    dpcd_write1(0x100, (uint8_t)(g.dpRate / 27000));                        /* link rate */
    dig_encoder(0x08 /* training start */, 0);
    dpcd_write1(0x102, 0);
    /* clock recovery */
    dig_encoder(0x09 /* pattern 1 */, 0); dpcd_write1(0x102, 1);
    memset(g_train, 0, sizeof g_train); dp_vs_emph(); udelay(400);
    bool cr = false; uint8_t lastV = 0xFF; int same = 0;
    for (int guard = 0; guard < 40; guard++) {
        dp_delay(true);
        if (!dpcd_read(0x202, st, 6)) break;
        if (dp_cr_ok(st)) { cr = true; break; }
        bool allMax = true; for (int l = 0; l < g.dpLanes; l++) if (!(g_train[l] & 0x04)) allMax = false;
        if (allMax) break;
        if ((g_train[0] & 3) == lastV) { if (++same == 5) break; } else same = 0;
        lastV = g_train[0] & 3;
        dp_adjust(st); dp_vs_emph();
    }
    bool eq = false;
    if (cr) {                                                               /* channel equalization */
        bool tps3 = (g.dpcd[2] & 0x40) != 0;
        dig_encoder(tps3 ? 0x13 : 0x0A, 0); dpcd_write1(0x102, tps3 ? 3 : 2);
        for (int tries = 0; tries <= 5; tries++) {
            dp_delay(false);
            if (!dpcd_read(0x202, st, 6)) break;
            if (dp_eq_ok(st)) { eq = true; break; }
            dp_adjust(st); dp_vs_emph();
        }
    }
    udelay(400);
    dpcd_write1(0x102, 0);
    dig_encoder(0x0B /* training complete */, 0);
    if (!cr) snprintf(why, n, "DisplayPort clock recovery failed (%d lanes at %d kHz)", g.dpLanes, g.dpRate);
    else if (!eq) snprintf(why, n, "DisplayPort channel equalization failed (%d lanes at %d kHz)", g.dpLanes, g.dpRate);
    return cr && eq;
}

static bool dp_link_config(uint32_t clock) {
    static const int rates[3] = { 162000, 270000, 540000 };
    int maxRate = g.dpcd[1] >= 0x14 ? 540000 : g.dpcd[1] >= 0x0A ? 270000 : 162000, maxLanes = g.dpcd[2] & 0x1F;
    for (int r = 0; r < 3 && rates[r] <= maxRate; r++)
        for (int l = 1; l <= maxLanes && l <= 4; l <<= 1)
            if ((uint64_t)l * (uint64_t)rates[r] * 8 / 24 >= clock) { g.dpLanes = l; g.dpRate = rates[r]; return true; }
    return false;
}

/* ---- the line buffer and the display's memory priority (watermarks), for one display on the card ---- */
static void bandwidth(const Timing* t) {
    int c = g.crtc; uint32_t memCfg, alloc;
    if (t->hd < 1920) { memCfg = 1; alloc = 2; } else if (t->hd < 2560) { memCfg = 2; alloc = 2; } else { memCfg = 0; alloc = 4; }
    crtc_wr(c, mmLB_MEMORY_CTRL, (crtc_rd(c, mmLB_MEMORY_CTRL) & ~0x300000u) | (memCfg << 20));
    wr(mmPIPE0_DMIF_BUFFER_CONTROL + (uint32_t)c, (rd(mmPIPE0_DMIF_BUFFER_CONTROL + (uint32_t)c) & ~7u) | alloc);
    for (int i = 0; i < 2000 && !(rd(mmPIPE0_DMIF_BUFFER_CONTROL + (uint32_t)c) & 0x10); i++) udelay(1);
    uint32_t lbSize = memCfg == 1 ? 1920 * 2 : memCfg == 2 ? 2560 * 2 : 4096 * 2;
    /* latency watermark (ns) the way AMD's driver computes it: memory latency, the other heads' returns, the pipe, and line fill */
    uint32_t active = (uint32_t)((uint64_t)t->hd * 1000000 / t->clock), line = (uint32_t)((uint64_t)t->ht * 1000000 / t->clock);
    if (line > 65535) line = 65535;
    static const uint8_t chans[9] = { 1, 2, 4, 8, 3, 6, 10, 12, 16 };
    uint32_t ch = (rd(mmMC_SHARED_CHMAP) >> 12) & 0xF; ch = ch < 9 ? chans[ch] : 1;
    uint64_t yclk = (uint64_t)g.defaultMclk * 10, sclk = (uint64_t)g.defaultSclk * 10, disp = t->clock;       /* kHz */
    uint64_t dramBw = ch * 4 * yclk * 7 / 10 / 1000, returnBw = 32 * sclk * 8 / 10 / 1000, dmifBw = 32 * disp * 8 / 10 / 1000;   /* MB/s */
    uint64_t avail = dramBw < returnBw ? dramBw : returnBw; if (dmifBw < avail) avail = dmifBw;
    uint32_t wm = 0;
    if (avail) {
        uint32_t chunk = (uint32_t)(512 * 8 * 1000 / avail), cursor = (uint32_t)(128 * 4 * 1000 / avail), dc = (uint32_t)(40000000 / disp);
        uint32_t latency = 2000 + (2 * chunk + cursor) + dc;
        uint64_t fill = (uint64_t)12288 * disp / (2000 + 512); if (avail < fill) fill = avail;
        if (disp * 4 / 1000 < fill) fill = disp * 4 / 1000;
        uint32_t lineFill = fill ? (uint32_t)((uint64_t)2 * t->hd * 4 * 1000 / fill) : 0;
        wm = lineFill < active ? latency : latency + (lineFill - active);
        if (wm > 65535) wm = 65535;
    }
    (void)lbSize;
    uint32_t mask = crtc_rd(c, mmDPG_WATERMARK_MASK_CONTROL);
    for (uint32_t set = 1; set <= 2; set++) {                                /* watermark sets A and B: the same here (one clock state) */
        crtc_wr(c, mmDPG_WATERMARK_MASK_CONTROL, (mask & ~0x700u) | (set << 8));
        crtc_wr(c, mmDPG_PIPE_URGENCY_CONTROL, (wm & 0xFFFF) | (line << 16));
    }
    crtc_wr(c, mmDPG_WATERMARK_MASK_CONTROL, mask);
}

/* The surface: the buffer, its pitch, the size scanned and the viewport (GOP's format and tiling kept). */
static void set_surface(const Timing* t, uint64_t off, uint32_t pitch) {
    int c = g.crtc;
    uint64_t mc = g.fbBase + off;
    vga_enable(false);
    crtc_wr(c, mmGRPH_FLIP_CONTROL, crtc_rd(c, mmGRPH_FLIP_CONTROL) & ~0x11u);
    crtc_wr(c, mmGRPH_PRIMARY_SURFACE_ADDRESS_HIGH, (uint32_t)(mc >> 32)); crtc_wr(c, mmGRPH_SECONDARY_SURFACE_ADDRESS_HIGH, (uint32_t)(mc >> 32));
    crtc_wr(c, mmGRPH_PRIMARY_SURFACE_ADDRESS, (uint32_t)mc & ~0xFFu); crtc_wr(c, mmGRPH_SECONDARY_SURFACE_ADDRESS, (uint32_t)mc & ~0xFFu);
    crtc_wr(c, mmGRPH_SURFACE_OFFSET_X, 0); crtc_wr(c, mmGRPH_SURFACE_OFFSET_Y, 0);
    crtc_wr(c, mmGRPH_X_START, 0); crtc_wr(c, mmGRPH_Y_START, 0);
    crtc_wr(c, mmGRPH_X_END, t->hd); crtc_wr(c, mmGRPH_Y_END, t->vd);
    crtc_wr(c, mmGRPH_PITCH, pitch / 4);
    crtc_wr(c, mmGRPH_ENABLE, 1);
    crtc_wr(c, mmLB_DESKTOP_HEIGHT, t->vd);
    crtc_wr(c, mmVIEWPORT_START, 0);
    crtc_wr(c, mmVIEWPORT_SIZE, ((uint32_t)t->hd << 16) | (((uint32_t)t->vd + 1) & ~1u));
    crtc_wr(c, mmCRTC_MASTER_UPDATE_MODE, 0);
    bandwidth(t);
}

/* A mode, from scratch, on the CRTC, encoder and transmitter GOP chose; shown from buffer `buf`. */
static bool modeset(const Timing* t, int buf, char* why, size_t n) {
    if (g.digMode == MODE_DP && !dp_link_config(t->clock)) { snprintf(why, n, "%u kHz does not fit the DisplayPort link", (unsigned)t->clock); return false; }
    uint32_t pitch = mode_pitch(t->hd);
    for (uint32_t y = 0; y < t->vd; y++) memset(g.cpu[buf] + (uint64_t)y * pitch, 0, (size_t)t->hd * 4);   /* black until the first frame */
    uint8_t p[24];
    bool ok = true;
    /* the encoder's preparation: the BIOS told that a driver now owns the display, the CRTC's source */
    { uint32_t s6 = rd(mmBIOS_SCRATCH_6) | 0x20000000u; wr(mmBIOS_SCRATCH_6, s6); wr(mmBIOS_SCRATCH_2, rd(mmBIOS_SCRATCH_2) & ~(0x20000000u | 0x10000u)); }
    scratch_lock(true);
    memset(p, 0, sizeof p); p[0] = (uint8_t)g.crtc; p[1] = (uint8_t)(0x03 + (g.dig ? 5 + g.dig : 0)); p[2] = (uint8_t)enc_mode(); p[3] = 2;   /* DIG1=0x03, DIG2..7=0x09..0x0e */
    ok = ok && run(kAtomSelectCRTC_Source, p, 4, "SelectCRTC_Source");
    /* the CRTC off */
    ok = ok && crtc_cmd(kAtomEnableDispPowerGating, 0, "EnableDispPowerGating");
    ok = ok && crtc_cmd(kAtomUpdateCRTC_DoubleBufferRegisters, 1, "lock");
    vga_enable(true); ok = ok && crtc_cmd(kAtomBlankCRTC, 1, "BlankCRTC"); vga_enable(false);
    ok = ok && crtc_cmd(kAtomEnableCRTC, 0, "EnableCRTC off");
    if (ok && g.defaultDispclk) {                                            /* the display clock the BIOS gives as its default (once) */
        static bool done;
        if (!done) {
            uint8_t q[8] = { 0 }; put32(q, g.defaultDispclk); q[4] = 0; q[5] = 8 /* GCK DFS */;
            ok = run(kAtomSetDCEClock, q, 8, "SetDCEClock DISPCLK");
            memset(q, 0, sizeof q); q[4] = 1; q[5] = 8;
            ok = ok && run(kAtomSetDCEClock, q, 8, "SetDCEClock DPREFCLK");
            done = ok;
        }
    }
    /* clock, timing, surface */
    memset(p, 0, sizeof p);
    put32(p, t->clock * 10);                                                  /* 100 Hz units */
    p[4] = (uint8_t)(g.digMode == MODE_DP ? 11 /* DP DTO */ : 20 + g.dig);   /* COMBOPHY PLL0..5: the transmitter's own */
    p[5] = (uint8_t)(g.encObj & 0xFF); p[6] = (uint8_t)enc_mode();
    p[7] = dual_link(t->clock) ? 0x08 : 0; p[8] = (uint8_t)g.crtc;
    ok = ok && run(kAtomSetPixelClock, p, 16, "SetPixelClock");
    memset(p, 0, sizeof p);
    put16(p + 0, t->hd); put16(p + 2, t->ht - t->hd); put16(p + 4, t->vd); put16(p + 6, t->vt - t->vd);
    put16(p + 8, t->hss - t->hd); put16(p + 10, t->hse - t->hss); put16(p + 12, t->vss - t->vd); put16(p + 14, t->vse - t->vss);
    put16(p + 16, (t->nh ? 0x02u : 0) | (t->nv ? 0x04u : 0)); p[20] = (uint8_t)g.crtc;
    ok = ok && run(kAtomSetCRTC_UsingDTDTiming, p, 24, "SetCRTC_UsingDTDTiming");
    if (ok) set_surface(t, g.off[buf], pitch);
    memset(p, 0, sizeof p); p[8] = (uint8_t)g.crtc;
    ok = ok && run(kAtomSetCRTC_OverScan, p, 12, "SetCRTC_OverScan");
    memset(p, 0, sizeof p); p[0] = (uint8_t)g.crtc; p[1] = 0;
    ok = ok && run(kAtomEnableScaler, p, 4, "EnableScaler");
    /* the encoder off (it is set up again for the new clock) */
    if (ok && g.digMode == MODE_DP) { dig_encoder(0x0C /* video off */, 0); if (g.dpcd[0] >= 0x11) { dpcd_write1(0x600, 2); udelay(1000); } }
    ok = ok && transmitter(0 /* disable */, t->clock, 0);
    crtc_wr(g.crtc, mmLB_DATA_FORMAT, crtc_rd(g.crtc, mmLB_DATA_FORMAT) & ~0x8u);   /* not interleaved */
    /* the CRTC on */
    ok = ok && crtc_cmd(kAtomEnableCRTC, 1, "EnableCRTC on");
    vga_enable(true); ok = ok && crtc_cmd(kAtomBlankCRTC, 0, "unblank"); vga_enable(false);
    ok = ok && crtc_cmd(kAtomUpdateCRTC_DoubleBufferRegisters, 0, "unlock");
    /* the encoder and the link on */
    ok = ok && dig_encoder(0x0F /* stream setup */, t->clock) && dig_encoder(0x10 /* panel mode */, t->clock);
    ok = ok && transmitter(1 /* enable */, t->clock, 0);
    if (ok && g.digMode == MODE_DP) { ok = dp_train(why, n); dig_encoder(0x0D /* video on */, 0); }
    scratch_lock(false);
    if (!ok) { if (!why[0]) snprintf(why, n, "a command table failed (see above)"); return false; }
    /* did it take: the timing reads back, the CRTC runs at the rate the mode makes */
    if ((crtc_rd(g.crtc, mmCRTC_H_TOTAL) & 0x3FFF) != (uint32_t)t->ht - 1u || (crtc_rd(g.crtc, mmCRTC_V_TOTAL) & 0x3FFF) != (uint32_t)t->vt - 1u) {
        snprintf(why, n, "the CRTC's totals read %u/%u, not %u/%u", (unsigned)((crtc_rd(g.crtc, mmCRTC_H_TOTAL) & 0x3FFF) + 1),
                 (unsigned)((crtc_rd(g.crtc, mmCRTC_V_TOTAL) & 0x3FFF) + 1), t->ht, t->vt);
        return false;
    }
    if (!(crtc_rd(g.crtc, mmCRTC_CONTROL) & 1)) { snprintf(why, n, "the CRTC did not come back on"); return false; }
    uint64_t us = time_frames(g.crtc, 10);
    uint64_t want = (uint64_t)t->ht * t->vt * 10 * 1000 / t->clock;
    if (!us || us * 100 < want * 97 || us * 100 > want * 103) { snprintf(why, n, "10 frames took %llu us, the mode makes %llu", (unsigned long long)us, (unsigned long long)want); return false; }
    if (g.digMode == MODE_DP) {
        uint8_t st[6];
        if (!dpcd_read(0x202, st, 6) || !dp_eq_ok(st)) { snprintf(why, n, "the DisplayPort link does not hold"); return false; }
    }
    g.cur = *t; g.curClockKnown = true; g.pitch = pitch; g.front = buf; g.flipDue = false;
    return true;
}

static bool rung_modeset(void) {
    char why[200] = "";
    if (g.crtcMask & (g.crtcMask - 1)) return rung(6, "modeset", false, "GOP lit more than one output: flips only, no mode changes");
    DiagLog_FlushNow();
    Timing t = g.cur;
    bool ok = modeset(&t, 0, why, sizeof why);
    if (!ok) {
        char b[240]; snprintf(b, sizeof b, "[GPU] Polaris: modeset of the mode on screen failed (%s); once more\n", why); log_line(b);
        why[0] = 0;
        ok = modeset(&t, 0, why, sizeof why);
    }
    if (ok) snprintf(why, sizeof why, "%ux%u at %u kHz set again from scratch (%s)%s", t.hd, t.vd, (unsigned)t.clock,
                     g.digMode == MODE_DP ? "DisplayPort" : g.digMode == MODE_HDMI ? "HDMI" : "DVI",
                     g.digMode == MODE_DP ? (g.dpLanes == 4 ? ", 4 lanes" : g.dpLanes == 2 ? ", 2 lanes" : ", 1 lane") : "");
    return rung(6, "modeset", ok, why);
}

/* ================================================================================================================================
 * The ladder, and what the Display Manager calls */

static bool display_ladder(const pci_device_t* d, volatile uint32_t* regs, uint32_t regBytes, const uint8_t* rom, uint32_t romLen) {
    memset(&g, 0, sizeof g);
    g.regs = regs; g.regBytes = regBytes;
    DMScanout fw;
    if (!DM_FirmwareScanout(&fw)) { log_line("[GPU] Polaris display: the firmware framebuffer is not behind a surface; display left to GOP\n"); return false; }
    g.vramPhys = (uint64_t)(d->bars[0] & ~0xFu) | ((uint64_t)d->bars[1] << 32);
    g.barSize = d->bar_sizes[0];
    g.roomW = fw.roomW; g.roomH = fw.roomH;
    if (!g.vramPhys || !g.barSize) { log_line("[GPU] Polaris display: the VRAM aperture (BAR 0) is not set up\n"); return false; }
    if (fw.phys < g.vramPhys || fw.phys >= g.vramPhys + g.barSize) { log_line("[GPU] Polaris display: the firmware framebuffer is not in this card's VRAM\n"); return false; }
    if (!rung_atom(rom, romLen)) return false;
    if (!rung_state(fw.phys, fw.width, fw.height, fw.pitch, d->device_id)) return false;
    if (!rung_vblank()) return false;
    bool monitor = rung_monitor();
    if (!monitor) { g.nmodes = 0; add_mode(&g.cur); }                        /* flips can still go on; the one mode is GOP's */
    if (!rung_flip()) return false;
    g.ready = true;
    bool modes = monitor && g.atomOk && rung_modeset();
    if (!modes) {                                                            /* no mode changes: only the mode on screen */
        g.nmodes = 0;
        g.modes[g.nmodes++] = g.cur;
        if (monitor) log_line("[GPU] Polaris display: flips on, mode changes off\n");
    }
    DM_AttachPolaris();
    return true;
}

/* The display ladder, then stage 3 whatever became of it: the engines need only the card's memory map, which the state rung found. */
bool Polaris_DisplayStart(const pci_device_t* d, volatile uint32_t* regs, uint32_t regBytes, const uint8_t* rom, uint32_t romLen) {
    bool shown = display_ladder(d, regs, regBytes, rom, romLen);
    if (!g.regs || !g.vramBytes || !g.off[0]) { log_line("[GPU] Polaris gfx: the card's memory map was not found; engines left off\n"); return shown; }
    if (!g_tscPerUs && !calibrate_tsc()) { log_line("[GPU] Polaris gfx: no clock (PIT channel 2 does not count); engines left off\n"); return shown; }
    uint64_t free = g.off[1] ? g.off[1] + g.bufBytes : g.off[0] + (uint64_t)g.roomW * g.roomH * 4;
    PolarisCard c = { g.regs, g.regBytes, PolarisFw_ChipFor(d->device_id), g.fbBase, g.vramBytes, g.barSize, free };
    Polaris_GfxStart(&c);
    return shown;
}

uint8_t* Polaris_MapVram(uint64_t off, uint64_t bytes) { return map_vram(off, bytes); }
void Polaris_UDelay(uint32_t us) { udelay(us); }
uint64_t Polaris_NowUs(void) { return now_us(); }

int Polaris_ModeCount(void) {
    int n = 0;
    if (g.ready) for (int i = 0; i < g.nmodes; i++) if (usable(&g.modes[i]) || (g.modes[i].hd == g.cur.hd && g.modes[i].vd == g.cur.vd)) n++;
    return n;
}
bool Polaris_GetMode(int i, int* w, int* h) {
    if (!g.ready) return false;
    for (int k = 0; k < g.nmodes; k++) {
        if (!usable(&g.modes[k]) && !(g.modes[k].hd == g.cur.hd && g.modes[k].vd == g.cur.vd)) continue;
        if (i-- == 0) { *w = g.modes[k].hd; *h = g.modes[k].vd; return true; }
    }
    return false;
}

uint8_t* Polaris_BackBuffer(uint32_t* pitch) {
    if (!g.ready) return 0;
    if (g.flipDue) {                                                         /* the buffer just shown is not free until its flip happened */
        flip_done((uint32_t)((uint64_t)g.cur.ht * g.cur.vt * 1000 / (g.cur.clock ? g.cur.clock : 60000)) * 2 + 2000);
        g.flipDue = false;
    }
    *pitch = g.pitch;
    return g.cpu[g.front ^ 1];
}

void Polaris_Flip(void) {
    if (!g.ready) return;
    g.front ^= 1;
    set_scanout(g.off[g.front], g.pitch);
    g.flipDue = true;
}

bool Polaris_SetMode(int w, int h) {
    if (!g.ready) return false;
    if (w == g.cur.hd && h == g.cur.vd) return true;
    const Timing* t = 0;
    for (int i = 0; i < g.nmodes && !t; i++) if (g.modes[i].hd == w && g.modes[i].vd == h && usable(&g.modes[i])) t = &g.modes[i];
    if (!t) return false;
    Timing want = *t, was = g.cur;
    char why[200] = "", b[280];
    Polaris_BackBuffer(&(uint32_t){0});                                     /* no flip in flight */
    DiagLog_FlushNow();
    if (modeset(&want, g.front ^ 1, why, sizeof why)) {
        snprintf(b, sizeof b, "[GPU] Polaris: mode %ux%u at %u kHz\n", want.hd, want.vd, (unsigned)want.clock); log_line(b);
        return true;
    }
    snprintf(b, sizeof b, "[GPU] Polaris: mode %ux%u failed (%s); going back to %ux%u\n", want.hd, want.vd, why, was.hd, was.vd); log_line(b);
    why[0] = 0;
    if (!modeset(&was, g.front ^ 1, why, sizeof why)) { snprintf(b, sizeof b, "[GPU] Polaris: going back failed too (%s)\n", why); log_line(b); }
    return false;
}
