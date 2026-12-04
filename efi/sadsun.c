/* sadsun.c - the Sad Sun, a routine that lives in the loader and stays resident (see
 * include/LoaderServices.h). Included into bootx86_64.c after the loader's framebuffer state (g_fb).
 *
 * What the machine shows when it cannot continue - a loader failure or a kernel fault: a black screen,
 * a sad sun, and two rows of eight hex digits (row one the failure code, row two a detail such as the
 * faulting address), the way the Sad Mac's codes came from the ROM's own trap handler.
 *
 * It uses nothing that could be the thing that broke: no firmware, no kernel, no heap. It writes
 * pixels straight to the framebuffer from a built-in bitmap and a 5x7 hex font, plays the death chime
 * over the PC speaker, and never returns. */
#include "sadsun.h"           /* kSadSun[32]: the 32x32 1-bit sad sun */

/* 5x7 glyphs for 0-9 A-F; bit 4 of each row is the leftmost pixel. */
static const uint8_t kHex5x7[16][7] = {
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E},
    {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}, {0x1E,0x01,0x01,0x0E,0x01,0x01,0x1E},
    {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, {0x1F,0x01,0x02,0x04,0x08,0x08,0x08},
    {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C},
    {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E},
    {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C},
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10},
};

static void ss_block(int x, int y, int s, uint32_t colour) {
    for (int dy = 0; dy < s; dy++) {
        int py = y + dy;
        if (py < 0 || py >= (int)g_fb.h) continue;
        uint32_t *row = (uint32_t *)(g_fb.addr + (uint64_t)(uint32_t)py * g_fb.pitch);
        for (int dx = 0; dx < s; dx++) {
            int px = x + dx;
            if (px >= 0 && px < (int)g_fb.w) row[px] = colour;
        }
    }
}

static void ss_hex32(uint32_t value, int centreX, int y, int s, uint32_t colour) {
    const int advance = 6 * s;                       /* 5 pixels + 1 gap */
    int x = centreX - (8 * advance - s) / 2;
    for (int d = 0; d < 8; d++) {
        const uint8_t *glyph = kHex5x7[(value >> (28 - 4 * d)) & 0xF];
        for (int r = 0; r < 7; r++)
            for (int c = 0; c < 5; c++)
                if (glyph[r] & (0x10 >> c)) ss_block(x + c * s, y + r * s, s, colour);
        x += advance;
    }
}

/* ---- The death chime: "Taps" over the PC speaker --------------------------
 * Programmed straight into the timer chip (channel 2 -> speaker, port 0x61), timed by the TSC after
 * calibrating it against that same chip - no interrupts, no sound driver.
 *
 * Taps is built only from C, E and G (G in a lower and a higher octave). THE NOTE ORDER AND RHYTHM
 * BELOW ARE UNVERIFIED: written from memory, then not confirmed against a score or recording. Check
 * kTaps against the real thing. Durations are in sixteenths of a beat step; kStepMs lasts one. */
static inline uint64_t ss_rdtsc(void) { uint32_t lo, hi; __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi)); return ((uint64_t)hi << 32) | lo; }

#define NOTE_G3 196
#define NOTE_C4 262
#define NOTE_E4 330
#define NOTE_G4 392
typedef struct { uint16_t hz; uint8_t sixteenths; } TapsNote;
static const TapsNote kTaps[] = {
    /* day is done      */ {NOTE_G3, 3}, {NOTE_G3, 1}, {NOTE_C4, 12},
    /* gone the sun     */ {NOTE_G3, 3}, {NOTE_G3, 1}, {NOTE_C4, 12},
    /* from the lake    */ {NOTE_G3, 3}, {NOTE_C4, 1}, {NOTE_E4, 12},
    /* from the hills   */ {NOTE_G3, 3}, {NOTE_C4, 1}, {NOTE_E4, 12},
    /* from the sky     */ {NOTE_G3, 3}, {NOTE_C4, 1}, {NOTE_E4, 12},
    /* all is well      */ {NOTE_E4, 3}, {NOTE_E4, 1}, {NOTE_G4, 12},
    /* safely rest      */ {NOTE_E4, 3}, {NOTE_C4, 1}, {NOTE_E4, 12},
    /* God is nigh      */ {NOTE_G3, 3}, {NOTE_C4, 1}, {NOTE_C4, 24},
};
#define kStepMs 120      /* one sixteenth: unhurried, ~16 s for the whole call */

static uint64_t g_tscPerMs;

/* Count TSC ticks across a 10 ms one-shot of PIT channel 2 (bounded by cycles, so a silent chip cannot hang). */
static void ss_calibrate(void) {
    outb(0x61, (uint8_t)(inb(0x61) & 0xFC));            /* gate low, speaker off */
    outb(0x43, 0xB0);                                   /* ch2, lo/hi, mode 0, binary */
    outb(0x42, 11932 & 0xFF);                           /* 1193182 Hz / 100 = 10 ms */
    outb(0x42, 11932 >> 8);
    uint64_t t0 = ss_rdtsc();
    outb(0x61, (uint8_t)((inb(0x61) & 0xFC) | 1));      /* gate high: count */
    while (!(inb(0x61) & 0x20)) { if (ss_rdtsc() - t0 > 600000000ULL) break; }
    uint64_t t1 = ss_rdtsc();
    g_tscPerMs = (t1 - t0) / 10;
    if (g_tscPerMs < 100000 || g_tscPerMs > 10000000) g_tscPerMs = 2000000;   /* implausible: assume 2 GHz */
}
static void ss_wait_ms(uint32_t ms) { uint64_t end = ss_rdtsc() + g_tscPerMs * ms; while (ss_rdtsc() < end) __asm__ volatile("pause"); }
static void ss_tone(uint32_t hz) {
    uint32_t div = 1193182u / hz;
    outb(0x43, 0xB6);                                   /* ch2, lo/hi, mode 3 (square), binary */
    outb(0x42, (uint8_t)(div & 0xFF)); outb(0x42, (uint8_t)(div >> 8));
    outb(0x61, (uint8_t)(inb(0x61) | 3));               /* gate + speaker on */
}
static void ss_silence(void) { outb(0x61, (uint8_t)(inb(0x61) & 0xFC)); }
static void ss_taps(void) {
    ss_calibrate();
    for (unsigned i = 0; i < sizeof kTaps / sizeof kTaps[0]; i++) {
        uint32_t ms = (uint32_t)kTaps[i].sixteenths * kStepMs, gap = ms > 400 ? 60 : 15;   /* a breath between notes */
        ss_tone(kTaps[i].hz); ss_wait_ms(ms - gap); ss_silence(); ss_wait_ms(gap);
    }
    ss_silence();
}

__attribute__((ms_abi, noreturn)) static void sad_sun(uint32_t code1, uint32_t code2) {
    __asm__ volatile("cli");
    static const char hex[] = "0123456789ABCDEF";
    char line[19];
    for (int i = 0; i < 8; i++) line[i] = hex[(code1 >> (28 - 4 * i)) & 0xF];
    line[8] = ' ';
    for (int i = 0; i < 8; i++) line[9 + i] = hex[(code2 >> (28 - 4 * i)) & 0xF];
    line[17] = '\n'; line[18] = '\0';
    say("\nSAD SUN: "); say(line);

    if (g_fb.ok) {
        int s = (int)(g_fb.w / 512);                    /* the classic screen was drawn for 512 across */
        if (s < 1) s = 1;
        splash_field(1);                                /* black */
        const int iconH = 32 * s, gap = 8 * s, textH = 7 * s, rowGap = 5 * s;
        const int total = iconH + gap + textH + rowGap + textH;
        const int top = ((int)g_fb.h - total) / 2, cx = (int)g_fb.w / 2;
        uint32_t white = fb_pack(255, 255, 255);
        for (int r = 0; r < 32; r++)
            for (int c = 0; c < 32; c++)
                if (kSadSun[r] & (0x80000000u >> c)) ss_block(cx - 16 * s + c * s, top + r * s, s, white);
        ss_hex32(code1, cx, top + iconH + gap, s, white);
        ss_hex32(code2, cx, top + iconH + gap + textH + rowGap, s, white);
    }
    ss_taps();
    say("SAD SUN: chime done\n");
    for (;;) __asm__ volatile("hlt");
}

/* The routines the kernel may call after the handoff. */
static LoaderServices g_services = { LOADER_SERVICES_MAGIC, 2, sizeof(LoaderServices), 0, sad_sun, lz_pict_start, 0, 0 };
