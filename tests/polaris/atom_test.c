/* atom_test.c - runs the ATOM interpreter (src/Platform/x86_64/atom.c) on the host against a real Polaris video BIOS.
 *
 *   make -C tests/polaris test ROM=/path/to/polaris.rom
 *
 * No card here: registers are a plain array that remembers what was written, and a register read over and over (a table waiting for a
 * status bit) starts answering all-ones and zero in turn, so both kinds of wait end. Each display table the Polaris driver calls is run
 * with the parameters the driver gives it, and must finish without an interpreter error. The timing table's writes are then checked
 * against the mode it was given: that proves the operand decoding (alignments, register blocks, parameter space) on the real code. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/Platform/x86_64/atom.h"

#define NREGS 0x10000
static uint32_t g_reg[NREGS];
static uint32_t g_lastRead = 0xFFFFFFFF, g_repeat;
static int g_writes, g_trace;
static struct { uint32_t reg, val; } g_log[4096];
static int g_nlog;

static uint32_t rd(void* ctx, uint32_t r) {
    (void)ctx;
    if (r >= NREGS) return 0;
    if (r == g_lastRead) g_repeat++; else { g_lastRead = r; g_repeat = 0; }
    if (g_repeat > 8) return (g_repeat & 1) ? 0xFFFFFFFFu : 0;           /* a wait loop: let it see both answers */
    return g_reg[r];
}
static void wr(void* ctx, uint32_t r, uint32_t v) {
    (void)ctx;
    g_writes++;
    if (g_trace) printf("      w %04x <- %08x\n", r, v);
    if (g_nlog < 4096) { g_log[g_nlog].reg = r; g_log[g_nlog].val = v; g_nlog++; }
    if (r < NREGS) g_reg[r] = v;
    g_lastRead = 0xFFFFFFFF;
}
static void delay(void* ctx, uint32_t us) { (void)ctx; (void)us; }

static uint32_t last_write(uint32_t reg, int* found) {
    for (int i = g_nlog - 1; i >= 0; i--) if (g_log[i].reg == reg) { *found = 1; return g_log[i].val; }
    *found = 0; return 0;
}

static int failures;
static void run(AtomBios* a, const char* name, int index, void* p, uint32_t n) {
    g_nlog = 0; g_writes = 0;
    uint8_t fr = 0, cr = 0;
    if (!Atom_CmdRevision(a, index, &fr, &cr)) { printf("SKIP %-34s (not in this BIOS)\n", name); return; }
    int ok = Atom_Execute(a, index, p, n);
    printf("%s %-34s rev %u.%u  %5u ops, %3d register writes%s%s\n", ok ? "ok  " : "FAIL", name, fr, cr, (unsigned)a->ops, g_writes,
           ok ? "" : ": ", ok ? "" : a->error);
    if (!ok) failures++;
}

static void put16(uint8_t* p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t* p, uint32_t v) { put16(p, v & 0xFFFF); put16(p + 2, v >> 16); }

int main(int argc, char** argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s polaris.rom [-t]\n", argv[0]); return 2; }
    g_trace = argc > 2 && !strcmp(argv[2], "-t");
    FILE* f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 2; }
    static uint8_t rom[1 << 20];
    size_t len = fread(rom, 1, sizeof rom, f);
    fclose(f);
    static uint32_t scratch[20 * 1024 / 4];
    AtomCard card = { rd, wr, delay, NULL };
    AtomBios a;
    if (!Atom_Init(&a, rom, (uint32_t)len, card, scratch, sizeof scratch)) { printf("FAIL not an ATOM BIOS\n"); return 1; }
    printf("ATOM BIOS: %zu bytes, command tables at 0x%04x, data tables at 0x%04x\n", len, a.cmdTables, a.dataTables);
    for (uint32_t r = 0; r < NREGS; r++) g_reg[r] = 0;

    /* 1920x1080 at 60 Hz (CEA 16): 148.5 MHz, h 1920 88 44 148 (total 2200), v 1080 4 5 36 (total 1125), on CRTC 0 */
    uint8_t p[64];
    memset(p, 0, sizeof p);
    put16(p + 0, 1920); put16(p + 2, 280); put16(p + 4, 1080); put16(p + 6, 45);
    put16(p + 8, 88); put16(p + 10, 44); put16(p + 12, 4); put16(p + 14, 5);
    p[16] = 0; p[18] = 0; p[19] = 0; p[20] = 0;                                     /* misc (positive syncs), borders, CRTC 0 */
    run(&a, "SetCRTC_UsingDTDTiming 1080p CRTC0", kAtomSetCRTC_UsingDTDTiming, p, 24);
    {   /* the CRTC block: H_TOTAL 0x1b80, H_BLANK_START_END 0x1b81, H_SYNC_A 0x1b82, V_TOTAL 0x1b87, V_BLANK 0x1b8d, V_SYNC_A 0x1b8e */
        static const struct { uint32_t reg; uint32_t want; const char* what; } chk[] = {
            { 0x1b80, 2199, "H_TOTAL = 2200 - 1" },
            { 0x1b87, 1124, "V_TOTAL = 1125 - 1" },
        };
        for (unsigned i = 0; i < sizeof chk / sizeof chk[0]; i++) {
            int found; uint32_t v = last_write(chk[i].reg, &found);
            int good = found && (v & 0x3FFF) == chk[i].want;
            printf("%s   %-30s reg %04x = %u%s\n", good ? "ok  " : "FAIL", chk[i].what, chk[i].reg, (unsigned)(v & 0x3FFF), found ? "" : " (not written)");
            if (!good) failures++;
        }
        int found; uint32_t hb = last_write(0x1b81, &found);
        unsigned bs = hb & 0x3FFF, be = (hb >> 16) & 0x3FFF;
        int good = found && bs - be == 1920;
        printf("%s   %-30s start %u end %u (active %u)\n", good ? "ok  " : "FAIL", "H_BLANK: active 1920", bs, be, bs - be);
        if (!good) failures++;
        uint32_t vb = last_write(0x1b8d, &found);
        bs = vb & 0x3FFF; be = (vb >> 16) & 0x3FFF;
        good = found && bs - be == 1080;
        printf("%s   %-30s start %u end %u (active %u)\n", good ? "ok  " : "FAIL", "V_BLANK: active 1080", bs, be, bs - be);
        if (!good) failures++;
    }
    memset(p, 0, sizeof p); p[0] = 1;  /* CRTC 1 */
    put16(p + 0, 2560); put16(p + 2, 160); put16(p + 4, 1440); put16(p + 6, 41);
    put16(p + 8, 48); put16(p + 10, 32); put16(p + 12, 3); put16(p + 14, 5); p[20] = 1;
    run(&a, "SetCRTC_UsingDTDTiming 1440p CRTC1", kAtomSetCRTC_UsingDTDTiming, p, 24);
    {   int found; uint32_t v = last_write(0x1d80, &found);
        int good = found && (v & 0x3FFF) == 2719;
        printf("%s   %-30s reg 1d80 = %u\n", good ? "ok  " : "FAIL", "CRTC1 H_TOTAL = 2720 - 1", (unsigned)(v & 0x3FFF));
        if (!good) failures++; }

    memset(p, 0, sizeof p); put32(p, 1485000); p[4] = 22; p[5] = 0x1E; p[6] = 3; p[8] = 0;   /* 148.5 MHz in 100 Hz, COMBOPHY PLL2? no: PLL0+2 */
    p[4] = 20;                                                          /* ucPpll: COMBOPHY PLL0 */
    run(&a, "SetPixelClock v7 HDMI 148.5 MHz", kAtomSetPixelClock, p, 16);
    memset(p, 0, sizeof p); put32(p, 1485000); p[4] = 11; p[5] = 0x1E; p[6] = 0; p[8] = 0;    /* DP: ucPpll = DP DTO */
    run(&a, "SetPixelClock v7 DP 148.5 MHz", kAtomSetPixelClock, p, 16);

    memset(p, 0, sizeof p); p[0] = 0; p[1] = 1;                         /* EnableCRTC 0 on */
    run(&a, "EnableCRTC", kAtomEnableCRTC, p, 4);
    memset(p, 0, sizeof p); p[0] = 0; p[1] = 1;
    run(&a, "BlankCRTC", kAtomBlankCRTC, p, 12);
    memset(p, 0, sizeof p); p[0] = 0; p[1] = 1;
    run(&a, "UpdateCRTC_DoubleBufferRegisters", kAtomUpdateCRTC_DoubleBufferRegisters, p, 4);
    memset(p, 0, sizeof p); p[0] = 0; p[1] = 0;
    run(&a, "EnableDispPowerGating", kAtomEnableDispPowerGating, p, 4);
    memset(p, 0, sizeof p); p[0] = 0; p[1] = 0;
    run(&a, "EnableScaler (off)", kAtomEnableScaler, p, 4);
    memset(p, 0, sizeof p); p[8] = 0;
    run(&a, "SetCRTC_OverScan", kAtomSetCRTC_OverScan, p, 12);
    memset(p, 0, sizeof p); p[0] = 0; p[1] = 0x03; p[2] = 3; p[3] = 2;     /* CRTC 0, DIG1, HDMI, 8 bpc */
    run(&a, "SelectCRTC_Source v3", kAtomSelectCRTC_Source, p, 4);

    /* DIGxEncoderControl v5: stream setup for DIG 0, HDMI, 4 lanes, 148.5 MHz (10 kHz units), 8 bpc */
    memset(p, 0, sizeof p); p[0] = 0; p[1] = 0x0F; p[2] = 3; p[3] = 4; put32(p + 4, 14850); p[8] = 2;
    run(&a, "DIGxEncoderControl v5 stream setup", kAtomDIGxEncoderControl, p, 16);
    memset(p, 0, sizeof p); p[0] = 0; p[1] = 0x10; p[2] = 0;
    run(&a, "DIGxEncoderControl v5 panel mode", kAtomDIGxEncoderControl, p, 16);
    memset(p, 0, sizeof p); p[0] = 0; p[1] = 0x0D;
    run(&a, "DIGxEncoderControl v5 DP video on", kAtomDIGxEncoderControl, p, 16);

    /* UNIPHYTransmitterControl v1.6: enable PHY A, HDMI, 4 lanes, symbol clock 148.5 MHz, HPD1, DIG0, HDMI-A connector */
    memset(p, 0, sizeof p); p[0] = 0; p[1] = 1; p[2] = 3; p[3] = 4; put32(p + 4, 14850); p[8] = 1; p[9] = 1; p[10] = 0x0C;
    run(&a, "UNIPHYTransmitterControl enable", kAtomUNIPHYTransmitterControl, p, 16);
    p[1] = 0;
    run(&a, "UNIPHYTransmitterControl disable", kAtomUNIPHYTransmitterControl, p, 16);
    memset(p, 0, sizeof p); p[0] = 0; p[1] = 11; p[2] = 0; p[3] = 4; put32(p + 4, 27000); p[8] = 1; p[9] = 1; p[10] = 0x13;
    run(&a, "UNIPHYTransmitterControl DP vs/emph", kAtomUNIPHYTransmitterControl, p, 16);

    /* AUX: a native read of 16 DPCD bytes from 0x000 on AUX channel 1 (the request staged in the scratch area, as the driver does) */
    memset(scratch, 0, sizeof scratch);
    { uint8_t* s = (uint8_t*)(scratch + 1); s[0] = 0; s[1] = 0; s[2] = 0x90; s[3] = 15 | (4 << 4); }
    memset(p, 0, sizeof p); put16(p + 0, 4); put16(p + 2, 20); p[4] = 1; p[5] = 0; p[7] = 0;
    run(&a, "ProcessAuxChannelTransaction v2", kAtomProcessAuxChannelTransaction, p, 8);
    /* I2C: read 1 byte from the EDID EEPROM (0x50) on line 0x90 */
    memset(p, 0, sizeof p); p[0] = 50; p[1] = 0; p[4] = 0; p[5] = 1; p[6] = 0x50 << 1; p[7] = 0x90;
    run(&a, "ProcessI2cChannelTransaction", kAtomProcessI2cChannelTransaction, p, 8);

    memset(p, 0, sizeof p); put32(p, 0); p[4] = 1; p[5] = 8;           /* SetDCEClock: DPREFCLK from the GCK DFS */
    run(&a, "SetDCEClock v2.1 DPREFCLK", kAtomSetDCEClock, p, 8);

    printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
