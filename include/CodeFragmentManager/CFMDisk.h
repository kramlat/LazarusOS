/* Declarations for functions defined in src/CodeFragmentManager/CFMDisk.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_CODEFRAGMENTMANAGER_CFMDISK_H
#define INCLUDE_CODEFRAGMENTMANAGER_CFMDISK_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

void CFM_ShowBootIcons(void);
int CFM_ExtensionPresent(const char* name, unsigned type);

#ifdef __cplusplus
}
#endif


/* Shared with other source files (formerly extern copies) */


/* Shared with other source files (formerly extern copies) */
extern void CFM_LoadExtensions(void);
extern void CFM_SeedBootExtensions(void);

#endif /* INCLUDE_CODEFRAGMENTMANAGER_CFMDISK_H */
