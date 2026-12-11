/*
 * sys71_stubs.h - Function declarations for System 7.1 stubs
 *
 * This header provides declarations for stub functions defined in sys71_stubs.c
 */

#ifndef SYS71_STUBS_H
#define SYS71_STUBS_H

#include "MacTypes.h"
#include "QuickDraw/QuickDraw.h"
#include "EventManager/EventTypes.h"
#include "WindowManager/WindowManager.h"
#include "ControlManager/ControlManager.h"
#include "TextEdit/TextEdit.h"

/* Platform Menu System */
void Platform_InitMenuSystem(void);
void Platform_CleanupMenuSystem(void);
void Platform_EraseMenuBar(void);

/* Control Manager */
void InitControlManager_Sys7(void);

/* Expand Memory (Low Memory Globals) */
void ExpandMemInit(void);
void ExpandMemInitKeyboard(void);
void ExpandMemSetAppleTalkInactive(void);
void ExpandMemInstallDecompressor(void);
void ExpandMemCleanup(void);
void ExpandMemDump(void);
Boolean ExpandMemValidate(void);

/* Finder */
void FinderEventLoop(void);

/* Window Manager */
OSErr InitializeWindowManager(void);

/* System */
long sysconf(int name);

/* Event Handling */

/* Alias Manager */
OSErr ResolveAliasFile(const FSSpec* spec, FSSpec* target, Boolean* wasAliased, Boolean* wasFolder);
OSErr NewAlias(const FSSpec* fromFile, const FSSpec* target, AliasHandle* alias);

/* File System Spec */
OSErr FSpCreateResFile(const FSSpec* spec, OSType creator, OSType fileType, SInt16 scriptTag);
OSErr FSpCreate(const FSSpec* spec, OSType creator, OSType fileType, SInt16 scriptTag);
OSErr FSpOpenDF(const FSSpec* spec, SInt16 permission, SInt16* refNum);
OSErr FSpOpenResFile(const FSSpec* spec, SInt16 permission);
OSErr FSpDelete(const FSSpec *spec);
OSErr FSpGetFInfo(const FSSpec* spec, FInfo* fndrInfo);
OSErr FSpSetFInfo(const FSSpec* spec, const FInfo* fndrInfo);
OSErr FSpDirDelete(const FSSpec *spec);
OSErr FSpCatMove(const FSSpec *source, const FSSpec *dest);

/* Parameter Block */
/* Note: PBHGetVInfoSync, PBGetCatInfoSync declared in FileMgr/file_manager.h */

/* File Manager */
OSErr SetEOF(short refNum, long logEOF);
OSErr GetEOF(short refNum, long* logEOF);

/* Memory Manager */
/* Note: BlockMoveData, NewPtr, NewHandle, DisposeHandle, GetHandleSize declared in MemoryMgr/MemoryManager.h */
// void BlockMoveData(const void *srcPtr, void *destPtr, Size byteCount);
// Ptr NewPtr(Size byteCount);
// Handle NewHandle(Size byteCount);
// void DisposeHandle(Handle h);
// Size GetHandleSize(Handle h);

/* FindFolder */
OSErr GenerateUniqueTrashName(Str255 baseName, Str255 uniqueName);

/* Geometry/Math */
long long __divdi3(long long a, long long b);

/* POSIX */
int sched_yield(void);

/* Runtime stubs */

/* QuickDraw */
typedef void (*DeskHookProc)(RgnHandle invalidRgn);
void SetDeskHook(DeskHookProc proc);
void WM_Update(void);
/* Moved to FontManagerCore.c
void TextSize(short size);
void TextFont(short font);
void TextFace(short face);
*/
OSErr HandleGetInfo(void);

/* Miscellaneous */
OSErr HandleGrowWindow(WindowPtr window, EventRecord* event);
void DoActivate(WindowPtr window, Boolean becomingActive);
void DoBackgroundTasks(void);
/* Note: ShowConfirmDialog declared in Finder/finder.h */
OSErr ScanDirectoryForDesktopEntries(SInt16 vRefNum, SInt32 dirID, SInt16 databaseRefNum);


/* Shared with other source files (formerly extern copies) */


/* Shared with other source files (formerly extern copies) */
extern void InitRegistryIfNeeded(void);
extern char* fgets(char*, int, void*);
extern size_t fread(void* ptr, size_t size, size_t nmemb, void* stream);
extern int fseek(void* stream, long offset, int whence);
extern long ftell(void* stream);

int TrapDispatcher_SetTrapAddress(UInt16 trap_number, UInt16 trap_word, void* handler);
#endif /* SYS71_STUBS_H */
