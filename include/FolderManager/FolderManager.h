/* FolderManager.h - the Folder Manager: FindFolder, driven by the descriptors in the System file ('fld#', 'nfd#' and 'ufd#', ID 0).
 * A folder's *type* ('extn', 'ctrl', 'font'...) is what gives it its special icon and its role; the name is only where the
 * descriptor says to look for it. */
#pragma once
#include "SystemTypes.h"
#include "FS/vfs.h"

OSErr    FindFolder(SInt16 vRefNum, OSType folderType, Boolean createFolder, SInt16* foundVRefNum, SInt32* foundDirID);
OSType   FolderMgr_TypeOf(VRefNum vref, DirID dir);          /* the type this folder has by the descriptors (0 if it is no special folder) */
DirID    FolderMgr_BlessedSystemFolder(VRefNum vref);        /* the volume's System Folder, 'macs' (0 if there is none) */
void     FolderMgr_Reload(void);                             /* read the descriptors again from the System file */
int16_t  FolderMgr_IconIDForType(OSType type);                /* the 'ICN#' ID a 'ufd#' descriptor gives this folder type (0 = none) */
