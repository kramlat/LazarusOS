/* Declarations shared between finder_main and its users. */
#ifndef LAZARUS_FINDER_MAIN_H
#define LAZARUS_FINDER_MAIN_H

#include "SystemTypes.h"

extern OSErr InitializeFinder(void);


/* Shared with other source files (formerly extern copies) */
extern void Finder_SetFrontApplication(const char* name);

#endif /* LAZARUS_FINDER_MAIN_H */
