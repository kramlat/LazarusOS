/* Declarations for functions defined in src/Finder/folder_window.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_FINDER_FOLDER_WINDOW_H
#define INCLUDE_FINDER_FOLDER_WINDOW_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"
#include "FS/vfs.h"

#ifdef __cplusplus
extern "C" {
#endif

void FolderWindow_DrawInfoText(const Rect* pr, VRefNum vref, short itemCount, short selectedCount, uint64_t selectedSize);
void FolderWindow_RefreshAll(void);
void FolderWindow_OpenFileAt(VRefNum vref, DirID dir, const char* name, uint32_t type, FileID id);
void FolderWindow_SaveBounds(WindowPtr w);
WindowPtr FolderWindow_FindOpen(VRefNum vref, DirID dirID);
Boolean FolderWindow_IsOpen(VRefNum vref, DirID dirID);
WindowPtr FolderWindow_FindTrash(void);
Boolean FolderWindow_IsTrashOpen(void);

#ifdef __cplusplus
}
#endif


/* Shared with other source files (formerly extern copies) */
extern DirID FolderWindow_GetCurrentDir(WindowPtr w);
extern VRefNum FolderWindow_GetVRef(WindowPtr w);


/* Shared with other source files (formerly extern copies) */
extern void CleanupFolderWindow(WindowPtr w);
extern void FolderWindow_CleanUp(WindowPtr w, Boolean selectedOnly);
extern void FolderWindow_Draw(WindowPtr window);
extern short FolderWindow_GetViewMode(WindowPtr w);
extern void FolderWindow_ScrollWheel(int8_t delta);
extern void* GetFolderState(WindowPtr w);
extern Boolean IsFolderWindow(WindowPtr w);

#endif /* INCLUDE_FINDER_FOLDER_WINDOW_H */
