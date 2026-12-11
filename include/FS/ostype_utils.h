/* Printable (UTF-8/ASCII) form of 4-character OSType codes. */
#ifndef FS_OSTYPE_UTILS_H
#define FS_OSTYPE_UTILS_H

#include <stddef.h>
#include <stdint.h>

/* Writes the four code bytes as a NUL-terminated string; non-printable bytes
 * become '?', a zero code gives an empty string. Truncates to outLen - 1. */
void OSTypeToString(uint32_t code, char *out, size_t outLen);

#endif /* FS_OSTYPE_UTILS_H */
