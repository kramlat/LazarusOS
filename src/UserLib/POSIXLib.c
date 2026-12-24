/*
 * POSIXLib.c - the C library's POSIX side for ring-3 programs, as a shared library (System Folder:Extensions:POSIXLib).
 *
 * Its code is a resource of its resource fork ('rseg' 0, named by its 'cfrg'), not its data fork. Every process that imports
 * from it gets its own instance. The memory functions sit on MemoryLib: a block's size is kept in front of it, so realloc
 * and free need no table.
 *
 *   <string.h>  strlen strcpy strncpy strcat strcmp strncmp strchr strrchr strstr memcpy memmove memset memcmp memchr
 *   <ctype.h>   isdigit isalpha isalnum isspace isupper islower toupper tolower
 *   <stdlib.h>  abs atoi strtol malloc calloc realloc free qsort
 */
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include "UserLib/MemoryLib.h"

/* ---- <string.h> ---- */
size_t strlen(const char* s) { size_t n = 0; while (s[n]) n++; return n; }
char* strcpy(char* d, const char* s) { char* r = d; while ((*d++ = *s++)) {} return r; }
char* strncpy(char* d, const char* s, size_t n) { size_t i = 0; for (; i < n && s[i]; i++) d[i] = s[i]; for (; i < n; i++) d[i] = 0; return d; }
char* strcat(char* d, const char* s) { strcpy(d + strlen(d), s); return d; }
int strcmp(const char* a, const char* b) { while (*a && *a == *b) { a++; b++; } return (unsigned char)*a - (unsigned char)*b; }
int strncmp(const char* a, const char* b, size_t n) {
    for (; n; n--, a++, b++) { if (*a != *b) return (unsigned char)*a - (unsigned char)*b; if (!*a) return 0; }
    return 0;
}
char* strchr(const char* s, int c) {
    for (;; s++) { if (*s == (char)c) return (char*)(unsigned long)s; if (!*s) return NULL; }        /* via an integer: the result of strchr is not const */
}
char* strrchr(const char* s, int c) {
    const char* last = NULL;
    for (;; s++) { if (*s == (char)c) last = s; if (!*s) break; }
    return (char*)(unsigned long)last;
}
char* strstr(const char* h, const char* n) {
    size_t nl = strlen(n); if (!nl) return (char*)(unsigned long)h;
    for (; *h; h++) if (*h == *n && strncmp(h, n, nl) == 0) return (char*)(unsigned long)h;
    return NULL;
}
void* memmove(void* d, const void* s, size_t n) {
    unsigned char* dp = (unsigned char*)d; const unsigned char* sp = (const unsigned char*)s;
    if (dp < sp) for (size_t i = 0; i < n; i++) dp[i] = sp[i]; else for (size_t i = n; i > 0; i--) dp[i - 1] = sp[i - 1];
    return d;
}
void* memcpy(void* d, const void* s, size_t n) { return memmove(d, s, n); }
void* memset(void* d, int c, size_t n) { unsigned char* p = (unsigned char*)d; for (size_t i = 0; i < n; i++) p[i] = (unsigned char)c; return d; }
int memcmp(const void* a, const void* b, size_t n) {
    const unsigned char* x = (const unsigned char*)a; const unsigned char* y = (const unsigned char*)b;
    for (size_t i = 0; i < n; i++) if (x[i] != y[i]) return x[i] - y[i];
    return 0;
}
void* memchr(const void* s, int c, size_t n) {
    const unsigned char* p = (const unsigned char*)s;
    for (size_t i = 0; i < n; i++) if (p[i] == (unsigned char)c) return (void*)(unsigned long)(p + i);
    return NULL;
}

/* ---- <ctype.h> (the C locale) ---- */
int isdigit(int c) { return c >= '0' && c <= '9'; }
int isupper(int c) { return c >= 'A' && c <= 'Z'; }
int islower(int c) { return c >= 'a' && c <= 'z'; }
int isalpha(int c) { return isupper(c) || islower(c); }
int isalnum(int c) { return isalpha(c) || isdigit(c); }
int isspace(int c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
int toupper(int c) { return islower(c) ? c - 'a' + 'A' : c; }
int tolower(int c) { return isupper(c) ? c - 'A' + 'a' : c; }

/* ---- <stdlib.h> ---- */
int abs(int v) { return v < 0 ? -v : v; }
long strtol(const char* s, char** end, int base) {
    const char* p = s; int neg = 0; long v = 0;
    while (isspace((unsigned char)*p)) p++;
    if (*p == '-' || *p == '+') neg = *p++ == '-';
    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) { p += 2; base = 16; }
    else if (base == 0) base = p[0] == '0' ? 8 : 10;
    for (;; p++) {
        int d = isdigit((unsigned char)*p) ? *p - '0' : isalpha((unsigned char)*p) ? tolower((unsigned char)*p) - 'a' + 10 : 99;
        if (d >= base) break;
        v = v * base + d;
    }
    if (end) *end = (char*)(unsigned long)p;
    return neg ? -v : v;
}
int atoi(const char* s) { return (int)strtol(s, NULL, 10); }

void* malloc(size_t n) {
    Ptr p = NewPtr((Size)n);                                       /* MemoryLib keeps each block's size: GetPtrSize */
    return p;
}
void* calloc(size_t count, size_t size) {
    if (size && count > (size_t)-1 / size) return NULL;
    void* p = malloc(count * size);
    if (p) memset(p, 0, count * size);
    return p;
}
void free(void* p) { if (p) DisposePtr((Ptr)p); }
void* realloc(void* p, size_t n) {
    if (!p) return malloc(n);
    if (n == 0) { free(p); return NULL; }
    size_t old = (size_t)GetPtrSize((Ptr)p);
    void* q = malloc(n);
    if (!q) return NULL;
    memcpy(q, p, old < n ? old : n);
    free(p);
    return q;
}
static void sift(unsigned char* a, size_t size, int (*cmp)(const void*, const void*), size_t root, size_t end) {
    unsigned char tmp[64];
    for (;;) {
        size_t child = 2 * root + 1; if (child >= end) return;
        if (child + 1 < end && cmp(a + child * size, a + (child + 1) * size) < 0) child++;
        if (cmp(a + root * size, a + child * size) >= 0) return;
        memcpy(tmp, a + root * size, size); memcpy(a + root * size, a + child * size, size); memcpy(a + child * size, tmp, size);
        root = child;
    }
}
void qsort(void* base, size_t count, size_t size, int (*cmp)(const void*, const void*)) {      /* a heap sort: no recursion, no extra memory */
    unsigned char* a = (unsigned char*)base; unsigned char tmp[64];
    if (count < 2 || size == 0 || size > sizeof tmp) return;
    for (size_t start = count / 2; start-- > 0; ) sift(a, size, cmp, start, count);
    for (size_t end = count - 1; end > 0; end--) {
        memcpy(tmp, a, size); memcpy(a, a + end * size, size); memcpy(a + end * size, tmp, size);
        sift(a, size, cmp, 0, end);
    }
}
