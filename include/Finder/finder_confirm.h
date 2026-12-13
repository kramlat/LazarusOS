/* finder_confirm.h - a modal yes/no dialog for the Finder. Returns true for the OK (default) button. */
#ifndef FINDER_CONFIRM_H
#define FINDER_CONFIRM_H
#include "SystemTypes.h"
Boolean Finder_Confirm(const char* message, const char* okLabel, const char* cancelLabel);
/* The same dialog with only OK: tells the user something and waits. */
static inline void Finder_Alert(const char* message) { (void)Finder_Confirm(message, "OK", (const char*)0); }
/* An error: the same, with the Stop icon (a red octagon with a hand) instead of the Note's speaking face. */
Boolean Finder_ErrorAlert(const char* message);
/* The same dialog with the disk icon of the "not shut down properly" question. */
Boolean Finder_ConfirmDirtyStartup(const char* message, const char* okLabel, const char* cancelLabel);
void ForceQuit_Request(void);   /* Command-Option-Esc was pressed (keyboard driver) */
void ForceQuit_Tick(void);      /* the main loop shows the Force Quit dialog when asked */
#endif
