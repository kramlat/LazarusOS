/*
 * ToolboxROM.h - interface between the kernel and the resident Toolbox ROM
 *
 * The ROM is a flat image built with the kernel's own toolchain (same ABI, same
 * data model), embedded in the EFI loader and copied into memory before the
 * kernel starts. The kernel finds it through a boot-info tag, then calls
 * Toolbox routines through the function table below, like the classic trap
 * table. Callers are unchanged: the kernel links thin thunks (rom_client.c)
 * under the original names.
 *
 * Adding a manager to the ROM = add its exports to ROM_EXPORTS, move its
 * sources from the kernel list to the ROM list in the Makefile, and add any new
 * host services it needs to RomHost.
 */
#ifndef TOOLBOX_ROM_H
#define TOOLBOX_ROM_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "SystemTypes.h"
#include "System71StdLib.h"
#include "MemoryMgr/MemoryManager.h"
#include "ResourceMgr/ResourceMgr.h"
#include "Gestalt/Gestalt.h"

/* Declared only in ResourceManager.h, whose other prototypes disagree with
 * ResourceMgr.h; restated here so the ROM table sees them. */
SInt16 OpenResFile(ConstStr255Param fileName);
SInt16 OpenResMemory(const unsigned char* data, UInt32 size);
void   CloseResMemory(SInt16 refNum);
void   GetIndString(StringPtr theString, SInt16 strListID, SInt16 index);
void   Gestalt_SetInitBit(int bit);     /* not in Gestalt.h; callers declare it themselves */

#define TOOLBOX_ROM_MAGIC     0x4D525A4Cu          /* 'LZRM' little-endian */
#define TOOLBOX_ROM_VERSION   1u
#define TOOLBOX_ROM_BASE      0x3000000ull         /* where the ROM is linked and loaded (48 MiB) */
#define MB2_TAG_TOOLBOX_ROM   0x4C5A5201u          /* private Multiboot2 tag: u64 header address */

/* Services the kernel lends to the ROM (the ROM must not link against the kernel). */
typedef struct RomHost {
    uint32_t version;
    uint32_t reserved;
    void   (*serial_puts)(const char *s);
    void   (*serial_putchar)(char c);
    void   (*serial_logf)(SystemLogModule module, SystemLogLevel level, const char *fmt, ...);
    UInt32 (*LMGetApplZone)(void);
    UInt32 (*LMGetMemTop)(void);
    UInt32 (*LMGetSysZone)(void);
    void   (*LMSetApplZone)(UInt32 v);
    void   (*LMSetMemTop)(UInt32 v);
    void   (*LMSetSysZone)(UInt32 v);
    /* File Manager: the Resource Manager reads resource forks through these. */
    OSErr  (*FSClose)(FileRefNum refNum);
    OSErr  (*FSOpenRF)(ConstStr255Param fileName, VolumeRefNum vRefNum, FileRefNum* refNum);
    OSErr  (*FSRead)(FileRefNum refNum, UInt32* count, void* buffer);
    OSErr  (*FSSetFPos)(FileRefNum refNum, UInt16 posMode, SInt32 posOffset);
} RomHost;

/* X(return type, name, (parameters), (arguments)) */
#define ROM_EXPORTS(X) \
    X(void*,  NewPtr,        (u32 n),                    (n)) \
    X(void*,  NewPtrClear,   (u32 n),                    (n)) \
    X(void,   DisposePtr,    (void *p),                  (p)) \
    X(Handle, NewHandle,     (u32 n),                    (n)) \
    X(Handle, NewHandleClear,(u32 n),                    (n)) \
    X(void,   DisposeHandle, (Handle h),                 (h)) \
    X(u32,    GetHandleSize, (Handle h),                 (h)) \
    X(bool,   SetHandleSize, (Handle h, u32 n),          (h, n)) \
    X(void,   HLock,         (Handle h),                 (h)) \
    X(void,   HUnlock,       (Handle h),                 (h)) \
    X(void,   InitZone,      (ZoneInfo *z, void *mem, u32 size, void **mt, u32 mc), (z, mem, size, mt, mc)) \
    X(u32,    FreeMem,       (void),                     ()) \
    X(u32,    HeapUsed,      (void),                     ()) \
    X(u32,    MaxMem,        (void),                     ()) \
    X(void*,  malloc,        (size_t n),                 (n)) \
    X(void,   free,          (void *p),                  (p)) \
    X(void*,  realloc,       (void *p, size_t n),        (p, n)) \
    X(void,   MemoryManager_CheckSuspectBlock, (const char *tag), (tag)) \
    X(bool,   MemoryManager_IsHeapPointer,     (const void *p),   (p)) \
    X(OSErr,  MemoryManager_MapToM68K,         (struct M68KAddressSpace *as), (as)) \
    /* Resource Manager */ \
    X(void,   InitResourceManager, (void),                                   ()) \
    X(SInt16, OpenResFile,         (ConstStr255Param fileName),              (fileName)) \
    X(SInt16, OpenResMemory,       (const unsigned char* data, UInt32 size), (data, size)) \
    X(void,   CloseResFile,        (SInt16 refNum),                          (refNum)) \
    X(void,   CloseResMemory,      (SInt16 refNum),                          (refNum)) \
    X(void,   UseResFile,          (SInt16 refNum),                          (refNum)) \
    X(SInt16, CurResFile,          (void),                                   ()) \
    X(OSErr,  ResError,            (void),                                   ()) \
    X(Handle, GetResource,         (ResType t, ResID id),                    (t, id)) \
    X(Handle, Get1Resource,        (ResType t, ResID id),                    (t, id)) \
    X(Handle, GetIndResource,      (ResType t, SInt16 i),                    (t, i)) \
    X(Handle, Get1IndResource,     (ResType t, SInt16 i),                    (t, i)) \
    X(SInt16, CountResources,      (ResType t),                              (t)) \
    X(SInt16, Count1Resources,     (ResType t),                              (t)) \
    X(void,   LoadResource,        (Handle h),                               (h)) \
    X(void,   ReleaseResource,     (Handle h),                               (h)) \
    X(void,   RemoveResource,      (Handle h),                               (h)) \
    X(void,   WriteResource,       (Handle h),                               (h)) \
    X(void,   AddResource,         (Handle h, ResType t, ResID id, ConstStr255Param name), (h, t, id, name)) \
    X(void,   GetResInfo,          (Handle h, ResID* id, ResType* t, char* name), (h, id, t, name)) \
    X(Size,   GetResourceSizeOnDisk, (Handle h),                             (h)) \
    X(void,   GetIndString,        (StringPtr s, SInt16 listID, SInt16 index), (s, listID, index)) \
    /* Gestalt Manager */ \
    X(OSErr,  Gestalt,             (OSType selector, long* response),        (selector, response)) \
    X(UInt16, Gestalt_GetMachineType, (void),                                ()) \
    X(Boolean, Gestalt_Has,        (OSType selector),                        (selector)) \
    X(OSErr,  Gestalt_Init,        (void),                                   ()) \
    X(void,   Gestalt_SetInitBit,  (int bit),                                (bit)) \
    X(OSErr,  GetSysEnv,           (short versionRequested, SysEnvRec* answer), (versionRequested, answer)) \
    X(OSErr,  NewGestalt,          (OSType selector, GestaltProc proc),      (selector, proc))

typedef struct ToolboxROM {
    uint32_t magic;
    uint32_t version;
    uint32_t table_size;
    uint32_t reserved;
    void     (*rom_init)(const RomHost *host);    /* call once, before anything else */
    uint32_t *total_memory_kb;                    /* kernel stores the detected RAM here */
    void     (*memory_init)(void);                /* the ROM's own InitMemoryManager body */
#define ROM_FIELD(ret, name, params, args) ret (*name) params;
    ROM_EXPORTS(ROM_FIELD)
#undef ROM_FIELD
} ToolboxROM;

/* Header at the very start of the flat ROM image. */
typedef struct RomImageHeader {
    uint32_t magic;
    uint32_t version;
    uint64_t base;          /* link address */
    uint64_t file_end;      /* end of the bytes stored in the image */
    uint64_t mem_end;       /* end including zero-initialised data */
    const ToolboxROM *table;
} RomImageHeader;

#endif /* TOOLBOX_ROM_H */
