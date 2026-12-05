/* force_quit.c - Force Quit Applications: Command (Win) + Option (Alt) + Esc, from anywhere - the Finder included.
 *
 * A modal dialog lists what is running; choosing one and clicking Force Quit asks "are you sure" in a second modal
 * dialog, and only then ends it. A ring-3 application is ended as a process, a kernel application by closing its
 * windows. Force quitting the Finder starts a fresh one. Runs its own loop like Finder_Confirm. */
#include <string.h>
#define _FILE_DEFINED
#include "SystemTypes.h"
#include "System71StdLib.h"
#include "QuickDraw/QuickDraw.h"
#include "QuickDrawConstants.h"
#include "FontManager/FontManager.h"
#include "WindowManager/WindowManager.h"
#include "EventManager/EventManager.h"
#include "Finder/finder_confirm.h"
#include "Finder/app_list.h"

extern QDGlobals qd;
extern void SystemTask(void);
extern void EventPumpYield(void);
extern void UpdateCursorDisplay(void);
extern uint8_t GetMouseButtons(void);
extern void GetMouse(Point* pt);
extern void hal_framebuffer_present(void);
extern uint32_t TickCount(void);
extern int  UserMode_ListProcs(char names[][16], int* pids, int max);
extern void UserMode_Kill(int pid);
extern uint32_t UserMode_Spawn(const void* pef, uint32_t len, long arg, const char* name);
extern const char userhello_pef[], userhello_pef_end[];

static volatile int g_requested, g_open;
void ForceQuit_Request(void) { g_requested = 1; }

#define W 340
#define H 250
#define LIST_TOP 62
#define ROW 16
#define MAXE 24
typedef struct { char name[32]; int pid; } Entry;     /* pid > 0: a ring-3 process; 0: a kernel application */

static int collect(Entry* e) {
    int n = 0;
    char pn[8][16]; int pids[8];
    int k = UserMode_ListProcs(pn, pids, 8);
    for (int i = 0; i < k && n < MAXE; i++) {
        if (pn[i][0] == 't' || (pn[i][0] == 's' && pn[i][1] == 'p')) continue;          /* the self-test processes */
        strncpy(e[n].name, strcmp(pn[i], "finder") == 0 ? "Finder" : pn[i], 31); e[n].name[31] = 0; e[n].pid = pids[i]; n++;
    }
    const char* names[16]; int an = AppList_Running(names, 16);
    for (int i = 0; i < an && n < MAXE; i++) {
        if (strcmp(names[i], "Finder") == 0) continue;                                    /* the kernel Finder is the desktop: its ring-3 twin is listed */
        strncpy(e[n].name, names[i], 31); e[n].name[31] = 0; e[n].pid = 0; n++;
    }
    return n;
}

static void draw(WindowPtr w, const Entry* e, int n, int sel) {
    Rect all = w->port.portRect; EraseRect(&all);
    TextFont(0); TextSize(12); TextFace(1); ForeColor(blackColor);
    MoveTo(16, 24); DrawText("Force Quit Applications", 0, 23);
    TextFace(0);
    MoveTo(16, 42); DrawText("If an application is not responding, choose it", 0, 46);
    MoveTo(16, 56); DrawText("and click Force Quit.", 0, 21);
    Rect list; SetRect(&list, 16, LIST_TOP, W - 16, H - 52); FrameRect(&list);
    for (int i = 0; i < n; i++) {
        Rect row; SetRect(&row, list.left + 1, LIST_TOP + 1 + i * ROW, list.right - 1, LIST_TOP + 1 + (i + 1) * ROW);
        if (row.bottom > list.bottom) break;
        MoveTo(row.left + 6, row.bottom - 4); DrawText(e[i].name, 0, (short)strlen(e[i].name));
        if (i == sel) InvertRect(&row);
    }
    Rect r;
    SetRect(&r, W - 106, H - 40, W - 14, H - 14); FrameRect(&r); InsetRect(&r, -3, -3); if (sel >= 0) FrameRect(&r);   /* Force Quit, the default once something is chosen */
    MoveTo(W - 98, H - 22); DrawText("Force Quit", 0, 10);
    SetRect(&r, W - 190, H - 40, W - 120, H - 14); FrameRect(&r);
    MoveTo(W - 175, H - 22); DrawText("Cancel", 0, 6);
}

static void quit_entry(const Entry* e) {
    char msg[120];
    snprintf(msg, sizeof msg, "Are you sure you want to force quit \"%s\"? Any unsaved changes in it will be lost.", e->name);
    if (!Finder_Confirm(msg, "Force Quit", "Cancel")) return;
    if (e->pid > 0) {
        int isFinder = strcmp(e->name, "Finder") == 0;
        UserMode_Kill(e->pid);
        if (isFinder) UserMode_Spawn(userhello_pef, (uint32_t)(userhello_pef_end - userhello_pef), 14, "finder");   /* the Finder is always running */
    } else {
        AppList_ForceQuit(e->name);
    }
}

void ForceQuit_Tick(void) {
    if (!g_requested || g_open) return;
    g_requested = 0; g_open = 1;
    Entry e[MAXE]; int n = collect(e), sel = -1;
    Rect b; short left = ((short)qd.screenBits.bounds.right - W) / 2, top = ((short)qd.screenBits.bounds.bottom - H) / 3;
    SetRect(&b, left, top, left + W, top + H);
    static Str255 title; c2pstrcpy(title, "");
    WindowPtr w = NewWindow(NULL, &b, title, true, dBoxProc, (WindowPtr)-1L, false, 0);
    if (!w) { g_open = 0; return; }
    GrafPtr keep; GetPort(&keep); SetPort((GrafPtr)w);
    draw(w, e, n, sel); hal_framebuffer_present();
    Boolean done = false, wasDown = true;
    uint32_t start = TickCount();
    while (!done && TickCount() - start < 60 * 300) {
        SystemTask(); EventPumpYield(); UpdateCursorDisplay();
        Point m; GetMouse(&m); GlobalToLocal(&m);
        Boolean down = (GetMouseButtons() & 1) != 0;
        if (down && !wasDown) {
            if (m.h >= 17 && m.h < W - 17 && m.v > LIST_TOP && m.v < H - 52) {
                int i = (m.v - LIST_TOP - 1) / ROW;
                if (i >= 0 && i < n && i != sel) { sel = i; draw(w, e, n, sel); hal_framebuffer_present(); }
            } else if (m.v >= H - 42 && m.v < H - 12) {
                if (m.h >= W - 109 && m.h < W - 11) {
                    if (sel >= 0) {
                        SetPort(keep);                                   /* the confirmation is a window of its own */
                        quit_entry(&e[sel]);
                        SetPort((GrafPtr)w);
                        done = true;
                    }
                } else if (m.h >= W - 190 && m.h < W - 120) done = true;
            }
        }
        wasDown = down;
    }
    DisposeWindow(w);
    SetPort(keep);
    FlushEvents(mDownMask | mUpMask | keyDownMask, 0);
    hal_framebuffer_present();
    g_open = 0;
}
