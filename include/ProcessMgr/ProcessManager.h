/* Declarations for functions defined in src/ProcessMgr/ProcessManager.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_PROCESSMGR_PROCESSMANAGER_H
#define INCLUDE_PROCESSMGR_PROCESSMANAGER_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

int ProcessMgr_ApplicationsRunning(void);

#ifdef __cplusplus
}
#endif


/* Shared with other source files (formerly extern copies) */
extern OSErr LaunchApplication(LaunchParamBlockRec* launchParams);


/* Shared with other source files (formerly extern copies) */
extern OSErr ProcessManager_Initialize(void);

#endif /* INCLUDE_PROCESSMGR_PROCESSMANAGER_H */
