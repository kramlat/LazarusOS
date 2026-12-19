/* DisplayManager.h - the screens: what is attached, what modes each offers, and switching them.
 *
 * Display 0 is the main screen (the firmware's framebuffer, the menu bar); further displays are extra
 * monitors, each a GDevice in the device list (Multiple monitors, as since System 6.0.2). A display's
 * modes come from its backend (virtio-gpu offers a list; the firmware framebuffer offers just its own). */
#ifndef DISPLAYMANAGER_H
#define DISPLAYMANAGER_H
#include <stdint.h>
#include "SystemTypes.h"

#define DM_MAX_DISPLAYS 4
#define DM_MAX_MODES    48

typedef struct {
    char    name[32];
    Rect    rect;                 /* in global coordinates */
    int     width, height, depth;
    int     isMain;
    int     canSwitch;            /* the backend can change resolution at run time */
    GDHandle device;              /* its GDevice, NULL until Color QuickDraw is up */
} DMDisplayInfo;

int  DM_Count(void);
int  DM_GetInfo(int display, DMDisplayInfo* out);
int  DM_CountModes(int display);
int  DM_GetMode(int display, int mode, int* w, int* h);          /* 0 on success */
int  DM_SetMode(int display, int w, int h);                      /* 0 on success */

int  DM_GetMirror(void);          /* 1 if the extra monitors show a copy of the main screen */
void DM_SetMirror(int on);        /* video mirroring: the main screen, centred, on every extra monitor */

void DM_Init(void);               /* registers the displays the drivers found; called once at boot */
void DM_Tick(void);               /* from the main loop: pushes extra monitors to the screen */


/* The firmware framebuffer a surface is shown on, for a driver taking over its display (Polaris): where it is, its mode, and the
 * largest mode the surface has room for. 0 when QuickDraw draws straight into it (no surface). */
typedef struct { uint64_t phys; uint32_t width, height, pitch, roomW, roomH; } DMScanout;
int  DM_FirmwareScanout(DMScanout* out);
void DM_AttachPolaris(void);      /* the Polaris driver shows the main screen from now on: flips, and its modes */

/* ---- internal declarations (were defined without a prototype) ---- */
void DM_SurfaceSetup(void);
int DM_SurfaceInUse(void);
void DM_PresentIfDue(void);

/* Shared with other source files (formerly extern copies) */
extern void DM_PresentMain(void);
extern uint32_t g_surface_pitch;

#endif
