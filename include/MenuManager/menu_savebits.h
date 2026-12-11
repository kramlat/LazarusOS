/* Declarations shared between menu_savebits and its users. */
#ifndef LAZARUS_MENU_SAVEBITS_H
#define LAZARUS_MENU_SAVEBITS_H

#include "SystemTypes.h"

extern OSErr DiscardMenuBits(Handle bitsHandle);
extern OSErr RestoreMenuBits(Handle bitsHandle);
extern Handle SaveMenuBits(const Rect* menuRect);

#endif /* LAZARUS_MENU_SAVEBITS_H */
