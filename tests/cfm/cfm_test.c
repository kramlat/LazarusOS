/* Host test for the Code Fragment Manager: loads tests/cfm's generated PEF and checks the API. */
#include <stdio.h>
#define CFM_HOST 1
#include "../../src/CodeFragmentManager/CFM.c"
#include <stdio.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    FILE* f = fopen(argv[1], "rb"); if (!f) return 2;
    static uint8_t buf[4096]; size_t n = fread(buf, 1, sizeof buf, f); fclose(f);

    CFragConnectionID id = 0; void* mainAddr = (void*)1; char msg[256] = "";
    CHECK(GetMemFragment(buf, (UInt32)n, "test", 0, &id, &mainAddr, msg) == 0);
    CHECK(id > 0);

    SInt32 count = 0; CHECK(CountSymbols(id, &count) == 0 && count == 2);
    void* a = NULL; CFragSymbolClass cls = 9;
    CHECK(FindSymbol(id, "add", &a, &cls) == 0 && a != NULL && cls == kCodeCFragSymbol);
    CHECK(be32((uint8_t*)a) == 0x7C632214u);                         /* the exported address holds the section's bytes */
    void* s = NULL; CHECK(FindSymbol(id, "sub", &s, NULL) == 0 && (uint8_t*)s == (uint8_t*)a + 8);
    CHECK(FindSymbol(id, "mul", &a, NULL) == cfragNoSymbolErr);
    char name[256]; CHECK(GetIndSymbol(id, 1, name, NULL, NULL) == 0 && name[0] == 3 && memcmp(name + 1, "sub", 3) == 0);
    CHECK(GetIndSymbol(id, 2, name, NULL, NULL) == cfragNoSymbolErr);

    CHECK(CFM_ImportedLibraryCount(id) == 1);
    char lib[64]; Boolean res = true; SInt32 sc = -1;
    CHECK(CFM_GetImportedLibrary(id, 0, lib, &sc, &res) == 0 && strcmp(lib, "InterfaceLib") == 0 && !res);

    /* a registered library resolves the import, and is itself a connection */
    static int dummy;
    static const CFMSymbol syms[] = { { "SysBeep", &dummy, kTVectorCFragSymbol } };
    CHECK(CFM_RegisterLibrary("InterfaceLib", syms, 1) == 0);
    CHECK(CFM_RegisterLibrary("InterfaceLib", syms, 1) == cfragDupRegistrationErr);
    CFragConnectionID id2 = 0, lc = 0;
    CHECK(GetMemFragment(buf, (UInt32)n, "again", 0, &id2, NULL, msg) == 0);
    CHECK(CFM_GetImportedLibrary(id2, 0, lib, &sc, &res) == 0 && res);
    CHECK(GetSharedLibrary("InterfaceLib", kPowerPCCFragArch, 0, &lc, NULL, msg) == 0);
    void* b = NULL; CHECK(FindSymbol(lc, "SysBeep", &b, &cls) == 0 && b == &dummy && cls == kTVectorCFragSymbol);
    CHECK(GetSharedLibrary("NoSuchLib", kPowerPCCFragArch, 0, &lc, NULL, msg) == cfragNoLibraryErr);

    CHECK(CloseConnection(&id) == 0 && id == kNoConnectionID);
    CHECK(CloseConnection(&id) == cfragConnectionIDErr);

    /* damage: wrong tag, wrong architecture, truncated, relocations present */
    static uint8_t bad[4096]; CFragConnectionID x = 0;
    memcpy(bad, buf, n); bad[0] = 'X';
    CHECK(GetMemFragment(bad, (UInt32)n, "bad", 0, &x, NULL, msg) == cfragFragmentFormatErr);
    memcpy(bad, buf, n); bad[8] = 'x';
    CHECK(GetMemFragment(bad, (UInt32)n, "bad", 0, &x, NULL, msg) == cfragArchitectureErr);
    CHECK(GetMemFragment(buf, 30, "bad", 0, &x, NULL, msg) == cfragFragmentFormatErr);
    memcpy(bad, buf, n); bad[96 + 16 + 32 + 3] = 1;                     /* loader: relocation section count = 1 */
    CHECK(GetMemFragment(bad, (UInt32)n, "bad", 0, &x, NULL, msg) == cfragFragmentUsageErr);

    printf(fails ? "%d FAILED\n" : "cfm: all checks passed\n", fails);
    return fails != 0;
}
