/* virtio_gpu.c - x86_64 virtio-gpu (virtio 1.0, PCI modern transport): the second monitor.
 *
 * Probe: find vendor 0x1AF4 device 0x1050, walk the vendor capability list (cfg types 1 common, 2 notify,
 * 3 isr, 4 device) and note which BAR and offset each lives at. */
#include "pci.h"
#include "Platform/include/serial.h"
#include <stdint.h>

static void vlog(const char* tag, uint64_t a, uint64_t b, uint64_t c, uint64_t d) {
    static const char* hx = "0123456789abcdef"; char buf[100]; int n = 0;
    uint64_t v[4] = { a, b, c, d };
    for (const char* t = tag; *t && n < 40; t++) buf[n++] = *t;
    for (int i = 0; i < 4; i++) { buf[n++] = ' '; for (int k = 15; k >= 0; k--) if ((v[i] >> (k * 4)) || k == 0 || n > 0 && buf[n-1] != ' ') buf[n++] = hx[(v[i] >> (k * 4)) & 15]; }
    buf[n++] = '\n'; buf[n] = 0; serial_puts(buf);
}

typedef struct { uint8_t bar; uint32_t off, len; } VCap;
static struct {
    int present; uint8_t bus, slot, func;
    VCap common, notify, isr, device; uint32_t notifyMul;
    uint64_t barAddr[6];
} g_vg;

static uint8_t cfg8(uint8_t b, uint8_t s, uint8_t f, uint8_t o) { return (uint8_t)(pci_read_config_dword(b, s, f, o & 0xFC) >> ((o & 3) * 8)); }

static int VirtioGpu_Init(void);
int VirtioGpu_DisplayInfo(uint32_t* w, uint32_t* h);
uint32_t* VirtioGpu_SetMode(uint32_t w, uint32_t h);
void VirtioGpu_Present(void);

extern void MemoryPool_Ensure(void);

int VirtioGpu_Probe(void) {
    MemoryPool_Ensure();
    static pci_device_t devs[64];
    int n = pci_scan(devs, 64);
    for (int i = 0; i < n; i++) {
        if (devs[i].vendor_id != 0x1AF4 || devs[i].device_id != 0x1050) continue;
        g_vg.bus = devs[i].bus; g_vg.slot = devs[i].slot; g_vg.func = devs[i].func;
        for (int b = 0; b < 6; b++) {
            uint32_t v = devs[i].bars[b];
            if (!v || (v & 1)) continue;
            g_vg.barAddr[b] = v & ~0xFull;
            if (((v >> 1) & 3) == 2 && b < 5) { g_vg.barAddr[b] |= (uint64_t)devs[i].bars[b + 1] << 32; b++; }
        }
        uint32_t st = pci_read_config_dword(g_vg.bus, g_vg.slot, g_vg.func, 0x04);
        vlog("virtio-gpu: found bus/slot/func/cmd", g_vg.bus, g_vg.slot, g_vg.func, st);
        uint8_t p = cfg8(g_vg.bus, g_vg.slot, g_vg.func, 0x34);
        while (p) {
            uint8_t id = cfg8(g_vg.bus, g_vg.slot, g_vg.func, p), nx = cfg8(g_vg.bus, g_vg.slot, g_vg.func, p + 1);
            if (id == 0x09) {
                uint8_t type = cfg8(g_vg.bus, g_vg.slot, g_vg.func, p + 3);
                VCap c = { cfg8(g_vg.bus, g_vg.slot, g_vg.func, p + 4),
                           pci_read_config_dword(g_vg.bus, g_vg.slot, g_vg.func, p + 8),
                           pci_read_config_dword(g_vg.bus, g_vg.slot, g_vg.func, p + 12) };
                vlog("virtio-gpu: cap type/bar/off/len", type, c.bar, c.off, c.len); vlog("virtio-gpu: bar addr", g_vg.barAddr[c.bar < 6 ? c.bar : 0], 0, 0, 0);
                if (type == 1) g_vg.common = c; else if (type == 2) { g_vg.notify = c; g_vg.notifyMul = pci_read_config_dword(g_vg.bus, g_vg.slot, g_vg.func, p + 16); }
                else if (type == 3) g_vg.isr = c; else if (type == 4) g_vg.device = c;
            }
            p = nx;
        }
        g_vg.present = 1;
        if (!VirtioGpu_Init()) return 0;
        { uint32_t w = 0, h = 0; int en = VirtioGpu_DisplayInfo(&w, &h); vlog("virtio-gpu: scanout 0 w/h/enabled", w, h, en, 0);
          uint32_t* fb = VirtioGpu_SetMode(1024, 768);
          if (fb) { for (uint32_t y = 0; y < 768; y++) for (uint32_t x = 0; x < 1024; x++) fb[y * 1024 + x] = ((x * 255 / 1023) << 16) | ((y * 255 / 767) << 8) | 0x80;
                    VirtioGpu_Present(); serial_puts("virtio-gpu: test pattern shown\n"); } }
        return 1;
    }
    serial_puts("virtio-gpu: none\n");
    return 0;
}

/* ---- transport: common config, one control queue, polled ---------------------------------------- */
#include "MemoryMgr/PhysicalPages.h"
extern void* Mmio_Map(uint64_t phys, uint64_t size);

#define QSZ 16
static volatile uint8_t *vCommon, *vNotify, *vDevice;
static uint8_t* vQ;                       /* desc @0, avail @256, used @512 of one page */
static uint8_t* vBuf;                     /* request @0, response @2048 of one page */
static uint16_t vAvail, vLastUsed;
static volatile uint16_t* vNotifyAddr;

static inline void w8(volatile uint8_t* b, int o, uint8_t v) { *(volatile uint8_t*)(b + o) = v; }
static inline void w16(volatile uint8_t* b, int o, uint16_t v) { *(volatile uint16_t*)(b + o) = v; }
static inline void w32(volatile uint8_t* b, int o, uint32_t v) { *(volatile uint32_t*)(b + o) = v; }
static inline uint32_t r32(volatile uint8_t* b, int o) { return *(volatile uint32_t*)(b + o); }
static inline uint16_t r16(volatile uint8_t* b, int o) { return *(volatile uint16_t*)(b + o); }
static inline uint8_t  r8(volatile uint8_t* b, int o) { return *(volatile uint8_t*)(b + o); }
static inline void w64(volatile uint8_t* b, int o, uint64_t v) { w32(b, o, (uint32_t)v); w32(b, o + 4, (uint32_t)(v >> 32)); }

/* send `len` bytes at vBuf, wait for the reply (rlen bytes at vBuf+2048); the reply's type, 0 on timeout */
static uint32_t vcmd(uint32_t len, uint32_t rlen) {
    uint64_t reqPhys = (uint64_t)(uintptr_t)vBuf, respPhys = reqPhys + 2048;
    volatile uint8_t* d = vQ;
    *(volatile uint32_t*)(vBuf + 2048) = 0;
    w64(d, 0, reqPhys);  w32(d, 8, len);  w16(d, 12, 1 /* NEXT */); w16(d, 14, 1);
    w64(d, 16, respPhys); w32(d, 24, rlen); w16(d, 28, 2 /* WRITE */); w16(d, 30, 0);
    volatile uint8_t* av = vQ + 256;
    w16(av, 4 + 2 * (vAvail % QSZ), 0);          /* ring[idx] = descriptor 0 */
    __sync_synchronize();
    w16(av, 2, ++vAvail);
    __sync_synchronize();
    *vNotifyAddr = 0;
    volatile uint8_t* used = vQ + 512;
    for (uint32_t spin = 0; spin < 50000000; spin++) {
        if (r16(used, 2) != vLastUsed) { vLastUsed = r16(used, 2); __sync_synchronize(); return *(volatile uint32_t*)(vBuf + 2048); }
    }
    return 0;
}

static uint32_t* gFb; static uint32_t gW, gH, gRes;

static int VirtioGpu_Init(void) {
    if (!g_vg.common.len || !g_vg.notify.len) return 0;
    vCommon = Mmio_Map(g_vg.barAddr[g_vg.common.bar] + g_vg.common.off, 0x1000);
    vNotify = Mmio_Map(g_vg.barAddr[g_vg.notify.bar] + g_vg.notify.off, 0x1000);
    if (!vCommon || !vNotify) { serial_puts("virtio-gpu: MMIO map failed\n"); return 0; }
    w8(vCommon, 20, 0);                                         /* reset */
    w8(vCommon, 20, 1); w8(vCommon, 20, 3);                     /* ACKNOWLEDGE, DRIVER */
    w32(vCommon, 8, 1); w32(vCommon, 12, 1);                    /* feature word 1: VIRTIO_F_VERSION_1 (bit 32) */
    w32(vCommon, 8, 0); w32(vCommon, 12, 0);
    w8(vCommon, 20, 0xB);                                       /* FEATURES_OK */
    if (!(r8(vCommon, 20) & 8)) { serial_puts("virtio-gpu: features refused\n"); return 0; }
    vQ = (uint8_t*)(uintptr_t)PhysPages_Alloc(1); vBuf = (uint8_t*)(uintptr_t)PhysPages_Alloc(1);
    if (!vQ || !vBuf) return 0;
    w16(vCommon, 22, 0);                                        /* queue 0 */
    uint16_t qs = r16(vCommon, 24); if (!qs) { serial_puts("virtio-gpu: no control queue\n"); return 0; }
    if (qs > QSZ) w16(vCommon, 24, QSZ);
    w64(vCommon, 32, (uint64_t)(uintptr_t)vQ);
    w64(vCommon, 40, (uint64_t)(uintptr_t)vQ + 256);
    w64(vCommon, 48, (uint64_t)(uintptr_t)vQ + 512);
    uint16_t noff = r16(vCommon, 30);
    vNotifyAddr = (volatile uint16_t*)(vNotify + (uint64_t)noff * g_vg.notifyMul);
    /* the notify capability's window is mapped from its own start; noff*mul stays inside the first 4 KiB here */
    w16(vCommon, 28, 1);                                        /* queue_enable */
    w8(vCommon, 20, 0xF);                                       /* DRIVER_OK */
    vlog("virtio-gpu: up, queue size/notify off", qs, noff, g_vg.notifyMul, 0);
    return 1;
}

/* Display info: the first enabled scanout's size (or 0 x 0). */
int VirtioGpu_DisplayInfo(uint32_t* w, uint32_t* h) {
    if (!vCommon) return 0;
    uint32_t* q = (uint32_t*)vBuf; for (int i = 0; i < 6; i++) q[i] = 0; q[0] = 0x100;
    if (vcmd(24, 24 + 16 * 24) != 0x1101) return 0;
    volatile uint32_t* r = (volatile uint32_t*)(vBuf + 2048 + 24);
    *w = r[2]; *h = r[3]; return r[4];
}

/* Give scanout 0 a w x h XRGB framebuffer (a fresh resource each time); returns the framebuffer or 0. */
uint32_t* VirtioGpu_SetMode(uint32_t w, uint32_t h) {
    if (!vCommon) return 0;
    uint64_t bytes = (uint64_t)w * h * 4, pages = (bytes + 4095) / 4096;
    uint64_t mem = PhysPages_Alloc(pages);
    if (!mem) { serial_puts("virtio-gpu: no memory for the framebuffer\n"); return 0; }
    uint32_t id = gRes + 1;
    uint32_t* q = (uint32_t*)vBuf;
    for (int i = 0; i < 40; i++) q[i] = 0;
    q[0] = 0x101; q[6] = id; q[7] = 2 /* B8G8R8X8 */; q[8] = w; q[9] = h;                      /* RESOURCE_CREATE_2D */
    if (vcmd(40, 24) != 0x1100) { serial_puts("virtio-gpu: create failed\n"); return 0; }
    for (int i = 0; i < 40; i++) q[i] = 0;
    q[0] = 0x106; q[6] = id; q[7] = 1; { uint64_t* e = (uint64_t*)(q + 8); e[0] = mem; ((uint32_t*)e)[2] = (uint32_t)bytes; }   /* ATTACH_BACKING */
    if (vcmd(24 + 8 + 16, 24) != 0x1100) { serial_puts("virtio-gpu: attach failed\n"); return 0; }
    for (int i = 0; i < 40; i++) q[i] = 0;
    q[0] = 0x103; q[8] = w; q[9] = h; q[10] = 0; q[11] = id;                                  /* SET_SCANOUT 0 */
    if (vcmd(48, 24) != 0x1100) { serial_puts("virtio-gpu: scanout failed\n"); return 0; }
    if (gRes) {                                                                               /* drop the old resource + memory */
        for (int i = 0; i < 40; i++) q[i] = 0; q[0] = 0x102; q[6] = gRes; vcmd(32, 24);
        PhysPages_Free((uint64_t)(uintptr_t)gFb, ((uint64_t)gW * gH * 4 + 4095) / 4096);
    }
    gRes = id; gFb = (uint32_t*)(uintptr_t)mem; gW = w; gH = h;
    return gFb;
}

/* Push the framebuffer to the display (transfer + flush the whole thing). */
void VirtioGpu_Present(void) {
    if (!gRes) return;
    uint32_t* q = (uint32_t*)vBuf; for (int i = 0; i < 40; i++) q[i] = 0;
    q[0] = 0x105; q[6] = 0; q[7] = 0; q[8] = gW; q[9] = gH; q[10] = 0; q[11] = 0; q[12] = gRes;  /* TRANSFER_TO_HOST_2D */
    vcmd(56, 24);
    for (int i = 0; i < 40; i++) q[i] = 0;
    q[0] = 0x104; q[6] = 0; q[7] = 0; q[8] = gW; q[9] = gH; q[10] = gRes;                          /* RESOURCE_FLUSH */
    vcmd(48, 24);
}
