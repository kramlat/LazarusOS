/*
 * AppLauncher.c - run an application file as a ring-3 process.
 *
 * An 'APPL' whose data fork is an LO64 PEF container (a fragment: 'Joy!' 'peff') is read into memory, loaded by the Code
 * Fragment Manager into a new address space and started; its name in the Process Manager is the file's. Anything else is not
 * ours to launch (the Finder falls back to the applications still built into the kernel). The container stays allocated for as
 * long as the system runs: the loader keeps pointing into it for the fragment's exports.
 */
#include "SystemTypes.h"
#include "ProcessMgr/AppLauncher.h"
#include "Platform/x86_64/usermode.h"
#include "FS/vfs.h"
#include "Platform/UserToolbox.h"
#include <stdlib.h>
#include <string.h>
#include "Finder/desktop_db.h"


extern void serial_puts(const char* s);

#define kMaxFragment (4u * 1024 * 1024)

static Boolean LaunchFragment(VRefNum vref, DirID dir, const char* name, VRefNum dv, DirID dd, const char* doc) {
    CatEntry ce;
    if (!name || !VFS_Lookup(vref, dir, name, &ce) || ce.kind != kNodeFile) return false;
    VFSFile* f = VFS_OpenFile(vref, ce.id, false);
    if (!f) return false;
    uint32_t size = VFS_GetFileSize(f);
    if (size < 64 || size > kMaxFragment) { VFS_CloseFile(f); return false; }
    uint8_t* buf = (uint8_t*)malloc(size);
    uint32_t got = 0;
    Boolean ok = buf && VFS_ReadFile(f, buf, size, &got) && got == size && memcmp(buf, "Joy!peff", 8) == 0;
    VFS_CloseFile(f);
    if (!ok) { serial_puts("LAUNCH: not a fragment: "); serial_puts(name); serial_puts("\n"); free(buf); return false; }                       /* not a fragment: not ours */
    char pname[16]; size_t n = 0; while (name[n] && n < 15) { pname[n] = name[n]; n++; } pname[n] = 0;
    serial_puts("LAUNCH: spawning "); serial_puts(name); serial_puts("\n");
    uint32_t pid = UserMode_Spawn(buf, size, 0, pname);
    if (!pid) { serial_puts("LAUNCH: could not start "); serial_puts(name); serial_puts("\n"); free(buf); return false; }
    {   /* remember the file: the Application menu shows the application's own icon */
        
        UserToolbox* tb = UserMode_ToolboxOfProcessID(pid);
        if (tb) {
            tb->appVRef = vref; tb->appFileID = (long)ce.id; tb->appCreator = ce.creator;
            if (doc) { tb->openVRef = dv; tb->openDir = (long)dd; strncpy(tb->openName, doc, sizeof tb->openName - 1); tb->openName[sizeof tb->openName - 1] = 0; }
        }
    }
    return true;
}

Boolean Finder_LaunchFragment(VRefNum vref, DirID dir, const char* name) { return LaunchFragment(vref, dir, name, 0, 0, NULL); }

/* A document for an application, given as the application's file: if it is already running as a process it is handed the
 * document, otherwise it is started with it. False when the file is not an application that is a fragment on disk. */
Boolean Finder_OpenDocWithApp(VRefNum av, DirID adir, const char* appName, VRefNum dv, DirID dd, const char* doc) {
    CatEntry app;
    if (!doc || !appName || !VFS_Lookup(av, adir, appName, &app) || app.kind != kNodeFile) return false;
    for (int i = 1; i < 64; i++) {
        UserToolbox* tb = UserMode_ToolboxOfPid(i);
        if (tb && tb->appCreator == app.creator && tb->appFileID == (long)app.id) {
            tb->openVRef = dv; tb->openDir = (long)dd; strncpy(tb->openName, doc, sizeof tb->openName - 1); tb->openName[sizeof tb->openName - 1] = 0;
            return true;
        }
    }
    return LaunchFragment(av, adir, appName, dv, dd, doc);
}

/* A document for the application that owns it: the creator's application, as the desktop database knows it. */
Boolean Finder_OpenDocInFragment(unsigned long creator, VRefNum dv, DirID dd, const char* doc) {
    CatEntry app;
    int16_t av = 0; uint32_t af = 0;
    if (!doc || !DT_FindApplication((uint32_t)creator, &av, &af) || !af || !VFS_GetByID((VRefNum)av, (FileID)af, &app)) return false;
    return Finder_OpenDocWithApp((VRefNum)av, app.parent, app.name, dv, dd, doc);
}
