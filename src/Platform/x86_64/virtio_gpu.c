/* virtio_gpu.c - x86_64 virtio-gpu (2D): the second monitor's driver, on the shared virtio PCI transport.
 * Commands go over the control queue (queue 0); the framebuffer is guest memory attached as backing storage
 * to a 2D resource that scanout 0 shows. */
#include "virtio_pci.h"
#include "Platform/x86_64/virtio_gpu.h"
#include "Platform/include/serial.h"
#include "MemoryMgr/PhysicalPages.h"
#include <stdint.h>

static VDev g_dev; static VQueue g_ctl;
static uint8_t* vBuf;                     /* request @0, response @2048 of one page */
static int g_ok; static uint32_t g_feat;       /* bit 1 = VIRTIO_GPU_F_EDID */
#define NSCAN 2                           /* scanout 0 is the main display when the gpu is primary, else the extra monitor; 1 the extra monitor */

/* send `len` bytes at vBuf, wait for the reply; the reply's type, 0 on timeout */
static uint32_t vcmd(uint32_t len, uint32_t rlen) {
    VBuf b[2] = { { (uint64_t)(uintptr_t)vBuf, len, 0 }, { (uint64_t)(uintptr_t)vBuf + 2048, rlen, 1 } };
    *(volatile uint32_t*)(vBuf + 2048) = 0;
    if (!VQ_Submit(&g_ctl, b, 2)) return 0;
    return *(volatile uint32_t*)(vBuf + 2048);
}

int VirtioGpu_Probe(void) {
    if (g_ok) return 1;
    if (!VDev_Find(&g_dev, 0x1050)) { serial_puts("virtio-gpu: none\n"); return 0; }
    if (!VDev_BeginFeat(&g_dev, 2u, &g_feat)) { serial_puts("virtio-gpu: features refused\n"); return 0; }
    vBuf = (uint8_t*)(uintptr_t)PhysPages_Alloc(1);
    if (!vBuf || !VQ_Setup(&g_dev, &g_ctl, 0)) { serial_puts("virtio-gpu: no control queue\n"); return 0; }
    VDev_Ready(&g_dev);
    g_ok = 1;
    serial_puts("virtio-gpu: up\n");
    return 1;
}

int VirtioGpu_Present_Ready(void) { return g_ok; }

/* The monitor's EDID for a scanout (GET_EDID), straight from the adapter. Returns its length (0 if the adapter has
 * none or does not offer the command); at most `max` bytes are copied. */
int VirtioGpu_GetEdid(uint32_t sc, uint8_t* out, int max) {
    if (!g_ok || !(g_feat & 2u)) return 0;
    uint32_t* q = (uint32_t*)vBuf; for (int i = 0; i < 8; i++) q[i] = 0;
    q[0] = 0x10A; q[6] = sc;                                                   /* GET_EDID: header, scanout, padding */
    if (vcmd(32, 24 + 8 + 1024) != 0x1104) return 0;                           /* RESP_OK_EDID */
    volatile uint8_t* r = vBuf + 2048 + 24;
    uint32_t n = *(volatile uint32_t*)r; if (n > 1024) n = 1024; if ((int)n > max) n = (uint32_t)max;
    for (uint32_t i = 0; i < n; i++) out[i] = r[8 + i];
    return (int)n;
}

static uint32_t* gFb[NSCAN]; static uint32_t gW[NSCAN], gH[NSCAN], gRes[NSCAN]; static uint32_t gNextRes;

/* Display info: the first enabled scanout's size (or 0 x 0). */
int VirtioGpu_DisplayInfo(uint32_t sc, uint32_t* w, uint32_t* h) {
    if (!g_ok) return 0;
    uint32_t* q = (uint32_t*)vBuf; for (int i = 0; i < 6; i++) q[i] = 0; q[0] = 0x100;
    if (vcmd(24, 24 + 16 * 24) != 0x1101) return 0;
    volatile uint32_t* r = (volatile uint32_t*)(vBuf + 2048 + 24 + sc * 24);
    *w = r[2]; *h = r[3]; return r[4];
}

/* Give scanout 0 a w x h XRGB framebuffer (a fresh resource each time); returns the framebuffer or 0. */
uint32_t* VirtioGpu_SetMode(uint32_t sc, uint32_t w, uint32_t h) {
    if (!g_ok || sc >= NSCAN) return 0;
    uint64_t bytes = (uint64_t)w * h * 4, pages = (bytes + 4095) / 4096;
    uint64_t mem = PhysPages_Alloc(pages);
    if (!mem) { serial_puts("virtio-gpu: no memory for the framebuffer\n"); return 0; }
    uint32_t id = ++gNextRes;
    uint32_t* q = (uint32_t*)vBuf;
    for (int i = 0; i < 40; i++) q[i] = 0;
    q[0] = 0x101; q[6] = id; q[7] = 2 /* B8G8R8X8 */; q[8] = w; q[9] = h;                      /* RESOURCE_CREATE_2D */
    if (vcmd(40, 24) != 0x1100) { serial_puts("virtio-gpu: create failed\n"); return 0; }
    for (int i = 0; i < 40; i++) q[i] = 0;
    q[0] = 0x106; q[6] = id; q[7] = 1; { uint64_t* e = (uint64_t*)(q + 8); e[0] = mem; ((uint32_t*)e)[2] = (uint32_t)bytes; }   /* ATTACH_BACKING */
    if (vcmd(24 + 8 + 16, 24) != 0x1100) { serial_puts("virtio-gpu: attach failed\n"); return 0; }
    for (int i = 0; i < 40; i++) q[i] = 0;
    q[0] = 0x103; q[8] = w; q[9] = h; q[10] = sc; q[11] = id;                                 /* SET_SCANOUT */
    if (vcmd(48, 24) != 0x1100) { serial_puts("virtio-gpu: scanout failed\n"); return 0; }
    if (gRes[sc]) {                                                                               /* drop the old resource + memory */
        for (int i = 0; i < 40; i++) q[i] = 0;
        q[0] = 0x102; q[6] = gRes[sc]; vcmd(32, 24);
        PhysPages_Free((uint64_t)(uintptr_t)gFb[sc], ((uint64_t)gW[sc] * gH[sc] * 4 + 4095) / 4096);
    }
    gRes[sc] = id; gFb[sc] = (uint32_t*)(uintptr_t)mem; gW[sc] = w; gH[sc] = h;
    return gFb[sc];
}

/* Push the framebuffer to the display (transfer + flush the whole thing). */
void VirtioGpu_Present(uint32_t sc) {
    if (sc >= NSCAN || !gRes[sc]) return;
    uint32_t* q = (uint32_t*)vBuf; for (int i = 0; i < 40; i++) q[i] = 0;
    q[0] = 0x105; q[6] = 0; q[7] = 0; q[8] = gW[sc]; q[9] = gH[sc]; q[10] = 0; q[11] = 0; q[12] = gRes[sc];  /* TRANSFER_TO_HOST_2D */
    vcmd(56, 24);
    for (int i = 0; i < 40; i++) q[i] = 0;
    q[0] = 0x104; q[6] = 0; q[7] = 0; q[8] = gW[sc]; q[9] = gH[sc]; q[10] = gRes[sc];                          /* RESOURCE_FLUSH */
    vcmd(48, 24);
}

/* Is a virtio-gpu on the PCI bus? (a cheap look, before anything is initialized - the desktop surface is decided on it) */
#include "pci.h"
int VirtioGpu_PciPresent(void) {
    static pci_device_t devs[PCI_MAX_SCAN];
    int n = pci_scan(devs, PCI_MAX_SCAN);
    for (int i = 0; i < n; i++) if (devs[i].vendor_id == 0x1AF4 && devs[i].device_id == 0x1050) return 1;
    return 0;
}
