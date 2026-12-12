/* volcheck.h - the volume checker behind Disk First Aid. It walks a volume's whole catalog the way the Finder does and reads
 * every fork to its end, and says what it finds wrong. It only reads: nothing here changes the volume. It runs in steps, so the
 * program that asks can show its progress and stay responsive. */
#ifndef INCLUDE_FS_VOLCHECK_H
#define INCLUDE_FS_VOLCHECK_H

#include <stdbool.h>
#include <stdint.h>
#include "FS/vfs.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { kVolCheckLineMax = 96, kVolCheckLines = 64 };

bool VolCheck_Begin(VRefNum vref);          /* starts checking a volume (false if there is none like it, or a check is running) */
bool VolCheck_Step(void);                   /* does a little of the work; true while there is more */
int  VolCheck_Lines(void);                  /* how many report lines there are so far */
int  VolCheck_Line(int index, char* out, int max);   /* one report line as a C string; its length, or -1 */
int  VolCheck_Problems(void);               /* how many things were found wrong */
uint32_t VolCheck_Visited(void);            /* folders and files looked at so far */

#ifdef __cplusplus
}
#endif
#endif
