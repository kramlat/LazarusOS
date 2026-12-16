/* title_path.h - Command-click on a Finder window's title or proxy icon: the menu of the folders around it. */
#ifndef FINDER_TITLE_PATH_H
#define FINDER_TITLE_PATH_H
#include "SystemTypes.h"
#include "EventManager/EventTypes.h"

/* A press in a window's title bar with the Command key down, on its proxy icon or title text: lists the enclosing folders from the window's
 * own up to the volume, each with its icon, and opens the one chosen (Option held as well: the window being left closes). True when the
 * press was this window's (whether or not a choice was made); false when it is not a Finder window with a place on disk. */
Boolean TitlePath_Track(WindowPtr window, const EventRecord* event);
#endif
