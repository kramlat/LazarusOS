/* DragManager.h - the Drag Manager: items with typed flavors, shared by drags between windows and by the Scrap Manager's file flavors. */
#ifndef DRAGMANAGER_H
#define DRAGMANAGER_H
#include "SystemTypes.h"

typedef UInt32 DragReference;
typedef UInt32 ItemReference;
typedef UInt32 FlavorType;
enum { kDragMaxFlavorData = 512, kDragMaxItems = 32, kDragMaxFlavors = 6, kDragMaxDrags = 8 };
/* the flavor of a file or folder: a type/creator, the Finder flags and where it is (the Drag Manager's 'hfs ') */
#define kFlavorTypeHFS 0x68667320

OSErr NewDrag(DragReference* drag);
OSErr DisposeDrag(DragReference drag);
OSErr AddDragItemFlavor(DragReference drag, ItemReference item, FlavorType type, const void* data, SInt32 size, UInt32 flags);
OSErr CountDragItems(DragReference drag, UInt16* count);
OSErr GetDragItemReferenceNumber(DragReference drag, UInt16 index, ItemReference* item);
OSErr CountDragItemFlavors(DragReference drag, ItemReference item, UInt16* count);
OSErr GetFlavorType(DragReference drag, ItemReference item, UInt16 index, FlavorType* type);
OSErr GetFlavorFlags(DragReference drag, ItemReference item, FlavorType type, UInt32* flags);
OSErr GetFlavorDataSize(DragReference drag, ItemReference item, FlavorType type, SInt32* size);
OSErr GetFlavorData(DragReference drag, ItemReference item, FlavorType type, void* data, SInt32* size, UInt32 offset);
#endif
