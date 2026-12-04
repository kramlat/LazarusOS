/* UnicodeFont.c - Unifont glyph lookup, Mac Roman and UTF-8 conversion. */
#include "FontManager/UnicodeFont.h"
#include <stddef.h>

/* Packed by scripts/gen_unifont.pl and embedded by unifont_blob.S. */
extern const uint8_t unifont_data[];

static const uint8_t* g_cp;      /* uint16 code points, sorted */
static const uint8_t* g_off;     /* uint32 offsets (bit 31 = wide) */
static const uint8_t* g_glyphs;
static uint32_t g_count;

static void uf_init(void) {
    if (g_cp) return;
    const uint8_t* d = unifont_data;
    g_count = (uint32_t)d[4] | (uint32_t)d[5] << 8 | (uint32_t)d[6] << 16 | (uint32_t)d[7] << 24;
    g_cp = d + 8;
    g_off = g_cp + 2 * g_count;
    g_glyphs = g_off + 4 * g_count;
}

const uint8_t* UF_FindGlyph(uint32_t cp, int* wide) {
    uf_init();
    if (cp > 0xFFFF) return NULL;
    uint32_t lo = 0, hi = g_count;
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2;
        uint32_t c = (uint32_t)g_cp[mid * 2] | (uint32_t)g_cp[mid * 2 + 1] << 8;
        if (c == cp) {
            const uint8_t* o = g_off + mid * 4;
            uint32_t off = (uint32_t)o[0] | (uint32_t)o[1] << 8 | (uint32_t)o[2] << 16 | (uint32_t)o[3] << 24;
            if (wide) *wide = (off >> 31) & 1;
            return g_glyphs + (off & 0x7FFFFFFF);
        }
        if (c < cp) lo = mid + 1; else hi = mid;
    }
    return NULL;
}

const uint8_t* UF_GlyphOrReplacement(uint32_t cp, int* wide) {
    const uint8_t* g = UF_FindGlyph(cp, wide);
    return g ? g : UF_FindGlyph(UF_REPLACEMENT, wide);
}

short UF_Advance(uint32_t cp) {
    if (cp == ' ') return 5;
    if (cp == 0xA0) return 5;
    int wide = 0;
    const uint8_t* g = UF_GlyphOrReplacement(cp, &wide);
    if (!g) return 8;
    if (wide) return 16;
    uint8_t ink = 0;
    for (int r = 0; r < UF_HEIGHT; r++) ink |= g[r];
    if (!ink) return 5;                     /* blank glyph (other spaces, controls) */
    int right = 7;                          /* rightmost inked column + 1 gap */
    while (right > 0 && !(ink & (0x80 >> right))) right--;
    short adv = (short)(right + 2);
    return adv < 4 ? 4 : adv;
}

static const uint16_t kMacRoman[128] = {
    0x00C4,0x00C5,0x00C7,0x00C9,0x00D1,0x00D6,0x00DC,0x00E1,0x00E0,0x00E2,0x00E4,0x00E3,0x00E5,0x00E7,0x00E9,0x00E8,
    0x00EA,0x00EB,0x00ED,0x00EC,0x00EE,0x00EF,0x00F1,0x00F3,0x00F2,0x00F4,0x00F6,0x00F5,0x00FA,0x00F9,0x00FB,0x00FC,
    0x2020,0x00B0,0x00A2,0x00A3,0x00A7,0x2022,0x00B6,0x00DF,0x00AE,0x00A9,0x2122,0x00B4,0x00A8,0x2260,0x00C6,0x00D8,
    0x221E,0x00B1,0x2264,0x2265,0x00A5,0x00B5,0x2202,0x2211,0x220F,0x03C0,0x222B,0x00AA,0x00BA,0x03A9,0x00E6,0x00F8,
    0x00BF,0x00A1,0x00AC,0x221A,0x0192,0x2248,0x2206,0x00AB,0x00BB,0x2026,0x00A0,0x00C0,0x00C3,0x00D5,0x0152,0x0153,
    0x2013,0x2014,0x201C,0x201D,0x2018,0x2019,0x00F7,0x25CA,0x00FF,0x0178,0x2044,0x20AC,0x2039,0x203A,0xFB01,0xFB02,
    0x2021,0x00B7,0x201A,0x201E,0x2030,0x00C2,0x00CA,0x00C1,0x00CB,0x00C8,0x00CD,0x00CE,0x00CF,0x00CC,0x00D3,0x00D4,
    0x263C,0x00D2,0x00DA,0x00DB,0x00D9,0x0131,0x02C6,0x02DC,0x00AF,0x02D8,0x02D9,0x02DA,0x00B8,0x02DD,0x02DB,0x02C7,
};   /* 0xF0 is the Apple logo; here it is the sun, U+263C */

uint32_t UF_MacRomanToUnicode(uint8_t ch) { return ch < 0x80 ? ch : kMacRoman[ch - 0x80]; }

int UF_DecodeUTF8(const char* s, int len, uint32_t* cp) {
    const uint8_t* p = (const uint8_t*)s;
    uint8_t c = p[0];
    int n; uint32_t v, min;
    if (c < 0x80) { *cp = c; return 1; }
    else if ((c & 0xE0) == 0xC0) { n = 2; v = c & 0x1F; min = 0x80; }
    else if ((c & 0xF0) == 0xE0) { n = 3; v = c & 0x0F; min = 0x800; }
    else if ((c & 0xF8) == 0xF0) { n = 4; v = c & 0x07; min = 0x10000; }
    else { *cp = UF_REPLACEMENT; return 1; }
    if (len < n) { *cp = UF_REPLACEMENT; return 1; }
    for (int i = 1; i < n; i++) {
        if ((p[i] & 0xC0) != 0x80) { *cp = UF_REPLACEMENT; return 1; }
        v = (v << 6) | (p[i] & 0x3F);
    }
    if (v < min || v > 0x10FFFF || (v >= 0xD800 && v < 0xE000)) { *cp = UF_REPLACEMENT; return 1; }
    *cp = v;
    return n;
}
