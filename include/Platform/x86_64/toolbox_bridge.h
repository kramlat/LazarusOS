/* Declarations for functions defined in src/Platform/x86_64/toolbox_bridge.c and used from other files.
 * (Generated from the definitions when the missing-prototypes gate was introduced;
 * edit freely, but keep one declaration per function and no `extern` copies elsewhere.) */
#ifndef INCLUDE_PLATFORM_X86_64_TOOLBOX_BRIDGE_H
#define INCLUDE_PLATFORM_X86_64_TOOLBOX_BRIDGE_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "SystemTypes.h"
#include "Platform/UserToolbox.h"
#include "FS/vfs.h"

#ifdef __cplusplus
extern "C" {
#endif

short LZ_ConfirmSaveAlert(const unsigned char* pmsg);
int UserToolbox_RunningApps(UserToolbox** out, int max);
const char* UserToolbox_AppName(UserToolbox* tb);
void UserToolbox_ActivateApp(UserToolbox* tb);
UserToolbox* UserToolbox_OwnerOfFront(void);
void UserToolbox_AppFileOf(UserToolbox* tb, short* vref, long* id, unsigned long* creator);
Boolean UserToolbox_ForwardFinderCommand(unsigned cmd);
Boolean UserToolbox_PostMenuChoice(short menuID, short item);
Boolean UserToolbox_PostToFinder(unsigned cmd);
Boolean UserToolbox_DeliverDrop(WindowPtr w, UInt32 flavor, const void* data, long len);
Boolean UserToolbox_PostFinderArg(unsigned cmd, long arg);
Boolean UserToolbox_PostDeskClick(Point where, unsigned clicks, unsigned mods);
short UserToolbox_FrontFinderView(void);
short UserToolbox_FrontFinderSort(void);
short UserToolbox_FrontFinderFlags(void);
Boolean UserToolbox_FrontFinderState(short* selected);
UserToolbox* UserToolbox_BarOwner(void);
void UserToolbox_QueueOpen(long dir, const char* name, long id, unsigned type);
void UserToolbox_Wheel(int delta);
Boolean UserToolbox_FolderOfWindow(WindowPtr w, VRefNum* vref, DirID* dir);

#ifdef __cplusplus
}
#endif

#endif /* INCLUDE_PLATFORM_X86_64_TOOLBOX_BRIDGE_H */
