/* ahci.h - SATA disks behind an AHCI controller (QEMU's q35 machine, nearly every PC since 2008). */
#ifndef X86_AHCI_H
#define X86_AHCI_H

#include <stdbool.h>
#include <stdint.h>
#include "SystemTypes.h"

int   ahci_init_x86(void);                                  /* finds the controller(s), brings up each disk; returns how many */
int   ahci_drive_count(void);
OSErr ahci_drive_info(int index, uint64_t* sectors);        /* 512-byte sectors */
OSErr ahci_read(int index, uint64_t lba, uint32_t count, void* buffer);
OSErr ahci_write(int index, uint64_t lba, uint32_t count, const void* buffer);
OSErr ahci_flush(int index);

#endif
