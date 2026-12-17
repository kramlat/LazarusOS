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
#include "TimeManager/TimeManager.h"
#include "TimeManager/MicrosecondTimer.h"
#include "SoundManager/SoundBackend.h"
#include "ExtensionManager/ExtensionManager.h"
#include "ExtensionManager/CDEFLoader.h"
#include "ExtensionManager/ControlPanelManager.h"
#include "ExtensionManager/DefLoader.h"
#include "ExtensionManager/DRVRLoader.h"
#include "ExtensionManager/FKEYLoader.h"
#include "ControlManager/ControlManager.h"
#include "ColorManager.h"
#include "SoundManager/SoundManager.h"
#include "SoundManager/SoundEffects.h"
#include "PatternMgr/pattern_manager.h"
#include "PatternMgr/pattern_resources.h"
#include "MemoryMgr/MemoryManager.h"
#include "ResourceManager.h"

/* Declared only in ResourceManager.h, whose other prototypes disagree with
 * ResourceMgr.h; restated here so the ROM table sees them. */
UInt32 TickCount(void);                 /* the Time Manager owns it; event_manager.h also declares it */
void   Gestalt_SetInitBit(int bit);     /* not in Gestalt.h; callers declare it themselves */

#define TOOLBOX_ROM_MAGIC     0x4D525A4Cu          /* 'LZRM' little-endian */
#define TOOLBOX_ROM_VERSION   1u
#define TOOLBOX_ROM_BASE      0x3000000ull         /* where the ROM is linked and loaded (48 MiB) */
#define MB2_TAG_TOOLBOX_ROM   0x4C5A5201u          /* private Multiboot2 tag: u64 header address */
#define MB2_TAG_SYSTEM_FORK   0x4C5A5202u          /* private Multiboot2 tag: u64 address, u64 size of the System file's resource fork */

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
    /* Control Manager: extensions register control definitions with it. */
    void   (*RegisterControlType)(SInt16 procID, ControlDefProcPtr defProc);
    /* Hardware: port I/O for the sound drivers. */
    uint8_t (*hal_inb)(uint16_t port);
    void    (*hal_outb)(uint16_t port, uint8_t value);
    /* What QuickDraw (now in the ROM) needs from the kernel. */
    uint32_t (*pack_color)(uint8_t r, uint8_t g, uint8_t b);
    void    (*GetMouse)(Point* mouseLoc);                                          /* Event Manager */
    void    (*InvalidateCursor)(void);                                             /* cursor repaint */
    Boolean (*IsMenuTrackingNew)(void);                                            /* Menu Manager */
    Boolean (*IsMonochrome)(void);                                                 /* Appearance */
    double  (*atan2)(double y, double x);                                          /* math */
    double  (*cos)(double x);
    double  (*sin)(double x);
    /* Formatting: the ROM's snprintf is built on the kernel's vsnprintf. */
    int     (*vsnprintf)(char* str, size_t size, const char* format, __builtin_va_list args);
    /* The System file's resource fork, read by the loader from the blessed System Folder of the
     * boot volume (NULL if the volume has none). The Resource Manager opens it as the System
     * resource file. Appended last: the ROM reaches earlier fields by fixed offset. */
    const void* system_fork;
    uint32_t    system_fork_size;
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
    X(Boolean, SetSystemResourceData, (ResType t, ResID id, const void* data, UInt32 len), (t, id, data, len)) \
    X(Handle, GetResourceCopy,     (ResType t, ResID id),                    (t, id)) \
    X(Boolean, GetIndResourceID,   (ResType t, SInt16 i, ResID* id),         (t, i, id)) \
    X(Handle, Get1IndResource,     (ResType t, SInt16 i),                    (t, i)) \
    X(SInt16, CountResources,      (ResType t),                              (t)) \
    X(SInt16, Count1Resources,     (ResType t),                              (t)) \
    X(void,   LoadResource,        (Handle h),                               (h)) \
    X(void,   ReleaseResource,     (Handle h),                               (h)) \
    X(void,   RemoveResource,      (Handle h),                               (h)) \
    X(void,   WriteResource,       (Handle h),                               (h)) \
    X(void,   AddResource,         (Handle h, ResType t, ResID id, ConstStr255Param name), (h, t, id, name)) \
    X(void,   ChangedResource,     (Handle h),                                                   (h)) \
    X(void,   SetResAttrs,         (Handle h, SInt16 attrs),                                     (h, attrs)) \
    X(void,   UpdateResFile,       (SInt16 refNum),                                              (refNum)) \
    X(void,   ResMgr_SetSystemForkWriter, (SystemForkWriter writer),                             (writer)) \
    X(void,   ResMgr_FlushIfDue,   (void),                                                       ()) \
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
    X(OSErr,  NewGestalt,          (OSType selector, GestaltProc proc),      (selector, proc)) \
    /* Time Manager */ \
    X(OSErr,  InitTimeManager,     (void),                                   ()) \
    X(OSErr,  InsTime,             (TMTask* task),                           (task)) \
    X(OSErr,  RmvTime,             (TMTask* task),                           (task)) \
    X(OSErr,  PrimeTime,           (TMTask* task, UInt32 microseconds),      (task, microseconds)) \
    X(OSErr,  CancelTime,          (TMTask* task),                           (task)) \
    X(OSErr,  MicrosecondDelay,    (UInt32 microseconds),                    (microseconds)) \
    X(UInt32, TickCount,           (void),                                   ()) \
    X(void,   TimeManager_DrainDeferred, (UInt32 maxTasks, UInt32 maxMicros), (maxTasks, maxMicros)) \
    X(void,   TimeManager_TimerISR, (void),                                  ()) \
    /* Extension Manager and its loaders */ \
    X(OSErr,  ExtensionManager_Initialize,       (void),                     ()) \
    X(OSErr,  ExtensionManager_LoadAllExtensions, (void),                    ()) \
    X(SInt16, ExtensionManager_ScanForExtensions, (Boolean rescan),          (rescan)) \
    X(SInt16, ExtensionManager_GetActiveCount,   (void),                     ()) \
    /* Sound backends, registered by the audio extensions */ \
    X(void,   SoundBackend_RegisterVirtio,       (void),                     ()) \
    X(void,   SoundBackend_RegisterHDA,          (void),                     ()) \
    X(void,   SoundBackend_RegisterSB16,         (void),                     ()) \
    X(OSErr,  CDEFLoader_Initialize,             (void),                     ()) \
    X(SInt16, CDEFLoader_LoadAllCDEFs,           (void),                     ()) \
    X(OSErr,  ControlPanelManager_Initialize,    (void),                     ()) \
    X(SInt16, ControlPanelManager_ScanForControlPanels, (Boolean rescan),    (rescan)) \
    X(OSErr,  DefLoader_Initialize,              (void),                     ()) \
    X(SInt16, DefLoader_LoadAllDefinitions,      (ResType defType),          (defType)) \
    X(OSErr,  DRVRLoader_Initialize,             (void),                     ()) \
    X(SInt16, DRVRLoader_LoadAllDrivers,         (void),                     ()) \
    X(OSErr,  FKEYLoader_Initialize,             (void),                     ()) \
    X(SInt16, FKEYLoader_LoadAllFKEYs,           (void),                     ()) \
    /* Color Manager */ \
    X(OSErr,  ColorManager_Init,          (void),                            ()) \
    X(Boolean, ColorManager_IsAvailable,  (void),                            ()) \
    X(void,   ColorManager_SetBackground, (const RGBColor* color),           (color)) \
    X(void,   ColorManager_CommitQuickDraw, (void),                          ()) \
    /* Sound Manager */ \
    X(OSErr,  SoundManagerInit,           (void),                            ()) \
    X(OSErr,  SoundEffects_Play,          (SoundEffectId effect),            (effect)) \
    X(OSErr,  SndPlay,                    (SndChannelPtr chan, SndListHandle sndHandle, Boolean async), (chan, sndHandle, async)) \
    X(OSErr,  SoundManager_PlayPCM,       (const uint8_t* data, uint32_t sizeBytes, uint32_t sampleRate, uint8_t channels, uint8_t bitsPerSample), (data, sizeBytes, sampleRate, channels, bitsPerSample)) \
    X(void,   StartupChime,               (void),                            ()) \
    X(void,   SysBeep,                    (short duration),                  (duration)) \
    X(void,   GetSysBeepVolume,           (SInt32* level),                   (level)) \
    X(OSErr,  SetSysBeepVolume,           (SInt32 level),                    (level)) \
    X(void,   SoundManager_SetAlertSound,  (short id),                       (id)) \
    X(short,  SoundManager_GetAlertSound,  (void),                           ()) \
    /* Pattern Manager */ \
    X(void,   PM_Init,              (void),                                  ()) \
    X(bool,   LoadPATResource,      (int16_t id, Pattern* outPat),           (id, outPat)) \
    X(bool,   PM_LoadPAT,           (int16_t id, Pattern* out),              (id, out)) \
    X(Handle, PM_LoadPPAT,          (int16_t id),                            (id)) \
    X(bool,   PM_ApplyDesktopPref,  (const DesktopPref* p),                  (p)) \
    X(void,   PM_SaveDesktopPref,   (const DesktopPref* p),                  (p)) \
    X(DesktopPref, PM_GetSavedDesktopPref, (void),                           ()) \
    X(void,   PM_GetBackColor,      (RGBColor* rgb),                         (rgb)) \
    X(void,   PM_SetBackColor,      (const RGBColor* rgb),                   (rgb)) \
    X(void,   PM_GetBackPat,        (Pattern* pat),                          (pat)) \
    X(void,   PM_SetBackPat,        (const Pattern* pat),                    (pat)) \
    X(bool,   PM_GetColorPattern,   (uint32_t** patternData),                (patternData)) \
    X(bool,   PM_GetColorPatternEx, (uint32_t** patternData, uint16_t* w, uint16_t* h), (patternData, w, h)) \
    X(bool,   DecodePixPat,         (const uint8_t* d, size_t n, uint32_t* out, uint16_t* outW, uint16_t* outH), (d, n, out, outW, outH)) \
    X(void,   PM_SetWallpaper,      (uint32_t* pixels, int w, int h),        (pixels, w, h)) \
    X(bool,   PM_GetWallpaper,      (const uint32_t** pixels, int* w, int* h), (pixels, w, h))

typedef struct ToolboxROM {
    uint32_t magic;
    uint32_t version;
    uint32_t table_size;
    uint32_t reserved;
    void     (*rom_init)(const RomHost *host);    /* call once, before anything else */
    uint32_t *total_memory_kb;                    /* kernel stores the detected RAM here */
    void     (*memory_init)(void);                /* the ROM's own InitMemoryManager body */
    /* Tell the ROM where the display is. Called once the loader's framebuffer is parsed. */
    void     (*set_framebuffer)(void* base, uint32_t width, uint32_t height, uint32_t pitch, uint32_t deskW, uint32_t deskH);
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
