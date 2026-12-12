/* ResourceLib.h - the Resource Manager for ring-3 programs: the shared library System Folder:Extensions:ResourceLib. */
#ifndef USERLIB_RESOURCELIB_H
#define USERLIB_RESOURCELIB_H
#include "SystemTypes.h"

short   ResError(void);
short   CurResFile(void);
void    UseResFile(short refNum);
short   HOpenResFile(short vRefNum, long dirID, ConstStr255Param fileName, char permission);
short   OpenResFile(ConstStr255Param fileName);
void    HCreateResFile(short vRefNum, long dirID, ConstStr255Param fileName);
short   FSpOpenResFile(const FSSpec* spec, char permission);
void    FSpCreateResFile(const FSSpec* spec, OSType creator, OSType fileType, short scriptTag);
Handle  Get1Resource(OSType type, short id);
Handle  GetResource(OSType type, short id);
Handle  GetNamedResource(OSType type, ConstStr255Param name);
short   Count1Resources(OSType type);
short   CountResources(OSType type);
Handle  Get1IndResource(OSType type, short index);
Handle  GetIndResource(OSType type, short index);
int     GetResEntry(short refNum, int index, OSType* type, short* id, unsigned char* name, long* size);   /* one map entry, without loading its data */
Handle  LoadResource(Handle h);
void    GetResInfo(Handle h, short* id, OSType* type, unsigned char* name);
short   GetResAttrs(Handle h);
long    GetResourceSizeOnDisk(Handle h);
long    SizeResource(Handle h);
void    ChangedResource(Handle h);
void    WriteResource(Handle h);
void    ReleaseResource(Handle h);
void    AddResource(Handle data, OSType type, short id, ConstStr255Param name);
void    RemoveResource(Handle h);
void    SetResInfo(Handle h, short id, ConstStr255Param name);
void    UpdateResFile(short refNum);
void    CloseResFile(short refNum);

#endif
