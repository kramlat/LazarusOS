/* cdev_registry.c - control panel registry and the boot-time APPC scan. See CdevRegistry.h. */
#include "ControlPanels/CdevRegistry.h"
#include "ControlPanels/labels_cdev.h"
#include "ControlPanels/apple_menu_options_cdev.h"
#include "ControlPanels/DesktopPatterns.h"
#include "ControlPanels/MonitorsSound.h"
#include "FS/vfs.h"
#include "ProcessMgr/AppLauncher.h"
#include "FS/hfs_types.h"
#include <string.h>
#include "WindowManager/WindowManager.h"
#include "QuickDraw/QuickDraw.h"
#include "ProcessMgr/ProcessMgr.h"
#include "ControlPanels/control_strip.h"
#include "ControlPanels/keyboard_cdev.h"
#include "ControlPanels/sound_cdev.h"
#include "Datetime/datetime_cdev.h"
#include "System71StdLib.h"
#include "ControlPanels/cdev_registry.h"
#include "ControlPanels/Keyboard.h"
#include "ControlPanels/Sound.h"



#define MAX_PANELS 32
typedef struct { char name[32]; CdevOpenProc open; bool onDisk; } Panel;
static Panel g_panels[MAX_PANELS];
static int g_count;

bool Cdev_IsPanelType(uint32_t t) { return t == kCdevAPPCType || t == kCdevType; }

void Cdev_Register(const char* name, CdevOpenProc openProc) {
    if (!name || !openProc) return;
    for (int i = 0; i < g_count; i++) {
        if (strcmp(g_panels[i].name, name) == 0) { g_panels[i].open = openProc; return; }
    }
    if (g_count >= MAX_PANELS) return;
    strncpy(g_panels[g_count].name, name, sizeof g_panels[0].name - 1);
    g_panels[g_count].open = openProc;
    g_panels[g_count].onDisk = false;
    g_count++;
}

static void register_builtins(void) {
    if (g_count) return;
    Cdev_Register("Appearance", OpenDesktopCdev);
    Cdev_Register("Monitors & Sound", OpenMonitorsSoundCdev);
    Cdev_Register("Date & Time", DateTimePanel_Open);
    Cdev_Register("Sound", SoundPanel_Open);
    Cdev_Register("Keyboard", KeyboardPanel_Open);
    Cdev_Register("Labels", LabelsPanel_Open);
    Cdev_Register("Apple Menu Options", AppleMenuOptionsPanel_Open);
    Cdev_Register("Control Strip", ControlStripPanel_Open);
}

/* A panel that is a fragment in System Folder:Control Panels (type 'APPC') runs as its own process. */
static bool open_fragment(const char* name) {
    VRefNum vref = VFS_GetBootVRef();
    CatEntry sys, cp, f;
    if (!VFS_Lookup(vref, 2, "System Folder", &sys) || !VFS_Lookup(vref, sys.id, "Control Panels", &cp)) return false;
    if (!VFS_Lookup(vref, cp.id, name, &f) || f.kind == kNodeDir || f.type != kCdevAPPCType) return false;
    return Finder_LaunchFragment(vref, cp.id, name);
}

bool Cdev_Open(const char* name) {
    if (open_fragment(name)) return true;
    register_builtins();
    for (int i = 0; i < g_count; i++) {
        if (strcmp(g_panels[i].name, name) == 0) {
            g_panels[i].open();
            /* the Window Manager repaints a new window's content after the panel's first draw (when the ring-3 Finder
             * opened it), so the panel is painted again by an update that comes after that */
            WindowPtr w = FrontWindow();
            if (w) { GrafPtr keep; GetPort(&keep); SetPort((GrafPtr)w); Rect pr = w->port.portRect; InvalRect(&pr); SetPort(keep); PostEvent(updateEvt, (unsigned long)(uintptr_t)w); }
            return true;
        }
    }
    return false;
}

int Cdev_ScanControlPanels(void) {
    register_builtins();
    VRefNum vref = VFS_GetBootVRef();
    CatEntry sys, cp;
    if (!VFS_Lookup(vref, 2, "System Folder", &sys) || !VFS_Lookup(vref, sys.id, "Control Panels", &cp)) {
        serial_puts("[CDEV] boot scan: no Control Panels folder\n");
        return 0;
    }
    CatEntry entries[64];
    int n = 0, found = 0;
    if (!VFS_Enumerate(vref, cp.id, entries, 64, &n)) return 0;
    for (int i = 0; i < n; i++) {
        if (entries[i].kind == kNodeDir || !Cdev_IsPanelType(entries[i].type)) continue;
        found++;
        int bound = 0;
        for (int k = 0; k < g_count; k++) {
            if (strcmp(g_panels[k].name, entries[i].name) == 0) { g_panels[k].onDisk = true; bound = 1; }
        }
        serial_puts(entries[i].type == kCdevAPPCType ? "[CDEV] boot: APPC '" : "[CDEV] boot: cdev '");
        serial_puts(entries[i].name);
        serial_puts(bound ? "' bound\n" : "' has no implementation\n");
    }
    return found;
}
