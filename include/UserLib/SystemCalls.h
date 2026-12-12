/* SystemCalls.h - the system calls the ring-3 shared libraries (MemoryLib, ResourceLib) make: InterfaceLib's File Manager and memory calls. */
#ifndef USERLIB_SYSTEMCALLS_H
#define USERLIB_SYSTEMCALLS_H
#include "SystemTypes.h"

unsigned long LZAllocPages(unsigned long bytes);                 /* more zeroed read-write memory for this process: its address, 0 if none */
short HOpenRF(short vRefNum, long dirID, ConstStr255Param name, char permission, short* refNum);
short HCreate(short vRefNum, long dirID, ConstStr255Param name, unsigned long creator, unsigned long fileType);
short FSRead(short refNum, long* count, void* buffer);
short FSWrite(short refNum, long* count, const void* buffer);
short FSClose(short refNum);
short GetEOF(short refNum, long* logEOF);
short SetEOF(short refNum, long logEOF);
short SetFPos(short refNum, short mode, long offset);
short LZGetBootVRef(void);
short LZGetSystemFolder(short* vRefNum, long* dirID);

#endif
