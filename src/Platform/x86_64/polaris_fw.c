/* polaris_fw.c - the Polaris driver's microcode: reading the images AMD ships for the chip's engines from System Folder:Extensions:Polaris
 * Firmware, and checking each is what it says it is before a word of it goes to the card.
 *
 * The images (resources/firmware/amdgpu, with AMD's licence beside them) are binary only and are loaded, never changed. Each starts with
 * AMD's common header: total size, header size, header version, IP version, ucode version, then the size and offset of the code and a
 * checksum; the graphics engines' (PFP, ME, CE) and the RLC's carry more fields after it. A file whose sizes disagree with its header,
 * or whose code runs past its end, is refused. */
#include <stdint.h>
#include <string.h>
#include "Platform/x86_64/polaris_fw.h"
#include "CodeFragmentManager/CFMDisk.h"
#include "Platform/include/serial.h"
#include "MemoryMgr/MemoryManager.h"
#include "stdio.h"

typedef struct {
    uint32_t sizeBytes, headerBytes; uint16_t hdrMajor, hdrMinor, ipMajor, ipMinor;
    uint32_t ucodeVersion, ucodeBytes, ucodeOffset, crc32;
} FwHeader;                                                     /* AMD's common_firmware_header, 32 bytes */

static uint32_t rd32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }

static const char* chip_name(int chip) { return chip == 10 ? "polaris10" : chip == 11 ? "polaris11" : "polaris12"; }

/* The family's chip by PCI device id: Polaris 10/20/30 (RX 470-590), 11 (RX 460/560), 12 (RX 540/550). */
int PolarisFw_ChipFor(uint16_t device) {
    if (device >= 0x67E0 && device <= 0x67FF) return 11;
    if (device >= 0x6980 && device <= 0x699F) return 12;
    return 10;
}

static const char* const kKindName[kPolarisFwKinds] = { "pfp", "me", "ce", "rlc", "sdma", "sdma1" };

static uint32_t crc_ieee(const uint8_t* p, uint32_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < n; i++) { c ^= p[i]; for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (uint32_t)-(int32_t)(c & 1)); }
    return ~c;
}

bool PolarisFw_Load(int chip, PolarisFwKind kind, PolarisFw* out) {
    char name[48], tried[96];
    memset(out, 0, sizeof *out);
    uint8_t* data = 0; uint32_t size = 0;
    int err = -1;
    tried[0] = 0;
    for (int variant = 0; variant < 2 && err; variant++) {          /* the newer image (_2) first, as AMD's driver does, then the first */
        if ((variant == 0) && (kind > kPolarisFwCE)) continue;       /* only the graphics engines have a second generation */
        snprintf(name, sizeof name, variant == 0 ? "%s_%s_2.bin" : "%s_%s.bin", chip_name(chip), kKindName[kind]);
        err = CFM_ReadExtensionsFile("Polaris Firmware", name, &data, &size);
        if (err) { size_t l = strlen(tried); snprintf(tried + l, sizeof tried - l, "%s%s", l ? ", " : "", name); }
    }
    if (err) { char b[160]; snprintf(b, sizeof b, "[GPU] Polaris firmware: not found (%s)\n", tried); serial_puts(b); return false; }
    const char* why = 0;
    FwHeader h;
    if (size < 32) why = "shorter than its header";
    else {
        h.sizeBytes = rd32(data); h.headerBytes = rd32(data + 4); h.hdrMajor = rd16(data + 8); h.hdrMinor = rd16(data + 10);
        h.ipMajor = rd16(data + 12); h.ipMinor = rd16(data + 14); h.ucodeVersion = rd32(data + 16); h.ucodeBytes = rd32(data + 20);
        h.ucodeOffset = rd32(data + 24); h.crc32 = rd32(data + 28);
        if (h.sizeBytes != size) why = "its size is not the file's";
        else if (h.headerBytes < 32 || h.headerBytes > h.ucodeOffset) why = "its header size is wrong";
        else if (h.ucodeOffset > size || h.ucodeBytes > size - h.ucodeOffset) why = "its code runs past the end";
        else if (h.ucodeBytes == 0 || (h.ucodeBytes & 3)) why = "its code is not a whole number of dwords";
    }
    if (why) { char b[160]; snprintf(b, sizeof b, "[GPU] Polaris firmware %s: refused, %s\n", name, why); serial_puts(b); DisposePtr((Ptr)data); return false; }
    out->data = data; out->size = size;
    out->code = data + h.ucodeOffset; out->codeDwords = h.ucodeBytes / 4;
    out->version = h.ucodeVersion; out->crc = crc_ieee(out->code, h.ucodeBytes);
    /* what follows the common header: the graphics engines and the RLC give the version of the feature set and the jump table */
    if (kind <= kPolarisFwCE || kind == kPolarisFwRLC) {
        if (h.headerBytes >= 44) { out->featureVersion = rd32(data + 32); out->jtOffset = rd32(data + 36); out->jtSize = rd32(data + 40); }
    }
    return true;
}

void PolarisFw_Free(PolarisFw* f) { if (f->data) DisposePtr((Ptr)f->data); memset(f, 0, sizeof *f); }

/* Every image the chip needs, read and checked, logged with its version: so a missing or damaged file shows in LZDEBUG.TXT. */
bool PolarisFw_Check(int chip) {
    bool all = true;
    for (int k = 0; k < kPolarisFwKinds; k++) {
        PolarisFw f; char b[160];
        if (!PolarisFw_Load(chip, (PolarisFwKind)k, &f)) { all = false; continue; }
        snprintf(b, sizeof b, "[GPU] Polaris firmware %s_%s: version %u, %u dwords, code CRC-32 %08x\n", chip_name(chip), kKindName[k], (unsigned)f.version,
                 (unsigned)f.codeDwords, (unsigned)f.crc);
        serial_puts(b);
        PolarisFw_Free(&f);
    }
    return all;
}
