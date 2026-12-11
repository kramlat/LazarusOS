/* Declarations for functions defined in src/ControlPanels/control_strip.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_CONTROLPANELS_CONTROL_STRIP_H
#define INCLUDE_CONTROLPANELS_CONTROL_STRIP_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

WindowPtr ControlStripPanel_GetWindow(void);

#ifdef __cplusplus
}
#endif


/* Shared with other source files (formerly extern copies) */
extern void ControlStripPanel_Open(void);
extern void Screen_RepaintUnder(const Rect* r);


/* Shared with other source files (formerly extern copies) */
extern int ControlStrip_ScanModulesFolder(void);
extern void ControlStrip_Tick(void);

#endif /* INCLUDE_CONTROLPANELS_CONTROL_STRIP_H */
