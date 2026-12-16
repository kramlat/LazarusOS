/* clipping_window.h - a clipping opened in the Finder: a window with just what the clipping holds. */
#ifndef FINDER_CLIPPING_WINDOW_H
#define FINDER_CLIPPING_WINDOW_H
#include "SystemTypes.h"
#include "FS/vfs.h"
#include "EventManager/EventTypes.h"

/* Open the clipping file called name in the folder: its picture, text or sound, with no header bar, details or scroll bar.
 * An open one is brought forward. False when the file holds nothing this can show. */
Boolean ClippingWindow_Open(VRefNum vref, DirID dir, const char* name);
/* Updates, clicks and drags for these windows; true when the event was theirs. */
Boolean ClippingWindow_HandleEvent(EventRecord* event);
/* The folder the clipping file of one of these windows is in. False when the window is not one. */
Boolean ClippingWindow_Folder(WindowPtr window, VRefNum* vref, DirID* dir);
/* A window is being closed: forget it if it was one of these. */
void ClippingWindow_WindowClosed(WindowPtr window);
#endif
