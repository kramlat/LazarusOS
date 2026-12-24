/*
 * Scrapbook as a ring-3 application: an LO64 PEF fragment that is the data fork of Applications/Scrapbook ('APPL' 'movr').
 * Original code written against the Toolbox as the kernel exports it to user processes (include/Platform/UserAPI.h).
 * It shows the pictures (PICT), texts (TEXT) and sounds ('snd ') held in the resource fork of the System Folder's "Scrapbook File", one at a
 * time. The window follows the layout of the original's dialog items: a framed area for the item, a horizontal bar
 * under it that pages through the items, and two information boxes below. Copy puts the item on the Clipboard; Paste adds
 * the Clipboard's picture or text as a new item at the end; Cut and Clear remove the item. Every change is written to the file.
 * A Scrapbook file is a document that can be shared: opening one (from the Finder or File > Open) shows that file; with none
 * given, the Scrapbook File in the System Folder is shown.
 */
#include "SystemTypes.h"
#include "UserMain.h"
#include "Platform/UserAPI.h"
#include "Platform/UserResourceManager.h"

#define PICTMAX   (128 * 1024)               /* a picture the Clipboard and the drawing call can carry */
#define kPICT     FOURCC('P','I','C','T')
#define kTEXT     FOURCC('T','E','X','T')
#define kSND      FOURCC('s','n','d',' ')
#define kSFIL     FOURCC('s','f','i','l')       /* the type of a Scrapbook file (as on the Mac) */
#define kMOVR     FOURCC('m','o','v','r')       /* the Scrapbook's creator */
enum { mFile = 300, mEdit };
enum { fOpen = 1, fClose = 3, fQuit };
enum { eUndo = 1, eCut = 3, eCopy, ePaste, eClear };

/* The window's layout, in the window's own coordinates: the frame around the item, the item's area, the bar, the two boxes. */
static const Rect kFrame     = {   5,   5, 203, 379 };
static const Rect kArea      = {  12,  12, 196, 372 };
static const Rect kBar       = { 208,  12, 224, 372 };
static const Rect kInfoLeft  = { 230,  10, 265, 194 };
static const Rect kInfoRight = { 230, 200, 265, 378 };

typedef struct Item { RMType type; short id; unsigned char name[32]; } Item;

static Item  g_item[RM_ENTS];
static int   g_n, g_cur;                     /* how many items, and which is shown (0-based) */
static short g_ref;                          /* the Scrapbook File's resource file, 0 when it could not be opened */
static void* g_win; static long g_bar;
static void* g_about;
static long  g_menu[2];
static long  g_play;                         /* the Play button, there while the item shown is a sound */
static int   g_quit;
static unsigned char g_clip[PICTMAX];        /* the Clipboard's bytes for Copy and Paste */

static unsigned char g_ps[4][256]; static int g_psi;
static ConstStr255Param ps(const char* s) { unsigned char* p = g_ps[g_psi++ & 3]; int n = 0; while (s[n] && n < 255) { p[1 + n] = (unsigned char)s[n]; n++; } p[0] = (unsigned char)n; return p; }

/* A Pascal string built from pieces: text and numbers. */
typedef struct Line { unsigned char s[96]; } Line;
static void put_text(Line* l, const char* t) { while (*t && l->s[0] < 94) l->s[1 + l->s[0]++] = (unsigned char)*t++; }
static void put_pascal(Line* l, const unsigned char* p) { for (int i = 1; i <= p[0] && l->s[0] < 94; i++) l->s[1 + l->s[0]++] = p[i]; }
static void put_num(Line* l, long v) {
    char r[12]; int n = 0;
    do { r[n++] = (char)('0' + v % 10); v /= 10; } while (v > 0);
    while (n && l->s[0] < 94) l->s[1 + l->s[0]++] = (unsigned char)r[--n];
}

static void fix_bar(void);

/* ---- the items ----------------------------------------------------------------------------------------------------- */
static void load_items(void) {                       /* the pictures and texts in the file, in the order of their IDs */
    g_n = 0;
    RMType t; short id; unsigned char nm[32];
    for (int i = 0; GetResEntry(g_ref, i, &t, &id, nm, 0) && g_n < RM_ENTS; i++) {
        if (t != kPICT && t != kTEXT && t != kSND) continue;
        int at = g_n++;
        while (at > 0 && g_item[at - 1].id > id) { g_item[at] = g_item[at - 1]; at--; }
        g_item[at].type = t; g_item[at].id = id;
        for (int k = 0; k <= nm[0]; k++) g_item[at].name[k] = nm[k];
    }
    if (g_cur >= g_n) g_cur = g_n ? g_n - 1 : 0;
}
static void close_file(void) {
    if (g_ref) CloseResFile(g_ref);
    g_ref = 0; g_n = g_cur = 0;
}
static int open_document(short vref, long dir, const unsigned char* name) {   /* show this Scrapbook file; 0, and the old one stays, when it will not open */
    short ref = HOpenResFile(vref, dir, name, 3);
    if (ref <= 0) return 0;
    close_file();
    g_ref = ref;
    UseResFile(g_ref);
    load_items();
    if (g_win) { SetWTitle(g_win, name); fix_bar(); }
    return 1;
}
static int open_system_file(void) {                  /* the Scrapbook File in the System Folder, made empty if it is not there */
    static const unsigned char kName[] = "\016Scrapbook File";
    short vref; long dir;
    if (LZGetSystemFolder(&vref, &dir) != 0) return 0;
    if (open_document(vref, dir, kName)) return 1;
    if (HCreate(vref, dir, kName, kSFIL, kMOVR) != 0) return 0;
    return open_document(vref, dir, kName);
}
static void save_file(void) { if (g_ref) UpdateResFile(g_ref); }

/* ---- drawing -------------------------------------------------------------------------------------------------------- */
static void fix_bar(void) {
    if (!g_bar) return;
    SetControlMaximum(g_bar, (short)(g_n > 1 ? g_n : 1));
    SetControlValue(g_bar, (short)(g_cur + 1));
}
static void show_item(int i) {
    if (i < 0) i = 0;
    if (i >= g_n) i = g_n ? g_n - 1 : 0;
    g_cur = i; fix_bar();
    Rect pr; GetWindowPortBounds(g_win, &pr); SetPort(g_win); InvalRect(&pr);
}

/* The picture, shrunk to fit the area (never enlarged) and centred; returns how much of its size is shown, in percent. */
static int draw_picture(char** h, int* w, int* ht) {
    long len = GetHandleSize(h);
    *w = *ht = 0;
    if (len < 10 || len > PICTMAX) return 100;
    const unsigned char* p = (const unsigned char*)*h;
    int pw = ((p[8] << 8) | p[9]) - ((p[4] << 8) | p[5]), ph = ((p[6] << 8) | p[7]) - ((p[2] << 8) | p[3]);
    if (pw <= 0 || ph <= 0) return 100;
    *w = pw; *ht = ph;
    int aw = kArea.right - kArea.left - 8, ah = kArea.bottom - kArea.top - 8;
    int dw = pw, dh = ph;
    if (dw > aw || dh > ah) {
        if ((long)aw * ph <= (long)ah * pw) { dw = aw; dh = (int)((long)ph * aw / pw); }
        else { dh = ah; dw = (int)((long)pw * ah / ph); }
    }
    if (dw < 1 || dh < 1) return 100;
    struct { const void* pict; long len; Rect dst; } a;
    a.pict = p; a.len = len;
    a.dst.left = (short)(kArea.left + ((kArea.right - kArea.left) - dw) / 2);
    a.dst.top = (short)(kArea.top + ((kArea.bottom - kArea.top) - dh) / 2);
    a.dst.right = (short)(a.dst.left + dw); a.dst.bottom = (short)(a.dst.top + dh);
    LZDrawPicture(&a);
    return (int)((long)dw * 100 / pw);
}
static void draw_text(char** h) {                    /* the text, wrapped at the area's width; CR ends a line */
    long len = GetHandleSize(h); const char* t = (const char*)*h;
    int left = kArea.left + 6, right = kArea.right - 6, y = kArea.top + 14;
    TextFont(3); TextSize(10); TextFace(0);
    long i = 0;
    while (i < len && y < kArea.bottom) {
        unsigned char line[256]; int n = 0; long j = i, lastSp = -1; int lastN = 0;
        while (j < len && t[j] != '\r' && n < 250) {
            line[1 + n++] = (unsigned char)t[j];
            if (t[j] == ' ') { lastSp = j; lastN = n; }
            line[0] = (unsigned char)n;
            if (StringWidth(line) > right - left) {      /* too wide: break at the last space, or here */
                if (lastSp >= 0) { n = lastN - 1; j = lastSp; } else { n--; j--; }
                j++; break;
            }
            j++;
        }
        line[0] = (unsigned char)n;
        MoveTo((short)left, (short)y); DrawString(line);
        y += 13;
        i = j;
        while (i < len && t[i] == ' ') i++;
        if (i < len && t[i] == '\r') i++;
    }
}
static void label_at(short x, short y, const char* name, const Line* value, short off) {   /* "Name:" in bold, its value `off` pixels after it */
    TextFace(1); MoveTo(x, y); DrawString(ps(name));
    TextFace(0); MoveTo((short)(x + off), y); DrawString(value->s);
}
static void label(short x, short y, const char* name, const Line* value) { label_at(x, y, name, value, 56); }

/* ---- sounds ------------------------------------------------------------------------------------------------------- */
static unsigned be16(const unsigned char* p) { return (unsigned)(p[0] << 8 | p[1]); }
static unsigned long be32(const unsigned char* p) { return (unsigned long)p[0] << 24 | (unsigned long)p[1] << 16 | (unsigned long)p[2] << 8 | p[3]; }

/* What a 'snd ' resource holds: the frames, the playback rate in Hz, the bits a sample, the channels (bits is 0 when the sound is compressed).
 * Format 1 and 2 resources both lead to a sound header through their bufferCmd or soundCmd. */
typedef struct SndInfo { long frames, rate; int bits, channels; } SndInfo;
static int snd_info(const unsigned char* p, long n, SndInfo* si) {
    si->frames = si->rate = 0; si->bits = si->channels = 0;
    if (n < 8) return 0;
    unsigned format = be16(p); long at = 2;
    if (format == 1) { unsigned synths = be16(p + at); at += 2 + 6L * synths; }
    else if (format == 2) { at += 2 + 6; }                     /* the reference count and the one data format reference */
    else return 0;
    if (at + 2 > n) return 0;
    unsigned cmds = be16(p + at); at += 2;
    for (unsigned i = 0; i < cmds && at + 8 <= n; i++, at += 8) {
        unsigned cmd = be16(p + at);
        if ((cmd & 0x7FFF) != 80 && (cmd & 0x7FFF) != 81) continue;      /* soundCmd, bufferCmd */
        long off = (long)be32(p + at + 4);
        if (off < 0 || off + 22 > n) return 0;
        const unsigned char* h = p + off; unsigned encode = h[20];
        si->rate = (long)(be32(h + 8) >> 16);
        if (encode == 0) { si->frames = (long)be32(h + 4); si->bits = 8; si->channels = 1; return 1; }
        if (off + 64 > n) return 0;
        si->channels = (int)be32(h + 4); si->frames = (long)be32(h + 22);
        si->bits = encode == 0xFF ? (int)be16(h + 48) : 0;            /* 0xFE: compressed */
        return 1;
    }
    return 0;
}
static void sync_play_button(void) {                  /* a sound shows a Play Sound button under the speaker; nothing else does */
    int wanted = g_n > 0 && g_ref && g_item[g_cur].type == kSND;
    if (wanted && !g_play) { Rect r = { 120, 112, 140, 272 }; g_play = NewControl(g_win, &r, ps("Play Sound"), 1, 0, 0, 1, 0, 0); }
    else if (!wanted && g_play) { DisposeControl(g_play); g_play = 0; }
}
/* A speaker with sound waves, original pixel art drawn in cells: the picture for a sound, as in the classic Scrapbook. */
static void draw_speaker(void) {
    static const char* const art[] = {
        ".......k..............",
        "......kk.......k......",
        ".....kkk........k.....",
        ".kkkkkkk....k....k....",
        ".kwwwkkk.....k....k...",
        ".kwwwkkk......k...k...",
        ".kwwwkkk......k...k...",
        ".kwwwkkk......k...k...",
        ".kwwwkkk.....k....k...",
        ".kkkkkkk....k....k....",
        ".....kkk........k.....",
        "......kk.......k......",
        ".......k..............",
    };
    const int cell = 5, rows = (int)(sizeof art / sizeof art[0]);
    int cols = 0; while (art[0][cols]) cols++;
    int x0 = kArea.left + ((kArea.right - kArea.left) - cols * cell) / 2, y0 = kArea.top + 30;
    for (int y = 0; y < rows; y++)
        for (int x = 0; x < cols; x++) {
            unsigned long c;
            switch (art[y][x]) {
                case 'k': c = 0xFF2B2B2Bu; break;
                case 'w': c = 0xFFC8C8C8u; break;
                default: continue;
            }
            Rect r = { (short)(y0 + y * cell), (short)(x0 + x * cell), (short)(y0 + y * cell + cell), (short)(x0 + x * cell + cell) };
            LZFillRGB(&r, c);
        }
}
static void play_sound(void) {
    if (g_n == 0 || !g_ref || g_item[g_cur].type != kSND) return;
    char** h = Get1Resource(kSND, g_item[g_cur].id); if (!h) { SysBeep(1); return; }
    long len = GetHandleSize(h);
    if (len > PICTMAX || LZPlaySound(*h, len) != 0) SysBeep(1);
    ReleaseResource(h);
}
static void draw_info(char** h, int picW, int picH, int shown) {
    Rect l = kInfoLeft, r = kInfoRight;
    EraseRect(&l); EraseRect(&r); FrameRect(&l); FrameRect(&r);
    TextFont(3); TextSize(10); TextFace(0);
    if (g_n == 0) { MoveTo((short)(l.left + 6), (short)(l.top + 14)); DrawString(ps("The Scrapbook is empty")); return; }
    const Item* it = &g_item[g_cur];
    Line a = {{0}}, b = {{0}}, c = {{0}}, d = {{0}}, e = {{0}};
    put_num(&a, g_cur + 1); put_text(&a, " of "); put_num(&a, g_n);
    put_text(&b, it->type == kPICT ? "picture" : it->type == kSND ? "sound" : "text");
    long size = h ? GetHandleSize(h) : 0;
    put_num(&c, (size + 1023) / 1024); put_text(&c, "K");
    label((short)(l.left + 6), (short)(l.top + 11), "Item:", &a);
    label((short)(l.left + 6), (short)(l.top + 22), "Type:", &b);
    label((short)(l.left + 6), (short)(l.top + 32), "Size:", &c);
    if (it->type == kPICT && picW > 0) { put_num(&d, picW); put_text(&d, " by "); put_num(&d, picH); put_text(&d, " pixels"); }
    else if (it->type == kTEXT) { put_num(&d, size); put_text(&d, " characters"); }
    put_pascal(&e, it->name);
    if (it->type == kSND) {                                              /* the sound's own figures */
        SndInfo si; Line len = {{0}}, bits = {{0}}, rate = {{0}};
        if (h && snd_info((const unsigned char*)*h, GetHandleSize(h), &si) && si.rate > 0) {
            long tenths = (si.frames * 10 + si.rate / 2) / si.rate;
            if (tenths < 10) put_text(&len, "Less than 1 sec.");
            else { put_num(&len, tenths / 10); put_text(&len, "."); put_num(&len, tenths % 10); put_text(&len, " sec."); }
            if (si.bits) { put_num(&bits, si.bits); put_text(&bits, " bit"); } else put_text(&bits, "compressed");
            put_num(&rate, si.rate); put_text(&rate, " Hz");
            if (si.channels == 2) put_text(&rate, ", stereo");
        } else { put_text(&len, "unknown"); put_text(&bits, "unknown"); put_text(&rate, "unknown"); }
        label_at((short)(r.left + 6), (short)(r.top + 11), "Duration:", &len, 62);
        label_at((short)(r.left + 6), (short)(r.top + 22), "Bit depth:", &bits, 62);
        label_at((short)(r.left + 6), (short)(r.top + 32), "Rate:", &rate, 62);
        return;
    }
    TextFace(1); MoveTo((short)(r.left + 6), (short)(r.top + 11)); DrawString(ps(it->type == kPICT ? "Dimensions:" : "Length:"));
    TextFace(0); MoveTo((short)(r.left + 82), (short)(r.top + 11)); DrawString(d.s);
    if (it->type == kPICT && shown < 100) { Line s = {{0}}; put_text(&s, "(shown at "); put_num(&s, shown); put_text(&s, "%)"); MoveTo((short)(r.left + 82), (short)(r.top + 22)); DrawString(s.s); }
    if (e.s[0]) label((short)(r.left + 6), (short)(r.top + 32), "Name:", &e);
}
static void draw_window(void) {
    Rect pr; SetPort(g_win); GetWindowPortBounds(g_win, &pr); EraseRect(&pr);
    Rect f = kFrame, a = kArea; FrameRect(&f); EraseRect(&a);
    char** h = 0; int picW = 0, picH = 0, shown = 100;
    if (g_n > 0 && g_ref) {
        const Item* it = &g_item[g_cur];
        h = Get1Resource(it->type, it->id);
        if (h) { if (it->type == kPICT) shown = draw_picture(h, &picW, &picH); else if (it->type == kSND) draw_speaker(); else draw_text(h); }
    }
    draw_info(h, picW, picH, shown);
    if (h) ReleaseResource(h);
    sync_play_button();
    DrawControls(g_win);
}

/* ---- the Clipboard and editing ------------------------------------------------------------------------------------------ */
typedef struct ScrapCall { long ref, item, type, size, index; unsigned long long data; long flags; } ScrapCall;
static long scrap_get(RMType type) {                 /* the Clipboard's item of this type into g_clip; its length, or <= 0 */
    ScrapCall c = { 0, 0, (long)type, PICTMAX, 0, (unsigned long long)(unsigned long)g_clip, 0 };
    return LZScrap(3, &c);
}
static int scrap_put(RMType type, const void* data, long size) {
    ScrapCall c = { 0, 0, 0, 0, 0, 0, 0 };
    LZScrap(1, &c);                                  /* the old Clipboard goes */
    c.type = (long)type; c.size = size; c.data = (unsigned long long)(unsigned long)data;
    return LZScrap(2, &c) == 0;
}
static void do_copy(void) {
    if (g_n == 0 || !g_ref) return;
    const Item* it = &g_item[g_cur];
    char** h = Get1Resource(it->type, it->id); if (!h) { SysBeep(1); return; }
    long len = GetHandleSize(h);
    if (len > PICTMAX || !scrap_put(it->type, *h, len)) SysBeep(1);
    ReleaseResource(h);
}
static void do_clear(void) {
    if (g_n == 0 || !g_ref) return;
    const Item* it = &g_item[g_cur];
    char** h = Get1Resource(it->type, it->id); if (!h) { SysBeep(1); return; }
    RemoveResource(h);
    save_file(); load_items(); show_item(g_cur);
}
static void do_paste(void) {
    if (!g_ref) { SysBeep(1); return; }
    RMType type = kPICT; long n = scrap_get(kPICT);
    if (n <= 0) { type = kTEXT; n = scrap_get(kTEXT); }
    if (n <= 0) { SysBeep(1); return; }
    short newId = 1; for (int i = 0; i < g_n; i++) if (g_item[i].id >= newId) newId = (short)(g_item[i].id + 1);
    char** h = NewHandle(n); if (!h) { SysBeep(1); return; }
    for (long i = 0; i < n; i++) (*h)[i] = (char)g_clip[i];
    AddResource(h, type, newId, ps(type == kPICT ? "Pasted picture" : "Pasted text"));
    if (ResError()) { DisposeHandle(h); SysBeep(1); return; }
    save_file(); load_items();
    for (int i = 0; i < g_n; i++) if (g_item[i].id == newId) { show_item(i); return; }
}

/* ---- menus ----------------------------------------------------------------------------------------------------------- */
static void build_menus(void) {                      /* the Apple menu is the system's */
    g_menu[0] = NewMenu(mFile, ps("File")); AppendMenu(g_menu[0], ps("Open\xC9/O;(-;Close/W;Quit/Q"));
    g_menu[1] = NewMenu(mEdit, ps("Edit")); AppendMenu(g_menu[1], ps("Undo/Z;(-;Cut/X;Copy/C;Paste/V;Clear"));
    InsertMenu(g_menu[0], 0); InsertMenu(g_menu[1], 0);
    DrawMenuBar();
}
static void adjust_menus(void) {
    long em = g_menu[1]; int has = g_n > 0 && g_ref;
    DisableItem(em, eUndo);
    if (has) { EnableItem(em, eCut); EnableItem(em, eCopy); EnableItem(em, eClear); } else { DisableItem(em, eCut); DisableItem(em, eCopy); DisableItem(em, eClear); }
    EnableItem(em, ePaste);
}
static void show_about(void) {
    if (g_about) { SelectWindow(g_about); return; }
    Rect b = { 110, 150, 250, 450 };
    g_about = NewWindow(0, &b, ps(""), 1, 1, (void*)-1, 0, 0);
}
static void draw_about(void) {
    Rect pr; GetWindowPortBounds(g_about, &pr); SetPort(g_about); EraseRect(&pr);
    TextFont(0); TextSize(12); TextFace(1); MoveTo(20, 34); DrawString(ps("Scrapbook"));
    TextFont(3); TextSize(12); TextFace(0);
    MoveTo(20, 60); DrawString(ps("Pictures and text to keep at hand"));
    MoveTo(20, 80); DrawString(ps("Runs as a ring-3 application."));
    MoveTo(20, 118); DrawString(ps("Click to close."));
}
static void do_menu(long r) {
    short m = (short)(r >> 16), i = (short)(r & 0xFFFF);
    if (!m || !i) return;
    if (m == 128) { if (i == 2) show_about(); }
    else if (m == mFile) {
        if (i == fOpen) { unsigned long types[1] = { kSFIL }; StandardFileReply sf; LZStandardGetFile(types, 1, &sf); if (sf.sfGood && !open_document(sf.sfFile.vRefNum, sf.sfFile.parID, sf.sfFile.name)) SysBeep(1); else if (sf.sfGood) show_item(0); }
        else if (i == fClose || i == fQuit) g_quit = 1;
    }
    else if (m == mEdit) {
        if (i == eCut) { do_copy(); do_clear(); }
        else if (i == eCopy) do_copy();
        else if (i == ePaste) do_paste();
        else if (i == eClear) do_clear();
    }
}

/* ---- the event loop -------------------------------------------------------------------------------------------------- */
/* Dragging the item out: once the pointer has moved a few pixels the Drag Manager takes over, and the item's border follows it. Dropped on the
 * desktop or a Finder window it becomes a clipping file. */
static void drag_item(Point start, Point local) {
    for (;;) {
        if (!StillDown()) return;                                                 /* a plain click */
        Point m; GetMouse(&m);
        if ((m.h > start.h ? m.h - start.h : start.h - m.h) > 4 || (m.v > start.v ? m.v - start.v : start.v - m.v) > 4) break;
    }
    const Item* it = &g_item[g_cur];
    char** h = Get1Resource(it->type, it->id); if (!h) { SysBeep(1); return; }
    long len = GetHandleSize(h);
    short dh = (short)(start.h - local.h), dv = (short)(start.v - local.v);     /* the window's origin on the screen */
    Rect r = kArea; r.left = (short)(r.left + dh); r.right = (short)(r.right + dh); r.top = (short)(r.top + dv); r.bottom = (short)(r.bottom + dv);
    if (len > PICTMAX || LZClipDrag(it->type, &r, *h, len) != 0) SysBeep(1);
    ReleaseResource(h);
}
static void content_click(EventRecord* e) {
    if (FrontWindow() != g_win) { SelectWindow(g_win); return; }
    Point lp = e->where; SetPort(g_win); GlobalToLocal(&lp);
    long c = 0; short cp = FindControl(lp, g_win, &c);
    if (cp && c && c == g_play) { if (TrackControl(c, lp, 0)) play_sound(); return; }
    if (cp && c && c == g_bar) {
        short tp = TrackControl(c, lp, 0);
        if (tp == 20 || tp == 22) show_item(g_cur - 1);
        else if (tp == 21 || tp == 23) show_item(g_cur + 1);
        else if (tp == 129) show_item(GetControlValue(c) - 1);
        return;
    }
    if (g_n > 0 && g_ref && lp.h >= kArea.left && lp.h < kArea.right && lp.v >= kArea.top && lp.v < kArea.bottom) drag_item(e->where, lp);
}
static void handle_mouse(EventRecord* e) {
    void* hit = 0; short part = FindWindow(e->where, &hit);
    Rect drag = { 30, 0, 700, 1400 };
    if (part == 1) { adjust_menus(); long r = MenuSelect(e->where); do_menu(r); HiliteMenu(0); return; }
    if (g_about && hit == g_about) { DisposeWindow(g_about); g_about = 0; return; }
    if (hit != g_win) return;
    if (part == 3) content_click(e);
    else if (part == 6) { if (TrackGoAway(g_win, e->where)) g_quit = 1; }
    else if (part == 4) { if (FrontWindow() != g_win) SelectWindow(g_win); DragWindow(g_win, e->where, &drag); }
}
static void handle_key(EventRecord* e) {
    char ch = (char)(e->message & 0xFF);
    if (e->modifiers & 0x100) {                                                     /* the Command key: a menu shortcut */
        if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32);
        adjust_menus(); long r = MenuKey(ch); if (r) { do_menu(r); HiliteMenu(0); }
        return;
    }
    if (g_about && FrontWindow() == g_about) { DisposeWindow(g_about); g_about = 0; return; }
    if (ch == ' ' || ch == '\r') play_sound();                                      /* Space or Return: play the sound shown */
    else if (ch == 0x1E || ch == 0x1C) show_item(g_cur - 1);                             /* Up or Left: the previous item */
    else if (ch == 0x1F || ch == 0x1D) show_item(g_cur + 1);                        /* Down or Right: the next */
}

int user_main(long arg) {
    (void)arg;
    build_menus();
    Rect b = { 70, 70, 367, 466 };                                                  /* the layout's 384 by 272, and the window's frame */
    g_win = NewWindow(0, &b, ps("Scrapbook"), 1, 4, (void*)-1, 1, 0);
    if (!g_win) return 1;
    SetPort(g_win);
    Rect bar = kBar;
    g_bar = NewControl(g_win, &bar, ps(""), 1, 1, 1, 1, 16, 0);
    { long od[2]; unsigned char on[34]; if (LZGetOpenDoc(od, on) <= 0 || !open_document((short)od[0], od[1], on)) open_system_file(); }   /* started with a Scrapbook file, or with none */
    fix_bar();
    for (;;) {
        EventRecord e;
        { long od[2]; unsigned char on[34]; if (LZGetOpenDoc(od, on) > 0 && open_document((short)od[0], od[1], on)) { SelectWindow(g_win); show_item(0); } }   /* one the Finder handed us while running */
        if (g_quit) break;
        if (!WaitNextEvent(0xFFFF, &e, 4, 0) || !e.what) continue;
        if (e.what == 15 && (e.message >> 24) == 0xFD) { adjust_menus(); do_menu((long)((((e.message >> 12) & 0xFFF) << 16) | (e.message & 0xFFF))); HiliteMenu(0); }   /* a choice from the system's menu bar */
        else if (e.what == 1) handle_mouse(&e);
        else if (e.what == 3 || e.what == 5) handle_key(&e);
        else if (e.what == 6) {
            void* w = (void*)e.message;
            if (g_about && w == g_about) { BeginUpdate(w); draw_about(); EndUpdate(w); }
            else if (w == g_win) { BeginUpdate(w); draw_window(); EndUpdate(w); }
        }
    }
    if (g_about) DisposeWindow(g_about);
    if (g_play) DisposeControl(g_play);
    if (g_bar) DisposeControl(g_bar);
    if (g_win) DisposeWindow(g_win);
    if (g_ref) CloseResFile(g_ref);
    return 0;
}
