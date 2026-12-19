/* virtio_gpu.c - x86_64 virtio-gpu (2D): the second monitor's driver, on the shared virtio PCI transport.
 * Commands go over the control queue (queue 0); the framebuffer is guest memory attached as backing storage
 * to a 2D resource that scanout 0 shows. */
#include "virtio_pci.h"
#include "Platform/x86_64/virtio_gpu.h"
#include "Platform/x86_64/venus.h"
#include "Platform/include/serial.h"
#include "MemoryMgr/PhysicalPages.h"
#include <stdint.h>
#include "stdio.h"

static VDev g_dev; static VQueue g_ctl;
static uint8_t* vBuf;                     /* request @0, response @2048 of one page */
static int g_ok; static uint32_t g_feat;       /* the features accepted (below) */
#define kFeat3D          1u                /* VIRTIO_GPU_F_VIRGL: 3D contexts */
#define kFeatEdid        2u                /* VIRTIO_GPU_F_EDID */
#define kFeatBlob        8u                /* VIRTIO_GPU_F_RESOURCE_BLOB */
#define kFeatContextInit 16u               /* VIRTIO_GPU_F_CONTEXT_INIT: a context of a chosen capability set (Venus) */
static void Venus_Report(void);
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
    /* EDID; and for Vulkan through the host (Venus): 3D (bit 0), blob resources (3), context init (4) - accepted when offered */
    if (!VDev_BeginFeat(&g_dev, kFeat3D | kFeatEdid | kFeatBlob | kFeatContextInit, &g_feat)) { serial_puts("virtio-gpu: features refused\n"); return 0; }
    vBuf = (uint8_t*)(uintptr_t)PhysPages_Alloc(1);
    if (!vBuf || !VQ_Setup(&g_dev, &g_ctl, 0)) { serial_puts("virtio-gpu: no control queue\n"); return 0; }
    VDev_Ready(&g_dev);
    g_ok = 1;
    serial_puts("virtio-gpu: up\n");
    Venus_Report();
    Venus_Start();
    return 1;
}

int VirtioGpu_Present_Ready(void) { return g_ok; }

/* The monitor's EDID for a scanout (GET_EDID), straight from the adapter. Returns its length (0 if the adapter has
 * none or does not offer the command); at most `max` bytes are copied. */
int VirtioGpu_GetEdid(uint32_t sc, uint8_t* out, int max) {
    if (!g_ok || !(g_feat & kFeatEdid)) return 0;
    uint32_t* q = (uint32_t*)vBuf; for (int i = 0; i < 8; i++) q[i] = 0;
    q[0] = 0x10A; q[6] = sc;                                                   /* GET_EDID: header, scanout, padding */
    if (vcmd(32, 24 + 8 + 1024) != 0x1104) return 0;                           /* RESP_OK_EDID */
    volatile uint8_t* r = vBuf + 2048 + 24;
    uint32_t n = *(volatile uint32_t*)r; if (n > 1024) n = 1024; if ((int)n > max) n = (uint32_t)max;
    for (uint32_t i = 0; i < n; i++) out[i] = r[8 + i];
    return (int)n;
}

static uint32_t* gFb[NSCAN]; static uint32_t gW[NSCAN], gH[NSCAN], gRes[NSCAN]; static uint32_t gNextRes;
static uint32_t* gBackFb[NSCAN]; static uint32_t gBackRes[NSCAN];                             /* page flipping: see VirtioGpu_Flip */

/* Display info: the first enabled scanout's size (or 0 x 0). */
int VirtioGpu_DisplayInfo(uint32_t sc, uint32_t* w, uint32_t* h) {
    if (!g_ok) return 0;
    uint32_t* q = (uint32_t*)vBuf; for (int i = 0; i < 6; i++) q[i] = 0; q[0] = 0x100;
    if (vcmd(24, 24 + 16 * 24) != 0x1101) return 0;
    volatile uint32_t* r = (volatile uint32_t*)(vBuf + 2048 + 24 + sc * 24);
    *w = r[2]; *h = r[3]; return r[4];
}

/* Give scanout 0 a w x h XRGB framebuffer (a fresh resource each time); returns the framebuffer or 0. */
static void drop_back(uint32_t sc);
uint32_t* VirtioGpu_SetMode(uint32_t sc, uint32_t w, uint32_t h) {
    if (!g_ok || sc >= NSCAN) return 0;
    drop_back(sc);                                                                                /* a new mode: no back buffer until asked again */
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

/* ---- page flipping ------------------------------------------------------------------------------------------------------------------
 * A scanout that is recomposed whole every frame (the main display) gets a second resource of the same size: the frame is built in
 * the one not shown (VirtioGpu_BackBuffer), and VirtioGpu_Flip transfers it, points the scanout at it and flushes - the display
 * switches from one finished frame to the next, never showing one half-built. The two then trade places. A new mode
 * (VirtioGpu_SetMode) drops the second resource; the caller asks for it again. */

static void drop_back(uint32_t sc) {
    if (!gBackRes[sc]) return;
    uint32_t* q = (uint32_t*)vBuf; for (int i = 0; i < 40; i++) q[i] = 0;
    q[0] = 0x102; q[6] = gBackRes[sc]; vcmd(32, 24);                                              /* RESOURCE_UNREF */
    PhysPages_Free((uint64_t)(uintptr_t)gBackFb[sc], ((uint64_t)gW[sc] * gH[sc] * 4 + 4095) / 4096);
    gBackRes[sc] = 0; gBackFb[sc] = 0;
}

int VirtioGpu_EnableFlip(uint32_t sc) {
    if (!g_ok || sc >= NSCAN || !gRes[sc]) return 0;
    if (gBackRes[sc]) return 1;
    uint32_t w = gW[sc], h = gH[sc];
    uint64_t bytes = (uint64_t)w * h * 4, pages = (bytes + 4095) / 4096;
    uint64_t mem = PhysPages_Alloc(pages);
    if (!mem) { serial_puts("virtio-gpu: no memory for a back buffer\n"); return 0; }
    uint32_t id = ++gNextRes;
    uint32_t* q = (uint32_t*)vBuf;
    for (int i = 0; i < 40; i++) q[i] = 0;
    q[0] = 0x101; q[6] = id; q[7] = 2 /* B8G8R8X8 */; q[8] = w; q[9] = h;                      /* RESOURCE_CREATE_2D */
    if (vcmd(40, 24) != 0x1100) { PhysPages_Free(mem, pages); serial_puts("virtio-gpu: back buffer create failed\n"); return 0; }
    for (int i = 0; i < 40; i++) q[i] = 0;
    q[0] = 0x106; q[6] = id; q[7] = 1; { uint64_t* e = (uint64_t*)(q + 8); e[0] = mem; ((uint32_t*)e)[2] = (uint32_t)bytes; }   /* ATTACH_BACKING */
    if (vcmd(24 + 8 + 16, 24) != 0x1100) { PhysPages_Free(mem, pages); serial_puts("virtio-gpu: back buffer attach failed\n"); return 0; }
    gBackRes[sc] = id; gBackFb[sc] = (uint32_t*)(uintptr_t)mem;
    serial_puts("virtio-gpu: page flipping on the main scanout\n");
    return 1;
}

uint32_t* VirtioGpu_BackBuffer(uint32_t sc) { return sc < NSCAN && gBackRes[sc] ? gBackFb[sc] : (sc < NSCAN ? gFb[sc] : 0); }

void VirtioGpu_Flip(uint32_t sc) {
    if (sc >= NSCAN || !gRes[sc]) return;
    if (!gBackRes[sc]) { VirtioGpu_Present(sc); return; }
    uint32_t* q = (uint32_t*)vBuf; for (int i = 0; i < 40; i++) q[i] = 0;
    q[0] = 0x105; q[8] = gW[sc]; q[9] = gH[sc]; q[12] = gBackRes[sc];                         /* TRANSFER_TO_HOST_2D */
    vcmd(56, 24);
    for (int i = 0; i < 40; i++) q[i] = 0;
    q[0] = 0x103; q[8] = gW[sc]; q[9] = gH[sc]; q[10] = sc; q[11] = gBackRes[sc];             /* SET_SCANOUT: the finished frame */
    vcmd(48, 24);
    for (int i = 0; i < 40; i++) q[i] = 0;
    q[0] = 0x104; q[8] = gW[sc]; q[9] = gH[sc]; q[10] = gBackRes[sc];                         /* RESOURCE_FLUSH */
    vcmd(48, 24);
    uint32_t r = gRes[sc]; gRes[sc] = gBackRes[sc]; gBackRes[sc] = r;                          /* the shown one is now the back one */
    uint32_t* f = gFb[sc]; gFb[sc] = gBackFb[sc]; gBackFb[sc] = f;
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

/* ---- Venus (Vulkan through the host), stage 1 -------------------------------------------------------------------------------------
 * What the device offers for it, reported to the diagnostic log: the 3D features accepted, every capability set (GET_CAPSET_INFO) -
 * Venus is set 4 - and Venus's own versions (GET_CAPSET: wire format, Vulkan XML, command serialization, Venus protocol), and the
 * host-visible memory window (shared memory region 1) where the host's Vulkan memory will be mapped for the guest. Stage 2 creates a
 * Venus context and its command ring. */
#define kCapsetVenus     4u
#define kShmHostVisible  1u
#define kShmMapMax       (256ull << 20)     /* the kernel's MMIO window is 1 GiB, shared by every device */

static void Venus_Report(void) {
    char line[160];
    snprintf(line, sizeof line, "[GPU] virtio-gpu: features%s%s%s%s\n", (g_feat & kFeat3D) ? " 3D" : "", (g_feat & kFeatBlob) ? " blob" : "",
             (g_feat & kFeatContextInit) ? " context-init" : "", (g_feat & kFeatEdid) ? " EDID" : "");
    serial_puts(line);
    if (!(g_feat & kFeat3D)) { serial_puts("[GPU] Venus: no 3D on this virtio-gpu (QEMU: virtio-gpu-gl-pci,venus=on,blob=on,hostmem=...)\n"); return; }
    uint32_t ncaps = g_dev.device ? *(volatile uint32_t*)(g_dev.device + 12) : 0;            /* virtio_gpu_config.num_capsets */
    uint32_t venusMax = 0, venusSize = 0;
    for (uint32_t i = 0; i < ncaps && i < 16; i++) {
        uint32_t* q = (uint32_t*)vBuf; for (int k = 0; k < 8; k++) q[k] = 0;
        q[0] = 0x108; q[6] = i;                                                                    /* GET_CAPSET_INFO */
        if (vcmd(32, 40) != 0x1102) continue;                                                      /* RESP_OK_CAPSET_INFO */
        volatile uint32_t* r = (volatile uint32_t*)(vBuf + 2048 + 24);
        static const char* const kNames[] = { "?", "virgl", "virgl2", "gfxstream", "Venus", "cross-domain", "drm" };
        snprintf(line, sizeof line, "[GPU] virtio-gpu: capability set %u: %s (id %u), version %u, %u bytes\n", (unsigned)i,
                 r[0] < 7 ? kNames[r[0]] : "?", (unsigned)r[0], (unsigned)r[1], (unsigned)r[2]);
        serial_puts(line);
        if (r[0] == kCapsetVenus) { venusMax = r[1]; venusSize = r[2]; }
    }
    if (!venusSize) { serial_puts("[GPU] Venus: the host offers no Venus capability set\n"); return; }
    {
        uint32_t* q = (uint32_t*)vBuf; for (int k = 0; k < 8; k++) q[k] = 0;
        q[0] = 0x109; q[6] = kCapsetVenus; q[7] = venusMax;                                     /* GET_CAPSET */
        uint32_t want = venusSize > 1024 ? 1024 : venusSize;
        if (vcmd(32, 24 + want) == 0x1103 && want >= 16) {                                         /* RESP_OK_CAPSET */
            volatile uint32_t* c = (volatile uint32_t*)(vBuf + 2048 + 24);
            snprintf(line, sizeof line, "[GPU] Venus: wire format %u, Vulkan XML %u.%u.%u, command serialization %u, Venus protocol %u\n",
                     (unsigned)c[0], (unsigned)((c[1] >> 22) & 0x7F), (unsigned)((c[1] >> 12) & 0x3FF), (unsigned)(c[1] & 0xFFF),
                     (unsigned)c[2], (unsigned)c[3]);
            serial_puts(line);
        } else serial_puts("[GPU] Venus: GET_CAPSET failed\n");
    }
    uint64_t len = 0;
    int haveShm = 0;
    for (int i = 0; i < g_dev.shmCount; i++) if (g_dev.shm[i].id == kShmHostVisible) { len = g_dev.shm[i].len; haveShm = 1; }
    if (!haveShm) { serial_puts("[GPU] Venus: no host-visible memory window (QEMU: hostmem=...)\n"); return; }
    if (len > kShmMapMax) {
        snprintf(line, sizeof line, "[GPU] Venus: host-visible window %llu MiB, more than the %llu MiB that can be mapped now\n",
                 (unsigned long long)(len >> 20), (unsigned long long)(kShmMapMax >> 20));
        serial_puts(line);
        return;
    }
    volatile uint8_t* w = VDev_MapShm(&g_dev, kShmHostVisible, &len);
    snprintf(line, sizeof line, "[GPU] Venus: host-visible window %llu MiB %s\n", (unsigned long long)(len >> 20), w ? "mapped" : "could not be mapped");
    serial_puts(line);
    if ((g_feat & kFeatContextInit) && (g_feat & kFeatBlob) && w) serial_puts("[GPU] Venus: stage 1 ready (context init, blob resources, host-visible memory)\n");
}

/* ---- for the Venus driver (venus.c) ---------------------------------------------------------------------------------------------- */
uint32_t VirtioGpu_Features(void) { return g_ok ? g_feat : 0; }

/* One command: `len` bytes of request (at most 2048), its reply (`rlen`, at most 2048) copied to `reply`; the reply's type, 0 on failure. */
uint32_t VirtioGpu_Command(const void* req, uint32_t len, void* reply, uint32_t rlen) {
    if (!g_ok || len > 2048 || rlen > 2048) return 0;
    for (uint32_t i = 0; i < len; i++) vBuf[i] = ((const uint8_t*)req)[i];
    uint32_t t = vcmd(len, rlen);
    for (uint32_t i = 0; reply && i < rlen; i++) ((uint8_t*)reply)[i] = vBuf[2048 + i];
    return t;
}

/* SUBMIT_3D: a context's command stream, read by the device where it lies (physically contiguous, identity-mapped), after the
 * header; the reply's type, 0 on failure. With a fence id (not 0) the command is fenced on the context's ring 0, so the device
 * answers only once the host has run the stream. */
uint32_t VirtioGpu_Submit3D(uint32_t ctx, const void* stream, uint32_t len, uint64_t fence) {
    if (!g_ok || !len) return 0;
    uint32_t* q = (uint32_t*)vBuf; for (int i = 0; i < 8; i++) q[i] = 0;
    q[0] = 0x207; q[4] = ctx; q[6] = len;
    if (fence) { q[1] = 1u | 2u; q[2] = (uint32_t)fence; q[3] = (uint32_t)(fence >> 32); }   /* FLAG_FENCE, FLAG_INFO_RING_IDX: ring 0 */
    VBuf b[3] = { { (uint64_t)(uintptr_t)vBuf, 32, 0 }, { (uint64_t)(uintptr_t)stream, len, 0 }, { (uint64_t)(uintptr_t)vBuf + 2048, 24, 1 } };
    *(volatile uint32_t*)(vBuf + 2048) = 0;
    if (!VQ_Submit(&g_ctl, b, 3)) return 0;
    return *(volatile uint32_t*)(vBuf + 2048);
}

/* The host-visible memory window (shared memory region 1), mapped; NULL when there is none or it is too large to map now. */
volatile uint8_t* VirtioGpu_HostWindow(uint64_t* len) {
    for (int i = 0; i < g_dev.shmCount; i++)
        if (g_dev.shm[i].id == kShmHostVisible && g_dev.shm[i].len <= kShmMapMax) return VDev_MapShm(&g_dev, kShmHostVisible, len);
    return 0;
}
