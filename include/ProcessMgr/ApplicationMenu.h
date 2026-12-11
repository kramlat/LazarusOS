/* Declarations for functions defined in src/ProcessMgr/ApplicationMenu.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_PROCESSMGR_APPLICATIONMENU_H
#define INCLUDE_PROCESSMGR_APPLICATIONMENU_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

void ProcessMgr_InstallApplicationMenu(void);
void ProcessMgr_SetFrontApplication(const char* name);

#ifdef __cplusplus
}
#endif

#endif /* INCLUDE_PROCESSMGR_APPLICATIONMENU_H */
