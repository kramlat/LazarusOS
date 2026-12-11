/* Declarations for functions defined in src/DialogManager/DialogManagerCore.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_DIALOGMANAGER_DIALOGMANAGERCORE_H
#define INCLUDE_DIALOGMANAGER_DIALOGMANAGERCORE_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

const unsigned char* DialogManager_ParamString(int i);

#ifdef __cplusplus
}
#endif


/* Shared with other source files (formerly extern copies) */
extern void DrawDialog(DialogPtr theDialog);


/* Shared with other source files (formerly extern copies) */
extern OSErr SetDialogCancelItem(DialogPtr theDialog, SInt16 newItem);
extern OSErr SetDialogDefaultItem(DialogPtr theDialog, SInt16 newItem);

#endif /* INCLUDE_DIALOGMANAGER_DIALOGMANAGERCORE_H */
