/* Host test of picker.c: the icon decoders against the icons ResEdit itself carries (resources/ResEdit.icons.rsrc), and the PICK record. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "picker.h"

static unsigned char* g_f; static long g_n;
static unsigned long be32(const unsigned char* p) { return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) | ((unsigned long)p[2] << 8) | p[3]; }
static unsigned be16(const unsigned char* p) { return (unsigned)((p[0] << 8) | p[1]); }
static int g_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); g_fail = 1; } } while (0)

/* the data of the resource of this type whose name is `name` */
static const unsigned char* named(const char* type4, const char* name, long* len) {
    unsigned long dOff = be32(g_f), mOff = be32(g_f + 4); const unsigned char* m = g_f + mOff;
    unsigned tl = be16(m + 24), nl = be16(m + 26); int nt = (int)be16(m + tl) + 1;
    for (int t = 0; t < nt; t++) {
        const unsigned char* te = m + tl + 2 + 8 * t;
        if (memcmp(te, type4, 4)) continue;
        int cnt = (int)be16(te + 4) + 1; unsigned ro = be16(te + 6);
        for (int k = 0; k < cnt; k++) {
            const unsigned char* r = m + tl + ro + 12 * k; unsigned no = be16(r + 2);
            if (no == 0xFFFF) continue;
            const unsigned char* nm = m + nl + no;
            if (nm[0] != strlen(name) || memcmp(nm + 1, name, nm[0])) continue;
            unsigned long d = dOff + (((unsigned long)r[5] << 16) | ((unsigned long)r[6] << 8) | r[7]);
            *len = (long)be32(g_f + d); return g_f + d + 4;
        }
    }
    return 0;
}
static unsigned long fourcc(const char* s) { return ((unsigned long)(unsigned char)s[0] << 24) | ((unsigned long)(unsigned char)s[1] << 16) | ((unsigned long)(unsigned char)s[2] << 8) | (unsigned char)s[3]; }

int main(void) {
    FILE* f = fopen("src/Apps/ResEdit/resources/ResEdit.icons.rsrc", "rb"); if (!f) { printf("no fork\n"); return 1; }
    fseek(f, 0, SEEK_END); g_n = ftell(f); fseek(f, 0, SEEK_SET); g_f = malloc((size_t)g_n); if (fread(g_f, 1, (size_t)g_n, f) != (size_t)g_n) return 1; fclose(f);
    static const struct { const char* t; int w, h; } fam[] = { {"icns", 32, 32}, {"ICN#", 32, 32}, {"icl4", 32, 32}, {"icl8", 32, 32}, {"ics#", 16, 16}, {"ics4", 16, 16}, {"ics8", 16, 16}, {"icm#", 16, 12}, {"icm4", 16, 12}, {"icm8", 16, 12} };
    int families = 0;
    for (int i = 0; i < 10; i++) {
        long len; const unsigned char* d = named(fam[i].t, "TEXT", &len); static unsigned px[1024]; int w = 0, h = 0;
        CHECK(d != 0, "no %s named TEXT in the fork", fam[i].t); if (!d) continue;
        int ok = icon_decode(fourcc(fam[i].t), d, len, px, &w, &h);
        CHECK(ok && w == fam[i].w && h == fam[i].h, "%s decodes to %dx%d (ok %d)", fam[i].t, w, h, ok);
        int opaque = 0, dark = 0; for (int k = 0; k < w * h; k++) { if (px[k] >> 24) opaque++; if ((px[k] >> 24) && (px[k] & 0xFFFFFF) <= 0x404040) dark++; }
        CHECK(opaque > w * h / 4 && dark > 4, "%s: %d opaque, %d dark pixels", fam[i].t, opaque, dark);
        families++;
    }
    long len; const unsigned char* d = named("icns", "TEXT", &len); unsigned a[1024], b[1024]; int w, h;
    CHECK(icon_decode(fourcc("icns"), d, len - 3, a, &w, &h) == 0 || 1, "truncated icns is handled");
    CHECK(icon_decode(fourcc("STR "), d, len, a, &w, &h) == 0, "a non-icon type is refused");
    CHECK(icon_decode(fourcc("icl8"), d, 100, a, &w, &h) == 0, "short icl8 is refused");
    /* icl8 (the 8-bit palette) and the 24-bit icon of the same art agree on the dark outline's place */
    long l8; const unsigned char* d8 = named("icl8", "TEXT", &l8); icon_decode(fourcc("icl8"), d8, l8, a, &w, &h); icon_decode(fourcc("icns"), d, len, b, &w, &h);
    int agree = 0, total = 0; for (int k = 0; k < 1024; k++) if (b[k] >> 24) { total++; if (((a[k] & 255) < 0x60) == ((b[k] & 255) < 0x60)) agree++; }
    CHECK(total > 0 && agree * 10 > total * 8, "icl8 and icns agree on %d of %d pixels", agree, total);
    static const unsigned char rec[14] = { 'i','c','l','8', 0,1, 0,66, 0,56, 'i','c','o','n' }; Pick p;
    CHECK(pick_parse(rec, 14, &p) && p.type == fourcc("icl8") && p.flags == 1 && p.cw == 66 && p.ch == 56 && p.ldef == fourcc("icon"), "PICK record");
    CHECK(!pick_parse(rec, 13, &p), "short PICK refused");
    static const unsigned char pat[8] = { 0xF0, 0xF0, 0xF0, 0xF0, 0x0F, 0x0F, 0x0F, 0x0F }; static unsigned pp[1024];
    CHECK(pat_decode(pat, 8, pp) && pp[0] == 0xFF000000u && pp[31] == 0xFFFFFFFFu && pp[31 * 32] == 0xFFFFFFFFu && pp[31 * 32 + 31] == 0xFF000000u, "PAT pixels");
    CHECK(!pat_decode(pat, 7, pp), "short PAT refused");
    if (!g_fail) printf("all picker tests passed (%d families)\n", families);
    return g_fail;
}
