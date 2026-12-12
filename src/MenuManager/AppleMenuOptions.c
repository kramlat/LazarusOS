/* AppleMenuOptions.c - the settings behind the Apple Menu Options control panel, their preferences file, and the
 * "Recent Applications / Documents / Servers" folders of aliases that the Apple menu shows as submenus.
 *
 * A recent item is an alias in a folder inside Apple Menu Items, named as the item is: opening it again replaces its alias
 * (so it moves to the top), and the oldest aliases go when there are more than the panel's count. Nothing here is a
 * separate list: the folders are the record, so the Finder shows them and the user can tidy them like any other folder. */
#include <string.h>
#include "MenuManager/AppleMenuOptions.h"
#include "MenuManager/AppleMenuItems.h"
#include "FS/vfs.h"
#include "FS/vfs_ops.h"
#include "Finder/finder.h"
#include "System71StdLib.h"

#define kPrefsName   "Apple Menu Options Prefs"
#define kMagic       0x414D4F50u        /* 'AMOP' */
#define kMaxRecent   (kAppleMenuRecentMax + 1)

static AppleMenuOptions g_opt = { true, true, 10, 10, 10 };        /* what the panel shows when there is no preferences file */
static Boolean g_loaded;

static const char* const kRecentFolder[3] = { "Recent Documents", "Recent Applications", "Recent Servers" };

/* ---- the preferences file: 'AMOP', a version byte, the two switches and the three counts ---- */

static Boolean prefs_dir(VRefNum v, DirID* dir) {
    CatEntry sys, pr;
    if (!VFS_Lookup(v, 2, "System Folder", &sys) || !VFS_Lookup(v, sys.id, "Preferences", &pr) || pr.kind != kNodeDir) return false;
    *dir = pr.id;
    return true;
}

static void load(void) {
    if (g_loaded) return;
    VRefNum v = VFS_GetBootVRef(); DirID pd; CatEntry f;
    if (!prefs_dir(v, &pd)) return;                                  /* nothing to read yet: try again when the volume is up */
    g_loaded = true;
    if (!VFS_Lookup(v, pd, kPrefsName, &f)) return;
    VFSFile* h = VFS_OpenFile(v, f.id, false);
    if (!h) return;
    uint8_t b[12]; uint32_t got = 0;
    if (VFS_ReadFile(h, b, sizeof b, &got) && got >= 10 && ((uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3]) == kMagic && b[4] == 1) {
        g_opt.submenus = b[5] != 0; g_opt.remember = b[6] != 0;
        g_opt.documents = b[7] > kAppleMenuRecentMax ? kAppleMenuRecentMax : b[7];
        g_opt.applications = b[8] > kAppleMenuRecentMax ? kAppleMenuRecentMax : b[8];
        g_opt.servers = b[9] > kAppleMenuRecentMax ? kAppleMenuRecentMax : b[9];
    }
    VFS_CloseFile(h);
}

static void save(void) {
    VRefNum v = VFS_GetBootVRef(); DirID pd; CatEntry f; FileID id = 0;
    if (!prefs_dir(v, &pd)) return;
    if (VFS_Lookup(v, pd, kPrefsName, &f)) id = f.id;
    else if (!VFS_CreateFile(v, pd, kPrefsName, FOURCC('p','r','e','f'), FOURCC('a','m','o','p'), &id)) return;
    VFSFile* h = VFS_OpenFile(v, id, false);
    if (!h) return;
    uint8_t b[10] = { kMagic >> 24, (kMagic >> 16) & 255, (kMagic >> 8) & 255, kMagic & 255, 1,
                      g_opt.submenus, g_opt.remember, g_opt.documents, g_opt.applications, g_opt.servers };
    uint32_t put = 0;
    VFS_WriteFile(h, b, sizeof b, &put);
    VFS_SetFileSize(h, sizeof b);
    VFS_CloseFile(h);
}

AppleMenuOptions AppleMenuOptions_Get(void) { load(); return g_opt; }

/* ---- the recent folders ---- */

static Boolean items_dir(VRefNum v, DirID* dir) {
    CatEntry sys, d;
    if (!VFS_Lookup(v, 2, "System Folder", &sys) || !VFS_Lookup(v, sys.id, "Apple Menu Items", &d) || d.kind != kNodeDir) return false;
    *dir = d.id;
    return true;
}

static Boolean recent_dir(VRefNum v, int kind, Boolean create, DirID* dir) {
    DirID items; CatEntry d;
    if (!items_dir(v, &items)) return false;
    if (VFS_Lookup(v, items, kRecentFolder[kind], &d)) { if (d.kind != kNodeDir) return false; *dir = d.id; return true; }
    if (!create) return false;
    return VFS_CreateFolder(v, items, kRecentFolder[kind], dir);
}

static int limit_of(int kind) { return kind == 0 ? g_opt.documents : kind == 1 ? g_opt.applications : g_opt.servers; }

/* The oldest aliases go until `keep` are left: oldest by creation time, then by ID (IDs only grow). */
static void trim(VRefNum v, DirID dir, int keep) {
    static CatEntry e[kMaxRecent + 2];
    int n = 0;
    if (!VFS_Enumerate(v, dir, e, kMaxRecent + 2, &n)) return;
    while (n > keep) {
        int old = 0;
        for (int i = 1; i < n; i++) if (e[i].createTime < e[old].createTime || (e[i].createTime == e[old].createTime && e[i].id < e[old].id)) old = i;
        VFS_Delete(v, e[old].id);
        e[old] = e[--n];
    }
}

void AppleMenuOptions_Set(const AppleMenuOptions* o) {
    if (!o) return;
    load();
    g_opt = *o;
    if (g_opt.documents > kAppleMenuRecentMax) g_opt.documents = kAppleMenuRecentMax;
    if (g_opt.applications > kAppleMenuRecentMax) g_opt.applications = kAppleMenuRecentMax;
    if (g_opt.servers > kAppleMenuRecentMax) g_opt.servers = kAppleMenuRecentMax;
    save();
    VRefNum v = VFS_GetBootVRef();
    for (int k = 0; k < 3; k++) {
        DirID d;
        if (g_opt.remember) { if (recent_dir(v, k, true, &d)) trim(v, d, limit_of(k)); }
        else if (recent_dir(v, k, false, &d)) trim(v, d, 0);          /* forgetting clears what was remembered */
    }
    AppleMenuItems_Refresh();
}

void AppleMenuOptions_NoteOpened(VRefNum vref, DirID parent, const char* name, FileID id, uint32_t type) {
    load();
    if (!g_opt.remember || !name || !*name) return;
    int kind;
    if (type == FOURCC('A','P','P','L')) kind = 1;
    else if (type == FOURCC('a','l','i','s') || type == FOURCC('A','P','P','C') || type == FOURCC('c','d','e','v') || type == FOURCC('I','N','I','T') ||
             type == FOURCC('z','s','y','s') || type == FOURCC('F','F','I','L') || type == FOURCC('s','d','e','v') || type == FOURCC('p','r','e','f')) return;     /* not something a person opens */
    else kind = 0;
    if (limit_of(kind) == 0) return;
    VRefNum v = VFS_GetBootVRef(); DirID rd;
    if (vref != v || !recent_dir(v, kind, true, &rd) || parent == rd) return;
    CatEntry target, old;
    if (!VFS_GetByID(vref, id, &target) || target.kind == kNodeDir) return;
    if (VFS_Lookup(v, rd, target.name, &old)) VFS_Delete(v, old.id);       /* opened again: its alias is replaced, so it is the newest */
    FileID aliasID = 0;
    Finder_CreateAliasFileTo(v, rd, target.name, vref, &target, &aliasID);
    trim(v, rd, limit_of(kind));
}
