/*
 * CarbonLib.c - the Carbon API for ring-3 programs, as a shared library (System Folder:Extensions:CarbonLib).
 *
 * Its code is a resource of its resource fork ('rseg' 0, named by its 'cfrg'). A program linked against CarbonLib imports every call
 * from it, the classic ones too; the Code Fragment Manager resolves what CarbonLib does not define itself from InterfaceLib, so this
 * file holds only what Carbon adds or changes. The first slice is the window and port accessors Carbon introduced so that programs
 * stop reaching into the system's structures:
 *
 *   GetWindowPort GetWindowFromPort GetPortBounds InvalWindowRect ValidWindowRect
 *
 * and the Pascal-string calls of TextUtils.h (c2pstrcpy, p2cstrcpy, CopyCStringToPascal, CopyPascalStringToC, PLstrlen, PLstrcmp,
 * PLstrcpy, PLstrcat), which the kernel keeps its own copy of.
 *
 * The calls are those of Apple's published Carbon headers (Windows.h, Quickdraw.h); the code is written from their documentation.
 */
#include "UserLib/CarbonLib.h"
#include "TextUtils.h"
#include <string.h>
#include "Platform/UserAPI.h"

/* A window is its own port for the system, so the conversions between the two are the identity. */
GrafPtr GetWindowPort(WindowPtr window) { return (GrafPtr)window; }
WindowPtr GetWindowFromPort(GrafPtr port) { return (WindowPtr)port; }

Rect* GetPortBounds(GrafPtr port, Rect* rect) {
    if (rect) GetWindowPortBounds((void*)port, rect);
    return rect;
}

void InvalWindowRect(WindowPtr window, const Rect* bounds) {
    SetPort((void*)window);
    InvalRect(bounds);
}
void ValidWindowRect(WindowPtr window, const Rect* bounds) {
    SetPort((void*)window);
    ValidRect(bounds);
}

/* Pascal strings: a length byte, then that many characters */
void c2pstrcpy(unsigned char* dst, const char* src) {
    if (!dst || !src) return;
    size_t len = strlen(src);
    if (len > 255) len = 255;
    dst[0] = (unsigned char)len;
    memcpy(dst + 1, src, len);
}

void p2cstrcpy(char* dst, const unsigned char* src) {
    if (!dst || !src) return;
    memcpy(dst, src + 1, src[0]);
    dst[src[0]] = '\0';
}

unsigned char* CopyCStringToPascal(const char* src, unsigned char* dst) { c2pstrcpy(dst, src); return dst; }
char* CopyPascalStringToC(const unsigned char* src, char* dst) { p2cstrcpy(dst, src); return dst; }

unsigned char PLstrlen(const unsigned char* str) { return str ? str[0] : 0; }

int PLstrcmp(const unsigned char* a, const unsigned char* b) {
    if (!a || !b) return 0;
    unsigned char n = a[0] < b[0] ? a[0] : b[0];
    for (unsigned char i = 1; i <= n; i++)
        if (a[i] != b[i]) return a[i] - b[i];
    return a[0] - b[0];
}

void PLstrcpy(unsigned char* dst, const unsigned char* src) {
    if (!dst || !src) return;
    memcpy(dst, src, (size_t)src[0] + 1);
}

void PLstrcat(unsigned char* dst, const unsigned char* src) {
    if (!dst || !src) return;
    unsigned int n = src[0];
    if ((unsigned int)dst[0] + n > 255) n = 255u - dst[0];
    memcpy(dst + 1 + dst[0], src + 1, n);
    dst[0] = (unsigned char)(dst[0] + n);
}
