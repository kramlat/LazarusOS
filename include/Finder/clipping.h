/* clipping.h - clipping files: what is dragged out of the Scrapbook (or any document) and dropped on the desktop or a folder. */
#ifndef FINDER_CLIPPING_H
#define FINDER_CLIPPING_H
#include "SystemTypes.h"
#include "FS/vfs.h"
#include <stddef.h>

#define kClippingCreator FOURCC('d','r','a','g')
#define kClipText    FOURCC('c','l','p','t')
#define kClipPicture FOURCC('c','l','p','p')
#define kClipSound   FOURCC('c','l','p','s')
#define kClipUnknown FOURCC('c','l','p','u')

/* The file type a flavor ('TEXT', 'PICT', 'snd ') is kept under, kClipUnknown for any other. */
UInt32 Clipping_TypeFor(UInt32 flavor);
/* Is this file type one of the four clipping types? */
Boolean Clipping_IsClippingType(UInt32 type);
/* A new clipping file in the folder: empty data fork, the flavor's data at resource ID 256 and a 'drag' resource (ID 128) listing it.
 * Named "picture clipping" and so on, made unique. */
Boolean Clipping_Create(VRefNum vref, DirID dir, UInt32 flavor, const void* data, long len, FileID* id);
/* What the System file's tables say about a clipping type ('fmap' 9710 -> 'STR#' 9700 for the kind name, 'fmap' -6046 for the icon):
 * the name copied to out (true), or false when the type is no clipping. */
Boolean Clipping_KindName(UInt32 type, char* out, size_t outSize);
/* The 'ICN#' ID the System's 'fmap' -6046 gives a file type (a clipping, a desk accessory), 0 when the table has none for it. */
SInt16 Finder_FmapIconID(UInt32 type);
/* Follow the pointer with an dragRect until the button comes up (the Drag Manager holds the item), then drop on a folder window or the desktop. */
OSErr Clipping_DragOut(UInt32 flavor, const Rect* dragRect, const void* data, long len);
/* The picture, text or sound a clipping file holds: a new handle (dispose it), its flavor and its exact length; NULL when the file holds none. */
Handle Clipping_Load(VRefNum vref, FileID id, UInt32* flavor, long* len);
#endif
