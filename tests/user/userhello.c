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
 *   100+n - a spinner: busy-waits on TickCount (never yielding) and prints the letter A+n, three times, then exits
 */
#include "SystemTypes.h"

extern void   ExitToShell(void);
extern void   LZExit(int status);
extern void   DebugStr(ConstStr255Param s);
extern UInt32 TickCount(void);

extern void* NewWindow(void* storage, const Rect* bounds, ConstStr255Param title, Boolean visible, short procID, void* behind, Boolean goAway, long refCon);
extern void  DisposeWindow(void* w);
extern void  SelectWindow(void* w);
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
extern short PBGetCatInfoSync(CInfoPBPtr pb);
extern short HOpenDF(short vRefNum, long dirID, ConstStr255Param name, char perm, short* ref);
extern short FSRead(short ref, long* count, void* buf);
extern short FSClose(short ref);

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
extern short HCreate(short vRefNum, long dirID, ConstStr255Param name, unsigned long creator, unsigned long type);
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
extern short TrackControl(long ctl, Point start, void* action);
extern void GetMouse(Point* p);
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

int user_main(long mode) {
    if (mode % 1000 == 10) { if (mode / 1000 < 2) return (int)*(volatile long*)0xFFFFFFFF82000000ull; return window_app(); }
    if (mode >= 100 && mode < 1000) return spinner(mode - 100);
    if (mode == 9) return window_app();
    if (mode == 11) LZExit(files_test());
    if (mode == 12) LZExit(writes_test());
    switch (mode) {
        case 0: { DebugStr((ConstStr255Param)hello); UInt32 t = TickCount(); (void)t; LZExit(7); }
        case 1: return (int)*(volatile long*)0xFFFFFFFF82000000ull;
        case 2: return (int)*(volatile long*)0x10000ull;
        case 3: *(volatile char*)0x8000000000ull = 1; return 0;
        case 4: DebugStr((ConstStr255Param)0xFFFFFFFF82000000ull); LZExit(9);
        case 5: { volatile unsigned char code[1] = { 0xC3 }; ((void (*)(void))code)(); return 0; }
        case 6: *(volatile unsigned char*)user_main = 0x90; return 0;
        case 7: *(volatile unsigned char*)hello = 0x90; return 0;
        case 8: { volatile int local[64]; for (int i = 0; i < 64; i++) local[i] = i; counter += local[63]; table[2] += counter; LZExit(table[2] - 63); }
    }
    ExitToShell();
    return 0;
}
