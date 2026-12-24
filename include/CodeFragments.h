/*
 * CodeFragments.h - the Code Fragment Manager
 *
 * Names, types and error codes follow Apple's CodeFragments.h so fragment-aware code ports as is.
 * Stage 1 (src/CodeFragmentManager/CFM.c): the PEF container ('Joy!' 'peff', architecture 'LO64', x86-64 code) is read - header,
 * section table, loader section, imported libraries, exported symbols - its sections are placed in
 * memory, and the connection API works over it: GetMemFragment, GetSharedLibrary, FindSymbol,
 * CountSymbols, GetIndSymbol, CloseConnection. Libraries the toolkit itself provides are
 * registered with CFM_RegisterLibrary, so a fragment's imports resolve against them.
 *
 * Relocation: the PEF relocation instructions with one change for LO64 - a relocation word is 8
 * bytes (a pointer), where the 32-bit format's is 4. Encodings and meanings are otherwise Apple's;
 * counts of words and the vector items (TVector12 = 3 words, TVector8 and VTable8 = 2) are in
 * 8-byte words, offsets stay in bytes. Entry points are plain function pointers. Pattern-initialized
 * (packed) data is unpacked, and a fragment's init routine runs when it is connected and its term
 * routine when it is closed.
 *
 * Not yet: GetDiskFragment (needs the file side of the Resource Manager's path handling).
 */
#ifndef CODEFRAGMENTS_H
#define CODEFRAGMENTS_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#ifdef CFM_HOST            /* the host test builds the manager without the rest of the system's types */
typedef int16_t OSErr; typedef int32_t SInt32; typedef uint32_t UInt32; typedef uint8_t UInt8; typedef unsigned char Boolean;
typedef char* Ptr; typedef long Size;
void* cfm_host_alloc(size_t n);      /* executable memory, from tests/cfm/host_alloc.c: the system headers it needs clash with SystemTypes.h */
void cfm_host_free(void* p);
#else
#include "SystemTypes.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef SInt32 CFragConnectionID;
typedef UInt32 CFragArchitecture;
typedef UInt32 CFragLoadOptions;
typedef UInt8  CFragSymbolClass;
typedef UInt32 CFragVersionNumber;

#define kPowerPCCFragArch  0x70777063u   /* 'pwpc' */
#define kLO64CFragArch     0x4C4F3634u   /* 'LO64': LazarusOS x86-64, the architecture of our own fragments */
/* A fat PEF64 file holds one fragment per CPU in its data fork, a 'cfrg' member each (scripts/mkfatpef.pl): 'LO64' x86-64,
 * 'LA64' aarch64, 'LR64' riscv64. A system loads the member of the CPU it runs on. */
#define kMotorola68KCFragArch 0x6D36386Bu /* 'm68k' */
#define kIsCompleteCFrag   0x00000001u   /* kIsCompleteCFrag: the fragment is a whole one */

enum { kLocalLibraryConnection = -1, kNoConnectionID = 0 };
enum { kReferenceCFrag = 1, kFindCFrag = 2, kPrivateCFragCopy = 5 };   /* CFragLoadOptions */
enum { kCodeCFragSymbol = 0, kDataCFragSymbol = 1, kTVectorCFragSymbol = 2, kTOCCFragSymbol = 3, kGlueCFragSymbol = 4 };

/* result codes */
enum {
    cfragFirstErrCode        = -2800,
    cfragContextIDErr        = -2800,
    cfragConnectionIDErr     = -2801,
    cfragNoSymbolErr         = -2802,
    cfragNoSectionErr        = -2803,
    cfragNoLibraryErr        = -2804,
    cfragDupRegistrationErr  = -2805,
    cfragFragmentFormatErr   = -2806,
    cfragUnresolvedErr       = -2807,
    cfragNoPositionErr       = -2808,
    cfragNoPrivateMemErr     = -2809,
    cfragNoClientMemErr      = -2810,
    cfragNoIDsErr            = -2811,
    cfragInitOrderErr        = -2812,
    cfragImportTooOldErr     = -2813,
    cfragImportTooNewErr     = -2814,
    cfragInitLoopErr         = -2815,
    cfragInitAtBootErr       = -2816,
    cfragLibConnErr          = -2817,
    cfragCFMStartupErr       = -2818,
    cfragCFMInternalErr      = -2819,
    cfragFragmentCorruptErr  = -2820,
    cfragInitFunctionErr     = -2821,
    cfragNoApplicationErr    = -2822,
    cfragArchitectureErr     = -2823,
    cfragFragmentUsageErr    = -2824,
    cfragFileSizeErr         = -2825,
    cfragNotClosureErr       = -2826,
    cfragNoRegistryErr       = -2827,
    cfragContainerIDErr      = -2828,
    cfragClosureIDErr        = -2829,
    cfragAbortClosureErr     = -2830
};

/* what a fragment's init routine receives (a plain function pointer: OSErr init(const CFragInitBlock*)) */
typedef struct { CFragConnectionID connectionID; const char* libName; } CFragInitBlock;

OSErr GetMemFragment(const void* memAddr, UInt32 length, const char* fragName, CFragLoadOptions options,
                     CFragConnectionID* connID, void** mainAddr, char* errMessage);
/* Loading into another address space (a user process): sections come from alloc, which returns a pointer the
 * loader can write through and sets *loadAddr to the address the fragment will see. Init routines are not run
 * and main/exports are reported as loadAddr-based addresses. */
typedef struct CFMLoadTarget {
    void* (*alloc)(void* ctx, size_t bytes, uint64_t* loadAddr); void* ctx;
    const void* syms; SInt32 symCount;        /* the CFMSymbol table "InterfaceLib" means for this fragment (its system-call stubs) */
    /* called once the fragment is relocated, for each of its sections: kind 0 = code (execute), 3 = constant data
     * (read only), 1/2 = data (read-write); the section's pages are [loadAddr, loadAddr + bytes), page-aligned. */
    void (*protect)(void* ctx, uint64_t loadAddr, size_t bytes, int kind);
    /* a fragment imports a shared library (not InterfaceLib) by name: load it into this same address space, as a connection of its
     * own, and return it (NULL: such imports are unresolved). One instance per address space, found again by the next import. */
    OSErr (*loadLibrary)(const struct CFMLoadTarget* self, const char* libName, CFragConnectionID* connID);
} CFMLoadTarget;
void CFM_CloseTarget(void* ctx);              /* closes every connection made into this address space (the process ended) */
OSErr GetMemFragmentEx(const void* memAddr, UInt32 length, const char* fragName, CFragLoadOptions options, const CFMLoadTarget* target,
                       CFragConnectionID* connID, void** mainAddr, char* errMessage);
OSErr GetSharedLibrary(const char* libName, CFragArchitecture archType, CFragLoadOptions options,
                       CFragConnectionID* connID, void** mainAddr, char* errMessage);
OSErr CloseConnection(CFragConnectionID* connID);
OSErr FindSymbol(CFragConnectionID connID, const char* symName, void** symAddr, CFragSymbolClass* symClass);
OSErr CountSymbols(CFragConnectionID connID, SInt32* symCount);
OSErr GetIndSymbol(CFragConnectionID connID, SInt32 symIndex, char* symName, void** symAddr, CFragSymbolClass* symClass);

/* The 'cfrg' resource: the list of fragments a file holds, each with its architecture ('LO64' for ours),
 * versions, usage, and where the container is (data fork, or a resource of the resource fork) with its offset and length. */
enum { kIsLib = 0, kIsApp = 1, kIsDropIn = 2, kIsStub = 3 };          /* usage */
enum { kOnDiskFlat = 1, kOnDiskSegmented = 2, kInMem = 3 };           /* where */
typedef struct {
    CFragArchitecture arch; UInt32 updateLevel, currentVersion, oldDefVersion;
    UInt8 usage, where; UInt32 offset, length;                          /* length 0: to the end of the fork */
    UInt32 segType; SInt16 segID;                                       /* where kOnDiskSegmented: the resource (type, ID) in the resource fork that holds the container */
    char name[64];                                                      /* NUL-terminated */
} CFragMember;
SInt32 CFM_CountCfrgMembers(const void* cfrg, UInt32 size);               /* -1 if the resource is malformed */
OSErr  CFM_GetCfrgMember(const void* cfrg, UInt32 size, SInt32 index, CFragMember* out);
OSErr  CFM_FindCfrgMember(const void* cfrg, UInt32 size, CFragArchitecture arch, CFragMember* out);   /* first member of that architecture */

/* Fragments in files. GetDiskFragment takes Apple's arguments: with offset 0 and length 0 (kCFragGoesToEOF
 * style "whole file") the file's 'cfrg' resource says where the LO64 fragment is; otherwise the given range
 * of the data fork is the container. CFM_LoadFile is the same by volume / folder / name. */
#ifndef CFM_HOST
OSErr GetDiskFragment(const FSSpec* fileSpec, UInt32 offset, UInt32 length, const char* fragName, CFragLoadOptions options,
                      CFragConnectionID* connID, void** mainAddr, char* errMessage);
OSErr CFM_LoadFile(SInt16 vRefNum, SInt32 dirID, const char* fileName, CFragLoadOptions options,
                   CFragConnectionID* connID, void** mainAddr, char* errMessage);
void  CFM_InitImageArena(void);         /* hand the picture decoders the memory the loader reserved */
void  CFM_LoadExtensions(void);         /* connect every 'shlb' file there, by name */
#endif

/* the toolkit's own libraries: a name and a table of exported symbols (addresses in this system) */
typedef struct { const char* name; void* addr; CFragSymbolClass symClass; } CFMSymbol;
void CFM_RegisterToolkitLibraries(void);   /* the toolkit libraries (AppearanceLib so far) */
OSErr CFM_RegisterLibrary(const char* libName, const CFMSymbol* symbols, SInt32 count);

/* what a loaded fragment asks of other libraries, for tools and tests */
SInt32 CFM_ImportedLibraryCount(CFragConnectionID connID);
OSErr  CFM_GetImportedLibrary(CFragConnectionID connID, SInt32 index, char* name, SInt32* symbolCount, Boolean* resolved);

#ifdef __cplusplus
}
#endif
#endif
