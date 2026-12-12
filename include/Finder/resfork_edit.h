/* resfork_edit.h - changes the resource fork of any file on a volume: take resources out, put resources in, or make a new file
 * carrying some. It is what moving a resource between suitcases is made of. (The System file the system itself is running from is
 * written by the Resource Manager; see ResourceMgr/SystemFileWriter.h.) */
#ifndef INCLUDE_FINDER_RESFORK_EDIT_H
#define INCLUDE_FINDER_RESFORK_EDIT_H

#include <stdbool.h>
#include <stdint.h>
#include "FS/vfs.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct { uint32_t type; int16_t id; } ResRef;
typedef struct {
    uint32_t type; int16_t id; uint8_t attrs;
    const char* name;                     /* the resource's name, or NULL */
    const void* data; uint32_t len;
} ResPut;

/* Reads one resource's data from a file's resource fork into out (at most max bytes); its attributes and name too, if asked.
 * out may be NULL to ask only for the length. Returns its length, or -1 if the file or resource is not there. */
int32_t ResFork_Get(VRefNum vref, FileID file, uint32_t type, int16_t id, void* out, uint32_t max, uint8_t* attrs, char name[32]);

/* The file's resource fork with the resources in 'out' removed and those in 'in' added (an added resource replaces one with the
 * same type and ID). The new fork is built first and written only when it is whole. Returns 0, or a negative error. */
int ResFork_Edit(VRefNum vref, FileID file, const ResRef* out, int nOut, const ResPut* in, int nIn);

/* A new file in a folder, of the given type and creator, whose resource fork holds the resources in 'in'. Returns 0 and its ID, or a negative error. */
int ResFork_Create(VRefNum vref, DirID dir, const char* name, uint32_t type, uint32_t creator, const ResPut* in, int nIn, FileID* newID);

#ifdef __cplusplus
}
#endif
#endif
