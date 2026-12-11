/*
 * SimpleText as a ring-3 application: an LO64 PEF fragment that is the data fork of Applications/SimpleText ('APPL' 'ttxt').
 * Original code written against the Toolbox as the kernel exports it to user processes (include/Platform/UserToolbox.h);
 * it does not derive from the 1990s program, whose resources (icons, bundle) the file carries. Greybox: the behaviour is
 * the plain text editor - documents in windows, the usual menus, one font/size/style per document - not a 1:1 port.
 */
#include "SystemTypes.h"
#include "UserMain.h"

extern void* NewWindow(void* storage, const Rect* bounds, ConstStr255Param title, Boolean visible, short procID, void* behind, Boolean goAway, long refCon);
extern void  DisposeWindow(void* w);
extern void  SelectWindow(void* w);
extern void* FrontWindow(void);
extern void  SetPort(void* w);
extern void  EraseRect(const Rect* r);
extern void  InvalRect(const Rect* r);
extern void  MoveTo(short h, short v);
extern void  DrawString(ConstStr255Param s);
extern void  TextFont(short f);
extern void  TextSize(short s);
extern void  TextFace(short s);
extern void  BeginUpdate(void* w);
extern void  EndUpdate(void* w);
extern Boolean WaitNextEvent(short mask, EventRecord* e, long sleep, void* rgn);
extern short FindWindow(Point pt, void** w);
extern void  DragWindow(void* w, Point start, const Rect* bounds);
extern Boolean TrackGoAway(void* w, Point start);
extern Boolean TrackBox(void* w, Point start, short part);
extern void  ZoomWindow(void* w, short part, Boolean front);
extern void  LZShadeWindow(void* w);
extern long  GrowWindow(void* w, Point start, const Rect* limits);
extern void  SizeWindow(void* w, short width, short height, Boolean update);
extern void  DrawGrowIcon(void* w);
extern void  SetWTitle(void* w, ConstStr255Param t);
extern void  GetWindowPortBounds(void* w, Rect* r);
extern void  GlobalToLocal(Point* pt);
extern long  NewControl(void* w, const Rect* bounds, ConstStr255Param title, Boolean visible, short value, short min, short max, short procID, long refCon);
extern void  DisposeControl(long ctl);
extern void  DrawControls(void* w);
extern short FindControl(Point pt, void* w, long* ctl);
extern short TrackControl(long ctl, Point start, void* action);
extern short GetControlValue(long ctl);
extern void  SetControlValue(long ctl, short v);
extern void  SetControlMaximum(long ctl, short v);
extern void  SetControlPageSize(long ctl, short v);
extern long  NewMenu(short menuID, ConstStr255Param title);
extern void  AppendMenu(long menu, ConstStr255Param data);
extern void  InsertMenu(long menu, short beforeID);
extern void  DrawMenuBar(void);
extern long  MenuSelect(Point start);
extern long  MenuKey(short ch);
extern void  HiliteMenu(short menuID);
extern void  EnableItem(long menu, short item);
extern void  DisableItem(long menu, short item);
extern void  CheckItem(long menu, short item, Boolean on);
extern long  TENew(const Rect* dest, const Rect* view);
extern void  TEDispose(long te);
extern void  TESetText(const void* text, long len, long te);
extern long  LZTEGetText(long te, void* buf, long max);
extern void  TEKey(short key, long te);
extern void  TEClick(Point pt, Boolean extend, long te);
extern void  TEUpdate(const Rect* r, long te);
extern void  TEActivate(long te);
extern void  TEDeactivate(long te);
extern void  TEIdle(long te);
extern void  TESetSelect(long start, long end, long te);
extern void  LZTEGetSelect(long te, long* out);
extern void  TECut(long te);
extern void  TECopy(long te);
extern void  TEPaste(long te);
extern void  TEDelete(long te);
extern void  TEScroll(short dh, short dv, long te);
extern void  TESelView(long te);
extern void  LZTESetRects(long te, const Rect* dest, const Rect* view);
extern void  LZTEInfo(long te, long* out);
extern void  LZTESetStyle(long te, short font, short size, short face);
extern short LZStandardGetFile(const unsigned long* types, short n, StandardFileReply* reply);
extern short LZStandardPutFile(ConstStr255Param prompt, ConstStr255Param name, StandardFileReply* reply);
extern short LZConfirm3(ConstStr255Param msg);
extern long  LZGetOpenDoc(long* out, unsigned char* name);
extern short HOpenDF(short vRefNum, long dirID, ConstStr255Param name, char perm, short* ref);
extern short HCreate(short vRefNum, long dirID, ConstStr255Param name, unsigned long creator, unsigned long type);
extern short FSRead(short ref, long* count, void* buf);
extern short FSWrite(short ref, long* count, const void* buf);
extern short FSClose(short ref);
extern short GetEOF(short ref, long* eof);
extern short SetEOF(short ref, long eof);
extern void  SysBeep(short duration);
extern void  DebugStr(ConstStr255Param s);

/* ---- the application's own state ---------------------------------------------------------------------------------- */
#define MAXDOC   4              /* the Toolbox gives a process this many text records */
#define MAXTEXT  32000          /* TextEdit's limit: a document is text up to about 32 KB */
#define BARW     16
enum { mApple = 300, mFile, mEdit, mFont, mSize, mStyle };
enum { fNew = 1, fOpen, fSep1, fClose, fSave, fSaveAs, fSep2, fQuit };
enum { eUndo = 1, eSep1, eCut, eCopy, ePaste, eClear, eSep2, eSelectAll };

typedef struct Doc {
    void* w; long te, vbar;
    short scroll;               /* how far the text is scrolled up, in pixels */
    short dirty, hasFile, active;
    short vref; long dir;
    unsigned char name[34];     /* Pascal */
    short font, size, face;
} Doc;

static Doc  g_doc[MAXDOC];
static long g_menu[6];
static void* g_about;
static int  g_untitled;
static int  g_quit;
static char g_text[MAXTEXT + 2];
static const short kFontID[4]  = { 0, 3, 4, 2 };            /* Chicago, Geneva, Monaco, New York */
static const short kSizeVal[6] = { 9, 10, 12, 14, 18, 24 };

static unsigned char g_ps[4][256]; static int g_psi;
static ConstStr255Param ps(const char* s) { unsigned char* p = g_ps[g_psi++ & 3]; int n = 0; while (s[n] && n < 255) { p[1 + n] = (unsigned char)s[n]; n++; } p[0] = (unsigned char)n; return p; }
static long plen(const unsigned char* p) { return p[0]; }
static void pcopy(unsigned char* d, const unsigned char* s) { for (int i = 0; i <= s[0]; i++) d[i] = s[i]; }
static Doc* doc_of(void* w) { for (int i = 0; i < MAXDOC; i++) if (g_doc[i].w && g_doc[i].w == w) return &g_doc[i]; return 0; }
static Doc* front_doc(void) { return doc_of(FrontWindow()); }

/* ---- layout and scrolling ------------------------------------------------------------------------------------------ */
static void rects(Doc* d, Rect* view, Rect* dest) {
    Rect pr; GetWindowPortBounds(d->w, &pr);
    view->top = pr.top; view->left = pr.left; view->bottom = (short)(pr.bottom); view->right = (short)(pr.right - BARW);
    dest->top = (short)(view->top + 2 - d->scroll); dest->left = (short)(view->left + 4);
    dest->bottom = (short)(dest->top + 30000); dest->right = (short)(view->right - 4);
}
static void redraw_text(Doc* d) { Rect v, t; rects(d, &v, &t); SetPort(d->w); EraseRect(&v); TEUpdate(&v, d->te); }

static void fix_bar(Doc* d) {                       /* the bar's range follows the text's height */
    long inf[8]; Rect v, t; if (!d->vbar) return;
    rects(d, &v, &t); LZTEInfo(d->te, inf);
    long total = inf[1] * inf[2], room = v.bottom - v.top, mx = total - room + 4;
    if (mx < 0) mx = 0;
    SetControlMaximum(d->vbar, (short)mx);
    SetControlPageSize(d->vbar, (short)(room > 2 * inf[2] ? room - inf[2] : room));
    SetControlValue(d->vbar, d->scroll);
}
static void set_scroll(Doc* d, long v) {
    long inf[8]; Rect view, dest; rects(d, &view, &dest); LZTEInfo(d->te, inf);
    long total = inf[1] * inf[2], mx = total - (view.bottom - view.top) + 4;
    if (mx < 0) mx = 0;
    if (v > mx) v = mx;
    if (v < 0) v = 0;
    if (v != d->scroll) {
        SetPort(d->w); TEScroll(0, (short)(d->scroll - v), d->te); d->scroll = (short)v;
        redraw_text(d);
    }
    if (d->vbar) { SetControlMaximum(d->vbar, (short)mx); SetControlValue(d->vbar, (short)v); }
}
static void follow_caret(Doc* d) {                  /* after typing: the text may have scrolled to keep the caret in sight */
    long inf[8]; Rect v, t; rects(d, &v, &t); SetPort(d->w); TESelView(d->te); LZTEInfo(d->te, inf);
    d->scroll = (short)(v.top + 2 - inf[5]); if (d->scroll < 0) d->scroll = 0;
    fix_bar(d);
}
static void layout(Doc* d) {                        /* the window's size changed: bar and text rectangles again */
    Rect pr, v, t; GetWindowPortBounds(d->w, &pr);
    if (d->vbar) { DisposeControl(d->vbar); d->vbar = 0; }
    SetPort(d->w);
    if (pr.bottom - pr.top > 40) {
        Rect sb = { pr.top, (short)(pr.right - BARW), (short)(pr.bottom - 15), pr.right };
        d->vbar = NewControl(d->w, &sb, ps(""), 1, 0, 0, 1, 16, 0);
    }
    rects(d, &v, &t); LZTESetRects(d->te, &t, &v);
    fix_bar(d); InvalRect(&pr);
}

/* ---- documents ------------------------------------------------------------------------------------------------------ */
static void title_of(Doc* d) { SetWTitle(d->w, d->name); }
static Doc* new_doc(void) {
    Doc* d = 0; for (int i = 0; i < MAXDOC; i++) if (!g_doc[i].w) { d = &g_doc[i]; break; }
    if (!d) { SysBeep(1); return 0; }
    static int cascade;
    Rect b = { (short)(60 + 20 * cascade), (short)(30 + 20 * cascade), 0, 0 };
    b.bottom = (short)(b.top + 260); b.right = (short)(b.left + 420); cascade = (cascade + 1) % 6;
    d->te = d->vbar = 0; d->scroll = 0; d->dirty = d->hasFile = d->active = 0; d->vref = 0; d->dir = 0;
    d->font = 3; d->size = 12; d->face = 0;
    int n = ++g_untitled; unsigned char* p = d->name; p[0] = 8; for (int i = 0; i < 8; i++) p[1 + i] = "untitled"[i];
    if (n > 1) { p[9] = ' '; p[10] = (unsigned char)('0' + (n % 10)); p[0] = 10; }
    d->w = NewWindow(0, &b, d->name, 1, 8, (void*)-1, 1, 0);
    if (!d->w) return 0;
    SetPort(d->w);
    Rect v, t; rects(d, &v, &t);
    d->te = TENew(&t, &v);
    if (!d->te) { DisposeWindow(d->w); d->w = 0; return 0; }
    LZTESetStyle(d->te, d->font, d->size, d->face);
    layout(d);
    return d;
}
static void free_doc(Doc* d) {
    if (d->te) TEDispose(d->te);
    if (d->vbar) DisposeControl(d->vbar);
    DisposeWindow(d->w); d->w = 0; d->te = d->vbar = 0;
}
static int write_doc(Doc* d) {                      /* the text to its file; 0 on failure */
    short ref; long n = LZTEGetText(d->te, g_text, MAXTEXT);
    if (n < 0) return 0;
    if (HOpenDF(d->vref, d->dir, d->name, 3, &ref)) return 0;
    SetEOF(ref, 0); long c = n; short e = FSWrite(ref, &c, g_text); FSClose(ref);
    if (e) return 0;
    d->dirty = 0; return 1;
}
static int save_as(Doc* d) {
    StandardFileReply r; LZStandardPutFile(ps("Save as:"), d->name, &r);
    if (!r.sfGood) return 0;
    if (!r.sfReplacing) HCreate(r.sfFile.vRefNum, r.sfFile.parID, r.sfFile.name, FOURCC('t','t','x','t'), FOURCC('T','E','X','T'));
    short ov = d->vref; long od = d->dir; unsigned char on[34]; pcopy(on, d->name);
    d->vref = r.sfFile.vRefNum; d->dir = r.sfFile.parID; pcopy(d->name, r.sfFile.name);
    if (!write_doc(d)) { d->vref = ov; d->dir = od; pcopy(d->name, on); SysBeep(1); return 0; }
    d->hasFile = 1; title_of(d); return 1;
}
static int save_doc(Doc* d) { return d->hasFile ? (write_doc(d) ? 1 : (SysBeep(1), 0)) : save_as(d); }
static int close_doc(Doc* d) {                      /* 0 when the user cancelled */
    if (d->dirty) {
        unsigned char m[96]; int n = 0; const char* a = "Save changes to \xD2"; while (*a) m[1 + n++] = (unsigned char)*a++;
        for (int i = 1; i <= plen(d->name) && n < 70; i++) m[1 + n++] = d->name[i];
        a = "\xD3 before closing?"; while (*a) m[1 + n++] = (unsigned char)*a++;
        m[0] = (unsigned char)n;
        short r = LZConfirm3(m);
        if (r == 2) return 0;
        if (r == 1 && !save_doc(d)) return 0;
    }
    free_doc(d); return 1;
}
static void open_file(short vref, long dir, const unsigned char* name) {
    Doc* f = front_doc();
    Doc* d = (f && !f->hasFile && !f->dirty) ? f : 0;
    if (d) { long inf[8]; LZTEInfo(d->te, inf); if (inf[0]) d = 0; }          /* an empty untitled window is reused */
    for (int i = 0; i < MAXDOC; i++)                                          /* already open: bring it forward */
        if (g_doc[i].w && g_doc[i].hasFile && g_doc[i].vref == vref && g_doc[i].dir == dir) {
            int same = plen(g_doc[i].name) == plen(name); for (int k = 1; same && k <= plen(name); k++) if (g_doc[i].name[k] != name[k]) same = 0;
            if (same) { SelectWindow(g_doc[i].w); return; }
        }
    short ref; if (HOpenDF(vref, dir, name, 1, &ref)) { SysBeep(1); return; }
    long eof = 0; GetEOF(ref, &eof); if (eof > MAXTEXT) eof = MAXTEXT;
    long c = eof; FSRead(ref, &c, g_text); FSClose(ref);
    { long o = 0;                                     /* a line ends with CR here: LF and CR LF from other systems become one CR */
      for (long i = 0; i < c; i++) { if (g_text[i] == '\n') { if (i && g_text[i - 1] == '\r') continue; g_text[o++] = '\r'; } else g_text[o++] = g_text[i]; }
      c = o; }
    if (!d) d = new_doc();
    if (!d) return;
    d->vref = vref; d->dir = dir; pcopy(d->name, name); d->hasFile = 1; d->dirty = 0; d->scroll = 0;
    SetPort(d->w); TESetText(g_text, c, d->te); TESetSelect(0, 0, d->te);
    title_of(d); layout(d);
}

/* ---- menus ----------------------------------------------------------------------------------------------------------- */
static void build_menus(void) {
    g_menu[0] = 0;                                   /* the Apple menu is the system's: it is not an application's to make */
    g_menu[1] = NewMenu(mFile, ps("File")); AppendMenu(g_menu[1], ps("New/N;Open\xC9/O;(-;Close/W;Save/S;Save As\xC9;(-;Quit/Q"));
    g_menu[2] = NewMenu(mEdit, ps("Edit")); AppendMenu(g_menu[2], ps("Undo/Z;(-;Cut/X;Copy/C;Paste/V;Clear;(-;Select All/A"));
    g_menu[3] = NewMenu(mFont, ps("Font")); AppendMenu(g_menu[3], ps("Chicago;Geneva;Monaco;New York"));
    g_menu[4] = NewMenu(mSize, ps("Size")); AppendMenu(g_menu[4], ps("9 Point;10 Point;12 Point;14 Point;18 Point;24 Point"));
    g_menu[5] = NewMenu(mStyle, ps("Style")); AppendMenu(g_menu[5], ps("Plain;Bold/B;Italic/I;Underline/U"));
    for (int i = 1; i < 6; i++) InsertMenu(g_menu[i], 0);
    DrawMenuBar();
}
static void adjust_menus(void) {
    Doc* d = front_doc();
    long fm = g_menu[1], em = g_menu[2];
    if (d) { EnableItem(fm, fClose); EnableItem(fm, fSaveAs); if (d->dirty || !d->hasFile) EnableItem(fm, fSave); else DisableItem(fm, fSave); }
    else   { DisableItem(fm, fClose); DisableItem(fm, fSaveAs); DisableItem(fm, fSave); }
    DisableItem(em, eUndo);
    if (d) {
        long sel[2]; LZTEGetSelect(d->te, sel); int has = sel[1] > sel[0];
        if (has) { EnableItem(em, eCut); EnableItem(em, eCopy); EnableItem(em, eClear); } else { DisableItem(em, eCut); DisableItem(em, eCopy); DisableItem(em, eClear); }
        EnableItem(em, ePaste); EnableItem(em, eSelectAll);
        for (int i = 0; i < 4; i++) CheckItem(g_menu[3], (short)(i + 1), kFontID[i] == d->font);
        for (int i = 0; i < 6; i++) CheckItem(g_menu[4], (short)(i + 1), kSizeVal[i] == d->size);
        CheckItem(g_menu[5], 1, d->face == 0); CheckItem(g_menu[5], 2, (d->face & 1) != 0); CheckItem(g_menu[5], 3, (d->face & 2) != 0); CheckItem(g_menu[5], 4, (d->face & 4) != 0);
    } else {
        DisableItem(em, eCut); DisableItem(em, eCopy); DisableItem(em, eClear); DisableItem(em, ePaste); DisableItem(em, eSelectAll);
    }
}
static void restyle(Doc* d) { LZTESetStyle(d->te, d->font, d->size, d->face); follow_caret(d); layout(d); }

static void show_about(void) {
    if (g_about) { SelectWindow(g_about); return; }
    Rect b = { 110, 150, 250, 450 };
    g_about = NewWindow(0, &b, ps(""), 1, 1, (void*)-1, 0, 0);
}
static void draw_about(void) {
    Rect pr; GetWindowPortBounds(g_about, &pr); SetPort(g_about); EraseRect(&pr);
    TextFont(0); TextSize(12); TextFace(1); MoveTo(20, 34); DrawString(ps("SimpleText"));
    TextFont(3); TextSize(12); TextFace(0);
    MoveTo(20, 60); DrawString(ps("A plain text editor for LazarusOS"));
    MoveTo(20, 80); DrawString(ps("Runs as a ring-3 application."));
    MoveTo(20, 118); DrawString(ps("Click to close."));
}

static void do_menu(long r) {
    short m = (short)(r >> 16), i = (short)(r & 0xFFFF); Doc* d = front_doc();
    if (!m || !i) return;
    if (m == 128) { if (i == 2) show_about(); }                     /* the Apple menu's leased slot: "About SimpleText" */
    else if (m == mFile) {
        if (i == fNew) new_doc();
        else if (i == fOpen) { unsigned long types[1] = { FOURCC('T','E','X','T') }; StandardFileReply sf; LZStandardGetFile(types, 1, &sf); if (sf.sfGood) open_file(sf.sfFile.vRefNum, sf.sfFile.parID, sf.sfFile.name); }
        else if (i == fClose) { if (d) close_doc(d); }
        else if (i == fSave) { if (d) save_doc(d); }
        else if (i == fSaveAs) { if (d) save_as(d); }
        else if (i == fQuit) g_quit = 1;
    }
    else if (m == mEdit && d) {
        SetPort(d->w);
        if (i == eCut)   { TECut(d->te); d->dirty = 1; follow_caret(d); redraw_text(d); }
        else if (i == eCopy) TECopy(d->te);
        else if (i == ePaste) { TEPaste(d->te); d->dirty = 1; follow_caret(d); redraw_text(d); }
        else if (i == eClear) { TEDelete(d->te); d->dirty = 1; follow_caret(d); redraw_text(d); }
        else if (i == eSelectAll) { TESetSelect(0, 32767, d->te); redraw_text(d); }
    }
    else if (m == mFont && d && i >= 1 && i <= 4) { d->font = kFontID[i - 1]; restyle(d); }
    else if (m == mSize && d && i >= 1 && i <= 6) { d->size = kSizeVal[i - 1]; restyle(d); }
    else if (m == mStyle && d) {
        if (i == 1) d->face = 0; else d->face ^= (i == 2 ? 1 : i == 3 ? 2 : 4);
        restyle(d);
    }
}

/* ---- the event loop -------------------------------------------------------------------------------------------------- */
static void content_click(Doc* d, EventRecord* e) {
    if (FrontWindow() != d->w) { SelectWindow(d->w); return; }
    Point lp = e->where; SetPort(d->w); GlobalToLocal(&lp);
    long c = 0; short cp = FindControl(lp, d->w, &c);
    if (cp && c && c == d->vbar) {
        Rect v, t; rects(d, &v, &t); long inf[8]; LZTEInfo(d->te, inf);
        short tp = TrackControl(c, lp, 0);
        long lh = inf[2] ? inf[2] : 12, page = (v.bottom - v.top) - lh;
        if (tp == 20) set_scroll(d, d->scroll - lh);
        else if (tp == 21) set_scroll(d, d->scroll + lh);
        else if (tp == 22) set_scroll(d, d->scroll - page);
        else if (tp == 23) set_scroll(d, d->scroll + page);
        else if (tp == 129) set_scroll(d, GetControlValue(c));
        return;
    }
    TEClick(lp, (Boolean)((e->modifiers & 0x200) != 0), d->te);
}
static void handle_mouse(EventRecord* e) {
    void* hit = 0; short part = FindWindow(e->where, &hit);
    Rect drag = { 30, 0, 700, 1400 };
    if (part == 1) { adjust_menus(); long r = MenuSelect(e->where); do_menu(r); HiliteMenu(0); return; }
    if (g_about && hit == g_about) { DisposeWindow(g_about); g_about = 0; return; }
    Doc* d = doc_of(hit); if (!d) return;
    if (part == 3) content_click(d, e);
    else if (part == 6) { if (TrackGoAway(d->w, e->where)) close_doc(d); }
    else if (part == 4) { if (FrontWindow() != d->w) SelectWindow(d->w); DragWindow(d->w, e->where, &drag); }
    else if (part == 5) {
        if (FrontWindow() != d->w) SelectWindow(d->w);
        Rect lim = { 90, 160, 700, 1400 }; long sz = GrowWindow(d->w, e->where, &lim);
        if (sz) { SizeWindow(d->w, (short)(sz & 0xFFFF), (short)(sz >> 16), 1); layout(d); }
    }
    else if (part == 7 || part == 8) { if (FrontWindow() != d->w) SelectWindow(d->w); if (TrackBox(d->w, e->where, part)) { ZoomWindow(d->w, part, 1); layout(d); } }
    else if (part == 20) { if (TrackBox(d->w, e->where, part)) { LZShadeWindow(d->w); layout(d); } }
}
static void handle_key(EventRecord* e) {
    char ch = (char)(e->message & 0xFF);
    if (e->modifiers & 0x100) {                                                     /* the Command key: a menu shortcut */
        if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32);
        adjust_menus(); long r = MenuKey(ch); if (r) { do_menu(r); HiliteMenu(0); }
        return;
    }
    if (g_about && FrontWindow() == g_about) { DisposeWindow(g_about); g_about = 0; return; }
    Doc* d = front_doc(); if (!d) return;
    SetPort(d->w); TEKey(ch, d->te);
    if (ch >= 32 || ch == 8 || ch == 13 || ch == 9 || ch == 127) d->dirty = 1;
    follow_caret(d); redraw_text(d);
}

int user_main(long arg) {
    (void)arg;
    build_menus();
    { long od[2]; unsigned char on[34]; if (LZGetOpenDoc(od, on) > 0) open_file((short)od[0], od[1], on); else new_doc(); }   /* started with a document, or with an empty one */
    for (;;) {
        EventRecord e;
        long od[2]; unsigned char on[34];
        if (LZGetOpenDoc(od, on) > 0) open_file((short)od[0], od[1], on);          /* a document the Finder handed us */
        for (int i = 0; i < MAXDOC; i++) {                                         /* the front document owns the caret */
            Doc* d = &g_doc[i]; if (!d->w) continue;
            int front = FrontWindow() == d->w;
            if (front && !d->active) { SetPort(d->w); TEActivate(d->te); d->active = 1; }
            else if (!front && d->active) { SetPort(d->w); TEDeactivate(d->te); d->active = 0; }
            if (front) TEIdle(d->te);
        }
        if (g_quit) {
            g_quit = 0; int all = 1;
            for (int i = 0; i < MAXDOC; i++) if (g_doc[i].w && !close_doc(&g_doc[i])) { all = 0; break; }
            if (all) break;
        }
        if (!WaitNextEvent(0xFFFF, &e, 4, 0) || !e.what) continue;
        if (e.what == 15 && (e.message >> 24) == 0xFD) { adjust_menus(); do_menu((long)((((e.message >> 12) & 0xFFF) << 16) | (e.message & 0xFFF))); HiliteMenu(0); }   /* a choice from the system's menu bar */
        else if (e.what == 1) handle_mouse(&e);
        else if (e.what == 3 || e.what == 5) handle_key(&e);
        else if (e.what == 6) {
            void* w = (void*)e.message;
            if (g_about && w == g_about) { BeginUpdate(w); draw_about(); EndUpdate(w); }
            else { Doc* d = doc_of(w); if (d) { BeginUpdate(w); SetPort(w); Rect pr; GetWindowPortBounds(w, &pr); EraseRect(&pr); Rect v, t; rects(d, &v, &t); TEUpdate(&v, d->te); DrawControls(w); DrawGrowIcon(w); EndUpdate(w); } }
        }
    }
    if (g_about) DisposeWindow(g_about);
    return 0;
}
