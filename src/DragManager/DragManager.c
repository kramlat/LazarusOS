/*
 * DragManager.c - the Drag Manager's data model
 *
 * A drag is a set of items, each carrying flavors (a four-letter type, some data, flags). A source adds the flavors it can
 * supply; a receiver asks for the ones it understands. The Finder describes dragged files with 'hfs ' flavors, and the same
 * flavors are what the Scrap Manager keeps for Copy. Tracking the pointer is the caller's: the Finder runs its own loop and
 * hands the drop to whichever of its windows is under the pointer.
 */
#include "DragManager/DragManager.h"
#include <string.h>

typedef struct { FlavorType type; UInt32 flags; SInt32 size; unsigned char data[kDragMaxFlavorData]; } DragFlavor;
typedef struct { ItemReference ref; UInt16 nflavors; DragFlavor fl[kDragMaxFlavors]; } DragItem;
typedef struct { int used; UInt16 nitems; DragItem it[kDragMaxItems]; } DragRec;

static DragRec g_drags[kDragMaxDrags];

static DragRec* Find(DragReference d) { return (d >= 1 && d <= kDragMaxDrags && g_drags[d - 1].used) ? &g_drags[d - 1] : 0; }
static DragItem* FindItem(DragRec* r, ItemReference item) { for (UInt16 i = 0; i < r->nitems; i++) if (r->it[i].ref == item) return &r->it[i]; return 0; }
static DragFlavor* FindFlavor(DragItem* it, FlavorType t) { for (UInt16 i = 0; i < it->nflavors; i++) if (it->fl[i].type == t) return &it->fl[i]; return 0; }

OSErr NewDrag(DragReference* drag) {
    for (int i = 0; i < kDragMaxDrags; i++) if (!g_drags[i].used) { memset(&g_drags[i], 0, sizeof g_drags[i]); g_drags[i].used = 1; *drag = (DragReference)(i + 1); return 0; }
    return -108;   /* memFullErr */
}
OSErr DisposeDrag(DragReference drag) { DragRec* r = Find(drag); if (!r) return -1856; r->used = 0; return 0; }   /* badDragRefErr */
OSErr AddDragItemFlavor(DragReference drag, ItemReference item, FlavorType type, const void* data, SInt32 size, UInt32 flags) {
    DragRec* r = Find(drag); if (!r) return -1856;
    if (size < 0 || size > kDragMaxFlavorData) return -108;
    DragItem* it = FindItem(r, item);
    if (!it) { if (r->nitems >= kDragMaxItems) return -108; it = &r->it[r->nitems++]; it->ref = item; it->nflavors = 0; }
    DragFlavor* f = FindFlavor(it, type);
    if (!f) { if (it->nflavors >= kDragMaxFlavors) return -108; f = &it->fl[it->nflavors++]; }
    f->type = type; f->flags = flags; f->size = size; if (data && size) memcpy(f->data, data, (size_t)size);
    return 0;
}
OSErr CountDragItems(DragReference drag, UInt16* count) { DragRec* r = Find(drag); if (!r) return -1856; *count = r->nitems; return 0; }
OSErr GetDragItemReferenceNumber(DragReference drag, UInt16 index, ItemReference* item) {
    DragRec* r = Find(drag); if (!r) return -1856; if (index < 1 || index > r->nitems) return -1858; *item = r->it[index - 1].ref; return 0;   /* badDragItemErr */
}
OSErr CountDragItemFlavors(DragReference drag, ItemReference item, UInt16* count) {
    DragRec* r = Find(drag); if (!r) return -1856; DragItem* it = FindItem(r, item); if (!it) return -1858; *count = it->nflavors; return 0;
}
OSErr GetFlavorType(DragReference drag, ItemReference item, UInt16 index, FlavorType* type) {
    DragRec* r = Find(drag); if (!r) return -1856; DragItem* it = FindItem(r, item); if (!it) return -1858;
    if (index < 1 || index > it->nflavors) return -1859;
    *type = it->fl[index - 1].type;
    return 0;   /* badDragFlavorErr */
}
OSErr GetFlavorFlags(DragReference drag, ItemReference item, FlavorType type, UInt32* flags) {
    DragRec* r = Find(drag); if (!r) return -1856; DragItem* it = FindItem(r, item); if (!it) return -1858;
    DragFlavor* f = FindFlavor(it, type); if (!f) return -1859; *flags = f->flags; return 0;
}
OSErr GetFlavorDataSize(DragReference drag, ItemReference item, FlavorType type, SInt32* size) {
    DragRec* r = Find(drag); if (!r) return -1856; DragItem* it = FindItem(r, item); if (!it) return -1858;
    DragFlavor* f = FindFlavor(it, type); if (!f) return -1859; *size = f->size; return 0;
}
OSErr GetFlavorData(DragReference drag, ItemReference item, FlavorType type, void* data, SInt32* size, UInt32 offset) {
    DragRec* r = Find(drag); if (!r) return -1856; DragItem* it = FindItem(r, item); if (!it) return -1858;
    DragFlavor* f = FindFlavor(it, type); if (!f) return -1859;
    if ((SInt32)offset > f->size) return -1859;
    SInt32 n = f->size - (SInt32)offset; if (*size < n) n = *size;
    if (n > 0) memcpy(data, f->data + offset, (size_t)n);
    *size = n; return 0;
}
