/* OutlineFont.c - free TrueType fonts for the classic font IDs, via stb_truetype
 * (public domain / MIT). See OutlineFont.h. */
#include "FontManager/OutlineFont.h"
#include <stddef.h>
#include <string.h>

/* ---- what stb_truetype needs, without a C library ---- */
extern double sqrt(double x);
extern double cos(double x);
extern double atan2(double y, double x);
static double of_floor(double x) { long long i = (long long)x; return (double)(i > x ? i - 1 : i); }
static double of_ceil(double x)  { long long i = (long long)x; return (double)(i < x ? i + 1 : i); }
static double of_fabs(double x)  { return x < 0 ? -x : x; }
static double of_fmod(double x, double y) { return x - y * (double)(long long)(x / y); }
static double of_acos(double x)  { return atan2(sqrt(1.0 - x * x), x); }
static double of_cbrtpow(double x, double y) {   /* only the cubic solver asks, for y = 1/3 */
    (void)y; if (x == 0) return 0;
    double r = x > 1 ? x / 3 : 1;
    for (int i = 0; i < 30; i++) r = (2 * r + x / (r * r)) / 3;
    return r;
}

/* stb's allocations all live in one arena that is reset before each glyph is rendered. */
#define OF_ARENA_SIZE (384 * 1024)
static uint8_t g_arena[OF_ARENA_SIZE] __attribute__((aligned(16)));
static size_t g_arenaUsed;
static void* of_alloc(size_t n) {
    n = (n + 15) & ~(size_t)15;
    if (g_arenaUsed + n > OF_ARENA_SIZE) return NULL;
    void* p = g_arena + g_arenaUsed; g_arenaUsed += n; return p;
}

#define STBTT_ifloor(x)   ((int)of_floor(x))
#define STBTT_iceil(x)    ((int)of_ceil(x))
#define STBTT_sqrt(x)     sqrt(x)
#define STBTT_pow(x,y)    of_cbrtpow(x,y)
#define STBTT_fmod(x,y)   of_fmod(x,y)
#define STBTT_cos(x)      cos(x)
#define STBTT_acos(x)     of_acos(x)
#define STBTT_fabs(x)     of_fabs(x)
#define STBTT_malloc(x,u) ((void)(u), of_alloc(x))
#define STBTT_free(x,u)   ((void)(u), (void)(x))
#define STBTT_assert(x)   ((void)(x))
#define STBTT_strlen(x)   strlen(x)
#define STBTT_memcpy      memcpy
#define STBTT_memset      memset
#define STB_TRUETYPE_IMPLEMENTATION
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#include "FontManager/stb_truetype.h"
#pragma GCC diagnostic pop

#include "FontManager/UnicodeFont.h"
#include "FontManager/OutlineFontTable.inc"

#define kOFCount ((short)(sizeof(kOFTable) / sizeof(kOFTable[0])))
#define OF_MAX_SHEAR 24

static stbtt_fontinfo g_info[kOFCount][4];
static unsigned char g_infoReady[kOFCount][4];

/* The current selection */
static const OFEntry* g_sel;
static int g_selStyle;          /* which file: 0..3 */
static int g_synthBold, g_synthItalic;
static float g_scale;
static short g_size;
static stbtt_fontinfo* g_fi;
static short g_ascent, g_descent, g_leading;

short OF_FamilyCount(void) { return kOFCount; }
const OutlineFamilyInfo* OF_FamilyAt(short i) {
    static OutlineFamilyInfo info;
    if (i < 0 || i >= kOFCount) return NULL;
    info.id = kOFTable[i].id; info.name = kOFTable[i].name;
    return &info;
}

static int of_find(short id) {
    for (short i = 0; i < kOFCount; i++) if (kOFTable[i].id == id) return i;
    return -1;
}

int OF_IsOutlineFont(short id) { return of_find(id) >= 0; }

unsigned OF_StyleMask(short id) {
    int i = of_find(id);
    unsigned m = 0;
    if (i < 0) return 0;
    for (int s = 0; s < 4; s++) if (kOFTable[i].style[s]) m |= 1u << s;
    return m;
}

int OF_Select(short fontID, short size, short face) {
    int idx = of_find(fontID);
    if (idx < 0) return 0;
    if (size < 4) size = 4;
    if (size > 200) size = 200;
    const OFEntry* e = &kOFTable[idx];
    int wantBold = (face & 1) != 0, wantItalic = (face & 2) != 0;
    int style = (wantBold ? 1 : 0) | (wantItalic ? 2 : 0);
    int synthB = 0, synthI = 0;
    if (!e->style[style]) {            /* fall back toward the regular file, synthesizing the rest */
        int bold = (style & 1) && e->style[(style & 2) | 1];
        style = bold ? ((style & 2) | 1) : (style & 2);
        if (!e->style[style]) style = 0;
        synthB = wantBold && !(style & 1);
        synthI = wantItalic && !(style & 2);
    }
    if (!g_infoReady[idx][style]) {
        if (!stbtt_InitFont(&g_info[idx][style], e->style[style], 0)) return 0;
        g_infoReady[idx][style] = 1;
    }
    g_sel = e; g_selStyle = style; g_synthBold = synthB; g_synthItalic = synthI;
    g_fi = &g_info[idx][style]; g_size = size;
    g_scale = stbtt_ScaleForMappingEmToPixels(g_fi, (float)size);
    int a, d, l; stbtt_GetFontVMetrics(g_fi, &a, &d, &l);
    g_ascent = (short)(a * g_scale + 0.5f);
    g_descent = (short)(-d * g_scale + 0.5f);
    g_leading = (short)(l * g_scale + 0.5f);
    return 1;
}

void OF_Metrics(short* ascent, short* descent, short* leading, short* widMax) {
    if (ascent) *ascent = g_ascent;
    if (descent) *descent = g_descent;
    if (leading) *leading = g_leading;
    if (widMax) *widMax = g_size;
}

static int of_glyph(uint32_t cp) {
    return cp <= 0xFFFF ? stbtt_FindGlyphIndex(g_fi, (int)cp) : 0;
}

short OF_Advance(uint32_t cp) {
    if (!g_fi) return 0;
    int gi = of_glyph(cp);
    if (!gi) return 0;
    int adv, lsb;
    stbtt_GetGlyphHMetrics(g_fi, gi, &adv, &lsb);
    short w = (short)(adv * g_scale + 0.5f);
    if (g_synthBold) w++;
    return w;
}

int OF_SynthBold(void) { return g_synthBold; }

int OF_Render(uint32_t cp, const uint8_t** cov, int* w, int* h, int* dx, int* dy) {
    if (!g_fi) return 0;
    int gi = of_glyph(cp);
    if (!gi) return 0;
    int x0, y0, x1, y1;
    stbtt_GetGlyphBitmapBox(g_fi, gi, g_scale, g_scale, &x0, &y0, &x1, &y1);
    int gw = x1 - x0, gh = y1 - y0;
    if (gw <= 0 || gh <= 0) { *cov = NULL; *w = *h = *dx = *dy = 0; return 1; }   /* blank glyph */
    int shear = g_synthItalic ? (-y0 + 4) / 5 : 0;      /* max lean in pixels, 1 per 5 rows */
    if (shear > OF_MAX_SHEAR) shear = OF_MAX_SHEAR;
    int ow = gw + shear;
    g_arenaUsed = 0;
    uint8_t* src = of_alloc((size_t)gw * gh);
    uint8_t* out = g_synthItalic ? of_alloc((size_t)ow * gh) : src;
    if (!src || !out) return 0;
    memset(src, 0, (size_t)gw * gh);
    stbtt_MakeGlyphBitmap(g_fi, src, gw, gh, gw, g_scale, g_scale, gi);
    if (g_synthItalic) {
        memset(out, 0, (size_t)ow * gh);
        for (int r = 0; r < gh; r++) {
            int above = -(y0 + r);                      /* rows above the baseline */
            int sh = above > 0 ? (above / 5) : 0;       /* lean grows with height */
            if (sh > shear) sh = shear;
            memcpy(out + (size_t)r * ow + sh, src + (size_t)r * gw, (size_t)gw);
        }
    }
    *cov = out; *w = g_synthItalic ? ow : gw; *h = gh; *dx = x0; *dy = y0;
    return 1;
}
