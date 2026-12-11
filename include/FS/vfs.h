/* Virtual File System Interface */
#pragma once
#include "hfs_types.h"
#include <stdbool.h>

/* Copy an item (a folder brings its contents; id 2 is a volume's root) into a folder on any volume. */
bool VFS_CopyAcross(VRefNum sv, FileID id, VRefNum dv, DirID toDir, const char* newName, FileID* newID);

/* File handle for VFS operations */
typedef struct VFSFile VFSFile;

/* Initialize the VFS */
bool VFS_Init(void);

/* Shutdown the VFS */
void VFS_Shutdown(void);

/* Mount the boot volume */
bool VFS_MountBootVolume(const char* volName);

/* Mount a volume from an ATA device */
bool VFS_MountATA(int ata_device_index, const char* volName, VRefNum* vref);

/* Format an ATA device with HFS filesystem - REQUIRES EXPLICIT CALL */
bool VFS_FormatATA(int ata_device_index, const char* volName);

/* Mount a volume from an SDHCI SD card (ARM/Raspberry Pi) */
bool VFS_MountSDHCI(int drive_index, const char* volName, VRefNum* vref);

/* Format an SDHCI SD card with HFS filesystem - REQUIRES EXPLICIT CALL */
bool VFS_FormatSDHCI(int drive_index, const char* volName);

/* Unmount a volume */
bool VFS_Unmount(VRefNum vref);

/* Volume mount notification callback */
typedef void (*VFS_MountCallback)(VRefNum vref, const char* volName);
void VFS_SetMountCallback(VFS_MountCallback callback);

/* Populate initial file system contents */
bool VFS_PopulateSystemFolder(void);
/* Write the shipped documents' text into their files. Skips any file that
 * already has content, so a user's edits are never overwritten. */
bool VFS_SeedSampleDocuments(void);

/* Get volume info */
bool VFS_GetVolumeInfo(VRefNum vref, VolumeControlBlock* vcb);

/* Get boot volume reference */
VRefNum VFS_GetBootVRef(void);

/* Directory operations */
bool VFS_Enumerate(VRefNum vref, DirID dir, CatEntry* entries, int maxEntries, int* count);
bool VFS_Lookup(VRefNum vref, DirID dir, const char* name, CatEntry* entry);
bool VFS_GetByID(VRefNum vref, FileID id, CatEntry* entry);

/* File operations */
VFSFile* VFS_OpenFile(VRefNum vref, FileID id, bool resourceFork);
VFSFile* VFS_OpenByPath(VRefNum vref, const char* path, bool resourceFork);
void VFS_CloseFile(VFSFile* file);
bool VFS_ReadFile(VFSFile* file, void* buffer, uint32_t length, uint32_t* bytesRead);
bool VFS_WriteFile(VFSFile* file, const void* buffer, uint32_t length, uint32_t* bytesWritten);
bool VFS_SeekFile(VFSFile* file, uint32_t position);
uint32_t VFS_GetFileSize(VFSFile* file);
bool VFS_SetFileSize(VFSFile* file, uint32_t size);
uint32_t VFS_GetFilePosition(VFSFile* file);

/* Write operations (overlay-based, in-memory mutations) */
bool VFS_CreateFolder(VRefNum vref, DirID parent, const char* name, DirID* newID);
bool VFS_CreateFile(VRefNum vref, DirID parent, const char* name,
                   uint32_t type, uint32_t creator, FileID* newID);
bool VFS_Rename(VRefNum vref, FileID id, const char* newName);
bool VFS_SetVolumeName(VRefNum vref, const char* newName);   /* a volume's name is the user's to change (27 characters, no colon) */
bool VFS_Delete(VRefNum vref, FileID id);

/* Called after the contents of a directory change - a file or folder created,
 * renamed, deleted, or written. Views of that directory are snapshots and have
 * no other way to learn they are out of date. */
typedef void (*VFS_ChangeCallback)(VRefNum vref, DirID dir);
void VFS_SetChangeCallback(VFS_ChangeCallback callback);
bool VFS_MoveOverlay(VRefNum vref, FileID id, DirID newParent,
                     const char* newName, const CatEntry* currentEntry);
/* The Finder's spatial metadata: where an item's icon sits in its folder's window (h, v; {0,0} = not placed) and a folder's
 * window bounds and view (read them back from the CatEntry's locH/locV and rectT.. / viewMode). */
bool VFS_SetItemLocation(VRefNum vref, FileID id, int16_t h, int16_t v);
bool VFS_GetItemLocation(VRefNum vref, FileID id, int16_t* h, int16_t* v);
bool VFS_SetFolderWindow(VRefNum vref, DirID id, int16_t top, int16_t left, int16_t bottom, int16_t right, int16_t viewMode);
bool VFS_SetCatEntryInfo(VRefNum vref, FileID id,
                         uint32_t type, uint32_t creator, uint16_t flags);
/* ---- internal declarations (were defined without a prototype) ---- */
int VFS_VolumeAt(int index, VRefNum* vref);


/* Shared with other source files (formerly extern copies) */
extern const unsigned char jigsaw_pef[];
extern const unsigned char jigsaw_pef_end[];
extern const unsigned char jigsaw_rsrc[];
extern const unsigned char jigsaw_rsrc_end[];
extern const unsigned char macpaint_pef[];
extern const unsigned char macpaint_pef_end[];
extern const unsigned char macpaint_rsrc[];
extern const unsigned char macpaint_rsrc_end[];
extern const unsigned char scrapbook_file[];
extern const unsigned char scrapbook_file_end[];
extern const unsigned char scrapbook_pef[];
extern const unsigned char scrapbook_pef_end[];
extern const unsigned char scrapbook_rsrc[];
extern const unsigned char scrapbook_rsrc_end[];
extern const unsigned char simpletext_pef[];
extern const unsigned char simpletext_pef_end[];
extern const unsigned char simpletext_rsrc[];
extern const unsigned char simpletext_rsrc_end[];
