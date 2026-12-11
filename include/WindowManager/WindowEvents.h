/* Declarations shared between WindowEvents and its users. */
#ifndef LAZARUS_WINDOWEVENTS_H
#define LAZARUS_WINDOWEVENTS_H

#include "SystemTypes.h"

extern void BeginUpdate(WindowPtr window);
extern void EndUpdate(WindowPtr window);
extern void InvalRect(const Rect* r);

#endif /* LAZARUS_WINDOWEVENTS_H */
