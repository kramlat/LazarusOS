/* virtio_shim.c - what the shared virtio drivers (src/Platform/x86_64/virtio_*.c) need from their host, for the EFI loader:
 * PCI config access through ports 0xCF8/0xCFC, memory from the firmware's page allocator, and a log. UEFI runs with
 * everything identity-mapped, so a BAR address is already a pointer and "Mmio_Map" is the identity. */
#include <stdint.h>
#include <stddef.h>
#include "pci.h"

uint64_t (*shim_alloc)(size_t pages);
void     (*shim_free)(uint64_t addr, size_t pages);
void     (*shim_say)(const char *s);

static inline void out32(uint16_t p, uint32_t v) { __asm__ volatile("outl %0,%1" :: "a"(v), "Nd"(p)); }
static inline uint32_t in32(uint16_t p) { uint32_t v; __asm__ volatile("inl %1,%0" : "=a"(v) : "Nd"(p)); return v; }

uint32_t pci_read_config_dword(uint8_t bus, uint8_t slot, uint8_t func, uint8_t off) {
    out32(PCI_CONFIG_ADDRESS, 0x80000000u | (uint32_t)bus << 16 | (uint32_t)slot << 11 | (uint32_t)func << 8 | (off & 0xFC));
    return in32(PCI_CONFIG_DATA);
}
void pci_write_config_dword(uint8_t bus, uint8_t slot, uint8_t func, uint8_t off, uint32_t v) {
    out32(PCI_CONFIG_ADDRESS, 0x80000000u | (uint32_t)bus << 16 | (uint32_t)slot << 11 | (uint32_t)func << 8 | (off & 0xFC));
    out32(PCI_CONFIG_DATA, v);
}

int pci_scan(pci_device_t *devs, int max) {
    int n = 0;
    for (int bus = 0; bus < 256; bus++)
        for (int slot = 0; slot < 32; slot++)
            for (int func = 0; func < 8; func++) {
                uint32_t id = pci_read_config_dword((uint8_t)bus, (uint8_t)slot, (uint8_t)func, 0);
                if ((id & 0xFFFF) == 0xFFFF) { if (func == 0) break; continue; }
                if (n >= max) return n;
                pci_device_t *d = &devs[n++];
                d->bus = (uint8_t)bus; d->slot = (uint8_t)slot; d->func = (uint8_t)func;
                d->vendor_id = (uint16_t)id; d->device_id = (uint16_t)(id >> 16);
                uint32_t cls = pci_read_config_dword((uint8_t)bus, (uint8_t)slot, (uint8_t)func, 0x08);
                d->class_code = (uint8_t)(cls >> 24); d->subclass = (uint8_t)(cls >> 16); d->prog_if = (uint8_t)(cls >> 8);
                for (int b = 0; b < 6; b++) d->bars[b] = pci_read_config_dword((uint8_t)bus, (uint8_t)slot, (uint8_t)func, (uint8_t)(0x10 + b * 4));
                for (int b = 0; b < 6; b++) {            /* the address part of each BAR; the upper half of a 64-bit BAR stays whole */
                    uint32_t v = d->bars[b];
                    if (v & 1) d->bar_addrs[b] = v & ~3u;
                    else { d->bar_addrs[b] = v & ~0xFu; if (((v >> 1) & 3) == 2 && b < 5) { d->bar_addrs[b + 1] = d->bars[b + 1]; b++; } }
                }
                if (func == 0 && !(pci_read_config_dword((uint8_t)bus, (uint8_t)slot, 0, 0x0C) & 0x00800000)) break;   /* single-function device */
            }
    return n;
}

void *Mmio_Map(uint64_t phys, uint64_t size) { (void)size; return (void *)(uintptr_t)phys; }
void MemoryPool_Ensure(void) {}
uint64_t PhysPages_Alloc(size_t pages) { return shim_alloc ? shim_alloc(pages) : 0; }
void PhysPages_Free(uint64_t addr, size_t pages) { if (shim_free) shim_free(addr, pages); }
void serial_puts(const char *s) { if (shim_say) shim_say(s); }
