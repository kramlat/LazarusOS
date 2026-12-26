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
#include "Platform/x86_64/uicheck.h"
#include "main.h"
#include "ProcessMgr/ProcessMgr.h"
#include "DeskManager/DeskManager.h"
#include "EventManager/ModernInput.h"
#include "PS2Controller.h"
#include "QuickDraw/QDRegions.h"
#include "SystemInternal.h"
#include "TimeManager/TimeBase.h"
static Boolean g_confirmDirty;                            /* the next dialog is the improper-shutdown one, with its own icon */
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

/* One Appearance push button: the control set draws the face (so it matches every other dialog and panel); the label goes on it. */
static void push_button(const Rect* r, const char* label, Boolean isDefault, Boolean pressed) {
    ThemeButtonDrawInfo info = { pressed ? kThemeStatePressed : kThemeStateActive, kThemeButtonOff, isDefault ? kThemeAdornmentDefault : kThemeAdornmentNone };
    DrawThemeButton(r, kThemePushButton, &info, NULL, NULL, NULL, 0);
    TextFont(0); TextSize(12); TextFace(0); ForeColor(blackColor);
    MoveTo((short)((r->left + r->right) / 2 - TextWidth(label, 0, (short)strlen(label)) / 2), (short)((r->top + r->bottom) / 2 + 4));
    DrawText(label, 0, (short)strlen(label));
}

static void ok_rect(Rect* r, const char* okLabel) { SetRect(r, ok_left(okLabel), H - 40, W - 14, H - 14); }
static void cancel_rect(Rect* r, const char* okLabel) { short ol = ok_left(okLabel); SetRect(r, ol - 86, H - 40, ol - 10, H - 14); }

/* pressed: 1 = OK is held down, 2 = Cancel is. */
static void draw_buttons(const char* okLabel, const char* cancelLabel, int pressed) {
    Rect r;
    ok_rect(&r, okLabel); push_button(&r, okLabel, true, pressed == 1);                   /* OK is the default button */
    if (cancelLabel) { cancel_rect(&r, okLabel); push_button(&r, cancelLabel, false, pressed == 2); }   /* an alert has only OK */
}

static void draw(WindowPtr w, const char* msg, const char* okLabel, const char* cancelLabel) {
    Rect all = w->port.portRect; EraseRect(&all);
    TextFont(0); TextSize(12); TextFace(0); ForeColor(blackColor);
    draw_message(msg);
    {   /* the Note alert icon: this dialog informs and offers, it does not warn */


        IconHandle ih; memset(&ih, 0, sizeof ih); ih.fam = g_confirmDirty ? IconSys_AlertDirtyStartup() : g_confirmStop ? IconSys_AlertStop() : IconSys_AlertNote();
        Icon_Draw32(&ih, 18, 18, false);
    }
    draw_buttons(okLabel, cancelLabel, 0);
}
Boolean Finder_ConfirmDirtyStartup(const char* message, const char* okLabel, const char* cancelLabel) { g_confirmDirty = true; Boolean r = Finder_Confirm(message, okLabel, cancelLabel); g_confirmDirty = false; return r; }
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
    int held = 0, lastShown = 0;                                                  /* the button the pointer went down on, while it is down */
    uint32_t start = TickCount();
    while (!done && TickCount() - start < 60 * 300) {
        UICheck_Waiting();                                                        /* waiting for a person is not a hang; with nobody able to answer, it is the end */
        SystemTask(); EventPumpYield(); UpdateCursorDisplay();
        Point m; GetMouse(&m); GlobalToLocal(&m);
        {   /* Return and Enter are the default button, Escape the other one (an alert, with only OK, takes either) */
            EventRecord ev;
            while (GetNextEvent(keyDownMask, &ev)) {
                char c = (char)(ev.message & charCodeMask);
                if (c == '\r' || c == 3) { ok = true; done = true; }
                else if (c == 0x1B) { ok = cancelLabel ? false : true; done = true; }
            }
            if (done) break;
        }
        Boolean down = (GetMouseButtons() & 1) != 0;
        Rect okR, caR; ok_rect(&okR, okLabel); cancel_rect(&caR, okLabel);
        int over = PtInRect(m, &okR) ? 1 : (cancelLabel && PtInRect(m, &caR)) ? 2 : 0;
        if (down && !wasDown && over) held = over;
        if (held) {
            int showing = (down && over == held) ? held : 0;      /* it pops back out when the pointer leaves it */
            if (showing != lastShown) { draw_buttons(okLabel, cancelLabel, showing); hal_framebuffer_present(); lastShown = showing; }
            if (!down) { if (over == held) { ok = (held == 1); done = true; } held = 0; lastShown = 0; }
        }
        wasDown = down;
    }
    DisposeWindow(w);
    SetPort(keep);
    FlushEvents(mDownMask | mUpMask | keyDownMask, 0);
    hal_framebuffer_present();
    return ok;
}
