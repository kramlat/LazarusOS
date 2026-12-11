/* Declarations shared between EventDispatcher and its users. */
#ifndef LAZARUS_EVENTDISPATCHER_H
#define LAZARUS_EVENTDISPATCHER_H

#include "SystemTypes.h"

extern Boolean DispatchEvent(EventRecord* evt);


/* Shared with other source files (formerly extern copies) */
extern void InitEventDispatcher(void);

#endif /* LAZARUS_EVENTDISPATCHER_H */
