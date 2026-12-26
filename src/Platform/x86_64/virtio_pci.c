/* virtio_pci.c - see virtio_pci.h */
#include "virtio_pci.h"
#include "Platform/x86_64/mmio.h"
#include "Platform/x86_64/usermode.h"
#include "pci.h"
#include "Platform/include/serial.h"
#include "MemoryMgr/PhysicalPages.h"




typedef struct { uint8_t bar; uint32_t off, len; } Cap;

static inline void w8(volatile uint8_t* b, int o, uint8_t v) { *(volatile uint8_t*)(b + o) = v; }
static inline void w16(volatile uint8_t* b, int o, uint16_t v) { *(volatile uint16_t*)(b + o) = v; }
static inline void w32(volatile uint8_t* b, int o, uint32_t v) { *(volatile uint32_t*)(b + o) = v; }
static inline uint16_t r16(volatile uint8_t* b, int o) { return *(volatile uint16_t*)(b + o); }
static inline uint8_t  r8(volatile uint8_t* b, int o) { return *(volatile uint8_t*)(b + o); }
static inline uint32_t r32(volatile uint8_t* b, int o) { return *(volatile uint32_t*)(b + o); }
static inline void w64(volatile uint8_t* b, int o, uint64_t v) { w32(b, o, (uint32_t)v); w32(b, o + 4, (uint32_t)(v >> 32)); }
static uint8_t cfg8(VDev* d, uint8_t o) { return (uint8_t)(pci_read_config_dword(d->bus, d->slot, d->func, o & 0xFC) >> ((o & 3) * 8)); }

int VDev_Find(VDev* d, uint16_t pciDeviceId) { return VDev_FindNth(d, pciDeviceId, 0); }

int VDev_FindNth(VDev* d, uint16_t pciDeviceId, int nth) {
    MemoryPool_Ensure();
    static pci_device_t devs[PCI_MAX_SCAN];
    int n = pci_scan(devs, PCI_MAX_SCAN);
    for (int i = 0; i < n; i++) {
        if (devs[i].vendor_id != 0x1AF4 || devs[i].device_id != pciDeviceId || nth-- > 0) continue;
        d->bus = devs[i].bus; d->slot = devs[i].slot; d->func = devs[i].func;
        uint64_t bar[6] = {0};
        for (int b = 0; b < 6; b++) {
            uint32_t v = devs[i].bars[b];
            if (!v || (v & 1)) continue;
            bar[b] = v & ~0xFull;
            if (((v >> 1) & 3) == 2 && b < 5) { bar[b] |= (uint64_t)devs[i].bars[b + 1] << 32; b++; }
        }
        for (int b = 0; b < 6; b++) d->bar[b] = bar[b];
        d->shmCount = 0;
        Cap common = {0,0,0}, notify = {0,0,0}, device = {0,0,0};
        for (uint8_t p = cfg8(d, 0x34); p; p = cfg8(d, p + 1)) {
            if (cfg8(d, p) != 0x09) continue;
            uint8_t type = cfg8(d, p + 3);
            Cap c = { cfg8(d, p + 4), pci_read_config_dword(d->bus, d->slot, d->func, p + 8), pci_read_config_dword(d->bus, d->slot, d->func, p + 12) };
            if (c.bar > 5) continue;
            if (type == 1) common = c;
            else if (type == 2) { notify = c; d->notifyMul = pci_read_config_dword(d->bus, d->slot, d->func, p + 16); }
            else if (type == 4) device = c;
            else if (type == 8 && d->shmCount < VDEV_MAX_SHM && c.bar <= 5) {          /* a shared memory region: 64-bit offset and length */
                d->shm[d->shmCount].id = cfg8(d, p + 5);
                d->shm[d->shmCount].bar = c.bar;
                d->shm[d->shmCount].off = (uint64_t)c.off | ((uint64_t)pci_read_config_dword(d->bus, d->slot, d->func, p + 16) << 32);
                d->shm[d->shmCount].len = (uint64_t)c.len | ((uint64_t)pci_read_config_dword(d->bus, d->slot, d->func, p + 20) << 32);
                d->shmCount++;
            }
        }
        if (!common.len || !notify.len) return 0;
        d->common = Mmio_Map(bar[common.bar] + common.off, 0x1000);
        d->notify = Mmio_Map(bar[notify.bar] + notify.off, notify.len < 0x1000 ? 0x1000 : notify.len);
        d->device = device.len ? Mmio_Map(bar[device.bar] + device.off, 0x1000) : 0;
        if (!d->common || !d->notify) return 0;
        d->present = 1;
        return 1;
    }
    return 0;
}

int VDev_Begin(VDev* d) { return VDev_BeginFeat(d, 0, 0); }

/* As VDev_Begin, also accepting the device-specific feature bits in `want` (word 0) that the device offers;
 * the accepted set is returned in *got. */
int VDev_BeginFeat(VDev* d, uint32_t want, uint32_t* got) {
    w8(d->common, 20, 0);                                   /* reset */
    w8(d->common, 20, 1); w8(d->common, 20, 3);             /* ACKNOWLEDGE, DRIVER */
    w32(d->common, 0, 0); uint32_t offered = r32(d->common, 4);        /* device feature word 0 */
    uint32_t take = offered & want; if (got) *got = take;
    w32(d->common, 8, 1); w32(d->common, 12, 1);            /* feature word 1: VIRTIO_F_VERSION_1 (bit 32) */
    w32(d->common, 8, 0); w32(d->common, 12, take);
    w8(d->common, 20, 0xB);                                 /* FEATURES_OK */
    return (r8(d->common, 20) & 8) ? 1 : 0;
}

int VQ_Setup(VDev* d, VQueue* q, uint16_t index) {
    w16(d->common, 22, index);
    uint16_t max = r16(d->common, 24);
    if (!max) return 0;
    uint16_t size = max > 64 ? 64 : max;
    q->mem = (uint8_t*)(uintptr_t)PhysPages_Alloc(1);
    if (!q->mem) return 0;
    q->dev = d; q->index = index; q->size = size; q->availIdx = 0; q->lastUsed = 0;
    for (int i = 0; i < VQ_MAX_SLOTS; i++) q->busy[i] = 0;
    w16(d->common, 24, size);
    /* desc @0 (16 B each), avail @1024 (flags, idx, ring[size]), used @2048 (flags, idx, ring[size] of {id, len}) */
    w64(d->common, 32, (uint64_t)(uintptr_t)q->mem);
    w64(d->common, 40, (uint64_t)(uintptr_t)q->mem + 1024);
    w64(d->common, 48, (uint64_t)(uintptr_t)q->mem + 2048);
    q->notifyAddr = (volatile uint16_t*)(d->notify + (uint64_t)r16(d->common, 30) * d->notifyMul);
    w16(d->common, 28, 1);                                  /* queue_enable */
    return 1;
}

void VDev_Ready(VDev* d) { w8(d->common, 20, 0xF); }       /* DRIVER_OK */

volatile uint8_t* VDev_MapShm(VDev* d, uint8_t id, uint64_t* len) {
    for (int i = 0; i < d->shmCount; i++) {
        if (d->shm[i].id != id || !d->bar[d->shm[i].bar] || !d->shm[i].len) continue;
        if (len) *len = d->shm[i].len;
        return (volatile uint8_t*)Mmio_Map(d->bar[d->shm[i].bar] + d->shm[i].off, d->shm[i].len);
    }
    return 0;
}

int VQ_Post(VQueue* q, const VBuf* bufs, int n) {
    if (n < 1 || n > 4) return -1;
    int slot = -1;
    for (int i = 0; i < VQ_MAX_SLOTS && i * 4 + 3 < q->size; i++) if (!q->busy[i]) { slot = i; break; }
    if (slot < 0) return -1;
    volatile uint8_t* desc = q->mem;
    for (int k = 0; k < n; k++) {
        int id = slot * 4 + k;
        w64(desc, id * 16, bufs[k].addr); w32(desc, id * 16 + 8, bufs[k].len);
        w16(desc, id * 16 + 12, (uint16_t)((k < n - 1 ? 1 : 0) | (bufs[k].deviceWrites ? 2 : 0)));
        w16(desc, id * 16 + 14, (uint16_t)(id + 1));
    }
    q->busy[slot] = 1;
    volatile uint8_t* av = q->mem + 1024;
    w16(av, 4 + 2 * (q->availIdx % q->size), (uint16_t)(slot * 4));
    __sync_synchronize();
    w16(av, 2, ++q->availIdx);
    __sync_synchronize();
    *q->notifyAddr = q->index;
    return slot;
}

void VQ_Poll(VQueue* q) {
    volatile uint8_t* used = q->mem + 2048;
    while (r16(used, 2) != q->lastUsed) {
        __sync_synchronize();
        int e = 4 + 8 * (q->lastUsed % q->size);
        uint32_t id = r32(used, e), len = r32(used, e + 4);
        int slot = (int)(id / 4);
        if (slot < VQ_MAX_SLOTS) { q->busy[slot] = 0; q->usedLen[slot] = len; }
        q->lastUsed++;
    }
}

/* The next finished chain in the order the device finished it: its slot (and length in *len), now free again; -1 if none. */
int VQ_Reap(VQueue* q, uint32_t* len) {
    volatile uint8_t* used = q->mem + 2048;
    if (r16(used, 2) == q->lastUsed) return -1;
    __sync_synchronize();
    int e = 4 + 8 * (q->lastUsed % q->size);
    uint32_t id = r32(used, e), n = r32(used, e + 4);
    q->lastUsed++;
    int slot = (int)(id / 4);
    if (slot >= VQ_MAX_SLOTS) return -1;
    q->busy[slot] = 0; q->usedLen[slot] = n;
    if (len) *len = n;
    return slot;
}

int VQ_Wait(VQueue* q, int slot) {
    for (uint32_t spin = 0; spin < 50000000; spin++) { VQ_Poll(q); if (!q->busy[slot]) return 1; }
    return 0;
}

int VQ_Submit(VQueue* q, const VBuf* bufs, int n) {
    int s = VQ_Post(q, bufs, n);
    return s >= 0 && VQ_Wait(q, s);
}
