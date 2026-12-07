#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "FS/vfs.h"  /* Use existing types from VFS */

typedef struct {
    VRefNum vref;
    DirID   dirTrash;     // ID of the trash folder on this volume
    uint32_t itemCount;   // cached number of items (for "full/empty" icon)
    bool     exists;
} TrashInfo;

bool Trash_Init(void);                         // called at boot
bool Trash_OnVolumeMount(VRefNum vref);        // ensure per-volume Trash exists
bool Trash_OnVolumeUnmount(VRefNum vref);      // cleanup cache

bool Trash_GetDir(VRefNum vref, DirID* outDir);
bool Trash_IsInside(VRefNum vref, FileID id);   /* is this item in the Trash, however deep? Opening or running it is refused until it is taken out */
bool Trash_IsEmptyAll(void);
uint32_t Trash_TotalItems(void);               // sum across volumes

// operations
bool Trash_MoveNode(VRefNum vref, DirID parent, FileID id); // move to that volume's Trash
bool Trash_PutBack(VRefNum vref, FileID id);                 // an item in the Trash goes back where it came from
int  Trash_PutBackSince(VRefNum vref, uint32_t mark);        // ... everything trashed after a Trash_Sequence() mark
uint32_t Trash_Sequence(void);
bool Trash_EmptyAll(bool force);               // permanently deletes on ALL mounted volumes
bool Trash_OpenDesktopWindow(void);            // opens aggregated view (optional)