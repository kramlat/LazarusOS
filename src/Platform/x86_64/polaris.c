/*
 * polaris.c - AMD Polaris (GCN 4: RX 460-590, RX 540-560): find the card, say what it is, and hand its display to polaris_dce.c.
 *
 * This file only reads: it finds the card on PCI,
 * reports its BARs, reads two registers through the register BAR (BAR 5) - the memory size the memory controller was set up with
 * (CONFIG_MEMSIZE) and the graphics engine's status (GRBM_STATUS) - and reads the video BIOS the firmware used, from ACPI's VFCT
 * table (on UEFI machines the VBIOS is published there): its ATOM header, part number and firmware info. Everything goes to the
 * diagnostic log ([GPU]), so it reaches LZDEBUG.TXT on the board.
 *
 * Register offsets and table layouts are AMD's public ones (the GCN 4 register map, ATOM BIOS); Linux's amdgpu is a behavioural
 * reference only. Stage 2, the display engine (DCE 11.2: vblank, page flips, modesetting), is polaris_dce.c; later: memory, rings
 * and microcode.
 */
#include <stdint.h>
#include <string.h>
#include "pci.h"
#include "Platform/x86_64/mmio.h"
#include "Platform/x86_64/acpi.h"
#include "Platform/x86_64/polaris.h"
#include "Platform/x86_64/polaris_fw.h"
#include "Platform/include/serial.h"
#include "stdio.h"

#define kAMD                0x1002
#define kRegConfigMemsize   0x150A      /* GMC 8: the VRAM size in MiB, as the VBIOS set the memory controller up (dword index) */
#define kRegGrbmStatus      0x2004      /* the graphics block's busy bits (dword index); bit 31: GUI_ACTIVE */

static void gpu_log(const char* line) { serial_puts(line); }

/* Polaris 10/20/30 (RX 470/480/570/580/590), 11 (RX 460/560), 12 (RX 540/550). */
static int is_polaris(uint16_t id) {
    return (id >= 0x67C0 && id <= 0x67FF) || (id >= 0x6980 && id <= 0x699F) || id == 0x6FDF;   /* 0x6FDF: RX 580 2048SP */
}

static const char* polaris_name(uint16_t id, uint8_t rev) {
    if (id == 0x67DF && rev == 0xE1) return "Polaris 30 (RX 590)";
    if ((id >= 0x67C0 && id <= 0x67DF) || id == 0x6FDF) return "Polaris 10/20 (RX 470/480/570/580)";
    if (id >= 0x67E0 && id <= 0x67FF) return "Polaris 11 (RX 460/560)";
    return "Polaris 12 (RX 540/550)";
}

static uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

/* A NUL-terminated string at off inside the VBIOS, printable characters only, at most 48. */
static void vbios_string(const uint8_t* rom, uint32_t len, uint32_t off, char* out, int max) {
    int n = 0;
    for (uint32_t i = off; i < len && n < max - 1 && rom[i]; i++)
        if (rom[i] >= 0x20 && rom[i] < 0x7F) out[n++] = (char)rom[i];
    out[n] = 0;
}

/* The VBIOS for this card in ACPI's VFCT: the table's header, then from VBIOSImageOffset (at 52) one entry after another - PCI bus,
 * device, function (u32 each), vendor, device, subsystem vendor, subsystem (u16 each), revision and image length (u32), then the image. */
static const uint8_t* vfct_image(const pci_device_t* d, uint32_t* len) {
    const acpi_info_t* a = acpi_get();
    if (!a || !a->vfct) return NULL;
    const uint8_t* t = a->vfct;
    uint32_t tlen = rd32(t + 4), off = rd32(t + 52);
    while (off + 28 <= tlen) {
        const uint8_t* h = t + off;
        uint32_t ilen = rd32(h + 24);
        if (off + 28 + ilen > tlen) break;
        if (rd32(h) == d->bus && rd32(h + 4) == d->slot && rd32(h + 8) == d->func && rd16(h + 12) == d->vendor_id && rd16(h + 14) == d->device_id) {
            *len = ilen;
            return h + 28;
        }
        off += 28 + ilen;
    }
    return NULL;
}

/* The ATOM BIOS: 0x55 0xAA, the ROM header's offset at 0x48 (its signature "ATOM" four bytes in), the part number's offset at 0x6E; the
 * header's master data table (offset at +32) lists the data tables, FirmwareInfo fifth - its default engine and memory clocks at
 * +8 and +12, in 10 kHz. */
static void report_vbios(const uint8_t* rom, uint32_t len) {
    char line[160], part[49], msg[49];
    if (len < 0x80 || rom[0] != 0x55 || rom[1] != 0xAA) { gpu_log("[GPU] Polaris: the VBIOS image is not a PCI ROM\n"); return; }
    uint16_t hdr = rd16(rom + 0x48);
    if ((uint32_t)hdr + 36 > len || memcmp(rom + hdr + 4, "ATOM", 4) != 0) { gpu_log("[GPU] Polaris: the VBIOS has no ATOM header\n"); return; }
    vbios_string(rom, len, rd16(rom + 0x6E), part, sizeof part);
    vbios_string(rom, len, rd16(rom + hdr + 16), msg, sizeof msg);
    snprintf(line, sizeof line, "[GPU] Polaris: VBIOS %u KiB, ATOM table rev %u.%u, part number '%s'\n", (unsigned)(len / 1024),
             (unsigned)rom[hdr + 2], (unsigned)rom[hdr + 3], part);
    gpu_log(line);
    snprintf(line, sizeof line, "[GPU] Polaris: VBIOS message '%s'\n", msg);
    gpu_log(line);
    uint16_t master = rd16(rom + hdr + 32);
    if ((uint32_t)master + 4 + 5 * 2 > len) return;
    uint16_t fw = rd16(rom + master + 4 + 4 * 2);
    if (!fw || (uint32_t)fw + 16 > len) return;
    snprintf(line, sizeof line, "[GPU] Polaris: FirmwareInfo rev %u.%u, firmware 0x%08x, default clocks: engine %u MHz, memory %u MHz\n",
             (unsigned)rom[fw + 2], (unsigned)rom[fw + 3], (unsigned)rd32(rom + fw + 4), (unsigned)(rd32(rom + fw + 8) / 100),
             (unsigned)(rd32(rom + fw + 12) / 100));
    gpu_log(line);
}

void Polaris_Probe(void) {
    static pci_device_t devs[PCI_MAX_SCAN];
    int n = pci_scan(devs, PCI_MAX_SCAN), found = 0;
    bool started = false;
    char line[160];
    for (int i = 0; i < n; i++) {
        const pci_device_t* d = &devs[i];
        if (d->vendor_id != kAMD || d->class_code != 0x03 || !is_polaris(d->device_id)) continue;
        found = 1;
        uint32_t sub = pci_read_config_dword(d->bus, d->slot, d->func, 0x2C), cmd = pci_read_config_dword(d->bus, d->slot, d->func, 0x04);
        snprintf(line, sizeof line, "[GPU] Polaris: %s at %02x:%02x.%x, device 0x%04x rev 0x%02x, subsystem %04x:%04x, command 0x%04x\n",
                 polaris_name(d->device_id, d->revision), d->bus, d->slot, d->func, d->device_id, d->revision, (unsigned)(sub & 0xFFFF),
                 (unsigned)(sub >> 16), (unsigned)(cmd & 0xFFFF));
        gpu_log(line);
        /* BAR 0: VRAM aperture (64-bit), BAR 2: doorbells (64-bit), BAR 4: I/O, BAR 5: registers */
        uint64_t vram = (uint64_t)(d->bars[0] & ~0xFu) | ((uint64_t)d->bars[1] << 32);
        uint64_t doorbell = (uint64_t)(d->bars[2] & ~0xFu) | ((uint64_t)d->bars[3] << 32);
        snprintf(line, sizeof line, "[GPU] Polaris: VRAM aperture 0x%llx, doorbells 0x%llx, I/O 0x%x, registers 0x%x (%u KiB)\n",
                 (unsigned long long)vram, (unsigned long long)doorbell, (unsigned)(d->bars[4] & ~0x3u), (unsigned)d->bar_addrs[5],
                 (unsigned)(d->bar_sizes[5] / 1024));
        gpu_log(line);
        volatile uint32_t* r = 0;
        if (d->bar_addrs[5] && d->bar_sizes[5] >= 0x10000 && (cmd & 2)) {          /* memory decode on: the registers can be read */
            r = (volatile uint32_t*)Mmio_Map(d->bar_addrs[5], d->bar_sizes[5]);
            if (r) {
                uint32_t mem = r[kRegConfigMemsize], grbm = r[kRegGrbmStatus];
                snprintf(line, sizeof line, "[GPU] Polaris: CONFIG_MEMSIZE %u MiB, GRBM_STATUS 0x%08x (graphics %s)\n", (unsigned)mem,
                         (unsigned)grbm, (grbm & 0x80000000u) ? "busy" : "idle");
                gpu_log(line);
            }
        } else gpu_log("[GPU] Polaris: register BAR not decoded; registers not read\n");
        uint32_t rlen = 0;
        const uint8_t* rom = vfct_image(d, &rlen);
        if (rom) report_vbios(rom, rlen);
        else gpu_log("[GPU] Polaris: no VBIOS for it in ACPI VFCT\n");
        PolarisFw_Check(PolarisFw_ChipFor(d->device_id));
        if (r && rom && !started) started = Polaris_DisplayStart(d, r, d->bar_sizes[5], rom, rlen);   /* stage 2: the display, one card */
    }
    if (!found) { gpu_log("[GPU] Polaris: no Polaris card on the bus (checking the Polaris 10 firmware images on the disk instead)\n"); PolarisFw_Check(10); }
}
