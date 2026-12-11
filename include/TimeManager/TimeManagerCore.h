/* Declarations shared between TimeManagerCore and its users. */
#ifndef LAZARUS_TIMEMANAGERCORE_H
#define LAZARUS_TIMEMANAGERCORE_H

#include "SystemTypes.h"

extern OSErr Core_CancelTask(TMTask *task);
extern UInt32 Core_GetActiveCount(void);
extern OSErr Core_Initialize(void);
extern OSErr Core_InsertTask(TMTask *task);
extern OSErr Core_PrimeTask(TMTask *task, UInt32 delayUS);
extern OSErr Core_RemoveTask(TMTask *task);
extern void Core_Shutdown(void);

#endif /* LAZARUS_TIMEMANAGERCORE_H */
