/* SystemPreferences.c - opens System Folder:Preferences:System Preferences as a resource file (see SystemPreferences.h) */
#include "ResourceMgr/SystemPreferences.h"
#include "ResourceManager.h"
#include "ResourceMgr/ResourceMgr.h"
#include "Image/ImageMem.h"
#include "MemoryMgr/MemoryManager.h"
#include "FS/vfs.h"
#include "System71StdLib.h"
#include "PatternMgr/pattern_manager.h"
#include <stdio.h>
#include <string.h>

bool SystemPreferences_Open(void) {
    VRefNum v = VFS_GetBootVRef();
    CatEntry sf, pf, f;
    if (!VFS_Lookup(v, 2, "System Folder", &sf) || !VFS_Lookup(v, sf.id, "Preferences", &pf) ||
        !VFS_Lookup(v, pf.id, "System Preferences", &f) || f.kind != kNodeFile) return false;
    VFSFile* file = VFS_OpenFile(v, f.id, true);
    if (!file) return false;
    uint32_t size = VFS_GetFileSize(file), got = 0;
    uint8_t* buf = size ? (uint8_t*)Img_Malloc(size) : NULL;   /* kept for as long as the system runs (the resource file is read in place); the picture arena, not the 6 MB application heap */
    bool ok = buf && VFS_ReadFile(file, buf, size, &got) && got == size;
    VFS_CloseFile(file);
    if (!ok || OpenResMemory((const unsigned char*)buf, size) < 0) { Img_Free(buf); return false; }
    { char d[96]; snprintf(d, sizeof d, "[ResourceMgr] System Preferences opened: %u bytes, %d ppats\n", (unsigned)size, (int)CountResources(0x70706174u)); serial_puts(d); }
    return true;
}

bool SystemPreferences_ApplyDesktopPattern(void) {
    DesktopPref pref;
    memset(&pref, 0, sizeof pref);
    pref.usePixPat = true; pref.patID = 16; pref.ppatID = kDesktopPatternID;
    pref.backColor.red = pref.backColor.green = pref.backColor.blue = 0xC000;
    PM_Init();
    return PM_ApplyDesktopPref(&pref);
}
