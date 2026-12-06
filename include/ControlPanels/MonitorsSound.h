/* MonitorsSound.h - the Monitors & Sound control panel (cdev_monsound.c) */
#ifndef MONITORS_SOUND_H
#define MONITORS_SOUND_H
#include "SystemTypes.h"
#ifdef __cplusplus
extern "C" {
#endif
void OpenMonitorsSoundCdev(void);
void CloseMonitorsSoundCdev(void);
Boolean MonitorsSound_HandleEvent(EventRecord *event);
Boolean MonitorsSound_IsWindow(WindowPtr window);
WindowPtr MonitorsSound_GetWindow(void);
#ifdef __cplusplus
}
#endif
#endif
