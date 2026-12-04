/* launch_anim.h - what the Process Manager shows when it spawns an application (APPL or APPC).
 *
 * The menu bar empties and the application's name, as written in its filename, is centred on it while the
 * application loads; zooming squares (rectangle outlines, drawn and erased by inversion) expand from the
 * icon that was opened out to the middle of the screen. A cdev control panel is not a process and gets none
 * of this. Begin before launching; End when the application has had its chance to put its own menus up. */
#ifndef LAUNCH_ANIM_H
#define LAUNCH_ANIM_H
#include "SystemTypes.h"

/* fromGlobal: the icon's rectangle in screen coordinates (NULL: the middle of the screen). */
void LaunchAnim_Begin(const Rect* fromGlobal, const char* appName);
void LaunchAnim_End(void);

/* The icon rectangle the Finder last opened an item from (set by the folder windows and the desktop). */
void LaunchAnim_NoteIconRect(const Rect* globalRect);
const Rect* LaunchAnim_LastIconRect(void);
#endif
