/* Declarations shared between DeskManagerCore and its users. */
#ifndef LAZARUS_DESKMANAGERCORE_H
#define LAZARUS_DESKMANAGERCORE_H

#include "SystemTypes.h"

extern void SystemTask(void);


/* Shared with other source files (formerly extern copies) */
extern SInt16 OpenDeskAcc(const char* name);
extern Boolean SystemEdit(SInt16 editCmd);

#endif /* LAZARUS_DESKMANAGERCORE_H */
