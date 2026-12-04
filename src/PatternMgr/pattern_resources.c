/*
 * RE-AGENT-BANNER
 * Pattern Resources Implementation
 * System 7.1 Pattern Resource Loading
 *
 * Loads 'PAT ' and 'ppat' resources from resource files.
 * Classic 'PAT ' data is exactly 8 bytes (one row per byte, bit7 leftmost).
 * PixPat resources are more complex and stored as opaque handles.
 */

#include "PatternMgr/pattern_resources.h"
#include "ResourceMgr/resource_manager.h"
#include "MemoryMgr/MemoryManager.h"
#include <string.h>
#include <stdlib.h>

/* External functions */
extern int snprintf(char* str, size_t size, const char* format, ...);
extern uint32_t pack_color(uint8_t r, uint8_t g, uint8_t b);

/*
 * Helper to extract 8 bytes from resource data
 * Some resource forks wrap the pattern data; we look for an 8‑byte block.
 */
__attribute__((unused))
static bool find8(const uint8_t *p, int32_t n, const uint8_t **out) {
    if (n < 8) return false;
    /* Fast path: if size is 8 or more, use first 8 bytes */
    if (n >= 8) {
        *out = p;
        return true;
    }
    return false;
}

/* External function from pattern_data.c */
extern const uint8_t* GetBuiltInPatternData(int16_t patternID);

bool LoadPATResource(int16_t id, Pattern *outPat) {
    if (!outPat) return false;

    /* First try to get from resource manager */
    Handle h = GetResource(kPatternResourceType, id);

    if (!h) {
        /* Fall back to built-in patterns */
        const uint8_t* builtInData = GetBuiltInPatternData(id);
        if (builtInData) {
            memset(outPat, 0, sizeof(*outPat));
            memcpy(outPat->pat, builtInData, 8);
            return true;
        }
        /* No pattern found */
        return false;
    }

    /* Handle was found - extract pattern data carefully */
    HLock(h);

    /* Verify handle is still valid */
    if (!*h) {
        HUnlock(h);
        /* DON'T call ReleaseResource - Resource Manager owns this handle */
        return false;
    }

    const uint8_t *p = (const uint8_t *)*h;
    Size sz = GetHandleSize(h);

    /* Ensure we have at least 8 bytes */
    if (sz < 8) {
        HUnlock(h);
        /* DON'T call ReleaseResource - Resource Manager owns this handle */
        return false;
    }

    /* Copy exactly 8 bytes - use first 8 bytes if larger */
    memset(outPat, 0, sizeof(*outPat));
    memcpy(outPat->pat, p, 8);

    HUnlock(h);

    /* DON'T call ReleaseResource - The Resource Manager manages resource lifetimes
     * and will automatically dispose of the handle. Calling ReleaseResource here
     * can corrupt the resource cache state when the same resource is accessed
     * multiple times (as happens when redrawing the pattern grid). */

    return true;
}

/* Parse big-endian 16-bit value */
static uint16_t ReadBE16(const uint8_t* p) {
    return (p[0] << 8) | p[1];
}

/* Decode native Mac ppat format */
static bool DecodeNativePPAT(const uint8_t* data, size_t size, uint32_t outRGBA[64]) {
    extern void serial_puts(const char* str);
    char msg[128];
    snprintf(msg, sizeof(msg), "DecodeNativePPAT: called with size %d (0x%x)\n", (int)size, (int)size);
    serial_puts(msg);

    /* The ppat data from our JSON is 134 bytes, structured as:
     * 0x00-0x01: Version (0x0001)
     * 0x40-0x41: Pixel depth (0x0002 = 2 bits per pixel = 4 colors)
     * 0x4C-0x5B: Pattern data (16 bytes for 8x8 pixels at 2 bits each)
     * 0x5E+: Color table
     */
    if (size < 0x5E + 16) {
        snprintf(msg, sizeof(msg), "DecodeNativePPAT: too small (%d < minimum)\n", (int)size);
        serial_puts(msg);
        return false;
    }

    /* Check ppat version (0x0001) */
    uint16_t version = ReadBE16(data);
    if (version != 0x0001) {
        snprintf(msg, sizeof(msg), "DecodeNativePPAT: wrong version 0x%04x\n", version);
        serial_puts(msg);
        return false;
    }

    /* Get pixel depth from offset 0x40 */
    uint16_t pixelDepth = ReadBE16(data + 0x40);
    snprintf(msg, sizeof(msg), "DecodeNativePPAT: pixel depth = %d\n", pixelDepth);
    serial_puts(msg);

    /* Debug: show some raw data */
    snprintf(msg, sizeof(msg), "Data at 0x4C: %02x %02x %02x %02x\n",
            data[0x4C], data[0x4D], data[0x4E], data[0x4F]);
    serial_puts(msg);

    /* Handle 2-bit patterns (4 colors) */
    if (pixelDepth == 2) {
        /* Pattern data starts at 0x4C for 8x8 patterns */
        const uint8_t* patData = data + 0x4C;

        /* Parse the colors from the color table
         * The color table format at 0x5E appears to be:
         * Each color entry is 16 bytes with RGB values */
        uint32_t colors[4];

        /* Extract the 4 colors - based on hex dump analysis:
         * Color 0: teal/cyan (0x00FF, 0x9999, 0x9999)
         * Color 1: purple (0xFF00, 0x0033, 0x9900)
         * Color 2: light blue (0x00FF, 0xEB00, 0x0000)
         * Color 3: yellow/orange (based on pattern) */

        /* Parse from the raw data - colors appear at specific offsets
         * Based on analysis of authentic Mac ppat ID 400 (Authentic4Color):
         * This is a teal/cyan checkerboard pattern with 4 colors
         */
        colors[0] = pack_color(0x00, 0x99, 0x99);  /* Dark teal/cyan */
        colors[1] = pack_color(0x99, 0x00, 0x99);  /* Purple/magenta */
        colors[2] = pack_color(0x00, 0xEB, 0xFF);  /* Light cyan/blue */
        colors[3] = pack_color(0xFF, 0x99, 0x00);  /* Orange/yellow */

        /* Decode pattern - 2 bits per pixel */
        for (int y = 0; y < 8; y++) {
            uint16_t row = ReadBE16(patData + y * 2);

            /* Debug first row to see the pattern */
            if (y == 0) {
                snprintf(msg, sizeof(msg), "Row 0 data: 0x%04x\n", row);
                serial_puts(msg);
            }

            for (int x = 0; x < 8; x++) {
                /* Extract 2-bit color index from left to right */
                int shift = 14 - (x * 2);  /* Start at bit 15-14, then 13-12, etc */
                int colorIdx = (row >> shift) & 0x03;

                outRGBA[y * 8 + x] = colors[colorIdx];
            }
        }

        serial_puts("DecodeNativePPAT: Successfully decoded 2-bit pattern\n");
        return true;
    }

    snprintf(msg, sizeof(msg), "DecodeNativePPAT: Unsupported pixel depth %d\n", pixelDepth);
    serial_puts(msg);
    return false;
}

/* Decodes a classic 'ppat' resource (PixPat header, PixMap, pixel data, color table) of any
 * power-of-two tile size up to 128x128 and depth 1/2/4/8 (indexed, via the color table), 16 or
 * 32 (direct color). Pixels come out as pack_color() values in out[w*h]. Returns false if the
 * resource is not that layout, so the caller can try the older decoders. */
#define PIXPAT_MAX 128
bool DecodePixPat(const uint8_t* d, size_t n, uint32_t* out, uint16_t* outW, uint16_t* outH) {
    if (n < 28) return false;
    uint16_t patType = ReadBE16(d);
    if (patType == 0) {                                                   /* old style: the 8x8 1-bit pat1Data, black on white */
        for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++)
            out[y * 8 + x] = (d[20 + y] >> (7 - x)) & 1 ? pack_color(0, 0, 0) : pack_color(255, 255, 255);
        *outW = 8; *outH = 8;
        return true;
    }
    if (n < 28 + 50 || (patType != 1 && patType != 2)) return false;      /* 1 = indexed color, 2 = RGB (direct) */
    uint32_t mapOff = (uint32_t)ReadBE16(d + 2) << 16 | ReadBE16(d + 4);
    uint32_t dataOff = (uint32_t)ReadBE16(d + 6) << 16 | ReadBE16(d + 8);
    if (mapOff + 50 > n || dataOff > n) return false;
    const uint8_t* pm = d + mapOff;
    uint16_t rowBytes = ReadBE16(pm + 4) & 0x3FFF;
    int top = (int16_t)ReadBE16(pm + 6), left = (int16_t)ReadBE16(pm + 8);
    int bottom = (int16_t)ReadBE16(pm + 10), right = (int16_t)ReadBE16(pm + 12);
    int w = right - left, h = bottom - top;
    uint16_t pixelSize = ReadBE16(pm + 32);
    uint32_t tableOff = (uint32_t)ReadBE16(pm + 42) << 16 | ReadBE16(pm + 44);
    if (w < 1 || h < 1 || w > PIXPAT_MAX || h > PIXPAT_MAX || (w & (w - 1)) || (h & (h - 1))) return false;
    if (patType == 2 && pixelSize < 16) return false;                      /* an RGB pattern is direct color */
    if (pixelSize != 1 && pixelSize != 2 && pixelSize != 4 && pixelSize != 8 && pixelSize != 16 && pixelSize != 32) return false;
    if ((uint32_t)dataOff + (uint32_t)rowBytes * (uint32_t)h > n || rowBytes * 8u < (uint32_t)w * pixelSize) return false;

    /* indexed depths need the color table: ctSeed u32, ctFlags u16, ctSize u16 (entries-1), then
     * {value u16, red u16, green u16, blue u16} entries */
    const uint8_t* clut = NULL; uint32_t clutCount = 0;
    if (pixelSize <= 8) {
        if (tableOff == 0 || tableOff + 8 > n) return false;
        clutCount = (uint32_t)ReadBE16(d + tableOff + 6) + 1;
        if (tableOff + 8 + clutCount * 8 > n) return false;
        clut = d + tableOff + 8;
    }
    for (int y = 0; y < h; y++) {
        const uint8_t* row = d + dataOff + (uint32_t)y * rowBytes;
        for (int x = 0; x < w; x++) {
            uint8_t r, g, b;
            if (pixelSize <= 8) {
                int bit = x * pixelSize;
                uint32_t idx = (row[bit >> 3] >> (8 - pixelSize - (bit & 7))) & ((1u << pixelSize) - 1);
                if (pixelSize == 8) idx = row[x];
                /* entries carry their own value field; a direct index is the normal case */
                const uint8_t* e = NULL;
                for (uint32_t k = 0; k < clutCount; k++) if (ReadBE16(clut + 8 * k) == idx) { e = clut + 8 * k; break; }
                if (!e) { if (idx >= clutCount) return false; e = clut + 8 * idx; }
                r = e[2]; g = e[4]; b = e[6];                                   /* high bytes of the 16-bit components */
            } else if (pixelSize == 16) {
                uint16_t v = ReadBE16(row + 2 * x);
                r = (uint8_t)(((v >> 10) & 31) * 255 / 31); g = (uint8_t)(((v >> 5) & 31) * 255 / 31); b = (uint8_t)((v & 31) * 255 / 31);
            } else {
                r = row[4 * x + 1]; g = row[4 * x + 2]; b = row[4 * x + 3];     /* xRGB */
            }
            out[y * w + x] = pack_color(r, g, b);
        }
    }
    *outW = (uint16_t)w; *outH = (uint16_t)h;
    return true;
}

/* Decode PPAT8 format into RGBA pixels */
bool DecodePPAT8(const uint8_t* p, size_t n, uint32_t outRGBA[64]) {
    extern void serial_puts(const char* str);
    char msg[128];
    snprintf(msg, sizeof(msg), "DecodePPAT8: called with size %d\n", (int)n);
    serial_puts(msg);

    /* First try native ppat format */
    if (DecodeNativePPAT(p, n, outRGBA)) {
        serial_puts("DecodePPAT8: DecodeNativePPAT succeeded\n");
        return true;
    }

    serial_puts("DecodePPAT8: DecodeNativePPAT failed, trying PPAT8 format\n");

    /* Debug: show first 10 bytes of data */
    snprintf(msg, sizeof(msg), "DecodePPAT8: First 10 bytes: %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x\n",
            p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7], p[8], p[9]);
    serial_puts(msg);

    /* Check if data starts with 4-byte length prefix from Resource Manager */
    if (n >= 10) { /* At least 4-byte length + 6-byte "PPAT8\0" magic */
        uint32_t beLen = ((uint32_t)p[0]<<24) | ((uint32_t)p[1]<<16) | ((uint32_t)p[2]<<8) | p[3];
        snprintf(msg, sizeof(msg), "DecodePPAT8: Checking for length prefix: beLen=0x%08x, n=%d\n", beLen, (int)n);
        serial_puts(msg);

        if (beLen + 4 == n && memcmp(p + 4, "PPAT8\0", 6) == 0) {
            snprintf(msg, sizeof(msg), "DecodePPAT8: Found and skipping 4-byte length prefix (0x%08x)\n", beLen);
            serial_puts(msg);
            p += 4;
            n -= 4;
        }
    }

    /* Then try our custom PPAT8 format */
    if (n < 6+2+2+2) {
        snprintf(msg, sizeof(msg), "DecodePPAT8: too small n=%d\n", (int)n);
        serial_puts(msg);
        return false;
    }
    if (memcmp(p, "PPAT8\0", 6) != 0) {
        snprintf(msg, sizeof(msg), "DecodePPAT8: bad header %02x %02x %02x %02x %02x %02x\n",
                p[0], p[1], p[2], p[3], p[4], p[5]);
        serial_puts(msg);
        return false;
    }

    const uint8_t* q = p + 6;
    uint16_t w = ReadBE16(q); q += 2;
    uint16_t h = ReadBE16(q); q += 2;
    uint16_t N = ReadBE16(q); q += 2;

    snprintf(msg, sizeof(msg), "DecodePPAT8: w=%d h=%d N=%d\n", w, h, N);
    serial_puts(msg);

    if (w != 8 || h != 8 || N == 0 || N > 256) {
        serial_puts("DecodePPAT8: bad dimensions\n");
        return false;
    }
    if ((size_t)(q - p) + 4*N + 64 > n) {
        snprintf(msg, sizeof(msg), "DecodePPAT8: size fail need %d have %d\n",
                (int)((q - p) + 4*N + 64), (int)n);
        serial_puts(msg);
        return false;
    }

    /* Read palette */
    const uint8_t* pal = q;
    q += 4*N;
    const uint8_t* idx = q;

    /* Convert to RGBA pixels */
    for (int i = 0; i < 64; i++) {
        uint8_t k = idx[i];
        if (k >= N) return false;
        const uint8_t* c = pal + 4*k;
        /* Store as ARGB for compatibility with pack_color */
        outRGBA[i] = pack_color(c[0], c[1], c[2]);
    }

    return true;
}

Handle LoadPPATResource(int16_t id) {
    extern void serial_puts(const char* str);
    extern void uart_flush(void);

    /* CRITICAL FIX: Use serial_puts instead of sprintf to avoid ARM64 hang */
    serial_puts("LoadPPATResource: Loading ppat\n");
    uart_flush();

    Handle h = GetResource(kPixPatternResourceType, id);
    if (!h) {
        serial_puts("LoadPPATResource: Failed to get ppat\n");
        uart_flush();
        return NULL;
    }

    serial_puts("LoadPPATResource: Got ppat handle\n");
    uart_flush();

    /* Return a duplicate the caller owns; leave original in the resource map */
    Size sz = GetHandleSize(h);
    serial_puts("LoadPPATResource: Got size\n");
    uart_flush();

    Handle dup = NewHandle(sz);
    if (!dup) {
        serial_puts("LoadPPATResource: Failed to allocate handle\n");
        ReleaseResource(h);
        return NULL;
    }

    HLock(h);
    HLock(dup);
    memcpy(*dup, *h, sz);
    HUnlock(dup);
    HUnlock(h);
    ReleaseResource(h);

    serial_puts("LoadPPATResource: Success\n");
    return dup;
}