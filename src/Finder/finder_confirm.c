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
#include "DeskManager/DeskManagerCore.h"
#include "Platform/x86_64/hal_boot.h"
#include "Platform/x86_64/ps2.h"
#include "main.h"
#include "DeskManager/DeskManager.h"
#include "EventManager/ModernInput.h"
#include "PS2Controller.h"
#include "ProcessMgr/ProcessMgr.h"
#include "QuickDraw/QDRegions.h"
#include "SystemInternal.h"
#include "TimeManager/TimeBase.h"
static Boolean g_confirmStop;                              /* the next dialog shows the Stop icon: an error, not a note */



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

/* The OK button is as wide as its label needs (76 at least): the left edge of it, and so the right edge of Cancel plus 10. */
static short ok_left(const char* okLabel) {
    short w = (short)(TextWidth(okLabel, 0, (short)strlen(okLabel)) + 24);
    return (short)(W - 14 - (w < 76 ? 76 : w));
}

static void draw(WindowPtr w, const char* msg, const char* okLabel, const char* cancelLabel) {
    Rect all = w->port.portRect; EraseRect(&all);
    TextFont(0); TextSize(12); TextFace(0); ForeColor(blackColor);
    draw_message(msg);
    {   /* the Note alert icon: this dialog informs and offers, it does not warn */


        IconHandle ih; memset(&ih, 0, sizeof ih); ih.fam = g_confirmStop ? IconSys_AlertStop() : IconSys_AlertNote();
        Icon_Draw32(&ih, 18, 18, false);
    }
    Rect r;
    short ol = ok_left(okLabel);
    SetRect(&r, ol, H - 40, W - 14, H - 14); FrameRect(&r); InsetRect(&r, -3, -3); FrameRect(&r);   /* OK is the default button */
    MoveTo((short)((ol + W - 14) / 2 - TextWidth(okLabel, 0, (short)strlen(okLabel)) / 2), H - 22); DrawText(okLabel, 0, (short)strlen(okLabel));
    if (cancelLabel) {   /* an alert has only OK */
        SetRect(&r, ol - 86, H - 40, ol - 10, H - 14); FrameRect(&r);
        MoveTo((short)(ol - 48 - TextWidth(cancelLabel, 0, (short)strlen(cancelLabel)) / 2), H - 22); DrawText(cancelLabel, 0, (short)strlen(cancelLabel));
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
            short ol = ok_left(okLabel);
            if (m.h >= ol - 3 && m.h < W - 11) { ok = true; done = true; }
            else if (cancelLabel && m.h >= ol - 86 && m.h < ol - 10) { done = true; }
        }
        wasDown = down;
    }
    DisposeWindow(w);
    SetPort(keep);
    FlushEvents(mDownMask | mUpMask | keyDownMask, 0);
    hal_framebuffer_present();
    return ok;
}
