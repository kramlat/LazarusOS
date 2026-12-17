/* ahci.c - AHCI SATA driver: polled, one command slot, LBA48 DMA through a bounce buffer.
 *
 * Written from the AHCI 1.3.1 and ATA8-ACS public specifications. A disk found here becomes a storage
 * drive in the HAL (ata.c), after the legacy IDE devices and before the USB ones. */
#include "ahci.h"
#include "pci.h"
#include "dma.h"
#include "FileManagerTypes.h"
#include "Platform/x86_64/mmio.h"
#include "Platform/include/serial.h"
#include <string.h>
#include <stdarg.h>
#include <stdio.h>

#define AHCI_MAX_DRIVES   4
#define BOUNCE_SECTORS    128                 /* 64 KiB per command */
#define SPIN_LIMIT        20000000u

/* HBA registers */
#define HBA_CAP  0x00
#define HBA_GHC  0x04
#define HBA_IS   0x08
#define HBA_PI   0x0C
#define GHC_AE   (1u << 31)

/* port registers (from 0x100 + 0x80 * port) */
#define P_CLB    0x00
#define P_CLBU   0x04
#define P_FB     0x08
#define P_FBU    0x0C
#define P_IS     0x10
#define P_CMD    0x18
#define P_TFD    0x20
#define P_SIG    0x24
#define P_SSTS   0x28
#define P_SERR   0x30
#define P_SACT   0x34
#define P_CI     0x38

#define CMD_ST   (1u << 0)
#define CMD_FRE  (1u << 4)
#define CMD_FR   (1u << 14)
#define CMD_CR   (1u << 15)
#define TFD_ERR  (1u << 0)
#define TFD_DRQ  (1u << 3)
#define TFD_BSY  (1u << 7)
#define IS_TFES  (1u << 30)
#define SIG_SATA 0x00000101u

#define ATA_READ_DMA_EXT   0x25
#define ATA_WRITE_DMA_EXT  0x35
#define ATA_FLUSH_EXT      0xEA
#define ATA_IDENTIFY       0xEC


/* Boot-log line (serial_printf filters untagged messages out at the default log level). */
static void say(const char* fmt, ...) {
    char b[160];
    va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    serial_puts(b);
}

typedef struct { uint32_t flags, prdbc, ctba, ctbau, rsv[4]; } CmdHeader;      /* 32 bytes */
typedef struct { uint32_t dba, dbau, rsv, dbc; } Prd;                           /* 16 bytes */
typedef struct { uint8_t cfis[64]; uint8_t acmd[16]; uint8_t rsv[48]; Prd prd[1]; } CmdTable;

typedef struct {
    CmdHeader list[32] __attribute__((aligned(1024)));
    uint8_t   fis[256] __attribute__((aligned(256)));
    CmdTable  table    __attribute__((aligned(128)));
} PortMem;

typedef struct { uintptr_t port; uint64_t sectors; PortMem* mem; } Drive;

static Drive    g_drive[AHCI_MAX_DRIVES];
static int      g_count;
static PortMem  g_mem[AHCI_MAX_DRIVES];
static uint8_t  g_bounce[BOUNCE_SECTORS * 512] __attribute__((aligned(4096)));

static inline uint32_t rd(uintptr_t base, uint32_t off) { return *(volatile uint32_t*)(base + off); }
static inline void wr(uintptr_t base, uint32_t off, uint32_t v) { *(volatile uint32_t*)(base + off) = v; }

static bool wait_clear(uintptr_t port, uint32_t reg, uint32_t mask) {
    for (uint32_t i = 0; i < SPIN_LIMIT; i++) if (!(rd(port, reg) & mask)) return true;
    return false;
}

static bool port_stop(uintptr_t port) {
    wr(port, P_CMD, rd(port, P_CMD) & ~CMD_ST);
    if (!wait_clear(port, P_CMD, CMD_CR)) return false;
    wr(port, P_CMD, rd(port, P_CMD) & ~CMD_FRE);
    return wait_clear(port, P_CMD, CMD_FR);
}

/* Runs one command on slot 0 and waits for it. bytes = 0 for a command without data. */
static OSErr run(Drive* d, uint8_t cmd, uint64_t lba, uint32_t count, uint32_t bytes, bool write) {
    uintptr_t p = d->port;
    PortMem* m = d->mem;
    if (!wait_clear(p, P_TFD, TFD_BSY | TFD_DRQ)) return ioErr;
    memset(&m->table, 0, sizeof m->table);
    uint8_t* f = m->table.cfis;
    f[0] = 0x27; f[1] = 0x80; f[2] = cmd; f[7] = 0x40;                            /* register FIS, command, LBA mode */
    f[4] = (uint8_t)lba; f[5] = (uint8_t)(lba >> 8); f[6] = (uint8_t)(lba >> 16);
    f[8] = (uint8_t)(lba >> 24); f[9] = (uint8_t)(lba >> 32); f[10] = (uint8_t)(lba >> 40);
    f[12] = (uint8_t)count; f[13] = (uint8_t)(count >> 8);
    if (bytes) {
        uint64_t b = DMA(g_bounce);
        m->table.prd[0].dba = (uint32_t)b; m->table.prd[0].dbau = (uint32_t)(b >> 32);
        m->table.prd[0].dbc = bytes - 1;
    }
    m->list[0].flags = 5u | (write ? 1u << 6 : 0u) | (bytes ? 1u << 16 : 0u);
    m->list[0].prdbc = 0;
    uint64_t t = DMA(&m->table);
    m->list[0].ctba = (uint32_t)t; m->list[0].ctbau = (uint32_t)(t >> 32);
    wr(p, P_IS, 0xFFFFFFFFu);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    wr(p, P_CI, 1);
    for (uint32_t i = 0; i < SPIN_LIMIT; i++) {
        if (!(rd(p, P_CI) & 1)) {
            if (rd(p, P_IS) & IS_TFES || (rd(p, P_TFD) & TFD_ERR)) return ioErr;
            return noErr;
        }
        if (rd(p, P_IS) & IS_TFES) return ioErr;
    }
    return ioErr;
}

static bool bring_up(uintptr_t hba, int portNo, Drive* d, PortMem* mem) {
    uintptr_t p = hba + 0x100 + 0x80u * (uint32_t)portNo;
    say("[AHCI] port %d ssts %x sig %x\n", portNo, rd(p, P_SSTS), rd(p, P_SIG));
    if ((rd(p, P_SSTS) & 0xF) != 3) return false;                                  /* no device, or no link */
    if (rd(p, P_SIG) != SIG_SATA) return false;                                    /* ATAPI, port multiplier: not here */
    if (!port_stop(p)) return false;
    uint64_t clb = DMA(mem->list), fb = DMA(mem->fis);
    wr(p, P_CLB, (uint32_t)clb); wr(p, P_CLBU, (uint32_t)(clb >> 32));
    wr(p, P_FB, (uint32_t)fb);   wr(p, P_FBU, (uint32_t)(fb >> 32));
    wr(p, P_SERR, 0xFFFFFFFFu); wr(p, P_IS, 0xFFFFFFFFu);
    wr(p, P_CMD, rd(p, P_CMD) | CMD_FRE);
    wr(p, P_CMD, rd(p, P_CMD) | CMD_ST);
    d->port = p; d->mem = mem;
    if (run(d, ATA_IDENTIFY, 0, 0, 512, false) != noErr) return false;
    const uint16_t* id = (const uint16_t*)(const void*)g_bounce;
    uint64_t s48 = (uint64_t)id[100] | (uint64_t)id[101] << 16 | (uint64_t)id[102] << 32 | (uint64_t)id[103] << 48;
    uint64_t s28 = (uint64_t)id[60] | (uint64_t)id[61] << 16;
    d->sectors = s48 ? s48 : s28;
    return d->sectors != 0;
}

int ahci_init_x86(void) {
    static pci_device_t devs[PCI_MAX_SCAN];
    int found = pci_scan(devs, PCI_MAX_SCAN);
    if (found > PCI_MAX_SCAN) found = PCI_MAX_SCAN;
    say("[AHCI] scanning %d PCI devices\n", found);
    g_count = 0;
    for (int i = 0; i < found && g_count < AHCI_MAX_DRIVES; i++) {
        if (devs[i].class_code != 0x01 || devs[i].subclass != 0x06 || devs[i].prog_if != 0x01) continue;
        uint32_t cmd = pci_read_config_dword(devs[i].bus, devs[i].slot, devs[i].func, 0x04);
        pci_write_config_dword(devs[i].bus, devs[i].slot, devs[i].func, 0x04, cmd | (1u << 1) | (1u << 2));   /* memory + bus master */
        uintptr_t hba = (uintptr_t)Mmio_Map(devs[i].bar_addrs[5], devs[i].bar_sizes[5] ? devs[i].bar_sizes[5] : 0x2000);
        if (!hba) continue;
        wr(hba, HBA_GHC, rd(hba, HBA_GHC) | GHC_AE);
        uint32_t pi = rd(hba, HBA_PI);
        say("[AHCI] controller %04x:%04x ports 0x%x\n", devs[i].vendor_id, devs[i].device_id, pi);
        for (int pn = 0; pn < 32 && g_count < AHCI_MAX_DRIVES; pn++) {
            if (!(pi & (1u << pn))) continue;
            if (bring_up(hba, pn, &g_drive[g_count], &g_mem[g_count])) {
                say("[AHCI] drive %d: port %d, %llu sectors\n", g_count, pn, (unsigned long long)g_drive[g_count].sectors);
                g_count++;
            }
        }
    }
    return g_count;
}

int ahci_drive_count(void) { return g_count; }

OSErr ahci_drive_info(int index, uint64_t* sectors) {
    if (index < 0 || index >= g_count || !sectors) return paramErr;
    *sectors = g_drive[index].sectors;
    return noErr;
}

OSErr ahci_read(int index, uint64_t lba, uint32_t count, void* buffer) {
    if (index < 0 || index >= g_count) return paramErr;
    Drive* d = &g_drive[index];
    if (lba + count > d->sectors) return paramErr;
    uint8_t* out = buffer;
    while (count) {
        uint32_t n = count > BOUNCE_SECTORS ? BOUNCE_SECTORS : count;
        OSErr e = run(d, ATA_READ_DMA_EXT, lba, n, n * 512, false);
        if (e != noErr) return e;
        memcpy(out, g_bounce, (size_t)n * 512);
        out += (size_t)n * 512; lba += n; count -= n;
    }
    return noErr;
}

OSErr ahci_write(int index, uint64_t lba, uint32_t count, const void* buffer) {
    if (index < 0 || index >= g_count) return paramErr;
    Drive* d = &g_drive[index];
    if (lba + count > d->sectors) return paramErr;
    const uint8_t* in = buffer;
    while (count) {
        uint32_t n = count > BOUNCE_SECTORS ? BOUNCE_SECTORS : count;
        memcpy(g_bounce, in, (size_t)n * 512);
        OSErr e = run(d, ATA_WRITE_DMA_EXT, lba, n, n * 512, true);
        if (e != noErr) return e;
        in += (size_t)n * 512; lba += n; count -= n;
    }
    return ahci_flush(index);
}

OSErr ahci_flush(int index) {
    if (index < 0 || index >= g_count) return paramErr;
    return run(&g_drive[index], ATA_FLUSH_EXT, 0, 0, 0, false);
}
