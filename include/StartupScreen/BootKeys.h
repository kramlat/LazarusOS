/* Declarations for functions defined in src/StartupScreen/BootKeys.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_STARTUPSCREEN_BOOTKEYS_H
#define INCLUDE_STARTUPSCREEN_BOOTKEYS_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

void BootKeys_Poll(void);
void BootKeys_LatchExtensions(void);
bool BootKeys_ExtensionsOff(void);
bool BootKeys_RebuildDesktopHeld(void);
bool BootKeys_OptionAtFinderStart(void);        /* Alt/Option was down as the Finder started (sampled with the call above) */

#ifdef __cplusplus
}
#endif

#endif /* INCLUDE_STARTUPSCREEN_BOOTKEYS_H */
