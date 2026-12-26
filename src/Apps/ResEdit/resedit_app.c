/*
 * ResEdit 5.0 as a ring-3 application: an LO64 PEF fragment that is the data fork of Applications/ResEdit ('APPL' 'RSED').
 * Original code written against the Toolbox as the kernel exports it to user processes (include/Platform/UserToolbox.h);
 * it does not derive from the 1990s program, which was only a checklist of behaviour (see docs/future/RESEDIT_5.md).
 *
 * Stage 1: open a resource file, list its types, list the resources of a type, edit one in a hex editor, save.
 * It keeps its own model of the fork instead of the program Resource Manager (include/Platform/UserResourceManager.h):
 * that one holds 96 resources, and a System file has well over a thousand. The whole fork is read into one pool; a resource
 * is an offset and a size in it, so what was read is edited in place and nothing is copied until the fork is written back.
 * One file is open at a time (several are deferred).
 *
 * Stage 2: the template editor. A resource whose type has a 'TMPL' (named for the type, in the open file first, then in this
 * program's own file) opens as labelled fields (tmpl_engine.c does the reading and writing); the hex editor is always there too.
 */
#include "SystemTypes.h"
#include "UserMain.h"
#include "Platform/UserAPI.h"
#include "tmpl_engine.h"
#include "picker.h"


/* ---- the fork in memory -------------------------------------------------------------------------------------------- */
#define MAXRES  4096
#define POOL    (8L * 1024 * 1024)
#define MAPMAX  (256 * 1024)

typedef struct Res {
    unsigned long type; short id; unsigned char attrs;
    long off, size;                 /* the data: where in the pool and how long */
    long nameOff;                   /* the name's length byte in the pool, or -1 */
} Res;

static Res g_res[MAXRES]; static int g_nres;
static unsigned char g_pool[POOL]; static long g_top;
static unsigned char g_hdr[256];    /* the fork's first 256 bytes as read (the system's and the application's bytes ride along) */
static unsigned char g_mapAttrs[2];
static unsigned char g_map[MAPMAX];

static struct { int open, dirty, hasFile; short vref; long dir; unsigned char name[34]; } g_f;

static TDoc g_tdoc[3]; static int g_tdocUsed[3];                  /* the template editors' documents: three at a time */
static unsigned char g_enc[192 * 1024];                           /* a template document as bytes, before it goes back into the pool */
static unsigned char g_app[2048 * 1024]; static long g_appLen; static int g_appRead;   /* this program's own resource fork: its built-in templates */

static unsigned long be32(const unsigned char* p) { return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) | ((unsigned long)p[2] << 8) | p[3]; }
static unsigned be16(const unsigned char* p) { return ((unsigned)p[0] << 8) | p[1]; }
static void put32(unsigned char* p, unsigned long v) { p[0] = (unsigned char)(v >> 24); p[1] = (unsigned char)(v >> 16); p[2] = (unsigned char)(v >> 8); p[3] = (unsigned char)v; }
static void put16(unsigned char* p, unsigned v) { p[0] = (unsigned char)(v >> 8); p[1] = (unsigned char)v; }

static unsigned char g_ps[4][256]; static int g_psi;
static ConstStr255Param ps(const char* s) { unsigned char* p = g_ps[g_psi++ & 3]; int n = 0; while (s[n] && n < 255) { p[1 + n] = (unsigned char)s[n]; n++; } p[0] = (unsigned char)n; return p; }
static void pcopy(unsigned char* d, const unsigned char* s) { for (int i = 0; i <= s[0]; i++) d[i] = s[i]; }
static const char kHex[] = "0123456789ABCDEF";

/* A four-character code as text: what a type shows as everywhere in the program. */
static void type_text(unsigned long t, char* out) {
    for (int i = 0; i < 4; i++) { unsigned c = (unsigned)(t >> (24 - 8 * i)) & 0xFF; out[i] = (c >= 32 && c < 127) ? (char)c : '?'; }
    out[4] = 0;
}
static const unsigned char* name_of(const Res* r) { return r->nameOff >= 0 ? g_pool + r->nameOff : 0; }

/* The pool holds the fork as read: parse its map into the resource table. 0 when it is not a resource fork. */
static int parse_fork(long eof) {
    g_nres = 0; g_top = eof;
    for (int i = 0; i < 256; i++) g_hdr[i] = i < eof ? g_pool[i] : 0;
    g_mapAttrs[0] = g_mapAttrs[1] = 0;
    if (eof == 0) return 1;                                                          /* a new, empty fork */
    if (eof < 30) return 0;
    unsigned long dataOff = be32(g_pool), mapOff = be32(g_pool + 4), mapLen = be32(g_pool + 12);
    if (mapLen < 30 || mapOff + mapLen > (unsigned long)eof || dataOff > (unsigned long)eof) return 0;
    const unsigned char* m = g_pool + mapOff;
    g_mapAttrs[0] = m[22]; g_mapAttrs[1] = m[23];
    unsigned tl = be16(m + 24), nl = be16(m + 26);
    if (tl + 2 > mapLen || nl > mapLen) return 0;
    int ntypes = (int)(be16(m + tl) + 1) & 0xFFFF;
    if (be16(m + tl) == 0xFFFF) ntypes = 0;
    for (int t = 0; t < ntypes; t++) {
        if (tl + 2 + 8 * (unsigned)(t + 1) > mapLen) return 0;
        const unsigned char* te = m + tl + 2 + 8 * t;
        int cnt = (int)be16(te + 4) + 1; unsigned ro = be16(te + 6);
        for (int k = 0; k < cnt; k++) {
            if (g_nres >= MAXRES || tl + ro + 12 * (unsigned)(k + 1) > mapLen) return 0;
            const unsigned char* r = m + tl + ro + 12 * k; Res* e = &g_res[g_nres++];
            e->type = be32(te); e->id = (short)be16(r); e->attrs = r[4];
            unsigned no = be16(r + 2); e->nameOff = no == 0xFFFF ? -1 : (long)(mapOff + nl + no);
            if (e->nameOff >= 0 && (e->nameOff >= eof || e->nameOff + 1 + g_pool[e->nameOff] > eof)) return 0;
            unsigned long d = dataOff + (((unsigned long)r[5] << 16) | ((unsigned long)r[6] << 8) | r[7]);
            if (d + 4 > (unsigned long)eof) return 0;
            e->size = (long)be32(g_pool + d); e->off = (long)d + 4;
            if (e->size < 0 || e->off + e->size > eof) return 0;
        }
    }
    return 1;
}

/* A resource's data grows or shrinks: at the top of the pool it just changes length, elsewhere it moves to the top first. */
static int res_resize(Res* r, long n) {
    if (n < 0) return 0;
    if (r->off + r->size == g_top) { if (r->off + n > POOL) return 0; }
    else {
        if (g_top + n > POOL) return 0;
        for (long i = 0; i < r->size && i < n; i++) g_pool[g_top + i] = g_pool[r->off + i];
        r->off = g_top;
    }
    for (long i = r->size; i < n; i++) g_pool[r->off + i] = 0;
    r->size = n; g_top = r->off + n; return 1;
}

/* ---- reading and writing the fork ------------------------------------------------------------------------------------ */
static int read_file(short vref, long dir, const unsigned char* name) {
    short ref; long eof = 0;
    if (HOpenRF(vref, dir, name, 1, &ref)) return 0;
    GetEOF(ref, &eof);
    if (eof > POOL) { FSClose(ref); return -1; }
    long n = eof; short e = 0;
    if (n > 0) { SetFPos(ref, 1, 0); e = FSRead(ref, &n, g_pool); }
    FSClose(ref);
    if (e || n != eof) return 0;
    return parse_fork(eof) ? 1 : 0;
}

/* The fork, written the way it was read: the 256 header bytes, every resource's data, then the map. */
static int write_file(void) {
    unsigned long types[64]; int nt = 0;
    for (int i = 0; i < g_nres; i++) {
        int seen = 0; for (int t = 0; t < nt; t++) if (types[t] == g_res[i].type) seen = 1;
        if (!seen) { if (nt >= 64) return 0; types[nt++] = g_res[i].type; }
    }
    unsigned tlOff = 28, refsOff = 2 + 8 * (unsigned)nt; unsigned long namesOff = tlOff + refsOff + 12UL * (unsigned long)g_nres;
    unsigned long nameLen = 0, dataPos = 0; unsigned refAt = 0;
    if (namesOff > MAPMAX) return 0;
    for (unsigned long i = 0; i < namesOff; i++) g_map[i] = 0;
    put16(g_map + 22, be16(g_mapAttrs)); put16(g_map + 24, tlOff); put16(g_map + 28, nt ? (unsigned)(nt - 1) : 0xFFFF);
    for (int t = 0; t < nt; t++) {
        int cnt = 0; for (int i = 0; i < g_nres; i++) if (g_res[i].type == types[t]) cnt++;
        unsigned char* te = g_map + tlOff + 2 + 8 * t; put32(te, types[t]); put16(te + 4, (unsigned)(cnt - 1)); put16(te + 6, refsOff + refAt * 12);
        for (int i = 0; i < g_nres; i++) if (g_res[i].type == types[t]) {
            Res* e = &g_res[i]; unsigned char* r = g_map + tlOff + refsOff + 12 * refAt++;
            put16(r, (unsigned short)e->id);
            if (e->nameOff >= 0) {
                unsigned nl = g_pool[e->nameOff];
                if (namesOff + nameLen + 1 + nl > MAPMAX) return 0;
                put16(r + 2, (unsigned)nameLen); g_map[namesOff + nameLen] = (unsigned char)nl;
                for (unsigned k = 0; k < nl; k++) g_map[namesOff + nameLen + 1 + k] = g_pool[e->nameOff + 1 + k];
                nameLen += 1 + nl;
            } else put16(r + 2, 0xFFFF);
            r[4] = e->attrs; r[5] = (unsigned char)(dataPos >> 16); r[6] = (unsigned char)(dataPos >> 8); r[7] = (unsigned char)dataPos;
            dataPos += 4 + (unsigned long)e->size;
        }
    }
    put16(g_map + 26, (unsigned)(tlOff + refsOff + 12 * (unsigned)g_nres));
    unsigned long mapLen = namesOff + nameLen;
    put32(g_hdr, 256); put32(g_hdr + 4, 256 + dataPos); put32(g_hdr + 8, dataPos); put32(g_hdr + 12, mapLen);
    for (int i = 0; i < 16; i++) g_map[i] = g_hdr[i];                                   /* the map begins with a copy of the header */
    short ref; if (HOpenRF(g_f.vref, g_f.dir, g_f.name, 3, &ref)) return 0;
    long n; short e = 0;
    SetEOF(ref, 0); SetFPos(ref, 1, 0);
    n = 256; e |= FSWrite(ref, &n, g_hdr);
    for (int t = 0; t < nt && !e; t++) for (int i = 0; i < g_nres && !e; i++) if (g_res[i].type == types[t]) {
        unsigned char lb[4]; put32(lb, (unsigned long)g_res[i].size);
        n = 4; e |= FSWrite(ref, &n, lb);
        n = g_res[i].size; if (n > 0) e |= FSWrite(ref, &n, g_pool + g_res[i].off);
    }
    if (!e) { n = (long)mapLen; e = FSWrite(ref, &n, g_map); }
    FSClose(ref);
    return e == 0;
}

/* ---- windows ---------------------------------------------------------------------------------------------------------- */
enum { kFileWin = 1, kTypeWin, kHexWin, kTmplWin };
#define MAXVIEW 8
#define BARW    16
#define ROWH    16
#define HEXH    15
#define CELLW   62                  /* the file window is a grid of these: an icon over the type's four letters */
#define CELLH   62
typedef struct View {
    void* w; int kind; long vbar;
    long top;                       /* the first row shown */
    int n, sel;                     /* rows; the chosen one */
    unsigned long type;             /* kTypeWin: whose resources; kHexWin: the resource's type... */
    short id;                       /* ...and ID, which find it again whatever moves in the table */
    short rows[MAXRES];             /* kTypeWin: the table indexes shown, by ID */
    long pos; int nib, pane;        /* kHexWin: the byte, which half of it is next, hex (0) or text (1) */
    int tdoc;                       /* kTmplWin: its document; rows[] then holds the cells that show */
    int editing, elen; char ebuf[200];   /* the chosen row of a template window is being edited: the text so far */
    int grid; Pick pk;              /* kTypeWin: a 'PICK' for the type makes its items a grid of cells pk.cw by pk.ch, drawn by the LDEF it names */
    unsigned long lastWhen; int lastRow;
} View;
static View g_view[MAXVIEW];
static long g_menu[4];
static void* g_about;
static int g_quit;

static View* view_of(void* w) { for (int i = 0; i < MAXVIEW; i++) if (g_view[i].w && g_view[i].w == w) return &g_view[i]; return 0; }
static View* front_view(void) { return view_of(FrontWindow()); }
static int find_res(unsigned long type, short id) { for (int i = 0; i < g_nres; i++) if (g_res[i].type == type && g_res[i].id == id) return i; return -1; }

static int is_grid(const View* v) { return v->kind == kFileWin || (v->kind == kTypeWin && v->grid); }
static int cell_w(const View* v) { return v->kind == kFileWin ? CELLW : v->pk.cw; }
static int cell_h(const View* v) { return v->kind == kFileWin ? CELLH : v->pk.ch; }
static void view_rowh(const View* v, int* h) { *h = v->kind == kHexWin ? HEXH : is_grid(v) ? cell_h(v) : ROWH; }
static void view_rect(View* v, Rect* r) { Rect pr; GetWindowPortBounds(v->w, &pr); *r = pr; r->right = (short)(pr.right - BARW); }
static int rows_visible(View* v) { Rect r; int h; view_rect(v, &r); view_rowh(v, &h); int n = (r.bottom - r.top) / h; return n > 0 ? n : 1; }
static int grid_cols(View* v) { Rect r; view_rect(v, &r); int c = (r.right - r.left) / cell_w(v); return c > 0 ? c : 1; }
static int view_lines(View* v) { return is_grid(v) ? (v->n + grid_cols(v) - 1) / grid_cols(v) : v->n; }   /* what the scroll bar counts: grid rows or list rows */
static void fix_bar(View* v) {
    if (!v->vbar) return;
    int vis = rows_visible(v); long mx = view_lines(v) - vis; if (mx < 0) mx = 0;
    if (v->top > mx) v->top = mx;
    if (v->top < 0) v->top = 0;
    SetControlMaximum(v->vbar, (short)mx); SetControlPageSize(v->vbar, (short)(vis > 1 ? vis - 1 : 1)); SetControlValue(v->vbar, (short)v->top);
}
static void layout(View* v) {
    Rect pr; GetWindowPortBounds(v->w, &pr);
    if (v->vbar) { DisposeControl(v->vbar); v->vbar = 0; }
    SetPort(v->w);
    if (pr.bottom - pr.top > 40) {
        Rect sb = { pr.top, (short)(pr.right - BARW), (short)(pr.bottom - 15), pr.right };
        v->vbar = NewControl(v->w, &sb, ps(""), 1, 0, 0, 1, 16, 0);
    }
    fix_bar(v); InvalRect(&pr);
}

static View* new_view(int kind, const unsigned char* title, short w, short h) {
    View* v = 0; for (int i = 0; i < MAXVIEW; i++) if (!g_view[i].w) { v = &g_view[i]; break; }
    if (!v) { SysBeep(1); return 0; }
    static int cascade;
    Rect b = { (short)(50 + 22 * cascade), (short)(20 + 22 * cascade), 0, 0 };
    b.bottom = (short)(b.top + h); b.right = (short)(b.left + w); cascade = (cascade + 1) % 8;
    v->vbar = 0; v->top = 0; v->n = 0; v->sel = -1; v->kind = kind; v->tdoc = -1; v->grid = 0; v->editing = 0; v->elen = 0; v->pos = 0; v->nib = 0; v->pane = 0; v->lastWhen = 0; v->lastRow = -1;
    v->w = NewWindow(0, &b, title, 1, 8, (void*)-1, 1, 0);
    if (!v->w) return 0;
    layout(v); return v;
}
static void free_view(View* v) {
    if (v->vbar) DisposeControl(v->vbar);
    DisposeWindow(v->w); v->w = 0; v->vbar = 0;
    if (v->tdoc >= 0) { g_tdocUsed[v->tdoc] = 0; v->tdoc = -1; }
}

static void title_for_type(View* v, unsigned char* t) {
    char ty[5]; type_text(v->type, ty); int n = 0;
    t[1 + n++] = (unsigned char)ty[0]; t[1 + n++] = (unsigned char)ty[1]; t[1 + n++] = (unsigned char)ty[2]; t[1 + n++] = (unsigned char)ty[3];
    const char* a = "'s from "; while (*a) t[1 + n++] = (unsigned char)*a++;
    for (int i = 1; i <= g_f.name[0] && n < 80; i++) t[1 + n++] = g_f.name[i];
    t[0] = (unsigned char)n;
}
static void title_for_hex(View* v, unsigned char* t) {
    char ty[5]; type_text(v->type, ty); int n = 0;
    for (int i = 0; i < 4; i++) t[1 + n++] = (unsigned char)ty[i];
    t[1 + n++] = ' '; { char d[8]; int k = 0; long id = v->id; int neg = id < 0; if (neg) id = -id; do { d[k++] = (char)('0' + id % 10); id /= 10; } while (id); if (neg) t[1 + n++] = '-'; while (k) t[1 + n++] = (unsigned char)d[--k]; }
    const char* a = " from "; while (*a) t[1 + n++] = (unsigned char)*a++;
    for (int i = 1; i <= g_f.name[0] && n < 80; i++) t[1 + n++] = g_f.name[i];
    t[0] = (unsigned char)n;
}

/* ---- the lists ---------------------------------------------------------------------------------------------------------- */
static int cmp_id(short a, short b) { return g_res[a].id - g_res[b].id; }
static void fill_type_rows(View* v) {                       /* the type's resources, by ID */
    v->n = 0;
    for (int i = 0; i < g_nres; i++) if (g_res[i].type == v->type) {
        int k = v->n++; v->rows[k] = (short)i;
        while (k > 0 && cmp_id(v->rows[k - 1], v->rows[k]) > 0) { short t = v->rows[k]; v->rows[k] = v->rows[k - 1]; v->rows[k - 1] = t; k--; }
    }
}
static unsigned long file_type_at(int row) {                  /* the file window's rows: each type once, in the order it first appears */
    int c = -1;
    for (int i = 0; i < g_nres; i++) {
        int seen = 0; for (int j = 0; j < i; j++) if (g_res[j].type == g_res[i].type) { seen = 1; break; }
        if (!seen && ++c == row) return g_res[i].type;
    }
    return 0;
}
static int count_types(void) { int c = 0; for (int i = 0; i < g_nres; i++) { int seen = 0; for (int j = 0; j < i; j++) if (g_res[j].type == g_res[i].type) { seen = 1; break; } if (!seen) c++; } return c; }
static int count_of(unsigned long type) { int c = 0; for (int i = 0; i < g_nres; i++) if (g_res[i].type == type) c++; return c; }

static void draw_num(long v) {
    char d[12]; int k = 0; unsigned long u = v < 0 ? (unsigned long)-v : (unsigned long)v; unsigned char s[14]; int n = 0;
    do { d[k++] = (char)('0' + u % 10); u /= 10; } while (u);
    if (v < 0) s[1 + n++] = '-';
    while (k) s[1 + n++] = (unsigned char)d[--k];
    s[0] = (unsigned char)n; DrawString(s);
}
static void draw_text(const unsigned char* p, int max) { unsigned char s[256]; int n = p[0] < max ? p[0] : max; s[0] = (unsigned char)n; for (int i = 0; i < n; i++) s[1 + i] = p[1 + i]; DrawString(s); }

/* ---- the file window's icon grid --------------------------------------------------------------------------------------------- */
static const unsigned char* app_res(unsigned long rtype, const char* t4, long* len);
static void redraw(View* v);
static int name_is(const unsigned char* nm, const char* t4);
typedef struct PixArgs { unsigned long long px; long w, h, x, y; unsigned long solid; Rect clip; } PixArgs;
static unsigned g_icpx[32 * 32];
static int icon_of(unsigned long type, unsigned* px) {          /* the 32x32 colour icon of the type (its 'icns' is named for it), else the generic one; 0 when there is none */
    char t4[5]; type_text(type, t4);
    for (int pass = 0; pass < 2; pass++) {
        long len; const unsigned char* d = app_res(FOURCC('i','c','n','s'), pass ? "????" : t4, &len); int w, h;
        if (d && icon_decode(FOURCC('i','c','n','s'), d, len, px, &w, &h) && w == 32 && h == 32) return 1;
    }
    return 0;
}
/* the picker of a type: the open file's own 'PICK' named for it first, then ResEdit's */
static int pick_find(unsigned long type, Pick* p) {
    char t4[5]; type_text(type, t4);
    for (int i = 0; i < g_nres; i++)
        if (g_res[i].type == FOURCC('P','I','C','K') && g_res[i].nameOff >= 0 && name_is(g_pool + g_res[i].nameOff, t4) && pick_parse(g_pool + g_res[i].off, g_res[i].size, p)) return 1;
    long len; const unsigned char* d = app_res(FOURCC('P','I','C','K'), t4, &len);
    return d && pick_parse(d, len, p);
}
/* The icon LDEF draws a resource that is an icon (any depth) as itself, the 'pat ' LDEF a pattern; 0 when the item has nothing to show. */
static int item_picture(const View* v, const Res* e, unsigned* px, int* w, int* h) {
    if (v->pk.ldef == FOURCC('i','c','o','n')) return icon_decode(e->type, g_pool + e->off, e->size, px, w, h);
    if (v->pk.ldef == FOURCC('p','a','t',' ')) { *w = 32; *h = 32; return pat_decode(g_pool + e->off, e->size, px); }
    return 0;
}
static void num_str(long val, unsigned char* out) {
    char d[12]; int k = 0, n = 0; unsigned long u = val < 0 ? (unsigned long)-val : (unsigned long)val;
    do { d[k++] = (char)('0' + u % 10); u /= 10; } while (u);
    if (val < 0) out[1 + n++] = '-';
    while (k) out[1 + n++] = (unsigned char)d[--k];
    out[0] = (unsigned char)n;
}
static void sink(unsigned* px, int count) {                     /* the chosen icon sinks towards blue */
    for (int i = 0; i < count; i++) { unsigned c = px[i]; px[i] = (c & 0xFF000000u) | ((((c >> 16 & 255) + 0x20) / 2) << 16) | ((((c >> 8 & 255) + 0x20) / 2) << 8) | (((c & 255) + 0x90) / 2); }
}
static void draw_grid(View* v) {
    Rect r; view_rect(v, &r); int vis = rows_visible(v), cols = grid_cols(v), cw = cell_w(v), ch = cell_h(v);
    TextFont(3); TextSize(9); TextFace(0);
    for (int gy = 0; gy <= vis; gy++) {
        for (int gx = 0; gx < cols; gx++) {
            long idx = (v->top + gy) * cols + gx; if (idx >= v->n) return;
            short x = (short)(r.left + gx * cw), y = (short)(r.top + gy * ch); int sel = idx == v->sel;
            unsigned char label[40]; int pw = 0, ph = 0, have = 0;
            if (v->kind == kFileWin) {
                unsigned long t = file_type_at((int)idx); char ty[5]; type_text(t, ty); label[0] = 4; for (int i = 0; i < 4; i++) label[1 + i] = (unsigned char)ty[i];
                if (icon_of(t, g_icpx)) { have = 1; pw = 32; ph = 32; }
            } else {
                const Res* e = &g_res[v->rows[idx]]; const unsigned char* nm = name_of(e);
                if ((v->pk.flags & PK_NAMES) && nm && nm[0]) { int n = nm[0] < 36 ? nm[0] : 36; label[0] = (unsigned char)n; for (int i = 0; i < n; i++) label[1 + i] = nm[1 + i]; }
                else num_str(e->id, label);
                have = item_picture(v, e, g_icpx, &pw, &ph);
            }
            if (have) {
                if (sel) sink(g_icpx, pw * ph);
                PixArgs a = { (unsigned long long)(unsigned long)g_icpx, pw, ph, x + (cw - pw) / 2, y + (ch - 14 - ph) / 2, 0, { r.top, r.left, r.bottom, r.right } };
                LZDrawPixels(&a);
            }
            short w = StringWidth(label); if (w > cw - 2) w = (short)(cw - 2);
            short lx = (short)(x + (cw - w) / 2), by = (short)(y + ch - 6);
            MoveTo(lx, by); DrawString(label);
            if (sel) { Rect lr = { (short)(by - 10), (short)(lx - 2), (short)(by + 4), (short)(lx + w + 2) }; InvertRect(&lr); }
        }
    }
}
static void grid_show(View* v, int idx) {                      /* choose a type and scroll it into view */
    if (idx < 0) idx = 0;
    if (idx >= v->n) idx = v->n - 1;
    v->sel = idx;
    long line = idx / grid_cols(v); int vis = rows_visible(v);
    if (line < v->top) v->top = line; else if (line >= v->top + vis) v->top = line - vis + 1;
    fix_bar(v); redraw(v);
}

static void draw_list(View* v) {
    if (is_grid(v)) { draw_grid(v); return; }
    Rect r; view_rect(v, &r); int vis = rows_visible(v);
    TextFont(3); TextSize(12); TextFace(0);
    for (int i = 0; i <= vis; i++) {
        long row = v->top + i; if (row >= v->n) break;
        short y = (short)(r.top + i * ROWH);
        MoveTo(8, (short)(y + 12));
        const Res* e = &g_res[v->rows[row]];
        draw_num(e->id); MoveTo(70, (short)(y + 12));
        const unsigned char* nm = name_of(e); if (nm) draw_text(nm, 30);
        MoveTo(370, (short)(y + 12)); draw_num(e->size);
        if (row == v->sel) { Rect hr = { y, r.left, (short)(y + ROWH), r.right }; InvertRect(&hr); }
    }
}

/* ---- the hex editor --------------------------------------------------------------------------------------------------- */
#define HX0   62
#define HXW   20
#define ASC0  (HX0 + 16 * HXW + 4 * 6 + 10)
#define ASCW  8
static short hex_x(int b) { return (short)(HX0 + b * HXW + (b / 4) * 6); }
static Res* hex_res(View* v) { int i = find_res(v->type, v->id); return i < 0 ? 0 : &g_res[i]; }

static void draw_hex(View* v) {
    Res* e = hex_res(v); if (!e) return;
    Rect r; view_rect(v, &r); int vis = rows_visible(v);
    TextFont(3); TextSize(10); TextFace(0);
    for (int i = 0; i <= vis; i++) {
        long row = v->top + i; if (row >= v->n) break;
        short y = (short)(r.top + i * HEXH), base = (short)(y + 12);
        unsigned char o[8]; o[0] = 6; for (int k = 0; k < 6; k++) o[1 + k] = (unsigned char)kHex[(row * 16 >> (20 - 4 * k)) & 15];
        MoveTo(4, base); DrawString(o);
        for (int b = 0; b < 16; b++) {
            long p = row * 16 + b; if (p >= e->size) break;
            unsigned char c = g_pool[e->off + p], hx[3] = { 2, (unsigned char)kHex[c >> 4], (unsigned char)kHex[c & 15] }, ch[2] = { 1, (unsigned char)((c >= 32 && c < 127) ? c : '.') };
            MoveTo(hex_x(b), base); DrawString(hx);
            MoveTo((short)(ASC0 + b * ASCW), base); DrawString(ch);
        }
    }
    if (v->pos >= v->top * 16 && v->pos <= v->top * 16 + (long)(vis + 1) * 16 - 1) {          /* the byte being edited: its cell in the pane that has the keys, a frame round its twin */
        long row = v->pos / 16 - v->top; int b = (int)(v->pos % 16); short y = (short)(r.top + row * HEXH);
        Rect hexc = { y, (short)(hex_x(b) - 2), (short)(y + HEXH), (short)(hex_x(b) + 18) }, ascc = { y, (short)(ASC0 + b * ASCW - 1), (short)(y + HEXH), (short)(ASC0 + b * ASCW + ASCW) };
        if (v->pane == 0) { InvertRect(&hexc); FrameRect(&ascc); } else { InvertRect(&ascc); FrameRect(&hexc); }
    }
}
static void hex_set_pos(View* v, long pos) {
    Res* e = hex_res(v); if (!e) return;
    if (pos < 0) pos = 0;
    if (pos > e->size) pos = e->size;
    v->pos = pos; v->nib = 0;
    long row = pos / 16; int vis = rows_visible(v);
    if (row < v->top) v->top = row; else if (row >= v->top + vis) v->top = row - vis + 1;
    fix_bar(v);
}
static void hex_resize_rows(View* v) { Res* e = hex_res(v); v->n = e ? (int)(e->size / 16 + 1) : 1; fix_bar(v); }
static void res_changed(unsigned long type, short id, const View* except);
static void hex_type(View* v, char ch) {
    Res* e = hex_res(v); if (!e) return;
    int val = -1;
    if (v->pane == 0) {
        if (ch >= '0' && ch <= '9') val = ch - '0'; else if (ch >= 'a' && ch <= 'f') val = ch - 'a' + 10; else if (ch >= 'A' && ch <= 'F') val = ch - 'A' + 10;
        if (val < 0) return;
    } else if ((unsigned char)ch < 32 || ch == 127) return;
    if (v->pos == e->size && !res_resize(e, e->size + 1)) { SysBeep(1); return; }          /* typing at the end makes the resource longer */
    unsigned char* b = g_pool + e->off + v->pos;
    if (v->pane == 0) {
        if (v->nib == 0) { *b = (unsigned char)((*b & 0x0F) | (val << 4)); v->nib = 1; }
        else { *b = (unsigned char)((*b & 0xF0) | val); v->nib = 0; v->pos++; }
    } else { *b = (unsigned char)ch; v->pos++; }
    g_f.dirty = 1; hex_resize_rows(v); res_changed(v->type, v->id, v);
    long row = v->pos / 16; int vis = rows_visible(v);
    if (row >= v->top + vis) v->top = row - vis + 1;
    fix_bar(v);
}

/* ---- files ------------------------------------------------------------------------------------------------------------- */
static void redraw(View* v) { Rect pr; GetWindowPortBounds(v->w, &pr); SetPort(v->w); InvalRect(&pr); }
static void open_hex(unsigned long type, short id);

/* ---- the template editor ---------------------------------------------------------------------------------------------- */
static int name_is(const unsigned char* nm, const char* t4) { return nm[0] == 4 && nm[1] == (unsigned char)t4[0] && nm[2] == (unsigned char)t4[1] && nm[3] == (unsigned char)t4[2] && nm[4] == (unsigned char)t4[3]; }

/* This program's own resource fork, read once: its built-in templates are in it. */
static void app_fork_load(void) {
    if (g_appRead) return;
    g_appRead = 1; g_appLen = 0;
    long ao[2]; unsigned char an[34]; short ref; long eof = 0;
    if (LZGetAppFile(ao, an) <= 0 || HOpenRF((short)ao[0], ao[1], an, 1, &ref)) return;
    GetEOF(ref, &eof);
    if (eof > 0 && eof <= (long)sizeof g_app) {
        long n = eof; SetFPos(ref, 1, 0);
        if (FSRead(ref, &n, g_app) == 0 && n == eof) g_appLen = eof;
    }
    FSClose(ref);
}
static const unsigned char* app_res(unsigned long rtype, const char* t4, long* len) {      /* the resource of that type in this program's fork whose NAME is t4 */
    app_fork_load();
    if (g_appLen < 30) return 0;
    unsigned long dOff = be32(g_app), mOff = be32(g_app + 4), mLen = be32(g_app + 12);
    if (mLen < 30 || mOff + mLen > (unsigned long)g_appLen) return 0;
    const unsigned char* m = g_app + mOff;
    unsigned tl = be16(m + 24), nl = be16(m + 26);
    if (be16(m + tl) == 0xFFFF) return 0;
    int nt = (int)be16(m + tl) + 1;
    for (int t = 0; t < nt; t++) {
        const unsigned char* te = m + tl + 2 + 8 * t;
        if (be32(te) != rtype) continue;
        int cnt = (int)be16(te + 4) + 1; unsigned ro = be16(te + 6);
        for (int k = 0; k < cnt; k++) {
            const unsigned char* r = m + tl + ro + 12 * k; unsigned no = be16(r + 2);
            if (no == 0xFFFF || !name_is(m + nl + no, t4)) continue;
            unsigned long d = dOff + (((unsigned long)r[5] << 16) | ((unsigned long)r[6] << 8) | r[7]);
            if (d + 4 > (unsigned long)g_appLen) return 0;
            long n = (long)be32(g_app + d);
            if (n < 0 || (long)d + 4 + n > g_appLen) return 0;
            *len = n; return g_app + d + 4;
        }
    }
    return 0;
}
/* the template for a type: the open file's own first, then this program's */
static const unsigned char* tmpl_find(unsigned long type, long* len) {
    char t4[5]; type_text(type, t4);
    for (int i = 0; i < g_nres; i++)
        if (g_res[i].type == FOURCC('T','M','P','L') && g_res[i].nameOff >= 0 && name_is(g_pool + g_res[i].nameOff, t4)) { *len = g_res[i].size; return g_pool + g_res[i].off; }
    return app_res(FOURCC('T','M','P','L'), t4, len);
}

static TDoc* view_doc(View* v) { return &g_tdoc[v->tdoc]; }
static void tmpl_rows(View* v) {
    TDoc* t = view_doc(v); v->n = 0;
    for (int i = 0; i < t->nc; i++) if (tmpl_row_visible(t, i)) v->rows[v->n++] = (short)i;
}
static int tmpl_row_of(View* v, int cell) { for (int r = 0; r < v->n; r++) if (v->rows[r] >= cell) return r; return v->n ? v->n - 1 : -1; }
static void tmpl_begin_edit(View* v) {                       /* the chosen row, if it is text, is open for typing */
    v->editing = 0;
    if (v->sel < 0 || v->sel >= v->n) return;
    TDoc* t = view_doc(v); int cell = v->rows[v->sel];
    if (tmpl_cell_edit(t, cell) != TE_TEXT) return;
    tmpl_cell_text(t, cell, v->ebuf, sizeof v->ebuf);
    int n = 0; while (v->ebuf[n]) n++;
    v->elen = n; v->editing = 1;
}
static void tmpl_write_back(View* v) {                       /* the document's bytes into the resource, in the pool */
    TDoc* t = view_doc(v); Res* e = hex_res(v); if (!e) return;
    long n = tmpl_encode(t, g_enc, sizeof g_enc);
    if (n < 0 || !res_resize(e, n)) { LZConfirm(ps("That resource has grown past what this program can hold."), ps("OK"), ps("")); return; }
    for (long i = 0; i < n; i++) g_pool[e->off + i] = g_enc[i];
    g_f.dirty = 1; res_changed(v->type, v->id, v);
}
static void tmpl_reload(View* v) {                           /* the resource's bytes changed elsewhere: read them again */
    Res* e = hex_res(v); if (!e) return;
    TDoc* t = view_doc(v);
    if (!tmpl_decode(t, g_pool + e->off, e->size)) { LZConfirm(ps(t->err ? t->err : "That resource no longer fits its template."), ps("OK"), ps("")); free_view(v); return; }
    tmpl_rows(v); if (v->sel >= v->n) v->sel = v->n - 1;
    tmpl_begin_edit(v); fix_bar(v); redraw(v);
}
static void res_changed(unsigned long type, short id, const View* except) {
    for (int i = 0; i < MAXVIEW; i++) {
        View* w = &g_view[i];
        if (!w->w || w == except || w->type != type || w->id != id) continue;
        if (w->kind == kHexWin) { hex_resize_rows(w); redraw(w); }
        else if (w->kind == kTmplWin) tmpl_reload(w);
    }
}
static int tmpl_commit(View* v) {                            /* what was typed into the chosen row takes effect; 0 when it is not a good value */
    if (!v->editing) return 1;
    TDoc* t = view_doc(v); int cell = v->rows[v->sel]; char cur[200];
    v->ebuf[v->elen] = 0; tmpl_cell_text(t, cell, cur, sizeof cur);
    int same = 1; for (int i = 0; same; i++) { if (cur[i] != v->ebuf[i]) same = 0; if (!cur[i]) break; }
    if (same) return 1;
    if (!tmpl_cell_set(t, cell, v->ebuf)) { SysBeep(1); if (t->bad) tmpl_reload(v); return 0; }
    tmpl_write_back(v); tmpl_rows(v); tmpl_begin_edit(v);
    return 1;
}
static void tmpl_select(View* v, int row) {
    if (!tmpl_commit(v)) return;
    if (row < 0) row = 0;
    if (row >= v->n) row = v->n - 1;
    v->sel = row;
    int vis = rows_visible(v); if (row < v->top) v->top = row; else if (row >= v->top + vis) v->top = row - vis + 1;
    tmpl_begin_edit(v); fix_bar(v); redraw(v);
}
static int open_tmpl(unsigned long type, short id) {         /* 0 when the type has no template (or it will not do) */
    for (int i = 0; i < MAXVIEW; i++) if (g_view[i].w && g_view[i].kind == kTmplWin && g_view[i].type == type && g_view[i].id == id) { if (FrontWindow() != g_view[i].w) SelectWindow(g_view[i].w); return 1; }
    long tl; const unsigned char* tp = tmpl_find(type, &tl); if (!tp) return 0;
    int slot = -1; for (int i = 0; i < 3; i++) if (!g_tdocUsed[i]) { slot = i; break; }
    if (slot < 0) { SysBeep(1); return 1; }
    TDoc* t = &g_tdoc[slot]; int ri = find_res(type, id); if (ri < 0) return 0;
    if (!tmpl_parse(t, tp, tl)) { LZConfirm(ps(t->err ? t->err : "That template cannot be used."), ps("OK"), ps("")); return 0; }
    if (!tmpl_decode(t, g_pool + g_res[ri].off, g_res[ri].size)) { LZConfirm(ps(t->err ? t->err : "That resource does not fit its template."), ps("OK"), ps("")); return 0; }
    unsigned char ti[100]; View tmp; tmp.type = type; tmp.id = id; title_for_hex(&tmp, ti);
    View* v = new_view(kTmplWin, ti, 520, 300);
    if (!v) return 1;
    g_tdocUsed[slot] = 1; v->tdoc = slot; v->type = type; v->id = id;
    tmpl_rows(v); v->sel = v->n ? 0 : -1; tmpl_begin_edit(v); layout(v);
    return 1;
}
static void open_default(unsigned long type, short id) { if (!open_tmpl(type, id)) open_hex(type, id); }

#define TMPL_VAL 230
static void draw_tmpl(View* v) {
    TDoc* t = view_doc(v); Rect r; view_rect(v, &r); int vis = rows_visible(v);
    TextFont(3); TextSize(12);
    for (int i = 0; i <= vis; i++) {
        long row = v->top + i; if (row >= v->n) break;
        int cell = v->rows[row]; short y = (short)(r.top + i * ROWH), base = (short)(y + 12);
        int kind = tmpl_cell_kind(t, cell);
        char lab[48], val[200];
        tmpl_cell_label(t, cell, lab, sizeof lab);
        short ind = (short)(8 + 12 * t->c[cell].depth);
        TextFace(kind == TK_ITEM || kind == TK_LIST ? 1 : 0);
        MoveTo(ind, base); DrawString(ps(lab));
        TextFace(0);
        if (kind == TK_DIVIDER) { MoveTo(ind, (short)(y + 8)); LineTo((short)(r.right - 8), (short)(y + 8)); continue; }
        int ed = tmpl_cell_edit(t, cell);
        if (row == v->sel && v->editing) { v->ebuf[v->elen] = 0; int n = 0; for (; n < 190 && v->ebuf[n]; n++) val[n] = v->ebuf[n]; val[n] = '|'; val[n + 1] = 0; }
        else if (ed == TE_TOGGLE) { const char* s = tmpl_cell_on(t, cell) ? "[X]" : "[ ]"; int n = 0; while (s[n]) { val[n] = s[n]; n++; } val[n] = 0; }
        else tmpl_cell_text(t, cell, val, sizeof val);
        MoveTo(TMPL_VAL, base); DrawString(ps(val));
        if (row == v->sel) { Rect fr = { y, (short)(TMPL_VAL - 4), (short)(y + ROWH), (short)(r.right - 2) }; FrameRect(&fr); }
    }
}

static void refresh_views(void) {
    for (int i = 0; i < MAXVIEW; i++) {
        View* v = &g_view[i]; if (!v->w) continue;
        if (v->kind == kFileWin) { v->n = count_types(); if (v->sel >= v->n) v->sel = -1; }
        else if (v->kind == kTypeWin) { fill_type_rows(v); if (v->sel >= v->n) v->sel = -1; }
        else if (v->kind == kTmplWin) { tmpl_reload(v); if (!v->w) continue; }
        else hex_resize_rows(v);
        fix_bar(v); redraw(v);
    }
}
static void close_views(void) { for (int i = 0; i < MAXVIEW; i++) if (g_view[i].w) free_view(&g_view[i]); }

static int save_file(void) {
    if (!g_f.open) return 1;
    if (!write_file()) { LZConfirm(ps("The file could not be saved."), ps("OK"), ps("")); return 0; }
    g_f.dirty = 0; return 1;
}
static int close_file(void) {                                 /* 0 when the user cancelled */
    if (!g_f.open) return 1;
    if (g_f.dirty) {
        unsigned char m[96]; int n = 0; const char* a = "Save changes to \xD2"; while (*a) m[1 + n++] = (unsigned char)*a++;
        for (int i = 1; i <= g_f.name[0] && n < 70; i++) m[1 + n++] = g_f.name[i];
        a = "\xD3 before closing?"; while (*a) m[1 + n++] = (unsigned char)*a++;
        m[0] = (unsigned char)n;
        short r = LZConfirm3(m);
        if (r == 2) return 0;
        if (r == 1 && !save_file()) return 0;
    }
    close_views(); g_f.open = 0; g_nres = 0; g_top = 0; return 1;
}
static void open_view_file(void) {
    View* v = new_view(kFileWin, g_f.name, (short)(BARW + 5 * CELLW), 300);
    if (!v) return;
    v->n = count_types(); layout(v);
}
static void open_file(short vref, long dir, const unsigned char* name) {
    if (!close_file()) return;
    int r = read_file(vref, dir, name);
    if (r <= 0) { LZConfirm(ps(r < 0 ? "That resource fork is larger than this program can hold." : "That file's resource fork could not be read."), ps("OK"), ps("")); return; }
    g_f.open = 1; g_f.dirty = 0; g_f.hasFile = 1; g_f.vref = vref; g_f.dir = dir; pcopy(g_f.name, name);
    open_view_file();
}
static void new_file(void) {
    StandardFileReply r; LZStandardPutFile(ps("Save new resource file as:"), ps("Untitled"), &r);
    if (!r.sfGood) return;
    if (!close_file()) return;
    if (!r.sfReplacing) HCreate(r.sfFile.vRefNum, r.sfFile.parID, r.sfFile.name, FOURCC('R','S','E','D'), FOURCC('r','s','r','c'));
    g_nres = 0; g_top = 0; parse_fork(0);
    g_f.open = 1; g_f.hasFile = 1; g_f.vref = r.sfFile.vRefNum; g_f.dir = r.sfFile.parID; pcopy(g_f.name, r.sfFile.name);
    g_f.dirty = 1; if (!save_file()) { g_f.open = 0; return; }
    open_view_file();
}

static void open_type(unsigned long type) {
    for (int i = 0; i < MAXVIEW; i++) if (g_view[i].w && g_view[i].kind == kTypeWin && g_view[i].type == type) { SelectWindow(g_view[i].w); return; }
    unsigned char t[100]; View tmp; tmp.type = type; title_for_type(&tmp, t);
    Pick pk; int grid = pick_find(type, &pk);
    View* v = new_view(kTypeWin, t, (short)(grid ? BARW + 5 * pk.cw : 440), 300);
    if (!v) return;
    v->type = type; v->grid = grid; if (grid) v->pk = pk;
    fill_type_rows(v); layout(v);
}
static void open_hex(unsigned long type, short id) {
    for (int i = 0; i < MAXVIEW; i++) if (g_view[i].w && g_view[i].kind == kHexWin && g_view[i].type == type && g_view[i].id == id) { if (FrontWindow() != g_view[i].w) SelectWindow(g_view[i].w); return; }
    unsigned char t[100]; View tmp; tmp.type = type; tmp.id = id; title_for_hex(&tmp, t);
    View* v = new_view(kHexWin, t, (short)(ASC0 + 16 * ASCW + BARW + 10), 300);
    if (!v) return;
    v->type = type; v->id = id; hex_resize_rows(v); layout(v);
}
static void new_resource(View* t) {                           /* the next free ID from 128, empty; typing in its hex editor fills it */
    if (g_nres >= MAXRES) { SysBeep(1); return; }
    short id = 128; while (find_res(t->type, id) >= 0) id++;
    Res* e = &g_res[g_nres++]; e->type = t->type; e->id = id; e->attrs = 0; e->off = g_top; e->size = 0; e->nameOff = -1;
    g_f.dirty = 1; refresh_views();
}
static void delete_resource(View* t) {
    if (t->sel < 0 || t->sel >= t->n) return;
    int k = t->rows[t->sel];
    for (int i = 0; i < MAXVIEW; i++) if (g_view[i].w && (g_view[i].kind == kHexWin || g_view[i].kind == kTmplWin) && g_view[i].type == g_res[k].type && g_view[i].id == g_res[k].id) free_view(&g_view[i]);
    for (int i = k; i < g_nres - 1; i++) g_res[i] = g_res[i + 1];
    g_nres--; t->sel = -1; g_f.dirty = 1;
    if (count_of(t->type) == 0) free_view(t);
    refresh_views();
}

/* ---- menus -------------------------------------------------------------------------------------------------------------- */
enum { mFile = 300, mResource };
enum { fNew = 1, fOpen, fSep1, fClose, fSave, fSep2, fQuit };
enum { rNew = 1, rTmpl, rHex, rSep1, rInsert, rDelItem, rDelete };

static void build_menus(void) {
    g_menu[0] = 0;                                                  /* the Apple menu is the system's */
    g_menu[1] = NewMenu(mFile, ps("File")); AppendMenu(g_menu[1], ps("New/N;Open\xC9/O;(-;Close/W;Save/S;(-;Quit/Q"));
    g_menu[2] = NewMenu(mResource, ps("Resource")); AppendMenu(g_menu[2], ps("New Resource/K;Open Using Template/T;Open Using Hex Editor/H;(-;Insert List Item/I;Delete List Item/D;Delete Resource"));
    for (int i = 1; i < 3; i++) InsertMenu(g_menu[i], 0);
    DrawMenuBar();
}
static void adjust_menus(void) {
    View* v = front_view();
    long fm = g_menu[1], rm = g_menu[2];
    if (g_f.open) { EnableItem(fm, fClose); if (g_f.dirty) EnableItem(fm, fSave); else DisableItem(fm, fSave); }
    else { DisableItem(fm, fClose); DisableItem(fm, fSave); }
    if (v && v->kind == kTypeWin) EnableItem(rm, rNew); else DisableItem(rm, rNew);
    if (v && ((v->kind == kTypeWin && v->sel >= 0) || v->kind == kHexWin || v->kind == kTmplWin)) EnableItem(rm, rHex); else DisableItem(rm, rHex);
    if (v && ((v->kind == kTypeWin && v->sel >= 0) || v->kind == kHexWin || v->kind == kTmplWin)) EnableItem(rm, rTmpl); else DisableItem(rm, rTmpl);
    if (v && v->kind == kTmplWin && v->sel >= 0 && v->sel < v->n && tmpl_can_insert(view_doc(v), v->rows[v->sel])) EnableItem(rm, rInsert); else DisableItem(rm, rInsert);
    if (v && v->kind == kTmplWin && v->sel >= 0 && v->sel < v->n && tmpl_can_delete(view_doc(v), v->rows[v->sel])) EnableItem(rm, rDelItem); else DisableItem(rm, rDelItem);
    if (v && v->kind == kTypeWin && v->sel >= 0) EnableItem(rm, rDelete); else DisableItem(rm, rDelete);
}
static void show_about(void) {
    if (g_about) { SelectWindow(g_about); return; }
    Rect b = { 110, 150, 250, 450 };
    g_about = NewWindow(0, &b, ps(""), 1, 1, (void*)-1, 0, 0);
}
static void draw_about(void) {
    Rect pr; GetWindowPortBounds(g_about, &pr); SetPort(g_about); EraseRect(&pr);
    TextFont(0); TextSize(12); TextFace(1); MoveTo(20, 34); DrawString(ps("ResEdit 5.0"));
    TextFont(3); TextSize(12); TextFace(0);
    MoveTo(20, 60); DrawString(ps("A resource editor for LazarusOS"));
    MoveTo(20, 80); DrawString(ps("Runs as a ring-3 application."));
    MoveTo(20, 118); DrawString(ps("Click to close."));
}
static void do_menu(long r) {
    short m = (short)(r >> 16), i = (short)(r & 0xFFFF); View* v = front_view();
    if (!m || !i) return;
    if (m == 128) { if (i == 2) show_about(); }
    else if (m == mFile) {
        if (i == fNew) new_file();
        else if (i == fOpen) { StandardFileReply sf; LZStandardGetFile(0, 0, &sf); if (sf.sfGood) open_file(sf.sfFile.vRefNum, sf.sfFile.parID, sf.sfFile.name); }
        else if (i == fClose) close_file();
        else if (i == fSave) save_file();
        else if (i == fQuit) g_quit = 1;
    }
    else if (m == mResource && v) {
        if (i == rNew && v->kind == kTypeWin) new_resource(v);
        else if (i == rHex || i == rTmpl) {
            unsigned long ty = 0; short id = 0; int ok = 0;
            if (v->kind == kTypeWin && v->sel >= 0) { ty = g_res[v->rows[v->sel]].type; id = g_res[v->rows[v->sel]].id; ok = 1; }
            else if (v->kind == kHexWin || v->kind == kTmplWin) { ty = v->type; id = v->id; ok = 1; }
            if (ok && i == rHex) open_hex(ty, id);
            else if (ok && !open_tmpl(ty, id)) { LZConfirm(ps("There is no template for that type. Add a TMPL resource named for the type to the file."), ps("OK"), ps("")); }
        }
        else if (i == rInsert && v->kind == kTmplWin && v->sel >= 0) {
            if (tmpl_commit(v)) {
                int at = tmpl_insert_item(view_doc(v), v->rows[v->sel]);
                if (at >= 0) { tmpl_write_back(v); tmpl_rows(v); v->sel = tmpl_row_of(v, at); tmpl_begin_edit(v); fix_bar(v); redraw(v); } else SysBeep(1);
            }
        }
        else if (i == rDelItem && v->kind == kTmplWin && v->sel >= 0) {
            if (tmpl_commit(v)) {
                int at = tmpl_delete_item(view_doc(v), v->rows[v->sel]);
                if (at >= 0) { tmpl_write_back(v); tmpl_rows(v); v->sel = tmpl_row_of(v, at); tmpl_begin_edit(v); fix_bar(v); redraw(v); } else SysBeep(1);
            }
        }
        else if (i == rDelete && v->kind == kTypeWin) delete_resource(v);
    }
}

/* ---- the event loop ------------------------------------------------------------------------------------------------------ */
static void set_top(View* v, long t) { v->top = t; fix_bar(v); redraw(v); }
static void content_click(View* v, EventRecord* e) {
    if (FrontWindow() != v->w) { SelectWindow(v->w); return; }
    Point lp = e->where; SetPort(v->w); GlobalToLocal(&lp);
    long c = 0; short cp = FindControl(lp, v->w, &c);
    if (cp && c && c == v->vbar) {
        short tp = TrackControl(c, lp, 0); int vis = rows_visible(v);
        if (tp == 20) set_top(v, v->top - 1); else if (tp == 21) set_top(v, v->top + 1);
        else if (tp == 22) set_top(v, v->top - (vis - 1)); else if (tp == 23) set_top(v, v->top + (vis - 1));
        else if (tp == 129) set_top(v, GetControlValue(c));
        return;
    }
    Rect r; view_rect(v, &r);
    if (v->kind == kHexWin) {
        Res* res = hex_res(v); if (!res) return;
        long row = v->top + (lp.v - r.top) / HEXH; int b = -1, pane = 0;
        for (int k = 0; k < 16; k++) if (lp.h >= hex_x(k) - 2 && lp.h < hex_x(k) + 18) { b = k; pane = 0; }
        if (b < 0) for (int k = 0; k < 16; k++) if (lp.h >= ASC0 + k * ASCW && lp.h < ASC0 + (k + 1) * ASCW) { b = k; pane = 1; }
        if (b < 0 || row < 0) return;
        v->pane = pane; hex_set_pos(v, row * 16 + b); redraw(v);
        return;
    }
    if (v->kind == kTmplWin) {
        int tr = (int)(v->top + (lp.v - r.top) / ROWH);
        if (lp.v < r.top || lp.h >= r.right || tr >= v->n) return;
        tmpl_select(v, tr);
        if (v->sel == tr && tmpl_cell_edit(view_doc(v), v->rows[tr]) == TE_TOGGLE) { tmpl_cell_toggle(view_doc(v), v->rows[tr]); tmpl_write_back(v); redraw(v); }
        return;
    }
    int row;
    if (lp.v < r.top || lp.h >= r.right) return;
    if (is_grid(v)) { int cols = grid_cols(v); int cx = (lp.h - r.left) / cell_w(v); row = cx >= cols ? v->n : (int)((v->top + (lp.v - r.top) / cell_h(v)) * cols + cx); }
    else row = (int)(v->top + (lp.v - r.top) / ROWH);
    if (row >= v->n) { v->sel = -1; redraw(v); return; }
    int dbl = row == v->lastRow && e->when - v->lastWhen < 30;
    v->sel = row; v->lastRow = row; v->lastWhen = e->when; redraw(v);
    if (dbl) {
        if (v->kind == kFileWin) open_type(file_type_at(row));
        else open_default(g_res[v->rows[row]].type, g_res[v->rows[row]].id);
    }
}
static void handle_mouse(EventRecord* e) {
    void* hit = 0; short part = FindWindow(e->where, &hit);
    Rect drag = { 30, 0, 700, 1400 };
    if (part == 1) { adjust_menus(); long r = MenuSelect(e->where); do_menu(r); HiliteMenu(0); return; }
    if (g_about && hit == g_about) { DisposeWindow(g_about); g_about = 0; return; }
    View* v = view_of(hit); if (!v) return;
    if (part == 3) content_click(v, e);
    else if (part == 6) { if (TrackGoAway(v->w, e->where)) { if (v->kind == kFileWin) close_file(); else free_view(v); } }
    else if (part == 4) { if (FrontWindow() != v->w) SelectWindow(v->w); DragWindow(v->w, e->where, &drag); }
    else if (part == 5) {
        if (FrontWindow() != v->w) SelectWindow(v->w);
        Rect lim = { 90, 160, 700, 1400 }; long sz = GrowWindow(v->w, e->where, &lim);
        if (sz) { SizeWindow(v->w, (short)(sz & 0xFFFF), (short)(sz >> 16), 1); layout(v); }
    }
    else if (part == 7 || part == 8) { if (FrontWindow() != v->w) SelectWindow(v->w); if (TrackBox(v->w, e->where, part)) { ZoomWindow(v->w, part, 1); layout(v); } }
    else if (part == 20) { if (TrackBox(v->w, e->where, part)) { LZShadeWindow(v->w); layout(v); } }
}
static void handle_key(EventRecord* e) {
    char ch = (char)(e->message & 0xFF);
    if (e->modifiers & 0x100) {
        if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32);
        adjust_menus(); long r = MenuKey(ch); if (r) { do_menu(r); HiliteMenu(0); }
        return;
    }
    if (g_about && FrontWindow() == g_about) { DisposeWindow(g_about); g_about = 0; return; }
    View* v = front_view(); if (!v) return;
    if (v->kind == kHexWin) {
        Res* res = hex_res(v); if (!res) return;
        if (ch == 0x1C) hex_set_pos(v, v->pos - 1);                       /* the arrow keys */
        else if (ch == 0x1D) hex_set_pos(v, v->pos + 1);
        else if (ch == 0x1E) hex_set_pos(v, v->pos - 16);
        else if (ch == 0x1F) hex_set_pos(v, v->pos + 16);
        else if (ch == 9) { v->pane ^= 1; v->nib = 0; }
        else hex_type(v, ch);
        redraw(v); return;
    }
    if (v->kind == kTmplWin) {
        TDoc* t = view_doc(v);
        if (ch == 0x1E) tmpl_select(v, v->sel - 1);
        else if (ch == 0x1F || ch == '\r' || ch == 3 || ch == '\t') { if (tmpl_commit(v)) tmpl_select(v, v->sel + 1); }
        else if (ch == 0x1B) { tmpl_begin_edit(v); redraw(v); }
        else if (v->editing && (ch == 8 || ch == 127)) { if (v->elen > 0) v->elen--; redraw(v); }
        else if (v->editing && (unsigned char)ch >= 32 && ch != 127) { if (v->elen < (int)sizeof v->ebuf - 2) v->ebuf[v->elen++] = ch; redraw(v); }
        else if (ch == ' ' && v->sel >= 0 && v->sel < v->n && tmpl_cell_edit(t, v->rows[v->sel]) == TE_TOGGLE) { tmpl_cell_toggle(t, v->rows[v->sel]); tmpl_write_back(v); redraw(v); }
        return;
    }
    if (is_grid(v)) {                                              /* a grid: the arrows go by cell and by row of cells */
        int cols = grid_cols(v), step = 0;
        if (ch == 0x1C) step = -1; else if (ch == 0x1D) step = 1; else if (ch == 0x1E) step = -cols; else if (ch == 0x1F) step = cols;
        if (step && v->n) grid_show(v, v->sel < 0 ? (step > 0 ? 0 : v->n - 1) : v->sel + step);
        else if (ch == 13 && v->sel >= 0) { if (v->kind == kFileWin) open_type(file_type_at(v->sel)); else open_default(g_res[v->rows[v->sel]].type, g_res[v->rows[v->sel]].id); }
        return;
    }
    int step = 0; if (ch == 0x1E) step = -1; else if (ch == 0x1F) step = 1;
    if (step && v->n) {
        v->sel = v->sel < 0 ? (step > 0 ? 0 : v->n - 1) : v->sel + step;
        if (v->sel < 0) v->sel = 0;
        if (v->sel >= v->n) v->sel = v->n - 1;
        int vis = rows_visible(v); if (v->sel < v->top) v->top = v->sel; else if (v->sel >= v->top + vis) v->top = v->sel - vis + 1;
        fix_bar(v); redraw(v);
    } else if (ch == 13 && v->sel >= 0) {
        if (v->kind == kFileWin) open_type(file_type_at(v->sel)); else open_default(g_res[v->rows[v->sel]].type, g_res[v->rows[v->sel]].id);
    }
}

int user_main(long arg) {
    (void)arg;
    build_menus();
    { long od[2]; unsigned char on[34]; if (LZGetOpenDoc(od, on) > 0) open_file((short)od[0], od[1], on); }
    for (;;) {
        EventRecord e;
        long od[2]; unsigned char on[34];
        if (LZGetOpenDoc(od, on) > 0) open_file((short)od[0], od[1], on);                  /* a file the Finder handed us */
        if (g_quit) { g_quit = 0; if (close_file()) break; }
        if (!WaitNextEvent(0xFFFF, &e, 4, 0) || !e.what) continue;
        if (e.what == 15 && (e.message >> 24) == 0xFD) { adjust_menus(); do_menu((long)((((e.message >> 12) & 0xFFF) << 16) | (e.message & 0xFFF))); HiliteMenu(0); }
        else if (e.what == 1) handle_mouse(&e);
        else if (e.what == 3 || e.what == 5) handle_key(&e);
        else if (e.what == 6) {
            void* w = (void*)e.message;
            if (g_about && w == g_about) { BeginUpdate(w); draw_about(); EndUpdate(w); }
            else {
                View* v = view_of(w);
                if (v) {
                    BeginUpdate(w); SetPort(w); Rect pr; GetWindowPortBounds(w, &pr); EraseRect(&pr);
                    if (v->kind == kHexWin) draw_hex(v); else if (v->kind == kTmplWin) draw_tmpl(v); else draw_list(v);
                    DrawControls(w); DrawGrowIcon(w); EndUpdate(w);
                }
            }
        }
    }
    close_views();
    if (g_about) DisposeWindow(g_about);
    return 0;
}
