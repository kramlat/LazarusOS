/* shutdown_check.c - see Finder/shutdown_check.h. */
#include <stdbool.h>
#include "Finder/shutdown_check.h"
#include "Finder/finder_confirm.h"
#include "SoundManager/SoundManager.h"
#include "StartupScreen/BootScreen.h"
#include "QuickDraw/QuickDraw.h"
#include "Finder/desktop_manager.h"
#include "MenuManager/MenuManager.h"
#include "PatternMgr/pattern_manager.h"
#include "main.h"
#include "Platform/x86_64/hal_boot.h"
#include "ProcessMgr/AppLauncher.h"
#include "FS/vfs.h"
#include "FS/vfs_ops.h"
#include "SystemTypes.h"

static const char kFile[] = "Shutdown Check";
static bool g_improper, g_asked, g_wantFirstAid, g_offered;

void ShutdownCheck_Begin(void) {
    VRefNum v = VFS_GetBootVRef(); CatEntry e; FileID id;
    if (VFS_Lookup(v, 2, kFile, &e)) { g_improper = true; return; }          /* left from the last session: it did not end properly */
    if (VFS_CreateFile(v, 2, kFile, FOURCC('p','r','e','f'), FOURCC('M','A','C','S'), &id))
        VFS_SetCatEntryInfo(v, id, FOURCC('p','r','e','f'), FOURCC('M','A','C','S'), kFinderFlagHidden);
}

void ShutdownCheck_Clean(void) {
    VRefNum v = VFS_GetBootVRef(); CatEntry e;
    if (VFS_Lookup(v, 2, kFile, &e)) VFS_Delete(v, e.id);
}

/* What the question is asked over: the desktop's pattern and wallpaper and an empty menu bar - no icons, no menus yet. */
static void paint_bare_desktop(void) {
    GrafPtr keep; GetPort(&keep);
    SetPort(QD_GetScreenPort());
    Pattern pat; PM_GetBackPat(&pat); BackPat(&pat);
    DrawDesktop();
    Rect bar; SetRect(&bar, 0, 0, (short)desk_width, 20);
    PenNormal(); ClipRect(&bar);                           /* the bar is painted the way the Menu Manager paints it */
    MenuBar_PaintBackground(&bar);
    { Rect all; SetRect(&all, 0, 0, (short)desk_width, (short)desk_height); ClipRect(&all); }
    hal_framebuffer_present();
    SetPort(keep);
}

/* The splash gives way to the bare desktop with the pointer, for a program that must be answered before the desktop loads (Login). */
void ShutdownCheck_BareDesktop(void) {
    BootScreen_Dismiss();
    paint_bare_desktop();
    InitCursor(); ShowCursor();
}

/* Before the desktop loads: the alert sounds and the dialog waits for an answer. */
void ShutdownCheck_Ask(void) {
    if (!g_improper || g_asked) return;
    g_asked = true;
    BootScreen_Dismiss();                                  /* the splash is gone; the desktop is not up yet */
    paint_bare_desktop();
    InitCursor(); ShowCursor();                            /* the pointer is there to answer with */
    SysBeep(1);
    g_wantFirstAid = Finder_ConfirmDirtyStartup("Your computer was not shut down properly. To avoid this, always choose Shut Down from the Special menu before turning the power off. Disk First Aid can check the disk for damage.",
                                    "Disk First Aid", "Continue");
}

/* From the main loop once the desktop is up: Disk First Aid, if that was the answer (once). */
void ShutdownCheck_Offer(void) {
    if (!g_wantFirstAid || g_offered) return;
    g_offered = true;
    VRefNum v = VFS_GetBootVRef(); CatEntry apps, tools;
    if (VFS_Lookup(v, 2, "Applications", &apps) && VFS_Lookup(v, apps.id, "Disk Tools", &tools)) Finder_LaunchFragment(v, tools.id, "Disk First Aid");
}
