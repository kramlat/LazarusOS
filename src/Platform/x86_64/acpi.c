/*
 * acpi.c - ACPI tables, stage 1 (see acpi.h)
 *
 * Every table is checked against its checksum before it is believed. Tables below 4 GiB are read through the boot identity map; anything
 * above goes through an MMIO window. Findings are logged with the [ACPI] tag, which the diagnostic log keeps for \LZDEBUG.TXT.
 */
#include "acpi.h"
#include "Platform/x86_64/mmio.h"
#include "System71StdLib.h"
#include "Platform/include/io.h"
#include "rom/rom_main.h"
#include "idt.h"
#include <stdio.h>
#include <string.h>

static acpi_info_t g_acpi;

static void acpi_log(const char *line) { serial_puts(line); }   /* serial_printf drops tags it does not know */

static const uint8_t *acpi_map(uint64_t phys, uint32_t len) {
    if (!phys) return NULL;
    if (phys + len <= 0x100000000ull) return (const uint8_t *)(uintptr_t)phys;
    return (const uint8_t *)Mmio_Map(phys, len);
}

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint64_t rd64(const uint8_t *p) { return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32); }

static bool acpi_sum_ok(const uint8_t *p, uint32_t len) {
    uint8_t s = 0;
    for (uint32_t i = 0; i < len; i++) s = (uint8_t)(s + p[i]);
    return s == 0;
}

/* A table by physical address: its header first (for the length), then the whole of it, checksummed. */
static const uint8_t *acpi_table(uint64_t phys) {
    const uint8_t *h = acpi_map(phys, 36);
    if (!h) return NULL;
    uint32_t len = rd32(h + 4);
    if (len < 36 || len > 0x100000) return NULL;
    const uint8_t *t = acpi_map(phys, len);
    if (!t || !acpi_sum_ok(t, len)) return NULL;
    return t;
}

static void acpi_parse_madt(const uint8_t *t) {
    uint32_t len = rd32(t + 4);
    g_acpi.lapic_addr = rd32(t + 36);
    g_acpi.pic_present = (rd32(t + 40) & 1u) != 0;
    for (uint32_t off = 44; off + 2 <= len; ) {
        const uint8_t *e = t + off;
        uint8_t type = e[0], elen = e[1];
        if (elen < 2 || off + elen > len) break;
        switch (type) {
            case 0:                                                  /* processor local APIC */
                if (elen >= 8 && (rd32(e + 4) & 3u) && g_acpi.cpu_count < ACPI_MAX_CPUS) g_acpi.apic_ids[g_acpi.cpu_count++] = e[3];
                break;
            case 9:                                                  /* processor local x2APIC */
                if (elen >= 16 && (rd32(e + 8) & 3u) && g_acpi.cpu_count < ACPI_MAX_CPUS) g_acpi.apic_ids[g_acpi.cpu_count++] = rd32(e + 4);
                break;
            case 1:                                                  /* I/O APIC */
                if (elen >= 12 && g_acpi.ioapic_count < ACPI_MAX_IOAPICS) {
                    acpi_ioapic_t *io = &g_acpi.ioapic[g_acpi.ioapic_count++];
                    io->id = e[2]; io->addr = rd32(e + 4); io->gsi_base = rd32(e + 8);
                }
                break;
            case 2:                                                  /* interrupt source override */
                if (elen >= 10 && g_acpi.iso_count < ACPI_MAX_ISOS) {
                    acpi_iso_t *o = &g_acpi.iso[g_acpi.iso_count++];
                    o->source = e[3]; o->gsi = rd32(e + 4); o->flags = rd16(e + 8);
                }
                break;
            case 5:                                                  /* 64-bit local APIC address override */
                if (elen >= 12) g_acpi.lapic_addr = rd64(e + 4);
                break;
            default:
                break;
        }
        off += elen;
    }
}

static void acpi_parse_fadt(const uint8_t *t) {
    uint32_t len = rd32(t + 4);
    if (len < 116) return;
    g_acpi.dsdt = rd32(t + 40);
    g_acpi.sci_irq = rd16(t + 46);
    g_acpi.smi_cmd = rd32(t + 48);
    g_acpi.pm1a_evt = rd32(t + 56);
    g_acpi.pm1a_cnt = rd32(t + 64);
    g_acpi.pm_timer = rd32(t + 76);
    g_acpi.boot_arch = rd16(t + 109);
    g_acpi.fadt_flags = rd32(t + 112);
    g_acpi.acpi_enable_value = t[52];
    g_acpi.pm1b_evt = rd32(t + 60);
    g_acpi.pm1b_cnt = rd32(t + 68);
    g_acpi.gpe0_blk = rd32(t + 80);
    g_acpi.gpe1_blk = rd32(t + 84);
    g_acpi.pm1_evt_len = t[88];
    g_acpi.gpe0_len = t[92];
    g_acpi.gpe1_len = t[93];
    if (len >= 129) {
        g_acpi.reset_supported = (g_acpi.fadt_flags & (1u << 10)) != 0;
        g_acpi.reset_space = t[116];
        g_acpi.reset_addr = rd64(t + 120);
        g_acpi.reset_value = t[128];
    }
    if (len >= 148 && rd64(t + 140)) g_acpi.dsdt = rd64(t + 140);
}

static void acpi_parse_mcfg(const uint8_t *t) {
    uint32_t len = rd32(t + 4);
    for (uint32_t off = 44; off + 16 <= len; off += 16) {
        if (rd16(t + off + 8) != 0) continue;                         /* segment 0 only */
        g_acpi.ecam_base = rd64(t + off);
        g_acpi.ecam_bus_start = t[off + 10];
        g_acpi.ecam_bus_end = t[off + 11];
        break;
    }
}

static const uint8_t *acpi_find_rsdp(const void *mb2_info) {
    if (!mb2_info) return NULL;
    const uint8_t *found = NULL;
    const uint8_t *tag = (const uint8_t *)mb2_info + 8;
    for (int guard = 0; guard < 256; guard++) {
        uint32_t type = rd32(tag), size = rd32(tag + 4);
        if (type == 0 || size < 8) break;
        if (type == 15) return tag + 8;                              /* ACPI 2.0+: preferred */
        if (type == 14 && !found) found = tag + 8;
        tag += (size + 7) & ~7u;
    }
    return found;
}

bool acpi_init(const void *mb2_info) {
    if (g_acpi.present) return true;
    char line[160];
    const uint8_t *rsdp = acpi_find_rsdp(mb2_info);
    if (!rsdp || memcmp(rsdp, "RSD PTR ", 8) != 0 || !acpi_sum_ok(rsdp, 20)) { acpi_log("[ACPI] no valid RSDP from the loader\n"); return false; }

    g_acpi.revision = rsdp[15];
    memcpy(g_acpi.oem, rsdp + 9, 6); g_acpi.oem[6] = 0;
    bool use_xsdt = rsdp[15] >= 2 && rd64(rsdp + 24) != 0;
    const uint8_t *root = acpi_table(use_xsdt ? rd64(rsdp + 24) : rd32(rsdp + 16));
    if (!root) { acpi_log("[ACPI] root table missing or bad checksum\n"); return false; }
    g_acpi.present = true;

    uint32_t entry = use_xsdt ? 8 : 4, n = (rd32(root + 4) - 36) / entry;
    char list[400];                                             /* one line: the diagnostic log keeps whole lines that start with a tag */
    int pos = snprintf(list, sizeof list, "[ACPI] rev %u, OEM '%s', %s with %u tables:", (unsigned)g_acpi.revision, g_acpi.oem,
                       use_xsdt ? "XSDT" : "RSDT", (unsigned)n);
    for (uint32_t i = 0; i < n; i++) {
        uint64_t phys = use_xsdt ? rd64(root + 36 + i * 8) : rd32(root + 36 + i * 4);
        const uint8_t *t = acpi_table(phys);
        if (pos > 0 && pos + 6 < (int)sizeof list) {
            list[pos++] = ' ';
            for (int k = 0; k < 4; k++) list[pos++] = t ? (char)((t[k] >= 0x20 && t[k] < 0x7F) ? t[k] : '?') : '?';
            list[pos] = 0;
        }
        if (!t) continue;
        if (!memcmp(t, "APIC", 4)) acpi_parse_madt(t);
        else if (!memcmp(t, "FACP", 4)) acpi_parse_fadt(t);
        else if (!memcmp(t, "MCFG", 4)) acpi_parse_mcfg(t);
        else if (!memcmp(t, "HPET", 4) && rd32(t + 4) >= 52) g_acpi.hpet_base = rd64(t + 44);
    }
    if (pos > 0 && pos + 2 < (int)sizeof list) { list[pos++] = '\n'; list[pos] = 0; }
    acpi_log(list);

    snprintf(line, sizeof line, "[ACPI] %u CPU(s), local APIC at 0x%llx, 8259 %s, %u IOAPIC(s), %u override(s)\n", (unsigned)g_acpi.cpu_count,
             (unsigned long long)g_acpi.lapic_addr, g_acpi.pic_present ? "present" : "absent", (unsigned)g_acpi.ioapic_count, (unsigned)g_acpi.iso_count);
    acpi_log(line);
    for (uint32_t i = 0; i < g_acpi.ioapic_count; i++) {
        snprintf(line, sizeof line, "[ACPI] IOAPIC id %u at 0x%08x, GSI base %u\n", g_acpi.ioapic[i].id, g_acpi.ioapic[i].addr, g_acpi.ioapic[i].gsi_base);
        acpi_log(line);
    }
    for (uint32_t i = 0; i < g_acpi.iso_count; i++) {
        snprintf(line, sizeof line, "[ACPI] ISA IRQ %u -> GSI %u flags 0x%04x\n", g_acpi.iso[i].source, g_acpi.iso[i].gsi, g_acpi.iso[i].flags);
        acpi_log(line);
    }
    snprintf(line, sizeof line, "[ACPI] FADT: SCI %u, PM1a_CNT 0x%x, PM timer 0x%x, boot flags 0x%04x (8042 %s), reset %s space %u addr 0x%llx value 0x%02x\n",
             g_acpi.sci_irq, g_acpi.pm1a_cnt, g_acpi.pm_timer, g_acpi.boot_arch, (g_acpi.boot_arch & 2u) ? "present" : "absent",
             g_acpi.reset_supported ? "yes" : "no", g_acpi.reset_space, (unsigned long long)g_acpi.reset_addr, g_acpi.reset_value);
    acpi_log(line);
    snprintf(line, sizeof line, "[ACPI] PCIe ECAM 0x%llx buses %u-%u, HPET 0x%llx, DSDT 0x%llx\n", (unsigned long long)g_acpi.ecam_base,
             g_acpi.ecam_bus_start, g_acpi.ecam_bus_end, (unsigned long long)g_acpi.hpet_base, (unsigned long long)g_acpi.dsdt);
    acpi_log(line);
    return true;
}

const acpi_info_t *acpi_get(void) { return g_acpi.present ? &g_acpi : NULL; }

/* ---- Stage 2: ACPI mode and the SCI ----------------------------------------------------------------------------------------------- */

#define PM1_PWRBTN      (1u << 8)
#define PM1_CNT_SCI_EN  (1u << 0)
#define FADT_PWR_BUTTON (1u << 4)       /* set: the power button is a control-method device (needs AML), not the fixed one */
#define FADT_HW_REDUCED (1u << 20)

static volatile bool g_power_button;
static volatile uint32_t g_sci_count;

/* A GPE block: the first half is status (write 1 to clear), the second half enable. */
static void acpi_gpe_quiet(uint32_t blk, uint8_t len) {
    if (!blk || !len) return;
    for (uint8_t i = 0; i < len / 2; i++) {
        hal_outb((uint16_t)(blk + len / 2 + i), 0);
        hal_outb((uint16_t)(blk + i), 0xFF);
    }
}

static void acpi_pm1_ack(uint32_t evt) {
    if (!evt) return;
    uint16_t sts = hal_inw((uint16_t)evt);
    if (sts & PM1_PWRBTN) g_power_button = true;
    if (sts) hal_outw((uint16_t)evt, sts);                             /* write 1 to clear what was set */
}

static void acpi_sci_handler(uint8_t irq) {
    (void)irq;
    g_sci_count++;
    acpi_pm1_ack(g_acpi.pm1a_evt);
    acpi_pm1_ack(g_acpi.pm1b_evt);
    acpi_gpe_quiet(g_acpi.gpe0_blk, g_acpi.gpe0_len);                  /* none are enabled, but never leave a status set on a level line */
    acpi_gpe_quiet(g_acpi.gpe1_blk, g_acpi.gpe1_len);
}

bool acpi_sci_init(void) {
    char line[128];
    if (!g_acpi.present || !g_acpi.pm1a_evt || !g_acpi.pm1a_cnt) { acpi_log("[ACPI] no fixed hardware: SCI not used\n"); return false; }
    if (g_acpi.fadt_flags & FADT_HW_REDUCED) { acpi_log("[ACPI] hardware-reduced ACPI: events come through GPIO, not the SCI\n"); return false; }

    if (!(hal_inw((uint16_t)g_acpi.pm1a_cnt) & PM1_CNT_SCI_EN)) {
        if (!g_acpi.smi_cmd || !g_acpi.acpi_enable_value) { acpi_log("[ACPI] not in ACPI mode and no way to switch: SCI not used\n"); return false; }
        hal_outb((uint16_t)g_acpi.smi_cmd, g_acpi.acpi_enable_value);
        int ms = 0;
        for (; ms < 3000 && !(hal_inw((uint16_t)g_acpi.pm1a_cnt) & PM1_CNT_SCI_EN); ms++)
            for (int us = 0; us < 1000; us++) hal_outb(0x80, 0);         /* about 1 ms */
        if (ms >= 3000) { acpi_log("[ACPI] firmware did not enter ACPI mode\n"); return false; }
    }

    acpi_gpe_quiet(g_acpi.gpe0_blk, g_acpi.gpe0_len);
    acpi_gpe_quiet(g_acpi.gpe1_blk, g_acpi.gpe1_len);
    bool fixed_button = !(g_acpi.fadt_flags & FADT_PWR_BUTTON);
    uint8_t half = (uint8_t)(g_acpi.pm1_evt_len / 2);
    uint32_t evts[2] = { g_acpi.pm1a_evt, g_acpi.pm1b_evt };
    for (int i = 0; i < 2; i++) {
        if (!evts[i]) continue;
        hal_outw((uint16_t)(evts[i] + half), fixed_button ? PM1_PWRBTN : 0);   /* enables: the power button only */
        hal_outw((uint16_t)evts[i], 0xFFFF);                                  /* stale status cleared */
    }

    irq_register_handler((uint8_t)g_acpi.sci_irq, acpi_sci_handler);
    irq_unmask((uint8_t)g_acpi.sci_irq);
    snprintf(line, sizeof line, "[ACPI] ACPI mode on, SCI on IRQ %u, GPEs disabled, power button %s\n", g_acpi.sci_irq,
             fixed_button ? "enabled (fixed)" : "is a control-method device: needs AML");
    acpi_log(line);
    return true;
}

bool acpi_power_button_pressed(void) {
    if (!g_power_button) return false;
    g_power_button = false;
    return true;
}
