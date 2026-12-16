/*
 * MacPaint as a ring-3 application: an LO64 PEF fragment that is the data fork of Applications/MacPaint ('APPL' 'MPNT').
 * Original code against the Toolbox as the kernel exports it to user processes. Greybox: one document, a 576 x 720 one-bit
 * canvas kept in this process's own memory and drawn with its own rasteriser, a tool palette (pencil, brush, eraser, spray,
 * paint bucket, line, rectangles and ovals, outlined or filled), a pattern palette, Undo, and the MacPaint file format
 * (512-byte header, PackBits lines) so documents are interchangeable. The icons and bundle are the original's resources.
 */
#include "SystemTypes.h"
#include "UserMain.h"
#include "Apps/MacPaint/macpaint_app.h"
#include "Apps/MacPaint/tool_icons.h"


#define CW 576                      /* the canvas: 576 x 720, one bit a pixel, 1 = black */
#define CH 720
#define CRB (CW / 8)
#define PALW 72                     /* the palette column's width */
#define BAR 16
enum { mFile = 320, mEdit };
enum { fNew = 1, fOpen, fSep1, fClose, fSave, fSaveAs, fSep2, fQuit };
enum { eUndo = 1, eSep1, eCut, eCopy, ePaste, eClearSel, eSep2, eInvert, eClear };
enum { tLasso, tMarquee, tBucket, tSpray, tBrush, tPencil, tLine, tEraser, tRect, tFRect, tOval, tFOval, NTOOLS };   /* the palette's order, two to a row */

_Static_assert(MP_ICON_COUNT == 12, "one icon for each tool, in the enum's order");
static unsigned char cv[CH][CRB], undo_cv[CH][CRB], mask_cv[CH][CRB];
static void* g_win; static void* g_about; static long g_vbar, g_hbar;
static short g_sx, g_sy, g_tool = tPencil, g_pat = 1;
static int g_color;                 /* the document has colour (not yet: every document is one bit), so the swatches show */
static int g_dirty, g_hasFile, g_quit, g_canUndo;
static short g_vref; static long g_dir;
static unsigned char g_name[34];
static unsigned char g_ps[4][256]; static int g_psi;
static const unsigned char kPat[16][8] = {                  /* white, black, then the usual greys and textures */
    {0,0,0,0,0,0,0,0}, {255,255,255,255,255,255,255,255}, {0x88,0x22,0x88,0x22,0x88,0x22,0x88,0x22}, {0xAA,0x55,0xAA,0x55,0xAA,0x55,0xAA,0x55},
    {0xDD,0x77,0xDD,0x77,0xDD,0x77,0xDD,0x77}, {0xF0,0xF0,0xF0,0xF0,0x0F,0x0F,0x0F,0x0F}, {0xFF,0,0xFF,0,0xFF,0,0xFF,0}, {0x80,0x80,0x80,0x80,0x80,0x80,0x80,0x80},
    {0x81,0x42,0x24,0x18,0x18,0x24,0x42,0x81}, {0x11,0x22,0x44,0x88,0x11,0x22,0x44,0x88}, {0x88,0x44,0x22,0x11,0x88,0x44,0x22,0x11}, {0xFF,0x80,0x80,0x80,0xFF,0x08,0x08,0x08},
    {0x00,0x7E,0x42,0x42,0x42,0x42,0x7E,0x00}, {0xE0,0xE0,0xE0,0x00,0x0E,0x0E,0x0E,0x00}, {0x18,0x18,0x18,0xFF,0xFF,0x18,0x18,0x18}, {0x01,0x02,0x04,0x08,0x10,0x20,0x40,0x80} };

static ConstStr255Param ps(const char* s) { unsigned char* p = g_ps[g_psi++ & 3]; int n = 0; while (s[n] && n < 255) { p[1 + n] = (unsigned char)s[n]; n++; } p[0] = (unsigned char)n; return p; }
static void pcopy(unsigned char* d, const unsigned char* s) { for (int i = 0; i <= s[0]; i++) d[i] = s[i]; }
static void copy_cv(void* d, const void* s) { unsigned long* a = (unsigned long*)d; const unsigned long* b = (const unsigned long*)s; for (unsigned i = 0; i < sizeof cv / sizeof *a; i++) a[i] = b[i]; }
static void clear_buf(void* d) { unsigned long* a = (unsigned long*)d; for (unsigned i = 0; i < sizeof cv / sizeof *a; i++) a[i] = 0; }

/* ---- the rasteriser --------------------------------------------------------------------------------------------------- */
static int  getpix(int x, int y) { return (x < 0 || y < 0 || x >= CW || y >= CH) ? 0 : (cv[y][x >> 3] >> (7 - (x & 7))) & 1; }
static void setpix(int x, int y, int v) {
    if (x < 0 || y < 0 || x >= CW || y >= CH) return;
    unsigned char b = (unsigned char)(0x80 >> (x & 7));
    if (v) cv[y][x >> 3] |= b; else cv[y][x >> 3] &= (unsigned char)~b;
}
static int patpix(int pat, int x, int y) { return (kPat[pat][y & 7] >> (7 - (x & 7))) & 1; }
static void dab(int x, int y, int w, int h, int pat) {      /* a w x h block of the pattern, its corner at x, y */
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) setpix(x + i, y + j, patpix(pat, x + i, y + j));
}
static void stroke(int x0, int y0, int x1, int y1, int w, int h, int pat, int black) {   /* a line of dabs; black ignores the pattern */
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = y1 > y0 ? y0 - y1 : y1 - y0, sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, er = dx + dy;
    for (;;) {
        if (black) { for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) setpix(x0 + i, y0 + j, 1); } else dab(x0, y0, w, h, pat);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * er;
        if (e2 >= dy) { er += dy; x0 += sx; }
        if (e2 <= dx) { er += dx; y0 += sy; }
    }
}
static void frame_rect(int l, int t, int r, int b) { stroke(l, t, r, t, 1, 1, 1, 1); stroke(r, t, r, b, 1, 1, 1, 1); stroke(r, b, l, b, 1, 1, 1, 1); stroke(l, b, l, t, 1, 1, 1, 1); }
static void fill_rect(int l, int t, int r, int b, int pat) { for (int y = t; y <= b; y++) for (int x = l; x <= r; x++) setpix(x, y, patpix(pat, x, y)); }
static void oval(int l, int t, int r, int b, int fillpat) {   /* outline by the midpoint on the ellipse's own equation, fill by spans */
    long a = (r - l) / 2, bb = (b - t) / 2; if (a < 1 || bb < 1) { frame_rect(l, t, r, b); return; }
    long cx2 = l + r, cy2 = t + b;                       /* twice the centre */
    int px = -1, py = -1;
    for (int y = t; y <= b; y++) {
        long dy2 = 2 * y - cy2;                          /* 2 * (y - cy) */
        long num = 4 * a * a * bb * bb - a * a * dy2 * dy2;   /* 4 a^2 b^2 (1 - dy^2/b^2) */
        long q = num > 0 ? num / (bb * bb) : 0, s = 0; while ((s + 1) * (s + 1) <= q) s++;   /* 2 * half width, squared-rooted */
        int xl = (int)((cx2 - s + 1) / 2), xr = (int)((cx2 + s) / 2);
        if (fillpat >= 0) for (int x = xl; x <= xr; x++) setpix(x, y, patpix(fillpat, x, y));
        stroke(xl, y, px >= 0 ? px : xl, py >= 0 ? py : y, 1, 1, 1, 1);
        stroke(xr, y, xr, y, 1, 1, 1, 1);
        px = xl; py = y;
    }
    frame_rect(l, t, l, t); frame_rect(r, b, r, b);
}
static void bucket(int x, int y, int pat) {                 /* every pixel joined to this one of the same colour gets the pattern */
    static short stk[4096][2];
    if (x < 0 || y < 0 || x >= CW || y >= CH) return;
    int target = getpix(x, y), sp = 0;
    clear_buf(mask_cv);
    stk[sp][0] = (short)x; stk[sp][1] = (short)y; sp++;
    while (sp) {
        sp--; int sxp = stk[sp][0], syp = stk[sp][1];
        if ((mask_cv[syp][sxp >> 3] >> (7 - (sxp & 7))) & 1 || getpix(sxp, syp) != target) continue;
        int l = sxp, r = sxp;
        while (l > 0 && getpix(l - 1, syp) == target && !((mask_cv[syp][(l - 1) >> 3] >> (7 - ((l - 1) & 7))) & 1)) l--;
        while (r < CW - 1 && getpix(r + 1, syp) == target && !((mask_cv[syp][(r + 1) >> 3] >> (7 - ((r + 1) & 7))) & 1)) r++;
        for (int i = l; i <= r; i++) mask_cv[syp][i >> 3] |= (unsigned char)(0x80 >> (i & 7));
        for (int dy = -1; dy <= 1; dy += 2) {
            int ny = syp + dy; if (ny < 0 || ny >= CH) continue;
            int in = 0;
            for (int i = l; i <= r; i++) {
                int ok = getpix(i, ny) == target && !((mask_cv[ny][i >> 3] >> (7 - (i & 7))) & 1);
                if (ok && !in && sp < 4096) { stk[sp][0] = (short)i; stk[sp][1] = (short)ny; sp++; }
                in = ok;
            }
        }
    }
    for (int j = 0; j < CH; j++) for (int i = 0; i < CW; i++) if ((mask_cv[j][i >> 3] >> (7 - (i & 7))) & 1) setpix(i, j, patpix(pat, i, j));
}

/* ---- the tool icons: the SVGs in resources/icons/macpaint, rasterised into tool_icons.h by scripts/gen_macpaint_icons.pl ---------- */
static void draw_icon(int i, int left, int top) {
    struct { const void* bits; long rowBytes; Rect bounds, src, dst; } a;
    a.bits = kToolIconBits[i]; a.rowBytes = 2; a.bounds.top = 0; a.bounds.left = 0; a.bounds.bottom = 16; a.bounds.right = 16;
    a.src = a.bounds; a.dst.top = (short)top; a.dst.left = (short)left; a.dst.bottom = (short)(top + 16); a.dst.right = (short)(left + 16);
    LZCopyBits1(&a);
}

/* ---- the window ---------------------------------------------------------------------------------------------------------- */
static void view_size(int* w, int* h) { Rect pr; GetWindowPortBounds(g_win, &pr); *w = pr.right - pr.left - PALW - BAR; *h = pr.bottom - pr.top - BAR; if (*w < 0) *w = 0; if (*h < 0) *h = 0; }
static void snapshot(void);
static void blit(void);
/* ---- selection: the marquee takes a rectangle, the lasso the black pixels inside a loop; dragging inside it lifts it and moves it ---- */
static unsigned char sel_mask[CH][CRB], fl_cv[CH][CRB], base_cv[CH][CRB];
static int g_sel, g_sl, g_st, g_sr, g_sb, g_sox, g_soy;       /* 0 none, 1 chosen, 2 lifted: cv is base_cv with the selection painted at the offset */
static int g_ovw, g_ovh;                                      /* the canvas pixels the window shows, while an overlay is drawn */
static int mget(const unsigned char (*m)[CRB], int x, int y) { return (m[y][x >> 3] >> (7 - (x & 7))) & 1; }
static void ov_run(int cx, int cy, int len, int horiz) {      /* invert a run of canvas pixels where the window shows them: drawing it again takes it away */
    int x1 = cx + (horiz ? len : 1), y1 = cy + (horiz ? 1 : len);
    int vl = g_sx, vt = g_sy, vr = g_sx + g_ovw, vb = g_sy + g_ovh;
    if (cx < vl) cx = vl;
    if (cy < vt) cy = vt;
    if (x1 > vr) x1 = vr;
    if (y1 > vb) y1 = vb;
    if (cx >= x1 || cy >= y1) return;
    Rect r = { (short)(cy - g_sy), (short)(PALW + cx - g_sx), (short)(y1 - g_sy), (short)(PALW + x1 - g_sx) };
    InvertRect(&r);
}
static void ov_begin(void) { int vw, vh; view_size(&vw, &vh); g_ovw = vw > CW ? CW : vw; g_ovh = vh > CH ? CH : vh; SetPort(g_win); }
static void ov_rect(int l, int t, int r, int b) {             /* dashes, two on and two off, round the rectangle */
    for (int x = l; x <= r; x += 4) { int n = r - x + 1 < 2 ? 1 : 2; ov_run(x, t, n, 1); if (b > t) ov_run(x, b, n, 1); }
    for (int y = t + 4; y <= b - 1; y += 4) { int n = b - y < 2 ? 1 : 2; ov_run(l, y, n, 0); if (r > l) ov_run(r, y, n, 0); }
}
static void ov_line(int x0, int y0, int x1, int y1) {         /* a rubber line of the lasso, in canvas pixels */
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = y1 > y0 ? y0 - y1 : y1 - y0, sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, er = dx + dy;
    for (;;) {
        ov_run(x0, y0, 1, 1);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * er;
        if (e2 >= dy) { er += dy; x0 += sx; }
        if (e2 <= dx) { er += dx; y0 += sy; }
    }
}
static void draw_overlay(void) { if (g_sel) { ov_begin(); ov_rect(g_sl + g_sox, g_st + g_soy, g_sr + g_sox, g_sb + g_soy); } }
static void sel_compose(void) {
    copy_cv(cv, base_cv);
    for (int y = g_st; y <= g_sb; y++) for (int x = g_sl; x <= g_sr; x++) if (mget(sel_mask, x, y)) setpix(x + g_sox, y + g_soy, mget(fl_cv, x, y));
}
static void sel_lift(int keepOriginal) {                      /* the selection comes up off the canvas, which is what it was before without it */
    snapshot(); g_dirty = 1;
    copy_cv(base_cv, cv); copy_cv(fl_cv, cv);
    if (!keepOriginal) for (int y = g_st; y <= g_sb; y++) for (int x = g_sl; x <= g_sr; x++) if (mget(sel_mask, x, y)) base_cv[y][x >> 3] &= (unsigned char)~(0x80 >> (x & 7));
    g_sel = 2;
}
static void sel_drop(void) { if (!g_sel) return; g_sel = 0; blit(); }   /* what was lifted stays where it is put down */
static void sel_set(int l, int t, int r, int b) {            /* the mask is in place: the selection is its bounds */
    int ml = CW, mt = CH, mr = -1, mb = -1;
    for (int y = t; y <= b; y++) for (int x = l; x <= r; x++) if (mget(sel_mask, x, y)) { if (x < ml) ml = x; if (x > mr) mr = x; if (y < mt) mt = y; if (y > mb) mb = y; }
    if (mr < 0) { g_sel = 0; return; }
    g_sl = ml; g_st = mt; g_sr = mr; g_sb = mb; g_sox = g_soy = 0; g_sel = 1;
}
static void sel_lasso_mask(const short (*p)[2], int n, int* l, int* t, int* r, int* b) {   /* the loop's inside (even-odd), black pixels only */
    static int xs[4096];
    *l = CW; *t = CH; *r = -1; *b = -1;
    for (int i = 0; i < n; i++) { if (p[i][0] < *l) *l = p[i][0]; if (p[i][0] > *r) *r = p[i][0]; if (p[i][1] < *t) *t = p[i][1]; if (p[i][1] > *b) *b = p[i][1]; }
    clear_buf(sel_mask);
    for (int y = *t; y <= *b; y++) {
        int k = 0;
        for (int i = 0; i < n; i++) {
            int x0 = p[i][0], y0 = p[i][1], x1 = p[(i + 1) % n][0], y1 = p[(i + 1) % n][1];
            if ((y0 <= y && y1 > y) || (y1 <= y && y0 > y)) { int x = x0 + (int)(((long)(y - y0) * (x1 - x0)) / (y1 - y0)); int j = k++; while (j > 0 && xs[j - 1] > x) { xs[j] = xs[j - 1]; j--; } xs[j] = x; }
        }
        for (int i = 0; i + 1 < k; i += 2) for (int x = xs[i]; x <= xs[i + 1]; x++) if (getpix(x, y)) sel_mask[y][x >> 3] |= (unsigned char)(0x80 >> (x & 7));
    }
}
static int clampx(int x) { return x < 0 ? 0 : x >= CW ? CW - 1 : x; }
static int clampy(int y) { return y < 0 ? 0 : y >= CH ? CH - 1 : y; }
static void select_drag(Point lp, int optionKey) {
    int x0 = lp.h - PALW + g_sx, y0 = lp.v + g_sy;
    if (g_sel && x0 >= g_sl + g_sox && x0 <= g_sr + g_sox && y0 >= g_st + g_soy && y0 <= g_sb + g_soy) {          /* inside it: carry it */
        if (g_sel == 1) sel_lift(optionKey);
        int ox = g_sox, oy = g_soy;
        while (StillDown()) {
            Point p; SetPort(g_win); GetMouse(&p);
            int nx = ox + (p.h - PALW + g_sx) - x0, ny = oy + (p.v + g_sy) - y0;
            if (nx != g_sox || ny != g_soy) { g_sox = nx; g_soy = ny; sel_compose(); blit(); }
        }
        return;
    }
    sel_drop();
    x0 = clampx(x0); y0 = clampy(y0);
    static short pts[4096][2]; int n = 0, x1 = x0, y1 = y0, lx = x0, ly = y0;
    int marquee = g_tool == tMarquee;
    ov_begin(); pts[n][0] = (short)x0; pts[n][1] = (short)y0; n++;
    while (StillDown()) {
        Point p; SetPort(g_win); GetMouse(&p);
        int x = clampx(p.h - PALW + g_sx), y = clampy(p.v + g_sy);
        if (x == lx && y == ly) continue;
        if (marquee) {
            int l = x0 < x1 ? x0 : x1, r = x0 < x1 ? x1 : x0, t = y0 < y1 ? y0 : y1, b = y0 < y1 ? y1 : y0;
            ov_rect(l, t, r, b);                                                   /* the old one off */
            x1 = x; y1 = y;
            l = x0 < x1 ? x0 : x1; r = x0 < x1 ? x1 : x0; t = y0 < y1 ? y0 : y1; b = y0 < y1 ? y1 : y0;
            ov_rect(l, t, r, b);
        } else if (n < 4096) { ov_line(lx, ly, x, y); pts[n][0] = (short)x; pts[n][1] = (short)y; n++; }
        lx = x; ly = y;
    }
    if (marquee) {
        int l = x0 < x1 ? x0 : x1, r = x0 < x1 ? x1 : x0, t = y0 < y1 ? y0 : y1, b = y0 < y1 ? y1 : y0;
        if (r - l < 1 && b - t < 1) { blit(); return; }
        clear_buf(sel_mask);
        for (int y = t; y <= b; y++) for (int x = l; x <= r; x++) sel_mask[y][x >> 3] |= (unsigned char)(0x80 >> (x & 7));
        sel_set(l, t, r, b);
    } else if (n >= 3) { int l, t, r, b; sel_lasso_mask((const short (*)[2])pts, n, &l, &t, &r, &b); sel_set(l, t, r, b); }
    blit();
}

static void blit(void) {
    int vw, vh; view_size(&vw, &vh); if (vw <= 0 || vh <= 0) return;
    struct { const void* bits; long rowBytes; Rect bounds, src, dst; } a;
    a.bits = cv; a.rowBytes = CRB; a.bounds.top = 0; a.bounds.left = 0; a.bounds.bottom = CH; a.bounds.right = CW;
    int w = vw > CW ? CW : vw, h = vh > CH ? CH : vh;
    a.src.top = g_sy; a.src.left = g_sx; a.src.bottom = (short)(g_sy + h); a.src.right = (short)(g_sx + w);
    a.dst.top = 0; a.dst.left = PALW; a.dst.bottom = (short)h; a.dst.right = (short)(PALW + w);
    SetPort(g_win); LZCopyBits1(&a);
    draw_overlay();
}
static void cell(int i, Rect* r) { r->left = (short)(4 + (i & 1) * 32); r->top = (short)(4 + (i >> 1) * 28); r->right = (short)(r->left + 32); r->bottom = (short)(r->top + 28); }
static void pcell(int i, Rect* r) { r->left = (short)(4 + (i & 1) * 32); r->top = (short)(4 + ((NTOOLS + 1) / 2) * 28 + 10 + (i >> 1) * 16); r->right = (short)(r->left + 32); r->bottom = (short)(r->top + 16); }
static void swatch_rects(Rect* back, Rect* front) {             /* the foreground and background colours: two squares, the front one overlapping the back */
    short y = (short)(4 + ((NTOOLS + 1) / 2) * 28 + 10 + 8 * 16 + 8);        /* under the patterns */
    front->top = y; front->left = 12; front->bottom = (short)(y + 24); front->right = 36;
    back->top = (short)(y + 12); back->left = 24; back->bottom = (short)(y + 36); back->right = 48;
}
static void draw_swatches(void) {                               /* hidden with a one-bit document; the colours themselves are wired in with colour support */
    if (!g_color) return;
    Rect b, f; swatch_rects(&b, &f); SetPort(g_win);
    EraseRect(&b); FrameRect(&b);
    PaintRect(&f); Rect fi = { (short)(f.top - 1), (short)(f.left - 1), (short)(f.bottom + 1), (short)(f.right + 1) }; FrameRect(&fi);
}
static void draw_palette(void) {
    SetPort(g_win); TextFont(3); TextSize(12);
    Rect pal = { 0, 0, 2000, PALW }; EraseRect(&pal);
    Rect edge = { 0, PALW - 1, 2000, PALW }; FrameRect(&edge);
    for (int i = 0; i < NTOOLS; i++) {
        Rect r; cell(i, &r); FrameRect(&r);
        draw_icon(i, r.left + 8, r.top + 6);
        if (i == g_tool) { Rect in = { (short)(r.top + 1), (short)(r.left + 1), (short)(r.bottom - 1), (short)(r.right - 1) }; InvertRect(&in); }
    }
    for (int i = 0; i < 16; i++) {                                           /* each pattern cell, drawn from the pattern itself */
        Rect r; pcell(i, &r); FrameRect(&r);
        for (int y = r.top + 1; y < r.bottom - 1; y++) for (int x = r.left + 1; x < r.right - 1; x++)
            if (patpix(i, x, y)) { Rect p = { (short)y, (short)x, (short)(y + 1), (short)(x + 1) }; PaintRect(&p); }
        if (i == g_pat) { Rect o = { (short)(r.top - 1), (short)(r.left - 1), (short)(r.bottom + 1), (short)(r.right + 1) }; FrameRect(&o); }
    }
    draw_swatches();
}
static void layout(void) {
    Rect pr; GetWindowPortBounds(g_win, &pr); SetPort(g_win);
    if (g_vbar) { DisposeControl(g_vbar); g_vbar = 0; }
    if (g_hbar) { DisposeControl(g_hbar); g_hbar = 0; }
    int vw, vh; view_size(&vw, &vh);
    if (pr.bottom - pr.top > 60) {
        Rect vb = { pr.top, (short)(pr.right - BAR), (short)(pr.bottom - BAR), pr.right };
        Rect hb = { (short)(pr.bottom - BAR), PALW, pr.bottom, (short)(pr.right - BAR) };
        int mx = CH - vh; if (mx < 0) mx = 0; if (g_sy > mx) g_sy = (short)mx;
        int mh = CW - vw; if (mh < 0) mh = 0; if (g_sx > mh) g_sx = (short)mh;
        g_vbar = NewControl(g_win, &vb, ps(""), 1, g_sy, 0, (short)mx, 16, 0); SetControlPageSize(g_vbar, (short)(vh > 32 ? vh - 16 : vh));
        g_hbar = NewControl(g_win, &hb, ps(""), 1, g_sx, 0, (short)mh, 16, 0); SetControlPageSize(g_hbar, (short)(vw > 32 ? vw - 16 : vw));
    }
    InvalRect(&pr);
}
static void scroll_to(long x, long y) {
    int vw, vh; view_size(&vw, &vh);
    long mx = CW - vw, my = CH - vh; if (mx < 0) mx = 0; if (my < 0) my = 0;
    if (x < 0) x = 0;
    if (x > mx) x = mx;
    if (y < 0) y = 0;
    if (y > my) y = my;
    g_sx = (short)x; g_sy = (short)y;
    if (g_hbar) SetControlValue(g_hbar, g_sx);
    if (g_vbar) SetControlValue(g_vbar, g_sy);
    blit();
}

/* ---- files: the MacPaint format ---------------------------------------------------------------------------------------------- */
static unsigned char g_file[512 + 768 + CH * (CW + 10) + 16];
static int g_format;                /* the document's format: 0 classic MacPaint (PNTG), 1 256 colours (PNT8) */
static long packbits_n(const unsigned char* s, unsigned char* d, int len) {   /* one line of len bytes */
    long o = 0, i = 0;
    while (i < len) {
        int run = 1; while (i + run < len && run < 128 && s[i + run] == s[i]) run++;
        if (run >= 3) { d[o++] = (unsigned char)(257 - run); d[o++] = s[i]; i += run; }
        else { int n = 0; while (i + n < len && n < 128 && !(i + n + 2 < len && s[i + n] == s[i + n + 1] && s[i + n] == s[i + n + 2])) n++; if (!n) n = 1; d[o++] = (unsigned char)(n - 1); for (int k = 0; k < n; k++) d[o++] = s[i + k]; i += n; }
    }
    return o;
}
static long packbits(const unsigned char* s, unsigned char* d) { return packbits_n(s, d, CRB); }
static int write_file(void) {
    short ref; long o = 512;
    for (int i = 0; i < 512; i++) g_file[i] = 0;
    g_file[3] = 2;                                                           /* version */
    for (int p = 0; p < 38; p++) for (int b = 0; b < 8; b++) g_file[4 + p * 8 + b] = kPat[p % 16][b];
    if (g_format == 1) {                                                     /* 256 colours: the LazarusOS extension header, a palette, indexed rows */
        g_file[3] = 8; g_file[2] = 1;                                        /* version 0x00000108 */
        g_file[0x134] = 'L'; g_file[0x135] = 'Z'; g_file[0x136] = 'M'; g_file[0x137] = 'P';
        g_file[0x139] = 8; g_file[0x13A] = CW >> 8; g_file[0x13B] = CW & 255; g_file[0x13C] = CH >> 8; g_file[0x13D] = CH & 255;
        for (int i = 0; i < 768; i++) g_file[512 + i] = 0;
        g_file[512] = g_file[513] = g_file[514] = 255;                       /* index 0 white, 1 black, the rest black */
        o = 512 + 768;
        static unsigned char row[CW];
        for (int y = 0; y < CH; y++) { for (int x = 0; x < CW; x++) row[x] = (unsigned char)((cv[y][x >> 3] >> (7 - (x & 7))) & 1); o += packbits_n(row, g_file + o, CW); }
    } else
    for (int y = 0; y < CH; y++) o += packbits(cv[y], g_file + o);
    if (HOpenDF(g_vref, g_dir, g_name, 3, &ref)) return 0;
    SetEOF(ref, 0); long c = o; short e = FSWrite(ref, &c, g_file); FSClose(ref);
    if (e) return 0;
    g_dirty = 0; return 1;
}
static int read_file(short vref, long dir, const unsigned char* name) {
    short ref; if (HOpenDF(vref, dir, name, 1, &ref)) return 0;
    long eof = 0; GetEOF(ref, &eof); if (eof > (long)sizeof g_file) eof = sizeof g_file;
    long c = eof; FSRead(ref, &c, g_file); FSClose(ref);
    if (c < 512) return 0;
    int is8 = g_file[0x134] == 'L' && g_file[0x135] == 'Z' && g_file[0x136] == 'M' && g_file[0x137] == 'P' && g_file[0x139] == 8;
    if (g_file[0x134] == 'L' && g_file[0x139] == 24) return 0;                 /* 24-bit documents wait for colour support */
    if (is8 && (g_file[0x13A] << 8 | g_file[0x13B]) != CW) return 0;           /* only the standard size so far */
    copy_cv(undo_cv, cv); g_canUndo = 1; clear_buf(cv);
    g_format = is8 ? 1 : 0;
    long i = 512;
    if (is8) {
        const unsigned char* pal = g_file + 512; i = 512 + 768;
        for (int y = 0; y < CH && i < c; y++) {
            int x = 0;
            while (x < CW && i < c) {
                signed char n = (signed char)g_file[i++]; int cnt; unsigned char v = 0; int lit = 0;
                if (n >= 0) { cnt = n + 1; lit = 1; } else if (n != -128 && i < c) { cnt = 1 - n; v = g_file[i++]; } else continue;
                for (int k = 0; k < cnt && x < CW; k++, x++) {
                    unsigned char idx = lit ? (i < c ? g_file[i++] : 0) : v;
                    int lum = pal[idx * 3] * 3 + pal[idx * 3 + 1] * 6 + pal[idx * 3 + 2];
                    if (lum < 1280) setpix(x, y, 1);
                }
            }
        }
        return 1;
    }
    for (int y = 0; y < CH && i < c; y++) {
        int x = 0;
        while (x < CRB && i < c) {
            signed char n = (signed char)g_file[i++];
            if (n >= 0) { for (int k = 0; k <= n && x < CRB && i < c; k++) cv[y][x++] = g_file[i++]; }
            else if (n != -128 && i < c) { unsigned char v = g_file[i++]; for (int k = 0; k <= -n && x < CRB; k++) cv[y][x++] = v; }
        }
    }
    return 1;
}
static void set_title(void) { SetWTitle(g_win, g_name); }
static int save_as(void) {
    StandardFileReply r; struct { const void* prompt; const void* name; StandardFileReply* reply; const void* labels; long selected; long chosen; } pa;
    pa.prompt = ps("Save Paint document as:"); pa.name = g_name; pa.reply = &r; pa.labels = ps("MacPaint;256 Colors"); pa.selected = g_format; pa.chosen = 0;
    long chosen = LZStandardPutFormat(&pa);
    if (!r.sfGood) return 0;
    int oldFormat = g_format; g_format = chosen == 1 ? 1 : 0;
    if (!r.sfReplacing) HCreate(r.sfFile.vRefNum, r.sfFile.parID, r.sfFile.name, FOURCC('M','P','N','T'), g_format ? FOURCC('P','N','T','8') : FOURCC('P','N','T','G'));
    short ov = g_vref; long od = g_dir; unsigned char on[34]; pcopy(on, g_name);
    g_vref = r.sfFile.vRefNum; g_dir = r.sfFile.parID; pcopy(g_name, r.sfFile.name);
    if (!write_file()) { g_vref = ov; g_dir = od; pcopy(g_name, on); g_format = oldFormat; SysBeep(1); return 0; }
    g_hasFile = 1; set_title(); return 1;
}
static int save_doc(void) { return g_hasFile ? (write_file() ? 1 : (SysBeep(1), 0)) : save_as(); }
static int confirm_discard(void) {                                           /* 0: the user cancelled */
    if (!g_dirty) return 1;
    unsigned char m[96]; int n = 0; const char* a = "Save changes to \xD2"; while (*a) m[1 + n++] = (unsigned char)*a++;
    for (int i = 1; i <= g_name[0] && n < 70; i++) m[1 + n++] = g_name[i];
    a = "\xD3 before closing?"; while (*a) m[1 + n++] = (unsigned char)*a++;
    m[0] = (unsigned char)n;
    short r = LZConfirm3(m);
    if (r == 2) return 0;
    if (r == 1 && !save_doc()) return 0;
    return 1;
}
static void new_doc(void) { g_sel = 0; copy_cv(undo_cv, cv); g_canUndo = 1; clear_buf(cv); g_dirty = 0; g_hasFile = 0; g_format = 0; pcopy(g_name, ps("Untitled")); set_title(); blit(); }
static void open_doc(short vref, long dir, const unsigned char* name) {
    g_sel = 0;
    if (!confirm_discard()) return;
    if (!read_file(vref, dir, name)) { SysBeep(1); return; }
    g_vref = vref; g_dir = dir; pcopy(g_name, name); g_hasFile = 1; g_dirty = 0; g_sx = g_sy = 0; set_title(); layout();
}

/* ---- menus and the event loop --------------------------------------------------------------------------------------------------- */
static long g_menu[2];
static void build_menus(void) {
    g_menu[0] = NewMenu(mFile, ps("File")); AppendMenu(g_menu[0], ps("New/N;Open\xC9/O;(-;Close/W;Save/S;Save As\xC9;(-;Quit/Q"));
    g_menu[1] = NewMenu(mEdit, ps("Edit")); AppendMenu(g_menu[1], ps("Undo/Z;(-;Cut/X;Copy/C;Paste/V;Clear;(-;Invert;Clear Canvas"));
    InsertMenu(g_menu[0], 0); InsertMenu(g_menu[1], 0); DrawMenuBar();
}
static void adjust_menus(void) { for (int i = eCut; i <= eClearSel; i++) { if (i == ePaste || g_sel) EnableItem(g_menu[1], (short)i); else DisableItem(g_menu[1], (short)i); } if (g_canUndo) EnableItem(g_menu[1], eUndo); else DisableItem(g_menu[1], eUndo); if (g_dirty || !g_hasFile) EnableItem(g_menu[0], fSave); else DisableItem(g_menu[0], fSave); }
static void snapshot(void) { copy_cv(undo_cv, cv); g_canUndo = 1; }
static void show_about(void) {
    if (g_about) { SelectWindow(g_about); return; }
    Rect b = { 120, 170, 250, 450 };
    g_about = NewWindow(0, &b, ps(""), 1, 1, (void*)-1, 0, 0);
}
static void draw_about(void) {
    Rect pr; GetWindowPortBounds(g_about, &pr); SetPort(g_about); EraseRect(&pr);
    TextFont(0); TextSize(12); MoveTo(20, 34); DrawString(ps("MacPaint"));
    TextFont(3); MoveTo(20, 60); DrawString(ps("Draw with a one-bit canvas, 576 x 720."));
    MoveTo(20, 80); DrawString(ps("Runs as a ring-3 application."));
    MoveTo(20, 112); DrawString(ps("Click to close."));
}
/* ---- the Clipboard: the selection goes out as a one-bit PICT (PackBitsRect), a PICT comes back in as a lifted selection ------------ */
#define PICTMAX (128 * 1024)
#define kPICT FOURCC('P','I','C','T')
typedef struct ScrapCall { long ref, item, type, size, index; unsigned long long data; long flags; } ScrapCall;
typedef struct PictArgs { const void* pict; long len; long w, h; unsigned long long out; } PictArgs;
static unsigned char g_clip[PICTMAX];
static unsigned g_px[256 * 1024];                                            /* a pasted picture's pixels (the decoder's own limit is this many) */
static void w16(unsigned char* p, unsigned v) { p[0] = (unsigned char)(v >> 8); p[1] = (unsigned char)v; }
static int sel_value(int x, int y) { return mget(sel_mask, x, y) ? (g_sel == 2 ? mget(fl_cv, x, y) : getpix(x, y)) : 0; }   /* a lasso leaves what it did not take white */
static long build_pict(void) {                                               /* the selection as a PICT in g_clip; its length, 0 when it does not fit */
    int w = g_sr - g_sl + 1, h = g_sb - g_st + 1, rb = (w + 15) / 16 * 2;
    unsigned char* p = g_clip + 10; static unsigned char row[CRB + 2], packed[CRB * 2 + 8];
    w16(p, 0x0011); w16(p + 2, 0x02FF); p += 4;                              /* version 2 */
    w16(p, 0x0C00); p += 2; w16(p, 0xFFFE); w16(p + 2, 0); w16(p + 4, 0x0048); w16(p + 6, 0); w16(p + 8, 0x0048); w16(p + 10, 0);
    w16(p + 12, 0); w16(p + 14, 0); w16(p + 16, (unsigned)h); w16(p + 18, (unsigned)w); w16(p + 20, 0); w16(p + 22, 0); p += 24;
    w16(p, 0x0098); p += 2;                                                  /* PackBitsRect: a pixel map of one bit, black is 1 */
    w16(p, 0x8000u | (unsigned)rb); w16(p + 2, 0); w16(p + 4, 0); w16(p + 6, (unsigned)h); w16(p + 8, (unsigned)w);
    for (int i = 10; i < 46; i++) p[i] = 0;
    w16(p + 18, 0x0048); w16(p + 22, 0x0048); w16(p + 28, 1); w16(p + 30, 1); w16(p + 32, 1); p += 46;
    w16(p, 0); w16(p + 2, 0); w16(p + 4, 0); w16(p + 6, 1); p += 8;          /* the colour table: white, black */
    w16(p, 0); w16(p + 2, 0xFFFF); w16(p + 4, 0xFFFF); w16(p + 6, 0xFFFF); p += 8;
    w16(p, 1); w16(p + 2, 0); w16(p + 4, 0); w16(p + 6, 0); p += 8;
    w16(p, 0); w16(p + 2, 0); w16(p + 4, (unsigned)h); w16(p + 6, (unsigned)w); p += 8;     /* srcRect */
    w16(p, 0); w16(p + 2, 0); w16(p + 4, (unsigned)h); w16(p + 6, (unsigned)w); p += 8;     /* dstRect */
    w16(p, 0); p += 2;                                                       /* srcCopy */
    for (int y = 0; y < h; y++) {
        for (int i = 0; i < rb; i++) row[i] = 0;
        for (int x = 0; x < w; x++) if (sel_value(g_sl + x, g_st + y)) row[x >> 3] |= (unsigned char)(0x80 >> (x & 7));
        if (rb < 8) { for (int i = 0; i < rb; i++) *p++ = row[i]; continue; }
        long n = packbits_n(row, packed, rb);
        if (p + n + 8 > g_clip + PICTMAX) return 0;
        *p++ = (unsigned char)n; for (long i = 0; i < n; i++) *p++ = packed[i];
    }
    if ((p - g_clip) & 1) *p++ = 0;
    w16(p, 0x00FF); p += 2;                                                  /* EndPic */
    long len = (long)(p - g_clip);
    w16(g_clip, (unsigned)(len & 0xFFFF)); w16(g_clip + 2, 0); w16(g_clip + 4, 0); w16(g_clip + 6, (unsigned)h); w16(g_clip + 8, (unsigned)w);
    return len;
}
static void sel_delete(void) {                                               /* what was selected is gone (a lifted one simply is not put down) */
    if (!g_sel) return;
    if (g_sel == 2) copy_cv(cv, base_cv);
    else { snapshot(); g_dirty = 1; for (int y = g_st; y <= g_sb; y++) for (int x = g_sl; x <= g_sr; x++) if (mget(sel_mask, x, y)) setpix(x, y, 0); }
    g_sel = 0; blit();
}
static void do_copy(void) {
    if (!g_sel) { SysBeep(1); return; }
    long len = build_pict();
    ScrapCall c = { 0, 0, 0, 0, 0, 0, 0 };
    if (len <= 0) { SysBeep(1); return; }
    LZScrap(1, &c);                                                          /* the old Clipboard goes */
    c.type = (long)kPICT; c.size = len; c.data = (unsigned long long)(unsigned long)g_clip;
    if (LZScrap(2, &c) != 0) SysBeep(1);
}
static void do_cut(void) { if (!g_sel) { SysBeep(1); return; } do_copy(); sel_delete(); }
static unsigned be16r(const unsigned char* d) { return (unsigned)d[0] << 8 | d[1]; }
static void do_paste(void) {                                                 /* the Clipboard's picture, lifted, at the top left of what the window shows */
    ScrapCall c = { 0, 0, (long)kPICT, PICTMAX, 0, (unsigned long long)(unsigned long)g_clip, 0 };
    long len = LZScrap(3, &c);
    if (len < 40 || len > PICTMAX) { SysBeep(1); return; }
    int pw = (int)be16r(g_clip + 8) - (int)be16r(g_clip + 4), ph = (int)be16r(g_clip + 6) - (int)be16r(g_clip + 2);
    if (pw < 1 || ph < 1) { SysBeep(1); return; }
    int dw = pw, dh = ph;
    if (dw > CW || dh > CH) { if ((long)CW * ph <= (long)CH * pw) { dw = CW; dh = (int)((long)ph * CW / pw); } else { dh = CH; dw = (int)((long)pw * CH / ph); } }
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    if ((long)dw * dh > (long)(sizeof g_px / sizeof *g_px)) { SysBeep(1); return; }
    PictArgs a = { g_clip, len, dw, dh, (unsigned long long)(unsigned long)g_px };
    if (LZPictPixels(&a) < 0) { SysBeep(1); return; }
    sel_drop();
    int ox = g_sx, oy = g_sy; if (ox + dw > CW) ox = CW - dw; if (oy + dh > CH) oy = CH - dh;
    snapshot(); g_dirty = 1;
    copy_cv(base_cv, cv); clear_buf(fl_cv); clear_buf(sel_mask);
    for (int y = 0; y < dh; y++) for (int x = 0; x < dw; x++) {
        unsigned px = g_px[y * dw + x]; int lum = (int)((((px >> 16) & 255) * 30 + ((px >> 8) & 255) * 59 + (px & 255) * 11) / 100);
        int cx = ox + x, cy = oy + y; sel_mask[cy][cx >> 3] |= (unsigned char)(0x80 >> (cx & 7));
        if (lum < 128) fl_cv[cy][cx >> 3] |= (unsigned char)(0x80 >> (cx & 7));
    }
    g_sl = ox; g_st = oy; g_sr = ox + dw - 1; g_sb = oy + dh - 1; g_sox = g_soy = 0; g_sel = 2;
    sel_compose(); blit();
}

static void do_menu(long r) {
    short m = (short)(r >> 16), i = (short)(r & 0xFFFF); if (!m || !i) return;
    if (m == 128) { if (i == 2) show_about(); return; }                     /* the Apple menu's leased slot: "About MacPaint" */
    if (m == mFile) {
        if (i == fNew) { if (confirm_discard()) new_doc(); }
        else if (i == fOpen) { unsigned long t[2] = { FOURCC('P','N','T','G'), FOURCC('P','N','T','8') }; StandardFileReply sf; LZStandardGetFile(t, 2, &sf); if (sf.sfGood) open_doc(sf.sfFile.vRefNum, sf.sfFile.parID, sf.sfFile.name); }
        else if (i == fClose || i == fQuit) { if (confirm_discard()) g_quit = 1; }
        else if (i == fSave) save_doc();
        else if (i == fSaveAs) save_as();
    } else if (m == mEdit) {
        if (i == eUndo && g_canUndo) { g_sel = 0; static unsigned char tmp[CH][CRB]; copy_cv(tmp, cv); copy_cv(cv, undo_cv); copy_cv(undo_cv, tmp); g_dirty = 1; blit(); }
        else if (i == eCut) do_cut();
        else if (i == eCopy) do_copy();
        else if (i == ePaste) do_paste();
        else if (i == eClearSel) sel_delete();
        else if (i == eInvert) { sel_drop(); snapshot(); for (int y = 0; y < CH; y++) for (int x = 0; x < CRB; x++) cv[y][x] = (unsigned char)~cv[y][x]; g_dirty = 1; blit(); }
        else if (i == eClear) { sel_drop(); snapshot(); clear_buf(cv); g_dirty = 1; blit(); }
    }
}
static void paint_drag(Point start) {                                        /* the mouse is down on the canvas: draw until it goes up */
    int x0 = start.h - PALW + g_sx, y0 = start.v + g_sy, lx = x0, ly = y0, tool = g_tool;
    sel_drop();
    snapshot(); g_dirty = 1;
    int pencilBlack = !getpix(x0, y0);                                       /* a pencil draws the opposite of the pixel it began on */
    if (tool == tBucket) { bucket(x0, y0, g_pat); blit(); while (StillDown()) {} return; }
    for (;;) {
        Point p; SetPort(g_win); GetMouse(&p);
        int x = p.h - PALW + g_sx, y = p.v + g_sy;
        if (x != lx || y != ly || lx == x0) {
            if (tool == tPencil) stroke(lx, ly, x, y, 1, 1, pencilBlack ? 1 : 0, 0);
            else if (tool == tBrush) stroke(lx, ly, x, y, 4, 4, g_pat, 0);
            else if (tool == tEraser) stroke(lx, ly, x, y, 8, 8, 0, 0);
            else if (tool == tSpray) { static unsigned seed = 12345; for (int k = 0; k < 14; k++) { seed = seed * 1103515245u + 12345u; int dx = (int)((seed >> 16) % 15) - 7; seed = seed * 1103515245u + 12345u; int dy = (int)((seed >> 16) % 15) - 7; if (dx * dx + dy * dy <= 49) setpix(x + dx, y + dy, 1); } }
            else {                                                           /* a shape: the canvas as it was, then the shape to the pointer */
                copy_cv(cv, undo_cv);
                int l = x0 < x ? x0 : x, r = x0 < x ? x : x0, t = y0 < y ? y0 : y, b = y0 < y ? y : y0;
                if (tool == tLine) stroke(x0, y0, x, y, 1, 1, 1, 1);
                else if (tool == tRect || tool == tFRect) { if (tool == tFRect) fill_rect(l, t, r, b, g_pat); frame_rect(l, t, r, b); }
                else oval(l, t, r, b, tool == tFOval ? g_pat : -1);
            }
            lx = x; ly = y; blit();
        }
        if (!StillDown()) break;
    }
}
static void click(EventRecord* e) {
    void* hit = 0; short part = FindWindow(e->where, &hit);
    Rect drag = { 30, 0, 700, 1400 };
    if (part == 1) { adjust_menus(); long r = MenuSelect(e->where); do_menu(r); HiliteMenu(0); return; }
    if (g_about && hit == g_about) { DisposeWindow(g_about); g_about = 0; return; }
    if (hit != g_win) return;
    if (part == 3) {
        if (FrontWindow() != g_win) { SelectWindow(g_win); return; }
        Point lp = e->where; SetPort(g_win); GlobalToLocal(&lp);
        long c = 0; short cp = FindControl(lp, g_win, &c);
        if (cp && c) {
            short tp = TrackControl(c, lp, 0); int vw, vh; view_size(&vw, &vh);
            long dx = 0, dy = 0, step = 16, pgx = vw > 32 ? vw - 16 : vw, pgy = vh > 32 ? vh - 16 : vh;
            if (c == g_vbar) { if (tp == 20) dy = -step; else if (tp == 21) dy = step; else if (tp == 22) dy = -pgy; else if (tp == 23) dy = pgy; else if (tp == 129) { scroll_to(g_sx, GetControlValue(c)); return; } }
            else           { if (tp == 20) dx = -step; else if (tp == 21) dx = step; else if (tp == 22) dx = -pgx; else if (tp == 23) dx = pgx; else if (tp == 129) { scroll_to(GetControlValue(c), g_sy); return; } }
            scroll_to(g_sx + dx, g_sy + dy); return;
        }
        if (lp.h < PALW) {
            for (int i = 0; i < NTOOLS; i++) { Rect r; cell(i, &r); if (lp.h >= r.left && lp.h < r.right && lp.v >= r.top && lp.v < r.bottom) { g_tool = (short)i; draw_palette(); return; } }
            for (int i = 0; i < 16; i++) { Rect r; pcell(i, &r); if (lp.h >= r.left && lp.h < r.right && lp.v >= r.top && lp.v < r.bottom) { g_pat = (short)i; draw_palette(); return; } }
            return;
        }
        if (g_tool == tLasso || g_tool == tMarquee) { select_drag(lp, (e->modifiers & 0x800) != 0); return; }
        paint_drag(lp);
    }
    else if (part == 6) { if (TrackGoAway(g_win, e->where) && confirm_discard()) g_quit = 1; }
    else if (part == 4) { if (FrontWindow() != g_win) SelectWindow(g_win); DragWindow(g_win, e->where, &drag); }
    else if (part == 5) { if (FrontWindow() != g_win) SelectWindow(g_win); Rect lim = { 160, 240, 760, 1400 }; long sz = GrowWindow(g_win, e->where, &lim); if (sz) { SizeWindow(g_win, (short)(sz & 0xFFFF), (short)(sz >> 16), 1); layout(); } }
    else if (part == 7 || part == 8) { if (FrontWindow() != g_win) SelectWindow(g_win); if (TrackBox(g_win, e->where, part)) { ZoomWindow(g_win, part, 1); layout(); } }
    else if (part == 20) { if (TrackBox(g_win, e->where, part)) { LZShadeWindow(g_win); layout(); } }
}

int user_main(long arg) {
    (void)arg;
    Rect b = { 50, 40, 450, 640 };
    g_win = NewWindow(0, &b, ps("Untitled"), 1, 8, (void*)-1, 1, 0);
    if (!g_win) return 1;
    pcopy(g_name, ps("Untitled"));
    build_menus(); layout();
    { long od[2]; unsigned char on[34]; if (LZGetOpenDoc(od, on) > 0) open_doc((short)od[0], od[1], on); }
    while (!g_quit) {
        EventRecord e;
        { long od[2]; unsigned char on[34]; if (LZGetOpenDoc(od, on) > 0) { SelectWindow(g_win); open_doc((short)od[0], od[1], on); } }   /* a document the Finder handed us while running */
        if (!WaitNextEvent(0xFFFF, &e, 4, 0) || !e.what) continue;
        if (e.what == 15 && (e.message >> 24) == 0xFD) { adjust_menus(); do_menu((long)((((e.message >> 12) & 0xFFF) << 16) | (e.message & 0xFFF))); HiliteMenu(0); }   /* a choice from the system's menu bar */
        else if (e.what == 1) click(&e);
        else if (e.what == 3 || e.what == 5) {
            char ch = (char)(e.message & 0xFF);
            if (e.modifiers & 0x100) { if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32); adjust_menus(); long r = MenuKey(ch); if (r) { do_menu(r); HiliteMenu(0); } }
        }
        else if (e.what == 6 && g_about && (void*)e.message == g_about) { BeginUpdate(g_about); draw_about(); EndUpdate(g_about); }
        else if (e.what == 6 && (void*)e.message == g_win) {
            Rect pr; BeginUpdate(g_win); SetPort(g_win); GetWindowPortBounds(g_win, &pr); EraseRect(&pr);
            draw_palette(); blit(); DrawControls(g_win); DrawGrowIcon(g_win); EndUpdate(g_win);
        }
    }
    DisposeWindow(g_win);
    return 0;
}
