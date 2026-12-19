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
#include "aml.h"
#include "Platform/include/boot.h"
#include "ioapic.h"
#include "pci.h"
#include <stdio.h>
#include <string.h>

static acpi_info_t g_acpi;
static const uint8_t *g_aml_tables[16];        /* DSDT first, then the SSDTs: what stage 3 loads */
static uint32_t g_aml_count;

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
    g_acpi.gpe1_base = t[94];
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
        else if (!memcmp(t, "VFCT", 4)) g_acpi.vfct = t;
        else if (!memcmp(t, "SSDT", 4) && g_aml_count < 15) g_aml_tables[1 + g_aml_count++] = t;   /* slot 0 is the DSDT's */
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

static volatile uint8_t g_gpe_pend[32];      /* GPEs the SCI saw fire, masked until the main loop has run their method */

/* In the SCI: every enabled GPE whose status is set is masked and remembered; its method runs later, from the main loop. */
static void acpi_gpe_latch(uint32_t blk, uint8_t len, uint32_t base) {
    if (!blk || !len) return;
    for (uint8_t i = 0; i < len / 2; i++) {
        uint8_t sts = hal_inb((uint16_t)(blk + i)), en = hal_inb((uint16_t)(blk + len / 2 + i)), hit = (uint8_t)(sts & en);
        if (!hit) continue;
        hal_outb((uint16_t)(blk + len / 2 + i), (uint8_t)(en & ~hit));
        for (uint32_t b = 0; b < 8; b++) {
            uint32_t g = base + i * 8u + b;
            if ((hit >> b) & 1u && g < 256) g_gpe_pend[g / 8] |= (uint8_t)(1u << (g % 8));
        }
    }
}

static void acpi_sci_handler(uint8_t irq) {
    (void)irq;
    g_sci_count++;
    acpi_pm1_ack(g_acpi.pm1a_evt);
    acpi_pm1_ack(g_acpi.pm1b_evt);
    acpi_gpe_latch(g_acpi.gpe0_blk, g_acpi.gpe0_len, 0);
    acpi_gpe_latch(g_acpi.gpe1_blk, g_acpi.gpe1_len, g_acpi.gpe1_base);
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

/* ---- Stage 3: the AML namespace -------------------------------------------------------------------------------------------------- */

typedef struct { uint8_t bus, dev, pin; uint32_t gsi; bool level, low; } prt_entry_t;
typedef struct { uint8_t sec, pbus, pdev; bool has_prt; } prt_bridge_t;

static prt_entry_t g_prt[256];
static uint32_t g_prt_n;
static prt_bridge_t g_br[64];
static uint32_t g_br_n;

/* The interrupt a link device (PNP0C0F) delivers, from its current resources: an IRQ descriptor or an extended interrupt one. */
static bool link_gsi(aml_node *link, uint32_t *gsi, bool *level, bool *low) {
    aml_obj *crs = aml_eval_child(link, "_CRS");
    const uint8_t *b = aml_bytes(crs);
    uint32_t len = aml_len(crs);
    if (!b || aml_type(crs) != AML_BUFFER) return false;
    for (uint32_t i = 0; i < len; ) {
        uint8_t tag = b[i];
        if (tag & 0x80u) {
            if (i + 3 > len) break;
            uint32_t l = (uint32_t)b[i + 1] | ((uint32_t)b[i + 2] << 8);
            if (tag == 0x89 && l >= 6 && i + 9 <= len) {
                uint8_t fl = b[i + 3];
                *gsi = (uint32_t)b[i + 5] | ((uint32_t)b[i + 6] << 8) | ((uint32_t)b[i + 7] << 16) | ((uint32_t)b[i + 8] << 24);
                *level = !(fl & 2u);
                *low = (fl & 4u) != 0;
                return true;
            }
            i += 3 + l;
        } else {
            uint8_t type = (uint8_t)((tag >> 3) & 0x0Fu), l = (uint8_t)(tag & 7u);
            if (type == 0x0F) break;
            if (type == 0x04 && l >= 2 && i + 3 <= len) {
                uint16_t mask = (uint16_t)(b[i + 1] | (b[i + 2] << 8));
                uint8_t info = (l >= 3 && i + 4 <= len) ? b[i + 3] : 0x01u;      /* no flags byte: edge, active high */
                if (!mask) return false;                                      /* link not set up: needs _SRS, deferred */
                uint32_t n = 0;
                while (!(mask & 1u)) { mask >>= 1; n++; }
                *gsi = n;
                *level = !(info & 1u);
                *low = (info & 8u) != 0;
                return true;
            }
            i += 1u + l;
        }
    }
    return false;
}

static void prt_scan(aml_node *dev, uint8_t bus, int depth) {
    if (!dev || depth > 8) return;
    aml_begin();
    aml_obj *prt = aml_eval_child(dev, "_PRT");
    for (uint32_t i = 0; prt && i < aml_len(prt) && g_prt_n < 256; i++) {
        aml_obj *e = aml_elem(prt, i);
        if (aml_type(e) != AML_PACKAGE || aml_len(e) < 4) continue;
        prt_entry_t *p = &g_prt[g_prt_n];
        p->bus = bus;
        p->dev = (uint8_t)(aml_int(aml_elem(e, 0)) >> 16);
        p->pin = (uint8_t)aml_int(aml_elem(e, 1));
        aml_obj *src = aml_elem(e, 2);
        aml_node *link = aml_ref_node(src);
        if (link) {
            if (!link_gsi(link, &p->gsi, &p->level, &p->low)) continue;
        } else {
            p->gsi = (uint32_t)aml_int(aml_elem(e, 3));                       /* a global interrupt, level and active low */
            p->level = true;
            p->low = true;
        }
        g_prt_n++;
    }
    for (aml_node *k = aml_first_child(dev); k; k = aml_next(k)) {        /* PCI-to-PCI bridges below: their own _PRT, or swizzling */
        if (aml_node_type(k) != AML_DEVICE || !aml_lookup(k, "_ADR")) continue;
        aml_begin();
        uint64_t adr = aml_int(aml_eval_child(k, "_ADR"));
        uint8_t slot = (uint8_t)(adr >> 16), fn = (uint8_t)(adr & 7u);
        uint32_t id = pci_read_config_dword(bus, slot, fn, 0x00);
        if ((id & 0xFFFFu) == 0xFFFFu) continue;
        uint32_t cls = pci_read_config_dword(bus, slot, fn, 0x08) >> 16;
        if (cls != 0x0604u && cls != 0x0607u) continue;
        uint8_t sec = (uint8_t)((pci_read_config_dword(bus, slot, fn, 0x18) >> 8) & 0xFFu);
        if (!sec || sec == bus || g_br_n >= 64) continue;
        g_br[g_br_n++] = (prt_bridge_t){ sec, bus, slot, aml_lookup(k, "_PRT") != NULL };
        prt_scan(k, sec, depth + 1);
    }
}

static void prt_build(aml_node *n, int depth) {
    if (depth > 6) return;
    for (aml_node *k = aml_first_child(n); k; k = aml_next(k)) {
        if (aml_node_type(k) != AML_DEVICE) continue;
        aml_begin();
        uint64_t hid = aml_int(aml_eval_child(k, "_HID")), cid = aml_int(aml_eval_child(k, "_CID"));
        aml_obj *hs = aml_eval_child(k, "_HID");
        bool root = hid == 0x030AD041u || hid == 0x080AD041u || cid == 0x030AD041u || cid == 0x080AD041u ||
                    (aml_type(hs) == AML_STRING && (!strcmp((const char *)aml_bytes(hs), "PNP0A03") || !strcmp((const char *)aml_bytes(hs), "PNP0A08")));
        if (root) {
            uint8_t bus = (uint8_t)(aml_lookup(k, "_BBN") ? aml_int(aml_eval_child(k, "_BBN")) : 0);
            prt_scan(k, bus, 0);
        } else prt_build(k, depth + 1);
    }
}

bool acpi_pci_gsi(uint8_t bus, uint8_t dev, uint8_t pin, uint32_t *gsi, bool *level, bool *low) {
    if (!pin || pin > 4) return false;
    for (int hop = 0; hop < 8; hop++) {
        for (uint32_t i = 0; i < g_prt_n; i++) {
            const prt_entry_t *p = &g_prt[i];
            if (p->bus == bus && p->dev == dev && p->pin == pin - 1u) { *gsi = p->gsi; *level = p->level; *low = p->low; return true; }
        }
        const prt_bridge_t *br = NULL;
        for (uint32_t i = 0; i < g_br_n && !br; i++) if (g_br[i].sec == bus) br = &g_br[i];
        if (!br || br->has_prt) return false;
        pin = (uint8_t)(((pin - 1u + dev) % 4u) + 1u);                          /* the standard bridge swizzle */
        dev = br->pdev;
        bus = br->pbus;
    }
    return false;
}

static void sleep_state(const char *name, char *out, size_t len) {
    aml_begin();
    aml_obj *p = aml_eval(aml_lookup(aml_root(), name), NULL, 0);
    if (aml_type(p) == AML_PACKAGE && aml_len(p) >= 1)
        snprintf(out, len, "%s(%llu,%llu)", name + 1, (unsigned long long)aml_int(aml_elem(p, 0)),
                 (unsigned long long)(aml_len(p) >= 2 ? aml_int(aml_elem(p, 1)) : 0));
    else snprintf(out, len, "%s absent", name + 1);
}

static uint32_t count_nodes(aml_node *n, int depth) {
    uint32_t c = 0;
    for (aml_node *k = aml_first_child(n); k && depth < 32; k = aml_next(k)) c += 1u + count_nodes(k, depth + 1);
    return c;
}

/* ---- Stage 4: device initialisation, general-purpose events, Notify -------------------------------------------------------------- */

static aml_node *g_gpe_method[256];
static bool g_gpe_edge[256];
static uint8_t g_gpe_wake[32];                /* GPEs a device's _PRW names: wake-up only, never enabled while running */
static uint16_t g_gpe_count[256];
static uint32_t g_gpe_window[256];
static bool g_aml_ready;
static struct { aml_node *n; uint64_t v; } g_nq[16];
static uint32_t g_nq_n;
static uint32_t g_dev_present, g_ini_run;

static void acpi_notify(aml_node *n, uint64_t v) {
    if (g_nq_n < 16) { g_nq[g_nq_n].n = n; g_nq[g_nq_n].v = v; g_nq_n++; }
}

/* The spec's start-up walk: a device whose _STA says present gets its _INI run and its children walked; one that is absent but
 * "functioning" has only its children walked; anything else is skipped with all it contains. _PRW (wake GPEs) is noted on the way. */
static void dev_walk(aml_node *n, int depth) {
    if (depth > 12) return;
    for (aml_node *k = aml_first_child(n); k; k = aml_next(k)) {
        int type = aml_node_type(k);
        if (type != AML_DEVICE && type != AML_PROCESSOR && type != AML_THERMAL && type != AML_POWER) continue;
        aml_begin();
        uint64_t sta = aml_lookup(k, "_STA") ? aml_int(aml_eval_child(k, "_STA")) : 0x0Fu;
        if (!(sta & 1u)) { if (sta & 8u) dev_walk(k, depth + 1); continue; }
        g_dev_present++;
        aml_obj *prw = aml_eval_child(k, "_PRW");
        if (aml_type(prw) == AML_PACKAGE && aml_type(aml_elem(prw, 0)) == AML_INTEGER) {
            uint64_t g = aml_int(aml_elem(prw, 0));
            if (g < 256) g_gpe_wake[g / 8] |= (uint8_t)(1u << (g % 8));
        }
        aml_node *ini = aml_lookup(k, "_INI");
        if (ini && aml_node_type(ini) == AML_METHOD) { aml_begin(); aml_eval(ini, NULL, 0); g_ini_run++; }
        dev_walk(k, depth + 1);
    }
}

static void acpi_devices_init(void) {
    aml_set_notify(acpi_notify);
    aml_node *sb = aml_lookup(aml_root(), "\\_SB_");
    if (sb) dev_walk(sb, 0);
    char line[96];
    snprintf(line, sizeof line, "[ACPI] devices: %u present, %u _INI method(s) run\n", (unsigned)g_dev_present, (unsigned)g_ini_run);
    acpi_log(line);
}

static bool gpe_ports(uint32_t g, uint16_t *sts, uint16_t *en) {
    uint32_t n0 = (uint32_t)g_acpi.gpe0_len / 2u * 8u, n1 = (uint32_t)g_acpi.gpe1_len / 2u * 8u;
    if (g_acpi.gpe0_blk && g < n0) {
        *sts = (uint16_t)(g_acpi.gpe0_blk + g / 8u); *en = (uint16_t)(g_acpi.gpe0_blk + g_acpi.gpe0_len / 2u + g / 8u);
        return true;
    }
    if (g_acpi.gpe1_blk && g >= g_acpi.gpe1_base && g < g_acpi.gpe1_base + n1) {
        uint32_t r = (g - g_acpi.gpe1_base) / 8u;
        *sts = (uint16_t)(g_acpi.gpe1_blk + r); *en = (uint16_t)(g_acpi.gpe1_blk + g_acpi.gpe1_len / 2u + r);
        return true;
    }
    return false;
}

static void gpe_enable(uint32_t g, bool on) {
    uint16_t sts, en;
    if (!gpe_ports(g, &sts, &en)) return;
    uint8_t bit = (uint8_t)(1u << (g % 8u));
    __asm__ volatile("cli");
    uint8_t v = hal_inb(en);
    hal_outb(en, on ? (uint8_t)(v | bit) : (uint8_t)(v & ~bit));
    __asm__ volatile("sti");
}

/* Every GPE with an _Lxx (level) or _Exx (edge) method under \_GPE is enabled, except the wake-only ones. */
static void acpi_gpe_setup(void) {
    aml_node *gpe = aml_lookup(aml_root(), "\\_GPE");
    char list[160];
    int pos = snprintf(list, sizeof list, "[ACPI] GPEs enabled:");
    uint32_t on = 0, wake = 0;
    for (uint32_t g = 0; gpe && g < 256; g++) {
        char name[5];
        uint16_t sts, en;
        if (!gpe_ports(g, &sts, &en)) continue;
        aml_node *m = NULL;
        bool edge = false;
        snprintf(name, sizeof name, "_L%02X", (unsigned)g);
        m = aml_lookup(gpe, name);
        if (!m) { snprintf(name, sizeof name, "_E%02X", (unsigned)g); m = aml_lookup(gpe, name); edge = m != NULL; }
        if (!m || aml_node_type(m) != AML_METHOD) continue;
        if (g_gpe_wake[g / 8] & (1u << (g % 8))) { wake++; continue; }
        g_gpe_method[g] = m;
        g_gpe_edge[g] = edge;
        hal_outb(sts, (uint8_t)(1u << (g % 8u)));                         /* stale status first */
        gpe_enable(g, true);
        on++;
        if (pos > 0 && pos + 6 < (int)sizeof list) pos += snprintf(list + pos, sizeof list - (size_t)pos, " %s", name);
    }
    if (pos > 0 && pos + 40 < (int)sizeof list) snprintf(list + pos, sizeof list - (size_t)pos, " (%u; %u wake-only left off)\n", (unsigned)on, (unsigned)wake);
    acpi_log(list);
    g_aml_ready = true;
}

static bool hid_is(aml_node *n, uint32_t eisa, const char *str) {
    aml_begin();
    aml_obj *h = aml_eval_child(n, "_HID");
    if (aml_type(h) == AML_INTEGER) return aml_int(h) == eisa;
    if (aml_type(h) == AML_STRING) return !strcmp((const char *)aml_bytes(h), str);
    return false;
}

void acpi_poll_events(void) {
    if (!g_aml_ready) return;
    for (uint32_t g = 0; g < 256; g++) {
        if (!(g_gpe_pend[g / 8] & (1u << (g % 8)))) continue;
        __asm__ volatile("cli");
        g_gpe_pend[g / 8] &= (uint8_t)~(1u << (g % 8));
        __asm__ volatile("sti");
        uint16_t sts, en;
        if (!g_gpe_method[g] || !gpe_ports(g, &sts, &en)) continue;
        uint8_t bit = (uint8_t)(1u << (g % 8u));
        if (g_gpe_edge[g]) hal_outb(sts, bit);                           /* edge: acknowledge, then handle */
        aml_begin();
        aml_eval(g_gpe_method[g], NULL, 0);
        if (!g_gpe_edge[g]) hal_outb(sts, bit);                          /* level: handle, then acknowledge */
        uint32_t now = hal_get_irq0_ticks();
        if (now - g_gpe_window[g] > 1000u) { g_gpe_window[g] = now; g_gpe_count[g] = 0; }
        if (++g_gpe_count[g] > 50u) {                                    /* a source nobody is quieting: leave it off */
            char line[80];
            snprintf(line, sizeof line, "[ACPI] GPE %02X fires continuously: disabled\n", (unsigned)g);
            acpi_log(line);
            g_gpe_method[g] = NULL;
            continue;
        }
        gpe_enable(g, true);
    }
    for (uint32_t i = 0; i < g_nq_n; i++) {
        aml_node *n = g_nq[i].n;
        uint64_t v = g_nq[i].v;
        if (v == 0x80 && hid_is(n, 0x0C0CD041u, "PNP0C0C")) { g_power_button = true; continue; }   /* control-method power button */
        static uint32_t logged;
        if (logged++ < 16) {
            char path[64], line[112];
            aml_node_path(n, path, sizeof path);
            snprintf(line, sizeof line, "[ACPI] Notify(%s, 0x%02llx): no handler yet\n", path, (unsigned long long)v);
            acpi_log(line);
        }
    }
    g_nq_n = 0;
    aml_begin();
}

bool acpi_aml_init(void) {
    char line[160];
    if (!g_acpi.present || !g_acpi.dsdt) { acpi_log("[ACPI] AML: no DSDT\n"); return false; }
    const uint8_t *dsdt = acpi_table(g_acpi.dsdt);
    if (!dsdt || memcmp(dsdt, "DSDT", 4)) { acpi_log("[ACPI] AML: DSDT missing or bad checksum\n"); return false; }
    g_aml_tables[0] = dsdt;
    if (!aml_load(g_aml_tables, 1 + g_aml_count, dsdt[8] >= 2)) return false;
    snprintf(line, sizeof line, "[ACPI] AML: DSDT + %u SSDT(s) loaded, %u namespace objects, %u-bit integers\n",
             (unsigned)g_aml_count, (unsigned)count_nodes(aml_root(), 0), dsdt[8] >= 2 ? 64u : 32u);
    acpi_log(line);

    if (ioapic_active()) {                                                    /* tell the firmware which interrupt model is in use */
        aml_begin();
        aml_obj *one[1] = { aml_make_int(1) };
        aml_node *pic = aml_lookup(aml_root(), "\\_PIC");
        if (pic) aml_eval(pic, one, 1);
    }
    aml_node *ini = aml_lookup(aml_root(), "\\_SB_._INI");
    if (ini) { aml_begin(); aml_eval(ini, NULL, 0); }

    char s3[40], s5[40];
    sleep_state("\\_S3_", s3, sizeof s3);
    sleep_state("\\_S5_", s5, sizeof s5);
    snprintf(line, sizeof line, "[ACPI] sleep states: %s, %s\n", s3, s5);
    acpi_log(line);

    acpi_devices_init();
    prt_build(aml_root(), 0);
    snprintf(line, sizeof line, "[ACPI] PCI interrupt routing: %u _PRT entries, %u bridge(s)\n", (unsigned)g_prt_n, (unsigned)g_br_n);
    acpi_log(line);
    for (uint32_t i = 0; i < g_prt_n && i < 16; i++) {
        snprintf(line, sizeof line, "[ACPI] _PRT %02x:%02x INT%c -> GSI %u (%s, %s)\n", g_prt[i].bus, g_prt[i].dev, 'A' + g_prt[i].pin,
                 (unsigned)g_prt[i].gsi, g_prt[i].level ? "level" : "edge", g_prt[i].low ? "low" : "high");
        acpi_log(line);
    }
    acpi_gpe_setup();
    aml_begin();
    return true;
}
