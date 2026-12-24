/* Declarations for functions defined in src/CodeFragmentManager/CFMDisk.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_CODEFRAGMENTMANAGER_CFMDISK_H
#define INCLUDE_CODEFRAGMENTMANAGER_CFMDISK_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"
#include "CodeFragments.h"
#include "FS/vfs.h"

#ifdef __cplusplus
extern "C" {
#endif

void CFM_ShowBootIcons(void);
int CFM_ExtensionPresent(const char* name, unsigned type);
int CFM_ExtensionAtBoot(const char* name, unsigned type);     /* noted by the loader, for use before the volume is mounted */
int CFM_ReadExtensionsFile(const char* folder, const char* name, uint8_t** data, uint32_t* size);   /* 0, or an error; the data is a Ptr the caller disposes */
OSErr CFM_LoadUserLibrary(const CFMLoadTarget* target, const char* libName, CFragConnectionID* connID);   /* a shared library from Extensions, loaded into a ring-3 process (its load target) */
OSErr CFM_ReadFragmentFile(VRefNum v, FileID id, uint8_t** out, uint32_t* size);   /* an application's LO64 container, from the resource fork or the data fork, as its 'cfrg' says; a Ptr */

#ifdef __cplusplus
}
#endif


/* Shared with other source files (formerly extern copies) */


/* Shared with other source files (formerly extern copies) */

#endif /* INCLUDE_CODEFRAGMENTMANAGER_CFMDISK_H */
