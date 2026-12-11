/* Declarations shared between MenuCommands and its users. */
#ifndef LAZARUS_MENUCOMMANDS_H
#define LAZARUS_MENUCOMMANDS_H

#include "SystemTypes.h"

extern void DoMenuCommand(short menuID, short item);


/* Shared with other source files (formerly extern copies) */
extern void Finder_UpdateViewMenuForWindow(WindowPtr w);

#endif /* LAZARUS_MENUCOMMANDS_H */
