/* The first ring-3 program: a fragment run in its own address space, written against the classic Toolbox names.
 * user_main(mode):
 *   0 - say hello through DebugStr, read TickCount, and exit with status 7 (LZExit)
 *   1 - read kernel memory (higher half): must fault
 *   2 - read the kernel's low identity map: must fault
 *   3 - write to the read-only system page: must fault
 *   4 - pass the kernel a bad pointer: DebugStr must refuse it, not crash the kernel
 *   5 - run code from the stack (no-execute): must fault
 *   6 - write into the program's own code (read-only): must fault
 *   7 - write into constant data (read-only): must fault
 *   8 - write to the stack and data, then exit 3: ordinary writes must work
 *   9 - a window: NewWindow, redraw on update events, drag by the title bar, close with the go-away box, then exit
 *   10 - a test shell: faults on its first two starts (arg carries 1000 x restarts), then runs as the window app
 *   11 - the File Manager: list the volume's root with PBGetCatInfoSync, read a file with HOpenDF/FSRead
 *   12 - File Manager writes: create, place, rename, move, delete
 *   13 - a folder browser: lists a directory in a window, click selects, double-click opens a folder, go-away closes
 *   14 - the Finder (spatial): a window per folder, icons where the catalog says they sit, drag to move them, double-click a folder to open its window
 *   100+n - a spinner: busy-waits on TickCount (never yielding) and prints the letter A+n, three times, then exits
 */
#include "SystemTypes.h"
#include "UserMain.h"

extern void   ExitToShell(void);
[[noreturn]] extern void LZExit(int status);   /* never returns, so a case that ends in it does not fall through */
#include "ThreadManager.h"
extern void   DebugStr(ConstStr255Param s);
extern UInt32 TickCount(void);

extern void* NewWindow(void* storage, const Rect* bounds, ConstStr255Param title, Boolean visible, short procID, void* behind, Boolean goAway, long refCon);
extern void  DisposeWindow(void* w);
extern void  SelectWindow(void* w);
extern void  InvalRect(const Rect* r);
extern void  EraseRect(const Rect* r);
extern void  PaintRect(const Rect* r);
extern void  FrameRect(const Rect* r);
extern void  MoveTo(short h, short v);
extern void  DrawString(ConstStr255Param s);
extern void  BeginUpdate(void* w);
extern void  EndUpdate(void* w);
extern Boolean WaitNextEvent(short mask, EventRecord* e, long sleep, void* rgn);
extern short FindWindow(Point pt, void** w);
extern void  DragWindow(void* w, Point start, const Rect* bounds);
extern Boolean TrackGoAway(void* w, Point start);

extern short LZGetBootVRef(void);
extern short LZGetVolName(short vref, unsigned char* name);
extern short PBGetCatInfoSync(CInfoPBPtr pb);
extern short HOpenDF(short vRefNum, long dirID, ConstStr255Param name, char perm, short* ref);
extern short FSRead(short ref, long* count, void* buf);
extern short FSClose(short ref);
extern short FSWrite(short ref, long* count, const void* buf);
extern short GetEOF(short ref, long* eof);
extern short SetFPos(short ref, short mode, long offset);
extern short GetFPos(short ref, long* pos);
extern short HOpenRF(short vRefNum, long dirID, ConstStr255Param name, char perm, short* ref);
extern short SetEOF(short ref, long eof);
#include "Platform/UserResourceManager.h"

static int files_test(void) {
    unsigned char name[256]; CInfoPBRec pb; int n = 0;
    for (short i = 1; i < 40; i++) {
        pb.ioNamePtr = name; pb.ioVRefNum = LZGetBootVRef(); pb.u.hFileInfo.ioDirID = 2; pb.u.hFileInfo.ioFDirIndex = i;
        if (PBGetCatInfoSync(&pb) != 0) break;
        unsigned char line[48]; unsigned k = 0;
        line[++k] = (pb.u.hFileInfo.ioFlAttrib & 0x10) ? 'D' : 'F'; line[++k] = ' ';
        for (unsigned j = 1; j <= name[0] && k < 44; j++) line[++k] = name[j];
        line[++k] = '\n'; line[0] = (unsigned char)k;
        DebugStr((ConstStr255Param)line); n++;
    }
    short ref = 0; long count = 16; char buf[17];
    short err = HOpenDF(LZGetBootVRef(), 2, (ConstStr255Param)"\x07Read Me", 1, &ref);
    if (err == 0) { err = FSRead(ref, &count, buf); FSClose(ref); }
    unsigned char m[24] = { 0 }; unsigned k = 0;
    m[++k] = 'r'; m[++k] = 'e'; m[++k] = 'a'; m[++k] = 'd'; m[++k] = ' '; m[++k] = (unsigned char)('0' + (count / 10) % 10); m[++k] = (unsigned char)('0' + count % 10);
    m[++k] = ' '; m[++k] = (err == 0) ? 'o' : 'e'; m[++k] = (err == 0) ? 'k' : 'r'; m[++k] = '\n'; m[0] = (unsigned char)k;
    DebugStr((ConstStr255Param)m);
    return n;
}

extern short PBSetCatInfoSync(CInfoPBPtr pb);
extern short DirCreate(short vRefNum, long parentDirID, ConstStr255Param name, long* newDirID);
extern short HDelete(short vRefNum, long dirID, ConstStr255Param name);
extern short HRename(short vRefNum, long dirID, ConstStr255Param oldName, ConstStr255Param newName);
extern short PBCatMove(short vRefNum, long dirID, ConstStr255Param name, long newDirID);

static int writes_test(void) {
    short v = LZGetBootVRef(); long dir = 0; int ok = 0;
    if (HCreate(v, 2, (ConstStr255Param)"\x05ZTest", 0x4D414353, 0x54455854) == 0) ok |= 1;
    if (DirCreate(v, 2, (ConstStr255Param)"\x04ZDir", &dir) == 0 && dir) ok |= 2;
    unsigned char name[256] = { 5, 'Z', 'T', 'e', 's', 't' }; CInfoPBRec pb;
    pb.ioNamePtr = name; pb.ioVRefNum = v; pb.u.hFileInfo.ioDirID = 2; pb.u.hFileInfo.ioFDirIndex = 0;
    if (PBGetCatInfoSync(&pb) == 0) {
        pb.u.hFileInfo.ioFlFndrInfo.fdLocation.h = 123; pb.u.hFileInfo.ioFlFndrInfo.fdLocation.v = 45;
        pb.ioNamePtr = name; pb.u.hFileInfo.ioFDirIndex = 0; pb.u.hFileInfo.ioDirID = 2;
        if (PBSetCatInfoSync(&pb) == 0) {
            pb.u.hFileInfo.ioFlFndrInfo.fdLocation.h = 0; pb.ioNamePtr = name; pb.u.hFileInfo.ioDirID = 2; pb.u.hFileInfo.ioFDirIndex = 0;
            if (PBGetCatInfoSync(&pb) == 0 && pb.u.hFileInfo.ioFlFndrInfo.fdLocation.h == 123 && pb.u.hFileInfo.ioFlFndrInfo.fdLocation.v == 45) ok |= 4;
        }
    }
    if (HRename(v, 2, (ConstStr255Param)"\x05ZTest", (ConstStr255Param)"\x06ZTest2") == 0) ok |= 8;
    if (PBCatMove(v, 2, (ConstStr255Param)"\x06ZTest2", dir) == 0) ok |= 16;
    if (HDelete(v, dir, (ConstStr255Param)"\x06ZTest2") == 0) ok |= 32;
    if (HDelete(v, 2, (ConstStr255Param)"\x04ZDir") == 0) ok |= 64;
    {   /* a volume is renamed like any item: "Name:" -> new name, and the new name reads back */
        unsigned char old[40], colon[40], back[40]; unsigned k;
        if (LZGetVolName(v, old) == 0) {
            for (k = 0; k <= old[0]; k++) colon[k] = old[k];
            colon[++colon[0]] = ':';
            if (HRename(v, 0, colon, (ConstStr255Param)"\006" "Disk Z") == 0 && LZGetVolName(v, back) == 0 && back[0] == 6 && back[1] == 'D' && back[6] == 'Z') ok |= 128;
            { unsigned char z[16] = { 7, 'D', 'i', 's', 'k', ' ', 'Z', ':' }; HRename(v, 0, z, old); }   /* and back again */
        }
    }
    return ok;
}

extern long NewMenu(short menuID, ConstStr255Param title);
extern void AppendMenu(long menu, ConstStr255Param data);
extern void InsertMenu(long menu, short beforeID);
extern void DrawMenuBar(void);
extern long MenuSelect(Point start);
extern void HiliteMenu(short menuID);
extern short CountMItems(long menu);

extern long NewControl(void* w, const Rect* bounds, ConstStr255Param title, Boolean visible, short value, short min, short max, short procID, long refCon);
extern void DrawControls(void* w);
extern short FindControl(Point pt, void* w, long* ctl);
extern short GetControlValue(long ctl);
extern void SetControlValue(long ctl, short v);
extern void SetControlMaximum(long ctl, short v);
extern void SetControlPageSize(long ctl, short v);
extern long LZFinderState(long selected);
extern long LZOpenFile(long dirID, ConstStr255Param name, long fileID, long type);
extern void* FrontWindow(void);
extern short TrackControl(long ctl, Point start, void* action);
extern void GetMouse(Point* p);
extern Boolean Button(void);
extern Boolean StillDown(void);
extern void SetPort(void* w);
extern void GlobalToLocal(Point* p);
static long g_button;

static void draw_window(void* w) {
    Rect r = { 0, 0, 60, 200 }, box = { 20, 20, 50, 120 };
    EraseRect(&r);
    FrameRect(&box);
    MoveTo(30, 40);
    DrawString((ConstStr255Param)"\x16Hello from ring 3 (Toolbox)");
    DrawControls(w);
}

static int window_app(void) {
    Rect bounds = { 80, 80, 200, 320 }, drag = { 30, 0, 700, 1000 };
    void* w = NewWindow(0, &bounds, (ConstStr255Param)"\x0AUser Hello", 1, 0, (void*)-1, 1, 0);
    if (!w) return 1;
    { Rect br = { 80, 120, 102, 200 }; g_button = NewControl(w, &br, (ConstStr255Param)"\x04Quit", 1, 0, 0, 1, 0, 0); }
    long menu = NewMenu(200, (ConstStr255Param)"\x05Hello");
    AppendMenu(menu, (ConstStr255Param)"\026" "About Ring 3;(-;Quit/Q");
    InsertMenu(menu, 0);
    DrawMenuBar();
    { unsigned char m[16] = { 9, 'M', 'E', 'N', 'U', ':', ' ', 0, '\n' }; m[7] = (unsigned char)('0' + CountMItems(menu)); m[0] = 8; m[8] = '\n'; DebugStr((ConstStr255Param)m); }
    for (;;) {
        EventRecord e;
        if (!WaitNextEvent(0xFFFF, &e, 0, 0) || !e.what) continue;
        
        if (e.what == 6 /* updateEvt */) { BeginUpdate(w); draw_window(w); EndUpdate(w); }
        else if (e.what == 1 /* mouseDown */) {
            void* hit = 0; short part = FindWindow(e.where, &hit);
            if (part == 1 /* inMenuBar */) { long r = MenuSelect(e.where); HiliteMenu(0); if ((r & 0xFFFF) == 3) break; }
            else if (part == 5 /* inGoAway */) { if (TrackGoAway(w, e.where)) break; }
            else if (part == 4 /* inDrag */) DragWindow(w, e.where, &drag);
            else if (part == 3 /* inContent */) {
                SelectWindow(w);
                Point lp = e.where; SetPort(w); GlobalToLocal(&lp);
                long c = 0;
                short fp = FindControl(lp, w, &c);
                short tp = (fp && c == g_button) ? TrackControl(c, lp, 0) : -1;
                if (tp > 0) break;
            }
        }
    }
    DisposeWindow(w);
    return 0;
}


extern void InvertRect(const Rect* r);

#define BR_ROWS 14
#define BR_H    14
typedef struct { unsigned char name[32]; long dir; unsigned char isDir; } BrItem;
static BrItem g_items[BR_ROWS]; static int g_nitems; static long g_curDir = 2; static int g_sel = -1;

static void br_load(void) {
    g_nitems = 0; g_sel = -1;
    for (short i = 1; i <= BR_ROWS; i++) {
        unsigned char nm[256]; CInfoPBRec pb;
        pb.ioNamePtr = nm; pb.ioVRefNum = LZGetBootVRef(); pb.u.hFileInfo.ioDirID = g_curDir; pb.u.hFileInfo.ioFDirIndex = i;
        if (PBGetCatInfoSync(&pb) != 0) break;
        BrItem* it = &g_items[g_nitems++];
        unsigned n = nm[0] > 31 ? 31 : nm[0]; it->name[0] = (unsigned char)n;
        for (unsigned j = 1; j <= n; j++) it->name[j] = nm[j];
        it->isDir = (pb.u.hFileInfo.ioFlAttrib & 0x10) != 0;
        it->dir = it->isDir ? pb.u.dirInfo.ioDrDirID : 0;
    }
}
static void br_row(int i, Rect* r) { r->top = (short)(2 + i * BR_H); r->bottom = (short)(r->top + BR_H); r->left = 0; r->right = 220; }
static void br_draw(void* w) {
    Rect all = { 0, 0, 2 + BR_ROWS * BR_H + 2, 220 };
    EraseRect(&all);
    for (int i = 0; i < g_nitems; i++) {
        Rect r; br_row(i, &r);
        unsigned char line[36]; unsigned k = 0;
        line[++k] = g_items[i].isDir ? '>' : ' '; line[++k] = ' ';
        for (unsigned j = 1; j <= g_items[i].name[0] && k < 34; j++) line[++k] = g_items[i].name[j];
        line[0] = (unsigned char)k;
        MoveTo(6, (short)(r.bottom - 3)); DrawString(line);
        if (i == g_sel) InvertRect(&r);
    }
    (void)w;
}
static int browser_app(void) {
    Rect bounds = { 230, 560, 230 + 2 + BR_ROWS * BR_H + 2, 780 }, drag = { 30, 0, 700, 1000 };
    void* w = NewWindow(0, &bounds, (ConstStr255Param)"\007" "Browser", 1, 0, (void*)-1, 1, 0);
    if (!w) return 1;
    br_load();
    UInt32 lastTick = 0; int lastRow = -2;
    for (;;) {
        EventRecord e;
        if (!WaitNextEvent(0xFFFF, &e, 0, 0) || !e.what) continue;
        if (e.what == 6) { BeginUpdate(w); br_draw(w); EndUpdate(w); }
        else if (e.what == 1) {
            void* hit = 0; short part = FindWindow(e.where, &hit);
            if (part == 5) { if (TrackGoAway(w, e.where)) break; }
            else if (part == 4) DragWindow(w, e.where, &drag);
            else if (part == 3) {
                SelectWindow(w);
                Point lp = e.where; SetPort(w); GlobalToLocal(&lp);
                int row = (lp.v - 2) / BR_H; if (lp.v < 2 || row >= g_nitems) row = -1;
                if (row >= 0 && row == lastRow && e.when - lastTick < 30) {          /* a double-click */
                    if (g_items[row].isDir) { g_curDir = g_items[row].dir; br_load(); }
                    lastRow = -2;
                } else { g_sel = row; lastRow = row; lastTick = e.when; }
                Rect all = { 0, 0, 2 + BR_ROWS * BR_H + 2, 220 };
                InvalRect(&all);
            }
        }
    }
    DisposeWindow(w);
    return 0;
}


extern void PlotFileIcon(short vref, long dirID, ConstStr255Param name, short centerX, short topY, short selected);
extern void LocalToGlobal(Point* p);
extern void GetWindowPortBounds(void* w, Rect* r);

#define FN_WINS  10
#define FN_ITEMS 96
typedef struct { unsigned char name[32]; long id; unsigned char isDir; short h, v; long type; unsigned short flags; long size; unsigned char selected; long pdir; long mod; short depth; unsigned char expanded; long cre; unsigned short uid, gid, mode; short vref; } FnItem;
typedef struct { void* w; short vref; long dir; int n; int sel; long vbar, hbar; short scroll, scrollX, hmax, hpage, hval; short bmax, bpage, bval; char skipBar; short view; short sortCol; short popup, popW, popH; FnItem it[FN_ITEMS]; } FnWin;   /* b*: what the bar was last given, so it is only touched when something changed */
extern void DisposeControl(long ctl);
extern long GrowWindow(void* w, Point start, const Rect* limits);
extern void SizeWindow(void* w, short width, short height, Boolean update);
extern void DrawGrowIcon(void* w);
extern void LZFolderHeader(short vref, short items, short selected, long selBytes);
extern long LZWallpaper(const Rect* r, long dir);
extern long LZWindowFolder(void* w, long dir);
extern long LZSetStdSize(void* w, short cw, short ch);
extern Boolean TrackBox(void* w, Point start, short part);
extern void ZoomWindow(void* w, short part, Boolean front);
extern void LZShadeWindow(void* w);
static FnWin g_fw[FN_WINS];
#define FN_INFOH 18        /* the info header across the top, as the kernel's folder windows have it */
#define FN_LEFT  20        /* the shared icon grid: left margin, top margin, pitch */
#define FN_TOP   40
#define FN_PITCHH 90
#define FN_PITCHV 74
#define FN_BARW  16
#define LV_ROWH 16                 /* the list view: row height, header cell height, the table control's border, its columns' right edges */
#define LV_HDR  16
#define LV_RING 3
static const short g_lvCol[8] = { 170, 290, 350, 470, 545, 615, 685, 795 };      /* right edges: Name, Date Modified, Size, Kind, Label, then Owner, Group, Access when permissions are shown */
static int g_showPerms;                                                        /* View > Show Permissions: the table carries the BSD owner, group and access columns */
static int lv_ncols(void) { return g_showPerms ? 8 : 5; }
static short lv_last(void) { return g_lvCol[lv_ncols() - 1]; }
extern long LZListBox(const void* args);
extern long LZDisclosure(short left, short top, short open);
extern long LZSmallIcon(short vref, long dir, ConstStr255Param name, short x, short y, short flags);
extern long LZKind(long type, long isDir, char* buf, long size);
extern long LZItemPerms(long vref, long id, unsigned* out3);
extern long LZLabelName(long index, char* buf, long size);
extern long LZBevel(const Rect* r, long pressed);
extern long LZShadeOnDoubleClick(void);
extern long LZGetInfo(short vref, long id);
extern long LZScreenSize(void);
extern long LZTabLook(void* w, long on);
extern long LZWinPos(void* w);
extern long LZFileOp(short vref, long dir, ConstStr255Param name, long op);
extern long LZDeskHit(short h, short v);
typedef struct { long ref, item, type, size, index; void* data; long flags; } DragCall;
extern long LZDrag(long op, DragCall* c);
extern long LZScrap(long op, DragCall* c);
/* the flavor of a file or folder, as the Drag Manager and the Scrap Manager keep it ('hfs ') */
typedef struct { long type, creator; short flags, vref; long parID; unsigned char name[32]; } FnHFS;
extern long LZContextMenu(ConstStr255Param items, long h, long v);
extern void SetWTitle(void* w, ConstStr255Param t);
extern void MoveWindow(void* w, short h, short v, Boolean front);

static short fn_pos(FnWin* f, int i, short* h, short* v) {      /* where item i sits: the catalog's position, or the next free grid cell */
    if (f->it[i].h || f->it[i].v) { *h = f->it[i].h; *v = f->it[i].v; return 0; }
    Rect pr; GetWindowPortBounds(f->w, &pr);
    int cols = (pr.right - pr.left - FN_BARW - FN_LEFT) / FN_PITCHH; if (cols < 1) cols = 1;
    *h = (short)(FN_LEFT + (i % cols) * FN_PITCHH); *v = (short)(FN_TOP + (i / cols) * FN_PITCHV);
    return 1;
}
static short lv_base(void) { return (short)(FN_INFOH + LV_RING + LV_HDR + 2); }               /* the first row's top, in the window */
static short fn_viewh(FnWin* f) {
    Rect pr; GetWindowPortBounds(f->w, &pr);
    if (f->view == 1) { short h = (short)(pr.bottom - pr.top - lv_base() - LV_RING); return (short)(h / LV_ROWH * LV_ROWH); }   /* whole rows */
    return (short)(pr.bottom - pr.top - 15 - (f->hbar ? FN_BARW : 0));
}
static short fn_vieww(FnWin* f) { Rect pr; GetWindowPortBounds(f->w, &pr); return (short)(pr.right - pr.left - FN_BARW); }
static int fn_extentx(FnWin* f) {                                  /* how wide the content is (icon and button views) */
    int ext = 0; for (int i = 0; i < f->n; i++) { short h, vv; fn_pos(f, i, &h, &vv); if (h + 64 > ext) ext = h + 64; }
    return ext;
}
static int fn_extent(FnWin* f) {                                   /* how tall the content is */
    if (f->view == 1) return f->n * LV_ROWH;
    int ext = 0; for (int i = 0; i < f->n; i++) { short h, vv; fn_pos(f, i, &h, &vv); if (vv + 64 > ext) ext = vv + 64; }
    return ext;
}
static void fn_inval(FnWin* f);
static void fn_setscroll(FnWin* f, int v) {                       /* clamp to the content, move the bar's thumb, redraw */
    int ext = fn_extent(f);
    int max = ext - fn_viewh(f); if (max < 0) max = 0;
    if (f->view == 1) max = (max + LV_ROWH - 1) / LV_ROWH * LV_ROWH;
    if (v > max) v = max;
    if (v < 0) v = 0;
    if (f->view == 1) v = v / LV_ROWH * LV_ROWH;                    /* the table's stripes follow whole rows */
    if (f->vbar) {                                                   /* each call redraws the bar: only the ones that change something */
        if (max != f->bmax) { SetControlMaximum(f->vbar, (short)max); f->bmax = (short)max; }
        if (fn_viewh(f) != f->bpage) { SetControlPageSize(f->vbar, fn_viewh(f)); f->bpage = fn_viewh(f); }
        if (v != f->bval) { SetControlValue(f->vbar, (short)v); f->bval = (short)v; }
    }
    if (v != f->scroll) { f->scroll = (short)v; f->skipBar = 1; fn_inval(f); }          /* the bar is already right: the update leaves it alone */
}
static void fn_setscrollx(FnWin* f, int v) {
    int max = fn_extentx(f) - fn_vieww(f); if (max < 0) max = 0;
    if (v > max) v = max;
    if (v < 0) v = 0;
    if (f->hbar) {
        if (max != f->hmax) { SetControlMaximum(f->hbar, (short)max); f->hmax = (short)max; }
        if (fn_vieww(f) != f->hpage) { SetControlPageSize(f->hbar, fn_vieww(f)); f->hpage = fn_vieww(f); }
        if (v != f->hval) { SetControlValue(f->hbar, (short)v); f->hval = (short)v; }
    }
    if (v != f->scrollX) { f->scrollX = (short)v; f->skipBar = 1; fn_inval(f); }
}
static void fn_getinfo(short vref, long id, CInfoPBRec* pb, unsigned char* nm) {
    pb->ioNamePtr = nm; pb->ioVRefNum = vref; pb->u.hFileInfo.ioDirID = id; pb->u.hFileInfo.ioFDirIndex = -1;
    PBGetCatInfoSync(pb);
}
static int fn_scan(FnItem* dst, int max, short vref, long dir, short depth) {          /* the items of one folder, in catalog order */
    int n = 0;
    for (short i = 1; n < max; i++) {
        unsigned char nm[256]; CInfoPBRec pb;
        pb.ioNamePtr = nm; pb.ioVRefNum = vref; pb.u.hFileInfo.ioDirID = dir; pb.u.hFileInfo.ioFDirIndex = i;
        if (PBGetCatInfoSync(&pb) != 0) break;
        FnItem* it = &dst[n++]; it->vref = vref; it->selected = 0; it->pdir = dir; it->depth = depth; it->expanded = 0; it->size = 0; it->type = 0; it->mod = 0; it->cre = 0; it->uid = it->gid = it->mode = 0;
        unsigned k = nm[0] > 31 ? 31 : nm[0]; it->name[0] = (unsigned char)k;
        for (unsigned j = 1; j <= k; j++) it->name[j] = nm[j];
        it->isDir = (pb.u.hFileInfo.ioFlAttrib & 0x10) != 0;
        if (it->isDir) { it->id = pb.u.dirInfo.ioDrDirID; it->h = pb.u.dirInfo.ioDrUsrWds.frLocation.h; it->v = pb.u.dirInfo.ioDrUsrWds.frLocation.v; it->flags = (unsigned short)pb.u.dirInfo.ioDrUsrWds.frFlags; it->mod = (long)pb.u.dirInfo.ioDrMdDat; it->cre = (long)pb.u.dirInfo.ioDrCrDat; }
        else           { it->id = pb.u.hFileInfo.ioDirID;  it->type = (long)pb.u.hFileInfo.ioFlFndrInfo.fdType; it->flags = (unsigned short)pb.u.hFileInfo.ioFlFndrInfo.fdFlags; it->size = pb.u.hFileInfo.ioFlLgLen; it->h = pb.u.hFileInfo.ioFlFndrInfo.fdLocation.h; it->v = pb.u.hFileInfo.ioFlFndrInfo.fdLocation.v; it->mod = (long)pb.u.hFileInfo.ioFlMdDat; it->cre = (long)pb.u.hFileInfo.ioFlCrDat; }
    }
    if (g_showPerms) for (int k = 0; k < n; k++) { unsigned p[3]; if (LZItemPerms(vref, dst[k].id, p) == 0) { dst[k].uid = (unsigned short)p[0]; dst[k].gid = (unsigned short)p[1]; dst[k].mode = (unsigned short)p[2]; } }
    return n;
}
static void fn_place(FnWin* f);
static void fn_load(FnWin* f) {
    f->n = fn_scan(f->it, FN_ITEMS, f->vref, f->dir, 0); f->sel = -1;
    if (f->view != 1) fn_place(f);                                  /* the icons the catalog has no place for get one now, and keep it */
}
/* ---- the list view's outline: a folder's contents sit right below it with depth + 1 ---- */
static FnItem g_scanTmp[FN_ITEMS];
static void fn_collapse(FnWin* f, int idx) {
    short d = f->it[idx].depth; int end = idx + 1;
    while (end < f->n && f->it[end].depth > d) end++;
    int cnt = end - idx - 1;
    for (int i = end; i < f->n; i++) f->it[i - cnt] = f->it[i];
    f->n -= cnt; f->it[idx].expanded = 0;
}
static void fn_expand(FnWin* f, int idx) {
    if (!f->it[idx].isDir || f->it[idx].depth >= 3) return;
    int cnt = fn_scan(g_scanTmp, FN_ITEMS, f->vref, f->it[idx].id, (short)(f->it[idx].depth + 1));
    if (cnt > FN_ITEMS - f->n) cnt = FN_ITEMS - f->n;
    for (int i = f->n - 1; i > idx; i--) f->it[i + cnt] = f->it[i];
    for (int i = 0; i < cnt; i++) f->it[idx + 1 + i] = g_scanTmp[i];
    f->n += cnt; f->it[idx].expanded = 1;
}
static void fn_saveloc(FnItem* it) {                               /* the position is the catalog's, so every Finder agrees on it */
    unsigned char nm[256]; CInfoPBRec pb;
    fn_getinfo(it->vref, it->id, &pb, nm);
    if (it->isDir) { pb.u.dirInfo.ioDrUsrWds.frLocation.h = it->h; pb.u.dirInfo.ioDrUsrWds.frLocation.v = it->v; }
    else           { pb.u.hFileInfo.ioFlFndrInfo.fdLocation.h = it->h; pb.u.hFileInfo.ioFlFndrInfo.fdLocation.v = it->v; }
    pb.ioNamePtr = nm; pb.u.hFileInfo.ioDirID = it->id; pb.u.hFileInfo.ioFDirIndex = -1;
    PBSetCatInfoSync(&pb);
}
static void fn_place(FnWin* f) {                                    /* every icon without a catalog position takes the first grid cell nothing else is on, and the catalog is told */
    Rect pr; GetWindowPortBounds(f->w, &pr);
    int cols = (pr.right - pr.left - FN_BARW - FN_LEFT) / FN_PITCHH; if (cols < 1) cols = 1;
    for (int i = 0; i < f->n; i++) {
        if (f->it[i].h || f->it[i].v) continue;
        for (int c = 0; c < 4000; c++) {
            short gh = (short)(FN_LEFT + (c % cols) * FN_PITCHH), gv = (short)(FN_TOP + (c / cols) * FN_PITCHV); int taken = 0;
            for (int k = 0; k < f->n; k++) {
                if (k == i || (!f->it[k].h && !f->it[k].v)) continue;
                int dh = f->it[k].h - gh, dv = f->it[k].v - gv; if (dh < 0) dh = -dh; if (dv < 0) dv = -dv;
                if (dh < FN_PITCHH - 20 && dv < FN_PITCHV - 12) { taken = 1; break; }
            }
            if (!taken) { f->it[i].h = gh; f->it[i].v = gv; break; }
        }
        fn_saveloc(&f->it[i]);
    }
}
static const unsigned g_colCmd[8] = { ('v'<<24)|('w'<<16)|('n'<<8)|'m', ('v'<<24)|('w'<<16)|('d'<<8)|'t', ('v'<<24)|('w'<<16)|('s'<<8)|'z', ('v'<<24)|('w'<<16)|('k'<<8)|'d', ('v'<<24)|('w'<<16)|('l'<<8)|'b', ('v'<<24)|('w'<<16)|('o'<<8)|'w', ('v'<<24)|('w'<<16)|('g'<<8)|'r', ('v'<<24)|('w'<<16)|('a'<<8)|'c' };                 /* the list's columns, as the commands that sort by them */
static void fn_savewin(FnWin* f) {                                  /* where the window is and how it shows the folder, kept in the folder's catalog record (frRect in global coordinates, frView) */
    Rect pr; GetWindowPortBounds(f->w, &pr);
    int rolled = pr.bottom - pr.top < 40;                           /* a window rolled up to its title bar is not a size worth keeping */
    if (rolled && !f->popup) return;
    SetPort(f->w); Point tl = { pr.top, pr.left }; LocalToGlobal(&tl);
    unsigned char nm[256]; CInfoPBRec pb; fn_getinfo(f->vref, f->dir, &pb, nm);
    if (!pb.u.hFileInfo.ioFlAttrib || !(pb.u.hFileInfo.ioFlAttrib & 0x10)) return;
    if (!rolled) {
        pb.u.dirInfo.ioDrUsrWds.frRect.top = tl.v; pb.u.dirInfo.ioDrUsrWds.frRect.left = tl.h;
        pb.u.dirInfo.ioDrUsrWds.frRect.bottom = (short)(tl.v + pr.bottom - pr.top); pb.u.dirInfo.ioDrUsrWds.frRect.right = (short)(tl.h + pr.right - pr.left);
    }
    pb.u.dirInfo.ioDrUsrWds.frView = (short)(f->view | (f->popup ? 0x10 : 0) | ((f->view == 1 && f->sortCol >= 0 ? f->sortCol + 1 : 0) << 8));   /* the view, the pop-up flag, and the list's sort column */
    pb.u.dirInfo.ioDrFndrInfo.frScroll.v = f->scroll; pb.u.dirInfo.ioDrFndrInfo.frScroll.h = f->scrollX;       /* where the folder was scrolled to */
    pb.ioNamePtr = nm; pb.u.hFileInfo.ioDirID = f->dir; pb.u.hFileInfo.ioFDirIndex = -1;
    PBSetCatInfoSync(&pb);
}
/* Which folder windows are open, kept the way the HFS catalog keeps it: each volume's header holds the first open folder, and every open
 * folder's DXInfo.frOpenChain names the one behind it (0 = the last), so a disk carries its own open windows. Rewritten whenever a window
 * opens, closes or comes to the front. closedDir/closedVref: a window that has just gone, whose link is cleared. */
static int g_owQuiet = 1;                                           /* set until the start-up reopening has read the chain, so the first window opened does not overwrite it */
static void fn_chainset(short vref, long dir, long next) {
    unsigned char nm[256]; CInfoPBRec pb; fn_getinfo(vref, dir, &pb, nm);
    if (!(pb.u.hFileInfo.ioFlAttrib & 0x10) || pb.u.dirInfo.ioDrFndrInfo.frOpenChain == next) return;
    pb.u.dirInfo.ioDrFndrInfo.frOpenChain = next;
    pb.ioNamePtr = nm; pb.u.hFileInfo.ioDirID = dir; pb.u.hFileInfo.ioFDirIndex = -1;
    PBSetCatInfoSync(&pb);
}
static void fn_savelist(short closedVref, long closedDir) {
    if (g_owQuiet) return;
    void* front = FrontWindow(); short vols[FN_WINS + 1]; int nv = 0;
    if (closedVref) { vols[nv++] = closedVref; fn_chainset(closedVref, closedDir, 0); }
    for (int i = 0; i < FN_WINS; i++) {
        if (!g_fw[i].w) continue;
        int seen = 0; for (int k = 0; k < nv; k++) if (vols[k] == g_fw[i].vref) seen = 1;
        if (!seen) vols[nv++] = g_fw[i].vref;
    }
    for (int k = 0; k < nv; k++) {
        long ord[FN_WINS]; int n = 0;
        for (int pass = 0; pass < 2; pass++)                           /* back to front: the front window is the last link, so it is reopened last */
            for (int i = 0; i < FN_WINS; i++)
                if (g_fw[i].w && g_fw[i].vref == vols[k] && ((g_fw[i].w == front) == (pass == 1))) ord[n++] = g_fw[i].dir;
        for (int i = 0; i < n; i++) fn_chainset(vols[k], ord[i], i + 1 < n ? ord[i + 1] : 0);
        LZFileOp(vols[k], n ? ord[0] : 0, (ConstStr255Param)"\000", 19);
    }
}
static void fn_close(FnWin* f) { short cv = f->vref; long cd = f->dir; fn_savewin(f); DisposeWindow(f->w); f->w = 0; fn_savelist(cv, cd); }
static void fn_str(short h, short v, const char* s) {
    unsigned char b[64]; int n = 0; while (s[n] && n < 62) { b[1 + n] = (unsigned char)s[n]; n++; }
    b[0] = (unsigned char)n; MoveTo(h, v); DrawString(b);
}
static void lv_date(long secs, char* out) {                        /* seconds since 1904 -> M/D/YY */
    long days = secs / 86400; int y = 1904;
    for (;;) { int yl = ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0) ? 366 : 365; if (days < yl) break; days -= yl; y++; }
    static const char ml[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int leap = ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0), m = 0;
    for (; m < 11; m++) { int d = ml[m] + (m == 1 && leap); if (days < d) break; days -= d; }
    int dd = (int)days + 1, yy = y % 100, k = 0;
    if (m + 1 >= 10) out[k++] = '1';
    out[k++] = (char)('0' + (m + 1) % 10);
    out[k++] = '/';
    if (dd >= 10) out[k++] = (char)('0' + dd / 10);
    out[k++] = (char)('0' + dd % 10);
    out[k++] = '/';
    out[k++] = (char)('0' + yy / 10); out[k++] = (char)('0' + yy % 10); out[k] = 0;
}
static void lv_size(long bytes, char* out) {                       /* "12 K": kilobytes, rounded up */
    long kb = (bytes + 1023) / 1024; char t[12]; int n = 0, k = 0;
    if (kb == 0) kb = bytes ? 1 : 0;
    if (kb == 0) t[n++] = '0';
    while (kb) { t[n++] = (char)('0' + kb % 10); kb /= 10; }
    while (n) out[k++] = t[--n];
    out[k++] = ' '; out[k++] = 'K'; out[k] = 0;
}
static void lv_id(unsigned id, char* out) {                         /* an owner or group: 0 is root, others by number */
    if (id == 0) { out[0] = 'r'; out[1] = 'o'; out[2] = 'o'; out[3] = 't'; out[4] = 0; return; }
    char t[12]; int n = 0, k = 0; while (id) { t[n++] = (char)('0' + id % 10); id /= 10; }
    while (n) out[k++] = t[--n];
    out[k] = 0;
}
static void lv_mode(unsigned m, int alias, char* out) {                       /* as ls -l: the type (- d l c b p s) then rwxrwxrwx, with s/S and t/T for setuid, setgid and sticky */
    static const char r[3] = { 'r', 'w', 'x' };
    switch (m & 0xF000) { case 0x4000: out[0] = 'd'; break; case 0xA000: out[0] = 'l'; break; case 0x2000: out[0] = 'c'; break; case 0x6000: out[0] = 'b'; break; case 0x1000: out[0] = 'p'; break; case 0xC000: out[0] = 's'; break; default: out[0] = '-'; }
    if (alias) out[0] = 'l';                                         /* an alias is this system's link */
    for (int i = 0; i < 9; i++) out[1 + i] = (m & (0x100u >> i)) ? r[i % 3] : '-';
    if (m & 0x800) out[3] = (m & 0x40) ? 's' : 'S';
    if (m & 0x400) out[6] = (m & 0x8) ? 's' : 'S';
    if (m & 0x200) out[9] = (m & 0x1) ? 't' : 'T';
    out[10] = 0;
}
/* ---- renaming in place: Return (or a slow second click on a selected name) turns the name into an edit box ---- */
static struct { FnWin* f; int idx; unsigned char old[32]; unsigned char buf[32]; int len, caret, all; short vref; long pdir; } g_ren;
static struct { int kind; short vref; long dir; unsigned char a[32], b[32]; unsigned mark; } g_undo;       /* the last thing Undo can take back: 1 a rename (b -> a), 2 a Move to Trash */
static int g_closeAll; static UInt32 g_closeTick;
static struct { FnWin* f; int idx; UInt32 when; } g_pend;                  /* a slow second click, waiting out the double-click time */
static void fn_ren_draw(FnWin* f);
static void fn_ren_box(FnWin* f, int i, Rect* box, short* tx, short* ty);
extern void SysBeep(short duration);
extern short StringWidth(ConstStr255Param s);
static short fn_tw(const unsigned char* b, int n) { unsigned char t[34]; if (n > 31) n = 31; t[0] = (unsigned char)n; for (int k = 0; k < n; k++) t[1 + k] = b[k]; return StringWidth(t); }     /* the text's real width: the font is not fixed-width */
static void fn_draw_list(FnWin* f) {
    Rect pr; GetWindowPortBounds(f->w, &pr);
    Rect all = { pr.top, pr.left, pr.bottom, (short)(pr.right - FN_BARW) };
    EraseRect(&all);
    struct { Rect r; short headerH, nCols, selCol, rowH; long firstRow; short colRight[8]; } la;
    la.r.top = FN_INFOH; la.r.left = 0; la.r.bottom = pr.bottom; la.r.right = (short)(pr.right - FN_BARW);
    la.headerH = LV_HDR; la.nCols = (short)lv_ncols(); la.selCol = f->sortCol; la.rowH = LV_ROWH; la.firstRow = f->scroll / LV_ROWH + 1;
    for (int c = 0; c < lv_ncols(); c++) la.colRight[c] = g_lvCol[c];
    LZListBox(&la);
    {   static const char* const title[8] = { "Name", "Date Modified", "Size", "Kind", "Label", "Owner", "Group", "Access" };
        for (int c = 0; c < lv_ncols(); c++) fn_str((short)(LV_RING + (c ? g_lvCol[c - 1] : 0) + 4), (short)(FN_INFOH + LV_RING + 12), title[c]); }
    int nsel = 0; long selb = 0;
    short right = (short)(pr.right - FN_BARW - LV_RING);
    for (int i = f->scroll / LV_ROWH; i < f->n; i++) {
        short y = (short)(lv_base() + i * LV_ROWH - f->scroll);
        if (y + LV_ROWH > pr.bottom - LV_RING) break;
        FnItem* it = &f->it[i];
        short x0 = (short)(LV_RING + 2 + it->depth * LV_ROWH);
        if (it->isDir) LZDisclosure(x0, (short)(y + 2), it->expanded);
        int alias = it->type == 0x616C6973 || (it->flags & 0x8000);
        LZSmallIcon(it->vref, it->pdir, (ConstStr255Param)it->name, (short)(x0 + 14), y, (short)((it->selected ? 1 : 0) | (alias ? 2 : 0) | (((it->flags >> 1) & 7) << 8)));
        { char nm[34]; int n = it->name[0]; for (int k = 0; k < n; k++) nm[k] = (char)it->name[1 + k]; nm[n] = 0;
          { int room = (LV_RING + g_lvCol[0] - 2 - (x0 + 14 + 18)) / 8; if (room < 1) room = 1; if (n > room) nm[room] = 0; }
          fn_str((short)(x0 + 14 + 18), (short)(y + 12), nm); }
        { char d[16]; if (it->mod) { lv_date(it->mod, d); fn_str((short)(LV_RING + g_lvCol[0] + 4), (short)(y + 12), d); } }
        { char z[16]; if (it->isDir) { z[0] = '-'; z[1] = '-'; z[2] = 0; } else lv_size(it->size, z); fn_str((short)(LV_RING + g_lvCol[1] + 4), (short)(y + 12), z); }
        { char kd[28]; if (LZKind(it->type, it->isDir, kd, sizeof kd) >= 0) fn_str((short)(LV_RING + g_lvCol[2] + 4), (short)(y + 12), kd); }
        { int lb = (it->flags >> 1) & 7; if (lb) { static char ln[8][24]; if (!ln[lb][0]) { ln[lb][0] = 0; LZLabelName(lb, ln[lb], sizeof ln[lb]); if (!ln[lb][0]) ln[lb][0] = '?'; } fn_str((short)(LV_RING + g_lvCol[3] + 4), (short)(y + 12), ln[lb]); } }
        if (g_showPerms) {
            char t[16];
            lv_id(it->uid, t); fn_str((short)(LV_RING + g_lvCol[4] + 4), (short)(y + 12), t);
            lv_id(it->gid, t); fn_str((short)(LV_RING + g_lvCol[5] + 4), (short)(y + 12), t);
            lv_mode(it->mode, alias, t); fn_str((short)(LV_RING + g_lvCol[6] + 4), (short)(y + 12), t);
        }
        if (it->selected) { Rect row = { y, LV_RING, (short)(y + LV_ROWH), right }; InvertRect(&row); nsel++; selb += it->size; }
    }
    { int top = 0; for (int i = 0; i < f->n; i++) if (f->it[i].depth == 0) top++;
      LZFolderHeader(f->vref, (short)top, (short)nsel, selb); }
    fn_ren_draw(f);
    if (!f->skipBar) DrawControls(f->w);
    f->skipBar = 0;
    DrawGrowIcon(f->w);
}
static void fn_draw(FnWin* f) {
    { Rect pr; GetWindowPortBounds(f->w, &pr); if (pr.bottom - pr.top < 20) return; }         /* shaded: a title bar and no content to draw */
    if (f->view == 1) { fn_draw_list(f); return; }
    {   /* the window's background - everywhere but the scroll bar: erasing the bar to draw it again a moment later is what made it flicker */
        Rect pr; GetWindowPortBounds(f->w, &pr);
        Rect left = { pr.top, pr.left, pr.bottom, (short)(pr.right - FN_BARW) };
        Rect foot = { (short)(pr.bottom - 19), (short)(pr.right - FN_BARW), pr.bottom, pr.right };      /* under the bar: the grow box's corner */
        if (!LZWallpaper(&left, f->dir)) EraseRect(&left);                                  /* File > Finder Wallpaper, when this folder has one */
        EraseRect(&foot);
        if (f->hbar) { Rect hf = { (short)(pr.bottom - FN_BARW), pr.left, pr.bottom, (short)(pr.right - FN_BARW) }; (void)hf; }
    }
    int nsel = 0; long selb = 0;
    for (int i = 0; i < f->n; i++) {
        short h, v; fn_pos(f, i, &h, &v); v = (short)(v - f->scroll); h = (short)(h - f->scrollX);
        FnItem* it = &f->it[i];
        int alias = it->type == 0x616C6973 || (it->flags & 0x8000);                         /* 'alis' or the alias flag */
        int open = 0; if (it->isDir) for (int k = 0; k < FN_WINS; k++) if (g_fw[k].w && g_fw[k].dir == it->id && g_fw[k].vref == it->vref) open = 1;
        long fl = (it->selected ? 1 : 0) | (alias ? 2 : 0) | (open ? 4 : 0) | ((long)((it->flags >> 1) & 7) << 8);
        if (f->view == 2) { Rect br = { (short)(v - 2), (short)(h - 2), (short)(v + 31), (short)(h + 34) };       /* the icon's 32 x 32 and a margin: the label stays below the button */ LZBevel(&br, it->selected); fl &= ~1L; }   /* as Buttons: the same icon on a button face, pressed while selected */
        PlotFileIcon(f->vref, f->dir, (ConstStr255Param)it->name, (short)(h + 16), v, (short)fl);
        if (it->selected) { nsel++; selb += it->size; }
    }
    LZFolderHeader(f->vref, (short)f->n, (short)nsel, selb);                       /* painted after the icons, so anything scrolled under it is hidden */
    fn_ren_draw(f);
    if (!f->skipBar) DrawControls(f->w);                                                   /* a scroll leaves the bar as it is; an exposure draws it */
    f->skipBar = 0;
    DrawGrowIcon(f->w);
}
static int fn_selcount(FnWin* f) { int c = 0; for (int i = 0; i < f->n; i++) if (f->it[i].selected) c++; return c; }
static void fn_selectonly(FnWin* f, int i) { for (int k = 0; k < f->n; k++) f->it[k].selected = (unsigned char)(k == i); f->sel = i; }
static FnWin* fn_find(void* tok);
static void fn_open(long dir, ConstStr255Param title);
static void fn_openv(short vref, long dir, ConstStr255Param title);
static void fn_sortitems(FnWin* f, unsigned cmd);
static void fn_layout(FnWin* f);
static void fn_command(unsigned cmd);                              /* a Finder menu command, sent by the kernel's menu bar */
static void fn_inval(FnWin* f) { Rect all = { 0, 0, 1000, 1000 }; SetPort(f->w); InvalRect(&all); }
static FnWin* fn_find(void* tok) { for (int i = 0; i < FN_WINS; i++) if (g_fw[i].w && g_fw[i].w == tok) return &g_fw[i]; return 0; }
static int fn_hit(FnWin* f, Point lp) {
    for (int i = f->n - 1; i >= 0; i--) {
        short h, v; fn_pos(f, i, &h, &v); v = (short)(v - f->scroll); h = (short)(h - f->scrollX);
        if (lp.h >= h - 16 && lp.h < h + 48 && lp.v >= v && lp.v < v + 46) return i;
    }
    return -1;
}
static int fn_cmpname(const unsigned char* a, const unsigned char* b);
/* ---- the keyboard: type-ahead, the arrow keys and Tab pick an item; the window scrolls to show it ---- */
static void fn_reveal(FnWin* f, int i) {                                        /* scroll so item i is in view */
    short h, v; fn_pos(f, i, &h, &v);
    if (f->view == 1) {
        int top = i * LV_ROWH, vh = fn_viewh(f);
        if (top < f->scroll) fn_setscroll(f, top); else if (top + LV_ROWH > f->scroll + vh) fn_setscroll(f, top + LV_ROWH - vh);
        return;
    }
    int vh = fn_viewh(f);
    if (v < f->scroll) fn_setscroll(f, v - 4); else if (v + 50 > f->scroll + vh) fn_setscroll(f, v + 50 - vh);
    if (f->hbar) { int vw = fn_vieww(f); if (h - 16 < f->scrollX) fn_setscrollx(f, h - 20); else if (h + 48 > f->scrollX + vw) fn_setscrollx(f, h + 52 - vw); }
}
static void fn_pick(FnWin* f, int i) { if (i < 0 || i >= f->n) return; fn_selectonly(f, i); fn_reveal(f, i); f->skipBar = 0; fn_inval(f); }
static int fn_nextalpha(FnWin* f, int from, int dir) {                         /* the item just after (or before) `from` in name order */
    int best = -1;
    for (int i = 0; i < f->n; i++) {
        if (i == from) continue;
        int c = from < 0 ? 1 : fn_cmpname(f->it[i].name, f->it[from].name);
        if (from >= 0 && c == 0) c = i > from ? 1 : -1;
        if (dir > 0 ? c > 0 : c < 0) { if (best < 0 || (dir > 0 ? fn_cmpname(f->it[i].name, f->it[best].name) < 0 : fn_cmpname(f->it[i].name, f->it[best].name) > 0)) best = i; }
    }
    if (best < 0) for (int i = 0; i < f->n; i++) if (best < 0 || (dir > 0 ? fn_cmpname(f->it[i].name, f->it[best].name) < 0 : fn_cmpname(f->it[i].name, f->it[best].name) > 0)) best = i;   /* wrap */
    return best;
}
static int fn_arrow(FnWin* f, int from, int key) {                               /* key: 0 left, 1 right, 2 up, 3 down */
    if (f->n == 0) return -1;
    if (from < 0) return key == 2 ? f->n - 1 : 0;
    if (f->view == 1) { if (key == 2) return from > 0 ? from - 1 : from; if (key == 3) return from < f->n - 1 ? from + 1 : from; return from; }
    short fh, fv; fn_pos(f, from, &fh, &fv); int best = -1; long bd = 0;
    for (int i = 0; i < f->n; i++) {
        if (i == from) continue;
        short h, v; fn_pos(f, i, &h, &v); int dx = h - fh, dy = v - fv, along, across;
        if (key == 0) { along = -dx; across = dy; } else if (key == 1) { along = dx; across = dy; }
        else if (key == 2) { along = -dy; across = dx; } else { along = dy; across = dx; }
        if (along <= 8) continue;
        if (across < 0) across = -across;
        long d = (long)along + 2L * across;                                       /* near, and straight ahead */
        if (best < 0 || d < bd) { best = i; bd = d; }
    }
    return best < 0 ? from : best;
}
static void fn_ren_begin(FnWin* f, int i);
static void fn_reload(FnWin* f);
static void fn_key(FnWin* f, EventRecord* e) {
    static char buf[32]; static int blen; static UInt32 last;
    int ch = (int)(e->message & 0xFF);
    if (e->modifiers & 0x0100) return;                                          /* Command: the menus' shortcuts */
    int from = -1; for (int i = 0; i < f->n; i++) if (f->it[i].selected) from = i;
    g_pend.f = 0;
    if ((ch == 0x0D || ch == 0x03) && from >= 0 && fn_selcount(f) == 1) { fn_ren_begin(f, from); return; }      /* Return: rename the selected item */
    if (ch >= 0x1C && ch <= 0x1F) {
        int key = ch == 0x1C ? 0 : ch == 0x1D ? 1 : ch == 0x1E ? 2 : 3;
        if (f->view == 1 && from >= 0 && key == 1 && f->it[from].isDir && !f->it[from].expanded) { fn_expand(f, from); fn_setscroll(f, f->scroll); fn_inval(f); return; }
        if (f->view == 1 && from >= 0 && key == 0 && f->it[from].expanded) { fn_collapse(f, from); fn_setscroll(f, f->scroll); fn_inval(f); return; }
        fn_pick(f, fn_arrow(f, from, key)); blen = 0; return;
    }
    if (ch == 9) { fn_pick(f, fn_nextalpha(f, from, (e->modifiers & 0x0200) ? -1 : 1)); blen = 0; return; }   /* Tab: the next name, Shift-Tab the previous */
    if (ch < 32 || ch > 126) return;
    if (e->when - last > 60 || blen >= (int)sizeof buf - 1) blen = 0;           /* a pause starts a new word */
    last = e->when; buf[blen++] = (char)ch;
    unsigned char key[32]; key[0] = (unsigned char)blen; for (int i = 0; i < blen; i++) key[i + 1] = (unsigned char)buf[i];
    int best = -1;
    for (int i = 0; i < f->n; i++) {                                            /* the first name, alphabetically, that is not before what was typed */
        int c = fn_cmpname(f->it[i].name, key);
        if (c >= 0) { if (best < 0 || fn_cmpname(f->it[i].name, f->it[best].name) < 0) best = i; }
    }
    if (best < 0) for (int i = 0; i < f->n; i++) if (best < 0 || fn_cmpname(f->it[i].name, f->it[best].name) > 0) best = i;   /* past the last name: the last */
    fn_pick(f, best);
}
static void fn_ren_box(FnWin* f, int i, Rect* box, short* tx, short* ty) {                  /* where the edit box sits, in the window's coordinates */
    short tw = fn_tw(g_ren.buf, g_ren.len), ow = fn_tw(g_ren.old + 1, g_ren.old[0]); if (ow > tw) tw = ow; if (tw < 48) tw = 48;
    if (f->view == 1) {
        short y = (short)(lv_base() + i * LV_ROWH - f->scroll);
        short x = (short)(LV_RING + 2 + f->it[i].depth * LV_ROWH + 14 + 18);
        short right = (short)(LV_RING + g_lvCol[0] - 2); short w = (short)(tw + 6); if (x + w > right) w = (short)(right - x);
        box->top = (short)(y - 1); box->bottom = (short)(y + LV_ROWH); box->left = (short)(x - 3); box->right = (short)(x + w); *tx = x; *ty = (short)(y + 12);
    } else {
        short h, v; fn_pos(f, i, &h, &v); v = (short)(v - f->scroll); h = (short)(h - f->scrollX);
        short w = (short)(tw + 14);
        box->top = (short)(v + 30); box->bottom = (short)(v + 47); box->left = (short)(h + 16 - w / 2); box->right = (short)(box->left + w);
        *tx = (short)(box->left + 5); *ty = (short)(v + 42);
    }
}
static void fn_ren_draw(FnWin* f) {
    if (g_ren.f != f) return;
    Rect box; short tx, ty; fn_ren_box(f, g_ren.idx, &box, &tx, &ty);
    EraseRect(&box); FrameRect(&box);
    char t[34]; for (int k = 0; k < g_ren.len; k++) t[k] = (char)g_ren.buf[k]; t[g_ren.len] = 0;
    fn_str(tx, ty, t);
    if (g_ren.all && g_ren.len) { Rect sel = { (short)(box.top + 2), (short)(tx - 1), (short)(box.bottom - 2), (short)(tx + fn_tw(g_ren.buf, g_ren.len) + 1) }; InvertRect(&sel); }
    else { short cx = (short)(tx + fn_tw(g_ren.buf, g_ren.caret)); { Rect cr = { (short)(box.top + 2), cx, (short)(box.bottom - 2), (short)(cx + 1) }; PaintRect(&cr); } }
}
static void fn_ren_begin(FnWin* f, int i) {
    if (i < 0 || i >= f->n) return;
    g_pend.f = 0; g_ren.f = f; g_ren.idx = i; g_ren.vref = f->vref; g_ren.pdir = f->it[i].pdir;
    for (int k = 0; k <= f->it[i].name[0] && k < 32; k++) { g_ren.old[k] = f->it[i].name[k]; if (k) g_ren.buf[k - 1] = f->it[i].name[k]; }
    g_ren.len = f->it[i].name[0]; g_ren.caret = g_ren.len; g_ren.all = 1;
    fn_reveal(f, i); fn_inval(f);
}
static void fn_ren_end(void) { FnWin* f = g_ren.f; g_ren.f = 0; if (f && f->w) fn_inval(f); }
static int fn_ren_commit(void) {                                                         /* 1 when the editing is over: renamed, or nothing to do */
    FnWin* f = g_ren.f; if (!f) return 1;
    int same = g_ren.len == (int)g_ren.old[0]; for (int k = 0; same && k < g_ren.len; k++) if (g_ren.buf[k] != g_ren.old[k + 1]) same = 0;
    if (!g_ren.len || same) { fn_ren_end(); return 1; }
    unsigned char nn[34]; nn[0] = (unsigned char)g_ren.len; for (int k = 0; k < g_ren.len; k++) nn[1 + k] = g_ren.buf[k];
    unsigned char on[34]; for (int k = 0; k <= g_ren.old[0]; k++) on[k] = g_ren.old[k];
    if (HRename(g_ren.vref, g_ren.pdir, on, nn) != 0) { SysBeep(1); return 0; }          /* a name already taken: the box stays, the beep says why */
    g_undo.kind = 1; g_undo.vref = g_ren.vref; g_undo.dir = g_ren.pdir; for (int k = 0; k < 32; k++) { g_undo.a[k] = g_ren.old[k]; g_undo.b[k] = nn[k]; }
    fn_ren_end();
    for (int k = 0; k < FN_WINS; k++) if (g_fw[k].w) {                                    /* every window on the folder shows the new name */
        FnWin* w = &g_fw[k]; unsigned char was = 0;
        if (w == f) for (int j = 0; j < w->n; j++) if (w->it[j].selected) was = 1;
        fn_reload(w);
        if (w == f && was) for (int j = 0; j < w->n; j++) if (fn_cmpname(w->it[j].name, nn) == 0 && w->it[j].name[0] == nn[0]) { fn_selectonly(w, j); fn_reveal(w, j); break; }
        fn_inval(w);
    }
    return 1;
}
static void fn_ren_key(EventRecord* e) {
    int ch = (int)(e->message & 0xFF);
    if (e->modifiers & 0x0100) return;                                                   /* Command: not text */
    if (ch == 0x0D || ch == 0x03) { fn_ren_commit(); return; }
    if (ch == 0x1B) { fn_ren_end(); return; }                                            /* Escape: leave the name as it was */
    if (ch == 9) { FnWin* f = g_ren.f; int idx = g_ren.idx; if (fn_ren_commit() && f) { int nx = fn_nextalpha(f, idx, (e->modifiers & 0x0200) ? -1 : 1); if (nx >= 0) { fn_selectonly(f, nx); fn_ren_begin(f, nx); } } return; }
    if (ch == 0x1C) { if (g_ren.all) g_ren.caret = 0; else if (g_ren.caret) g_ren.caret--; g_ren.all = 0; fn_inval(g_ren.f); return; }
    if (ch == 0x1D) { if (g_ren.all) g_ren.caret = g_ren.len; else if (g_ren.caret < g_ren.len) g_ren.caret++; g_ren.all = 0; fn_inval(g_ren.f); return; }
    if (ch == 0x08 || ch == 0x7F) {
        if (g_ren.all) { g_ren.len = 0; g_ren.caret = 0; g_ren.all = 0; }
        else if (ch == 0x08 && g_ren.caret > 0) { for (int k = g_ren.caret - 1; k < g_ren.len - 1; k++) g_ren.buf[k] = g_ren.buf[k + 1]; g_ren.len--; g_ren.caret--; }
        else if (ch == 0x7F && g_ren.caret < g_ren.len) { for (int k = g_ren.caret; k < g_ren.len - 1; k++) g_ren.buf[k] = g_ren.buf[k + 1]; g_ren.len--; }
        fn_inval(g_ren.f); return;
    }
    if (ch < 32 || ch > 126 || ch == ':') { if (ch == ':') SysBeep(1); return; }        /* a colon is the path separator */
    if (g_ren.all) { g_ren.len = 0; g_ren.caret = 0; g_ren.all = 0; }
    if (g_ren.len >= 31) { SysBeep(1); return; }
    for (int k = g_ren.len; k > g_ren.caret; k--) g_ren.buf[k] = g_ren.buf[k - 1];
    g_ren.buf[g_ren.caret++] = (unsigned char)ch; g_ren.len++;
    fn_inval(g_ren.f);
}
/* ---- the contextual menu (right button, or Control-click): the Contextual Menu Manager pops it up where the click was ---- */
#ifndef FCMD
#define FCMD(a,b,c,d) ((((unsigned)(a)) << 24) | (((unsigned)(b)) << 16) | (((unsigned)(c)) << 8) | (unsigned)(d))
#endif
static int lv_hit(FnWin* f, Point lp, int* zone);
static void fn_context(FnWin* f, Point global, Point lp) {
    int i = fn_hit(f, lp);
    if (f->view == 1) { int zone, r = lv_hit(f, lp, &zone); i = (zone == 3 || zone == 2) ? r : -1; }
    if (i >= 0 && !f->it[i].selected) { fn_selectonly(f, i); SetPort(f->w); fn_draw(f); }          /* shown selected before the menu covers it */
    if (i < 0 && fn_selcount(f)) { fn_selectonly(f, -1); SetPort(f->w); fn_draw(f); }
    static const unsigned itemCmds[] = { FCMD('o','p','e','n'), FCMD('g','i','n','f'), 0, FCMD('d','u','p','l'), FCMD('a','l','i','s'), 0, FCMD('t','r','s','h') };
    static const unsigned blankCmds[] = { FCMD('n','e','w','f'), FCMD('c','l','u','p'), 0, FCMD('v','i','c','n'), FCMD('v','b','t','n'), FCMD('v','l','s','t') };
    const unsigned* cmds = i >= 0 ? itemCmds : blankCmds;
    long pick = i >= 0 ? LZContextMenu((ConstStr255Param)"\x36" "Open;Get Info;(-;Duplicate;Make Alias;(-;Move to Trash", global.h, global.v)
                       : LZContextMenu((ConstStr255Param)"\x30" "New Folder;Clean Up;(-;by Icon;by Button;by List", global.h, global.v);
    if (pick > 0 && cmds[pick - 1]) fn_command(cmds[pick - 1]);
}
/* ---- Copy and Paste of files (the Scrap Manager's 'hfs ' flavor), and drops between windows (a Drag Manager drag of 'hfs ' items) ---- */
#define FN_HFS 0x68667320
static void fn_hfs(FnWin* f, int i, FnHFS* h) {
    h->type = f->it[i].type; h->creator = 0; h->flags = (short)f->it[i].flags; h->vref = f->vref; h->parID = f->it[i].pdir;
    for (int k = 0; k < 32; k++) h->name[k] = f->it[i].name[k];
}
static void fn_reload(FnWin* f) { fn_load(f); f->bval = -1; fn_layout(f); }
static int fn_dropinto(FnHFS* h, short destVref, long destDir, int copy) {                    /* move (or copy) one flavor's item into a folder */
    if (h->parID == destDir && !copy) return 0;
    if (h->vref != destVref) return 0;                                         /* between volumes there is no copy yet */
    if (copy) return LZFileOp(h->vref, h->parID, (ConstStr255Param)h->name, 4 | (destDir << 8)) == 0;
    return PBCatMove(h->vref, h->parID, (ConstStr255Param)h->name, destDir) == 0;
}
static int g_cutPending;                                                       /* the clipboard's items were cut: the next Paste moves them */
static void fn_copyfiles(FnWin* f) {                                          /* Edit > Copy: the selected items go onto the clipboard */
    FnHFS recs[10]; int n = 0;
    g_cutPending = 0;
    for (int i = 0; i < f->n && n < 10; i++) if (f->it[i].selected) fn_hfs(f, i, &recs[n++]);
    if (!n) return;
    DragCall c; c.ref = c.item = c.index = c.flags = 0; c.size = 0; c.data = 0; c.type = 0; LZScrap(1, &c);
    c.type = FN_HFS; c.size = (long)(n * sizeof(FnHFS)); c.data = recs; LZScrap(2, &c);
}
static void fn_pastefiles(FnWin* f) {                                         /* Edit > Paste: copies of the clipboard's items arrive in this folder */
    FnHFS recs[10]; DragCall c; c.ref = c.item = c.index = c.flags = 0; c.type = FN_HFS; c.size = (long)sizeof recs; c.data = recs;
    long got = LZScrap(3, &c); if (got < (long)sizeof(FnHFS)) return;
    int n = (int)(got / (long)sizeof(FnHFS)), did = 0, move = g_cutPending;
    for (int i = 0; i < n; i++) did += fn_dropinto(&recs[i], f->vref, f->dir, move ? 0 : 1);
    if (move) g_cutPending = 0;                                                  /* a cut is pasted once: what it moved is no longer where the clipboard says */
    if (did) { if (move) { for (int i = 0; i < FN_WINS; i++) if (g_fw[i].w && !g_fw[i].popup) { fn_reload(&g_fw[i]); fn_inval(&g_fw[i]); } } else fn_reload(f); }
}
static void fn_cutfiles(FnWin* f) { fn_copyfiles(f); if (f) for (int i = 0; i < f->n; i++) if (f->it[i].selected) { g_cutPending = 1; break; } }   /* Edit > Cut: a copy that the next Paste turns into a move */
static int fn_drop(FnWin* src, FnWin* dst, long destDir, int copy) {          /* the selected items of src, as a Drag Manager drag, arrive in destDir */
    DragCall c; c.ref = c.item = c.index = c.flags = 0; c.type = 0; c.size = 0; c.data = 0;
    if (LZDrag(1, &c) != 0) return 0;
    long ref = c.ref; long next = 1; int n = 0;
    for (int i = 0; i < src->n && n < 10; i++) {
        if (!src->it[i].selected || (src->it[i].isDir && src->it[i].id == destDir)) continue;
        FnHFS h; fn_hfs(src, i, &h);
        DragCall a; a.ref = ref; a.item = next++; a.type = FN_HFS; a.size = (long)sizeof h; a.data = &h; a.flags = 0; a.index = 0;
        if (LZDrag(3, &a) == 0) n++;
    }
    int did = 0; DragCall q; q.ref = ref; q.item = q.type = q.index = q.size = q.flags = 0; q.data = 0;
    LZDrag(4, &q); long items = q.size;
    for (long k = 1; k <= items; k++) {
        DragCall g; g.ref = ref; g.index = k; g.item = g.type = g.size = g.flags = 0; g.data = 0;
        if (LZDrag(5, &g) != 0) continue;
        FnHFS h; DragCall d; d.ref = ref; d.item = g.item; d.type = FN_HFS; d.size = (long)sizeof h; d.data = &h; d.index = d.flags = 0;
        if (LZDrag(8, &d) == 0) did += fn_dropinto(&h, dst ? dst->vref : src->vref, destDir, copy);
    }
    DragCall z; z.ref = ref; z.item = z.type = z.index = z.size = z.flags = 0; z.data = 0; LZDrag(2, &z);
    if (did) { fn_reload(src); if (dst && dst != src) fn_reload(dst); }
    return did;
}
static void fn_std(FnWin* f) {
    if (f->view == 1) {                                             /* a table: wide enough for its columns, tall enough for its rows */
        short cw = (short)(lv_last() + 2 * LV_RING + FN_BARW), ch = (short)(lv_base() + (f->n ? f->n : 1) * LV_ROWH + LV_RING + 15);
        if (ch < 100) ch = 100;
        if (ch > 400) ch = 400;
        LZSetStdSize(f->w, cw, ch);
        return;
    }                                     /* what the zoom box goes to: the window that shows every icon, as the Finder's does */
    int placed = f->n > 0; short cw, ch;
    for (int i = 0; i < f->n; i++) if (!f->it[i].h && !f->it[i].v) placed = 0;
    if (placed) {                                                   /* icons the user has put somewhere: the box around them */
        int mh = 0, mv = 0; for (int i = 0; i < f->n; i++) { if (f->it[i].h > mh) mh = f->it[i].h; if (f->it[i].v > mv) mv = f->it[i].v; }
        cw = (short)(mh + 48 + 10 + FN_BARW); ch = (short)(mv + 64 + 15);
    } else {                                                        /* a grid: the column count that makes the window closest to 4:3 */
        int items = f->n < 1 ? 1 : f->n, best = 1, bs = -1;
        for (int cols = 1; cols <= 12; cols++) {
            int rows = (items + cols - 1) / cols, w = FN_LEFT + cols * FN_PITCHH + 10 + FN_BARW, h = FN_TOP + rows * FN_PITCHV + 15;
            int sc = 3 * w - 4 * h; if (sc < 0) sc = -sc;
            if (bs < 0 || sc < bs) { bs = sc; best = cols; }
            if (cols >= items) break;
        }
        int rows = (items + best - 1) / best;
        cw = (short)(FN_LEFT + best * FN_PITCHH + 10 + FN_BARW); ch = (short)(FN_TOP + rows * FN_PITCHV + 15);
    }
    if (cw < 150) cw = 150;
    if (ch < 100) ch = 100;
    LZSetStdSize(f->w, cw, ch);
}
static void fn_layout(FnWin* f) {                                  /* after the window's size changed (grow, zoom, shade): the bar and the grid again */
    Rect pr; GetWindowPortBounds(f->w, &pr);
    if (f->vbar) { DisposeControl(f->vbar); f->vbar = 0; }
    if (f->hbar) { DisposeControl(f->hbar); f->hbar = 0; }
    if (pr.bottom - pr.top > 40) {
        if (f->view != 1) {                                         /* icons and buttons scroll both ways; the table only down */
            Rect hb = { (short)(pr.bottom - FN_BARW), pr.left, pr.bottom, (short)(pr.right - FN_BARW) };
            f->hbar = NewControl(f->w, &hb, (ConstStr255Param)"\000", 1, 0, 0, 1, 16, 0); f->hmax = f->hpage = f->hval = -1;
        }                                  /* a shaded window is its title bar alone: no content, no bar */
        Rect sb = { (short)(pr.top + FN_INFOH), (short)(pr.right - FN_BARW), (short)(pr.bottom - 19), pr.right };
        f->vbar = NewControl(f->w, &sb, (ConstStr255Param)"\000", 1, 0, 0, 1, 16, 0);
        f->bmax = f->bpage = f->bval = -1;
        fn_setscroll(f, f->scroll);
    }
    if (f->hbar) fn_setscrollx(f, f->scrollX); else f->scrollX = 0;
    fn_std(f);
    fn_inval(f);
}
/* ---- as Pop-up Window: the window docks at the bottom of the screen as its title tab; a click raises it, another puts it down, dragging it out makes it a window again ---- */
static int fn_rolled(FnWin* f) { Rect pr; GetWindowPortBounds(f->w, &pr); return pr.bottom - pr.top < 40; }
static short fn_gleft(FnWin* f) { return (short)((LZWinPos(f->w) >> 16) + 1); }   /* the content's left: the frame's plus its border */
static void fn_popdown(FnWin* f) {                                  /* dock: rolled up, its title bar on the screen's bottom edge */
    LZTabLook(f->w, 1);
    Rect pr; GetWindowPortBounds(f->w, &pr);
    if (!fn_rolled(f)) { f->popW = (short)(pr.right - pr.left); f->popH = (short)(pr.bottom - pr.top); LZShadeWindow(f->w); }
    short sh = (short)(LZScreenSize() & 0xFFFF);
    MoveWindow(f->w, (short)(fn_gleft(f) - 1), (short)(sh - 20), 1);          /* MoveWindow places the frame: the title bar's height is 19 or 20 */
    f->popup = 1; fn_layout(f);
}
static void fn_popup(FnWin* f) {                                    /* raise: the window opens upward from the bottom edge */
    if (fn_rolled(f)) LZShadeWindow(f->w);
    Rect pr; GetWindowPortBounds(f->w, &pr);
    short sh = (short)(LZScreenSize() & 0xFFFF);
    MoveWindow(f->w, (short)(fn_gleft(f) - 1), (short)(sh - (pr.bottom - pr.top) - 22), 1);
    f->popup = 2; fn_layout(f);
}
static void fn_open(long dir, ConstStr255Param title) { fn_openv(LZGetBootVRef(), dir, title); }
static void fn_openv(short vref, long dir, ConstStr255Param title) {
    static int cascade;
    for (int i = 0; i < FN_WINS; i++) if (g_fw[i].w && g_fw[i].dir == dir && g_fw[i].vref == vref) { SelectWindow(g_fw[i].w); return; }
    FnWin* f = 0; for (int i = 0; i < FN_WINS; i++) if (!g_fw[i].w) { f = &g_fw[i]; break; }
    if (!f) return;
    Rect b = { (short)(50 + 26 * cascade), (short)(40 + 26 * cascade), 0, 0 };
    { unsigned char nm[256]; CInfoPBRec pb; fn_getinfo(vref, dir, &pb, nm);
      Rect s = { pb.u.dirInfo.ioDrUsrWds.frRect.top, pb.u.dirInfo.ioDrUsrWds.frRect.left, pb.u.dirInfo.ioDrUsrWds.frRect.bottom, pb.u.dirInfo.ioDrUsrWds.frRect.right };
      if (s.right > s.left && s.bottom > s.top) {
          b = s;                                                         /* a saved rectangle off the screen (the resolution was lowered) is shifted back so the title bar can be dragged */
          long ssz = LZScreenSize(); int sw = (int)(ssz & 0xFFFF), sh = (int)(ssz >> 16);
          if (b.right - b.left > sw) b.right = (short)(b.left + sw);
          if (b.bottom - b.top > sh - 40) b.bottom = (short)(b.top + sh - 40);
          if (b.top < 40) { b.bottom = (short)(b.bottom + 40 - b.top); b.top = 40; }
          if (b.top > sh - 40) { b.bottom = (short)(b.bottom - (b.top - (sh - 40))); b.top = (short)(sh - 40); }
          if (b.left < 0) { b.right = (short)(b.right - b.left); b.left = 0; }
          if (b.left > sw - 60) { b.right = (short)(b.right - (b.left - (sw - 60))); b.left = (short)(sw - 60); }
      } else { b.bottom = (short)(b.top + 220); b.right = (short)(b.left + 300); cascade = (cascade + 1) % 6; } }
    f->vref = vref; f->dir = dir; f->vbar = 0; f->hbar = 0; f->scrollX = 0; f->scroll = 0; f->view = 0; f->sortCol = -1; f->popup = 0; f->popW = f->popH = 0; int popOnOpen = 0; short svV = 0, svH = 0;
    { unsigned char nm[256]; CInfoPBRec pb; fn_getinfo(vref, dir, &pb, nm); svV = pb.u.dirInfo.ioDrFndrInfo.frScroll.v; svH = pb.u.dirInfo.ioDrFndrInfo.frScroll.h; short fv = pb.u.dirInfo.ioDrUsrWds.frView; if ((fv & 0xF) == 1 || (fv & 0xF) == 2) f->view = (short)(fv & 0xF); popOnOpen = (fv & 0x10) != 0; if (f->view == 1 && ((fv >> 8) & 0xF) >= 1 && ((fv >> 8) & 0xF) <= 8) f->sortCol = (short)(((fv >> 8) & 0xF) - 1); }   /* the view the folder was left in */
    f->w = NewWindow(0, &b, title, 1, 8, (void*)-1, 1, 0);                  /* 8: zoomDocProc, with the zoom and shade boxes */
    if (!f->w) return;
    LZWindowFolder(f->w, dir);
    fn_load(f); if (f->view == 1 && f->sortCol >= 0) fn_sortitems(f, g_colCmd[f->sortCol]); fn_std(f);
    f->hbar = 0; f->scrollX = 0; fn_layout(f);              /* the bars, in the content area: the window's rectangle includes its frame */
    f->scroll = 0; fn_setscroll(f, svV > 0 ? svV : 0); fn_setscrollx(f, svH > 0 ? svH : 0); fn_inval(f);        /* a new window asks for its first update itself; it opens scrolled where it was left */
    if (popOnOpen) fn_popdown(f);                           /* a folder left as a pop-up window comes back as its tab */
    fn_savelist(0, 0);
}
static void fn_reopen(void) {                                      /* start-up: walk the boot volume's open chain, back to front, so the front window opens last */
    short v = LZGetBootVRef(); ConstStr255Param none = (ConstStr255Param)"\000";
    if (LZFileOp(v, 0, none, 20)) { LZFileOp(v, 0, none, 19); return; }      /* Option held: the chain is forgotten, and the startup disk's window opens as usual */
    long d = LZFileOp(v, 0, none, 18), head = d, seen[64]; int ns = 0, rootListed = 0;
    while (d > 0 && ns < 64) {                                         /* at most 64 hops: a looped chain can never hang the start-up */
        int dup = 0; for (int k = 0; k < ns; k++) if (seen[k] == d) dup = 1;
        if (dup) break;
        seen[ns++] = d;
        unsigned char nm[256]; CInfoPBRec pb; fn_getinfo(v, d, &pb, nm);
        if (!(pb.u.hFileInfo.ioFlAttrib & 0x10)) break;                 /* the folder is gone */
        if (d == 2) rootListed = 1;
        fn_openv(v, d, nm);
        d = pb.u.dirInfo.ioDrFndrInfo.frOpenChain;
    }
    unsigned char rn[256]; CInfoPBRec rp; fn_getinfo(v, 2, &rp, rn);
    int rootUsed = rp.u.dirInfo.ioDrUsrWds.frRect.right > rp.u.dirInfo.ioDrUsrWds.frRect.left;     /* its window has been placed before, so it is not a first start */
    if (!rootListed && (head != 0 || rootUsed))
        for (int i = 0; i < FN_WINS; i++) if (g_fw[i].w && g_fw[i].dir == 2 && g_fw[i].vref == v) { fn_close(&g_fw[i]); break; }   /* the startup disk's window had been closed */
}
static void fn_restorelist(void) { fn_reopen(); g_owQuiet = 0; fn_savelist(0, 0); }

static int fn_cmpname(const unsigned char* a, const unsigned char* b) {         /* Pascal names, case-insensitive */
    int n = a[0] < b[0] ? a[0] : b[0];
    for (int i = 1; i <= n; i++) { int x = a[i], y = b[i]; if (x >= 'a' && x <= 'z') x -= 32; if (y >= 'a' && y <= 'z') y -= 32; if (x != y) return x < y ? -1 : 1; }
    return a[0] == b[0] ? 0 : (a[0] < b[0] ? -1 : 1);
}
static int fn_before(const FnItem* x, const FnItem* y, unsigned cmd) {              /* true when x sorts strictly before y */
    int c = 0;
    if (cmd == ((((unsigned)'v') << 24) | (((unsigned)'w') << 16) | (((unsigned)'s') << 8) | 'z')) c = x->size < y->size ? -1 : (x->size > y->size ? 1 : 0);
    else if (cmd == ((((unsigned)'v') << 24) | (((unsigned)'w') << 16) | (((unsigned)'k') << 8) | 'd')) c = (x->isDir != y->isDir) ? (x->isDir ? -1 : 1) : (x->type < y->type ? -1 : (x->type > y->type ? 1 : 0));
    else if (cmd == ((((unsigned)'v') << 24) | (((unsigned)'w') << 16) | (((unsigned)'d') << 8) | 't') || cmd == ((((unsigned)'s') << 24) | (((unsigned)'m') << 16) | (((unsigned)'o') << 8) | 'd')) c = x->mod > y->mod ? -1 : (x->mod < y->mod ? 1 : 0);   /* newest first */
    else if (cmd == ((((unsigned)'s') << 24) | (((unsigned)'c') << 16) | (((unsigned)'r') << 8) | 'e')) c = x->cre > y->cre ? -1 : (x->cre < y->cre ? 1 : 0);   /* by date created, newest first */
    else if (cmd == ((((unsigned)'v') << 24) | (((unsigned)'w') << 16) | (((unsigned)'l') << 8) | 'b')) { int lx = (x->flags >> 1) & 7, ly = (y->flags >> 1) & 7; c = lx < ly ? -1 : (lx > ly ? 1 : 0); }
    else if (cmd == FCMD('v','w','o','w')) c = x->uid < y->uid ? -1 : (x->uid > y->uid ? 1 : 0);
    else if (cmd == FCMD('v','w','g','r')) c = x->gid < y->gid ? -1 : (x->gid > y->gid ? 1 : 0);
    else if (cmd == FCMD('v','w','a','c')) c = x->mode < y->mode ? 1 : (x->mode > y->mode ? -1 : 0);          /* the most open first */
    return c ? c < 0 : fn_cmpname(x->name, y->name) < 0;
}
static void fn_sortitems(FnWin* f, unsigned cmd) {
    for (int a = 1; a < f->n; a++) {
        FnItem t = f->it[a]; int b = a - 1;
        while (b >= 0 && fn_before(&t, &f->it[b], cmd)) { f->it[b + 1] = f->it[b]; b--; }
        f->it[b + 1] = t;
    }
}
/* where a click in a list window landed: zone 1 = a header cell (returns the column), 2 = a folder's triangle (returns the row), 3 = a row */
static int lv_hit(FnWin* f, Point lp, int* zone) {
    *zone = 0;
    if (lp.v < FN_INFOH + LV_RING) return -1;
    if (lp.v < lv_base()) { int c = 0; while (c < lv_ncols() - 1 && lp.h - LV_RING >= g_lvCol[c]) c++; *zone = 1; return c; }
    int row = (lp.v - lv_base() + f->scroll) / LV_ROWH;
    if (row < 0 || row >= f->n) return -1;
    FnItem* it = &f->it[row];
    short x0 = (short)(LV_RING + 2 + it->depth * LV_ROWH);
    *zone = (it->isDir && lp.h >= x0 && lp.h < x0 + 14) ? 2 : 3;
    return row;
}
/* ---- Finder menu commands (the kernel's menu bar sends them; see UserToolbox_ForwardFinderCommand) ---------------------------------- */
#define FCMD(a,b,c,d) ((((unsigned)(a)) << 24) | (((unsigned)(b)) << 16) | (((unsigned)(c)) << 8) | (unsigned)(d))
static void fn_command(unsigned cmd) {
    if (cmd == FCMD('o','v','o','l')) { unsigned char vn[32]; if (LZGetVolName(LZGetBootVRef(), vn) != 0) { vn[0] = 4; vn[1] = 'D'; vn[2] = 'i'; vn[3] = 's'; vn[4] = 'k'; } fn_open(2, vn); return; }
    if (cmd == FCMD('r','f','s','h')) {                              /* the kernel changed something on disk: every window reads its folder again */
        for (int i = 0; i < FN_WINS; i++) if (g_fw[i].w && !g_fw[i].popup) { fn_load(&g_fw[i]); fn_layout(&g_fw[i]); fn_inval(&g_fw[i]); }
        return;
    }
    if (cmd == FCMD('o','t','r','s')) { long td = LZFileOp(LZGetBootVRef(), 0, (ConstStr255Param)"\000", 8); if (td > 0) fn_open((int)td, (ConstStr255Param)"\005Trash"); return; }
    FnWin* f = fn_find(FrontWindow());
    if (!f) return;
    if ((cmd >> 24) == 1) {                                          /* File > New > a template: a copy of that file in this folder */
        long id = LZFileOp(f->vref, f->dir, (ConstStr255Param)"\000", 21 | ((long)(cmd & 0xFFFF) << 8));
        if (id <= 0) return;
        fn_load(f);
        for (int i = 0; i < f->n; i++) if (f->it[i].id == id) fn_selectonly(f, i);
        fn_std(f); fn_inval(f);
        return;
    }
    if (cmd == FCMD('c','l','o','s')) { fn_close(f); return; }
    if (cmd == FCMD('o','p','e','n')) {
        for (int i = 0; i < f->n; i++) {
            if (!f->it[i].selected) continue;
            FnItem* it = &f->it[i];
            if (it->isDir) fn_openv(it->vref, it->id, (ConstStr255Param)it->name);
            else LZOpenFile(it->pdir, (ConstStr255Param)it->name, it->id, it->type);
        }
        return;
    }
    if (cmd == FCMD('v','l','s','t') || cmd == FCMD('v','i','c','n') || cmd == FCMD('v','b','t','n')) {   /* View: as List / as Icons / as Buttons */
        f->view = cmd == FCMD('v','l','s','t') ? 1 : (cmd == FCMD('v','b','t','n') ? 2 : 0); f->sortCol = -1; fn_load(f); f->scroll = 0; f->bval = -1;
        if (f->view == 1) { Rect pr; GetWindowPortBounds(f->w, &pr); short need = (short)(lv_last() + 2 * LV_RING + FN_BARW);
                            if (pr.right - pr.left < need) SizeWindow(f->w, need, (short)(pr.bottom - pr.top), 1); }
        fn_layout(f); fn_savewin(f);
        return;
    }
    if (cmd == FCMD('v','p','r','m')) {                            /* View > Show Permissions: every list window gains or loses the owner, group and access columns */
        g_showPerms = !g_showPerms;
        for (int i = 0; i < FN_WINS; i++) {
            FnWin* w = &g_fw[i];
            if (!w->w || w->popup || w->view != 1) continue;
            Rect pr; GetWindowPortBounds(w->w, &pr); short need = (short)(lv_last() + 2 * LV_RING + FN_BARW);
            if (g_showPerms && pr.right - pr.left < need) SizeWindow(w->w, need, (short)(pr.bottom - pr.top), 1);
            fn_load(w); fn_layout(w); fn_inval(w);
        }
        return;
    }
    if (cmd == FCMD('s','e','l','a')) {                            /* Select All */
        for (int i = 0; i < f->n; i++) f->it[i].selected = 1;
        f->sel = f->n ? 0 : -1; fn_inval(f);
        return;
    }
    if (cmd == FCMD('c','l','u','p')) {                            /* Clean Up: with a selection, those icons snap to the nearest free grid cell; without, every icon goes onto the grid in order */
        if (fn_selcount(f)) {
            for (int i = 0; i < f->n; i++) {
                if (!f->it[i].selected) continue;
                short h, v; fn_pos(f, i, &h, &v);
                int c = (h - FN_LEFT + FN_PITCHH / 2) / FN_PITCHH, r = (v - FN_TOP + FN_PITCHV / 2) / FN_PITCHV;
                if (c < 0) c = 0;
                if (r < 0) r = 0;
                for (int tries = 0; tries < 400; tries++) {                    /* walk right and down until the cell is free of other icons */
                    short gh = (short)(FN_LEFT + c * FN_PITCHH), gv = (short)(FN_TOP + r * FN_PITCHV); int taken = 0;
                    for (int k = 0; k < f->n; k++) { if (k == i) continue; short oh, ov; fn_pos(f, k, &oh, &ov); if (oh == gh && ov == gv) { taken = 1; break; } }
                    if (!taken) { f->it[i].h = gh; f->it[i].v = gv; break; }
                    Rect pr; GetWindowPortBounds(f->w, &pr); int cols = (pr.right - pr.left - FN_BARW - FN_LEFT) / FN_PITCHH; if (cols < 1) cols = 1;
                    if (++c >= cols) { c = 0; r++; }
                }
                fn_saveloc(&f->it[i]);
            }
        } else {
            for (int i = 0; i < f->n; i++) f->it[i].h = f->it[i].v = 0;
            fn_place(f);
        }
        fn_std(f); fn_inval(f);
        return;
    }
    if (cmd == FCMD('v','w','n','m') || cmd == FCMD('v','w','s','z') || cmd == FCMD('v','w','k','d') || cmd == FCMD('v','w','l','b') || cmd == FCMD('v','w','d','t') || cmd == FCMD('s','m','o','d') || cmd == FCMD('s','c','r','e') || cmd == FCMD('v','w','o','w') || cmd == FCMD('v','w','g','r') || cmd == FCMD('v','w','a','c')) {   /* Arrange by ...: sorted, then onto the grid */
        if (f->view == 1) { f->sortCol = (short)(cmd == FCMD('v','w','n','m') ? 0 : cmd == FCMD('v','w','s','z') ? 2 : cmd == FCMD('v','w','k','d') ? 3 : cmd == FCMD('v','w','l','b') ? 4 : cmd == FCMD('v','w','o','w') ? 5 : cmd == FCMD('v','w','g','r') ? 6 : cmd == FCMD('v','w','a','c') ? 7 : 1); fn_load(f); fn_sortitems(f, cmd); f->scroll = 0; fn_setscroll(f, 0); fn_inval(f); return; }   /* a list just re-sorts */
        fn_sortitems(f, cmd);
        for (int i = 0; i < f->n; i++) f->it[i].h = f->it[i].v = 0;
        fn_place(f);
        f->sel = -1; fn_std(f); fn_inval(f);
        return;
    }
    if (cmd == FCMD('v','p','o','p')) { if (!f->popup) fn_popdown(f); fn_savewin(f); return; }       /* View > as Pop-up Window */
    if (cmd == FCMD('v','w','i','n')) { if (f->popup) { LZTabLook(f->w, 0); fn_popup(f); f->popup = 0; fn_savewin(f); } return; }   /* View > as Window: raised, and an ordinary window again */
    if (cmd == FCMD('g','i','n','f')) {                            /* File > Get Info > General Information: the system's Get Info window for each selected item */
        for (int i = 0; i < f->n; i++) if (f->it[i].selected) LZGetInfo(f->it[i].vref, f->it[i].id);
        return;
    }
    if ((cmd >> 8) == (((unsigned)'l' << 16) | ((unsigned)'b' << 8) | 'l') && (cmd & 0xFF) >= '0' && (cmd & 0xFF) <= '7') {   /* Label > None, Essential ... Project 2: the label bits of the Finder flags */
        unsigned label = (cmd & 0xFF) - '0';
        for (int i = 0; i < f->n; i++) {
            if (!f->it[i].selected) continue;
            FnItem* it = &f->it[i]; unsigned char nm[256]; CInfoPBRec pb; fn_getinfo(it->vref, it->id, &pb, nm);
            if (it->isDir) pb.u.dirInfo.ioDrUsrWds.frFlags = (short)((pb.u.dirInfo.ioDrUsrWds.frFlags & ~0x0E) | (short)(label << 1));
            else           pb.u.hFileInfo.ioFlFndrInfo.fdFlags = (unsigned short)((pb.u.hFileInfo.ioFlFndrInfo.fdFlags & ~0x0E) | (label << 1));
            pb.ioNamePtr = nm; pb.u.hFileInfo.ioDirID = it->id; pb.u.hFileInfo.ioFDirIndex = -1;
            PBSetCatInfoSync(&pb);
            it->flags = (unsigned short)((it->flags & ~0x0E) | (label << 1));
        }
        fn_inval(f);
        return;
    }
    if (cmd == FCMD('c','l','a','l')) { g_closeAll = 1; g_closeTick = 0; return; }                  /* Option-Command-W: every Finder window closes, one after another */
    if (cmd == FCMD('s','h','o','r')) {                            /* File > Show Original: the folder an alias points into opens, with the original selected */
        for (int i = 0; i < f->n; i++) if (f->it[i].selected) {
            long par = LZFileOp(f->vref, f->it[i].pdir, (ConstStr255Param)f->it[i].name, 5), tid = LZFileOp(f->vref, f->it[i].pdir, (ConstStr255Param)f->it[i].name, 6);
            if (par <= 0 || tid <= 0) { SysBeep(1); return; }                                  /* a broken alias */
            unsigned char nm[256]; CInfoPBRec pb; fn_getinfo(f->vref, par, &pb, nm);
            fn_open(par, nm);
            for (int k = 0; k < FN_WINS; k++) if (g_fw[k].w && g_fw[k].dir == par && g_fw[k].vref == f->vref) { FnWin* w = &g_fw[k]; fn_reload(w); for (int j = 0; j < w->n; j++) if (w->it[j].id == tid) { fn_pick(w, j); break; } }
            return;
        }
        return;
    }
    if (cmd == FCMD('p','u','t','a')) {                            /* File > Put Away: items in the Trash go back where they came from */
        int did = 0;
        for (int i = 0; i < f->n; i++) if (f->it[i].selected && f->it[i].depth == 0) if (LZFileOp(f->vref, f->dir, (ConstStr255Param)f->it[i].name, 7) == 0) did++;
        if (!did) { SysBeep(1); return; }
        for (int k = 0; k < FN_WINS; k++) if (g_fw[k].w) fn_reload(&g_fw[k]);
        for (int k = 0; k < FN_WINS; k++) if (g_fw[k].w) fn_inval(&g_fw[k]);
        return;
    }
    if (cmd == FCMD('u','n','d','o')) {                            /* Edit > Undo: the last rename or Move to Trash */
        int did = 0;
        if (g_undo.kind == 1) did = HRename(g_undo.vref, g_undo.dir, g_undo.b, g_undo.a) == 0;
        else if (g_undo.kind == 2) did = LZFileOp(g_undo.vref, (long)g_undo.mark, (ConstStr255Param)"\000", 12) > 0;       /* everything trashed since the mark goes back */
        g_undo.kind = 0;
        if (!did) { SysBeep(1); return; }
        for (int k = 0; k < FN_WINS; k++) if (g_fw[k].w) fn_reload(&g_fw[k]);
        for (int k = 0; k < FN_WINS; k++) if (g_fw[k].w) fn_inval(&g_fw[k]);
        return;
    }
    if (cmd == FCMD('c','o','p','y')) { fn_copyfiles(f); return; }
    if (cmd == FCMD('c','u','t',' ')) { fn_cutfiles(f); return; }
    if (cmd == FCMD('p','a','s','t')) { fn_pastefiles(f); return; }
    if (cmd == FCMD('d','u','p','l') || cmd == FCMD('a','l','i','s') || cmd == FCMD('t','r','s','h') || cmd == FCMD('c','l','e','a')) {   /* File > Duplicate, Make Alias, Move to Trash; Edit > Clear */
        long op = cmd == FCMD('d','u','p','l') ? 1 : cmd == FCMD('a','l','i','s') ? 2 : 3; int did = 0;
        unsigned mark = 0; if (op == 3) mark = (unsigned)LZFileOp(LZGetBootVRef(), 0, (ConstStr255Param)"\000", 11);
        unsigned char names[FN_ITEMS][32]; int nn = 0;
        for (int i = 0; i < f->n && nn < FN_ITEMS; i++) if (f->it[i].selected && f->it[i].depth == 0) { for (int k = 0; k < 32; k++) names[nn][k] = f->it[i].name[k]; nn++; }
        for (int i = 0; i < nn; i++) if (LZFileOp(f->vref, f->dir, (ConstStr255Param)names[i], op) == 0) did++;
        if (did && op == 3) { g_undo.kind = 2; g_undo.vref = f->vref; g_undo.mark = mark; }
        if (did) { fn_load(f); f->bval = -1; fn_layout(f); }
        return;
    }
    if (cmd == FCMD('n','e','w','f')) {                            /* New Folder: "untitled folder", then "untitled folder 2" ... */
        unsigned char nm[40]; long nd = 0;
        for (int n = 1; n < 100; n++) {
            static const char base[] = "untitled folder"; unsigned k = 0;
            for (; base[k]; k++) nm[1 + k] = (unsigned char)base[k];
            if (n > 1) { nm[1 + k++] = ' '; if (n >= 10) nm[1 + k++] = (unsigned char)('0' + n / 10); nm[1 + k++] = (unsigned char)('0' + n % 10); }
            nm[0] = (unsigned char)k;
            if (DirCreate(f->vref, f->dir, nm, &nd) == 0) break;
        }
        if (!nd) return;
        fn_load(f);
        for (int i = 0; i < f->n; i++) if (f->it[i].isDir && f->it[i].id == nd) fn_selectonly(f, i);
        fn_std(f); fn_inval(f);
        return;
    }
}

/* ---- the desktop: the system paints the backdrop, and these icons are the Finder's ------------------------------------------------ */
extern long LZDeskOwn(void);
extern long LZDeskBegin(Rect* out, long max, long only);
extern long LZDeskInval(const Rect* r);
extern long LZDeskClip(const Rect* r);
extern long LZDeskEnd(void);
extern long LZPlotDesk(long kind, long cx, long top, long flags, ConstStr255Param name);
extern long LZDeskVol(long index, long* out);
extern long LZDeskSel(long kind, long vref, long id);
extern void HideCursor(void);
extern void ShowCursor(void);
/* ring 3 has no C library: byte loops the compiler is told not to turn back into memcpy and memset calls */
__attribute__((optimize("no-tree-loop-distribute-patterns"))) static void dk_zero(void* p, unsigned long n) { volatile unsigned char* b = (volatile unsigned char*)p; while (n--) *b++ = 0; }
__attribute__((optimize("no-tree-loop-distribute-patterns"))) static void dk_copy(void* d, const void* s, unsigned long n) { volatile unsigned char* a = (volatile unsigned char*)d; const unsigned char* b = (const unsigned char*)s; while (n--) *a++ = *b++; }
#define DK_MAX 40
typedef struct { char kind; short vref; short h, v; FnItem it; unsigned char name[34]; unsigned char sel; } DkIcon;      /* kind 0 a disk, 1 the Trash, 2 an item in the Desktop Folder */
static DkIcon g_dk[DK_MAX]; static int g_dkn; static int g_dkSel = -1; static long g_deskDir; static short g_scrW = 1024, g_scrH = 768;
static int g_dkLast = -1; static UInt32 g_dkWhen;

static int dk_labeloff(const DkIcon* d) { return d->kind == 2 ? 32 : 48; }
static void dk_rect(const DkIcon* d, Rect* r) {                                 /* the icon and its label, together */
    r->left = (short)(d->h - 24); r->right = (short)(d->h + 56); r->top = (short)(d->v - 2); r->bottom = (short)(d->v + dk_labeloff(d) + 36);   /* a label may take two lines */
}
static int dk_free(short* ph, short* pv) {                                      /* the first free place down the right side, as the kernel's desktop had it */
    int rows = (g_scrH - 160 - 140) / 80; if (rows < 1) rows = 1;
    for (int slot = 0; slot < 64; slot++) {
        short h = (short)(g_scrW - 100 - (slot / rows) * 90), v = (short)(140 + (slot % rows) * 80); int taken = 0;
        for (int i = 0; i < g_dkn; i++) { if (g_dk[i].kind == 1) continue; int dh = g_dk[i].h - h, dv = g_dk[i].v - v; if (dh < 0) dh = -dh; if (dv < 0) dv = -dv; if (dh < 45 && dv < 40) { taken = 1; break; } }
        if (!taken) { *ph = h; *pv = v; return 1; }
    }
    *ph = (short)(g_scrW - 100); *pv = 140; return 0;
}
static void dk_publish(void) {
    if (g_dkSel < 0 || g_dkSel >= g_dkn) { LZDeskSel(0, 0, 0); return; }
    DkIcon* d = &g_dk[g_dkSel];
    LZDeskSel(d->kind == 0 ? 1 : d->kind == 1 ? 2 : 3, d->vref, d->kind == 2 ? d->it.id : 2);
}
static void dk_load(void) {                                                     /* the icons are: the Trash, the disks, and what the Desktop Folder holds */
    struct { char kind; short vref; long id; unsigned char primary; } keep[DK_MAX]; int nkeep = 0;               /* the selection, kept across a reload by what each icon is */
    for (int i = 0; i < g_dkn && nkeep < DK_MAX; i++) if (g_dk[i].sel) { keep[nkeep].kind = g_dk[i].kind; keep[nkeep].vref = g_dk[i].vref; keep[nkeep].id = g_dk[i].kind == 2 ? g_dk[i].it.id : 0; keep[nkeep].primary = (unsigned char)(i == g_dkSel); nkeep++; }
    { long sz = LZScreenSize(); g_scrW = (short)(sz >> 16); g_scrH = (short)(sz & 0xFFFF); }
    g_dkn = 0;
    DkIcon* t = &g_dk[g_dkn++]; dk_zero(t, sizeof *t); t->kind = 1; t->h = (short)(g_scrW - 100); t->v = (short)(g_scrH - 80); t->name[0] = 5; dk_copy(t->name + 1, "Trash", 5);
    for (int i = 0; g_dkn < DK_MAX; i++) {
        long o[3]; if (LZDeskVol(i, o) < 0) break;
        DkIcon* d = &g_dk[g_dkn++]; dk_zero(d, sizeof *d); d->kind = 0; d->vref = (short)o[0]; d->h = (short)o[1]; d->v = (short)o[2];
        if (!d->h && !d->v) { d->h = (short)(g_scrW - 100); d->v = (short)(60 + i * 80); }
        if (LZGetVolName(d->vref, d->name) != 0) { d->name[0] = 4; dk_copy(d->name + 1, "Disk", 4); }
    }
    g_deskDir = LZFileOp(LZGetBootVRef(), 0, (ConstStr255Param)"\000", 14);
    if (g_deskDir > 0) {
        static FnItem tmp[DK_MAX]; int n = fn_scan(tmp, DK_MAX - g_dkn, LZGetBootVRef(), g_deskDir, 0);
        for (int i = 0; i < n && g_dkn < DK_MAX; i++) {
            if (tmp[i].flags & 0x4000) continue;                                     /* invisible */
            DkIcon* d = &g_dk[g_dkn++]; dk_zero(d, sizeof *d); d->kind = 2; d->vref = LZGetBootVRef(); dk_copy(&d->it, &tmp[i], sizeof(FnItem)); d->h = tmp[i].h; d->v = tmp[i].v;
            dk_copy(d->name, tmp[i].name, 32);
            if (!d->h && !d->v) { dk_free(&d->h, &d->v); d->it.h = d->h; d->it.v = d->v; fn_saveloc(&d->it); }      /* it takes a place, and the catalog keeps it */
        }
    }
    g_dkSel = -1;
    for (int k = 0; k < nkeep; k++) for (int i = 0; i < g_dkn; i++)
        if (g_dk[i].kind == keep[k].kind && g_dk[i].vref == keep[k].vref && (keep[k].kind != 2 || g_dk[i].it.id == keep[k].id)) { g_dk[i].sel = 1; if (keep[k].primary || g_dkSel < 0) g_dkSel = i; }
    dk_publish();
}
static int dk_open(const DkIcon* d) {                                           /* its window is open: the icon is a silhouette */
    if (d->kind == 0) { for (int i = 0; i < FN_WINS; i++) if (g_fw[i].w && g_fw[i].dir == 2 && g_fw[i].vref == d->vref) return 1; return 0; }
    if (d->kind == 1) { long td = LZFileOp(LZGetBootVRef(), 0, (ConstStr255Param)"\000", 8); for (int i = 0; i < FN_WINS; i++) if (g_fw[i].w && td > 0 && g_fw[i].dir == td) return 1; return 0; }
    if (d->it.isDir) for (int i = 0; i < FN_WINS; i++) if (g_fw[i].w && g_fw[i].dir == d->it.id && g_fw[i].vref == d->vref) return 1;
    return 0;
}
static void dk_plot(const DkIcon* d) {
    long fl = (d->sel ? 1 : 0) | (dk_open(d) ? 4 : 0);
    if (d->kind == 2) { if (d->it.type == 0x616C6973 || (d->it.flags & 0x8000)) fl |= 2; PlotFileIcon(d->vref, g_deskDir, d->name, (short)(d->h + 16), d->v, (short)(fl | 0x10000)); }
    else LZPlotDesk(d->kind, d->h + 16, d->v, fl, d->name);
}
static void dk_draw(void) {                                                     /* the part of the backdrop the system repainted, less the windows over it */
    Rect piece[32]; long n = LZDeskBegin(piece, 32, 0);
    for (long k = 0; k < n; k++) {
        LZDeskClip(&piece[k]);
        for (int i = 0; i < g_dkn; i++) {
            Rect r; dk_rect(&g_dk[i], &r);
            if (r.right <= piece[k].left || r.left >= piece[k].right || r.bottom <= piece[k].top || r.top >= piece[k].bottom) continue;
            dk_plot(&g_dk[i]);
        }
    }
    LZDeskEnd();
}
static void dk_redraw(int i) {                                                  /* one icon again: the part of its rectangle no window covers */
    if (i < 0 || i >= g_dkn) return;
    Rect piece[32]; dk_rect(&g_dk[i], &piece[0]);
    long n = LZDeskBegin(piece, 32, 1);
    for (long k = 0; k < n; k++) { LZDeskClip(&piece[k]); dk_plot(&g_dk[i]); }
    LZDeskEnd();
}
static int dk_hit(Point p) {
    for (int i = g_dkn - 1; i >= 0; i--) {
        DkIcon* d = &g_dk[i];
        if (p.h >= d->h && p.h < d->h + 32 && p.v >= d->v && p.v < d->v + 32) return i;
        short lw = StringWidth(d->name); short ll = (short)(d->h + 16 - lw / 2 - 2);
        if (p.h >= ll && p.h < ll + lw + 4 && p.v >= d->v + dk_labeloff(d) && p.v < d->v + dk_labeloff(d) + 16) return i;
    }
    return -1;
}

static int dk_selcount(void) { int n = 0; for (int i = 0; i < g_dkn; i++) if (g_dk[i].sel) n++; return n; }
static void dk_setsel(int i, int on) { if (i < 0 || i >= g_dkn || (g_dk[i].sel != 0) == (on != 0)) return; g_dk[i].sel = (unsigned char)(on != 0); dk_redraw(i); }
static void dk_select(int i) {                                                  /* just this icon (or none) */
    if (i >= 0 && g_dkSel == i && dk_selcount() == 1) return;
    for (int k = 0; k < g_dkn; k++) if (k != i) dk_setsel(k, 0);
    g_dkSel = i; dk_setsel(i, 1);
    dk_publish();
}
static void dk_primary_after_change(void) {                                     /* the one the menus act on: the last chosen, else any still selected */
    if (g_dkSel >= 0 && g_dkSel < g_dkn && g_dk[g_dkSel].sel) return;
    g_dkSel = -1; for (int k = 0; k < g_dkn; k++) if (g_dk[k].sel) g_dkSel = k;
}
static void dk_openicon(int i) {
    DkIcon* d = &g_dk[i];
    if (d->kind == 0) fn_openv(d->vref, 2, d->name);                                     /* a disk's own window, whichever volume it is */
    else if (d->kind == 1) fn_command(FCMD('o','t','r','s'));
    else if (d->it.isDir) fn_open(d->it.id, (ConstStr255Param)d->name);
    else LZOpenFile(g_deskDir, (ConstStr255Param)d->name, d->it.id, d->it.type);
}
extern long LZDeskGhost(const Rect* r);
static void dk_ghost(const Rect* r, int on) { (void)on; LZDeskGhost(r); }        /* the outline that follows the pointer: an XOR frame, drawn again to take it away */
static void dk_move_to(int i, short nh, short nv) {                            /* an icon dropped on bare desktop: it stays there, and the catalog keeps the place */
    DkIcon* d = &g_dk[i];
    Rect old; dk_rect(d, &old);
    nh = (short)(((nh + 4) / 8) * 8); nv = (short)(((nv + 6) / 12) * 12);          /* the grid */
    if (nh < 0) nh = 0;
    if (nv < 20) nv = 20;
    if (nh > g_scrW - 32) nh = (short)(g_scrW - 32);
    if (nv > g_scrH - 32) nv = (short)(g_scrH - 32);
    d->h = nh; d->v = nv;
    if (d->kind == 0) { long o[3] = { d->vref, nh, nv }; LZDeskVol(-3, o); }
    else if (d->kind == 2) { d->it.h = nh; d->it.v = nv; fn_saveloc(&d->it); }
    LZDeskInval(&old);                                                         /* the backdrop where it was; the icon is drawn where it is when the Finder is asked */
    { Rect nw; dk_rect(d, &nw); LZDeskInval(&nw); }
}
static int dk_group(int* idx) {                                                 /* the icons a drag carries: every selected one, the Trash never */
    int n = 0; for (int k = 0; k < g_dkn; k++) if (g_dk[k].sel && g_dk[k].kind != 1) idx[n++] = k;
    return n;
}
static void dk_ghosts(const int* idx, int n, short dh, short dv) {             /* an XOR outline for every icon of the group, at the pointer's offset */
    for (int k = 0; k < n; k++) { const DkIcon* d = &g_dk[idx[k]]; Rect r = { (short)(d->v + dv), (short)(d->h + dh), (short)(d->v + dv + 32), (short)(d->h + dh + 32) }; dk_ghost(&r, 1); }
}
static void dk_drag(int i, Point start) {
    if (g_dk[i].kind == 1) return;                                             /* the Trash stays where it is */
    int idx[DK_MAX]; int n = dk_group(idx);
    if (!n) return;
    int moved = 0, shown = 0; short sdh = 0, sdv = 0; Point cur = start;
    while (Button()) {
        LZDeskVol(-4, (long*)&cur);
        short dh = (short)(cur.h - start.h), dv = (short)(cur.v - start.v);
        if (!moved && dh < 4 && dh > -4 && dv < 4 && dv > -4) continue;
        moved = 1;
        if (shown && dh == sdh && dv == sdv) continue;
        if (shown) dk_ghosts(idx, n, sdh, sdv);
        dk_ghosts(idx, n, dh, dv);
        sdh = dh; sdv = dv; shown = 1;
    }
    if (shown) dk_ghosts(idx, n, sdh, sdv);
    if (!moved) return;
    LZDeskVol(-4, (long*)&cur);
    short dh = (short)(cur.h - start.h), dv = (short)(cur.v - start.v);
    void* hit = 0; short hp = FindWindow(cur, &hit);
    int over = hp == 0 ? dk_hit(cur) : -1;
    if (over >= 0 && g_dk[over].sel && g_dk[over].kind != 1) over = -1;         /* dropped on one of the icons being carried: that is bare desktop */
    if (over >= 0 && g_dk[over].kind == 1) {                                    /* onto the Trash */
        for (int k = 0; k < n; k++) {
            DkIcon* d = &g_dk[idx[k]];
            if (d->kind == 0) { if (d->vref != LZGetBootVRef()) LZFileOp(d->vref, 0, (ConstStr255Param)"\000", 15); }          /* a disk is ejected; the boot disk stays */
            else LZFileOp(LZGetBootVRef(), g_deskDir, (ConstStr255Param)d->name, 3);
        }
        g_dkSel = -1;
        return;
    }
    FnWin* tw = (hp == 3 || hp == 4 || hp == 5 || hp == 7) ? fn_find(hit) : 0;
    long tdir = 0;                                                              /* where a window or folder under the pointer takes the items */
    if (tw) { Point tl = cur; SetPort(tw->w); GlobalToLocal(&tl); int ti = fn_hit(tw, tl); tdir = (ti >= 0 && tw->it[ti].isDir) ? tw->it[ti].id : tw->dir; }
    int reload = 0;
    for (int k = 0; k < n; k++) {
        DkIcon* d = &g_dk[idx[k]];
        Rect ghost = { (short)(d->v + dv), (short)(d->h + dh), (short)(d->v + dv + 32), (short)(d->h + dh + 32) };
        if (d->kind == 0) {                                                     /* a disk onto a window, a folder or another disk: its contents in a new folder there */
            short vr = LZGetBootVRef(); long dd = 0;
            if (over >= 0) { if (g_dk[over].kind == 0) { vr = g_dk[over].vref; dd = 2; } else if (g_dk[over].kind == 2 && g_dk[over].it.isDir) dd = g_dk[over].it.id; }
            else if (tw) dd = tdir;
            if (dd && vr == d->vref) continue;                                  /* a disk into itself would never end */
            if (dd) { LZFileOp(d->vref, dd, (ConstStr255Param)d->name, 16 | ((long)vr << 8)); fn_command(FCMD('r','f','s','h')); LZDeskInval(&ghost); continue; }
        }
        if (tw && d->kind == 2) {                                               /* into a folder window: it leaves the desktop */
            FnHFS h; h.type = d->it.type; h.creator = 0; h.flags = (short)d->it.flags; h.vref = d->vref; h.parID = g_deskDir; dk_copy(h.name, d->name, 32);
            if (fn_dropinto(&h, tw->vref, tdir, 0)) { reload = 1; LZDeskInval(&ghost); }
            continue;
        }
        if (hp == 0 && over < 0) dk_move_to(idx[k], (short)(d->h + dh), (short)(d->v + dv));
    }
    if (reload) { if (tw) fn_reload(tw); dk_load(); }
}
/* A drag on bare desktop: a rubber band. The icons it touches are selected (Shift keeps the ones already selected). */
static void dk_band(Point start, int additive) {
    if (!additive) { for (int k = 0; k < g_dkn; k++) dk_setsel(k, 0); g_dkSel = -1; }
    int moved = 0, shown = 0; Rect last = { 0, 0, 0, 0 }; Point cur = start;
    while (Button()) {
        LZDeskVol(-4, (long*)&cur);
        short dh = (short)(cur.h - start.h), dv = (short)(cur.v - start.v);
        if (!moved && dh < 4 && dh > -4 && dv < 4 && dv > -4) continue;
        moved = 1;
        Rect r = { start.v < cur.v ? start.v : cur.v, start.h < cur.h ? start.h : cur.h, start.v < cur.v ? cur.v : start.v, start.h < cur.h ? cur.h : start.h };
        if (shown && r.top == last.top && r.left == last.left && r.bottom == last.bottom && r.right == last.right) continue;
        if (shown) dk_ghost(&last, 0);
        dk_ghost(&r, 1); last = r; shown = 1;
    }
    if (shown) dk_ghost(&last, 0);
    if (moved) {
        for (int k = 0; k < g_dkn; k++) {
            const DkIcon* d = &g_dk[k];
            if (d->h < last.right && d->h + 32 > last.left && d->v < last.bottom && d->v + 32 > last.top) { dk_setsel(k, 1); g_dkSel = k; }
        }
    }
    dk_primary_after_change(); dk_publish();
}
static void dk_openselected(void) {
    int idx[DK_MAX], n = 0; for (int k = 0; k < g_dkn; k++) if (g_dk[k].sel) idx[n++] = k;
    for (int k = 0; k < n; k++) dk_openicon(idx[k]);
}
static void dk_click(EventRecord* e) {
    int i = dk_hit(e->where), shift = (e->modifiers & 0x0200) != 0;
    if (i < 0) { g_dkLast = -1; dk_band(e->where, shift); return; }
    if (shift) {                                                                /* Shift-click toggles one icon in the selection */
        g_dkLast = -1; dk_setsel(i, !g_dk[i].sel); if (g_dk[i].sel) g_dkSel = i;
        dk_primary_after_change(); dk_publish(); return;
    }
    if (i == g_dkLast && e->when - g_dkWhen < 30) { g_dkLast = -1; if (!g_dk[i].sel) dk_select(i); dk_openselected(); return; }       /* a double-click opens what is selected */
    g_dkLast = i; g_dkWhen = e->when;
    if (!g_dk[i].sel) dk_select(i);                                             /* an icon already in the selection keeps it: the drag carries them all */
    else { g_dkSel = i; dk_publish(); }
    if (Button()) dk_drag(i, e->where);
}
static void dk_event(unsigned cmd, EventRecord* e) {
    if (cmd == FCMD('d','u','p','d')) dk_draw();
    else if (cmd == FCMD('d','m','o','d')) { dk_load(); Rect all = { 20, 0, g_scrH, g_scrW }; LZDeskInval(&all); }
    else if (cmd == FCMD('d','c','l','k')) dk_click(e);
    else if (cmd == FCMD('a','o','p','n')) { long id = (long)(((unsigned long)(unsigned short)e->where.v << 16) | (unsigned short)e->where.h); unsigned char nm[256]; CInfoPBRec pb; fn_getinfo(LZGetBootVRef(), id, &pb, nm); fn_open(id, (ConstStr255Param)nm); }   /* a folder chosen in the Apple menu */
    else if (cmd == FCMD('d','o','p','n')) dk_openselected();
    else if (cmd == FCMD('d','s','a','l')) { for (int k = 0; k < g_dkn; k++) if (g_dk[k].kind != 1) { dk_setsel(k, 1); g_dkSel = k; } dk_primary_after_change(); dk_publish(); }          /* every icon but the Trash */
    else if (cmd == FCMD('d','t','a','b')) { if (g_dkn) dk_select((g_dkSel + 1) % g_dkn); }
}

static int finder_app(void) {
    Rect drag = { 30, 0, 700, 1000 };
    
    dk_load(); LZDeskOwn();                                                                  /* the desktop's icons are the Finder's from here: the system paints the backdrop and asks for them */
    { unsigned char vn[32]; if (LZGetVolName(LZGetBootVRef(), vn) != 0) { vn[0] = 4; vn[1] = 'D'; vn[2] = 'i'; vn[3] = 's'; vn[4] = 'k'; } fn_open(2, vn); }   /* the volume's own name, which the user may change */
    fn_restorelist();
    
    UInt32 lastTick = 0; void* lastWin = 0; int lastItem = -2; void* titleWin = 0; UInt32 titleTick = 0;
    FnWin* sbWin = 0; int sbH = 0; short sbStartH = 0, sbPart = 0, sbStartV = 0, sbStartVal = 0; UInt32 sbLast = 0;   /* a scroll-bar press in progress */
    FnWin* dragWin = 0; int dragItem = -1; unsigned dragMods = 0; Point dragFrom = { 0, 0 }; short dragH = 0, dragV = 0;
    for (;;) {
        int alive = 0; for (int i = 0; i < FN_WINS; i++) if (g_fw[i].w) alive++;
        (void)alive;                                                                       /* the Finder stays resident: the desktop is still its */
        EventRecord e;
        if (sbWin) {                                                                       /* the bar is tracked here, between events: the kernel never loops waiting on the button */
            if (!sbWin->w || !Button()) sbWin = 0;
            else if (sbH) {                                                                /* the horizontal bar: the same, along x */
                if (sbPart == 129) {
                    Point cur; SetPort(sbWin->w); GetMouse(&cur);
                    int view = fn_vieww(sbWin), track = view - 32, max = fn_extentx(sbWin) - view; if (max < 1) max = 1;
                    int thumb = track * view / (max + view); if (thumb < 10) thumb = 10;
                    int room = track - thumb; if (room < 1) room = 1;
                    fn_setscrollx(sbWin, sbStartVal + (cur.h - sbStartH) * max / room);
                } else if (TickCount() - sbLast >= 6) {
                    int step = (sbPart == 22 || sbPart == 23) ? fn_vieww(sbWin) - 12 : 12;
                    fn_setscrollx(sbWin, sbWin->scrollX + ((sbPart == 20 || sbPart == 22) ? -step : step)); sbLast = TickCount();
                }
            }
            else if (sbPart == 129) {                                                      /* thumb: follow the pointer along the track */
                Point cur; SetPort(sbWin->w); GetMouse(&cur);
                int view = fn_viewh(sbWin), track = view - 32;                              /* the track is the bar less its two arrow boxes */
                int max = fn_extent(sbWin) - view; if (max < 1) max = 1;
                int thumb = track * view / (max + view); if (thumb < 10) thumb = 10;
                int room = track - thumb; if (room < 1) room = 1;
                fn_setscroll(sbWin, sbStartVal + (cur.v - sbStartV) * max / room);
            } else if (TickCount() - sbLast >= 6) {                                        /* arrows and page areas repeat while held */
                int step = (sbPart == 22 || sbPart == 23) ? fn_viewh(sbWin) - (sbWin->view == 1 ? LV_ROWH : 12) : (sbWin->view == 1 ? LV_ROWH : 12);
                fn_setscroll(sbWin, sbWin->scroll + ((sbPart == 20 || sbPart == 22) ? -step : step)); sbLast = TickCount();
            }
        }
        if (g_pend.f && !Button() && TickCount() - g_pend.when > 40 && !dragWin) { FnWin* pf = g_pend.f; int pi = g_pend.idx; g_pend.f = 0; if (pf->w && pi < pf->n && pf->it[pi].selected && fn_selcount(pf) == 1 && !g_ren.f) fn_ren_begin(pf, pi); }       /* the slow second click: it was not a double-click, so it is a rename */
        {   FnWin* fr = fn_find(FrontWindow()); static long trashDir; if (trashDir <= 0) trashDir = LZFileOp(LZGetBootVRef(), 0, (ConstStr255Param)"\000", 8);
            long fl = (g_undo.kind ? 1 : 0) | ((fr && trashDir > 0 && fr->dir == trashDir) ? 2 : 0) | (g_showPerms ? 8 : 0);
            if (fr && fn_selcount(fr) == 1) for (int k = 0; k < fr->n; k++) if (fr->it[k].selected && (fr->it[k].type == 0x616C6973 || (fr->it[k].flags & 0x8000))) fl |= 4;
            LZFinderState(fr ? fn_selcount(fr) | ((fr->view | (fr->popup ? 8 : 0) | ((fr->sortCol + 1) << 4)) << 8) | (fl << 16) : 0); }       /* what the kernel's menus enable by */
        if (dragWin && !Button()) e.what = 2;                                              /* the button came up: the drop, whether or not a mouse-up event was queued */
        else if (!WaitNextEvent(0xFFFF, &e, 0, 0) || !e.what) {                              /* idle: nothing queued, so a window can go without an update racing its disposal */
            { static void* lastFront; void* fw = FrontWindow(); if (fw != lastFront) { lastFront = fw; fn_savelist(0, 0); } }       /* a different window came to the front */
            { static UInt32 lastKeep; FnWin* kf = fn_find(FrontWindow()); if (kf && TickCount() - lastKeep > 120 && !Button()) { lastKeep = TickCount(); fn_savewin(kf); } }   /* the front window's scroll, kept every couple of seconds (only a change is written) */
            if (g_closeAll && TickCount() - g_closeTick >= 14) {                                  /* the next window goes: the front one first, then the one behind it */
                FnWin* cf = fn_find(FrontWindow());
                if (!cf) for (int k = 0; k < FN_WINS && !cf; k++) if (g_fw[k].w) cf = &g_fw[k];
                if (cf) { if (g_ren.f) fn_ren_end(); fn_close(cf); g_closeTick = TickCount(); } else g_closeAll = 0;
                { int any = 0; for (int k = 0; k < FN_WINS; k++) if (g_fw[k].w) any = 1; if (!any) g_closeAll = 0; }
            }
            continue;
        }
        if (e.what == 15 && (e.message == FCMD('d','u','p','d') || e.message == FCMD('d','m','o','d') || e.message == FCMD('d','c','l','k') || e.message == FCMD('a','o','p','n') || e.message == FCMD('d','o','p','n') || e.message == FCMD('d','s','a','l') || e.message == FCMD('d','t','a','b'))) { dk_event((unsigned)e.message, &e); continue; }   /* the desktop */
        if (e.what == 15 && (e.message >> 24) < 0x80) { if (g_ren.f) fn_ren_commit(); g_pend.f = 0; fn_command((unsigned)e.message); continue; }       /* a menu command from the kernel's bar */
        if (e.what == 15 && (e.message >> 24) == 0xFB) {                                   /* the wheel: three notches' worth per click, up is positive */
            FnWin* f = fn_find(FrontWindow());
            if (f) fn_setscroll(f, f->scroll - (short)(e.message & 0xFFFF) * 24);
            continue;
        }
        if ((e.what == 3 || e.what == 5) && g_ren.f) { fn_ren_key(&e); continue; }                                  /* the edit box has the keyboard */
        if ((e.what == 3 || e.what == 5) && !dragWin) { FnWin* kf = fn_find(FrontWindow()); if (kf && !kf->popup) fn_key(kf, &e); continue; }       /* keyDown, autoKey */
        if (e.what == 2 && sbWin) { sbWin = 0; continue; }
        if (e.what == 2 && dragWin) {                                                       /* mouse up: drop the icon where the pointer is, and keep that in the catalog */
            Point cur; SetPort(dragWin->w); GetMouse(&cur);
            short dh = (short)(cur.h - dragFrom.h), dv = (short)(cur.v - dragFrom.v);
            {   /* over another Finder window, or a folder icon in this one: a Drag Manager drop moves the items there (Option copies) */
                Point g = cur; LocalToGlobal(&g); void* hit = 0; short hp = FindWindow(g, &hit); FnWin* tw = (hp == 3 || hp == 4 || hp == 5 || hp == 7) ? fn_find(hit) : 0;
                int copy = (dragMods & 0x0800) != 0;
                if (tw && tw->view != 1) {                                                                 /* onto an application's icon: it opens the document (it is started if it is not running) */
                    Point tl = g; SetPort(tw->w); GlobalToLocal(&tl); int ti = fn_hit(tw, tl);
                    if (ti >= 0 && !tw->it[ti].isDir && tw->it[ti].type == 0x4150504C && !(tw == dragWin && tw->it[ti].selected)) {
                        for (int k = 0; k < dragWin->n; k++) { FnItem* it = &dragWin->it[k];
                            if (it->selected && !it->isDir && it->type != 0x4150504C) { LZFileOp(dragWin->vref, dragWin->dir, (ConstStr255Param)it->name, 17 | ((long)tw->it[ti].id << 8)); break; } }
                        dragWin = 0; continue; }
                }
                if (tw && tw != dragWin) { Point tl = g; SetPort(tw->w); GlobalToLocal(&tl); int ti = fn_hit(tw, tl); long dd = (ti >= 0 && tw->it[ti].isDir) ? tw->it[ti].id : tw->dir;
                    fn_drop(dragWin, tw, dd, copy); dragWin = 0; continue; }
                if (hp == 0 && LZDeskHit(g.h, g.v) == 0 && g.v > 20) {   /* bare desktop: the items move into the Desktop Folder, at the drop point */
                    int did = 0;
                    for (int k = 0; k < dragWin->n; k++) { FnItem* it = &dragWin->it[k]; if (!it->selected || it->depth) continue;
                        if (LZFileOp(dragWin->vref, dragWin->dir, (ConstStr255Param)it->name, 13 | ((long)(unsigned short)g.h << 8) | ((long)(unsigned short)(g.v + 40 * did) << 24)) == 0) did++; }
                    if (did) { fn_load(dragWin); fn_layout(dragWin); fn_inval(dragWin); }
                    dragWin = 0; continue; }
                if (hp == 0 && LZDeskHit(g.h, g.v) == 1) { fn_command(FCMD('t','r','s','h')); dragWin = 0; continue; }   /* onto the desktop's Trash icon */
                if (tw == dragWin && dragWin->view != 1) { int ti = fn_hit(dragWin, cur); if (ti >= 0 && ti != dragItem && dragWin->it[ti].isDir && !dragWin->it[ti].selected) { fn_drop(dragWin, dragWin, dragWin->it[ti].id, copy); dragWin = 0; continue; } }
                SetPort(dragWin->w);
            }
            if (dh > 3 || dh < -3 || dv > 3 || dv < -3) {
                short nh = (short)(dragH + dh), nv = (short)(dragV + dv);
                if (nh < 32) nh = 32;
                if (nv < 0) nv = 0;
                g_pend.f = 0;
                short mdh = (short)(nh - dragH), mdv = (short)(nv - dragV);              /* the whole selection moves by what the grabbed icon moved */
                for (int k = 0; k < dragWin->n; k++) {
                    FnItem* it = &dragWin->it[k];
                    if (k != dragItem && !(it->selected && dragWin->it[dragItem].selected)) continue;
                    short oh, ov; fn_pos(dragWin, k, &oh, &ov);
                    it->h = (short)(oh + mdh); it->v = (short)(ov + mdv);
                    if (it->h < 32) it->h = 32;
                    if (it->v < 0) it->v = 0;
                    fn_saveloc(it);
                }
                fn_std(dragWin); fn_inval(dragWin);
            } else if (dragWin->view == 2 && dragItem >= 0 && dragItem < dragWin->n) {                    /* as Buttons: a click that did not move the button presses it - it opens */
                FnItem* it = &dragWin->it[dragItem];
                if (it->isDir) fn_openv(it->vref, it->id, (ConstStr255Param)it->name);
                else LZOpenFile(it->pdir, (ConstStr255Param)it->name, it->id, it->type);
            }
            dragWin = 0; continue;
        }
        if (e.what == 6) { FnWin* f = fn_find((void*)(long)e.message); if (f) { BeginUpdate(f->w); fn_draw(f); EndUpdate(f->w); } }
        else if (e.what == 1) {
            void* hit = 0; short part = FindWindow(e.where, &hit);
            FnWin* f = fn_find(hit);
            if (g_ren.f) {                                                                 /* a click in the edit box moves the caret; any other click ends the editing first */
                if (f == g_ren.f && part == 3) {
                    Point lp = e.where; SetPort(f->w); GlobalToLocal(&lp); Rect bx; short tx, ty; fn_ren_box(f, g_ren.idx, &bx, &tx, &ty);
                    if (lp.h >= bx.left && lp.h < bx.right && lp.v >= bx.top && lp.v < bx.bottom) { int c = 0; while (c < g_ren.len && tx + fn_tw(g_ren.buf, c + 1) - (fn_tw(g_ren.buf, c + 1) - fn_tw(g_ren.buf, c)) / 2 <= lp.h) c++; g_ren.caret = c; g_ren.all = 0; fn_inval(f); continue; }
                }
                if (!fn_ren_commit()) continue;
            }
            g_pend.f = 0;
            if (!f) continue;
            if (part == 5) {                                                               /* the resize box: the window follows the pointer, then the bar and the grid are laid out again */
                if (FrontWindow() != f->w) SelectWindow(f->w);
                Rect lim = { 120, 140, 700, 1000 }; long sz = GrowWindow(f->w, e.where, &lim);
                if (sz) { SizeWindow(f->w, (short)(sz & 0xFFFF), (short)(sz >> 16), 1); fn_layout(f); fn_savewin(f); }
            }
            else if (part == 7 || part == 8) { if (FrontWindow() != f->w) SelectWindow(f->w); if (TrackBox(f->w, e.where, part)) { ZoomWindow(f->w, part, 1); fn_layout(f); fn_savewin(f); } }   /* the zoom box */
            else if (part == 20) { if (TrackBox(f->w, e.where, part)) { LZShadeWindow(f->w); fn_layout(f); } }                                                  /* the window-shade box */
            else if (part == 6) { if (TrackGoAway(f->w, e.where)) fn_close(f); }
            else if (part == 4) {
                if (!f->popup && f->w == titleWin && e.when - titleTick < 30 && LZShadeOnDoubleClick()) { titleWin = 0; if (FrontWindow() != f->w) SelectWindow(f->w); LZShadeWindow(f->w); fn_layout(f); fn_savewin(f); continue; }   /* a double-click on the title bar collapses the window, as its shade box does */
                titleWin = f->w; titleTick = e.when;
                if (FrontWindow() != f->w) SelectWindow(f->w);
                if (f->popup) {                                                              /* a pop-up window's tab */
                    Point s0 = e.where; SetPort(f->w); GlobalToLocal(&s0); int mode = 0; short h0 = (short)(fn_gleft(f) - 1), dxs = 0;   /* mode 1: slide along the edge, 2: pulled out */
                    while (Button()) {
                        Point c; SetPort(f->w); GetMouse(&c); int dx = c.h - s0.h, dy = c.v - s0.v;
                        if (!mode) {
                            if (dx > 5 || dx < -5 || dy > 5 || dy < -5) {
                                if (f->popup == 2 || dy < -5) mode = 2;                  /* raised: any pull makes it a window; docked: only pulling up does */
                                else if (dx > 5 || dx < -5) mode = 1;
                                else if (dy > 5) mode = 3;                               /* pushing a docked tab down goes nowhere */
                            }
                        }
                        if (mode == 2) break;
                        if (mode == 1 && dx != dxs) { dxs = (short)dx; short sh = (short)(LZScreenSize() & 0xFFFF); MoveWindow(f->w, (short)(h0 + dx), (short)(sh - 20), 0); }
                    }
                    if (mode == 1 || mode == 3) { fn_savewin(f); continue; }
                    if (!mode) { if (f->popup == 1) fn_popup(f); else fn_popdown(f); fn_savewin(f); continue; }
                    { Point m; SetPort(f->w); GetMouse(&m); LocalToGlobal(&m);               /* pulled out: unroll if docked, put the title bar under the pointer and carry on dragging */
                      int docked = fn_rolled(f);
                      if (docked) LZShadeWindow(f->w);
                      f->popup = 0; LZTabLook(f->w, 0); fn_layout(f);
                      if (docked) MoveWindow(f->w, (short)(m.h - (e.where.h - h0)), (short)(m.v - 10), 0);
                      e.where = m; }
                }
                DragWindow(f->w, e.where, &drag); fn_savewin(f); }       /* a click on the title bar of a window behind brings it forward, then drags it */
            else if (part == 3) {
                SelectWindow(f->w);
                Point lp = e.where; SetPort(f->w); GlobalToLocal(&lp);
                if (e.modifiers & 0x1000 /* controlKey: the right button */) { fn_context(f, e.where, lp); continue; }
                { long c = 0; short cp = FindControl(lp, f->w, &c);
                  if (cp && f->hbar && c == f->hbar) {                                         /* the horizontal bar */
                      sbWin = f; sbH = 1; sbPart = cp; sbStartH = lp.h; sbStartVal = f->scrollX; sbLast = TickCount();
                      if (cp != 129) { int step = (cp == 22 || cp == 23) ? fn_vieww(f) - 12 : 12; fn_setscrollx(f, f->scrollX + ((cp == 20 || cp == 22) ? -step : step)); sbLast = TickCount() + 24; }
                      continue; }
                  if (cp && c == f->vbar) {                                                    /* the scroll bar: step now, then keep going while held */
                      sbH = 0; sbWin = f; sbPart = cp; sbStartV = lp.v; sbStartVal = f->scroll; sbLast = TickCount();
                      if (cp != 129) { int step = (cp == 22 || cp == 23) ? fn_viewh(f) - (f->view == 1 ? LV_ROWH : 12) : (f->view == 1 ? LV_ROWH : 12); fn_setscroll(f, f->scroll + ((cp == 20 || cp == 22) ? -step : step)); sbLast = TickCount() + 24; }
                      continue; } }
                if (f->view == 1) {                                                           /* the list: header sorts, triangle expands, rows select and open */
                    int zone, r = lv_hit(f, lp, &zone);
                    if (zone == 1) {
                        f->sortCol = (short)r; fn_load(f); fn_sortitems(f, g_colCmd[r]); f->scroll = 0; fn_setscroll(f, 0); fn_inval(f); continue;
                    }
                    if (zone == 2) { if (f->it[r].expanded) fn_collapse(f, r); else fn_expand(f, r); fn_setscroll(f, f->scroll); fn_inval(f); continue; }
                    if (r >= 0 && f->w == lastWin && r == lastItem && e.when - lastTick < 30) {   /* a double-click opens */
                        FnItem* it = &f->it[r];
                        if (it->isDir) fn_openv(it->vref, it->id, (ConstStr255Param)it->name);
                        else LZOpenFile(it->pdir, (ConstStr255Param)it->name, it->id, it->type);
                        lastItem = -2; continue;
                    }
                    int wasSel = r >= 0 && f->it[r].selected && fn_selcount(f) == 1;
                    lastWin = f->w; lastItem = r; lastTick = e.when;
                    if (wasSel && !(e.modifiers & 0x0200) && zone == 0) { g_pend.f = f; g_pend.idx = r; g_pend.when = e.when; }          /* a click on the name of the one selected item, waiting to be a rename */
                    if (r >= 0 && (e.modifiers & 0x0200)) { f->it[r].selected ^= 1; f->sel = r; fn_inval(f); }
                    else if (r >= 0 && !f->it[r].selected) { fn_selectonly(f, r); fn_inval(f); }
                    else if (r < 0 && fn_selcount(f)) { fn_selectonly(f, -1); fn_inval(f); }
                    continue;
                }
                int i = fn_hit(f, lp);
                if (f->view != 2 && i >= 0 && f->w == lastWin && i == lastItem && e.when - lastTick < 30) {        /* double-click: a folder opens in a window of its own */
                    if (f->it[i].isDir) fn_openv(f->it[i].vref, f->it[i].id, (ConstStr255Param)f->it[i].name);
                    else LZOpenFile(f->it[i].pdir, (ConstStr255Param)f->it[i].name, f->it[i].id, f->it[i].type);   /* the system's own rules apply: Trash, creator, system files */
                    lastItem = -2; continue;
                }
                int wasSel = i >= 0 && f->view != 2 && f->it[i].selected && fn_selcount(f) == 1;
                lastWin = f->w; lastItem = i; lastTick = e.when;
                if (wasSel && !(e.modifiers & 0x0200)) { short ih, iv; fn_pos(f, i, &ih, &iv); iv = (short)(iv - f->scroll); if (lp.v >= iv + 32) { g_pend.f = f; g_pend.idx = i; g_pend.when = e.when; } }   /* the name's strip: a slow second click renames */
                if (i >= 0 && (e.modifiers & 0x0200 /* shiftKey */)) { f->it[i].selected ^= 1; f->sel = i; fn_inval(f); }   /* shift-click toggles one */
                else if (i >= 0 && !f->it[i].selected) { fn_selectonly(f, i); fn_inval(f); }
                else if (i < 0 && fn_selcount(f)) { fn_selectonly(f, -1); fn_inval(f); }
                if (i >= 0) { dragWin = f; dragMods = e.modifiers; dragItem = i; dragFrom = lp; fn_pos(f, i, &dragH, &dragV); }   /* the drag runs on the events that follow: mouse-up ends it */
            }
        }
    }
    return 0;
}

static int counter;                                  /* .bss */
static int table[4] = { 1, 2, 3, 4 };                /* .data */
static const unsigned char hello[] = "\x18USER: hello from ring 3\n";

static int spinner(long n) {
    unsigned char msg[3] = { 2, (unsigned char)('A' + n), '\n' };
    for (int round = 0; round < 3; round++) {
        UInt32 t0 = TickCount();
        while (TickCount() - t0 < 12) { }                /* a busy wait: only the timer can take the CPU from this */
        DebugStr((ConstStr255Param)msg);
    }
    return 0;
}

/* ---- fork writes: both forks of a new file are written, closed, opened again and read back ---- */
static int forks_test(void) {
    short v = LZGetBootVRef(); int ok = 0; short r = 0; long n; char buf[16];
    if (HCreate(v, 2, (ConstStr255Param)"\x05ZFork", 0x4D414353, 0x54455854) == 0) ok |= 1;
    if (HOpenDF(v, 2, (ConstStr255Param)"\x05ZFork", 3, &r) == 0) { n = 5; if (FSWrite(r, &n, "Hello") == 0 && n == 5) ok |= 2; FSClose(r); }
    if (HOpenRF(v, 2, (ConstStr255Param)"\x05ZFork", 3, &r) == 0) { n = 6; if (FSWrite(r, &n, "RSRC!!") == 0 && n == 6) ok |= 4; FSClose(r); }
    if (HOpenDF(v, 2, (ConstStr255Param)"\x05ZFork", 1, &r) == 0) {
        long eof = 0; if (GetEOF(r, &eof) == 0 && eof == 5) ok |= 8;
        n = 5; if (FSRead(r, &n, buf) == 0 && buf[0] == 'H' && buf[4] == 'o') ok |= 16;
        if (SetFPos(r, 1, 1) == 0) { long pos = 0; n = 2; if (FSRead(r, &n, buf) == 0 && buf[0] == 'e' && buf[1] == 'l' && GetFPos(r, &pos) == 0 && pos == 3) ok |= 32; }
        FSClose(r);
    }
    if (HOpenRF(v, 2, (ConstStr255Param)"\x05ZFork", 1, &r) == 0) { n = 6; if (FSRead(r, &n, buf) == 0 && buf[0] == 'R' && buf[5] == '!') ok |= 64; FSClose(r); }
    if (HDelete(v, 2, (ConstStr255Param)"\x05ZFork") == 0) ok |= 128;
    return ok;
}

/* ---- the FSSpec calls and volume info: make a spec, create, write, move into a folder, delete ---- */
typedef struct { short vRefNum; int parID; unsigned char name[256]; } SpecT;
typedef struct { char head[40]; unsigned char* namePtr; short vRefNum; short volIndex; char gap[4]; unsigned vAlBlkSiz; unsigned vNmAlBlks; char tail[48]; } VolPB;   /* the HParamBlockRec's volumeParam, 112 bytes */
extern short FSMakeFSSpec(short vRefNum, long dirID, ConstStr255Param name, SpecT* spec);
extern short FSpCreate(const SpecT* spec, unsigned long creator, unsigned long type, short script);
extern short FSpDelete(const SpecT* spec);
extern short FSpCatMove(const SpecT* spec, const SpecT* dest);
extern short FSpOpenDF(const SpecT* spec, char perm, short* ref);
extern short PBHGetVInfoSync(void* pb);
static int fsspec_test(void) {
    short v = LZGetBootVRef(); int ok = 0; short r = 0; long n; char buf[8]; SpecT f, d, moved;
    if (FSMakeFSSpec(v, 2, (ConstStr255Param)"\x06ZSpecF", &f) == -43 && f.parID == 2 && f.name[0] == 6) ok |= 1;    /* not there yet: fnfErr, spec filled in */
    if (FSpCreate(&f, 0x4D414353, 0x54455854, 0) == 0 && FSMakeFSSpec(v, 2, (ConstStr255Param)"\x06ZSpecF", &f) == 0) ok |= 2;
    if (FSpOpenDF(&f, 3, &r) == 0) { n = 3; if (FSWrite(r, &n, "abc") == 0 && n == 3) ok |= 4; FSClose(r); }
    if (DirCreate(v, 2, (ConstStr255Param)"\x06ZSpecD", &n) == 0 && FSMakeFSSpec(v, 2, (ConstStr255Param)"\x06ZSpecD", &d) == 0) ok |= 8;
    if (FSpCatMove(&f, &d) == 0 && FSMakeFSSpec(v, d.parID == 2 ? 0 : 2, (ConstStr255Param)"\x06ZSpecF", &moved) == -43) ok |= 16;   /* gone from the root ... */
    { int i; for (i = 0; i < 6; i++) buf[i] = 0; }
    if (FSMakeFSSpec(v, (long)n, (ConstStr255Param)"\x06ZSpecF", &moved) == 0) {                                          /* ... and inside the folder */
        if (FSpOpenDF(&moved, 1, &r) == 0) { long c = 3; if (FSRead(r, &c, buf) == 0 && buf[0] == 'a' && buf[2] == 'c') ok |= 32; FSClose(r); }
        if (FSpDelete(&moved) == 0) ok |= 64;
    }
    if (FSpDelete(&d) == 0) ok |= 128;
    { VolPB pb; for (int i = 0; i < 40; i++) pb.head[i] = 0; pb.namePtr = 0; pb.vRefNum = v; pb.volIndex = 0; if (PBHGetVInfoSync(&pb) == 0 && pb.vAlBlkSiz > 0 && pb.vNmAlBlks > 0) ok |= 256; }
    return ok;
}

/* ---- the rest of the file layer: unique names, copy, delete a tree, FindFolder, and being told about changes ---- */
extern short LZCopyItem(short sv, long sd, ConstStr255Param name, short dv, long dd, ConstStr255Param newName);
extern short LZDeleteTree(short v, long dir, ConstStr255Param name);
extern short LZUniqueName(short v, long dir, ConstStr255Param base, unsigned char* out);
extern short FindFolder(short vRefNum, unsigned long type, unsigned char create, short* foundV, int* foundDir);
extern short LZWatchFS(void);
static int fslayer_test(void) {
    short v = LZGetBootVRef(); int ok = 0; long dir = 0; unsigned char u[40]; short fv = 0; int fd = 0;
    if (DirCreate(v, 2, (ConstStr255Param)"\x06ZTreeA", &dir) == 0 && HCreate(v, (long)dir, (ConstStr255Param)"\x01x", 0x4D414353, 0x54455854) == 0) ok |= 1;
    if (LZUniqueName(v, 2, (ConstStr255Param)"\x06ZTreeA", u) == 0 && u[0] > 6 && u[1] == 'Z') ok |= 2;                 /* taken: a variant comes back */
    if (LZCopyItem(v, 2, (ConstStr255Param)"\x06ZTreeA", v, 2, (ConstStr255Param)"\x06ZTreeB") == 0) ok |= 4;
    { long cd = 0; short r = 0; if (HOpenDF(v, 2, (ConstStr255Param)"\x06ZTreeB", 1, &r) != 0) {                          /* a folder is not a file ... */
        if (DirCreate(v, 2, (ConstStr255Param)"\x06ZTreeB", &cd) == -48) ok |= 8; } }                                      /* ... and the copy exists */
    if (LZCopyItem(v, 2, (ConstStr255Param)"\x06ZTreeA", v, 2, (ConstStr255Param)"\x06ZTreeB") == -48) ok |= 16;        /* no overwriting */
    if (LZDeleteTree(v, 2, (ConstStr255Param)"\x06ZTreeA") == 0 && LZDeleteTree(v, 2, (ConstStr255Param)"\x06ZTreeB") == 0) ok |= 32;
    if (FindFolder(v, 0x6D616373 /* 'macs' the System Folder */, 0, &fv, &fd) == 0 && fv == v && fd > 2) ok |= 64;
    if (LZWatchFS() == 0) {
        EventRecord e; HCreate(v, 2, (ConstStr255Param)"\x06ZWatch", 0x4D414353, 0x54455854);
        for (int i = 0; i < 8; i++) if (WaitNextEvent(-1, &e, 0, 0) && e.what == 15 && e.modifiers == 2) { ok |= 128; break; }
        HDelete(v, 2, (ConstStr255Param)"\x06ZWatch");
    }
    return ok;
}

/* ---- the Resource Manager: create a resource file, add resources, save, close, open again and read them back ---- */
static int resources_test(void) {
    short v = LZGetBootVRef(); int ok = 0;
    HCreateResFile(v, 2, (ConstStr255Param)"\x08ZResTest");
    short rf = HOpenResFile(v, 2, (ConstStr255Param)"\x08ZResTest", 3);
    if (rf > 0 && ResError() == 0) ok |= 1;
    char** a = NewHandle(5); char** b = NewHandle(3);
    if (a && b) {
        char* pa = *a; pa[0] = 'a'; pa[1] = 'l'; pa[2] = 'p'; pa[3] = 'h'; pa[4] = 'a';
        char* pb = *b; pb[0] = 'b'; pb[1] = 'e'; pb[2] = 't';
        AddResource(a, 0x54455854 /* TEXT */, 128, (ConstStr255Param)"\005First"); if (ResError() == 0) ok |= 2;
        AddResource(b, 0x53545223 /* STR# */, 7, (ConstStr255Param)"\x00"); if (ResError() == 0) ok |= 4;
        ChangedResource(a); WriteResource(a); UpdateResFile(rf); if (ResError() == 0) ok |= 8;
    }
    CloseResFile(rf);
    rf = HOpenResFile(v, 2, (ConstStr255Param)"\x08ZResTest", 1);
    if (rf > 0 && CountResources(0x54455854) == 1 && Count1Resources(0x53545223) == 1) ok |= 16;
    char** r = Get1Resource(0x54455854, 128);
    if (r && GetHandleSize(r) == 5 && (*r)[0] == 'a' && (*r)[4] == 'a') ok |= 32;
    short id = 0; RMType ty = 0; unsigned char nm[34];
    if (r) { GetResInfo(r, &id, &ty, nm); if (id == 128 && ty == 0x54455854 && nm[0] == 5 && nm[1] == 'F') ok |= 64; }
    char** s = GetResource(0x53545223, 7); if (s && GetHandleSize(s) == 3 && (*s)[1] == 'e') ok |= 128;
    if (Get1Resource(0x54455854, 999) == 0 && ResError() == resNotFound) ok |= 256;
    CloseResFile(rf);
    if (HDelete(v, 2, (ConstStr255Param)"\x08ZResTest") == 0) ok |= 512;
    return ok;
}

/* ---- the Thread Manager: two threads and the main one, all making progress ---- */
static volatile long g_ta, g_tb, g_tc, g_td, g_tstop;
static long thr_busy(long which) { while (!g_tstop) { if (which == 1) g_ta++; else g_tc++; } return 0; }          /* preemptive: never yields, only the timer takes the CPU */
static long thr_coop(long unused) { (void)unused; for (int i = 0; i < 50; i++) { g_tb++; YieldToAnyThread(); } while (!g_tstop) YieldToAnyThread(); return 0; }   /* cooperative: runs until it yields */
static long thr_sleeper(long unused) { (void)unused; while (!g_tstop) g_td++; return 0; }
static int threads_test(void) {
    int ok = 0; ThreadID a = 0, b = 0, c = 0, d = 0, me = 0;
    short ra = NewThread(kPreemptiveThread, thr_busy, 1, 32768, 0, 0, &a), rb = NewThread(kCooperativeThread, thr_coop, 0, 32768, 0, 0, &b), rc = NewThread(kPreemptiveThread, thr_busy, 2, 32768, 0, 0, &c);
    if (!ra && !rb && !rc && a && b && c && a != b && b != c) ok |= 1;
    GetCurrentThreadID(&me); if (me && me != a) ok |= 2;
    UInt32 t0 = TickCount();
    while (TickCount() - t0 < 120 && !(g_ta > 1000 && g_tc > 1000 && g_tb >= 50)) { }                              /* main spins too: three preemptive contexts share the CPU */
    if (g_ta > 1000 && g_tc > 1000) ok |= 4;                                                                         /* both busy threads ran though none yielded */
    if (g_tb >= 50) ok |= 8;                                                                                         /* the cooperative thread got its turns */
    NewThread(kPreemptiveThread, thr_sleeper, 0, 32768, 0, 0, &d);                                                  /* stop a thread, see it stand still, make it ready again, dispose it */
    t0 = TickCount(); while (TickCount() - t0 < 10) { }
    SetThreadState(d, kStoppedThreadState, kNoThreadID); long frozen = g_td; t0 = TickCount(); while (TickCount() - t0 < 10) { }
    if (g_td == frozen && frozen > 0) ok |= 16;
    SetThreadState(d, kReadyThreadState, kNoThreadID); t0 = TickCount(); while (TickCount() - t0 < 10) { }
    if (g_td > frozen) ok |= 32;
    DisposeThread(d, 0, 0); long gone = g_td; t0 = TickCount(); while (TickCount() - t0 < 10) { }
    if (g_td - gone < 3) ok |= 64;                                                                                   /* disposed: it counts no more (at most a slice's worth of drift) */
    g_tstop = 1;
    return ok;
}

int user_main(long mode) {
    if (mode % 1000 == 10) { if (mode / 1000 < 2) return (int)*(volatile long*)0xFFFFFFFF82000000ull; return window_app(); }
    if (mode >= 100 && mode < 1000) return spinner(mode - 100);
    if (mode == 9) return window_app();
    if (mode == 11) LZExit(files_test());
    if (mode == 13) return browser_app();
    if (mode == 14) return finder_app();
    if (mode == 17) LZExit(threads_test());
    if (mode == 18) LZExit(forks_test());
    if (mode == 19) LZExit(resources_test());
    if (mode == 20) LZExit(fsspec_test());
    if (mode == 21) LZExit(fslayer_test());
    if (mode == 12) LZExit(writes_test());
    switch (mode) {
        case 0: { DebugStr((ConstStr255Param)hello); UInt32 t = TickCount(); (void)t; LZExit(7); }
        case 1: return (int)*(volatile long*)0xFFFFFFFF82000000ull;
        case 15: { volatile int z = 0; return 100 / z; }                         /* divide by zero: an unexpected quit */
        case 16: __asm__ volatile("ud2"); return 0;                              /* illegal instruction: an unexpected quit */
        case 2: return (int)*(volatile long*)0x10000ull;
        case 3: *(volatile char*)0x8000000000ull = 1; return 0;
        case 4: DebugStr((ConstStr255Param)0xFFFFFFFF82000000ull); LZExit(9);
        case 5: { volatile unsigned char code[1] = { 0xC3 }; ((void (*)(void))(uintptr_t)code)(); return 0; }   /* deliberately running data: the NX test */
        case 6: *(volatile unsigned char*)(uintptr_t)user_main = 0x90; return 0;   /* deliberately writing code: the W^X test */
        case 7: *(volatile unsigned char*)(uintptr_t)hello = 0x90; return 0;   /* deliberately writing read-only data */
        case 8: { volatile int local[64]; for (int i = 0; i < 64; i++) local[i] = i; counter += local[63]; table[2] += counter; LZExit(table[2] - 63); }
        default: break;
    }
    ExitToShell();
    return 0;
}
