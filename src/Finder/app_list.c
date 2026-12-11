/* app_list.c - running applications for the Application menu (see app_list.h). */
#define _FILE_DEFINED
#include <string.h>
#include <stdio.h>
#include "SystemTypes.h"
#include "System71StdLib.h"
#include "Finder/app_list.h"
#include "ControlPanels/DesktopPatterns.h"
#include "MenuManager/MenuManager.h"
#include "WindowManager/WindowManager.h"

#define kAppMenuID ((short)0xBF97)
#define MAX_APPS 16
static const AppListEntry* g_apps[MAX_APPS];
static int g_count;

extern short CountMenuItems(MenuHandle);
extern WindowPtr FrontWindow(void);
extern Boolean IsFolderWindow(WindowPtr w);
extern void MenuAppIcon_SetName(const char* name);
extern void DrawMenuBar(void);
extern void DisableItem(MenuHandle theMenu, short item);
extern uint32_t TickCount(void);

void AppList_Register(const AppListEntry* e) { if (e && g_count < MAX_APPS) g_apps[g_count++] = e; }

/* ---- the Finder ---- */
static Boolean finder_owns(WindowPtr w) { return w && IsFolderWindow(w); }
static void finder_activate(void) { WindowPtr f = FrontWindow(); if (f && IsFolderWindow(f)) return; /* already forward */ }
static const AppListEntry kFinder = { "Finder", 0x464E4452u /* 'FNDR' */, 0, finder_owns, finder_activate };

/* ---- Desktop Patterns and the Control Strip panel: APPC, so they are processes ---- */
static Boolean dp_open(void) { return DesktopPatterns_GetWindow() != NULL; }
static Boolean dp_owns(WindowPtr w) { return w && w == DesktopPatterns_GetWindow(); }
static void dp_activate(void) { WindowPtr w = DesktopPatterns_GetWindow(); if (w) SelectWindow(w); }
static const AppListEntry kDesktopPatterns = { "Appearance", 0x41505043u /* 'APPC' */, dp_open, dp_owns, dp_activate };

extern WindowPtr MonitorsSound_GetWindow(void);
static Boolean ms_open(void) { return MonitorsSound_GetWindow() != NULL; }
static Boolean ms_owns(WindowPtr w) { return w && w == MonitorsSound_GetWindow(); }
static void ms_activate(void) { WindowPtr w = MonitorsSound_GetWindow(); if (w) SelectWindow(w); }
static const AppListEntry kMonitorsSound = { "Monitors & Sound", 0x41505043u, ms_open, ms_owns, ms_activate };

extern WindowPtr ControlStripPanel_GetWindow(void);
static Boolean cs_open(void) { return ControlStripPanel_GetWindow() != NULL; }
static Boolean cs_owns(WindowPtr w) { return w && w == ControlStripPanel_GetWindow(); }
static void cs_activate(void) { WindowPtr w = ControlStripPanel_GetWindow(); if (w) SelectWindow(w); }
static const AppListEntry kControlStrip = { "Control Strip", 0x41505043u, cs_open, cs_owns, cs_activate };

/* ---- the applications ---- */
extern Boolean SimpleText_IsRunning(void);
extern Boolean SimpleText_OwnsWindow(WindowPtr w);
extern void SimpleText_BringToFront(void);
static const AppListEntry kSimpleText = { "SimpleText", 0x4150504Cu /* 'APPL' */, SimpleText_IsRunning, SimpleText_OwnsWindow, SimpleText_BringToFront };

extern Boolean MacPaint_IsRunning(void);
extern WindowPtr gPaintWindow;
static Boolean mp_owns(WindowPtr w) { return w && w == gPaintWindow; }
static void mp_activate(void) { if (gPaintWindow) SelectWindow(gPaintWindow); }
static const AppListEntry kMacPaint = { "MacPaint", 0x4150504Cu, MacPaint_IsRunning, mp_owns, mp_activate };

void AppList_Init(void) {
    if (g_count) return;
    AppList_Register(&kFinder);
    AppList_Register(&kSimpleText); AppList_Register(&kMacPaint);
    AppList_Register(&kDesktopPatterns); AppList_Register(&kMonitorsSound); AppList_Register(&kControlStrip);
}

/* ---- the ring-3 applications: one entry for each process that was started from an application file ---- */
#include "Platform/UserToolbox.h"
extern int UserToolbox_RunningApps(UserToolbox** out, int max);
extern const char* UserToolbox_AppName(UserToolbox* tb);
extern void UserToolbox_ActivateApp(UserToolbox* tb);
extern UserToolbox* UserToolbox_OwnerOfFront(void);
extern void UserToolbox_AppFileOf(UserToolbox* tb, short* vref, long* id, unsigned long* creator);
static AppListEntry g_dynE[MAX_APPS]; static char g_dynName[MAX_APPS][32]; static const void* g_ctx;
const void* AppList_Context(void) { return g_ctx; }
static void dyn_activate(void) { UserToolbox_ActivateApp((UserToolbox*)g_ctx); }
static int dyn_entries(const AppListEntry** out, int room) {
    UserToolbox* t[MAX_APPS]; int n = UserToolbox_RunningApps(t, room < MAX_APPS ? room : MAX_APPS);
    for (int i = 0; i < n; i++) {
        snprintf(g_dynName[i], sizeof g_dynName[i], "%s", UserToolbox_AppName(t[i]));
        g_dynE[i].name = g_dynName[i]; g_dynE[i].type = 0x4150504Cu; g_dynE[i].isOpen = 0; g_dynE[i].ownsWindow = 0; g_dynE[i].activate = dyn_activate; g_dynE[i].ctx = t[i];
        out[i] = &g_dynE[i];
    }
    return n;
}
static int open_entries(const AppListEntry** out) {
    int n = 0;
    for (int i = 0; i < g_count; i++) if (!g_apps[i]->isOpen || g_apps[i]->isOpen()) out[n++] = g_apps[i];
    n += dyn_entries(out + n, MAX_APPS - n);
    return n;
}
Boolean AppList_AppFile(const char* name, short* vref, long* id, unsigned long* creator) {
    UserToolbox* t[MAX_APPS]; int n = UserToolbox_RunningApps(t, MAX_APPS);
    for (int i = 0; i < n; i++) if (strcmp(UserToolbox_AppName(t[i]), name) == 0) { UserToolbox_AppFileOf(t[i], vref, id, creator); return true; }
    return false;
}

/* Items: 1 Hide Others, 2 Show All, 3 a rule, then one item per running application. */
int AppList_Running(const char** names, int max) {
    const AppListEntry* e[MAX_APPS];
    int n = open_entries(e);
    int k = 0;
    for (int i = 0; i < n && k < max; i++) names[k++] = e[i]->name;
    return k;
}

void AppList_UpdateMenu(void) {
    AppList_Init();
    MenuHandle m = GetMenuHandle(kAppMenuID);
    if (!m) return;
    while (CountMenuItems(m) > 3) DeleteMenuItem(m, 4);
    const AppListEntry* open[MAX_APPS]; int n = open_entries(open);
    const char* front = AppList_FrontmostName();
    for (int i = 0; i < n; i++) {
        Str255 ps; size_t len = strlen(open[i]->name); ps[0] = (unsigned char)len; memcpy(&ps[1], open[i]->name, len);
        AppendMenu(m, ps);
        /* AppendMenu parses metacharacters; set the text again verbatim */
        SetMenuItemText(m, (short)(4 + i), ps);
        CheckItem(m, (short)(4 + i), front && strcmp(front, open[i]->name) == 0);
    }
    /* the palette's items, then the tear-off bar: a dashed line at the foot of the menu. Drag from the menu past it and the
     * list comes away as a palette. */
    {
        extern Boolean AppPalette_IsVisible(void), AppPalette_IsVertical(void), AppPalette_IsBig(void);
        const char* t[3] = { AppPalette_IsVisible() ? "Hide Application Palette" : "Show Application Palette",
                             AppPalette_IsVertical() ? "Palette as Row" : "Palette as Column",
                             AppPalette_IsBig() ? "Small Palette Icons" : "Large Palette Icons" };
        Str255 rule = { 2, '(', '-' };
        AppendMenu(m, rule);
        for (int k = 0; k < 3; k++) {
            Str255 ps; size_t len = strlen(t[k]); ps[0] = (unsigned char)len; memcpy(&ps[1], t[k], len);
            AppendMenu(m, ps); SetMenuItemText(m, (short)(5 + n + k), ps);
        }
        Str255 bar = { 21, '-',' ','-',' ','-',' ','-',' ','-',' ','-',' ','-',' ','-',' ','-',' ','-',' ','-' };
        AppendMenu(m, bar); SetMenuItemText(m, (short)(8 + n), bar); DisableItem(m, (short)(8 + n));
    }
}

void AppList_Choose(short item) {
    AppList_Init();
    if (item < 4) return;                                   /* Hide Others / Show All: not yet */
    const AppListEntry* open[MAX_APPS]; int n = open_entries(open);
    int idx = item - 4;
    if (idx >= 0 && idx < n && open[idx]->activate) { g_ctx = open[idx]->ctx; open[idx]->activate(); return; }
    {   /* the palette's items, after the applications and a rule */
        extern void AppPalette_Show(void), AppPalette_Hide(void), AppPalette_ToggleOrientation(void), AppPalette_ToggleIconSize(void);
        extern Boolean AppPalette_IsVisible(void);
        int k = item - (5 + n);
        if (k == 0) { if (AppPalette_IsVisible()) AppPalette_Hide(); else AppPalette_Show(); }
        else if (k == 1) AppPalette_ToggleOrientation();
        else if (k == 2) AppPalette_ToggleIconSize();
    }
}

const char* AppList_FrontmostName(void) {
    AppList_Init();
    WindowPtr w = FrontWindow();
    { UserToolbox* o = UserToolbox_OwnerOfFront(); if (o) { static char nm[32]; snprintf(nm, sizeof nm, "%s", UserToolbox_AppName(o)); return nm; } }
    if (w) for (int i = g_count - 1; i >= 0; i--) {
        if (g_apps[i]->ownsWindow && g_apps[i]->ownsWindow(w) && (!g_apps[i]->isOpen || g_apps[i]->isOpen())) return g_apps[i]->name;
    }
    return "Finder";
}

void AppList_Tick(void) {
    static uint32_t last; static const char* shown;
    uint32_t now = TickCount();
    if (now - last < 10) return;
    last = now;
    const char* f = AppList_FrontmostName();
    if (f != shown && (!shown || strcmp(shown, f) != 0)) { shown = f; MenuAppIcon_SetName(f); DrawMenuBar(); }
}

/* Force Quit for an application that lives in the kernel: its windows are closed. Returns true if it was running. */
Boolean AppList_ForceQuit(const char* name) {
    extern WindowPtr FrontWindow(void);
    extern void DisposeWindow(WindowPtr w);
    Boolean any = false;
    for (int i = 0; i < g_count; i++) {
        if (strcmp(g_apps[i]->name, name) != 0 || !g_apps[i]->ownsWindow) continue;
        if (g_apps[i]->isOpen && !g_apps[i]->isOpen()) continue;
        for (int guard = 0; guard < 64; guard++) {
            WindowPtr w = FrontWindow(), hit = NULL;
            for (; w; w = w->nextWindow) if (g_apps[i]->ownsWindow(w)) { hit = w; break; }
            if (!hit) break;
            DisposeWindow(hit); any = true;
        }
    }
    return any;
}
