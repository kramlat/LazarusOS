/* CdevRegistry.h - control panels and the APPC file type.
 *
 * An 'APPC' file is an application (like 'APPL') that carries CDEV resources and is
 * treated as a CDEV at boot: it lives in System Folder:Control Panels, is picked up by
 * Cdev_ScanControlPanels() while the system starts, and the Finder opens it as a control
 * panel instead of launching it as a program. Plain 'cdev' files are treated the same.
 *
 * Native panels are bound to their file by name until panels are loaded from the CDEV
 * resources themselves. */
#ifndef CDEV_REGISTRY_H
#define CDEV_REGISTRY_H
#include <stdint.h>
#include <stdbool.h>

#define kCdevAPPCType 0x41505043u    /* 'APPC' */
#define kCdevType     0x63646576u    /* 'cdev' */

typedef void (*CdevOpenProc)(void);

/* True for file types the system treats as a control panel at boot. */
bool Cdev_IsPanelType(uint32_t fileType);

/* Adds (or replaces) a panel implementation by name. */
void Cdev_Register(const char* name, CdevOpenProc open);

/* Opens the registered panel called name. False if none is registered. */
bool Cdev_Open(const char* name);

/* Boot-time scan of System Folder:Control Panels on the boot volume: every APPC/cdev file
 * found is bound to its registered implementation. Returns the number of panels found. */
int Cdev_ScanControlPanels(void);
#endif
