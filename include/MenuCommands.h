/* Declarations shared between MenuCommands and its users. */
#ifndef LAZARUS_MENUCOMMANDS_H
#define LAZARUS_MENUCOMMANDS_H

#include "SystemTypes.h"



/* Shared with other source files (formerly extern copies) */

/* The power key (the ACPI power button): the same "Are you sure you want to shut down?" alert as Special > Shut Down. */
void Finder_PowerKey(void);
void Finder_Restart(void);   /* Special > Restart: asks, then restarts */

#endif /* LAZARUS_MENUCOMMANDS_H */
