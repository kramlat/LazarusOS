/* Host test of the ResEdit template engine (src/Apps/ResEdit/tmpl_engine.c): decode, edit, insert, delete, switch, encode.   tests/resedit/run.sh */
#include <stdio.h>
#include <string.h>
#include "tmpl_engine.h"
static unsigned char tm[512]; static long tn;
static void L(const char* label, const char* code) { tm[tn++] = (unsigned char)strlen(label); memcpy(tm+tn, label, strlen(label)); tn += strlen(label); memcpy(tm+tn, code, 4); tn += 4; }
static TDoc t; static unsigned char out[4096];
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
int main(void) {
    /* STR# : count, list of PSTR */
    L("Count", "OCNT"); L("*****", "LSTC"); L("String", "PSTR"); L("*****", "LSTE");
    CHECK(tmpl_parse(&t, tm, tn));
    unsigned char d[] = { 0,2, 3,'a','b','c', 2,'h','i' };
    CHECK(tmpl_decode(&t, d, sizeof d));
    CHECK(t.nc == 1+1+2*2+1);                           /* count, list, 2 x (item, string), end */
    long n = tmpl_encode(&t, out, sizeof out);
    CHECK(n == (long)sizeof d && !memcmp(out, d, n));
    /* edit a string, insert an item, delete the first */
    int s1 = 3; CHECK(tmpl_cell_edit(&t, s1) == TE_TEXT); CHECK(tmpl_cell_set(&t, s1, "abcdef"));
    int at = tmpl_insert_item(&t, s1); CHECK(at > 0);
    char x[64]; tmpl_cell_text(&t, 2, x, 64); /* item row */
    CHECK(tmpl_cell_set(&t, at + 1, "new"));
    n = tmpl_encode(&t, out, sizeof out);
    unsigned char e1[] = { 0,3, 6,'a','b','c','d','e','f', 3,'n','e','w', 2,'h','i' };
    CHECK(n == (long)sizeof e1 && !memcmp(out, e1, n));
    CHECK(tmpl_delete_item(&t, 3) >= 0);
    n = tmpl_encode(&t, out, sizeof out);
    unsigned char e2[] = { 0,2, 3,'n','e','w', 2,'h','i' };
    CHECK(n == (long)sizeof e2 && !memcmp(out, e2, n));
    /* empty data: zero items; insert makes one */
    CHECK(tmpl_decode(&t, d, 0)); CHECK(t.nc == 3);
    CHECK(tmpl_insert_item(&t, 1) >= 0);
    n = tmpl_encode(&t, out, sizeof out); unsigned char e3[] = { 0,1, 0 }; CHECK(n == 3 && !memcmp(out, e3, 3));

    /* ZCNT with nested list + bits + key */
    tn = 0;
    L("Flags", "BB04"); L("Low", "BB04"); L("Kind", "KBYT"); L("Num=1", "CASE"); L("Value", "DWRD"); L("Txt=2", "CASE"); L("Text", "PSTR"); L("", "KEYE");
    L("Count", "ZCNT"); L("Pair", "LSTC"); L("A", "DBYT"); L("B", "HBYT"); L("", "LSTE");
    CHECK(tmpl_parse(&t, tm, tn));
    unsigned char d2[] = { 0xA5, 2, 0x01, 0x23, 0, 0, 0xFE, 0x7F, 0x10 };
    CHECK(tmpl_decode(&t, d2, sizeof d2));
    n = tmpl_encode(&t, out, sizeof out); CHECK(n == (long)sizeof d2 && !memcmp(out, d2, n));

    /* switch the key to 2: the body becomes the text case */
    int key = 2; CHECK(t.c[key].code != 0);
    CHECK(tmpl_cell_set(&t, key, "1"));
    n = tmpl_encode(&t, out, sizeof out); unsigned char e4[] = { 0xA5, 1, 0,0, 0,0, 0xFE, 0x7F, 0x10 };
    
    CHECK(n == (long)sizeof e4 && !memcmp(out, e4, n));
    printf(fails ? "FAILED %d\n" : "all edit tests passed\n", fails);
    return fails != 0;
}
