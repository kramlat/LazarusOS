/*==============================================================================
 * ControlStrip.h - LazarusOS Control Strip: host, control panel, module API.
 *
 * The strip is not a window: it is drawn straight onto the screen, kept on top, and takes the mouse in
 * its own rectangle before any window does. Its modules are 'sdev' files in System Folder:Control Strip
 * Modules (the blessed folder 'sdev'); native modules are bound to their files by name, as control panels
 * are (CdevRegistry.h). The Control Strip control panel ('APPC', creator 'sdev') shows and hides the strip.
 * The look is zinc (the menu bar's skin), so the geometry differs from Platinum's: see below.
 *============================================================================*/
#ifndef CONTROL_PANELS_CONTROL_STRIP_H
#define CONTROL_PANELS_CONTROL_STRIP_H

#include "SystemTypes.h"
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef FOURCC
#define FOURCC(a, b, c, d) \
    (((uint32_t)(uint8_t)(a) << 24) | ((uint32_t)(uint8_t)(b) << 16) | ((uint32_t)(uint8_t)(c) << 8) | (uint32_t)(uint8_t)(d))
#endif

/* ---- 1. File types, creators, the blessed folder ---- */
#define kControlStripModulesFolderType  FOURCC('s','d','e','v')   /* "System Folder:Control Strip Modules:" */
#define kControlStripAppFileType        FOURCC('A','P','P','C')   /* the control panel + host */
#define kControlStripExtFileType        FOURCC('a','p','p','e')   /* Control Strip Extension (the 8.5+ split; not used yet) */
#define kControlStripPrefFileType       FOURCC('p','r','e','f')   /* "Control Strip Preferences" */
#define kControlStripCreator            FOURCC('s','d','e','v')
#define kControlStripLegacyCreator      FOURCC('s','t','p','d')
#define kControlStripModuleFileType     FOURCC('s','d','e','v')
#define kControlStripModuleResType      FOURCC('s','d','e','v')
#define kControlStripModuleCodeFragType FOURCC('c','f','r','g')

/* ---- 2. Geometry (zinc; Platinum used 24/22) ---- */
#define kControlStripTotalHeight        18
#define kControlStripInteriorHeight     16
#define kControlStripTabWidth           14   /* the end cap with three ridges: collapses and resizes */
#define kControlStripScrollBtnWidth     12
#define kControlStripDividerWidth       2    /* a dark groove and a light line */
#define kControlStripPopupArrowWidth    9

/* ---- 3. Selector messages ---- */
enum {
    sdevInitModule      = 0,   /* load; return >= 0 on success, < 0 to abort the load */
    sdevCloseModule     = 1,   /* clean up before unload */
    sdevFeatures        = 2,   /* returns the feature bits below */
    sdevGetDisplayWidth = 3,   /* the pixel width the module's tile wants */
    sdevPeriodicTickle  = 4,   /* idle poll; returns the result bits below */
    sdevDrawStatus      = 5,   /* draw the tile into statusRect, in statusPort */
    sdevMouseClick      = 6,   /* a click in the tile; params = the tile's left edge in global coordinates */
    sdevSaveSettings    = 7,   /* persist preferences */
    sdevShowBalloonHelp = 8    /* custom Balloon Help */
};

/* ---- 4. Feature bits (sdevFeatures) ---- */
enum { sdevWantMouseClicks = 1, sdevDontAutoTrack = 2, sdevHasCustomHelp = 4, sdevKeepModuleLocked = 8 };

/* ---- 5. Result bits (sdevPeriodicTickle, sdevMouseClick) ---- */
enum { sdevNeedToSave = 1, sdevDirtyState = 2, sdevResizeDisplay = 4 };

/* ---- 6. The module entry point ----
 * On x86_64 LazarusOS: C calling convention, one entry for every message. params is selector-specific. */
typedef int32_t (*ControlStripModuleProc)(int32_t message, intptr_t params, Rect* statusRect, GrafPtr statusPort);
typedef ControlStripModuleProc SdevProc;

/* ---- 7. Host callbacks for modules ---- */
bool    SBIsControlStripVisible(void);
void    SBShowHideControlStrip(bool showIt);
int16_t SBSavePreferences(ConstStr255Param prefResourceName, Handle preferences);   /* kept in memory until the kernel can write the volume */
void    SBShowHelpString(const Rect* statusRect, ConstStr255Param helpString);
int16_t SBTrackPopupMenu(const Rect* statusRect, MenuHandle theMenu);               /* the 1-based item chosen, 0 for none */
int16_t SBTrackSlider(const Rect* statusRect, int16_t ticksOnSlider, int16_t initialValue, void (*actionProc)(int16_t newValue));

/* ---- the host ---- */
void ControlStrip_Show(void);
void ControlStrip_Hide(void);
void ControlStrip_Toggle(void);
Boolean ControlStrip_IsVisible(void);
Boolean ControlStrip_HandleEvent(EventRecord *event);   /* mouse clicks in the strip; the hot key */
void ControlStrip_Tick(void);                           /* from the main loop: tickles; keeps the strip on top */
int  ControlStrip_ScanModulesFolder(void);              /* boot: bind the 'sdev' files in Control Strip Modules to modules */
void ControlStrip_ModuleDropped(const char* fileName);  /* a module file was put in the folder: load it now (sdevInitModule) */

/* The Control Strip control panel ('APPC', creator 'sdev') */
void ControlStripPanel_Open(void);
Boolean ControlStripPanel_HandleEvent(EventRecord *event);

#ifdef __cplusplus
}
#endif

#endif /* CONTROL_PANELS_CONTROL_STRIP_H */
