/* Declarations for functions defined in src/MenuManager/MenuManagerCore.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_MENUMANAGER_MENUMANAGERCORE_H
#define INCLUDE_MENUMANAGER_MENUMANAGERCORE_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

short Menu_IDOf(MenuHandle m);
Handle MenuMgr_GetCurrentBar(void);

#ifdef __cplusplus
}
#endif


/* Shared with other source files (formerly extern copies) */
extern void      DrawMenuBar(void);
extern Handle MenuMgr_NewAppBar(Handle sysBar);
extern Handle MenuMgr_SwapMenuBar(Handle newList);


/* Shared with other source files (formerly extern copies) */
extern void MenuBar_UpdateClock(void);

#endif /* INCLUDE_MENUMANAGER_MENUMANAGERCORE_H */
