#include "FS/ostype_utils.h"

void OSTypeToString(uint32_t code, char *out, size_t outLen) {
    if (!out || outLen == 0) return;
    size_t n = 0;
    if (code != 0) {
        for (int shift = 24; shift >= 0 && n + 1 < outLen; shift -= 8) {
            uint8_t c = (uint8_t)(code >> shift);
            out[n++] = (c >= 0x20 && c < 0x7F) ? (char)c : '?';
        }
    }
    out[n] = '\0';
}
