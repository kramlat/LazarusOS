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

int user_main(long arg) {
    (void)arg;
    Rect bounds = { 120, 140, 240, 400 }, drag = { 30, 0, 700, 1000 }, all = { 0, 0, 120, 260 };
    void* w = NewWindow(0, &bounds, (ConstStr255Param)"\x08HelloWin", 1, 0, (void*)-1, 1, 0);
    if (!w) return 1;
    for (;;) {
        EventRecord e;
        if (!WaitNextEvent(0xFFFF, &e, 0, 0) || !e.what) continue;
        if (e.what == 6) { BeginUpdate(w); SetPort(w); EraseRect(&all); MoveTo(20, 50); DrawString((ConstStr255Param)"\x1A" "Hello from an application!"); EndUpdate(w); }
        else if (e.what == 1) {
            void* hit = 0; short part = FindWindow(e.where, &hit);
            if (part == 5) { if (TrackGoAway(w, e.where)) break; }
            else if (part == 4) DragWindow(w, e.where, &drag);
            else if (part == 3) SelectWindow(w);
        }
    }
    DisposeWindow(w);
    return 0;
}
