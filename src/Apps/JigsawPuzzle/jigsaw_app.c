/*
 * Jigsaw Puzzle as a ring-3 application: an LO64 PEF fragment, the data fork of "Apple Menu Items/Jigsaw Puzzle" ('APPL' 'jigz').
 * Original code written against the Toolbox as the kernel exports it to user processes (include/Platform/UserAPI.h); it is the
 * successor of the sliding-tile puzzle desk accessory, and like a desk accessory it lives in the Apple menu.
 *
 * A picture is cut into jigsaw pieces: Start New Puzzle asks for a piece size, breaks the picture up and scatters the pieces
 * around the board. Dragging a piece moves it with every piece it is joined to; let go close to its place on the board and
 * it is fastened there, let go close to a neighbour that belongs next to it and the two are joined.
 * The picture comes from the application's own resources, from the Clipboard (Paste), from a PICT file (File > Open, or a
 * picture file dropped on the application's icon in the Finder), and Clear brings the first one back.
 *
 * Pieces are cut once into pixel buffers (a piece with its tabs, the blanks of its neighbours' tabs cut out) and drawn
 * through one call that takes pixels, in horizontal bands put together in memory first, so a piece moves without flicker.
 */
#include "SystemTypes.h"
#include "UserMain.h"
#include "Platform/UserAPI.h"
#include "Platform/UserResourceManager.h"

#define kPICT     FOURCC('P','I','C','T')
#define kCLUT     FOURCC('c','l','u','t')
#define kSND      FOURCC('s','n','d',' ')
enum { sndScatter = 128, sndJoin, sndWin };                  /* the sounds of the application's resources */
#define MARGIN    48                               /* the room around the picture: the window is only a little larger than it */
#define MINWINW   300
#define IMGW      360                              /* the largest picture (a bigger one is shrunk to fit) */
#define IMGH      240
#define MAXC      12
#define MAXR      9
#define MAXP      100
#define POOLMAX   360000                           /* pixels of all the cut pieces */
#define BANDH     48
#define SNAP      8                                /* how close is close enough to fasten or join, in pixels */
#define PICTMAX   (256 * 1024)
#define NCOLORS   36
#define kJIGS     FOURCC('J','I','G','S')       /* a saved puzzle's file type; the creator is 'jigz' */
#define kJGSW     0x4A475357u                     /* 'JGSW': the start of a saved puzzle */
#define SRCMAX    (128 * 1024)                    /* the picture's own bytes, kept for Copy and for Save */

enum { mFile = 300, mEdit, mOptions };
enum { fOpen = 1, fSave, fSaveAs, fClose = 5, fQuit };
enum { eUndo = 1, eCut = 3, eCopy, ePaste, eClear };
enum { oStart = 1, oColor, oShow = 4, oSolve };
enum { uNone, uMove, uPaste, uOpen, uClear };

typedef struct Piece {
    short x, y;                                    /* the piece's cell origin, in the window */
    short group;                                   /* pieces with the same group move together */
    short bx, by, bw, bh;                          /* its pixel buffer, relative to the cell origin */
    int   off;                                     /* where the buffer starts in the pool */
    unsigned char col, row, locked;
} Piece;

typedef struct Puzzle {
    int broken;                                    /* the picture is in pieces */
    int iw, ih;                                    /* the picture's size */
    int size;                                      /* 0 small, 1 medium, 2 large */
    int cols, rows, n;
    unsigned seed;                                 /* the shapes of the tabs */
    short order[MAXP];                             /* back to front */
    Piece p[MAXP];
} Puzzle;

static Puzzle   g_pz, g_undo;
static int      g_undoKind, g_undoIsRedo;
static unsigned g_img[IMGW * IMGH], g_undoImg[IMGW * IMGH];
static unsigned g_pool[POOLMAX];
static unsigned g_band[(IMGW + 2 * MARGIN) * BANDH];
static int      g_ww = MINWINW, g_wh = 200, g_bx = MARGIN, g_by = MARGIN;   /* the window's content, and where the picture goes together in it */
static unsigned char g_mask[32768];
static signed char g_sv[MAXR][MAXC], g_sh[MAXR][MAXC];    /* the tab (+1: from the left / upper piece, -1: from the right / lower) of each inner edge */
static int      g_u, g_hr, g_hc, g_nw;             /* the tab's measures, from the piece size */
static unsigned g_bg = 0xFF779477;                 /* the background colour */
static unsigned g_colors[NCOLORS];
static unsigned char g_src[SRCMAX], g_undoSrc[SRCMAX];   /* the PICT the picture came from */
static long     g_srcLen, g_undoSrcLen;
static int      g_dirty, g_hasFile;                /* the puzzle has changed since it was saved; it has a file */
static short    g_vref; static long g_dir; static unsigned char g_name[34];
static unsigned char g_clip[PICTMAX + 1024];       /* the Clipboard's picture, or a file's bytes */
static short    g_appRef;                          /* the application's own resource file, 0 if it did not open */
static void*    g_win; static void* g_about; static void* g_show;
static long     g_menu[3];
static int      g_quit;
static unsigned g_rng = 2463534242u, g_when;

typedef struct ScrapCall { long ref, item, type, size, index; unsigned long long data; long flags; } ScrapCall;
typedef struct PictArgs { const void* pict; long len; long w, h; unsigned long long out; } PictArgs;
typedef struct PixArgs { unsigned long long px; long w, h, x, y; unsigned long solid; Rect clip; } PixArgs;

static unsigned char g_ps[4][256]; static int g_psi;
static ConstStr255Param ps(const char* s) { unsigned char* p = g_ps[g_psi++ & 3]; int n = 0; while (s[n] && n < 255) { p[1 + n] = (unsigned char)s[n]; n++; } p[0] = (unsigned char)n; return p; }
static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }
static int iabs(int a) { return a < 0 ? -a : a; }
static unsigned rnd(void) { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5; return g_rng; }
static unsigned be16(const unsigned char* p) { return ((unsigned)p[0] << 8) | p[1]; }

static void fix_menus(void);

static void puzzle_copy(Puzzle* to, const Puzzle* from) {            /* by hand: a program here has no memcpy of its own */
    unsigned char* d = (unsigned char*)to; const unsigned char* c = (const unsigned char*)from;
    for (unsigned long i = 0; i < sizeof(Puzzle); i++) d[i] = c[i];
}

static void play(int id) {                                           /* one of the application's sounds; none if the resources lack it */
    if (!g_appRef) return;
    UseResFile(g_appRef);
    char** h = Get1Resource(kSND, (short)id);
    if (!h) return;
    long len = GetHandleSize(h);
    if (len > 0) LZPlaySound(*h, len);
    ReleaseResource(h);
}

/* ---- the shapes ---------------------------------------------------------------------------------------------------------- */
static int cell_x(int c) { return c * g_pz.iw / g_pz.cols; }       /* the cell grid, in picture coordinates */
static int cell_y(int r) { return r * g_pz.ih / g_pz.rows; }

static void make_signs(void) {                                      /* the same tabs for the same seed: an Undo can cut the pieces again */
    unsigned save = g_rng; g_rng = g_pz.seed | 1;
    for (int r = 0; r < MAXR; r++) for (int c = 0; c < MAXC; c++) { g_sv[r][c] = (rnd() & 0x100) ? 1 : -1; g_sh[r][c] = (rnd() & 0x100) ? 1 : -1; }
    g_rng = save;
    int m = imin(cell_x(1), cell_y(1)); g_u = imax(3, m / 8);
    g_hr = g_u * 13 / 10; g_hc = g_u * 16 / 10; g_nw = imax(1, g_u * 6 / 10);
}
static int edge_right(int c, int r)  { return c < g_pz.cols - 1 ? g_sv[r][c] : 0; }
static int edge_left(int c, int r)   { return c > 0 ? -g_sv[r][c - 1] : 0; }
static int edge_bottom(int c, int r) { return r < g_pz.rows - 1 ? g_sh[r][c] : 0; }
static int edge_top(int c, int r)    { return r > 0 ? -g_sh[r - 1][c] : 0; }

static int in_knob(int sgn, int t, int d) {                          /* is (t along the edge, d out from it) inside the tab (sgn > 0) or the blank (sgn < 0)? */
    int dd;
    if (sgn > 0) { if (d < 0) return 0; dd = d; } else { if (d >= 0) return 0; dd = -d - 1; }
    if (t >= -g_nw && t <= g_nw && dd <= g_hc) return 1;
    int dy = dd - g_hc;
    return t * t + dy * dy <= g_hr * g_hr;
}
static int in_shape(int c, int r, int ix, int iy) {                  /* does this picture pixel belong to piece (c, r)? */
    int x0 = cell_x(c), x1 = cell_x(c + 1), y0 = cell_y(r), y1 = cell_y(r + 1);
    int xm = (x0 + x1) / 2, ym = (y0 + y1) / 2;
    int in = ix >= x0 && ix < x1 && iy >= y0 && iy < y1;
    int s;
    s = edge_right(c, r);  if (s && in_knob(s, iy - ym, ix - x1))      in = s > 0;
    s = edge_left(c, r);   if (s && in_knob(s, iy - ym, x0 - 1 - ix))  in = s > 0;
    s = edge_bottom(c, r); if (s && in_knob(s, ix - xm, iy - y1))      in = s > 0;
    s = edge_top(c, r);    if (s && in_knob(s, ix - xm, y0 - 1 - iy))  in = s > 0;
    return in;
}
static unsigned shade(unsigned c) {                                  /* an edge pixel: darker */
    return 0xFF000000u | ((((c >> 16) & 0xFF) * 5 / 8) << 16) | ((((c >> 8) & 0xFF) * 5 / 8) << 8) | ((c & 0xFF) * 5 / 8);
}
static int cut_piece(Piece* p, int* used) {                          /* its pixels into the pool; 0 when there is no room */
    int c = p->col, r = p->row, pad = g_hc + 2 * g_hr + 2;
    int x0 = cell_x(c), y0 = cell_y(r);
    int ax = imax(0, x0 - pad), ay = imax(0, y0 - pad);
    int bx = imin(g_pz.iw, cell_x(c + 1) + pad), by = imin(g_pz.ih, cell_y(r + 1) + pad);
    int w = bx - ax, h = by - ay;
    if (w * h > (int)sizeof g_mask || *used + w * h > POOLMAX) return 0;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) g_mask[y * w + x] = (unsigned char)in_shape(c, r, ax + x, ay + y);
    p->bx = (short)(ax - x0); p->by = (short)(ay - y0); p->bw = (short)w; p->bh = (short)h; p->off = *used;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        unsigned px = 0;
        if (g_mask[y * w + x]) {
            px = g_img[(ay + y) * g_pz.iw + ax + x] | 0xFF000000u;       /* a piece is solid whatever the picture says */
            int edge = (x == 0 || !g_mask[y * w + x - 1]) || (x == w - 1 || !g_mask[y * w + x + 1]) || (y == 0 || !g_mask[(y - 1) * w + x]) || (y == h - 1 || !g_mask[(y + 1) * w + x]);
            if (edge && !(x == 0 && ax == 0) && !(y == 0 && ay == 0)) px = shade(px);
        }
        g_pool[*used + y * w + x] = px;
    }
    *used += w * h;
    return 1;
}
static int cut_all(void) {                                           /* every piece's pixels; 0 when the pool is too small */
    int used = 0;
    make_signs();
    for (int i = 0; i < g_pz.n; i++) if (!cut_piece(&g_pz.p[i], &used)) return 0;
    return 1;
}

/* ---- the picture ----------------------------------------------------------------------------------------------------------- */
static int load_pict(const unsigned char* d, long len) {             /* a picture from these bytes into g_img, fitted to the board's largest size; 0 if it is not one we can read */
    if (len < 40 || len > PICTMAX) return 0;
    int pw = (int)be16(d + 8) - (int)be16(d + 4), ph = (int)be16(d + 6) - (int)be16(d + 2);
    if (pw < 8 || ph < 8) return 0;
    int dw = pw, dh = ph;
    if (dw > IMGW || dh > IMGH) {
        if ((long)IMGW * ph <= (long)IMGH * pw) { dw = IMGW; dh = (int)((long)ph * IMGW / pw); } else { dh = IMGH; dw = (int)((long)pw * IMGH / ph); }
    }
    if (dw < 8 || dh < 8) return 0;
    PictArgs a = { d, len, dw, dh, (unsigned long long)(unsigned long)g_img };
    if (LZPictPixels(&a) < 0) return 0;
    g_pz.iw = dw; g_pz.ih = dh;
    if (len <= SRCMAX) { for (long i = 0; i < len; i++) g_src[i] = d[i]; g_srcLen = len; } else g_srcLen = 0;
    return 1;
}
static void make_default(void) {                                     /* no picture in the resources: a sky and a hill */
    g_pz.iw = 360; g_pz.ih = 200;
    for (int y = 0; y < g_pz.ih; y++) for (int x = 0; x < g_pz.iw; x++) {
        int hill = g_pz.ih * 3 / 5 + (int)((x - 180) * (x - 180) / 400);
        unsigned r, g, b;
        if (y > hill) { r = 40; g = (unsigned)(110 + (y - hill)); b = 50; }
        else { r = (unsigned)(90 + y / 2); g = (unsigned)(140 + y / 2); b = 230; }
        g_img[y * g_pz.iw + x] = 0xFF000000u | (imin((int)r, 255) << 16) | (imin((int)g, 255) << 8) | (unsigned)imin((int)b, 255);
    }
}
static void default_picture(void) {                                  /* the picture of the application's own resources, or a plain one */
    g_pz.broken = 0; g_pz.n = 0;
    if (g_appRef) {
        UseResFile(g_appRef);
        char** h = Get1Resource(kPICT, 128);
        if (h) {
            long len = GetHandleSize(h);
            if (len > 0 && len <= PICTMAX) { for (long i = 0; i < len; i++) g_clip[i] = (unsigned char)(*h)[i]; if (load_pict(g_clip, len)) { ReleaseResource(h); return; } }
            ReleaseResource(h);
        }
    }
    make_default();
}
static void load_colors(void) {                                      /* the background choices: the colour table of the resources, or a few greys */
    for (int i = 0; i < NCOLORS; i++) { unsigned v = (unsigned)(40 + i * 6); g_colors[i] = 0xFF000000u | (v << 16) | (v << 8) | v; }
    if (!g_appRef) return;
    UseResFile(g_appRef);
    char** h = Get1Resource(kCLUT, 128);
    if (!h) return;
    long len = GetHandleSize(h);
    for (int i = 0; i < NCOLORS && 8 + 8 * (i + 1) <= len; i++) {
        const unsigned char* e = (const unsigned char*)*h + 8 + 8 * i;
        g_colors[i] = 0xFF000000u | ((unsigned)e[2] << 16) | ((unsigned)e[4] << 8) | e[6];
    }
    ReleaseResource(h);
    g_bg = g_colors[2];
}

/* ---- drawing ----------------------------------------------------------------------------------------------------------------- */
static void piece_rect(const Piece* p, Rect* r) {
    r->left = (short)(p->x + p->bx); r->top = (short)(p->y + p->by); r->right = (short)(r->left + p->bw); r->bottom = (short)(r->top + p->bh);
}
static void paint_band(int left, int top, int width, int rows) {     /* the window's pixels of this band, put together in memory */
    unsigned bg = g_bg, light = 0xFF000000u | ((((bg >> 16) & 0xFF) + 255) / 2 << 16) | ((((bg >> 8) & 0xFF) + 255) / 2 << 8) | (((bg & 0xFF) + 255) / 2), dark = shade(bg);
    for (int i = 0; i < width * rows; i++) g_band[i] = bg;
    int bl = g_bx, bt = g_by, br = g_bx + g_pz.iw, bb = g_by + g_pz.ih;
    for (int y = 0; y < rows; y++) {
        int wy = top + y;
        if (wy < bt - 1 || wy > bb) continue;
        for (int x = 0; x < width; x++) {
            int wx = left + x;
            if (wx < bl - 1 || wx > br) continue;
            if (wx == bl - 1 || wx == br || wy == bt - 1 || wy == bb) g_band[y * width + x] = dark;
            else g_band[y * width + x] = g_pz.broken ? light : g_img[(wy - bt) * g_pz.iw + (wx - bl)];
        }
    }
    if (!g_pz.broken) return;
    for (int k = 0; k < g_pz.n; k++) {
        const Piece* p = &g_pz.p[g_pz.order[k]]; Rect pr; piece_rect(p, &pr);
        int x0 = imax(pr.left, left), x1 = imin(pr.right, left + width), y0 = imax(pr.top, top), y1 = imin(pr.bottom, top + rows);
        for (int wy = y0; wy < y1; wy++) {
            const unsigned* src = &g_pool[p->off + (wy - pr.top) * p->bw - pr.left];
            for (int wx = x0; wx < x1; wx++) if (src[wx] >> 24) g_band[(wy - top) * width + (wx - left)] = src[wx];
        }
    }
}
static void paint_rect(int left, int top, int right, int bottom) {  /* the window's content in this rectangle (window coordinates), through the band buffer */
    left = imax(left, 0); top = imax(top, 0); right = imin(right, g_ww); bottom = imin(bottom, g_wh);
    if (right <= left || bottom <= top || !g_win) return;
    SetPort(g_win);
    for (int y = top; y < bottom; y += BANDH) {
        int rows = imin(BANDH, bottom - y);
        paint_band(left, y, right - left, rows);
        PixArgs a = { (unsigned long long)(unsigned long)g_band, right - left, rows, left, y, 0, { 0, 0, 0, 0 } };
        LZDrawPixels(&a);
    }
}
static void set_title(void);
static void sync_window(int resize) {                                  /* the window fits the picture, with the picture in the middle */
    int w = imax(MINWINW, g_pz.iw + 2 * MARGIN), h = g_pz.ih + 2 * MARGIN;
    if (w == g_ww && h == g_wh && g_bx == (w - g_pz.iw) / 2) return;
    g_ww = w; g_wh = h; g_bx = (w - g_pz.iw) / 2; g_by = MARGIN;
    if (!resize || !g_win) return;
    long pos = LZWinPos(g_win);                                         /* a window is made again, in the same place, at its new size */
    short left = pos < 0 ? 140 : (short)(pos >> 16), top = pos < 0 ? 36 : (short)(pos & 0xFFFF);
    DisposeWindow(g_win);
    Rect b = { top, left, (short)(top + g_wh + 25), (short)(left + g_ww + 12) };
    g_win = NewWindow(0, &b, ps("Jigsaw Puzzle"), 1, 4, (void*)-1, 1, 0);
    if (g_win) { SetPort(g_win); set_title(); }
}
static void paint_all(void) { sync_window(1);  paint_rect(0, 0, g_ww, g_wh); }

/* ---- the pieces ----------------------------------------------------------------------------------------------------------- */
static int home_x(const Piece* p) { return g_bx + cell_x(p->col); }
static int home_y(const Piece* p) { return g_by + cell_y(p->row); }

static void to_front(int group) {                                    /* the pieces of this group, in their order, on top */
    short tmp[MAXP]; int n = 0;
    for (int k = 0; k < g_pz.n; k++) if (g_pz.p[g_pz.order[k]].group != group) tmp[n++] = g_pz.order[k];
    for (int k = 0; k < g_pz.n; k++) if (g_pz.p[g_pz.order[k]].group == group) tmp[n++] = g_pz.order[k];
    for (int k = 0; k < g_pz.n; k++) g_pz.order[k] = tmp[k];
}
static void fasten_to_back(void) {                                   /* pieces fastened to the board lie under the loose ones */
    short tmp[MAXP]; int n = 0;
    for (int k = 0; k < g_pz.n; k++) if (g_pz.p[g_pz.order[k]].locked) tmp[n++] = g_pz.order[k];
    for (int k = 0; k < g_pz.n; k++) if (!g_pz.p[g_pz.order[k]].locked) tmp[n++] = g_pz.order[k];
    for (int k = 0; k < g_pz.n; k++) g_pz.order[k] = tmp[k];
}
static void group_bounds(int group, Rect* u) {
    u->left = u->top = 32000; u->right = u->bottom = -32000;
    for (int i = 0; i < g_pz.n; i++) if (g_pz.p[i].group == group) {
        Rect r; piece_rect(&g_pz.p[i], &r);
        u->left = (short)imin(u->left, r.left); u->top = (short)imin(u->top, r.top);
        u->right = (short)imax(u->right, r.right); u->bottom = (short)imax(u->bottom, r.bottom);
    }
}
static void move_group(int group, int dx, int dy) { for (int i = 0; i < g_pz.n; i++) if (g_pz.p[i].group == group) { g_pz.p[i].x = (short)(g_pz.p[i].x + dx); g_pz.p[i].y = (short)(g_pz.p[i].y + dy); } }
static void join(int from, int into) { for (int i = 0; i < g_pz.n; i++) if (g_pz.p[i].group == from) g_pz.p[i].group = (short)into; }
static void fasten(int group) { for (int i = 0; i < g_pz.n; i++) if (g_pz.p[i].group == group) g_pz.p[i].locked = 1; }
static int solved(void) { if (!g_pz.broken) return 0; for (int i = 0; i < g_pz.n; i++) if (!g_pz.p[i].locked) return 0; return 1; }

static void settle(int group) {                                      /* a group was let go: fasten it to the board, or join it to what belongs next to it */
    int first = -1;
    for (int i = 0; i < g_pz.n; i++) if (g_pz.p[i].group == group) { first = i; break; }
    if (first < 0) return;
    const Piece* f = &g_pz.p[first];
    int dx = home_x(f) - f->x, dy = home_y(f) - f->y;
    if (iabs(dx) <= SNAP && iabs(dy) <= SNAP) { move_group(group, dx, dy); fasten(group); fasten_to_back(); play(sndJoin); return; }
    for (int again = 1; again;) {
        again = 0;
        for (int i = 0; i < g_pz.n && !again; i++) {
            if (g_pz.p[i].group != group) continue;
            Piece* a = &g_pz.p[i];
            for (int k = 0; k < 4 && !again; k++) {
                int nc = a->col + (k == 0) - (k == 1), nr = a->row + (k == 2) - (k == 3);
                if (nc < 0 || nr < 0 || nc >= g_pz.cols || nr >= g_pz.rows) continue;
                Piece* b = &g_pz.p[nr * g_pz.cols + nc];
                if (b->group == group) continue;
                int ex = b->x - (home_x(b) - home_x(a)), ey = b->y - (home_y(b) - home_y(a));    /* where a belongs, going by b */
                if (iabs(ex - a->x) > SNAP || iabs(ey - a->y) > SNAP) continue;
                move_group(group, ex - a->x, ey - a->y);
                if (b->locked) fasten(group);
                int into = b->group; join(group, into); group = into; again = 1; play(sndJoin);
            }
        }
    }
    fasten_to_back();
}

/* ---- undo ------------------------------------------------------------------------------------------------------------------ */
static void save_undo(int kind) {                                    /* what is about to change, to come back to */
    puzzle_copy(&g_undo, &g_pz); g_undoKind = kind; g_undoIsRedo = 0;
    if (kind != uMove) { for (int i = 0; i < g_pz.iw * g_pz.ih; i++) g_undoImg[i] = g_img[i]; for (long i = 0; i < g_srcLen; i++) g_undoSrc[i] = g_src[i]; g_undoSrcLen = g_srcLen; }
}
static void do_undo(void) {
    if (!g_undoKind) return;
    static Puzzle t; puzzle_copy(&t, &g_pz); puzzle_copy(&g_pz, &g_undo); puzzle_copy(&g_undo, &t);
    if (g_undoKind != uMove) { int n = IMGW * IMGH; for (int i = 0; i < n; i++) { unsigned v = g_img[i]; g_img[i] = g_undoImg[i]; g_undoImg[i] = v; } }
    if (g_undoKind != uMove) { long n = g_srcLen > g_undoSrcLen ? g_srcLen : g_undoSrcLen; for (long i = 0; i < n; i++) { unsigned char v = g_src[i]; g_src[i] = g_undoSrc[i]; g_undoSrc[i] = v; } long l = g_srcLen; g_srcLen = g_undoSrcLen; g_undoSrcLen = l; }
    g_undoIsRedo = !g_undoIsRedo; g_dirty = g_pz.broken;
    if (g_pz.broken && !cut_all()) g_pz.broken = 0;
    paint_all();
}

/* ---- the Clipboard, files, new pictures ------------------------------------------------------------------------------------- */
static int picture_in(const unsigned char* d, long len) {            /* use this picture; 0 (and the old one stays) when it cannot be read */
    int oldw = g_pz.iw, oldh = g_pz.ih;
    if (!load_pict(d, len)) { g_pz.iw = oldw; g_pz.ih = oldh; return 0; }
    g_pz.broken = 0; g_pz.n = 0;
    return 1;
}
static void new_picture(int kind, const unsigned char* d, long len) {
    save_undo(kind);                                                  /* (the new picture is read over the old; if it cannot be, the old comes back) */
    if (kind == uClear) { default_picture(); paint_all(); fix_menus(); return; }
    if (!picture_in(d, len)) { puzzle_copy(&g_pz, &g_undo); for (int i = 0; i < g_pz.iw * g_pz.ih; i++) g_img[i] = g_undoImg[i]; g_undoKind = uNone; SysBeep(1); LZConfirm(ps("The picture could not be used for a puzzle."), ps("OK"), ps("")); return; }
    paint_all(); fix_menus();
}
static long scrap_get(void) {                                         /* the Clipboard's picture into g_clip; its length, or <= 0 */
    ScrapCall c = { 0, 0, (long)kPICT, 128 * 1024, 0, (unsigned long long)(unsigned long)g_clip, 0 };
    return LZScrap(3, &c);
}
static void do_paste(void) {
    long n = scrap_get();
    if (n <= 0) { SysBeep(1); return; }
    new_picture(uPaste, g_clip, n);
}
static int read_file(short vref, long dir, const unsigned char* name, long* len) {   /* the file's data fork into g_clip */
    short ref; long eof = 0;
    if (HOpenDF(vref, dir, name, 1, &ref) != 0) return 0;
    if (GetEOF(ref, &eof) != 0 || eof < 40 || eof > PICTMAX) { FSClose(ref); return 0; }
    long n = eof; int ok = FSRead(ref, &n, g_clip) == 0 || n == eof;
    FSClose(ref);
    *len = n;
    return ok && n == eof;
}
static void do_copy(void) {                                           /* the picture to the Clipboard, as it came */
    if (g_srcLen <= 0) { SysBeep(1); return; }
    ScrapCall c = { 0, 0, 0, 0, 0, 0, 0 };
    LZScrap(1, &c);
    c.type = (long)kPICT; c.size = g_srcLen; c.data = (unsigned long long)(unsigned long)g_src;
    if (LZScrap(2, &c) != 0) SysBeep(1);
}

/* ---- saved puzzles: big-endian, as on disk everywhere here. 'JGSW', version 1, the board, the picture's own PICT bytes (for Copy), the pieces
 *      (where each is, its group, fastened or loose), the stacking order, then the picture's pixels. -------------------------------------- */
static unsigned be32(const unsigned char* p) { return ((unsigned)p[0] << 24) | ((unsigned)p[1] << 16) | ((unsigned)p[2] << 8) | p[3]; }
static void put16(unsigned char* p, unsigned v) { p[0] = (unsigned char)(v >> 8); p[1] = (unsigned char)v; }
static void put32(unsigned char* p, unsigned v) { put16(p, v >> 16); put16(p + 2, v & 0xFFFF); }
static int wr(short ref, const void* b, long n) { long c = n; return FSWrite(ref, &c, b) == 0 && c == n; }
static int rd(short ref, void* b, long n) { long c = n; return FSRead(ref, &c, b) == 0 && c == n; }
static int write_puzzle(void) {
    short ref;
    if (HOpenDF(g_vref, g_dir, g_name, 3, &ref)) return 0;
    SetEOF(ref, 0);
    unsigned char h[32];
    put32(h, kJGSW); put16(h + 4, 1); put16(h + 6, (unsigned)(g_pz.broken ? 1 : 0)); put16(h + 8, (unsigned)g_pz.iw); put16(h + 10, (unsigned)g_pz.ih);
    put16(h + 12, (unsigned)g_pz.size); put16(h + 14, (unsigned)g_pz.cols); put16(h + 16, (unsigned)g_pz.rows); put16(h + 18, (unsigned)g_pz.n);
    put32(h + 20, g_pz.seed); put32(h + 24, g_bg); put32(h + 28, (unsigned)g_srcLen);
    int ok = wr(ref, h, 32) && (g_srcLen <= 0 || wr(ref, g_src, g_srcLen));
    if (ok && g_pz.broken) {
        long o = 0;
        for (int i = 0; i < g_pz.n; i++) { const Piece* p = &g_pz.p[i]; put16(g_clip + o, (unsigned)(unsigned short)p->x); put16(g_clip + o + 2, (unsigned)(unsigned short)p->y); put16(g_clip + o + 4, (unsigned)(unsigned short)p->group); g_clip[o + 6] = p->locked; g_clip[o + 7] = 0; o += 8; }
        for (int i = 0; i < g_pz.n; i++) { put16(g_clip + o, (unsigned)(unsigned short)g_pz.order[i]); o += 2; }
        ok = wr(ref, g_clip, o);
    }
    long total = (long)g_pz.iw * g_pz.ih;
    for (long i = 0; ok && i < total;) {
        long k = total - i < 4096 ? total - i : 4096;
        for (long j = 0; j < k; j++) put32(g_clip + 4 * j, g_img[i + j]);
        ok = wr(ref, g_clip, 4 * k); i += k;
    }
    FSClose(ref);
    return ok;
}
static int is_puzzle_file(short vref, long dir, const unsigned char* name) {
    short ref; unsigned char m[4];
    if (HOpenDF(vref, dir, name, 1, &ref) != 0) return 0;
    int ok = rd(ref, m, 4) && be32(m) == kJGSW;
    FSClose(ref);
    return ok;
}
static void open_picture_file(short vref, long dir, const unsigned char* name);
static void set_title(void) { if (g_win) SetWTitle(g_win, g_hasFile ? g_name : ps("Jigsaw Puzzle")); }
static int read_puzzle(short vref, long dir, const unsigned char* name) {   /* 0 when it is not a good puzzle file (the old puzzle stays if that is seen before the picture is read) */
    static Puzzle t; short ref;
    if (HOpenDF(vref, dir, name, 1, &ref) != 0) return 0;
    unsigned char h[32];
    if (!rd(ref, h, 32) || be32(h) != kJGSW || be16(h + 4) != 1) { FSClose(ref); return 0; }
    int broken = (int)be16(h + 6), iw = (int)be16(h + 8), ih = (int)be16(h + 10), size = (int)be16(h + 12), cols = (int)be16(h + 14), rows = (int)be16(h + 16), n = (int)be16(h + 18);
    unsigned seed = be32(h + 20), bg = be32(h + 24); long sl = (long)be32(h + 28);
    int ok = iw >= 8 && iw <= IMGW && ih >= 8 && ih <= IMGH && sl >= 0 && sl <= SRCMAX;
    if (ok && broken) ok = size < 3 && cols >= 1 && cols <= MAXC && rows >= 1 && rows <= MAXR && n == cols * rows && n <= MAXP;
    if (!ok) { FSClose(ref); return 0; }
    for (unsigned long i = 0; i < sizeof t; i++) ((unsigned char*)&t)[i] = 0;
    t.broken = broken; t.iw = iw; t.ih = ih; t.size = size; t.seed = seed;
    if (broken) { t.cols = cols; t.rows = rows; t.n = n; }
    ok = sl == 0 || rd(ref, g_src, sl);
    long srcLen = sl;
    if (ok && broken) {
        ok = rd(ref, g_clip, (long)n * 8 + (long)n * 2);
        unsigned char seen[MAXP];
        for (int i = 0; i < MAXP; i++) seen[i] = 0;
        for (int i = 0; ok && i < n; i++) {
            const unsigned char* b = g_clip + i * 8; Piece* p = &t.p[i];
            p->x = (short)be16(b); p->y = (short)be16(b + 2); p->group = (short)be16(b + 4); p->locked = b[6] ? 1 : 0; p->col = (unsigned char)(i % cols); p->row = (unsigned char)(i / cols);
            if (p->group < 1 || p->group > n) ok = 0;
            unsigned o = be16(g_clip + n * 8 + i * 2);
            if (o >= (unsigned)n || seen[o]) ok = 0; else { seen[o] = 1; t.order[i] = (short)o; }
        }
    }
    long total = (long)iw * ih;
    for (long i = 0; ok && i < total;) {
        long k = total - i < 4096 ? total - i : 4096;
        ok = rd(ref, g_clip, 4 * k);
        for (long j = 0; ok && j < k; j++) g_img[i + j] = be32(g_clip + 4 * j);
        i += k;
    }
    FSClose(ref);
    if (ok) { puzzle_copy(&g_pz, &t); g_srcLen = srcLen; g_bg = bg; make_signs(); if (g_pz.broken && !cut_all()) ok = 0; }
    if (!ok) { default_picture(); g_undoKind = uNone; paint_all(); fix_menus(); LZConfirm(ps("The puzzle file could not be read."), ps("OK"), ps("")); return 1; }
    g_undoKind = uNone; g_hasFile = 1; g_vref = vref; g_dir = dir; for (int i = 0; i <= name[0] && i < 34; i++) g_name[i] = name[i]; g_dirty = 0;
    set_title(); paint_all(); fix_menus();
    return 1;
}
static int save_as(void) {
    StandardFileReply r;
    LZStandardPutFile(ps("Save puzzle as:"), g_hasFile ? g_name : ps("Untitled Puzzle"), &r);
    if (!r.sfGood) return 0;
    if (!r.sfReplacing) HCreate(r.sfFile.vRefNum, r.sfFile.parID, r.sfFile.name, FOURCC('j','i','g','z'), kJIGS);
    short ov = g_vref; long od = g_dir; unsigned char on[34]; for (int i = 0; i < 34; i++) on[i] = g_name[i];
    g_vref = r.sfFile.vRefNum; g_dir = r.sfFile.parID; for (int i = 0; i <= r.sfFile.name[0] && i < 34; i++) g_name[i] = r.sfFile.name[i];
    if (!write_puzzle()) { g_vref = ov; g_dir = od; for (int i = 0; i < 34; i++) g_name[i] = on[i]; SysBeep(1); return 0; }
    g_hasFile = 1; g_dirty = 0; set_title(); fix_menus(); return 1;
}
static int save_doc(void) { if (!g_hasFile) return save_as(); if (!write_puzzle()) { SysBeep(1); return 0; } g_dirty = 0; fix_menus(); return 1; }
static int confirm_discard(void) {                                    /* 0: the user cancelled */
    if (!g_dirty || !g_pz.broken) return 1;
    unsigned char m[96]; int n = 0; const char* a = "Save changes to \xD2"; while (*a) m[1 + n++] = (unsigned char)*a++;
    if (g_hasFile) for (int i = 1; i <= g_name[0] && n < 70; i++) m[1 + n++] = g_name[i];
    else { a = "Untitled Puzzle"; while (*a) m[1 + n++] = (unsigned char)*a++; }
    a = "\xD3 before closing?"; while (*a) m[1 + n++] = (unsigned char)*a++;
    m[0] = (unsigned char)n;
    short r = LZConfirm3(m);
    if (r == 2) return 0;
    if (r == 1 && !save_doc()) return 0;
    return 1;
}
static void open_any(short vref, long dir, const unsigned char* name) {   /* a saved puzzle, a picture clipping or a PICT file */
    if (!confirm_discard()) return;
    if (is_puzzle_file(vref, dir, name)) { read_puzzle(vref, dir, name); return; }
    open_picture_file(vref, dir, name);
    g_hasFile = 0; g_dirty = 0; set_title();
}
static int read_clipping(short vref, long dir, const unsigned char* name, long* len) {   /* the PICT (ID 256) of a clipping file's resource fork into g_clip */
    short ref = HOpenResFile(vref, dir, name, 1);
    if (ref <= 0) return 0;
    int ok = 0;
    char** h = Get1Resource(kPICT, 256);
    if (h) { long n = GetHandleSize(h); if (n >= 40 && n <= PICTMAX) { for (long i = 0; i < n; i++) g_clip[i] = (unsigned char)(*h)[i]; *len = n; ok = 1; } ReleaseResource(h); }
    CloseResFile(ref);
    return ok;
}
static void open_picture_file(short vref, long dir, const unsigned char* name) {   /* a PICT file: 512 bytes of header, then the picture */
    long len = 0;
    if (read_clipping(vref, dir, name, &len)) { new_picture(uOpen, g_clip, len); return; }              /* a picture clipping: its picture is in the resource fork */
    if (!read_file(vref, dir, name, &len)) { LZConfirm(ps("The file could not be used for a puzzle."), ps("OK"), ps("")); return; }
    const unsigned char* d = g_clip; long n = len;
    if (len > 512 + 40 && be16(g_clip + 512 + 8) > be16(g_clip + 512 + 4) && be16(g_clip + 512 + 6) > be16(g_clip + 512 + 2)) { d = g_clip + 512; n = len - 512; }
    new_picture(uOpen, d, n);
}

/* ---- the puzzle --------------------------------------------------------------------------------------------------------------- */
static int piece_target(int size) { return size == 0 ? 32 : size == 1 ? 48 : 64; }
static void count_pieces(int size, int* cols, int* rows) {
    int t = piece_target(size);
    *cols = imax(2, imin(MAXC, (g_pz.iw + t / 2) / t)); *rows = imax(2, imin(MAXR, (g_pz.ih + t / 2) / t));
    while (*cols * *rows > MAXP) { if (*cols > *rows) (*cols)--; else (*rows)--; }
}
static void start_puzzle(int size) {
    sync_window(1);
    save_undo(uPaste); g_undoKind = uNone;                           /* a new puzzle cannot be undone */
    g_pz.size = size; count_pieces(size, &g_pz.cols, &g_pz.rows); g_pz.n = g_pz.cols * g_pz.rows;
    g_pz.seed = rnd(); g_pz.broken = 1;
    make_signs();
    int cw = imax(1, g_pz.iw / g_pz.cols), ch = imax(1, g_pz.ih / g_pz.rows);
    for (int r = 0; r < g_pz.rows; r++) for (int c = 0; c < g_pz.cols; c++) {
        int i = r * g_pz.cols + c; Piece* p = &g_pz.p[i];
        p->col = (unsigned char)c; p->row = (unsigned char)r; p->group = (short)(i + 1); p->locked = 0; g_pz.order[i] = (short)i;
        int ov = g_hc + g_hr + 2;                                    /* a tab reaches this far past its piece */
        int minx = ov, maxx = g_ww - cw - ov, miny = ov, maxy = g_wh - ch - ov, x = minx, y = miny;
        for (int tries = 0; tries < 40; tries++) {                   /* the pieces lie around the picture's place, not on it */
            x = minx + (int)(rnd() % (unsigned)imax(1, maxx - minx + 1)); y = miny + (int)(rnd() % (unsigned)imax(1, maxy - miny + 1));
            int cx = x + cw / 2, cy = y + ch / 2;
            if (cx < g_bx || cx >= g_bx + g_pz.iw || cy < g_by || cy >= g_by + g_pz.ih) break;
        }
        p->x = (short)x; p->y = (short)y;
    }
    for (int k = g_pz.n - 1; k > 0; k--) { int j = (int)(rnd() % (unsigned)(k + 1)); short t = g_pz.order[k]; g_pz.order[k] = g_pz.order[j]; g_pz.order[j] = t; }
    if (!cut_all()) { g_pz.broken = 0; g_pz.n = 0; SysBeep(1); }
    g_dirty = g_pz.broken;
    paint_all(); fix_menus();
    if (g_pz.broken) play(sndScatter);
}
static int hit_piece(Point lp) {                                      /* the loose piece on top at this point, or -1 */
    for (int k = g_pz.n - 1; k >= 0; k--) {
        const Piece* p = &g_pz.p[g_pz.order[k]]; Rect r; piece_rect(p, &r);
        if (p->locked || lp.h < r.left || lp.h >= r.right || lp.v < r.top || lp.v >= r.bottom) continue;
        if (g_pool[p->off + (lp.v - r.top) * p->bw + (lp.h - r.left)] >> 24) return g_pz.order[k];
    }
    return -1;
}
static void pump_updates(void) {                                      /* a mouse-tracking loop gives the other windows their updates */
    EventRecord e;
    while (WaitNextEvent(0x0040, &e, 0, 0)) {
        if (e.what == 6 && (void*)e.message == g_win) { BeginUpdate(g_win); paint_all(); EndUpdate(g_win); }
        else if (e.what == 6) { BeginUpdate((void*)e.message); EndUpdate((void*)e.message); }
    }
}
static void drag_piece(int idx, Point start) {
    int group = g_pz.p[idx].group;
    save_undo(uMove);
    to_front(group);
    Point last = start; int moved = 0;
    while (StillDown()) {
        Point m; GetMouse(&m);
        if (m.h == last.h && m.v == last.v) { pump_updates(); continue; }
        Rect before, after; group_bounds(group, &before);
        int dx = m.h - last.h, dy = m.v - last.v;
        dx = imax(dx, -before.left); dy = imax(dy, -before.top);
        dx = imin(dx, g_ww - before.right); dy = imin(dy, g_wh - before.bottom);
        move_group(group, dx, dy); group_bounds(group, &after); moved = 1;
        paint_rect(imin(before.left, after.left), imin(before.top, after.top), imax(before.right, after.right), imax(before.bottom, after.bottom));
        last = m;
    }
    if (!moved) { g_undoKind = uNone; return; }
    settle(group);
    g_dirty = 1;
    paint_all();
    fix_menus();
    if (solved()) { play(sndWin); LZConfirm(ps("Congratulations! You have completed the puzzle."), ps("OK"), ps("")); }
}

static void solve_puzzle(void) {                                      /* the pieces move to their places, a click stops it */
    if (!g_pz.broken || solved()) return;
    if (!LZConfirm(ps("Are you sure you wish to give up and let the puzzle be solved for you? If so, remember you can click the mouse at any time during the animation to stop it."), ps("OK"), ps("Cancel"))) return;
    g_undoKind = uNone;
    short sx[MAXP], sy[MAXP];
    for (int i = 0; i < g_pz.n; i++) { sx[i] = g_pz.p[i].x; sy[i] = g_pz.p[i].y; }
    for (int step = 1; step <= 20; step++) {
        if (Button()) break;
        for (int i = 0; i < g_pz.n; i++) if (!g_pz.p[i].locked) {
            g_pz.p[i].x = (short)(sx[i] + (home_x(&g_pz.p[i]) - sx[i]) * step / 20); g_pz.p[i].y = (short)(sy[i] + (home_y(&g_pz.p[i]) - sy[i]) * step / 20);
        }
        paint_all();
    }
    for (int i = 0; i < g_pz.n; i++) { g_pz.p[i].x = (short)home_x(&g_pz.p[i]); g_pz.p[i].y = (short)home_y(&g_pz.p[i]); g_pz.p[i].locked = 1; g_pz.p[i].group = 1; }
    fasten_to_back(); paint_all(); fix_menus();
}

/* ---- dialogs: each is a small window run by its own event loop, until OK or Cancel; the controls are the system's (Appearance) ---- */
enum { cpPush = 0, cpRadio = 2, kGroupBoxProc = 160 };
typedef int (*DialogClick)(Point lp, long ctl);                       /* a click in the dialog's window: on a control that was let go inside (ctl), or elsewhere (0); 1 OK, 2 Cancel, 0 go on */
typedef void (*DialogDraw)(void* w);

static int run_dialog(void* w, DialogClick click, DialogDraw draw) {
    int result = 0;
    SelectWindow(w);
    while (!result) {
        EventRecord e;
        if (!WaitNextEvent(0xFFFF, &e, 4, 0) || !e.what) continue;
        g_when = (unsigned)e.when;
        if (e.what == 6) {
            void* uw = (void*)e.message;
            if (uw == w) { BeginUpdate(w); draw(w); EndUpdate(w); }
            else if (uw == g_win) { BeginUpdate(g_win); paint_all(); EndUpdate(g_win); }
            else { BeginUpdate(uw); EndUpdate(uw); }
        } else if (e.what == 1) {
            void* hit = 0; short part = FindWindow(e.where, &hit);
            if (hit != w) { SysBeep(1); continue; }
            if (part == 4) { Rect drag = { 30, 0, 700, 1400 }; DragWindow(w, e.where, &drag); }
            else if (part == 3) {
                Point lp = e.where; SetPort(w); GlobalToLocal(&lp);
                long c = 0; short cp = FindControl(lp, w, &c);
                if (cp && c) { if (TrackControl(c, lp, 0)) result = click(lp, c); }
                else result = click(lp, 0);
            }
        } else if (e.what == 3 || e.what == 5) {
            char ch = (char)(e.message & 0xFF);
            if (ch == '\r' || ch == 3) result = 1;
            else if (ch == 0x1B || ((e.modifiers & 0x100) && ch == '.')) result = 2;
        }
    }
    return result;
}
static void dialog_buttons(void* w, const Rect* ok, const Rect* cancel, long* okCtl, long* cancelCtl) {
    *cancelCtl = NewControl(w, cancel, ps("Cancel"), 1, 0, 0, 1, cpPush, 0);
    *okCtl = NewControl(w, ok, ps("OK"), 1, 0, 0, 1, cpPush, 0);
}

/* Set Piece Size */
static int g_dlgSize;
static long g_dlgRadio[3], g_dlgOK, g_dlgCancel;
static void size_draw(void* w) {
    Rect pr; SetPort(w); GetWindowPortBounds(w, &pr); EraseRect(&pr);
    DrawControls(w);
}
static int size_click(Point lp, long ctl) {
    (void)lp;
    for (int i = 0; i < 3; i++) if (ctl == g_dlgRadio[i]) { g_dlgSize = i; for (int k = 0; k < 3; k++) SetControlValue(g_dlgRadio[k], (short)(k == i)); }
    if (ctl == g_dlgOK) return 1;
    if (ctl == g_dlgCancel) return 2;
    return 0;
}
static void ask_new_puzzle(void) {
    if (g_pz.broken && !solved() && !LZConfirm(ps("Are you sure you wish to start a new puzzle?  Doing so will cause you to lose the puzzle in progress and you will not be able to undo this action."), ps("OK"), ps("Cancel"))) return;
    Rect b = { 140, 300, 140 + 150, 300 + 192 };
    void* w = NewWindow(0, &b, ps("Set Piece Size"), 1, 1, (void*)-1, 0, 0);
    if (!w) return;
    g_dlgSize = g_pz.size;
    static const char* const names[3] = { "Small pieces", "Medium pieces", "Large pieces" };
    for (int i = 0; i < 3; i++) {
        int c, r; count_pieces(i, &c, &r);
        unsigned char t[40]; int n = 0; for (const char* q = names[i]; *q; q++) t[1 + n++] = (unsigned char)*q;
        t[1 + n++] = ' '; t[1 + n++] = '(';
        { char dg[8]; int k = 0, v = c * r; do { dg[k++] = (char)('0' + v % 10); v /= 10; } while (v > 0); while (k) t[1 + n++] = (unsigned char)dg[--k]; }
        t[1 + n++] = ')'; t[0] = (unsigned char)n;
        Rect rb = { (short)(24 + i * 24), 24, (short)(40 + i * 24), 170 };
        g_dlgRadio[i] = NewControl(w, &rb, t, 1, (short)(g_dlgSize == i), 0, 1, cpRadio, 0);
    }
    Rect ok = { 108, 108, 128, 176 }, cancel = { 108, 16, 128, 84 };
    dialog_buttons(w, &ok, &cancel, &g_dlgOK, &g_dlgCancel);
    Rect grp = { 6, 12, 100, 180 };
    long box = NewControl(w, &grp, ps("Piece size"), 1, 0, 0, 0, kGroupBoxProc, 0);   /* made last, so it is drawn first, under the rest */
    int r = run_dialog(w, size_click, size_draw);
    DisposeControl(box); for (int i = 0; i < 3; i++) DisposeControl(g_dlgRadio[i]); DisposeControl(g_dlgOK); DisposeControl(g_dlgCancel);
    DisposeWindow(w);
    if (r == 1) start_puzzle(g_dlgSize);
    else paint_all();
}

/* Background Colors */
static int g_dlgColor;
static const Rect kColorBox = { 10, 14, 10 + 6 * 22, 14 + 6 * 22 };
static Rect color_cell(int i) { Rect r = { (short)(kColorBox.top + (i / 6) * 22), (short)(kColorBox.left + (i % 6) * 22), 0, 0 }; r.bottom = (short)(r.top + 20); r.right = (short)(r.left + 20); return r; }
static int in_rect(Point p, const Rect* r) { return p.h >= r->left && p.h < r->right && p.v >= r->top && p.v < r->bottom; }
static void color_draw(void* w) {
    Rect pr; SetPort(w); GetWindowPortBounds(w, &pr); EraseRect(&pr);
    for (int i = 0; i < NCOLORS; i++) {
        Rect r = color_cell(i);
        PixArgs a = { 0, r.right - r.left, r.bottom - r.top, r.left, r.top, g_colors[i] & 0xFFFFFF, { 0, 0, 0, 0 } };
        LZDrawPixels(&a); FrameRect(&r);
        if (i == g_dlgColor) { Rect o = { (short)(r.top - 2), (short)(r.left - 2), (short)(r.bottom + 2), (short)(r.right + 2) }; FrameRect(&o); }
    }
    DrawControls(w);
}
static int color_click(Point lp, long ctl) {
    if (ctl == g_dlgOK) return 1;
    if (ctl == g_dlgCancel) return 2;
    for (int i = 0; i < NCOLORS; i++) { Rect r = color_cell(i); if (in_rect(lp, &r)) { g_dlgColor = i; color_draw(FrontWindow()); } }
    return 0;
}
static void ask_color(void) {
    Rect b = { 120, 300, 120 + 205, 300 + 224 };
    void* w = NewWindow(0, &b, ps("Background Colors"), 1, 1, (void*)-1, 0, 0);
    if (!w) return;
    g_dlgColor = 0; for (int i = 0; i < NCOLORS; i++) if (g_colors[i] == g_bg) g_dlgColor = i;
    Rect ok = { 152, 146, 172, 214 }, cancel = { 152, 14, 172, 82 };
    dialog_buttons(w, &ok, &cancel, &g_dlgOK, &g_dlgCancel);
    int r = run_dialog(w, color_click, color_draw);
    DisposeControl(g_dlgOK); DisposeControl(g_dlgCancel);
    DisposeWindow(w);
    if (r == 1) g_bg = g_colors[g_dlgColor];
    paint_all();
}

/* Show Picture: the picture as it is on the box top, until a click */
static void draw_show(void) {
    Rect pr; SetPort(g_show); GetWindowPortBounds(g_show, &pr); EraseRect(&pr);
    PixArgs a = { (unsigned long long)(unsigned long)g_img, g_pz.iw, g_pz.ih, 0, 0, 0, { 0, 0, 0, 0 } };
    LZDrawPixels(&a);
}
static void show_picture(void) {
    if (g_show) { SelectWindow(g_show); return; }
    Rect b = { 100, 120, (short)(100 + g_pz.ih + 25), (short)(120 + g_pz.iw + 12) };
    g_show = NewWindow(0, &b, ps("Picture"), 1, 1, (void*)-1, 0, 0);
}

/* ---- menus ---------------------------------------------------------------------------------------------------------------- */
static void build_menus(void) {                                       /* the Apple menu is the system's */
    g_menu[0] = NewMenu(mFile, ps("File")); AppendMenu(g_menu[0], ps("Open\xC9/O;Save/S;Save As\xC9;(-;Close/W;Quit/Q"));
    g_menu[1] = NewMenu(mEdit, ps("Edit")); AppendMenu(g_menu[1], ps("Undo/Z;(-;Cut/X;Copy/C;Paste/V;Clear"));
    g_menu[2] = NewMenu(mOptions, ps("Options")); AppendMenu(g_menu[2], ps("Start New Puzzle\xC9/N;Set Background Color\xC9/B;(-;Show Picture;Solve Puzzle"));
    for (int i = 0; i < 3; i++) InsertMenu(g_menu[i], 0);
    DrawMenuBar();
}
static void fix_menus(void) {
    long em = g_menu[1], om = g_menu[2];
    if (g_undoKind) {
        static const char* names[] = { "", " Move Piece", " Paste", " Open", " Clear" };
        unsigned char t[40]; int n = 0; const char* v = g_undoIsRedo ? "Redo" : "Undo";
        while (*v) t[1 + n++] = (unsigned char)*v++;
        for (const char* s = names[g_undoKind]; *s; s++) t[1 + n++] = (unsigned char)*s;
        t[0] = (unsigned char)n; SetMenuItemText(em, eUndo, t); EnableItem(em, eUndo);
    } else { SetMenuItemText(em, eUndo, ps("Undo")); DisableItem(em, eUndo); }
    DisableItem(em, eCut); if (g_srcLen > 0) EnableItem(em, eCopy); else DisableItem(em, eCopy);
    if (g_dirty || !g_hasFile) EnableItem(g_menu[0], fSave); else DisableItem(g_menu[0], fSave);
    EnableItem(em, ePaste); EnableItem(em, eClear);
    if (g_pz.broken && !solved()) { EnableItem(om, oShow); EnableItem(om, oSolve); } else { DisableItem(om, oSolve); if (g_pz.broken) EnableItem(om, oShow); else DisableItem(om, oShow); }
}
static void show_about(void) {
    if (g_about) { SelectWindow(g_about); return; }
    Rect b = { 110, 150, 270, 520 };
    g_about = NewWindow(0, &b, ps(""), 1, 1, (void*)-1, 0, 0);
}
static void draw_about(void) {
    Rect pr; GetWindowPortBounds(g_about, &pr); SetPort(g_about); EraseRect(&pr);
    TextFont(0); TextSize(12); TextFace(1); MoveTo(20, 30); DrawString(ps("Jigsaw Puzzle"));
    TextFont(3); TextSize(10); TextFace(0);
    MoveTo(20, 54); DrawString(ps("Cut a picture into pieces and put it back together."));
    MoveTo(20, 76); DrawString(ps("After the original Jigsaw Puzzle by Margie Benedict"));
    MoveTo(20, 89); DrawString(ps("Kaptanoglu and Sinan Kaptanoglu, (c) 1992-1994"));
    MoveTo(20, 102); DrawString(ps("Captain's Software."));
    MoveTo(20, 136); DrawString(ps("Click to close."));
}
static void do_menu(long r) {
    short m = (short)(r >> 16), i = (short)(r & 0xFFFF);
    if (!m || !i) return;
    if (m == 128) { if (i == 2) show_about(); }
    else if (m == mFile) {
        if (i == fOpen) { unsigned long types[2] = { kPICT, kJIGS }; StandardFileReply sf; LZStandardGetFile(types, 2, &sf); if (sf.sfGood) open_any(sf.sfFile.vRefNum, sf.sfFile.parID, sf.sfFile.name); }
        else if (i == fSave) save_doc();
        else if (i == fSaveAs) save_as();
        else if (i == fClose || i == fQuit) { if (confirm_discard()) g_quit = 1; }
    }
    else if (m == mEdit) {
        if (i == eUndo) do_undo();
        else if (i == eCopy) do_copy();
        else if (i == ePaste) do_paste();
        else if (i == eClear) new_picture(uClear, 0, 0);
    }
    else if (m == mOptions) {
        if (i == oStart) { if (confirm_discard()) ask_new_puzzle(); }
        else if (i == oColor) ask_color();
        else if (i == oShow) show_picture();
        else if (i == oSolve) solve_puzzle();
    }
    fix_menus();
}

/* ---- the event loop -------------------------------------------------------------------------------------------------- */
static void handle_mouse(EventRecord* e) {
    void* hit = 0; short part = FindWindow(e->where, &hit);
    Rect drag = { 30, 0, 700, 1400 };
    if (part == 1) { fix_menus(); long r = MenuSelect(e->where); do_menu(r); HiliteMenu(0); return; }
    if (g_about && hit == g_about) { DisposeWindow(g_about); g_about = 0; return; }
    if (g_show && hit == g_show) { DisposeWindow(g_show); g_show = 0; return; }
    if (hit != g_win) return;
    if (part == 3) {
        if (FrontWindow() != g_win) { SelectWindow(g_win); return; }
        Point lp = e->where; SetPort(g_win); GlobalToLocal(&lp);
        if (!g_pz.broken) return;
        int i = hit_piece(lp);
        if (i >= 0) drag_piece(i, lp);
    }
    else if (part == 6) { if (TrackGoAway(g_win, e->where) && confirm_discard()) g_quit = 1; }
    else if (part == 4) { if (FrontWindow() != g_win) SelectWindow(g_win); DragWindow(g_win, e->where, &drag); }
}
static void handle_key(EventRecord* e) {
    char ch = (char)(e->message & 0xFF);
    if (e->modifiers & 0x100) {                                                     /* the Command key: a menu shortcut */
        if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32);
        fix_menus(); long r = MenuKey(ch); if (r) { do_menu(r); HiliteMenu(0); }
        return;
    }
    if (g_about && FrontWindow() == g_about) { DisposeWindow(g_about); g_about = 0; }
    else if (g_show && FrontWindow() == g_show) { DisposeWindow(g_show); g_show = 0; }
}
static void open_handed_over(void) {                                                /* a picture file the Finder gave us: started with it, or dropped on the icon while running */
    long od[2]; unsigned char on[34];
    if (LZGetOpenDoc(od, on) > 0) { open_any((short)od[0], od[1], on); if (g_win) SelectWindow(g_win); }
}

int user_main(long arg) {
    (void)arg;
    { long ao[2]; unsigned char an[34]; if (LZGetAppFile(ao, an) > 0) g_appRef = HOpenResFile((short)ao[0], ao[1], an, 1); if (g_appRef < 0) g_appRef = 0; }
    load_colors();
    default_picture();
    build_menus();
    sync_window(0);
    Rect b = { 36, 140, 36 + g_wh + 25, 140 + g_ww + 12 };
    g_win = NewWindow(0, &b, ps("Jigsaw Puzzle"), 1, 4, (void*)-1, 1, 0);
    if (!g_win) return 1;
    SetPort(g_win);
    fix_menus();
    paint_all();                                                                    /* the window first, so an alert about a file has something behind it */
    open_handed_over();
    for (;;) {
        EventRecord e;
        open_handed_over();
        if (g_quit) break;
        if (!WaitNextEvent(0xFFFF, &e, 4, 0) || !e.what) continue;
        g_when = (unsigned)e.when; g_rng ^= g_when;
        if (e.what == 15 && (e.message >> 24) == 0xFD) { fix_menus(); do_menu((long)((((e.message >> 12) & 0xFFF) << 16) | (e.message & 0xFFF))); HiliteMenu(0); }   /* a choice from the system's menu bar */
        else if (e.what == 15 && e.message == 0x64726F70u) { unsigned long fl = 0; long n = LZGetDrop(&fl, g_clip, PICTMAX); if (n > 0 && fl == kPICT) { new_picture(uPaste, g_clip, n); SelectWindow(g_win); } else SysBeep(1); }   /* a picture dropped on the window: a clipping's */
        else if (e.what == 1) handle_mouse(&e);
        else if (e.what == 3 || e.what == 5) handle_key(&e);
        else if (e.what == 6) {
            void* w = (void*)e.message;
            if (g_about && w == g_about) { BeginUpdate(w); draw_about(); EndUpdate(w); }
            else if (g_show && w == g_show) { BeginUpdate(w); draw_show(); EndUpdate(w); }
            else if (w == g_win) { BeginUpdate(w); paint_all(); EndUpdate(w); }
        }
    }
    if (g_about) DisposeWindow(g_about);
    if (g_show) DisposeWindow(g_show);
    if (g_win) DisposeWindow(g_win);
    if (g_appRef) CloseResFile(g_appRef);
    return 0;
}
