/*
 * ResourceManager.h - Apple Macintosh System 7.1 Resource Manager Public API
 *
 * Portable C implementation for ARM64 and x86_64 platforms
 * Based on analysis of Mac OS System 7.1 source code
 *
 * This implementation provides complete Resource Manager functionality including:
 * - Resource fork access and management
 * - Automatic decompression of compressed resources ('dcmp' resources)
 * - Handle-based memory management
 * - Multi-file resource chain support
 *
 * Copyright Notice: This is a reimplementation for research and compatibility purposes.
 */

#ifndef RESOURCE_MANAGER_H
#define RESOURCE_MANAGER_H

#include "SystemTypes.h"

#include "SystemTypes.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Type Definitions ------------------------------------------------------------ */
/* Note: Basic types are defined in MacTypes.h */

/* Additional resource attributes beyond those in MacTypes.h */
#define resExtended     0x01    /* Resource has extended attributes (internal) */
#define resCompressed   0x01    /* Resource is compressed (extended attribute) */
#define resIsResource   0x20    /* Handle is a resource handle (internal MemMgr bit) */

/* Additional Resource Manager Error Codes beyond MacTypes.h */

/* Resource Map Attributes */
#define mapReadOnly     0x0080  /* Map is read-only */
#define mapCompact      0x0040  /* Map needs compaction */
#define mapChanged      0x0020  /* Map has been changed */

/* ---- Resource Information Structures --------------------------------------------- */

/* Resource specification */

/* Resource information */

/* ---- Core Resource Loading Functions --------------------------------------------- */

/* Get a resource by type and ID */

/* Get a resource from the current resource file only */

/* Get a resource by name */

/* Get a resource from current file by name */

/* Load a resource into memory */

/* Release resource memory (make purgeable) */

/* Detach resource from Resource Manager */

/* Get size of resource on disk */

/* Get actual size of resource in memory */

/* ---- Resource Information Functions ---------------------------------------------- */

/* Get information about a resource */

/* Set resource information */
void SetResInfo(Handle theResource, ResID theID, ConstStr255Param name);

/* Get resource attributes */

/* Set resource attributes */

/* Get resource data (for reading) */
void* GetResourceData(Handle theResource);

/* String resource functions */
void GetString(StringPtr theString, SInt16 stringID);
void GetIndString(StringPtr theString, SInt16 strListID, SInt16 index);

/* ---- Resource File Management Functions ------------------------------------------ */

/* Open a resource file */
SInt16 OpenResFile(const unsigned char* fileName);

/* Open a resource fork */
RefNum OpenRFPerm(const char* fileName, UInt8 vRefNum, SInt8 permission);

/* Close a resource file */

/* Create a new resource file */
void CreateResFile(const char* fileName);

/* Use a specific resource file */

/* Get current resource file */

/* Get home file of a resource */

/* Set whether to load resource data */

/* Get current resource load state */
Boolean GetResLoad(void);

/* Update resource file */

/* Write a resource */

/* Set resource file attributes */

/* Get resource file attributes */

/* ---- Resource Creation and Modification Functions ------------------------------- */

/* Add a resource to current file */

/* Remove a resource */

/* Mark resource as changed */

/* Set resource purge level */
void SetResPurge(Boolean install);

/* Get resource purge state */
Boolean GetResPurge(void);

/* ---- Resource Enumeration Functions ---------------------------------------------- */

/* Count resources of a type */

/* Count resources in current file */

/* Get indexed resource */

/* Get indexed resource from current file */

/* Count resource types */

/* Count types in current file */

/* Get indexed type */

/* Get indexed type from current file */

/* ---- Unique ID Functions --------------------------------------------------------- */

/* Get a unique resource ID */

/* Get a unique ID in current file */

/* ---- Resource Chain Management --------------------------------------------------- */

/* Get next resource file in chain */
RefNum GetNextResourceFile(RefNum curFile);

/* Get top resource file in chain */
RefNum GetTopResourceFile(void);

/* ---- Error Handling -------------------------------------------------------------- */

/* Get last Resource Manager error */

/* Set Resource Manager error procedure */

void SetResErrProc(ResErrProcPtr proc);

/* ---- Compatibility Functions ----------------------------------------------------- */

/* Enable/disable ROM resource map */
void SetROMMapInsert(Boolean insert);

/* Get ROM map insert state */
Boolean GetROMMapInsert(void);

/* Set search depth for resources */
void SetResOneDeep(Boolean oneDeep);

/* Get resource search depth */
Boolean GetResOneDeep(void);

/* ---- Memory Manager Integration -------------------------------------------------- */

/* These functions integrate with the Memory Manager */
// Handle NewHandle(SInt32 size); // Moved to MacTypes.h
// void DisposeHandle(Handle h); // Moved to MacTypes.h
/* SetHandleSize defined in SystemTypes.h */
/* GetHandleSize defined in SystemTypes.h */
UInt8 HGetState(Handle h);
void HSetState(Handle h, UInt8 state);
void* StripAddress(void* ptr);

/* ---- Internal Structures (Exposed for Debugging) -------------------------------- */

/* Resource map entry */

/* Resource type entry */

/* Resource map */

/* ---- Global Variables (Thread-Local Storage Recommended) ------------------------ */

/* These are implemented as thread-local in the .c file but exposed as regular externs here */

/* ---- Decompression Support ------------------------------------------------------- */

/* Decompression password bit for resource maps that can provide decompressors */
#define decompressionPasswordBit 7

/* Initialize Resource Manager */

/* Open in-memory resource data as a resource file.
 * Data must remain valid for lifetime of the resource file.
 * Returns refNum >= 0 on success, -1 on error. */
SInt16 OpenResMemory(const unsigned char* data, UInt32 size);

/* Close an in-memory resource file opened with OpenResMemory */
void CloseResMemory(SInt16 refNum);

/* Cleanup Resource Manager */
void CleanupResourceManager(void);


void InstallDecompressHook(DecompressHookProc proc);

/* ---- Automatic Decompression Support --------------------------------------------- */

/* Enable/disable automatic decompression */
void SetAutoDecompression(Boolean enable);
Boolean GetAutoDecompression(void);

/* Flush decompression cache */
void ResourceManager_FlushDecompressionCache(void);

/* Set maximum decompression cache size */
void ResourceManager_SetDecompressionCacheSize(Size maxItems);

/* Register a custom decompressor defproc */
int ResourceManager_RegisterDecompressor(UInt16 id, Handle defProcHandle);

/* CheckLoad hook for automatic decompression (internal but exposed for patching) */
Handle ResourceManager_CheckLoadHook(ResourceEntry* entry, ResourceMap* map);

#ifdef __cplusplus
}
#endif

#endif /* RESOURCE_MANAGER_H */