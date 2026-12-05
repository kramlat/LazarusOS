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

int VirtioGpu_Probe(void) {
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
        return 1;
    }
    serial_puts("virtio-gpu: none\n");
    return 0;
}
