/* SystemFileWriter.c - stores the System file's new resource fork on the boot volume. The data fork (the kernel) is not touched. */
#include "ResourceMgr/SystemFileWriter.h"
#include "ResourceMgr/ResourceMgr.h"
#include "FileManagerTypes.h"
#include "FS/vfs.h"
#include "FS/vfs_ops.h"

static OSErr write_fork(const void* image, UInt32 size) {
    VRefNum v = VFS_GetBootVRef(); CatEntry sys, f;
    if (!VFS_Lookup(v, 2, "System Folder", &sys) || !VFS_Lookup(v, sys.id, "System", &f)) return fnfErr;
    VFSFile* h = VFS_OpenFile(v, f.id, true);
    if (!h) return ioErr;
    uint32_t put = 0;
    bool ok = VFS_WriteFile(h, image, size, &put) && put == size && VFS_SetFileSize(h, size);
    VFS_CloseFile(h);
    return ok ? noErr : ioErr;
}

void SystemFile_Init(void) { ResMgr_SetSystemForkWriter(write_fork); }
void SystemFile_Flush(void) { UpdateResFile(0); }
