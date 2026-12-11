/* Declarations for functions defined in src/ProcessMgr/AppLauncher.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_PROCESSMGR_APPLAUNCHER_H
#define INCLUDE_PROCESSMGR_APPLAUNCHER_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"
#include "FS/vfs.h"

#ifdef __cplusplus
extern "C" {
#endif

Boolean Finder_LaunchFragment(VRefNum vref, DirID dir, const char* name);
Boolean Finder_OpenDocWithApp(VRefNum av, DirID adir, const char* appName, VRefNum dv, DirID dd, const char* doc);   /* a document dropped on (or opened with) this application file */
Boolean Finder_OpenDocInFragment(unsigned long creator, VRefNum dv, DirID dd, const char* doc);

#ifdef __cplusplus
}
#endif

#endif /* INCLUDE_PROCESSMGR_APPLAUNCHER_H */
