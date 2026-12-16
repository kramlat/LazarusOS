/* clipping_window.c - a clipping opened in the Finder: a plain window showing only what it holds.
 * The picture, text or sound is read from the file's resource fork (the payload and its 'drag' list, see clipping.c). There is no
 * header bar, no details and no scroll bar. The content can be dragged out like the Scrapbook's items: onto the desktop or a folder
 * it becomes a new clipping, onto a program's window it is handed over. */
#include "Finder/clipping_window.h"
#include "Finder/clipping.h"
#include "Finder/Icon/icon_types.h"
#include "FS/vfs.h"
#include "ResourceMgr/ResourceMgr.h"
#include "MemoryMgr/MemoryManager.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDrawConstants.h"
#include "FontManager/FontManager.h"
#include "FontManager/FontTypes.h"
#include "WindowManager/WindowManager.h"
#include "EventManager/EventManager.h"
#include "EventManager/EventGlobals.h"
#include "EventManager/ModernInput.h"
#include "SoundManager/SoundManager.h"
#include "ProcessMgr/ProcessMgr.h"
#include "Image/ImageMem.h"
#include "System71StdLib.h"
#include "PS2Controller.h"
#include "main.h"
#include "System71StdLib.h"
#include <string.h>

#define kMaxClipWindows 8
#define kMaxFork (8 * 1024 * 1024)
#define kMaxPictW 480
#define kMaxPictH 360
#define kTextW 320
#define kTextMaxH 240
#define kLineH 14
#define kPad 6
#define kDragSlop 4

typedef struct {
    WindowPtr win;
    UInt32 flavor;           /* 'TEXT', 'PICT' or 'snd ' */
    Handle data;             /* the payload */
    long len;                /* its size (the handle's own size is rounded up) */
} ClipWin;

static ClipWin gClip[kMaxClipWindows];

static unsigned rd16(const unsigned char* p) { return (unsigned)p[0] << 8 | p[1]; }
static unsigned long rd32(const unsigned char* p) { return (unsigned long)p[0] << 24 | (unsigned long)p[1] << 16 | (unsigned long)p[2] << 8 | p[3]; }

/* The first picture, text or sound in a resource fork held in memory: a new handle, and its flavor. */
static Handle payload_of(const unsigned char* f, long n, UInt32* flavor, long* outLen) {
    if (n < 30) return NULL;
    unsigned long dataOff = rd32(f), mapOff = rd32(f + 4);
    if (mapOff + 30 > (unsigned long)n) return NULL;
    const unsigned char* m = f + mapOff;
    const unsigned char* tl = m + rd16(m + 24);
    if (tl + 2 > f + n) return NULL;
    unsigned types = rd16(tl) + 1u;
    for (unsigned i = 0; i < types; i++) {
        const unsigned char* t = tl + 2 + i * 8;
        if (t + 8 > f + n) return NULL;
        UInt32 type = (UInt32)rd32(t);
        if (type != FOURCC('T','E','X','T') && type != FOURCC('P','I','C','T') && type != FOURCC('s','n','d',' ')) continue;
        const unsigned char* ref = tl + rd16(t + 6);
        if (ref + 12 > f + n) return NULL;
        unsigned long off = dataOff + (rd32(ref + 4) & 0x00FFFFFFu);
        if (off + 4 > (unsigned long)n) return NULL;
        unsigned long len = rd32(f + off);
        if (len == 0 || off + 4 + len > (unsigned long)n) return NULL;
        Handle h = NewHandle((Size)len);
        if (!h) return NULL;
        memcpy(*h, f + off + 4, len);
        *flavor = type; *outLen = (long)len;
        return h;
    }
    return NULL;
}

static Handle read_clipping(VRefNum vref, DirID dir, const char* name, UInt32* flavor, long* len) {
    CatEntry ce;
    if (!VFS_Lookup(vref, dir, name, &ce) || ce.kind == kNodeDir) return NULL;
    VFSFile* fh = VFS_OpenFile(vref, ce.id, true);
    if (!fh) return NULL;
    uint32_t size = VFS_GetFileSize(fh);
    Handle h = NULL;
    if (size >= 30 && size <= kMaxFork) {
        unsigned char* f = Img_Malloc(size);
        if (f) {
            uint32_t got = 0;
            if (VFS_ReadFile(fh, f, size, &got) && got == size) h = payload_of(f, (long)size, flavor, len);
            Img_Free(f);
        }
    }
    VFS_CloseFile(fh);
    return h;
}

static ClipWin* find_window(WindowPtr w) {
    for (int i = 0; i < kMaxClipWindows; i++) if (w && gClip[i].win == w) return &gClip[i];
    return NULL;
}

/* How many lines the text takes at this width, and (when draw) the lines themselves, broken at spaces. */
static int text_lines(const char* s, long n, short width, short left, short top, Boolean draw) {
    int lines = 0; long i = 0;
    while (i < n) {
        long start = i, lastSpace = -1; short w = 0;
        while (i < n && s[i] != '\r' && s[i] != '\n') {
            short cw = CharWidth((short)(unsigned char)s[i]);
            if (w + cw > width && i > start) { if (lastSpace > start) i = lastSpace + 1; break; }
            if (s[i] == ' ') lastSpace = i;
            w = (short)(w + cw); i++;
        }
        if (draw) {
            Str255 ln; long cnt = i - start; if (cnt > 255) cnt = 255;
            ln[0] = (unsigned char)cnt; memcpy(&ln[1], s + start, (size_t)cnt);
            MoveTo(left, (short)(top + lines * kLineH + 10)); DrawString(ln);
        }
        lines++;
        while (i < n && (s[i] == '\r' || s[i] == '\n')) { if (s[i] == '\r' || s[i] == '\n') { i++; break; } }
    }
    return lines;
}

static void draw_content(ClipWin* c) {
    Rect r = c->win->port.portRect;
    SetPort((GrafPtr)c->win);
    ForeColor(33); BackColor(30);
    EraseRect(&r);
    if (c->flavor == FOURCC('P','I','C','T')) {
        DrawPicture((PicHandle)c->data, &r);
    } else if (c->flavor == FOURCC('T','E','X','T')) {
        ForeColor(33); TextFont(geneva); TextSize(10); TextFace(0);
        HLock(c->data);
        text_lines(*c->data, c->len, (short)(r.right - r.left - 2 * kPad), (short)(r.left + kPad), (short)(r.top + kPad), true);
        HUnlock(c->data);
    } else {
        FileKind fk; memset(&fk, 0, sizeof fk); fk.type = kClipSound; fk.creator = kClippingCreator;
        IconHandle ih; memset(&ih, 0, sizeof ih);
        if (Icon_ResolveForNode(&fk, &ih) && ih.fam) Icon_Draw32(&ih, (r.left + r.right) / 2 - 16, (r.top + r.bottom) / 2 - 16, false);
    }
}

Boolean ClippingWindow_Open(VRefNum vref, DirID dir, const char* name) {
    UInt32 flavor = 0; long dlen = 0;
    Handle h = read_clipping(vref, dir, name, &flavor, &dlen);
    if (!h) return false;
    ClipWin* slot = NULL;
    for (int i = 0; i < kMaxClipWindows && !slot; i++) if (!gClip[i].win) slot = &gClip[i];
    if (!slot) { DisposeHandle(h); return false; }

    short w, hgt;
    if (flavor == FOURCC('P','I','C','T')) {                         /* the picture's own frame, fitted into a sensible size */
        const unsigned char* p = (const unsigned char*)*h;
        long pw = (long)rd16(p + 8) - (long)rd16(p + 4), ph = (long)rd16(p + 6) - (long)rd16(p + 2);
        if (pw < 16) pw = 16;
        if (ph < 16) ph = 16;
        if (pw > kMaxPictW) { ph = ph * kMaxPictW / pw; pw = kMaxPictW; }
        if (ph > kMaxPictH) { pw = pw * kMaxPictH / ph; ph = kMaxPictH; }
        w = (short)pw; hgt = (short)ph;
    } else if (flavor == FOURCC('T','E','X','T')) {
        w = kTextW; hgt = kTextMaxH;
    } else {
        w = 80; hgt = 64;
    }
    int n = 0; for (int i = 0; i < kMaxClipWindows; i++) if (gClip[i].win) n++;
    Rect box; SetRect(&box, (short)(90 + 20 * n), (short)(70 + 20 * n), (short)(90 + 20 * n + w), (short)(70 + 20 * n + hgt));
    Str255 title; size_t len = strlen(name); if (len > 200) len = 200;
    title[0] = (unsigned char)len; memcpy(&title[1], name, len);
    WindowPtr win = NewWindow(NULL, &box, title, false, documentProc, (WindowPtr)-1L, true, 0);
    if (!win) { DisposeHandle(h); return false; }
    slot->win = win; slot->flavor = flavor; slot->data = h; slot->len = dlen;
    SetPort((GrafPtr)win);
    if (flavor == FOURCC('T','E','X','T')) {                         /* the height the text takes, measured in the window's own port */
        ForeColor(33); TextFont(geneva); TextSize(10); TextFace(0);
        HLock(h);
        int lines = text_lines(*h, dlen, (short)(kTextW - 2 * kPad), 0, 0, false);
        HUnlock(h);
        short th = (short)(lines * kLineH + 2 * kPad);
        if (th < kTextMaxH) SizeWindow(win, kTextW, th, false);
    }
    draw_content(slot);
    ShowWindow(win);
    /* the Window Manager repaints a new window's content after this first draw: an update that comes after it paints it again */
    { Rect pr = win->port.portRect; InvalRect(&pr); PostEvent(updateEvt, (unsigned long)(uintptr_t)win); }
    return true;
}

void ClippingWindow_WindowClosed(WindowPtr window) {
    ClipWin* c = find_window(window);
    if (!c) return;
    DisposeHandle(c->data);
    c->win = NULL; c->data = NULL;
}

/* A press in the content: a drag takes the content out as a clipping; a click on a sound plays it. */
static void press(ClipWin* c, Point where) {
    while ((gCurrentButtons & 1) != 0) {
        ProcessModernInput();
        Point cur; GetMouse(&cur);
        if (cur.h - where.h > kDragSlop || where.h - cur.h > kDragSlop || cur.v - where.v > kDragSlop || where.v - cur.v > kDragSlop) {
            Rect g = c->win->port.portRect;
            SetPort((GrafPtr)c->win);
            Point tl = { g.top, g.left }, br = { g.bottom, g.right };
            LocalToGlobal(&tl); LocalToGlobal(&br);
            Rect dragBox; SetRect(&dragBox, tl.h, tl.v, br.h, br.v);
            if (dragBox.right - dragBox.left > 96) dragBox.right = (short)(dragBox.left + 96);
            if (dragBox.bottom - dragBox.top > 96) dragBox.bottom = (short)(dragBox.top + 96);
            HLock(c->data);
            Clipping_DragOut(c->flavor, &dragBox, *c->data, c->len);
            HUnlock(c->data);
            return;
        }
    }
    if (c->flavor == FOURCC('s','n','d',' ')) SndPlay(NULL, (SndListHandle)c->data, true);
}

Boolean ClippingWindow_HandleEvent(EventRecord* event) {
    if (!event) return false;
    if (event->what == updateEvt) {
        ClipWin* c = find_window((WindowPtr)(uintptr_t)event->message);
        if (!c) return false;
        BeginUpdate(c->win);
        draw_content(c);
        EndUpdate(c->win);
        return true;
    }
    if (event->what != mouseDown) return false;
    WindowPtr w; short part = FindWindow(event->where, &w);
    ClipWin* c = find_window(w);
    if (!c) return false;
    switch (part) {
        case inContent: {
            if (FrontWindow() != w) SelectWindow(w);
            SetPort((GrafPtr)w);
            Point where = event->where;
            press(c, where);
            break;
        }
        case inDrag: DragWindow(w, event->where, &qd.screenBits.bounds); break;
        case inGoAway: if (TrackGoAway(w, event->where)) DisposeWindow(w); break;
        default: break;
    }
    return true;
}
