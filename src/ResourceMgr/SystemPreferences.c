/* SystemPreferences.c - opens System Folder:Preferences:System Preferences as a resource file (see SystemPreferences.h) */
#include "ResourceMgr/SystemPreferences.h"
#include "ResourceManager.h"
#include "MemoryMgr/MemoryManager.h"
#include "FS/vfs.h"
#include "System71StdLib.h"

bool SystemPreferences_Open(void) {
    VRefNum v = VFS_GetBootVRef();
    CatEntry sf, pf, f;
    if (!VFS_Lookup(v, 2, "System Folder", &sf) || !VFS_Lookup(v, sf.id, "Preferences", &pf) ||
        !VFS_Lookup(v, pf.id, "System Preferences", &f) || f.kind != kNodeFile) return false;
    VFSFile* file = VFS_OpenFile(v, f.id, true);
    if (!file) return false;
    uint32_t size = VFS_GetFileSize(file), got = 0;
    Ptr buf = size ? NewPtr((Size)size) : NULL;               /* kept for as long as the system runs: the resource file is read in place */
    bool ok = buf && VFS_ReadFile(file, buf, size, &got) && got == size;
    VFS_CloseFile(file);
    if (!ok) { return false; }
    if (OpenResMemory((const unsigned char*)buf, size) < 0) { return false; }
    serial_puts("[ResourceMgr] System Preferences opened\n");
    return true;
}
