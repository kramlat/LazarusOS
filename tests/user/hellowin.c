/* HelloWin: the smallest ring-3 application - a window that says hello, closed by its go-away box. It is the proof for the
 * application launcher (an LO64 PEF as the data fork of an 'APPL' file); `make SEED_HELLO=1` puts it in Applications. */
#include "SystemTypes.h"

extern void* NewWindow(void* storage, const Rect* bounds, ConstStr255Param title, Boolean visible, short procID, void* behind, Boolean goAway, long refCon);
extern void  DisposeWindow(void* w);
extern void  SelectWindow(void* w);
extern void  SetPort(void* w);
extern void  EraseRect(const Rect* r);
extern void  MoveTo(short h, short v);
extern void  DrawString(ConstStr255Param s);
extern void  BeginUpdate(void* w);
extern void  EndUpdate(void* w);
extern Boolean WaitNextEvent(short mask, EventRecord* e, long sleep, void* rgn);
extern short FindWindow(Point pt, void** w);
extern void  DragWindow(void* w, Point start, const Rect* bounds);
extern Boolean TrackGoAway(void* w, Point start);
extern void GlobalToLocal(Point* pt);
extern long TENew(const Rect* dest, const Rect* view);
extern void TESetText(const void* text, long len, long te);
extern long LZTEGetText(long te, void* buf, long max);
extern void TEKey(short key, long te);
extern void TEClick(Point pt, Boolean extend, long te);
extern void TEUpdate(const Rect* r, long te);
extern void TEActivate(long te);
extern void TEIdle(long te);
extern void TESetSelect(long start, long end, long te);
extern short LZStandardGetFile(const unsigned long* types, short n, StandardFileReply* reply);

int user_main(long arg) {
    (void)arg;
    Rect bounds = { 120, 140, 240, 400 }, drag = { 30, 0, 700, 1000 }, all = { 0, 0, 120, 260 };
    void* w = NewWindow(0, &bounds, (ConstStr255Param)"\x08HelloWin", 1, 0, (void*)-1, 1, 0);
    if (!w) return 1;
    Rect tv = { 30, 10, 110, 250 };
    SetPort(w);
    long te = TENew(&tv, &tv);
    if (te) { TESetText("Hello from an application!", 26, te); TEActivate(te); TESetSelect(26, 26, te); }
    for (;;) {
        EventRecord e;
        if (te) TEIdle(te);
        if (!WaitNextEvent(0xFFFF, &e, 0, 0) || !e.what) continue;
        if (e.what == 3 && (e.message & 0xFF) == 'o' && (e.modifiers & 0x100)) {           /* Command-O: Standard File */
            unsigned long types[1] = { FOURCC('T','E','X','T') }; StandardFileReply r;
            LZStandardGetFile(types, 1, &r);
            SetPort(w); EraseRect(&all); MoveTo(10, 20);
            if (r.sfGood) DrawString((ConstStr255Param)r.sfFile.name); else DrawString((ConstStr255Param)"\x09" "cancelled");
            if (te) TEUpdate(&tv, te);
        }
        else if (e.what == 3 && te) { TEKey((short)(e.message & 0xFF), te); SetPort(w); EraseRect(&tv); TEUpdate(&tv, te); }   /* keyDown */
        else if (e.what == 6) { BeginUpdate(w); SetPort(w); EraseRect(&all); MoveTo(10, 20); DrawString((ConstStr255Param)"\x08" "TextEdit:"); if (te) TEUpdate(&tv, te); EndUpdate(w); }
        else if (e.what == 1) {
            void* hit = 0; short part = FindWindow(e.where, &hit);
            if (part == 6) { if (TrackGoAway(w, e.where)) break; }
            else if (part == 4) DragWindow(w, e.where, &drag);
            else if (part == 3) { SelectWindow(w); if (te) { Point lp = e.where; SetPort(w); GlobalToLocal(&lp); TEClick(lp, 0, te); } }
        }
    }
    DisposeWindow(w);
    return 0;
}
