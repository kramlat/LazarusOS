/* Accounts.h - who may use the machine: the kernel's reading of System Folder:Posix Files:etc (passwd, shadow). The Login program
 * asks the kernel (LZLogin) to check a name and password, so ring 3 never reads shadow. */
#ifndef POSIX_ACCOUNTS_H
#define POSIX_ACCOUNTS_H
#include <stdbool.h>

bool        Accounts_LoginRequired(void);                          /* a root password, or a user besides root who may log in */
bool        Accounts_StartLogin(bool passive);                     /* starts System Folder:Login under the Process Manager; passive: nobody to ask, it has no screen and just ends. False if it cannot run (then the Finder alone starts) */
bool        Accounts_LoginPassive(void);                           /* the Login just started (or done) was passive: no password protects this machine */
bool        Accounts_LoginDone(void);                              /* from the main loop: true once someone has logged in (Login is supervised: a fault starts it again, see ProcessMgr_StartShellEx) */
void        Accounts_RequestLogOff(void);                          /* Special > Log Off: the main loop ends the session */
bool        Accounts_TakeLogOff(void);                             /* true once per request */
void        Accounts_EndSession(void);                             /* the session user is root again */
bool        Accounts_NameOf(bool group, unsigned id, char* out, unsigned size);   /* a user (passwd) or group (group file) name for its number; false if none */
int         Accounts_Login(const char* name, const char* password);   /* 0 and the session's user is set; -1 */
const char* Accounts_CurrentUser(void);                            /* "root" until someone has logged in */
int         Accounts_CurrentUID(void);

#endif
