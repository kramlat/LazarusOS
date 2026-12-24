/* Declarations for functions defined in src/Finder/desktop_manager.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_FINDER_DESKTOP_MANAGER_H
#define INCLUDE_FINDER_DESKTOP_MANAGER_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"
#include "FS/vfs.h"

#ifdef __cplusplus
extern "C" {
#endif

void Desktop_GhostToggle(const Rect* r);
OSErr Desktop_CopyDiskInto(VRefNum sv, const char* diskName, VRefNum dv, DirID dd);
Boolean Desktop_SelectedAliasable(void);
OSErr Desktop_MakeAliasOfSelected(void);
void Desktop_SyncFromDesktopFolder(void);
OSErr Desktop_AcceptDroppedItem(VRefNum vref, DirID fromDir, FileID id, const char* name, Point where, Boolean isFolder, UInt32 fileType, UInt32 creator);
OSErr Desktop_PlaceNewItem(VRefNum vref, FileID id, const char* name, Point where, UInt32 fileType, UInt32 creator, Boolean isFolder);
Boolean Desktop_FinderOwns(void);
void Desktop_FinderTakes(void);
void Desktop_HideIcons(Boolean hide);   /* no icons are drawn while hidden (before login) */
int Desktop_RingBegin(Rect* out, int max, const Rect* only, int noWindows);
void Desktop_RingClip(const Rect* r);
void Desktop_RingInval(const Rect* r);
void Desktop_RingEnd(void);
void Desktop_DrawIconButton(int cx, int top, Boolean pressed);
void Desktop_PlotSpecial(int kind, int cx, int top, int flags, const char* name);
void Desktop_FinderSelects(int kind, VRefNum vref, long id);
void Desktop_ScreenResized(int oldW, int oldH, int newW, int newH);

#ifdef __cplusplus
}
#endif


/* Shared with other source files (formerly extern copies) */
extern void DrawDesktop(void);
extern void DrawVolumeIcon(void);
extern volatile Boolean gInMouseTracking;


/* Shared with other source files (formerly extern copies) */
extern short Desktop_AddFileIcon(const char* name, Point position, FileID fileID, Boolean isFolder, UInt32 fileType, UInt32 creator);
extern OSErr Desktop_EjectVolume(VRefNum vref);
extern DirID Desktop_FolderDir(VRefNum vref);
extern Boolean Desktop_IsOverTrash(Point where);
extern void Desktop_RefreshTrashIcon(void);
/* The desktop's own view, set from the View menu while it has the focus: 1 as Icons, 7 as Buttons (the same codes the folder windows use). */
short Desktop_GetViewMode(void);
void Desktop_SetViewMode(short mode);
extern Boolean Desktop_SelectedEjectableVolume(VRefNum* vref);
extern Boolean HandleDesktopClick(Point clickPoint, Boolean doubleClick);
extern void OpenSelectedDesktopIcon(void);
extern void SelectNextDesktopIcon(void);

#endif /* INCLUDE_FINDER_DESKTOP_MANAGER_H */
