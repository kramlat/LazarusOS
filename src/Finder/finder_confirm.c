/* finder_confirm.c - a small modal confirmation dialog for the Finder ("put it there for you?").
 * Runs its own loop, like GetColor and the menu tracker: it polls the mouse and keyboard, draws through
 * QuickDraw into its own window, and returns true for OK. */
#include <string.h>
#define _FILE_DEFINED
#include "SystemTypes.h"
#include "System71StdLib.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDrawConstants.h"
#include "FontManager/FontManager.h"
#include "WindowManager/WindowManager.h"
#include "EventManager/EventManager.h"
#include "Appearance/Appearance.h"
#include "Finder/finder_confirm.h"
#include "Finder/Icon/icon_system.h"
#include "Finder/Icon/icon_types.h"
static Boolean g_confirmStop;                              /* the next dialog shows the Stop icon: an error, not a note */

extern QDGlobals qd;
extern void SystemTask(void);
extern void EventPumpYield(void);
extern void UpdateCursorDisplay(void);
extern uint8_t GetMouseButtons(void);
extern void GetMouse(Point* pt);
extern void hal_framebuffer_present(void);
extern uint32_t TickCount(void);
extern void DrawTextUTF8(const char* utf8, short byteCount);

#define W 380
#define H 150
#define LINE 15

/* Draws the message wrapped to the dialog's width. */
static void draw_message(const char* msg) {
    short y = 28, x = 68, maxw = W - 68 - 16;                /* beside the note icon */
    const char* p = msg;
    while (*p) {
        const char* line = p; const char* lastBreak = NULL; short width = 0;
        const char* q = p;
        while (*q && *q != '\n') {
            width += CharWidth((short)(unsigned char)*q);
            if (*q == ' ') lastBreak = q;
            if (width > maxw && lastBreak) { q = lastBreak; break; }
            q++;
        }
        short n = (short)(q - line);
        MoveTo(x, y); DrawText(line, 0, n);
        y += LINE;
        p = q; while (*p == ' ' || *p == '\n') p++;
    }
}

static void draw(WindowPtr w, const char* msg, const char* okLabel, const char* cancelLabel) {
    Rect all = w->port.portRect; EraseRect(&all);
    TextFont(0); TextSize(12); TextFace(0); ForeColor(blackColor);
    draw_message(msg);
    {   /* the Note alert icon: this dialog informs and offers, it does not warn */
        extern const IconFamily* IconSys_AlertNote(void);
        extern const IconFamily* IconSys_AlertStop(void);
        IconHandle ih; memset(&ih, 0, sizeof ih); ih.fam = g_confirmStop ? IconSys_AlertStop() : IconSys_AlertNote();
        Icon_Draw32(&ih, 18, 18, false);
    }
    Rect r;
    SetRect(&r, W - 90, H - 40, W - 14, H - 14); FrameRect(&r); InsetRect(&r, -3, -3); FrameRect(&r);   /* OK is the default button */
    MoveTo((short)(W - 52 - TextWidth(okLabel, 0, (short)strlen(okLabel)) / 2), H - 22); DrawText(okLabel, 0, (short)strlen(okLabel));
    if (cancelLabel) {   /* an alert has only OK */
        SetRect(&r, W - 176, H - 40, W - 100, H - 14); FrameRect(&r);
        MoveTo((short)(W - 138 - TextWidth(cancelLabel, 0, (short)strlen(cancelLabel)) / 2), H - 22); DrawText(cancelLabel, 0, (short)strlen(cancelLabel));
    }
}
Boolean Finder_ErrorAlert(const char* message) { g_confirmStop = true; Boolean r = Finder_Confirm(message, "OK", (const char*)0); g_confirmStop = false; return r; }

Boolean Finder_Confirm(const char* message, const char* okLabel, const char* cancelLabel) {
    Rect b; short left = ((short)qd.screenBits.bounds.right - W) / 2, top = ((short)qd.screenBits.bounds.bottom - H) / 3;
    SetRect(&b, left, top, left + W, top + H);
    static Str255 title; c2pstrcpy(title, "");
    WindowPtr w = NewWindow(NULL, &b, title, true, dBoxProc, (WindowPtr)-1L, false, 0);
    if (!w) return false;
    GrafPtr keep; GetPort(&keep); SetPort((GrafPtr)w);
    draw(w, message, okLabel, cancelLabel);
    hal_framebuffer_present();

    Boolean ok = false, done = false, wasDown = true;
    uint32_t start = TickCount();
    while (!done && TickCount() - start < 60 * 300) {
        SystemTask(); EventPumpYield(); UpdateCursorDisplay();
        Point m; GetMouse(&m); GlobalToLocal(&m);
        Boolean down = (GetMouseButtons() & 1) != 0;
        if (down && !wasDown && m.v >= H - 42 && m.v < H - 12) {
            if (m.h >= W - 93 && m.h < W - 11) { ok = true; done = true; }
            else if (cancelLabel && m.h >= W - 176 && m.h < W - 100) { done = true; }
        }
        wasDown = down;
    }
    DisposeWindow(w);
    SetPort(keep);
    FlushEvents(mDownMask | mUpMask | keyDownMask, 0);
    hal_framebuffer_present();
    return ok;
}
