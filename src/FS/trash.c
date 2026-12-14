/* System 7-style Trash implementation
 * Per-volume hidden Trash folders with desktop aggregation
 */

#include "FS/trash.h"
#include "MemoryMgr/MemoryManager.h"
#include "FS/vfs_ops.h"
#include <string.h>
#include "FS/FSLogging.h"
#include "Finder/Icon/icon_system.h"
#include "Finder/desktop_manager.h"

#define TRASH_NAME "Trash"   /* classic 7.x name (hidden) */
static TrashInfo gTrash[8];  /* small mount table (grow if needed) */
static int gTrashCount = 0;

/* Find slot for volume */
static TrashInfo* find_slot(VRefNum v) {
    for (int i = 0; i < gTrashCount; i++) {
        if (gTrash[i].vref == v) return &gTrash[i];
    }
    return NULL;
}

/* Get or create slot for volume */
static TrashInfo* ensure_slot(VRefNum v) {
    TrashInfo* s = find_slot(v);
    if (s) return s;

    if (gTrashCount < (int)(sizeof(gTrash) / sizeof(gTrash[0]))) {
        TrashInfo* new_slot = &gTrash[gTrashCount++];
        new_slot->vref = v;
        new_slot->dirTrash = 0;
        new_slot->itemCount = 0;
        new_slot->exists = false;
        return new_slot;
    }
    return NULL;
}

/* Initialize trash system */
bool Trash_Init(void) {
    gTrashCount = 0;
    memset(gTrash, 0, sizeof(gTrash));
    return true;
}

/* Called when volume is mounted */
bool Trash_OnVolumeMount(VRefNum vref) {
    TrashInfo* ti = ensure_slot(vref);
    if (!ti) return false;

    DirID d = 0;
    if (!VFS_EnsureHiddenFolder(vref, TRASH_NAME, &d)) {
        return false;
    }

    ti->dirTrash = d;
    ti->exists = true;

    /* Get initial item count */
    VFS_GetDirItemCount(vref, d, &ti->itemCount, false);

    return true;
}

/* Called when volume is unmounted */
bool Trash_OnVolumeUnmount(VRefNum vref) {
    TrashInfo* ti = find_slot(vref);
    if (ti) {
        ti->exists = false;
        ti->itemCount = 0;
    }
    return true;
}

/* Get trash directory for volume */
bool Trash_GetDir(VRefNum vref, DirID* outDir) {
    TrashInfo* ti = find_slot(vref);
    if (!ti || !ti->exists) return false;
    *outDir = ti->dirTrash;
    return true;
}

bool Trash_IsInside(VRefNum vref, FileID id) {
    DirID trash;
    if (!Trash_GetDir(vref, &trash)) return false;
    CatEntry e;
    for (int depth = 0; depth < 32 && id > 2; depth++) {       /* up the parents; the root is 2 */
        if ((DirID)id == trash) return true;
        if (!VFS_GetByID(vref, id, &e)) return false;
        id = e.parent;
    }
    return false;
}

/* Check if all trashes are empty */
bool Trash_IsEmptyAll(void) {
    return Trash_TotalItems() == 0;
}

/* Count total items across all volumes */
uint32_t Trash_TotalItems(void) {
    uint32_t sum = 0;
    for (int i = 0; i < gTrashCount; i++) {
        if (gTrash[i].exists) {
            uint32_t c = 0;                                    /* counted now: the cache is only as fresh as the last Trash call, and the Finder empties the Trash through the File Manager */
            if (VFS_GetDirItemCount(gTrash[i].vref, gTrash[i].dirTrash, &c, false)) gTrash[i].itemCount = c;
            sum += gTrash[i].itemCount;
        }
    }
    return sum;
}

/* Where each trashed item came from, so Put Away (and Undo) can send it back. In memory only: it goes into the
 * catalog (as classic Mac OS kept it in the Desktop database) with the real HFS write path. `seq` orders the moves. */
typedef struct { bool used; VRefNum vref; FileID id; DirID origin; uint32_t seq; int16_t locH, locV; } TrashOrigin;
static TrashOrigin g_orig[64];
static uint32_t g_origSeq;
uint32_t Trash_Sequence(void) { return g_origSeq; }
static void remember_origin(VRefNum v, FileID id, DirID origin, int16_t lh, int16_t lv) {
    int slot = -1;
    for (int i = 0; i < 64; i++) { if (g_orig[i].used && g_orig[i].vref == v && g_orig[i].id == id) { slot = i; break; } if (slot < 0 && !g_orig[i].used) slot = i; }
    if (slot < 0) { slot = 0; for (int i = 1; i < 64; i++) if (g_orig[i].seq < g_orig[slot].seq) slot = i; }      /* full: the oldest goes */
    g_orig[slot].used = true; g_orig[slot].vref = v; g_orig[slot].id = id; g_orig[slot].origin = origin; g_orig[slot].locH = lh; g_orig[slot].locV = lv; g_orig[slot].seq = ++g_origSeq;
}
/* Send one item in the Trash back to the folder it came from. */
bool Trash_PutBack(VRefNum v, FileID id) {
    DirID trashDir = 0; if (!Trash_GetDir(v, &trashDir)) return false;
    for (int i = 0; i < 64; i++) {
        if (!g_orig[i].used || g_orig[i].vref != v || g_orig[i].id != id) continue;
        const char* name = VFS_GetNameByID(v, trashDir, id); if (!name) return false;
        char base[32], unique[32]; strncpy(base, name, 31); base[31] = 0;
        if (!VFS_GenerateUniqueName(v, g_orig[i].origin, base, unique)) return false;
        if (!VFS_Move(v, trashDir, id, g_orig[i].origin, unique)) return false;
        VFS_SetItemLocation(v, id, g_orig[i].locH, g_orig[i].locV);                  /* back in its own spot */
        {   /* back on the desktop: its icon returns where it sat */


            CatEntry pe;
            if (g_orig[i].origin == Desktop_FolderDir(v) && VFS_Lookup(v, g_orig[i].origin, unique, &pe)) {
                Point pp; pp.h = g_orig[i].locH; pp.v = g_orig[i].locV;
                Desktop_AddFileIcon(unique, pp, id, pe.kind == kNodeDir, pe.type, pe.creator);
            }
        }
        g_orig[i].used = false;
        TrashInfo* ti = find_slot(v); if (ti) { uint32_t c = 0; VFS_GetDirItemCount(v, trashDir, &c, false); ti->itemCount = c; }
        return true;
    }
    return false;
}
/* Put back everything trashed after `mark` (a Trash_Sequence value): Undo of a Move to Trash. */
int Trash_PutBackSince(VRefNum v, uint32_t mark) {
    int n = 0;
    for (int i = 0; i < 64; i++) if (g_orig[i].used && g_orig[i].vref == v && g_orig[i].seq > mark) { if (Trash_PutBack(v, g_orig[i].id)) n++; }
    return n;
}

/* Move a file/folder to trash */
bool Trash_MoveNode(VRefNum vref, DirID parent, FileID id) {
    /* Refuse if busy or locked */
    if (VFS_IsOpenByAnyProcess(id)) return false;
    if (VFS_IsLocked(id)) return false;

    /* Get or create trash directory */
    DirID trashDir = 0;
    if (!Trash_GetDir(vref, &trashDir)) {
        if (!Trash_OnVolumeMount(vref) || !Trash_GetDir(vref, &trashDir)) {
            return false;
        }
    }

    /* Get original name */
    const char* original = VFS_GetNameByID(vref, parent, id);
    if (!original) return false;

    /* Generate unique name in trash */
    char unique[32];
    if (!VFS_GenerateUniqueName(vref, trashDir, original, unique)) {
        return false;
    }

    CatEntry oe; int16_t lh = 0, lv = 0;
    if (VFS_Lookup(vref, parent, original, &oe)) { lh = oe.locH; lv = oe.locV; }      /* where it sat, for Put Away */

    /* Move to trash */
    if (!VFS_Move(vref, parent, id, trashDir, unique)) {
        return false;
    }

    { FileID nid = 0; CatEntry ne; if (VFS_Lookup(vref, trashDir, unique, &ne)) nid = ne.id; remember_origin(vref, nid ? nid : id, parent, lh, lv); VFS_SetItemLocation(vref, nid ? nid : id, 0, 0); }   /* the Trash window places it afresh */

    /* Update cached count */
    TrashInfo* ti = find_slot(vref);
    if (ti) {
        uint32_t c = 0;
        VFS_GetDirItemCount(vref, trashDir, &c, false);
        ti->itemCount = c;
    }

    return true;
}

/* Empty all trash folders */
bool Trash_EmptyAll(bool force) {
    bool ok = true;

    for (int i = 0; i < gTrashCount; i++) {
        if (!gTrash[i].exists) continue;

        VRefNum v = gTrash[i].vref;
        DirID d = gTrash[i].dirTrash;

        /* Enumerate and delete contents */
        CatEntry* ents = (CatEntry*)NewPtr(sizeof(CatEntry) * 256);
        int n = 0;

        if (!ents || !VFS_Enumerate(v, d, ents, 256, &n)) {
            if (ents) DisposePtr((Ptr)ents);
            ok = false;
            continue;
        }

        for (int k = 0; k < n; k++) {
            if (!force && (VFS_IsLocked(ents[k].id) || VFS_IsOpenByAnyProcess(ents[k].id))) {
                ok = false;
                continue; /* skip locked/busy items */
            }

            if (!VFS_DeleteTree(v, d, ents[k].id)) {
                ok = false;
            }
        }

        DisposePtr((Ptr)ents);

        /* Refresh count */
        uint32_t c = 0;
        VFS_GetDirItemCount(v, d, &c, false);
        gTrash[i].itemCount = c;
    }

    return ok;
}

/* Open trash window (boot volume's trash for now) */
bool Trash_OpenDesktopWindow(void) {
    /* For now, just return true - will integrate with window manager later */
    return true;
}

/* Get appropriate icon for current trash state */
__attribute__((unused))
static const void* Trash_CurrentIcon(void) {
    /* Will be linked to icon system */



    return Trash_IsEmptyAll() ? IconSys_TrashEmpty() : IconSys_TrashFull();
}