/* virtio_pci.h - virtio 1.0 over PCI (the modern transport), shared by the virtio drivers (gpu, sound).
 * Polled, no interrupts; queues are one page each, memory from the page pool (identity-mapped, so a
 * pointer is its own physical address). */
#ifndef VIRTIO_PCI_H
#define VIRTIO_PCI_H
#include <stdint.h>

#define VDEV_MAX_SHM 4
typedef struct {
    int present; uint8_t bus, slot, func;
    volatile uint8_t *common, *notify, *device; uint32_t notifyMul;
    uint64_t bar[6];                               /* the BARs' physical addresses */
    struct { uint8_t id, bar; uint64_t off, len; } shm[VDEV_MAX_SHM];   /* shared memory regions (capability type 8) */
    int shmCount;
} VDev;

#define VQ_MAX_SLOTS 16
typedef struct {
    VDev* dev; uint16_t index, size;
    uint8_t* mem;                                  /* descriptors, then the available ring, then the used ring */
    uint16_t availIdx, lastUsed;
    volatile uint16_t* notifyAddr;
    uint8_t busy[VQ_MAX_SLOTS]; uint32_t usedLen[VQ_MAX_SLOTS];
} VQueue;

typedef struct { uint64_t addr; uint32_t len; int deviceWrites; } VBuf;   /* one buffer of a chain */

int  VDev_Find(VDev* d, uint16_t pciDeviceId);     /* 1 if found (BARs mapped, capabilities read) */
int  VDev_FindNth(VDev* d, uint16_t pciDeviceId, int nth);   /* the nth (from 0) device of that id: a machine may have several */
int  VDev_BeginFeat(VDev* d, uint32_t want, uint32_t* got);   /* ... and accept the device-specific features in `want` that it offers */
int  VDev_Begin(VDev* d);                          /* reset, acknowledge, negotiate VERSION_1; 1 if the device accepts */
int  VQ_Setup(VDev* d, VQueue* q, uint16_t index); /* queue `index` of the device; 1 on success */
void VDev_Ready(VDev* d);                          /* DRIVER_OK: queues may be used */
/* A shared memory region of the device (virtio 1.2 capability type 8) by its id, mapped (uncached); its length in *len. NULL: none. */
volatile uint8_t* VDev_MapShm(VDev* d, uint8_t id, uint64_t* len);
int  VQ_Post(VQueue* q, const VBuf* bufs, int n);  /* queue a chain (up to 4 buffers); the slot, or -1 if all are busy */
int  VQ_Reap(VQueue* q, uint32_t* len);            /* the next finished chain, in the device's order: its slot, or -1 */
void VQ_Poll(VQueue* q);                           /* collect finished chains */
int  VQ_Wait(VQueue* q, int slot);                 /* poll until the slot is done; 1, or 0 on timeout */
int  VQ_Submit(VQueue* q, const VBuf* bufs, int n);/* post and wait; 1 on success */

#endif
