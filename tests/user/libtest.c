/* libtest.c - a ring-3 program that uses the shared libraries MemoryLib and ResourceLib: the Code Fragment Manager loads them into its
 * address space when it imports them. user_main returns a bit mask of what worked. */
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include "UserLib/MemoryLib.h"
#include "UserLib/ResourceLib.h"
#include "UserLib/CarbonLib.h"
#include "TextUtils.h"
#include "UserMain.h"

extern void InvalRect(const Rect* r);                /* a classic call, imported from CarbonLib: it falls back to InterfaceLib */

[[noreturn]] extern void LZExit(int status);
extern short LZGetBootVRef(void);
extern short HDelete(short vRefNum, long dirID, ConstStr255Param name);

static int cmp_int(const void* a, const void* b) { return *(const int*)a - *(const int*)b; }

int user_main(long mode) {
    (void)mode;
    int ok = 0;
    short v = LZGetBootVRef();

    /* handles: grow in place and move, keeping the bytes */
    Handle h = NewHandle(100);
    if (h) {
        for (int i = 0; i < 100; i++) (*h)[i] = (char)i;
        SetHandleSize(h, 5000);
        if (MemError() == 0 && GetHandleSize(h) == 5000 && (*h)[99] == 99 && (*h)[0] == 0) ok |= 1;
        DisposeHandle(h);
    }

    /* the heap grows by itself and takes its memory back */
    {
        Size before = FreeMem();
        static Handle hs[600]; int made = 0;
        for (int i = 0; i < 600; i++) { hs[i] = NewHandle(4000); if (hs[i]) made++; }
        Size during = FreeMem();
        for (int i = 0; i < 600; i += 2) if (hs[i]) DisposeHandle(hs[i]);
        for (int i = 1; i < 600; i += 2) if (hs[i]) DisposeHandle(hs[i]);
        Size after = FreeMem();
        if (made == 600) ok |= 2;
        if (after >= before && during < after) ok |= 4;                 /* what was taken came back, merged */
        Handle big = NewHandle(2 * 1024 * 1024);                        /* ... as one block again */
        if (big) { ok |= 8; DisposeHandle(big); }
    }

    /* the System file is in the chain: the startup caption is a 'STR ' in it */
    {
        Handle s = GetResource(0x53545220 /* 'STR ' */, -20242);
        if (s && ResError() == 0 && (*s)[0] > 0 && (*s)[1] == 'W') ok |= 16;
        if (CountResources(0x53545220) >= 3) ok |= 32;
    }

    /* a resource file of its own: create, add, close, open again, read back */
    {
        HCreateResFile(v, 2, (ConstStr255Param)"\x09ZLibTest2");
        short rf = HOpenResFile(v, 2, (ConstStr255Param)"\x09ZLibTest2", 3);
        Handle a = NewHandle(5);
        if (rf > 0 && a) {
            for (int i = 0; i < 5; i++) (*a)[i] = (char)('a' + i);
            AddResource(a, 0x54455854 /* TEXT */, 128, (ConstStr255Param)"\x05First");
            ChangedResource(a); UpdateResFile(rf);
            CloseResFile(rf);
            rf = HOpenResFile(v, 2, (ConstStr255Param)"\x09ZLibTest2", 1);
            Handle r = Get1Resource(0x54455854, 128);
            if (rf > 0 && r && GetHandleSize(r) == 5 && (*r)[4] == 'e') ok |= 64;
            if (rf > 0) CloseResFile(rf);
        }
        if (HDelete(v, 2, (ConstStr255Param)"\x09ZLibTest2") == 0) ok |= 128;
    }

    /* BlockMove copes with overlap */
    {
        char b[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
        BlockMove(b, b + 2, 6);
        if (b[2] == 1 && b[7] == 6) ok |= 256;
    }
    /* POSIXLib: its code is a resource of its resource fork */
    {
        char buf[32]; strcpy(buf, "Lazarus"); strcat(buf, "OS");
        if (strlen(buf) == 9 && strcmp(buf, "LazarusOS") == 0 && strchr(buf, 'O') == buf + 7 && strstr(buf, "rus") == buf + 4) ok |= 512;
        if (atoi("  -421") == -421 && strtol("0x1F", NULL, 0) == 31 && toupper('q') == 'Q' && memcmp("abc", "abd", 3) < 0) ok |= 1024;
        int* a = (int*)malloc(4 * sizeof(int)); int sorted = a != NULL;
        if (a) { a[0] = 9; a[1] = 3; a[2] = 7; a[3] = 1; a = (int*)realloc(a, 100 * sizeof(int)); sorted = sorted && a && a[2] == 7; if (a) { a[4] = 5; qsort(a, 5, sizeof(int), cmp_int); sorted = sorted && a[0] == 1 && a[1] == 3 && a[2] == 5 && a[3] == 7 && a[4] == 9; } free(a); }
        if (sorted) ok |= 2048;
    }

    /* CarbonLib: its own accessors, and a classic call it has none of (InvalRect) */
    {
        WindowPtr w = (WindowPtr)0x1230;
        if (GetWindowPort(w) == (GrafPtr)0x1230 && GetWindowFromPort((GrafPtr)w) == w) ok |= 4096;
        void* volatile fns[3] = { (void*)InvalRect, (void*)GetPortBounds, (void*)InvalWindowRect };
        if (fns[0] && fns[1] && fns[2]) ok |= 8192;
        unsigned char p[256], q[256]; char c[32];
        CopyCStringToPascal("Lazarus", p); CopyCStringToPascal("OS", q); PLstrcat(p, q);
        CopyPascalStringToC(p, c);
        if (PLstrlen(p) == 9 && strcmp(c, "LazarusOS") == 0 && PLstrcmp(q, p) > 0 && PLstrcmp(p, p) == 0) ok |= 16384;
    }
    LZExit(ok);
}
