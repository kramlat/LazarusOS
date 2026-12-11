/* Declarations shared between ModernInput and its users. */
#ifndef LAZARUS_MODERNINPUT_H
#define LAZARUS_MODERNINPUT_H

#include "SystemTypes.h"

extern void EventPumpYield(void);
extern Point g_mousePos;


/* Shared with other source files (formerly extern copies) */
extern void ProcessModernInput(void);

#endif /* LAZARUS_MODERNINPUT_H */
