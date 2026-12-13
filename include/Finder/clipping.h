/* clipping.h - clipping files: what is dragged out of the Scrapbook (or any document) and dropped on the desktop or a folder. */
#ifndef FINDER_CLIPPING_H
#define FINDER_CLIPPING_H
#include "SystemTypes.h"
#include "FS/vfs.h"

#define kClippingCreator FOURCC('d','r','a','g')
#define kClipText    FOURCC('c','l','p','t')
#define kClipPicture FOURCC('c','l','p','p')
#define kClipSound   FOURCC('c','l','p','s')
#define kClipUnknown FOURCC('c','l','p','u')

/* The file type a flavor ('TEXT', 'PICT', 'snd ') is kept under, kClipUnknown for any other. */
UInt32 Clipping_TypeFor(UInt32 flavor);
/* A new clipping file in the folder: empty data fork, the flavor's data at resource ID 256 and a 'drag' resource (ID 128) listing it.
 * Named "picture clipping" and so on, made unique. */
Boolean Clipping_Create(VRefNum vref, DirID dir, UInt32 flavor, const void* data, long len, FileID* id);
/* Follow the pointer with an dragRect until the button comes up (the Drag Manager holds the item), then drop on a folder window or the desktop. */
OSErr Clipping_DragOut(UInt32 flavor, const Rect* dragRect, const void* data, long len);
#endif
