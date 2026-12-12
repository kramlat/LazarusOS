/* MemoryLib.h - the Memory Manager for ring-3 programs: the shared library System Folder:Extensions:MemoryLib. A program that includes
 * this imports these from "MemoryLib" (scripts/elf2pef.pl --import NAME=MemoryLib). */
#ifndef USERLIB_MEMORYLIB_H
#define USERLIB_MEMORYLIB_H
#include "SystemTypes.h"

Ptr     NewPtr(Size byteCount);
void    DisposePtr(Ptr p);
Size    GetPtrSize(Ptr p);
Handle  NewHandle(Size byteCount);
Handle  NewHandleClear(Size byteCount);
void    DisposeHandle(Handle h);
Size    GetHandleSize(Handle h);
void    SetHandleSize(Handle h, Size newSize);
void    HLock(Handle h);
void    HUnlock(Handle h);
void    BlockMove(const void* src, void* dst, Size count);
void    BlockMoveData(const void* src, void* dst, Size count);
OSErr   MemError(void);
Size    FreeMem(void);
Size    MaxMem(Size* grow);

#endif
