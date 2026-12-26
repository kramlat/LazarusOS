/* forkres.h - one resource out of a classic resource fork, without reading the whole fork.
 * An application's fork carries its icons and can run to megabytes; code that wants a BNDL, a code fragment or an icon reads the header and
 * the map and then only the resource it asked for. */
#ifndef FS_FORKRES_H
#define FS_FORKRES_H

#include <stdint.h>
#include "FS/vfs.h"

#define FORKRES_FIRST INT32_MIN     /* as the ID: the first resource of the type */
#define FORKRES_NOTFOUND (-192)     /* resNotFound: no such resource (or a fork that is not one) */
#define FORKRES_NOMEM    (-108)     /* memFullErr */

/* 0 and *out a Ptr (NewPtr) holding the resource's data, *size its length; the caller disposes it. `f` is an open resource fork. */
int ForkRes_Read(VFSFile* f, uint32_t type, int32_t id, uint8_t** out, uint32_t* size);

#endif
