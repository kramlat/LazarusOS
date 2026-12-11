/* Declarations shared between ExtensionManagerCore and its users. */
#ifndef LAZARUS_EXTENSIONMANAGERCORE_H
#define LAZARUS_EXTENSIONMANAGERCORE_H

#include "SystemTypes.h"

extern SInt16 ExtensionManager_GetActiveCount(void);
extern OSErr ExtensionManager_Initialize(void);
extern OSErr ExtensionManager_LoadAllExtensions(void);
extern SInt16 ExtensionManager_ScanForExtensions(Boolean rescan);

#endif /* LAZARUS_EXTENSIONMANAGERCORE_H */
