/* Declarations shared between finder_main and its users. */
#ifndef LAZARUS_FINDER_MAIN_H
#define LAZARUS_FINDER_MAIN_H

#include "SystemTypes.h"

extern OSErr InitializeFinder(void);


/* Shared with other source files (formerly extern copies) */
extern OSErr CloseFinderWindow(WindowPtr w);
extern Boolean Finder_DrawWindowContents(WindowPtr window);
extern void Finder_SetFrontApplication(const char* name);
extern OSErr HandleContentClick(WindowPtr window, EventRecord* event);

#endif /* LAZARUS_FINDER_MAIN_H */
