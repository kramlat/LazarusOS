/* polaris_fw.h - the Polaris driver's microcode images (AMD's, binary, from System Folder:Extensions:Polaris Firmware). See polaris_fw.c. */
#ifndef POLARIS_FW_H
#define POLARIS_FW_H
#include <stdint.h>
#include <stdbool.h>

typedef enum { kPolarisFwPFP, kPolarisFwME, kPolarisFwCE, kPolarisFwRLC, kPolarisFwSDMA, kPolarisFwSDMA1, kPolarisFwKinds } PolarisFwKind;

typedef struct {
    uint8_t* data; uint32_t size;               /* the whole file (a Ptr; PolarisFw_Free) */
    const uint8_t* code; uint32_t codeDwords;   /* the code to write to the engine, little-endian dwords */
    uint32_t version, featureVersion, jtOffset, jtSize;
    uint32_t crc;                               /* CRC-32 of the code as read (for comparing a board's log with this build) */
} PolarisFw;

int  PolarisFw_ChipFor(uint16_t device);        /* 10, 11 or 12: which Polaris chip a PCI device id is */
bool PolarisFw_Load(int chip, PolarisFwKind kind, PolarisFw* out);
void PolarisFw_Free(PolarisFw* f);
bool PolarisFw_Check(int chip);                 /* loads and validates every image the chip needs, logging each */

#endif
