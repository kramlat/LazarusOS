/* SystemFileWriter.h - the kernel's half of writing the System file back: the Resource Manager (in the ROM) builds the new
 * resource fork, this stores it as the resource fork of System Folder:System on the boot volume. */
#ifndef INCLUDE_RESOURCEMGR_SYSTEMFILEWRITER_H
#define INCLUDE_RESOURCEMGR_SYSTEMFILEWRITER_H

#ifdef __cplusplus
extern "C" {
#endif

void SystemFile_Init(void);              /* registers the writer with the Resource Manager */
void SystemFile_Flush(void);             /* writes any pending change now (shut down, restart) */

#ifdef __cplusplus
}
#endif
#endif
