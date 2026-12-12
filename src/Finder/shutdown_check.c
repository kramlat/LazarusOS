/* shutdown_check.c - see Finder/shutdown_check.h. */
#include <stdbool.h>
#include "Finder/shutdown_check.h"
#include "Finder/finder_confirm.h"
#include "ProcessMgr/AppLauncher.h"
#include "FS/vfs.h"
#include "FS/vfs_ops.h"
#include "SystemTypes.h"

static const char kFile[] = "Shutdown Check";
static bool g_improper, g_offered;

void ShutdownCheck_Begin(void) {
    VRefNum v = VFS_GetBootVRef(); CatEntry e; FileID id;
    if (VFS_Lookup(v, 2, kFile, &e)) { g_improper = true; return; }          /* left from the last session: it did not end properly */
    if (VFS_CreateFile(v, 2, kFile, FOURCC('p','r','e','f'), FOURCC('M','A','C','S'), &id))
        VFS_SetCatEntryInfo(v, id, FOURCC('p','r','e','f'), FOURCC('M','A','C','S'), kFinderFlagHidden);
}

void ShutdownCheck_Clean(void) {
    VRefNum v = VFS_GetBootVRef(); CatEntry e;
    if (VFS_Lookup(v, 2, kFile, &e)) VFS_Delete(v, e.id);
}

void ShutdownCheck_Offer(void) {
    if (!g_improper || g_offered) return;
    g_offered = true;
    if (!Finder_Confirm("Your computer was not shut down properly. To avoid this, always choose Shut Down from the Special menu before turning the power off. Disk First Aid can check the disk for damage.",
                        "Disk First Aid", "Continue")) return;
    VRefNum v = VFS_GetBootVRef(); CatEntry apps, tools;
    if (VFS_Lookup(v, 2, "Applications", &apps) && VFS_Lookup(v, apps.id, "Disk Tools", &tools)) Finder_LaunchFragment(v, tools.id, "Disk First Aid");
}
