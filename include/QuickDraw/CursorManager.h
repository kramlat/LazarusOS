/* Declarations shared between CursorManager and its users. */
#ifndef LAZARUS_CURSORMANAGER_H
#define LAZARUS_CURSORMANAGER_H

#include "SystemTypes.h"

extern void SetWatchCursor(void);


/* Shared with other source files (formerly extern copies) */
extern void CursorManager_ForceVisible(void);
extern const uint32_t* CursorManager_GetCurrentColorImage(void);
extern const Cursor* CursorManager_GetIBeamCursor(void);

#endif /* LAZARUS_CURSORMANAGER_H */
