/* shutdown_check.h - telling an improper shut down from a proper one. "Shutdown Check" is an invisible, empty preference file
 * (type 'pref', creator 'MACS') in the root of the boot volume: it is made at start-up and deleted by Shut Down and Restart. If it is
 * still there at the next start-up, the system was not shut down properly, and before the desktop loads the user is offered Disk First Aid. */
#ifndef INCLUDE_FINDER_SHUTDOWN_CHECK_H
#define INCLUDE_FINDER_SHUTDOWN_CHECK_H

#ifdef __cplusplus
extern "C" {
#endif

void ShutdownCheck_Begin(void);     /* start-up, once the boot volume is up: note whether the last shut down was improper, and make the file for this one */
void ShutdownCheck_Clean(void);     /* Shut Down and Restart: this shut down is proper */
void ShutdownCheck_BareDesktop(void);   /* the splash gives way to the bare desktop and the pointer, for Login */
void ShutdownCheck_Ask(void);       /* from the start of the session (with the login screen): after an improper shut down, sound the alert and ask about Disk First Aid, waiting for the answer */
void ShutdownCheck_Offer(void);     /* from the main loop once the desktop is up: open Disk First Aid if that was the answer (once) */

#ifdef __cplusplus
}
#endif
#endif
