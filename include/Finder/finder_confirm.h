/* finder_confirm.h - a modal yes/no dialog for the Finder. Returns true for the OK (default) button. */
#ifndef FINDER_CONFIRM_H
#define FINDER_CONFIRM_H
#include "SystemTypes.h"
Boolean Finder_Confirm(const char* message, const char* okLabel, const char* cancelLabel);
#endif
