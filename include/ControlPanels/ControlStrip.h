/**
 * @file ControlStrip.h
 * @brief The Control Strip: a strip of status modules docked to the bottom-left of the screen.
 *
 * The strip is not a window. It is drawn straight onto the screen, kept on top, and takes the mouse in its
 * own rectangle before any window does. Its modules ('sdev' files in System Folder:Control Strip Modules)
 * speak the classic selector protocol below; the built-in ones are native code bound to their files by name,
 * as control panels are (see CdevRegistry.h). The Control Strip control panel ('APPC', creator 'sdev') shows
 * and hides the strip.
 */
#ifndef CONTROL_PANELS_CONTROL_STRIP_H
#define CONTROL_PANELS_CONTROL_STRIP_H

#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The module entry point: pascal long ControlStripModule(long message, long params, Rect* statusRect, GrafPtr statusPort) */
typedef long (*SdevProc)(long message, long params, Rect* statusRect, GrafPtr statusPort);

enum {
    sdevInitModule      = 0,   /* load: allocate globals; return < 0 if this machine cannot run the module */
    sdevCloseModule     = 1,   /* unload */
    sdevFeatures        = 2,   /* returns the sdevWant... capability bits */
    sdevGetDisplayWidth = 3,   /* the width in pixels the module's tile needs */
    sdevPeriodicTickle  = 4,   /* idle: refresh dynamic readouts; return nonzero to ask for a redraw */
    sdevDrawStatus      = 5,   /* draw the tile's icon into statusRect (the screen port) */
    sdevMouseClick      = 6,   /* a click in the tile; params = the global mouse point (v in the high word); return nonzero to redraw */
    sdevSaveSettings    = 7,   /* write preferences */
    sdevShowBalloonHelp = 8    /* balloon help text, when Balloon Help is on */
};
enum { sdevWantMouseClicks = 1, sdevDontAutoTrack = 2, sdevHasCustomHelp = 4, sdevKeepModuleLocked = 8 };

void ControlStrip_Show(void);
void ControlStrip_Hide(void);
void ControlStrip_Toggle(void);
Boolean ControlStrip_IsVisible(void);
Boolean ControlStrip_HandleEvent(EventRecord *event);
void ControlStrip_Tick(void);          /* from the main loop: idle tickles and keeping the strip on top */
int  ControlStrip_ScanModulesFolder(void);   /* boot: bind the 'sdev' files in Control Strip Modules to modules */

/* The Control Strip control panel ('APPC', creator 'sdev') */
void ControlStripPanel_Open(void);
Boolean ControlStripPanel_HandleEvent(EventRecord *event);

#ifdef __cplusplus
}
#endif

#endif /* CONTROL_PANELS_CONTROL_STRIP_H */
