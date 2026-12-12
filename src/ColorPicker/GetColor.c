/* GetColor.c - the Color Picker's GetColor: a modal dialog that edits one colour.
 *
 *   Boolean GetColor(Point where, ConstStr255Param prompt, const RGBColor* inColor, RGBColor* outColor);
 *
 * A list of pickers on the left, the chosen picker on the right, the original and the new colour beside it, OK and Cancel. The
 * pickers are the classic set - HSL and HSV (a hue/saturation wheel and a slider), RGB, CMYK, HTML (hexadecimal and the 216 web
 * colours) and Crayon - and they all edit the same colour, so switching pickers keeps it. Numbers can be typed into any field;
 * Tab moves between them, Return is OK, Escape is Cancel. The dialog runs its own loop (like the menu tracker) and returns true
 * when the user confirms; outColor is only written on OK. */
#include <string.h>
#include "ColorPicker/GetColor.h"
#define _FILE_DEFINED
#include "SystemTypes.h"
#include "System71StdLib.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDrawConstants.h"
#include "FontManager/FontManager.h"
#include "WindowManager/WindowManager.h"
#include "EventManager/EventManager.h"
#include "Appearance/Appearance.h"
#include "DeskManager/DeskManagerCore.h"
#include "FontManager/FontManagerCore.h"
#include "Platform/x86_64/hal_boot.h"
#include "Platform/x86_64/ps2.h"
#include "main.h"
#include "DeskManager/DeskManager.h"
#include "EventManager/ModernInput.h"
#include "FontManager/UnicodeFont.h"
#include "PS2Controller.h"
#include "ProcessMgr/ProcessMgr.h"
#include "SystemInternal.h"
#include "TimeManager/TimeBase.h"
#include "stdio.h"

enum { W = 520, H = 300, PX = 140, kPickers = 6 };
enum { kHSL, kHSV, kRGB, kCMYK, kHTML, kCrayon };
static const char* const kPickerName[kPickers] = { "HSL", "HSV", "RGB", "CMYK", "HTML", "Crayon" };

/* the colour, in every model; a picker edits one and the others follow */
typedef struct { int r, g, b, h, sv, v, sl, l, c, m, y, k; } Col;
enum { F_R, F_G, F_B, F_H, F_SV, F_V, F_SL, F_L, F_C, F_M, F_Y, F_K, F_COUNT };
static const struct { int max, base; const char* label; } kField[F_COUNT] = {
    { 255, 10, "R" }, { 255, 10, "G" }, { 255, 10, "B" }, { 359, 10, "H" }, { 100, 10, "S" }, { 100, 10, "V" },
    { 100, 10, "S" }, { 100, 10, "L" }, { 100, 10, "C" }, { 100, 10, "M" }, { 100, 10, "Y" }, { 100, 10, "K" } };

static int iabs(int x) { return x < 0 ? -x : x; }
static int clampi(int x, int lo, int hi) { return x < lo ? lo : x > hi ? hi : x; }

static void rect(short l, short t, short r, short b, uint32_t argb) { Rect rc; SetRect(&rc, l, t, r, b); Appearance_PaintRectRGB(&rc, argb); }
static void box(short l, short t, short r, short b) { Rect rc; SetRect(&rc, l, t, r, b); ForeColor(blackColor); FrameRect(&rc); }
static void text(short x, short y, const char* s) { MoveTo(x, y); DrawTextUTF8(s, (short)strlen(s)); }
static uint32_t argb(int r, int g, int b) { return 0xFF000000u | (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b; }
static uint32_t col_argb(const Col* c) { return argb(c->r, c->g, c->b); }

/* ---- colour models (integer maths) ---- */
static void hsv_rgb(int h, int s, int v, int* r, int* g, int* b) {
    int v8 = v * 255 / 100, f = h % 60, p = v8 * (100 - s) / 100, q = v8 * (100 - s * f / 60) / 100, t = v8 * (100 - s * (60 - f) / 60) / 100;
    switch ((h / 60) % 6) { case 0: *r = v8; *g = t; *b = p; break; case 1: *r = q; *g = v8; *b = p; break; case 2: *r = p; *g = v8; *b = t; break;
                            case 3: *r = p; *g = q; *b = v8; break; case 4: *r = t; *g = p; *b = v8; break; default: *r = v8; *g = p; *b = q; }
}
static void hsl_rgb(int h, int s, int l, int* r, int* g, int* b) {
    int c = (100 - iabs(2 * l - 100)) * s / 100, x = c * (60 - iabs(h % 120 - 60)) / 60, m = l - c / 2, r1, g1, b1;
    switch ((h / 60) % 6) { case 0: r1 = c; g1 = x; b1 = 0; break; case 1: r1 = x; g1 = c; b1 = 0; break; case 2: r1 = 0; g1 = c; b1 = x; break;
                            case 3: r1 = 0; g1 = x; b1 = c; break; case 4: r1 = x; g1 = 0; b1 = c; break; default: r1 = c; g1 = 0; b1 = x; }
    *r = clampi((r1 + m) * 255 / 100, 0, 255); *g = clampi((g1 + m) * 255 / 100, 0, 255); *b = clampi((b1 + m) * 255 / 100, 0, 255);
}
/* fills the models from the RGB (hue is kept where the colour is a gray and has none) */
static void from_rgb(Col* c) {
    int mx = c->r > c->g ? (c->r > c->b ? c->r : c->b) : (c->g > c->b ? c->g : c->b);
    int mn = c->r < c->g ? (c->r < c->b ? c->r : c->b) : (c->g < c->b ? c->g : c->b), d = mx - mn;
    if (d) {
        int h = mx == c->r ? 60 * (c->g - c->b) / d : mx == c->g ? 120 + 60 * (c->b - c->r) / d : 240 + 60 * (c->r - c->g) / d;
        c->h = (h + 360) % 360;
    }
    c->v = mx * 100 / 255; c->sv = mx ? d * 100 / mx : 0;
    c->l = (mx + mn) * 100 / 510; c->sl = d == 0 ? 0 : (mx + mn <= 255 ? d * 100 / (mx + mn) : d * 100 / (510 - mx - mn));
    c->k = 100 - c->v;
    c->c = mx ? (mx - c->r) * 100 / mx : 0; c->m = mx ? (mx - c->g) * 100 / mx : 0; c->y = mx ? (mx - c->b) * 100 / mx : 0;
}
static int get_field(const Col* c, int f) {
    const int* p[F_COUNT] = { &c->r, &c->g, &c->b, &c->h, &c->sv, &c->v, &c->sl, &c->l, &c->c, &c->m, &c->y, &c->k };
    return *p[f];
}
/* sets one field and brings the rest in line; the model being edited keeps its own numbers */
static void set_field(Col* c, int f, int v) {
    int* p[F_COUNT] = { &c->r, &c->g, &c->b, &c->h, &c->sv, &c->v, &c->sl, &c->l, &c->c, &c->m, &c->y, &c->k };
    *p[f] = clampi(v, 0, kField[f].max);
    Col keep = *c;
    if (f <= F_B) { from_rgb(c); return; }
    if (f == F_H || f == F_SV || f == F_V) hsv_rgb(c->h, c->sv, c->v, &c->r, &c->g, &c->b);
    else if (f == F_SL || f == F_L) hsl_rgb(c->h, c->sl, c->l, &c->r, &c->g, &c->b);
    else { c->r = 255 * (100 - c->c) * (100 - c->k) / 10000; c->g = 255 * (100 - c->m) * (100 - c->k) / 10000; c->b = 255 * (100 - c->y) * (100 - c->k) / 10000; }
    from_rgb(c);
    if (f == F_H) c->h = keep.h;                                   /* the hue typed in, not the rounded one */
    if (f == F_SV || f == F_V) { c->sv = keep.sv; c->v = keep.v; c->h = keep.h; }
    if (f == F_SL || f == F_L) { c->sl = keep.sl; c->l = keep.l; c->h = keep.h; }
    if (f >= F_C) { c->c = keep.c; c->m = keep.m; c->y = keep.y; c->k = keep.k; }
}
static void set_rgb(Col* c, int r, int g, int b) { c->r = r; c->g = g; c->b = b; from_rgb(c); }

/* ---- the Crayon picker's colours ---- */
static const struct { const char* name; uint32_t rgb; } kCrayons[48] = {
    { "Black", 0x000000 }, { "Charcoal", 0x3B3B3B }, { "Slate", 0x5C6770 }, { "Steel", 0x7F8B96 }, { "Silver", 0xB0B7BE }, { "Ash", 0xCFD2D4 }, { "Pearl", 0xE8E8E8 }, { "White", 0xFFFFFF },
    { "Maroon", 0x7A0F1A }, { "Brick", 0xA3341F }, { "Red", 0xE0201C }, { "Coral", 0xF2685A }, { "Salmon", 0xF6A08F }, { "Rose", 0xF7C6CF }, { "Pink", 0xEE5FA7 }, { "Magenta", 0xC2127F },
    { "Chocolate", 0x4B2A14 }, { "Brown", 0x7A4A21 }, { "Rust", 0xB4551E }, { "Orange", 0xF28A1C }, { "Tangerine", 0xF9A63A }, { "Peach", 0xFAC896 }, { "Sand", 0xE3CF9F }, { "Tan", 0xB89B6A },
    { "Gold", 0xD9A514 }, { "Yellow", 0xF8E21C }, { "Lemon", 0xFBF07A }, { "Cream", 0xFBF5CE }, { "Olive", 0x7A7A14 }, { "Lime", 0xA6D61C }, { "Moss", 0x5B7A28 }, { "Fern", 0x3F9A3A },
    { "Green", 0x1EA23A }, { "Forest", 0x145A2B }, { "Mint", 0x93E0B2 }, { "Teal", 0x128A86 }, { "Turquoise", 0x2CC8C8 }, { "Sky", 0x7CCBF2 }, { "Ocean", 0x1A78C2 }, { "Cobalt", 0x1B3FAE },
    { "Blue", 0x1E2BDC }, { "Navy", 0x13196B }, { "Indigo", 0x4B2A9A }, { "Violet", 0x7B3FD0 }, { "Lavender", 0xB59AE6 }, { "Plum", 0x6E1F6B }, { "Grape", 0x8C2E9A }, { "Orchid", 0xD78AD6 } };

/* ---- the dialog ---- */
typedef struct {
    Col col, old;
    const char* prompt;
    int picker;
    int active; char buf[8]; int fresh;     /* the field being typed into (an index into the picker's layout), its text, and whether the next digit replaces it */
} Dlg;
static int g_lastPicker = kHSL;

typedef struct { int f, x, y; } Fld;
static int layout(int picker, Fld* out) {   /* where the number fields are, in the order Tab visits them */
    int n = 0;
    switch (picker) {
        case kHSL:  out[n++] = (Fld){ F_H, 350, 70 }; out[n++] = (Fld){ F_SL, 350, 100 }; out[n++] = (Fld){ F_L, 350, 130 }; break;
        case kHSV:  out[n++] = (Fld){ F_H, 350, 70 }; out[n++] = (Fld){ F_SV, 350, 100 }; out[n++] = (Fld){ F_V, 350, 130 }; break;
        case kRGB:  for (int i = 0; i < 3; i++) out[n++] = (Fld){ F_R + i, 364, 62 + i * 44 }; break;
        case kCMYK: for (int i = 0; i < 4; i++) out[n++] = (Fld){ F_C + i, 364, 52 + i * 36 }; break;
        case kHTML: for (int i = 0; i < 3; i++) out[n++] = (Fld){ F_R + i, (short)(PX + 24 + i * 76), 44 }; break;
        default: break;
    }
    return n;
}
static int field_base(int picker, int f) { return picker == kHTML ? 16 : kField[f].base; }
static void fmt(char* out, int v, int base) { if (base == 16) snprintf(out, 8, "%02X", v); else snprintf(out, 8, "%d", v); }

static void slider_h(short x, short y, int f, const Col* c) {        /* a 190-wide track whose colour shows what the field does */
    for (int i = 0; i < 95; i++) {
        Col t = *c; set_field(&t, f, kField[f].max * i / 94);
        rect((short)(x + i * 2), y, (short)(x + i * 2 + 2), (short)(y + 12), col_argb(&t));
    }
    box((short)(x - 1), (short)(y - 1), (short)(x + 191), (short)(y + 13));
    short kx = (short)(x + get_field(c, f) * 182 / kField[f].max);
    rect(kx, (short)(y - 3), (short)(kx + 8), (short)(y + 15), 0xFFE8E8E8u); box(kx, (short)(y - 3), (short)(kx + 8), (short)(y + 15));
}

/* ---- the wheel's geometry: hue is the angle (0 = right, counter-clockwise), saturation the distance from the centre ---- */
static int isqrt(int n) { int r = 0; while ((r + 1) * (r + 1) <= n) r++; return r; }
static int angle_of(int dx, int dy) {            /* whole degrees of (dx, -dy), 0..359 */
    int ax = iabs(dx), ay = iabs(dy);
    if (!ax && !ay) return 0;
    int lo = ax < ay ? ax : ay, hi = ax < ay ? ay : ax, x = lo * 100 / hi;            /* ratio in hundredths */
    int a = (x * 45 + x * (100 - x) * 153 / 1000) / 100;                              /* atan, to about a degree */
    if (ay > ax) a = 90 - a;
    if (dy <= 0) return dx >= 0 ? a : 180 - a;
    return dx < 0 ? 180 + a : (360 - a) % 360;
}
static int sin100(int deg) {                       /* sine of a whole-degree angle, in hundredths */
    static const short t[19] = { 0, 9, 17, 26, 34, 42, 50, 57, 64, 71, 77, 82, 87, 91, 94, 97, 98, 100, 100 };
    int neg = deg >= 180; deg %= 180; if (deg > 90) deg = 180 - deg;
    int i = deg / 5, f = deg % 5, v = t[i] + (t[i + 1] - t[i]) * f / 5;
    return neg ? -v : v;
}
static int cos100(int deg) { return sin100((deg + 90) % 360); }

static void wheel(short cx, short cy, int radius, int hsl, const Col* c) {
    for (int y = -radius; y < radius; y += 3)
        for (int x = -radius; x < radius; x += 3) {
            int dx = x + 1, dy = y + 1, d2 = dx * dx + dy * dy, r, g, b;
            if (d2 > radius * radius) continue;
            int s = isqrt(d2 * 10000 / (radius * radius)) , h = angle_of(dx, dy);
            if (hsl) hsl_rgb(h, s, 50, &r, &g, &b); else hsv_rgb(h, s, 100, &r, &g, &b);
            rect((short)(cx + x), (short)(cy + y), (short)(cx + x + 3), (short)(cy + y + 3), argb(r, g, b));
        }
    int s = hsl ? c->sl : c->sv;
    short mx = (short)(cx + cos100(c->h) * radius * s / 10000), my = (short)(cy - sin100(c->h) * radius * s / 10000);
    box((short)(mx - 4), (short)(my - 4), (short)(mx + 5), (short)(my + 5));
}
static void slider_v(short x, short y, int f, const Col* c) {      /* the lightness / value bar beside the wheel: 150 tall, top = full */
    for (int i = 0; i < 75; i++) {
        Col t = *c; set_field(&t, f, kField[f].max * (74 - i) / 74);
        rect(x, (short)(y + i * 2), (short)(x + 16), (short)(y + i * 2 + 2), col_argb(&t));
    }
    box((short)(x - 1), (short)(y - 1), (short)(x + 17), (short)(y + 151));
    short ky = (short)(y + 142 - get_field(c, f) * 142 / kField[f].max);
    rect((short)(x - 4), ky, (short)(x + 20), (short)(ky + 8), 0xFFE8E8E8u); box((short)(x - 4), ky, (short)(x + 20), (short)(ky + 8));
}

enum { kWheelX = PX + 84, kWheelY = 116, kWheelR = 76, kVBarX = 312, kVBarY = 40,
       kSliderX = PX + 12, kPalX = PX, kPalY = 76, kCell = 14, kCrayX = PX, kCrayY = 40, kCrayW = 32, kCrayH = 24 };

static int web_value(int i) { return i * 51; }
static uint32_t web_color(int col, int row) {        /* 216 web colours as 18 x 12 */
    int n = row * 18 + col; return argb(web_value(n / 36), web_value(n / 6 % 6), web_value(n % 6));
}
static int nearest_crayon(const Col* c, int* exact) {
    int best = 0, bd = 1 << 30;
    for (int i = 0; i < 48; i++) {
        int dr = c->r - (int)(kCrayons[i].rgb >> 16 & 255), dg = c->g - (int)(kCrayons[i].rgb >> 8 & 255), db = c->b - (int)(kCrayons[i].rgb & 255), d = dr * dr + dg * dg + db * db;
        if (d < bd) { bd = d; best = i; }
    }
    *exact = bd == 0;
    return best;
}

static void draw_icon(short x, short y, int picker) {     /* the little pictogram in the picker list (placeholder art) */
    static const uint32_t q[4] = { 0xFFE02020u, 0xFFE8C81Cu, 0xFF20A030u, 0xFF2040D8u };
    switch (picker) {
        case kHSL: case kHSV: for (int i = 0; i < 4; i++) rect((short)(x + (i & 1) * 11), (short)(y + (i >> 1) * 11), (short)(x + (i & 1) * 11 + 11), (short)(y + (i >> 1) * 11 + 11), q[(i + (picker == kHSV ? 1 : 0)) & 3]); break;
        case kRGB:  rect(x, y, (short)(x + 8), (short)(y + 22), q[0]); rect((short)(x + 8), y, (short)(x + 15), (short)(y + 22), q[2]); rect((short)(x + 15), y, (short)(x + 22), (short)(y + 22), q[3]); break;
        case kCMYK: rect(x, y, (short)(x + 11), (short)(y + 11), 0xFF20C0E0u); rect((short)(x + 11), y, (short)(x + 22), (short)(y + 11), 0xFFE020A0u);
                    rect(x, (short)(y + 11), (short)(x + 11), (short)(y + 22), 0xFFF0E020u); rect((short)(x + 11), (short)(y + 11), (short)(x + 22), (short)(y + 22), 0xFF202020u); break;
        case kHTML: text((short)(x + 4), (short)(y + 17), "#"); break;
        default:    for (int i = 0; i < 4; i++) rect((short)(x + i * 6), (short)(y + (i & 1) * 3), (short)(x + i * 6 + 5), (short)(y + 22), q[i]); break;
    }
    box((short)(x - 1), (short)(y - 1), (short)(x + 23), (short)(y + 23));
}

static void draw(WindowPtr w, const Dlg* d) {
    Rect all = w->port.portRect; EraseRect(&all);
    TextFont(0); TextSize(12); TextFace(0); ForeColor(blackColor);
    text(PX, 20, d->prompt);
    for (int i = 0; i < kPickers; i++) {                                  /* the list of pickers */
        short y = (short)(36 + i * 38);
        if (i == d->picker) rect(6, (short)(y - 2), PX - 10, (short)(y + 34), 0xFFB8B8F0u);
        draw_icon(14, (short)(y + 2), i);
        text(42, (short)(y + 22), kPickerName[i]);
    }
    box(PX - 6, 30, PX - 5, H - 50);
    rect(W - 98, 32, W - 14, 60, col_argb(&d->col)); rect(W - 98, 60, W - 14, 88, col_argb(&d->old));
    box(W - 99, 31, W - 13, 89); text(W - 98, 28, "New"); text(W - 98, 102, "Original");
    box(W - 172, H - 40, W - 102, H - 14); text(W - 158, H - 22, "Cancel");
    box(W - 90, H - 40, W - 14, H - 14); box(W - 93, H - 43, W - 11, H - 11); text(W - 62, H - 22, "OK");

    switch (d->picker) {
        case kHSL: case kHSV: {
            int hsl = d->picker == kHSL;
            wheel(kWheelX, kWheelY, kWheelR, hsl, &d->col);
            slider_v(kVBarX, kVBarY, hsl ? F_L : F_V, &d->col);
            break;
        }
        case kRGB:  for (int i = 0; i < 3; i++) slider_h(kSliderX, (short)(60 + i * 44), F_R + i, &d->col); break;
        case kCMYK: for (int i = 0; i < 4; i++) slider_h(kSliderX, (short)(50 + i * 36), F_C + i, &d->col); break;
        case kHTML:
            for (int r = 0; r < 12; r++) for (int c = 0; c < 18; c++)
                rect((short)(kPalX + c * kCell), (short)(kPalY + r * kCell), (short)(kPalX + (c + 1) * kCell - 1), (short)(kPalY + (r + 1) * kCell - 1), web_color(c, r));
            text(PX, 40, "Hexadecimal"); break;
        default: {
            for (int i = 0; i < 48; i++) {
                short x = (short)(kCrayX + (i % 8) * kCrayW), y = (short)(kCrayY + (i / 8) * kCrayH);
                rect(x, y, (short)(x + kCrayW - 2), (short)(y + kCrayH - 2), argb((int)(kCrayons[i].rgb >> 16 & 255), (int)(kCrayons[i].rgb >> 8 & 255), (int)(kCrayons[i].rgb & 255)));
            }
            int exact; int n = nearest_crayon(&d->col, &exact);
            char nm[40]; snprintf(nm, sizeof nm, exact ? "%s" : "%sish", kCrayons[n].name);
            text(PX, 206, nm);
            break;
        }
    }
    Fld f[4]; int nf = layout(d->picker, f);
    for (int i = 0; i < nf; i++) {                                         /* the number fields */
        short x = (short)f[i].x, y = (short)f[i].y;
        char nb[8]; if (i == d->active) { strncpy(nb, d->buf, sizeof nb); nb[7] = 0; } else fmt(nb, get_field(&d->col, f[i].f), field_base(d->picker, f[i].f));
        text((short)(x - 14), (short)(y + 13), kField[f[i].f].label);
        rect(x, y, (short)(x + 44), (short)(y + 18), 0xFFFFFFFFu); box(x, y, (short)(x + 44), (short)(y + 18));
        if (i == d->active) box((short)(x - 1), (short)(y - 1), (short)(x + 45), (short)(y + 19));
        ForeColor(blackColor); text((short)(x + 4), (short)(y + 13), nb);
    }
}

/* a press or drag at (px, py) in the picker area; returns the drag it starts (0 none, 1 wheel, 2 vertical bar, 3+ slider field + 3), or -1 for a click that did nothing */
static int track(Dlg* d, int px, int py, int mode, int press) {
    Col* c = &d->col;
    switch (d->picker) {
        case kHSL: case kHSV: {
            int hsl = d->picker == kHSL, dx = px - kWheelX, dy = py - kWheelY, d2 = dx * dx + dy * dy;
            if ((press && mode == 0 && d2 <= (kWheelR + 4) * (kWheelR + 4)) || mode == 1) {
                int s = clampi(isqrt(d2 * 10000 / (kWheelR * kWheelR)), 0, 100);
                if (d2) c->h = angle_of(dx, dy) % 360;
                set_field(c, hsl ? F_SL : F_SV, s);
                return 1;
            }
            if ((press && mode == 0 && px >= kVBarX - 4 && px < kVBarX + 20 && py >= kVBarY - 4 && py < kVBarY + 156) || mode == 2) {
                set_field(c, hsl ? F_L : F_V, 100 - clampi((py - kVBarY - 4) * 100 / 142, 0, 100));
                return 2;
            }
            break;
        }
        case kRGB: case kCMYK: {
            int n = d->picker == kRGB ? 3 : 4, first = d->picker == kRGB ? F_R : F_C, y0 = d->picker == kRGB ? 60 : 50, dy = d->picker == kRGB ? 44 : 36;
            for (int i = 0; i < n; i++) {
                int f = first + i, y = y0 + i * dy;
                if ((press && mode == 0 && py >= y - 4 && py < y + 16 && px >= kSliderX - 4 && px < kSliderX + 196) || mode == 3 + f) {
                    set_field(c, f, clampi((px - kSliderX - 4) * kField[f].max / 182, 0, kField[f].max));
                    return 3 + f;
                }
            }
            break;
        }
        case kHTML:
            if (press && px >= kPalX && px < kPalX + 18 * kCell && py >= kPalY && py < kPalY + 12 * kCell) {
                uint32_t w = web_color((px - kPalX) / kCell, (py - kPalY) / kCell); set_rgb(c, (int)(w >> 16 & 255), (int)(w >> 8 & 255), (int)(w & 255));
                return 0;
            }
            break;
        default:
            if (press && px >= kCrayX && px < kCrayX + 8 * kCrayW && py >= kCrayY && py < kCrayY + 6 * kCrayH) {
                uint32_t v = kCrayons[((py - kCrayY) / kCrayH) * 8 + (px - kCrayX) / kCrayW].rgb; set_rgb(c, (int)(v >> 16 & 255), (int)(v >> 8 & 255), (int)(v & 255));
                return 0;
            }
            break;
    }
    return -1;
}

static void pick_field(Dlg* d, int i) {
    Fld f[4]; int nf = layout(d->picker, f);
    d->active = nf ? (i % nf + nf) % nf : -1;
    if (d->active >= 0) { fmt(d->buf, get_field(&d->col, f[d->active].f), field_base(d->picker, f[d->active].f)); d->fresh = 1; }
}
static void type_char(Dlg* d, int ch) {
    Fld f[4]; layout(d->picker, f);
    int fid = f[d->active].f, base = field_base(d->picker, fid), n = (int)strlen(d->buf);
    if (ch == 8 || ch == 127) { if (d->fresh) { d->buf[0] = 0; d->fresh = 0; } else if (n) d->buf[n - 1] = 0; }
    else {
        int digit = ch >= '0' && ch <= '9' ? ch - '0' : (base == 16 && (ch | 32) >= 'a' && (ch | 32) <= 'f') ? 10 + ((ch | 32) - 'a') : -1;
        if (digit < 0) return;
        if (d->fresh) { d->buf[0] = 0; n = 0; d->fresh = 0; }
        if (n >= (base == 16 ? 2 : 3)) return;
        d->buf[n] = (char)(base == 16 ? (digit < 10 ? '0' + digit : 'A' + digit - 10) : '0' + digit); d->buf[n + 1] = 0;
    }
    int v = 0; for (int i = 0; d->buf[i]; i++) { char q = d->buf[i]; v = v * base + (q <= '9' ? q - '0' : q - 'A' + 10); }
    set_field(&d->col, fid, v);
}

Boolean GetColor(Point where, ConstStr255Param prompt, const RGBColor* inColor, RGBColor* outColor) {
    if (!inColor || !outColor) return false;
    Dlg d; memset(&d, 0, sizeof d);
    set_rgb(&d.col, inColor->red >> 8, inColor->green >> 8, inColor->blue >> 8);
    d.col.h = 0; from_rgb(&d.col); d.old = d.col; d.picker = g_lastPicker; d.active = -1;
    char pc[64]; size_t n = prompt ? prompt[0] : 0; if (n > 60) n = 60; if (n) memcpy(pc, prompt + 1, n); pc[n] = 0;
    d.prompt = pc;

    Rect b; short left = where.h - W / 2, top = where.v - H / 2;
    if (left < 4) left = 4;
    if (top < 24) top = 24;
    if (left + W > (short)qd.screenBits.bounds.right - 4) left = (short)(qd.screenBits.bounds.right - W - 4);
    if (top + H > (short)qd.screenBits.bounds.bottom - 4) top = (short)(qd.screenBits.bounds.bottom - H - 4);
    SetRect(&b, left, top, left + W, top + H);
    static Str255 title; c2pstrcpy(title, "Color Picker");
    WindowPtr w = NewWindow(NULL, &b, title, true, dBoxProc, (WindowPtr)-1L, false, 0);
    if (!w) return false;
    GrafPtr keep; GetPort(&keep); SetPort((GrafPtr)w);
    draw(w, &d);
    hal_framebuffer_present();

    Boolean ok = false, done = false, wasDown = true;        /* the click that opened us is still down */
    int drag = 0;                                            /* the drag in progress (see track) */
    uint32_t startTick = TickCount();
    while (!done && TickCount() - startTick < 60 * 600) {
        SystemTask(); EventPumpYield(); UpdateCursorDisplay();
        Point m; GetMouse(&m);
        Point lp = m; GlobalToLocal(&lp);
        Boolean down = (GetMouseButtons() & 1) != 0, changed = false;
        if (down && !wasDown) {                              /* a new press */
            Fld f[4]; int nf = layout(d.picker, f);
            if (lp.h >= 6 && lp.h < PX - 10 && lp.v >= 34 && lp.v < 34 + kPickers * 38) {
                int np = (lp.v - 34) / 38;
                if (np != d.picker) { d.picker = np; g_lastPicker = np; d.active = -1; changed = true; }
            } else if (lp.v >= H - 43 && lp.v < H - 11 && lp.h >= W - 93 && lp.h < W - 11) { ok = true; done = true; }
            else if (lp.v >= H - 40 && lp.v < H - 14 && lp.h >= W - 172 && lp.h < W - 102) { done = true; }
            else if (lp.h >= W - 98 && lp.h < W - 14 && lp.v >= 60 && lp.v < 88) { d.col = d.old; d.col.h = d.old.h; changed = true; }    /* the original: back to it */
            else {
                int hit = -1;
                for (int i = 0; i < nf; i++) if (lp.h >= f[i].x && lp.h < f[i].x + 44 && lp.v >= f[i].y && lp.v < f[i].y + 18) hit = i;
                if (hit >= 0) { pick_field(&d, hit); changed = true; }
                else {
                    int r = track(&d, lp.h, lp.v, 0, 1);
                    if (r >= 0) { drag = r; d.active = -1; changed = true; }
                }
            }
        } else if (down && drag) { track(&d, lp.h, lp.v, drag, 0); changed = true; }
        if (!down) drag = 0;
        wasDown = down;
        EventRecord ev;
        while (GetNextEvent(keyDownMask | autoKeyMask, &ev)) {
            int ch = (int)(ev.message & charCodeMask);
            if (ch == 13 || ch == 3) { ok = true; done = true; }
            else if (ch == 27) done = true;
            else if (ch == 9) { Fld f[4]; int nf = layout(d.picker, f); if (nf) pick_field(&d, d.active + 1); changed = true; }
            else if (d.active >= 0) { type_char(&d, ch); changed = true; }
        }
        if (changed) { draw(w, &d); hal_framebuffer_present(); }
    }

    DisposeWindow(w);
    SetPort(keep);
    FlushEvents(mDownMask | mUpMask | keyDownMask | autoKeyMask, 0);        /* the click that pressed OK/Cancel is ours, not the window beneath */
    hal_framebuffer_present();
    if (ok) { outColor->red = (UInt16)(d.col.r * 257); outColor->green = (UInt16)(d.col.g * 257); outColor->blue = (UInt16)(d.col.b * 257); }
    return ok;
}
