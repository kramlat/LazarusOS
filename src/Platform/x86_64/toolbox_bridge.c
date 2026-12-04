/*
 * toolbox_bridge.c - the Toolbox system calls for ring-3 processes (see include/Platform/UserToolbox.h)
 *
 * Every pointer a user process passes is checked to lie in its own address space and be mapped for it, and is copied in or out
 * with the kernel's explicit user-access bracket (SMAP). A window is named by a token that only the owner's table resolves.
 */
#include "Platform/UserToolbox.h"
#include "QuickDraw/QuickDraw.h"
#include <string.h>

extern WindowPtr NewWindow(void* wStorage, const Rect* boundsRect, ConstStr255Param title, Boolean visible, short procID,
                           WindowPtr behind, Boolean goAwayFlag, long refCon);
extern void DisposeWindow(WindowPtr w);
extern void ShowWindow(WindowPtr w);
extern void SelectWindow(WindowPtr w);
extern void BeginUpdate(WindowPtr w);
extern void EndUpdate(WindowPtr w);
extern short FindWindow(Point where, WindowPtr* which);
extern void DragWindow(WindowPtr w, Point start, const Rect* bounds);
extern Boolean TrackGoAway(WindowPtr w, Point pt);
extern WindowPtr FrontWindow(void);
extern void SetPort(GrafPtr p);
extern void EraseRect(const Rect* r);
extern void PaintRect(const Rect* r);
extern void FrameRect(const Rect* r);
extern void MoveTo(short h, short v);
extern void LineTo(short h, short v);
extern void DrawString(ConstStr255Param s);
extern void serial_puts(const char* s);

const char* const kUserToolboxNames[UT_COUNT - UT_FIRST] = {
    "NewWindow", "DisposeWindow", "ShowWindow", "SelectWindow", "SetPort",
    "EraseRect", "PaintRect", "FrameRect", "MoveTo", "LineTo", "DrawString",
    "BeginUpdate", "EndUpdate", "GetNextEvent", "WaitNextEvent", "FindWindow", "DragWindow", "TrackGoAway"
};

/* ---- the user's memory, safely ------------------------------------------------------------------------------------- */
static int CopyIn(void* dst, uint64_t src, size_t n) {
    if (!UserMode_RangeOK(src, n)) return 0;
    UserMode_UserAccess(1); memcpy(dst, (const void*)(uintptr_t)src, n); UserMode_UserAccess(0);
    return 1;
}
static int CopyOut(uint64_t dst, const void* src, size_t n) {
    if (!UserMode_RangeOK(dst, n)) return 0;
    UserMode_UserAccess(1); memcpy((void*)(uintptr_t)dst, src, n); UserMode_UserAccess(0);
    return 1;
}
/* a Pascal string from user memory (length byte first) */
static int CopyInPString(unsigned char* dst, uint64_t src) {
    unsigned char n;
    if (!CopyIn(&n, src, 1)) return 0;
    dst[0] = n;
    return n == 0 || CopyIn(dst + 1, src + 1, n);
}

/* ---- tokens ---------------------------------------------------------------------------------------------------------- */
static WindowPtr Resolve(UserToolbox* tb, long token) {
    long i = token - UT_TOKEN_BASE;
    if (i < 0 || i >= UT_MAX_WINDOWS) return NULL;
    return tb->win[i];
}
static long TokenOf(UserToolbox* tb, WindowPtr w) {
    for (int i = 0; i < UT_MAX_WINDOWS; i++) if (tb->win[i] == w) return UT_TOKEN_BASE + i;
    return 0;
}

/* ---- events for a process -------------------------------------------------------------------------------------------- */
static void Post(UserToolbox* tb, const EventRecord* e) {
    int next = (tb->tail + 1) % UT_QUEUE;
    if (next == tb->head) return;                        /* full: the event is dropped, as a classic queue does */
    tb->q[tb->tail] = *e;
    tb->tail = next;
}

static Boolean Take(UserToolbox* tb, unsigned mask, EventRecord* out) {
    for (int i = tb->head; i != tb->tail; i = (i + 1) % UT_QUEUE) {
        if (mask & (1u << tb->q[i].what)) {
            *out = tb->q[i];
            for (int j = i; j != tb->head; j = (j + UT_QUEUE - 1) % UT_QUEUE) tb->q[j] = tb->q[(j + UT_QUEUE - 1) % UT_QUEUE];
            tb->head = (tb->head + 1) % UT_QUEUE;
            return true;
        }
    }
    return false;
}

static UserToolbox* OwnerOf(WindowPtr w, long* tokenOut) {
    if (!w) return NULL;
    for (int p = 1; p <= 16; p++) {
        UserToolbox* tb = UserMode_ToolboxOfPid(p);
        if (!tb) continue;
        long t = TokenOf(tb, w);
        if (t) { if (tokenOut) *tokenOut = t; return tb; }
    }
    return NULL;
}

/* The kernel's event dispatcher offers every event here first: one for a user process's window goes to its queue. The event's
 * window pointer is replaced by the owner's token (the process never sees the kernel's). */
Boolean UserToolbox_RouteEvent(EventRecord* e) {
    long token = 0;
    UserToolbox* tb = NULL;
    EventRecord copy = *e;
    switch (e->what) {
        case 6:    /* updateEvt */
        case 8: {  /* activateEvt */
            tb = OwnerOf((WindowPtr)(uintptr_t)e->message, &token);
            if (tb) copy.message = (unsigned long)token | (e->what == 8 ? 0 : 0);
            break;
        }
        case 1: {  /* mouseDown */
            WindowPtr hit = NULL;
            short part = FindWindow(e->where, &hit);
            if (part == 0 /* inDesk */ || part == 1 /* inMenuBar */ || !hit) return false;
            tb = OwnerOf(hit, &token);
            break;
        }
        default: {                                       /* keys and the rest go to the front window's owner */
            if (e->what != 3 && e->what != 5) return false;      /* keyDown, autoKey */
            tb = OwnerOf(FrontWindow(), &token);
            break;
        }
    }
    if (!tb) return false;
    Post(tb, &copy);
    return true;
}

void UserToolbox_ProcessExit(UserToolbox* tb) {
    for (int i = 0; i < UT_MAX_WINDOWS; i++)
        if (tb->win[i]) { DisposeWindow(tb->win[i]); tb->win[i] = NULL; }
    tb->head = tb->tail = 0; tb->port = NULL;
}

/* ---- the calls --------------------------------------------------------------------------------------------------------- */
long UserToolbox_Call(UserToolbox* tb, int nr, long* f) {
    long a0 = f[1], a1 = f[2], a2 = f[3], a3 = f[4], a4 = f[5], a5 = f[6];
    (void)a5;
    switch (nr) {
        case UT_NEWWINDOW: {                              /* (storage, bounds, title, visible, procID, behind, goAway, refCon) */
            Rect r; unsigned char title[256];
            if (!CopyIn(&r, (uint64_t)a1, sizeof r)) return 0;
            if (a2 && !CopyInPString(title, (uint64_t)a2)) return 0;
            if (!a2) title[0] = 0;
            uint64_t sp = UserMode_CurrentUserRsp(f);          /* the 7th and 8th arguments are on the user's stack, above the return address */
            long goAway = 0, refCon = 0;
            if (!CopyIn(&goAway, sp + 8, 8) || !CopyIn(&refCon, sp + 16, 8)) return 0;
            int slot = -1;
            for (int i = 0; i < UT_MAX_WINDOWS; i++) if (!tb->win[i]) { slot = i; break; }
            if (slot < 0) return 0;
            WindowPtr w = NewWindow(NULL, &r, title, (Boolean)(a3 & 0xFF), (short)a4, (WindowPtr)-1, (Boolean)(goAway & 0xFF), refCon);
            if (!w) return 0;
            tb->win[slot] = w;
            tb->port = w;
            if (a3 & 0xFF) { EventRecord u; memset(&u, 0, sizeof u); u.what = 6; u.message = UT_TOKEN_BASE + slot; Post(tb, &u); }   /* a new visible window needs its first draw */
            return UT_TOKEN_BASE + slot;
        }
        case UT_DISPOSEWINDOW: {
            WindowPtr w = Resolve(tb, a0); if (!w) return -1;
            for (int i = 0; i < UT_MAX_WINDOWS; i++) if (tb->win[i] == w) tb->win[i] = NULL;
            if (tb->port == w) tb->port = NULL;
            DisposeWindow(w);
            return 0;
        }
        case UT_SHOWWINDOW:   { WindowPtr w = Resolve(tb, a0); if (!w) return -1; ShowWindow(w); { EventRecord u; memset(&u, 0, sizeof u); u.what = 6; u.message = a0; Post(tb, &u); } return 0; }
        case UT_SELECTWINDOW: { WindowPtr w = Resolve(tb, a0); if (!w) return -1; SelectWindow(w); return 0; }
        case UT_SETPORT:      { WindowPtr w = Resolve(tb, a0); if (!w) return -1; tb->port = w; SetPort((GrafPtr)w); return 0; }
        case UT_ERASERECT: case UT_PAINTRECT: case UT_FRAMERECT: {
            Rect r;
            if (!tb->port || !CopyIn(&r, (uint64_t)a0, sizeof r)) return -1;
            SetPort((GrafPtr)tb->port);
            if (nr == UT_ERASERECT) EraseRect(&r); else if (nr == UT_PAINTRECT) PaintRect(&r); else FrameRect(&r);
            return 0;
        }
        case UT_MOVETO: if (!tb->port) return -1; SetPort((GrafPtr)tb->port); MoveTo((short)a0, (short)a1); return 0;
        case UT_LINETO: if (!tb->port) return -1; SetPort((GrafPtr)tb->port); LineTo((short)a0, (short)a1); return 0;
        case UT_DRAWSTRING: {
            unsigned char s[256];
            if (!tb->port || !CopyInPString(s, (uint64_t)a0)) return -1;
            SetPort((GrafPtr)tb->port); DrawString(s);
            return 0;
        }
        case UT_BEGINUPDATE: { WindowPtr w = Resolve(tb, a0); if (!w) return -1; BeginUpdate(w); tb->port = w; SetPort((GrafPtr)w); return 0; }
        case UT_ENDUPDATE:   { WindowPtr w = Resolve(tb, a0); if (!w) return -1; EndUpdate(w); return 0; }
        case UT_GETNEXTEVENT: case UT_WAITNEXTEVENT: {         /* (mask, EventRecord*, [sleep, mouseRgn]) */
            EventRecord e;
            Boolean got = Take(tb, (unsigned)a0, &e);
            if (!got && nr == UT_WAITNEXTEVENT) UserMode_YieldProcess();       /* nothing for it: let others run */
            if (!got) { memset(&e, 0, sizeof e); }
            if (!CopyOut((uint64_t)a1, &e, sizeof e)) return -1;
            return got;
        }
        case UT_FINDWINDOW: {                                  /* (point packed as v<<16|h, WindowPtr*) */
            Point pt; pt.v = (short)(a0 & 0xFFFF); pt.h = (short)((a0 >> 16) & 0xFFFF);      /* a Point is {v, h}: v is the low half */
            WindowPtr hit = NULL;
            short part = FindWindow(pt, &hit);
            long token = (hit && Resolve(tb, TokenOf(tb, hit)) == hit) ? TokenOf(tb, hit) : 0;      /* only a window of its own is named */
            if (a1 && !CopyOut((uint64_t)a1, &token, sizeof token)) return -1;
            return part;
        }
        case UT_DRAGWINDOW: {                                  /* (window, start point packed, bounds*) */
            WindowPtr w = Resolve(tb, a0); Rect b; Point st;
            if (!w || !CopyIn(&b, (uint64_t)a2, sizeof b)) return -1;
            st.v = (short)(a1 & 0xFFFF); st.h = (short)((a1 >> 16) & 0xFFFF);
            DragWindow(w, st, &b);
            return 0;
        }
        case UT_TRACKGOAWAY: {
            WindowPtr w = Resolve(tb, a0); Point st;
            if (!w) return 0;
            st.v = (short)(a1 & 0xFFFF); st.h = (short)((a1 >> 16) & 0xFFFF);
            return TrackGoAway(w, st);
        }
        default: return -38;
    }
}
