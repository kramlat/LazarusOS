/* title_path.c - the title path menu of a Finder window (Command-click on the title or the proxy icon). */
#include "Finder/title_path.h"
#include "Finder/folder_window.h"
#include "Finder/finder.h"
#include "Platform/x86_64/toolbox_bridge.h"
#include "FileMgr/file_manager.h"
#include "Finder/clipping_window.h"
#include "Finder/Icon/icon_types.h"
#include "MenuManager/PopUpList.h"
#include "WindowManager/WindowManager.h"
#include "FS/vfs.h"
#include "Finder/suitcase.h"
#include "FS/vfs_ops.h"
#include <string.h>

#define kMaxLevels 16

Boolean TitlePath_Track(WindowPtr window, const EventRecord* event) {
    if (!window || !event || (event->modifiers & cmdKey) == 0 || !WM_PointInTitle(window, event->where)) return false;
    VRefNum vref = 0; DirID dir = 0;
    Boolean isFolder = IsFolderWindow(window);
    if (isFolder) { dir = FolderWindow_GetCurrentDir(window); vref = FolderWindow_GetVRef(window); }
    else if (UserToolbox_FolderOfWindow(window, &vref, &dir)) isFolder = true;      /* a folder window of the ring-3 Finder */
    else if (!ClippingWindow_Folder(window, &vref, &dir)) return false;
    if (!dir) return false;

    static char names[kMaxLevels][40];
    const char* list[kMaxLevels];
    const IconFamily* icons[kMaxLevels];
    DirID dirs[kMaxLevels];
    int n = 0;

    if (!isFolder && window->titleHandle && *window->titleHandle) {          /* a clipping or other file: itself first */
        const unsigned char* t = (const unsigned char*)*window->titleHandle;
        size_t len = t[0] > 38 ? 38 : t[0];
        memcpy(names[0], t + 1, len); names[0][len] = 0;
        list[0] = names[0]; icons[0] = GetWindowProxyIcon(window); dirs[0] = 0;
        n = 1;
    }
    DirID cur = dir;
    while (n < kMaxLevels) {
        CatEntry ce;
        if (!VFS_GetByID(vref, cur, &ce)) break;
        strncpy(names[n], ce.name, 39); names[n][39] = 0;
        list[n] = names[n]; dirs[n] = cur;
        FileKind fk; memset(&fk, 0, sizeof fk);
        fk.vref = (int16_t)vref; fk.fileID = (uint32_t)cur;
        if (cur == HFS_ROOT_DIR_ID) fk.isVolume = true; else fk.isFolder = true;
        IconHandle ih; memset(&ih, 0, sizeof ih);
        icons[n] = (Icon_ResolveForNode(&fk, &ih) && ih.fam) ? ih.fam : NULL;
        n++;
        if (cur == HFS_ROOT_DIR_ID) break;
        DirID parent = 0;
        if (!VFS_GetParentDir(vref, cur, &parent) || parent == cur || !parent) break;
        cur = parent;
    }
    if (n == 0) return true;

    short width = 80;
    for (int i = 0; i < n; i++) { int w = (int)strlen(list[i]) * 8 + 44; if (w > width) width = (short)w; }
    short left = (short)(event->where.h - 24), top = (short)(event->where.v - 8);
    int pick = PopUpList_ChooseIcons(left, top, width, list, icons, n, 0);
    if (pick >= 0 && dirs[pick]) {                        /* the window's own row opens (brings forward) its own folder */
        Str255 title; size_t len = strlen(list[pick]); if (len > 31) len = 31;
        title[0] = (unsigned char)len; memcpy(&title[1], list[pick], len);
        WindowPtr opened = FolderWindow_OpenFolder(vref, dirs[pick], title);
        if (opened && (event->modifiers & optionKey) != 0 && opened != window) CloseWindow(window);
    }
    return true;
}

/* The folder a Finder window is the place of: the window itself for a folder, the folder holding the file for a clipping. */
static Boolean place_of(WindowPtr window, VRefNum* vref, DirID* dir) {
    if (IsFolderWindow(window)) { *dir = FolderWindow_GetCurrentDir(window); *vref = FolderWindow_GetVRef(window); return *dir != 0; }
    if (UserToolbox_FolderOfWindow(window, vref, dir)) return *dir != 0;
    return ClippingWindow_Folder(window, vref, dir) && *dir != 0;
}

Boolean TitlePath_OpenParent(WindowPtr window, Boolean closeCurrent) {
    VRefNum vref = 0; DirID dir = 0;
    if (!window || !place_of(window, &vref, &dir)) return false;
    DirID target = dir;
    if (IsFolderWindow(window) || UserToolbox_FolderOfWindow(window, &vref, &dir)) {         /* a folder: its parent; a file: the folder it is in */
        if (dir == HFS_ROOT_DIR_ID) return true;                                             /* already at the top */
        if (!VFS_GetParentDir(vref, dir, &target) || !target) return true;
    }
    CatEntry ce;
    if (!VFS_GetByID(vref, target, &ce)) return true;
    Str255 title; size_t len = strlen(ce.name); if (len > 31) len = 31;
    title[0] = (unsigned char)len; memcpy(&title[1], ce.name, len);
    WindowPtr opened = FolderWindow_OpenFolder(vref, target, title);
    if (opened && closeCurrent && opened != window) CloseWindow(window);
    return true;
}

const IconFamily* TitlePath_IconForDir(VRefNum vref, DirID dir) {
    FileKind fk; memset(&fk, 0, sizeof fk);
    fk.vref = (int16_t)vref;
    if ((dir & kSuitcaseDirTag) != 0) {                      /* a suitcase window: the suitcase file's own icon (the System file's, for the System file) */
        FileID id = (FileID)(dir & 0x00FFFFFFu);
        CatEntry ce;
        if (!VFS_GetByID(vref, id, &ce)) return NULL;
        fk.type = ce.type; fk.creator = ce.creator; fk.fileID = (uint32_t)id;
    } else {
        fk.fileID = (uint32_t)dir;
        if (dir == HFS_ROOT_DIR_ID) fk.isVolume = true; else fk.isFolder = true;
    }
    IconHandle ih; memset(&ih, 0, sizeof ih);
    return (Icon_ResolveForNode(&fk, &ih) && ih.fam) ? ih.fam : NULL;
}
