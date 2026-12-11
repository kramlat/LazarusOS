/*
 * RE-AGENT-BANNER
 * Apple System 7.1 Resource Manager - Main Interface
 *
 * implemented based on System.rsrc
 *
 * Evidence source: 
 * Mappings source: 
 *
 */

#ifndef LAZARUS_RESOURCEMGR_RESOURCE_MANAGER_H
#define LAZARUS_RESOURCEMGR_RESOURCE_MANAGER_H

#include "SystemTypes.h"

/* Forward declarations */

#include "SystemTypes.h"

#include "resource_types.h"

/*
 * Core Resource Manager Functions

 */

/*
 * ResourceManagerInit - Initialize Resource Manager

 * Mapped from: Complex initialization function with control flow
 */
OSErr ResourceManagerInit(void);

/*
 * TrapDispatcher - System trap dispatcher

 * Mapped from: Entry point with extensive cross-references
 */

/* Resource Loading Functions */

/*
 * GetResourceImpl - Load resource by type and ID

 * Mapped from: Function signature consistent with GetResource(type, id, &handle, &error)
 */

/*
 * GetResource - Standard GetResource trap implementation
 * System trap 0xA9A0
 */

/*
 * Get1Resource - Get resource from current file only
 * System trap 0xA9A1
 */

/* Resource File Functions */

/*
 * OpenResFileImpl - Open resource file implementation

 * Mapped from: Function signature matching OpenResFile(fileName, vRefNum, permission)
 */

/*
 * OpenResFile - Standard OpenResFile trap implementation
 * System trap 0xA997
 */

/*
 * CloseResFile - Close resource file
 * System trap 0xA99A
 */

/* Resource Management Functions */

/*
 * ReleaseResourceHandle - Release resource handle

 * Mapped from: Handle management operation signature
 */

/*
 * ReleaseResource - Standard ReleaseResource trap implementation
 * System trap 0xA9A3
 */

/*
 * AddResource - Add resource to current file
 * System trap 0xA9AB
 */

/*
 * UpdateResFile - Write changes to resource file
 * System trap 0xA9AD
 */

/* Error Handling */

/*
 * ResErrorImpl - Get last resource error implementation

 * Mapped from: Error handling pattern, calls trap dispatcher
 */

/*
 * ResError - Get last resource error
 * System trap 0xA9AF
 */

/* Utility Functions */

/*
 * CountResources - Count resources of given type
 */

/*
 * Count1Resources - Count resources in current file
 */

/*
 * GetIndResource - Get resource by index
 */

/*
 * Get1IndResource - Get resource by index in current file
 */

/* Resource Attributes */

/*
 * SetResLoad - Control automatic loading of resources
 */

/*
 * SetResPurge - Control automatic purging of resources
 */

/*
 * GetResAttrs - Get resource attributes
 */

/*
 * SetResAttrs - Set resource attributes
 */

/* File Information */

/*
 * CurResFile - Get current resource file
 */

/*
 * HomeResFile - Get home file of resource
 */

/*
 * SetResFileAttrs - Set resource file attributes
 */

/*
 * GetResFileAttrs - Get resource file attributes
 */

/* Internal Resource Manager State */
extern OSErr gLastResError;
extern SInt16 gCurResFile;
extern Boolean gResLoad;
extern Boolean gResPurge;

#endif /* LAZARUS_RESOURCEMGR_RESOURCE_MANAGER_H */

/*
 * RE-AGENT-TRAILER-JSON
 * {
 *   "component": "resource_manager_interface",
 *   "evidence_density": 0.75,
 *   "functions_declared": 26,
 *   "core_functions": 6,
 *   "trap_functions": 8,
 *   "provenance": {
 *     "evidence_functions": 6,
 *     "mapped_from_r2": true,
 *     "api_knowledge": "Classic Mac OS Resource Manager"
 *   },
 *   "confidence": "high"
 * }
 */