/* SystemFileWriter.h - the kernel's half of writing the System file back: the Resource Manager (in the ROM) builds the new
 * resource fork, this stores it as the resource fork of System Folder:System on the boot volume. */
#ifndef INCLUDE_RESOURCEMGR_SYSTEMFILEWRITER_H
#define INCLUDE_RESOURCEMGR_SYSTEMFILEWRITER_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void SystemFile_Init(void);              /* registers the writer with the Resource Manager */
void SystemFile_Flush(void);             /* writes any pending change now (shut down, restart) */
bool SystemFile_SetDesktopPattern(const uint32_t* tile, int w, int h);   /* overwrites ppat 16 in the System file (zsys) with this 0x??RRGGBB tile (w, h up to 512) and writes it, so the choice survives a restart */

#ifdef __cplusplus
}
#endif
#endif
