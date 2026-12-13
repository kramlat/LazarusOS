/*
 * ResourceMgr.h - Public Resource Manager API
 * Based on Inside Macintosh: More Macintosh Toolbox
 * Clean-room implementation for read-only resource access
 */

#ifndef RESOURCE_MGR_H
#define RESOURCE_MGR_H

#include "SystemTypes.h"

/* Resource Manager Error Codes
 * Most are already defined in SystemTypes.h, only add missing ones
 */
enum {
    noMemForRsrc    = -188,  /* Not enough memory for resource */
    badRefNum       = -1000, /* Bad reference number */
    resFileNotOpen  = -1001  /* Resource file not open */
};

/* Resource Attributes are already defined in SystemTypes.h */

/* Core Resource Manager Functions */
/* Note: InitResourceManager returns void to match existing declaration */
void InitResourceManager(void);
void ShutdownResourceManager(void);

/* Resource Loading Functions */
Handle GetResource(ResType theType, ResID theID);
Handle Get1Resource(ResType theType, ResID theID);
Handle GetNamedResource(ResType theType, ConstStr255Param name);
Handle Get1NamedResource(ResType theType, ConstStr255Param name);

/* Resource Information */
/* Use char* for name to match existing declaration */
void GetResInfo(Handle theResource, ResID *theID, ResType *theType, char* name);
Size GetResourceSizeOnDisk(Handle theResource);
Size GetMaxResourceSize(Handle theResource);

/* Resource Release */
void ReleaseResource(Handle theResource);
void DetachResource(Handle theResource);
void LoadResource(Handle theResource);

/* Resource File Management */
SInt16 CurResFile(void);
SInt16 HomeResFile(Handle theResource);
void UseResFile(SInt16 refNum);
/* Note: OpenResFile declared in ResourceMgr/resource_manager.h */
// SInt16 OpenResFile(const unsigned char* fileName);
void CloseResFile(SInt16 refNum);

/* Error Handling */
OSErr ResError(void);
void SetResLoad(Boolean load);

/* Resource Attributes (stubs for read-only) */
SInt16 GetResAttrs(Handle theResource);
void SetResAttrs(Handle theResource, SInt16 attrs);
void ChangedResource(Handle theResource);

/* Write operations (stubs returning errors for read-only) */
void AddResource(Handle theData, ResType theType, ResID theID, ConstStr255Param name);
void RemoveResource(Handle theResource);
void WriteResource(Handle theResource);
void UpdateResFile(SInt16 refNum);

/* The System file is written back through a writer the kernel registers: it stores the whole new resource fork. A pending edit is
 * written a couple of seconds after it was made (ResMgr_FlushIfDue, from the input poll). */
typedef OSErr (*SystemForkWriter)(const void* image, UInt32 size);
void ResMgr_SetSystemForkWriter(SystemForkWriter writer);
void ResMgr_FlushIfDue(void);

/* Additional utilities */
SInt16 CountResources(ResType theType);
SInt16 Count1Resources(ResType theType);
Handle GetIndResource(ResType theType, SInt16 index);
Boolean SetSystemResourceData(ResType theType, ResID theID, const void* data, UInt32 len);   /* overwrites (or adds) one resource of the System file; UpdateResFile(0) writes it */
Handle GetResourceCopy(ResType theType, ResID theID);   /* a fresh handle holding a copy of the resource, owned by the caller: nothing is cached or remembered (for big resources that are looked at once) */
Boolean GetIndResourceID(ResType theType, SInt16 index, ResID* id);   /* the ID of the index'th resource of the type across the open files, read from the map (nothing is loaded) */
Handle Get1IndResource(ResType theType, SInt16 index);
void GetIndType(ResType *theType, SInt16 index);
void Get1IndType(ResType *theType, SInt16 index);
SInt16 CountTypes(void);
SInt16 Count1Types(void);
SInt16 UniqueID(ResType theType);
SInt16 Unique1ID(ResType theType);


/* Shared with other source files (formerly extern copies) */
extern const unsigned char patterns_rsrc_data[];
extern const unsigned int patterns_rsrc_size;

#endif /* RESOURCE_MGR_H */