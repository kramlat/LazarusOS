/* GeneralControls.c - the General Controls settings and their preferences file ('GCPF', version 1, one byte per setting). */
#include <string.h>
#include "ControlPanels/GeneralControls.h"
#include "FS/vfs.h"
#include "FS/vfs_ops.h"

#define kPrefsName "General Controls"
#define kMagic     0x47435046u        /* 'GCPF' */

static long g_val[kGCSettingCount] = { 0, 3, 30, kGCDocApp, 1, 0 };      /* what there is before any file: the classic defaults */
static Boolean g_loaded;

static long clamp(long key, long v) {
    switch (key) {
        case kGCMenuBlink:                  return v < 0 ? 0 : v > 3 ? 3 : v;
        case kGCCaretTicks:                 return v < kGCCaretFast ? kGCCaretFast : v > kGCCaretSlow ? kGCCaretSlow : v;
        case kGCDocFolder:                  return v < kGCDocApp ? kGCDocApp : v > kGCDocDocuments ? kGCDocDocuments : v;
        default:                            return v ? 1 : 0;
    }
}

static Boolean prefs_dir(VRefNum v, DirID* dir) {
    CatEntry sys, pr;
    if (!VFS_Lookup(v, 2, "System Folder", &sys) || !VFS_Lookup(v, sys.id, "Preferences", &pr) || pr.kind != kNodeDir) return false;
    *dir = pr.id;
    return true;
}

static void load(void) {
    if (g_loaded) return;
    VRefNum v = VFS_GetBootVRef(); DirID pd; CatEntry f;
    if (!prefs_dir(v, &pd)) return;                                  /* the volume is not up yet: try again later */
    g_loaded = true;
    if (!VFS_Lookup(v, pd, kPrefsName, &f)) return;
    VFSFile* h = VFS_OpenFile(v, f.id, false);
    if (!h) return;
    uint8_t b[5 + kGCSettingCount * 2]; uint32_t got = 0;
    if (VFS_ReadFile(h, b, sizeof b, &got) && got >= sizeof b && ((uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3]) == kMagic && b[4] == 1) {
        for (int k = 1; k < kGCSettingCount; k++) g_val[k] = clamp(k, (long)(b[5 + k * 2] << 8 | b[6 + k * 2]));
    }
    VFS_CloseFile(h);
}

static void save(void) {
    VRefNum v = VFS_GetBootVRef(); DirID pd; CatEntry f; FileID id = 0;
    if (!prefs_dir(v, &pd)) return;
    if (VFS_Lookup(v, pd, kPrefsName, &f)) id = f.id;
    else if (!VFS_CreateFile(v, pd, kPrefsName, FOURCC('p','r','e','f'), FOURCC('m','i','s','c'), &id)) return;
    VFSFile* h = VFS_OpenFile(v, id, false);
    if (!h) return;
    uint8_t b[5 + kGCSettingCount * 2] = { kMagic >> 24, (kMagic >> 16) & 255, (kMagic >> 8) & 255, kMagic & 255, 1 };
    for (int k = 1; k < kGCSettingCount; k++) { b[5 + k * 2] = (uint8_t)(g_val[k] >> 8); b[6 + k * 2] = (uint8_t)g_val[k]; }
    uint32_t put = 0;
    VFS_WriteFile(h, b, sizeof b, &put);
    VFS_SetFileSize(h, sizeof b);
    VFS_CloseFile(h);
}

long GeneralControls_Get(long key) {
    if (key < 1 || key >= kGCSettingCount) return -1;
    load();
    return g_val[key];
}

long GeneralControls_Set(long key, long value) {
    if (key < 1 || key >= kGCSettingCount) return -1;
    load();
    g_val[key] = clamp(key, value);
    save();
    return g_val[key];
}
